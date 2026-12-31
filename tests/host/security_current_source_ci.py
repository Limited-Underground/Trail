"""Current-source CI regression matrix; never an OT206 historical-proof replay.

Acquires the admitted public dependency into fresh output and shares its scalar
objects only within this invocation. SDK/entropy/storage seams are simulated.
"""
from pathlib import Path
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import sys
import unittest
from types import SimpleNamespace
import security_policy_invitation_lifecycle_tests as frozen
import group_nearby_mutants
from security_policy_lifecycle import dependencies

ROOT = Path(__file__).resolve().parents[2]


def need(ok, message):
    if not ok:
        raise RuntimeError(message)


def pin(path):
    return {"bytes": path.stat().st_size,
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}


def unittest_groups(path, count, kind):
    # Preserve all real test work while bounding cumulative work per CI child.
    spec = importlib.util.spec_from_file_location(path.stem, path)
    need(spec is not None and spec.loader is not None, f"{kind}_test_module_missing")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    loader = unittest.TestLoader()
    tests = loader.loadTestsFromModule(module)
    need(not loader.errors, f"{kind}_test_discovery_failed")

    def test_ids(suite):
        for test in suite:
            if isinstance(test, unittest.TestSuite):
                yield from test_ids(test)
            else:
                yield test.id()

    ids = list(test_ids(tests))
    prefix = module.__name__ + "."
    need(len(ids) == tests.countTestCases() and len(ids) >= count and
         len(ids) == len(set(ids)) and all(test.startswith(prefix) for test in ids),
         f"{kind}_test_discovery_incomplete")
    selectors = [test[len(prefix):] for test in ids]
    groups = [selectors[index::count] for index in range(count)]
    need(all(groups) and sorted(test for group in groups for test in group) == sorted(selectors),
         f"{kind}_test_group_coverage_incomplete")
    return groups


def custody_suite(commands, path, env):
    groups = unittest_groups(path, 4, "custody")
    records = []
    for index, group in enumerate(groups, 1):
        # A shard can exceed 90 s on Windows while its simulated recovery tests pass.
        completed = commands.run([sys.executable, "-X", "utf8", "-B", path, *group],
                                 env=env, check=True, timeout=180)
        records.append({"group": index, "tests": group,
                        "output": (completed.stdout + completed.stderr).strip(), "result": "passed"})
    return {"output": "\n".join(record["output"] for record in records),
            "result": "passed", "test_count": sum(map(len, groups)), "groups": records}


# CI runs the matrix as parts in parallel jobs; "all" runs everything in one
# process, exactly as before. Every part pins the compilers and the source
# closure before and after. Only the native part acquires the dependency and
# builds; the three Python suites that drive its executables run with it.
PARTS = ("all", "native", "python-a", "python-b")
NATIVE_PYTHON = ("enrolled_pair_bridge_tests", "enrolled_trace_capture_tests", "pair_bench_bridge_tests")
PYTHON_A = ("enrollment_candidate_usb_client_tests", "enrollment_candidate_controller_tests",
            "enrollment_candidate_custody_tests", "enrollment_candidate_rom_adapter_tests",
            "enrollment_candidate_budget_adoption_tests", "enrollment_candidate_operator_tests",
            "enrollment_candidate_runtime_tests", "enrollment_candidate_runner_tests")
PYTHON_B = ("enrollment_candidate_original_capture_tests", "enrollment_candidate_capture_runner_tests",
            "enrollment_candidate_private_view_tests", "enrollment_candidate_interactive_launch_tests",
            "enrollment_candidate_predevice_resume_tests", "factory_reset_target_composition_tests",
            "enrolled_confirmation_trial_tests", "enrolled_trial_operator_tests", "enrolled_target_pacing_tests",
            "pair_confirmation_trial_tests", "pair_trial_operator_tests", "pair_radio_driver_source_tests")


def run(output, cached_component=None, part="all"):
    need(part in PARTS, "unknown_part: " + str(part))
    native = part in ("all", "native")

    def selected(name):
        return (part == "all" or (part == "native" and name in NATIVE_PYTHON) or
                (part == "python-a" and name in PYTHON_A) or (part == "python-b" and name in PYTHON_B))
    need(sys.dont_write_bytecode and sys.flags.utf8_mode and not sys.flags.optimize,
         "use_python_-X_utf8_-B_without_optimization")
    need(output.is_absolute() and ".." not in output.parts and
         any(output.is_relative_to(ROOT / part) for part in (".private", "build")),
         "fresh_absolute_output_inside_worktree_required")
    for path in (output, *output.parents):
        need(not path.is_symlink() and not getattr(path, "is_junction", lambda: False)(),
             "indirect_output_refused")
    output.mkdir(parents=True, exist_ok=False)
    result = {"schema": "OT220-CURRENT-SOURCE-CI-1", "result": "failed",
              "hardware": False, "network": native and cached_component is None, "historical_proof_replay": False,
              "part": part,
              "suites": {}, "limits": ["SDK, entropy and storage seams simulated"]}
    commands = frozen.Commands(output)
    try:
        configured = os.environ.get("OPENTRAIL_MSYS2_ROOT")
        compiler_dir = Path(configured) / "ucrt64/bin" if configured else None
        def compiler(name):
            if compiler_dir is not None:
                path = compiler_dir / (name + ".exe")
            else:
                path = Path(shutil.which(name) or "missing-" + name)
            need(path.is_file(), "native_compiler_missing: " + str(path))
            return path.resolve()
        cc, cxx = compiler("gcc"), compiler("g++")
        env = dict(os.environ)
        env.pop("PYTHONOPTIMIZE", None)
        env["PATH"] = str(cc.parent) + os.pathsep + str(cxx.parent) + os.pathsep + env.get("PATH", "")
        result["compilers"] = {str(p): {**pin(p), "version": commands.check_output(
            [p, "--version"], env=env).splitlines()[0]} for p in (cc, cxx)}
        # Pin the current source closure before execution, without treating it as
        # equal to any historical machine/compiler proof.
        roots = [ROOT / "firmware/components", ROOT / "tests/host"]
        target_names = ("heltec_v4_security_eval", "heltec_v4_invitation_eval",
                        "heltec_v4_confirmation_eval", "heltec_v4_bench",
                        "heltec_v4_security_receipt_sync", "heltec_v4_security_policy_eval",
                        "heltec_v4_pair_eval", "heltec_v4_pair_radio_eval", "heltec_v4_enrolled_eval",
                        "heltec_v4_enrollment_candidate_eval")
        roots += [ROOT / "firmware/targets" / name / "main" for name in target_names]
        inputs = {p for directory in roots for p in directory.rglob("*")
                  if p.is_file() and p.suffix in (".py", ".cpp", ".c", ".hpp", ".h", ".json")}
        helper = ROOT / "tools/noise_xk_independent_interop.py"
        inputs.add(helper)
        inputs.add(ROOT / "android/protocol/src/test/resources/otxt-v1-vectors.tsv")
        inputs.add(ROOT / "android/protocol/src/test/resources/text-carrier-v1-vectors.tsv")
        inputs.update(ROOT / "tools" / name for name in (
            "enrollment_candidate_controller.py", "enrollment_candidate_custody.py",
            "enrollment_candidate_rom_adapter.py", "enrollment_candidate_operator.py",
            "enrollment_candidate_runtime.py", "enrollment_candidate_runner.py",
            "enrollment_candidate_original_capture.py", "enrollment_candidate_capture_runner.py",
            "enrollment_candidate_private_view.py",
            "enrollment_candidate_owner_workflow.py",
            "enrollment_candidate_interactive_launch.py",
            "enrollment_candidate_visible_session.py",
            "enrollment_candidate_predevice_resume.py",
            "enrollment_candidate_usb_client.py", "pair_bench_bridge.py", "pair_confirmation_trial.py", "pair_trial_operator.py", "pair_radio_driver_source.py",
            "enrolled_pair_bridge.py", "enrolled_trace_schema.py", "enrolled_confirmation_trial.py", "enrolled_trial_operator.py"))
        # Actual ROM runtime/reset-marker helper import closure stays source-bound.
        inputs.update(ROOT / "tools" / name for name in (
            'ble_confirmation_trial.py',
            'security_policy_bundle.py',
            'security_policy_capture.py',
            'security_policy_deadline_operator.py',
            'security_policy_execution.py',
            'security_policy_input_readback.py',
        ))
        before = {str(p): pin(p) for p in inputs}
        loop_names = []
        if native:
            downloads = dependencies.FETCHES["downloaded"]
            component = dependencies.acquire(output / "managed-component", cached_component=cached_component)
            # False when both files came from the pinned download cache.
            result["network"] = dependencies.FETCHES["downloaded"] != downloads
            result["dependency"] = {"archive_sha256": dependencies.ARCHIVE_SHA,
                                    "checksum_sha256": dependencies.CHECKSUM_SHA,
                                    "manifest_sha256": dependencies.MANIFEST_SHA,
                                    "verified_files": 733,
                                    "mode": "archive" if cached_component is None else "cached_component",
                                    "archive_verified": cached_component is None}
            spec = importlib.util.spec_from_file_location("current_ci_crypto", helper)
            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
            module.COMPONENT, module.SOURCE = component, component / "libsodium"
            module.SUCCESSOR = ROOT / "firmware/targets/heltec_v4_security_eval/main/noise_adapter"
            module.SUCCESSOR_SHA = "b0be8109d017a851cea3952c4713157847c3bc64fe0eba1367c2b3c27cbcdc8b"
            build = output / "scalar-build"
            native_subprocess = dependencies.subprocess
            def logged(command, **kwargs):
                kwargs.setdefault("env", env)
                return commands.run(command, **kwargs)
            try:
                dependencies.subprocess = SimpleNamespace(run=logged)
                dependencies.native_probe(module, build, cc)
            finally:
                dependencies.subprocess = native_subprocess
            result["scalar_control"] = {"groups": 26, "result": "passed",
                "binary": pin(build / "independent-probe.exe")}
            flags = ["-O2", "-Wall", "-Wextra", "-DSODIUM_STATIC", "-DCONFIGURED=1",
                     "-DNATIVE_LITTLE_ENDIAN=1", "-fno-asynchronous-unwind-tables",
                     "-fno-unwind-tables", "-ffunction-sections", "-fdata-sections"]
            shared_includes = [build / "include", module.SOURCE / "src/libsodium/include",
                               module.SOURCE / "src/libsodium/include/sodium", module.SUCCESSOR]
            def includes(paths):
                return [item for path in paths for item in ("-I", str(path))]
            def compile_source(source, obj, more=(), c=False, defines=()):
                language = ["-std=c11"] if c else ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-Werror"]
                commands.run([cc if c else cxx, *language, *flags, *defines,
                    *includes([*shared_includes, *more]), "-MMD", "-MF", obj.with_suffix(".d"),
                    "-c", source, "-o", obj], env=env, check=True)
            crypto_objects = [build / f"source-{i}.o" for i in range(1, 17)]
            for i, name in enumerate(frozen.EXTRA):
                obj = output / f"signing-{i}.o"
                compile_source(module.SOURCE / "src/libsodium" / name, obj, c=True)
                crypto_objects.append(obj)
            # I-539: the ristretto255 group and HMAC-SHA-512 of CPace. The
            # ed25519 points also serve the group roster suites below.
            for name in ("crypto_core/ed25519/core_ed25519.c", "crypto_core/ed25519/core_ristretto255.c",
                         "crypto_scalarmult/ristretto255/ref10/scalarmult_ristretto255_ref10.c",
                         "crypto_auth/hmacsha512/auth_hmacsha512.c"):
                obj = output / (Path(name).stem + ".o")
                compile_source(module.SOURCE / "src/libsodium" / name, obj, c=True)
                crypto_objects.append(obj)
            base = [ROOT / "firmware/components" / part for part in
                    ("security_evaluation/include", "security/include", "security/test_support",
                     "persistence/include", "persistence/test_support")]
            def suite(name, sources, extra_includes, wraps, marker, cases=None, defines=(), arguments=()):
                # `cases`: one run each; `arguments`: given to every run.
                directory = output / name
                directory.mkdir()
                objects = list(crypto_objects)
                for i, source in enumerate(sources):
                    obj = directory / f"unit-{i}.o"
                    compile_source(source, obj, extra_includes, defines=defines)
                    objects.append(obj)
                exe = directory / (name + ".exe")
                commands.run([cxx, "-Wl,--gc-sections", *["-Wl,--wrap=" + value for value in wraps],
                              *objects, "-o", exe], env=env, check=True)
                outputs = []
                for case in cases or [None]:
                    completed = commands.run([exe, *arguments, *([case] if case else [])], env=env, check=True, timeout=60)
                    need(completed.stdout.startswith("PASS ") and marker in completed.stdout,
                         "missing_suite_pass: " + name)
                    outputs.append(completed.stdout.strip())
                summary = "PASS " + str(len(cases)) + marker if cases else outputs[0]
                result["suites"][name] = {"output": summary, "binary": pin(exe)}
                if cases:
                    result["suites"][name]["cases"] = dict(zip(cases, outputs))
                print(summary, flush=True)
                return exe
            common = [ROOT / name for name in frozen.COMMON]
            for name in frozen.SUITES:
                suite(name, [*common, ROOT / "tests/host" / (name + ".cpp")], base, (), " groups\n")
            suite("security_confirmation_owner_tests", [*common, ROOT / "tests/host/security_confirmation_owner_tests.cpp"],
                  base, (), " actual confirmation owner groups")
            suite("security_handshake_endpoint_tests", [*common, ROOT / "tests/host/security_handshake_endpoint_tests.cpp"],
                  base, (), " independent handshake endpoint groups")
            suite("security_independent_invitation_tests", [*common, ROOT / "tests/host/security_independent_invitation_tests.cpp"],
                  base, (), " independent invitation groups")
            suite("security_independent_endpoint_tests", [*common, ROOT / "tests/host/security_independent_endpoint_tests.cpp"],
                  base, (), " independent provisioned endpoint groups")
            suite("peer_activation_store_tests", [*common, ROOT / "tests/host/peer_activation_store_tests.cpp"],
                  base, (), " peer activation store groups")
            suite("peer_membership_store_tests", [*common, ROOT / "tests/host/peer_membership_store_tests.cpp"],
                  base, (), " peer membership store groups")
            suite("enrolled_peer_endpoint_tests", [*common, ROOT / "tests/host/enrolled_peer_endpoint_tests.cpp"],
                  base, (), " enrolled peer endpoint groups")
            suite("enrollment_identity_binding_tests", [*common, ROOT / "tests/host/enrollment_identity_binding_tests.cpp"],
                  base, (), " enrollment identity binding groups")
            suite("enrollment_fingerprint_review_tests", [*common, ROOT / "tests/host/enrollment_fingerprint_review_tests.cpp"],
                  base, (), " enrollment fingerprint review groups")
            suite("enrollment_candidate_preparation_tests", [*common, ROOT / "tests/host/enrollment_candidate_preparation_tests.cpp"],
                  [*base, ROOT / "firmware/components/companion/include"],
                  (), " enrollment candidate preparation groups")
            suite("enrollment_candidate_session_tests", [*common, ROOT / "tests/host/enrollment_candidate_session_tests.cpp"],
                  [*base, ROOT / "firmware/components/companion/include"],
                  (), " enrollment candidate session groups")
            f5_components = ROOT / "firmware/components"
            f5_sources = [f5_components / path for path in (
                "protocol/src/packet_v1.cpp", "protocol/src/quick_status_codec.cpp",
                "delivery/src/delivery_controller.cpp")]
            f5_includes = [f5_components / path for path in (
                "companion/include", "protocol/include", "radio/include", "delivery/include")]
            suite("f5_rekey_status_tests",
                  [*common, *f5_sources, ROOT / "tests/host/f5_rekey_status_tests.cpp"],
                  [*base, *f5_includes], (), " real retained F5 rekey/status groups")
            suite("f5_status_admission_tests",
                  [*common, *f5_sources, ROOT / "tests/host/f5_status_admission_tests.cpp"],
                  [*base, *f5_includes], (), " F5 status semantic admission and launch groups")
            suite("otxt_payload_codec_tests",
                  [f5_components / "protocol/src/packet_v1.cpp", ROOT / "tests/host/otxt_payload_codec_tests.cpp"],
                  f5_includes, (), " OTXT shared vectors")
            suite("f7_text_session_tests",
                  [*common, *f5_sources, ROOT / "tests/host/f7_text_session_tests.cpp"],
                  [*base, *f5_includes], (), " retained-pair F7 text session groups")
            suite("companion_text_carrier_tests",
                  [ROOT / "tests/host/companion_text_carrier_tests.cpp"],
                  f5_includes, (), "TEXT-CARRIER-V1")
            suite("companion_phone_text_trial_tests",
                  [*common, *f5_sources, f5_components / "companion/src/companion_device_name_owner.cpp",
                   f5_components / "companion/src/companion_device_name_codec.cpp",
                   ROOT / "tests/host/companion_phone_text_trial_tests.cpp"],
                  [*base, *f5_includes], (), " TASK-6 bridge owner", defines=("-DTASK6_REAL_F5=1",))
            f5_target = ROOT / "firmware/targets/heltec_v4_bench/main"
            suite("companion_phone_text_gatt_tests",
                  [ROOT / "tests/host/companion_phone_text_gatt_tests.cpp"],
                  [f5_target, f5_components / "radio/include"], (), " protected GATT phone-text routing groups")
            suite("companion_gatt_layout_tests",
                  [ROOT / "tests/host/companion_gatt_layout_tests.cpp"],
                  [f5_target], (), " Companion GATT layout migration groups")
            suite("f5_pairing_nvs_tests",
                  [f5_target / "pairing_nvs_storage.cpp", f5_components / "companion/src/direct_conversation_owner.cpp",
                   f5_components / "delivery/src/group_message_numbers.cpp",
                   f5_components / "delivery/src/group_receive_state.cpp",
                   f5_components / "delivery/src/group_inbox.cpp",
                   f5_components / "delivery/src/group_frame.cpp",
                   f5_components / "delivery/src/server_direct_areas.cpp",
                   f5_components / "persistence/src/configuration_store.cpp",
                   ROOT / "tests/host/f5_pairing_nvs_tests.cpp"],
                  [ROOT / "tests/host/f5_pairing_nvs_stubs", f5_target, f5_components / "companion/include", *base,
                   f5_components / "identity/include", f5_components / "delivery/include"],
                  (), " actual F5 pairing NVS host groups")
            # D-295: also people nearby's view of the catalog and trust (discovery tokens).
            suite("direct_conversation_owner_tests",
                  [f5_components / "companion/src/direct_conversation_owner.cpp",
                   f5_components / "companion/src/discovery_tokens.cpp",
                   ROOT / "tests/host/direct_conversation_owner_tests.cpp"],
                  [f5_components / "companion/include", f5_components / "protocol/include", *base], (),
                  " direct-conversation owner scenario groups")
            suite("direct_protected_text_tests",
                  [*common, *f5_sources, f5_components / "companion/src/direct_conversation_owner.cpp",
                   f5_components / "companion/src/companion_device_name_owner.cpp",
                   f5_components / "companion/src/companion_device_name_codec.cpp",
                   f5_components / "companion/src/direct_text_session.cpp",
                   *[f5_components / "delivery/src" / name for name in
                     ("relay_envelope.cpp", "repeater_relay.cpp", "relay_route.cpp")],
                   f5_components / "companion/src/direct_conversation_radio.cpp", f5_target / "pairing_nvs_storage.cpp",
                   f5_components / "delivery/src/server_direct_areas.cpp",
                   # D-296: the contact secret both boards derive (discovery tokens).
                   f5_components / "companion/src/discovery_tokens.cpp",
                   f5_components / "location/src/v1_location_frame.cpp",
                   # D-287: each phone's read (OTDC 6) through the real backend and codec.
                   f5_components / "companion/src/companion_direct_owner.cpp",
                   f5_components / "companion/src/companion_direct_configuration.cpp",
                   f5_components / "companion/src/phone_approval_authority.cpp",
                   ROOT / "tests/host/f5_pairing_nvs_tests.cpp", ROOT / "tests/host/direct_protected_text_tests.cpp"],
                  [ROOT / "tests/host/f5_pairing_nvs_stubs", f5_target, *base, *f5_includes,
                   f5_components / "identity/include", f5_components / "location/include",
                   f5_components / "time/include"],
                  ("crypto_sign_verify_detached", "crypto_sign_detached", "crypto_scalarmult_curve25519",
                   "crypto_scalarmult_curve25519_base"), " direct protected text groups",
                  # I-288: the renewal stopped after each pass, two cases of their own.
                  # I-321/I-322/I-323: restart with a chat open, peer away, End.
                  # I-320/I-322: the peer silent then restarted; the chat stays Ready.
                  # D-287: the chat name exchange, with an older peer.
                  # I-335/I-350: bench timing (late ACKs) and lost renewal frames.
                  # D-296: the contact secret halves, and Block sends nothing.
                  # I-191: the scope's verified record names another chat: not opened.
                  # MeshTrail Repeater: a text and its confirmation through one.
                  # I-511: three boards, a chat between each two, after a range walk.
                  cases=("", "cut-restart", "cut-leave", "restart-end", "silent-peer", "peer-name",
                         "late-ack", "renewal-loss", "silent-block", "scope-mismatch", "ended-share", "three-boards", "back-in-reach",
                         "paired-first", "urgent-first", "held-text-back", "repeater"),
                  # The relay-only switch exists in bench images only; here it is tested.
                  defines=("-DOPENTRAIL_HOST_F5_NVS_FIXTURE=1", "-DOPENTRAIL_BENCH_RELAY_ONLY=1"))
            # F8 member messages: pair links over the kept QR pair keys, the
            # messenger, roster delivery and the lanes (real libsodium).
            messages_sources = [*common, *f5_sources,
             f5_components / "companion/src/group_member_messenger.cpp",
             f5_components / "companion/src/group_pair_channel.cpp",
             f5_components / "persistence/src/group_qr_pair_lanes.cpp",
             f5_components / "persistence/src/group_qr_pair_keys.cpp",
             f5_components / "persistence/src/configuration_store.cpp",
             f5_components / "delivery/src/group_frame.cpp",
             f5_components / "delivery/src/group_inbox.cpp",
             f5_components / "delivery/src/group_receive_state.cpp",
             f5_components / "delivery/src/group_kept_inbox.cpp",
             f5_components / "delivery/src/group_kept_outbox.cpp",
             f5_components / "delivery/src/group_message_numbers.cpp",
             f5_components / "identity/src/group_roster.cpp",
             f5_components / "location/src/v1_location_frame.cpp",
             ROOT / "tests/host/group_member_messages_tests.cpp"]
            suite("group_member_messages_tests",
                  messages_sources,
                  [*base, *f5_includes, f5_components / "identity/include", f5_components / "location/include"],
                  (), " F8 member message groups")
            # I-159 introduced pairs between members: handshake, tap, rekey,
            # fan-out over the messenger (real libsodium, real stores).
            introduced_sources = [*common, *f5_sources,
             f5_components / "companion/src/group_introduced_pairs.cpp",
             f5_components / "companion/src/group_member_messenger.cpp",
             f5_components / "companion/src/group_pair_channel.cpp",
             f5_components / "persistence/src/group_pair_records.cpp",
             f5_components / "persistence/src/group_pair_index.cpp",
             f5_components / "persistence/src/group_qr_pair_lanes.cpp",
             f5_components / "persistence/src/group_qr_pair_keys.cpp",
             f5_components / "persistence/src/configuration_store.cpp",
             f5_components / "delivery/src/group_frame.cpp",
             f5_components / "delivery/src/group_inbox.cpp",
             f5_components / "delivery/src/group_receive_state.cpp",
             f5_components / "delivery/src/group_kept_inbox.cpp",
             f5_components / "delivery/src/group_kept_outbox.cpp",
             f5_components / "delivery/src/group_message_numbers.cpp",
             f5_components / "identity/src/group_roster.cpp",
             f5_components / "identity/src/group_pair.cpp",
             f5_components / "identity/src/durable_group_roster.cpp",
             f5_components / "location/src/v1_location_frame.cpp",
             ROOT / "tests/host/group_introduced_pairs_tests.cpp"]
            suite("group_introduced_pairs_tests",
                  introduced_sources,
                  [*base, *f5_includes, f5_components / "identity/include", f5_components / "location/include"],
                  (), " I-159 introduced pair groups")
            # OT-0713: direct messages with a group's server: their kinds and
            # kept records, with power gone at each save.
            direct_sources = [f5_components / "delivery/src" / name for name in
                              ("server_direct_areas.cpp", "server_direct_wire.cpp", "server_direct_store.cpp",
                               "group_frame.cpp")]
            suite("server_direct_store_tests", [*direct_sources, ROOT / "tests/host/server_direct_store_tests.cpp"],
                  [*base, f5_components / "delivery/include", f5_components / "identity/include"], (), " direct message kind and record groups")
            # OT-0714: the rules between two boards (every loss and power cut),
            # and the two suites above once more with the switch on.
            direct_sources.append(f5_components / "companion/src/server_direct.cpp")
            direct_includes = [*base, *f5_includes, f5_components / "identity/include", f5_components / "location/include"]
            suite("server_direct_tests", [*direct_sources, ROOT / "tests/host/server_direct_tests.cpp"],
                  direct_includes, (), " direct message rule groups")
            # OT-0715: the phone commands and their shared vectors.
            direct_sources += [f5_components / "companion/src/server_direct_phone.cpp",
                               f5_components / "companion/src/companion_server_direct_configuration.cpp"]
            suite("companion_server_direct_vectors_tests",
                  [f5_components / "companion/src/companion_server_direct_configuration.cpp",
                   f5_components / "delivery/src/group_frame.cpp",
                   ROOT / "tests/host/companion_server_direct_vectors_tests.cpp"], direct_includes, (),
                  " server direct vectors", arguments=(ROOT / "tests/fixtures/companion_server_direct_v1.tsv",))
            # OT-0719: and the gateway's side of them.
            gateway_sources = [f5_components / "gateway/src" / name for name in
                               ("gateway_commands.cpp", "gateway_direct.cpp")]
            for name, sources, marker in (
                    ("group_member_messages_tests", [*messages_sources, *gateway_sources],
                     " direct message groups over real pairs"),
                    ("group_introduced_pairs_tests", introduced_sources, " direct message group over introduced pairs")):
                suite(name + "_direct", list(dict.fromkeys([*sources, *direct_sources])),
                      [*direct_includes, f5_components / "gateway/include"], (), marker,
                      defines=("-DOPENTRAIL_SERVER_DIRECT=1",))
            # F12 B12: the Link Test power-cut hook at every counter and receive
            # floor write, and a cut copy of the store reopened at each point.
            suite("f12_cut_point_tests",
                  [f5_components / "persistence/src/f12_cut_point.cpp",
                   f5_components / "persistence/src/group_qr_pair_lanes.cpp",
                   f5_components / "persistence/src/configuration_store.cpp",
                   f5_components / "persistence/src/outbound_counter_lease_store.cpp",
                   ROOT / "tests/host/f12_cut_point_tests.cpp"],
                  [*base, f5_components / "identity/include", f5_components / "delivery/include"],
                  (), " groups)", defines=("-DOPENTRAIL_F12_CUT_TEST=1",))
            suite("companion_direct_configuration_tests",
                  [f5_components / "companion/src/companion_direct_configuration.cpp",
                   ROOT / "tests/host/companion_direct_configuration_tests.cpp"],
                  [f5_components / "companion/include", *base], (), " direct configuration vectors",
                  arguments=[str(ROOT / "tests/fixtures/companion_direct_configuration_v1.tsv"),
                             str(ROOT / "tests/fixtures/companion_direct_ended_chat_v1.tsv"),
                             str(ROOT / "tests/fixtures/companion_direct_code_proof_v1.tsv")])
            # Group member message records (OTGC 10 to 12): the vectors the Console simulator also reads.
            suite("companion_group_messages_vectors_tests",
                  [f5_components / "companion/src/companion_configuration_codec.cpp",
                   f5_components / "companion/src/companion_device_name_codec.cpp",
                   f5_components / "companion/src/companion_direct_configuration.cpp",
                   f5_components / "companion/src/companion_public_profile_codec.cpp",
                   f5_components / "companion/src/companion_confirmation_codec.cpp",
                   ROOT / "tests/host/companion_group_messages_vectors_tests.cpp"],
                  [f5_components / "companion/include", *base], (), " group message vectors",
                  [str(ROOT / "tests/fixtures/companion_group_messages_v1.tsv")])
            suite("companion_direct_owner_tests",
                  [f5_components / "companion/src/companion_direct_owner.cpp",
                   f5_components / "companion/src/direct_conversation_owner.cpp",
                   f5_components / "companion/src/companion_direct_configuration.cpp",
                   f5_components / "companion/src/companion_device_name_owner.cpp",
                   f5_components / "companion/src/companion_device_name_codec.cpp",
                   f5_components / "companion/src/phone_approval_authority.cpp",
                   f5_components / "security/test_support/fake_secure_random.cpp",
                   ROOT / "tests/host/companion_direct_owner_tests.cpp"],
                  [f5_components / "companion/include", f5_components / "time/include", *base], (),
                  " direct configuration backend groups")
            # D-271 checkpoint 2: discovery frames, reply tokens, heard filter, reply and probe limits.
            suite("discovery_tests",
                  [f5_components / "companion/src/discovery_tokens.cpp",
                   f5_components / "companion/src/discovery_owner.cpp",
                   ROOT / "tests/host/discovery_tests.cpp"],
                  [f5_components / "companion/include", f5_components / "protocol/include", *base], (),
                  " discovery groups",
                  defines=('-DDISCOVERY_VECTORS="' + (ROOT / "tests/fixtures/discovery_v1.tsv").as_posix() + '"',))
            suite("relay_tests",
                  [f5_components / "protocol/src/packet_v1.cpp",
                   *[f5_components / "delivery/src" / name for name in
                     ("relay_envelope.cpp", "repeater_relay.cpp", "relay_route.cpp")],
                   ROOT / "tests/host/relay_tests.cpp"],
                  [f5_components / part for part in ("delivery/include", "radio/include", "protocol/include")], (),
                  " relay groups")
            suite("discovery_requests_tests",
                  [f5_components / "companion/src/discovery_tokens.cpp",
                   f5_components / "companion/src/discovery_owner.cpp",
                   f5_components / "companion/src/discovery_requests.cpp",
                   ROOT / "tests/host/discovery_requests_tests.cpp"],
                  [f5_components / "companion/include", f5_components / "protocol/include", *base], (),
                  " discovery request groups")
            suite("discovery_board_tests",
                  [f5_components / "companion/src/discovery_tokens.cpp",
                   f5_components / "companion/src/discovery_owner.cpp",
                   f5_components / "companion/src/discovery_requests.cpp",
                   f5_components / "companion/src/discovery_board.cpp",
                   f5_components / "companion/src/companion_direct_configuration.cpp",
                   ROOT / "tests/host/discovery_board_tests.cpp"],
                  [f5_components / "companion/include", f5_components / "protocol/include", *base], (),
                  " board discovery groups")
            # D-271: the board's approval slots and the phone-approved review pages.
            suite("phone_approval_authority_tests",
                  [f5_components / "companion/src/phone_approval_authority.cpp",
                   f5_components / "security/test_support/fake_secure_random.cpp",
                   ROOT / "tests/host/phone_approval_authority_tests.cpp"],
                  [f5_components / "companion/include", *base], (), " phone approval authority groups")
            suite("phone_review_approver_tests",
                  [f5_components / "companion/src/phone_approval_authority.cpp",
                   f5_components / "security/test_support/fake_secure_random.cpp",
                   ROOT / "tests/host/phone_review_approver_tests.cpp"],
                  [f5_components / "companion/include", f5_components / "time/include", *base], (),
                  " phone review approver groups")
            # I-539: CPace against the published vectors of draft-irtf-cfrg-cpace-21.
            suite("cpace_ristretto255_tests", [*common, ROOT / "tests/host/cpace_ristretto255_tests.cpp"],
                  base, (), " CPace groups")
            suite("pairing_completion_journal_tests", [*common, ROOT / "tests/host/pairing_completion_journal_tests.cpp"],
                  base, (), " pairing completion journal groups")
            suite("pairing_completion_archive_tests", [*common, ROOT / "tests/host/pairing_completion_archive_tests.cpp"],
                  base, (), " pairing completion archive groups")
            suite("pairing_session_adapter_tests", [*common, ROOT / "firmware/components/companion/src/phone_approval_authority.cpp",
                                                     ROOT / "firmware/components/companion/src/discovery_tokens.cpp",
                                                     ROOT / "firmware/components/companion/src/discovery_owner.cpp",
                                                     ROOT / "firmware/components/companion/src/discovery_requests.cpp",
                                                     ROOT / "tests/host/pairing_session_adapter_tests.cpp"],
                  [*base, ROOT / "firmware/components/companion/include", ROOT / "firmware/components/protocol/include", ROOT / "firmware/components/radio/include"],
                  (), " pairing session adapter groups")
            suite("enrollment_candidate_recovery_tests", [*common, ROOT / "tests/host/enrollment_candidate_recovery_tests.cpp"],
                  [*base, ROOT / "firmware/components/companion/include"],
                  (), " enrollment candidate recovery groups")
            suite("enrollment_candidate_reset_tests", [*common, ROOT / "tests/host/enrollment_candidate_reset_tests.cpp",
                  ROOT / "firmware/components/companion/src/device_factory_reset_executor.cpp"],
                  [*base, ROOT / "firmware/components/companion/include"],
                  (), " enrollment candidate reset groups")
            suite("enrollment_review_layout_tests", [*common, ROOT / "tests/host/enrollment_review_layout_tests.cpp"],
                  base, (), " enrollment review layout groups")
            suite("enrollment_review_device_port_tests", [*common, ROOT / "tests/host/enrollment_review_device_port_tests.cpp"],
                  base, (), " groups passed")
            bench = ROOT / "firmware/targets/heltec_v4_bench/main"
            suite("heltec_enrollment_input_arbiter_tests", [*common,
                  *[bench / name for name in ("heltec_enrollment_input_arbiter.cpp", "heltec_v4_factory_reset_input.cpp",
                    "heltec_startup_display.cpp", "heltec_v4_oled.cpp", "heltec_oled_presentation.cpp")],
                  *[ROOT / "firmware/components" / name for name in ("companion/src/companion_factory_reset_gesture.cpp",
                    "ui/src/compact_status_footer.cpp", "ui/src/oled_presentation.cpp", "time/src/oled_clock.cpp")],
                  ROOT / "tests/host/heltec_enrollment_input_arbiter_tests.cpp"],
                  [*base, bench, ROOT / "tests/host/fixtures/heltec_oled",
                   *[ROOT / "firmware/components" / name / "include" for name in ("companion", "ui", "time", "protocol", "radio")]],
                  (), " actual enrollment input arbiter groups")
            suite("enrollment_candidate_device_session_tests", [*common,
                  *[bench / name for name in ("heltec_enrollment_input_arbiter.cpp", "heltec_v4_factory_reset_input.cpp",
                    "heltec_startup_display.cpp", "heltec_v4_oled.cpp", "heltec_oled_presentation.cpp")],
                  *[ROOT / "firmware/components" / name for name in ("companion/src/companion_factory_reset_gesture.cpp",
                    "ui/src/compact_status_footer.cpp", "ui/src/oled_presentation.cpp", "time/src/oled_clock.cpp")],
                  ROOT / "tests/host/enrollment_candidate_device_session_tests.cpp"],
                  [*base, bench, ROOT / "tests/host/fixtures/heltec_oled",
                   *[ROOT / "firmware/components" / name / "include" for name in ("companion", "ui", "time", "protocol", "radio")]],
                  (), " actual candidate device session groups")
            candidate_target = ROOT / "firmware/targets/heltec_v4_enrollment_candidate_eval/main"
            candidate_fixture = ROOT / "tests/host/fixtures/enrollment_candidate_target"
            pairing_reset_stub = ROOT / "tests/host/fixtures/identity_nvs/pairing_nvs_reset_stub.cpp"
            candidate_sources = [*common, pairing_reset_stub,
                  *[bench / name for name in ("heltec_enrollment_input_arbiter.cpp", "heltec_v4_factory_reset_input.cpp",
                    "heltec_startup_display.cpp", "heltec_v4_oled.cpp", "heltec_oled_presentation.cpp",
                    "heltec_v4_factory_reset_storage.cpp", "confirmation_nonowning_entropy.cpp", "heltec_v4_secure_random.cpp", "enrollment_identity_nvs_storage.cpp")],
                  *[ROOT / "firmware/components" / name for name in ("companion/src/companion_factory_reset_gesture.cpp",
                    "companion/src/device_factory_reset_executor.cpp", "security/src/serialized_secure_random.cpp",
                    "ui/src/compact_status_footer.cpp", "ui/src/oled_presentation.cpp", "time/src/oled_clock.cpp")],
                  candidate_target / "candidate_runtime.cpp", candidate_target / "candidate_store_runtime.cpp"]
            candidate_includes = [*base, bench, candidate_target, candidate_fixture,
                  ROOT / "tests/host/fixtures/heltec_oled",
                  *[ROOT / "firmware/components" / name / "include" for name in
                    ("companion", "ui", "time", "protocol", "radio", "location")]]
            suite("enrollment_candidate_target_tests", [*candidate_sources,
                  candidate_fixture / "candidate_target_stub.cpp",
                  ROOT / "tests/host/enrollment_candidate_target_tests.cpp"], candidate_includes,
                  (), " actual enrollment candidate target groups")
            entropy_fixture = ROOT / "tests/host/fixtures/enrollment_candidate_entropy_admission"
            suite("enrollment_candidate_entropy_admission_tests", [*candidate_sources,
                  candidate_target / "app_main.cpp", entropy_fixture / "entropy_admission_stub.cpp",
                  ROOT / "tests/host/enrollment_candidate_entropy_admission_tests.cpp"],
                  [entropy_fixture, *candidate_includes], ("sodium_init",),
                  " actual enrollment candidate entropy admission groups")
            suite("enrollment_candidate_startup_diagnostics_tests", [*candidate_sources,
                  candidate_target / "app_main.cpp", entropy_fixture / "entropy_admission_stub.cpp",
                  ROOT / "tests/host/enrollment_candidate_entropy_admission_tests.cpp"],
                  [entropy_fixture, *candidate_includes], ("sodium_init",),
                  " actual enrollment candidate entropy admission groups",
                  defines=("-DOT_CANDIDATE_STARTUP_DIAGNOSTICS=1",))
            suite("enrollment_commit_coordinator_tests", [*common, ROOT / "tests/host/enrollment_commit_coordinator_tests.cpp"],
                  base, (), " enrollment commit journal groups")
            suite("enrollment_identity_store_tests", [*common, ROOT / "tests/host/enrollment_identity_store_tests.cpp"],
                  base, ("crypto_sign_seed_keypair",), " identity store groups")
            suite("heltec_enrollment_identity_owner_tests", [*common, pairing_reset_stub,
                  ROOT / "tests/host/heltec_enrollment_identity_owner_tests.cpp",
                  ROOT / "firmware/components/identity/src/group_roster.cpp",
                  *[ROOT / "firmware/targets/heltec_v4_bench/main" / name for name in
                    ("heltec_enrollment_identity_owner.cpp", "heltec_group_roster_identity.cpp",
                     "enrollment_identity_nvs_storage.cpp", "heltec_v4_factory_reset_storage.cpp")]],
                  [*base, ROOT / "tests/host/fixtures/identity_nvs", ROOT / "firmware/targets/heltec_v4_bench/main",
                   *[ROOT / "firmware/components" / name / "include" for name in
                     ("companion", "identity", "radio", "protocol", "location", "time")]],
                  (), " actual retained identity owner groups", cases=("boot-and-sign", "roster-handoff", "roster-early-handoff"))
            # D-396: the identity a board without a screen makes at its first start.
            # I-515: with the board's real ot_state storage and its readers.
            suite("first_enrollment_identity_tests", [*common,
                  ROOT / "tests/host/first_enrollment_identity_tests.cpp",
                  ROOT / "firmware/targets/heltec_v4_bench/main/pairing_nvs_storage.cpp",
                  ROOT / "firmware/components/companion/src/direct_conversation_owner.cpp",
                  ROOT / "firmware/components/persistence/src/configuration_store.cpp",
                  *[ROOT / "firmware/components/delivery/src" / name for name in
                    ("group_message_numbers.cpp", "group_receive_state.cpp", "group_kept_inbox.cpp",
                     "group_kept_outbox.cpp", "server_direct_areas.cpp", "group_inbox.cpp", "group_frame.cpp")],
                  ROOT / "firmware/components/identity/src/group_roster.cpp",
                  ROOT / "firmware/components/companion/src/device_factory_reset_executor.cpp",
                  *[ROOT / "firmware/targets/heltec_v4_bench/main" / name for name in
                    ("first_enrollment_identity.cpp", "heltec_enrollment_identity_owner.cpp",
                     "heltec_group_roster_identity.cpp", "enrollment_identity_nvs_storage.cpp",
                     "heltec_v4_factory_reset_storage.cpp")]],
                  [*base, ROOT / "tests/host/fixtures/identity_nvs", ROOT / "tests/host/f5_pairing_nvs_stubs",
                   ROOT / "firmware/targets/heltec_v4_bench/main",
                   *[ROOT / "firmware/components" / name / "include" for name in
                     ("companion", "identity", "radio", "protocol", "location", "time", "delivery")]],
                  (), " first-start identity groups")
            # I-397: the QR group join over the radio (Noise XK, admission,
            # confirmation, receipts, staged pair keys), real pinned libsodium
            # and its Ed25519 points, as f5_rekey_status_ci.py --suite qr-join.
            suite("group_qr_join_conversation_tests",
                  [ROOT / "firmware/components/identity/src/group_roster.cpp",
                   ROOT / "firmware/components/identity/src/group_qr_invite.cpp",
                   ROOT / "firmware/components/identity/src/group_pair.cpp",
                   ROOT / "firmware/components/identity/src/durable_group_roster.cpp",
                   ROOT / "firmware/components/persistence/src/group_pair_index.cpp",
                   ROOT / "firmware/components/persistence/src/configuration_store.cpp",
                   ROOT / "firmware/components/persistence/src/group_qr_receipts.cpp",
                   ROOT / "tests/host/group_qr_join_conversation_tests.cpp"],
                  [*base, ROOT / "firmware/components/identity/include", ROOT / "firmware/components/companion/include",
                   ROOT / "firmware/components/protocol/include"],
                  (), " QR join conversation groups (pinned libsodium)", defines=("-DOPENTRAIL_QR_REAL_CRYPTO=1",))
            # OT-0651: groups nearby and request to join, then the same suite
            # with each security check removed in turn (it must fail each time).
            nearby_sources = [ROOT / "firmware/components" / name for name in (
                "companion/src/group_nearby.cpp", "companion/src/group_nearby_crypto.cpp",
                "companion/src/discovery_tokens.cpp", "companion/src/discovery_owner.cpp",
                "identity/src/group_qr_invite.cpp", "identity/src/group_roster.cpp",
                "identity/src/group_pair.cpp")] + [ROOT / "tests/host/group_nearby_tests.cpp"]
            nearby_includes = [*base, *[ROOT / "firmware/components" / name / "include" for name in
                                        ("companion", "identity", "protocol")]]
            suite("group_nearby_tests", nearby_sources, nearby_includes, (), " groups nearby scenario groups",
                  defines=('-DGROUP_NEARBY_VECTORS="' + (ROOT / "tests/fixtures/group_nearby_v1.tsv").as_posix() + '"',))

            # Whole boards: the phone commands, the group owner and the join.
            board_sources = [ROOT / "firmware/components" / name for name in (
                "companion/src/group_nearby.cpp", "companion/src/group_nearby_crypto.cpp",
                "companion/src/group_nearby_board.cpp", "companion/src/group_nearby_removed.cpp",
                "companion/src/companion_group_nearby_configuration.cpp",
                "companion/src/companion_group_owner.cpp", "companion/src/discovery_tokens.cpp",
                "companion/src/discovery_owner.cpp", "companion/src/companion_configuration_codec.cpp",
                "companion/src/companion_direct_configuration.cpp", "companion/src/companion_public_profile_codec.cpp",
                "companion/src/companion_confirmation_codec.cpp", "companion/src/companion_device_name_codec.cpp",
                "companion/src/companion_device_name_owner.cpp", "identity/src/group_qr_invite.cpp",
                "identity/src/group_roster.cpp", "identity/src/group_pair.cpp", "identity/src/durable_group_roster.cpp",
                "persistence/src/group_pair_index.cpp", "persistence/src/group_join_claims.cpp",
                "persistence/src/configuration_store.cpp", "gateway/src/gateway_commands.cpp",
                "gateway/src/gateway_group_port.cpp",
                "gateway/src/gateway_join_port.cpp")] + [ROOT / "tests/host/group_nearby_board_tests.cpp"]
            board_includes = [*base, *[ROOT / "firmware/components" / name / "include" for name in
                                       ("companion", "identity", "protocol", "time", "radio", "location", "delivery",
                                        "gateway")],
                              # A changed copy lies elsewhere and still needs the source's own header.
                              ROOT / "firmware/components/gateway/src"]
            board_defines = ("-DOPENTRAIL_GROUPS_NEARBY=1",)
            suite("companion_group_nearby_vectors_tests",
                  [f5_components / "companion/src/companion_group_nearby_configuration.cpp",
                   ROOT / "tests/host/companion_group_nearby_vectors_tests.cpp"], board_includes, (),
                  " groups nearby command vectors", arguments=(ROOT / "tests/fixtures/companion_group_nearby_v1.tsv",))
            suite("group_nearby_board_tests", board_sources, board_includes, (), " groups nearby board scenario groups",
                  defines=board_defines)

            def without_check(suite_name, sources, include_dirs, defines=()):
                def build(original, mutated, name):
                    obj, exe = mutated.with_suffix(".o"), mutated.with_suffix(".exe")
                    units = [obj if source == original else output / suite_name / f"unit-{i}.o"
                             for i, source in enumerate(sources)]
                    for command in ([cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", *flags, *defines,
                                     *includes([*shared_includes, *include_dirs]), "-c", mutated, "-o", obj],
                                    [cxx, "-Wl,--gc-sections", *crypto_objects, *units, "-o", exe]):
                        dependencies.subprocess.run([str(part) for part in command], env=env, check=True,
                                                    capture_output=True, timeout=180)
                    return exe
                return build
            removed = group_nearby_mutants.run(
                output / "group_nearby_mutants", without_check("group_nearby_tests", nearby_sources, nearby_includes),
                workers=4, env=env)
            removed.update(group_nearby_mutants.run(
                output / "group_nearby_board_mutants",
                without_check("group_nearby_board_tests", board_sources, board_includes, board_defines),
                workers=4, mutants=group_nearby_mutants.BOARD_MUTANTS, env=env))
            result["suites"]["group_nearby_mutants"] = {"cases": removed}
            print(f"PASS {len(removed)} removed security checks each fail the groups nearby suites", flush=True)
            suite("enrollment_possession_proof_tests", [*common, ROOT / "tests/host/enrollment_possession_proof_tests.cpp"],
                  base, (), " enrollment possession:")
            suite("product_enrollment_activation_tests", [*common, ROOT / "tests/host/product_enrollment_activation_tests.cpp"],
                  base, (), " product enrollment activation groups")
            suite("enrollment_binding_store_tests", [*common, ROOT / "tests/host/enrollment_binding_store_tests.cpp"],
                  base, (), " enrollment binding store groups")
            suite("enrollment_retained_state_tests", [*common, ROOT / "tests/host/enrollment_retained_state_tests.cpp"],
                  base, (), " retained state groups")
            suite("product_enrollment_rekey_tests", [*common, ROOT / "tests/host/product_enrollment_rekey_tests.cpp"],
                  base, (), " product enrollment rekey groups")
            suite("product_enrollment_authority_tests", [*common, ROOT / "tests/host/product_enrollment_authority_tests.cpp"],
                  base, (), " product enrollment authority groups")
            suite("enrollment_evidence_store_tests", [*common, ROOT / "tests/host/enrollment_evidence_store_tests.cpp"],
                  base, (), " enrollment evidence store groups")
            suite("provisioned_peer_endpoint_tests", [*common, ROOT / "tests/host/provisioned_peer_endpoint_tests.cpp"],
                  base, (), " provisioned peer endpoint groups")
            suite("evaluation_storage_bank_tests", [ROOT / "tests/host/evaluation_storage_bank_tests.cpp"],
                  base, (), " evaluation storage bank groups")
            enrolled_includes = [*base, ROOT / "firmware/components/companion/include",
                ROOT / "firmware/components/protocol/include", ROOT / "firmware/components/radio/include",
                ROOT / "firmware/components/radio/test_support"]
            radio_sources = [ROOT / "firmware/components/protocol/src/packet_codec.cpp",
                             ROOT / "firmware/components/radio/test_support/fake_radio_transport.cpp"]
            suite("session_generation_storage_tests", [*common, ROOT / "tests/host/session_generation_storage_tests.cpp"],
                  base, (), " session generation storage groups")
            suite("enrolled_peer_transport_tests", [*common, *radio_sources, ROOT / "tests/host/enrolled_peer_transport_tests.cpp"],
                  enrolled_includes, (), " enrolled peer transport groups")
            nvs_includes = [*base, ROOT / "tests/host/fixtures/security_eval_nvs",
                            ROOT / "firmware/targets/heltec_v4_enrolled_eval/main"]
            suite("enrolled_nvs_backend_tests", [*common, ROOT / "tests/host/enrolled_nvs_backend_tests.cpp"],
                  nvs_includes, (), " enrolled NVS backend groups")
            suite("enrolled_nvs_session_tests", [*common, ROOT / "tests/host/enrolled_nvs_session_tests.cpp"],
                  nvs_includes, (), " enrolled NVS session groups")
            suite("enrolled_radio_driver_tests", [ROOT / "tests/host/enrolled_radio_driver_tests.cpp",
                  ROOT / "firmware/targets/heltec_v4_enrolled_eval/main/enrolled_radio_driver.cpp"],
                  [ROOT / "tests/host/pair_radio_driver_stubs", *nvs_includes,
                   ROOT / "firmware/components/radio/include"], (), " enrolled radio driver groups")
            diagnostic_exe = suite("enrolled_diagnostics_tests", [ROOT / "tests/host/enrolled_diagnostics_tests.cpp",
                  ROOT / "firmware/targets/heltec_v4_enrolled_eval/main/enrolled_radio_driver.cpp"],
                  [ROOT / "tests/host/pair_radio_driver_stubs", *nvs_includes,
                   ROOT / "firmware/components/radio/include"], (), " enrolled diagnostics groups")
            suite("companion_status_bridge_tests", [*common, ROOT / "tests/host/companion_status_bridge_tests.cpp"],
                  enrolled_includes, (), " companion status bridge groups")
            enrolled_exe = suite("enrolled_bench_session_tests", [*common, *radio_sources,
                  ROOT / "tests/host/enrolled_bench_session_tests.cpp"], enrolled_includes,
                  (), " enrolled bench session groups")
            suite("enrolled_completion_composed_tests", [*common, *radio_sources,
                  ROOT / "tests/host/enrolled_completion_composed_tests.cpp",
                  ROOT / "firmware/targets/heltec_v4_enrolled_eval/main/enrolled_radio_driver.cpp"],
                  [ROOT / "tests/host/pair_radio_driver_stubs", *nvs_includes, *enrolled_includes],
                  (), " enrolled completion composition groups")
            suite("security_peer_traffic_tests", [*common, ROOT / "tests/host/security_peer_traffic_tests.cpp"],
                  base, (), " peer traffic groups")
            suite("security_endpoint_record_tests", [*common, ROOT / "tests/host/security_endpoint_record_tests.cpp"],
                  base, (), " guarded endpoint record groups")
            suite("security_independent_transport_tests",
                  [*common, ROOT / "tests/host/security_independent_transport_tests.cpp",
                   ROOT / "firmware/components/protocol/src/packet_codec.cpp",
                   ROOT / "firmware/components/radio/test_support/fake_radio_transport.cpp"],
                  [*base, ROOT / "firmware/components/radio/include",
                   ROOT / "firmware/components/radio/test_support", ROOT / "firmware/components/protocol/include"],
                  (), " independent transport groups")
            suite("pair_radio_session_tests",
                  [*common, ROOT / "tests/host/pair_radio_session_tests.cpp",
                   ROOT / "firmware/components/protocol/src/packet_codec.cpp",
                   ROOT / "firmware/components/radio/test_support/fake_radio_transport.cpp"],
                  [*base, ROOT / "firmware/components/radio/include",
                   ROOT / "firmware/components/radio/test_support", ROOT / "firmware/components/protocol/include"],
                  (), " radio pair session groups")
            suite("pair_radio_driver_tests",
                  [ROOT / "tests/host/pair_radio_driver_tests.cpp",
                   ROOT / "firmware/targets/heltec_v4_pair_radio_eval/main/pair_radio_driver.cpp"],
                  [ROOT / "tests/host/pair_radio_driver_stubs",
                   ROOT / "firmware/targets/heltec_v4_pair_radio_eval/main",
                   ROOT / "firmware/components/radio/include", *base],
                  (), " radio driver groups")
            pair_exe = suite("pair_bench_session_tests", [*common, ROOT / "tests/host/pair_bench_session_tests.cpp"],
                             base, (), " pair bench session groups")
            pair_target = ROOT / "firmware/targets/heltec_v4_pair_eval/main"
            entropy_target = ROOT / "firmware/targets/heltec_v4_security_eval/main"
            bench_target = ROOT / "firmware/targets/heltec_v4_bench/main"
            startup_sources = [*common, pair_target / "app_main.cpp", entropy_target / "entropy_runtime.cpp",
                bench_target / "heltec_v4_secure_random.cpp",
                ROOT / "firmware/components/security/src/serialized_secure_random.cpp",
                ROOT / "firmware/components/persistence/src/persistent_storage_kv.cpp",
                ROOT / "tests/host/pair_target_startup_tests.cpp"]
            startup_cases = ("happy usb_install nvs_init display_init button_init boot_open role_open tx_open rx_open "
                "tx_blank_read tx_blank_retained rx_blank_read rx_blank_retained entropy_not_idle entropy_init "
                "entropy_enable entropy_readiness sodium_init authority ready_send session_tick usb_read "
                "session_command invalid_control line_overflow prehello_noise prehello_init prehello_budget prehello_diag_budget prehello_boundary").split()
            suite("pair_target_startup_tests", startup_sources,
                  [ROOT / "tests/host/pair_target_startup_stubs", pair_target, entropy_target, bench_target, *base],
                  ["sodium_init"], " actual pair startup groups", startup_cases)
            suite("pair_radio_target_startup_tests",
                  [*startup_sources, ROOT / "firmware/components/protocol/src/packet_codec.cpp"],
                  [ROOT / "tests/host/pair_radio_startup_stubs", ROOT / "tests/host/pair_target_startup_stubs",
                   pair_target, entropy_target, bench_target, ROOT / "firmware/components/radio/include",
                   ROOT / "firmware/components/protocol/include", *base],
                  ["sodium_init"], " actual pair startup groups", startup_cases, ["-DOT_PAIR_RADIO_EVAL=1"])
        else:
            # Python-only parts build nothing; the three suites that need these
            # executables run in the native part.
            enrolled_exe = diagnostic_exe = pair_exe = None
        for name, extra in (("enrolled_pair_bridge_tests", ["--node-exe", enrolled_exe, "--diagnostic-exe", diagnostic_exe]),
                            ("enrolled_trace_capture_tests", ["--diagnostic-exe", diagnostic_exe]),
                            ("enrollment_candidate_usb_client_tests", []),
                            ("enrollment_candidate_controller_tests", []),
                            ("enrollment_candidate_custody_tests", []),
                            ("enrollment_candidate_rom_adapter_tests", []),
                            ("enrollment_candidate_budget_adoption_tests", []),
                            ("enrollment_candidate_operator_tests", []),
                            ("enrollment_candidate_runtime_tests", []),
                            ("enrollment_candidate_runner_tests", []),
                            ("enrollment_candidate_original_capture_tests", []),
                            ("enrollment_candidate_capture_runner_tests", []),
                            ("enrollment_candidate_private_view_tests", []),
                            ("enrollment_candidate_interactive_launch_tests", []),
                            ("enrollment_candidate_predevice_resume_tests", []),
                            ("factory_reset_target_composition_tests", []),
                            ("enrolled_confirmation_trial_tests", []),
                            ("enrolled_trial_operator_tests", []),
                            ("enrolled_target_pacing_tests", []),
                            ("pair_bench_bridge_tests", ["--node-exe", pair_exe]),
                            ("pair_confirmation_trial_tests", []),
                            ("pair_trial_operator_tests", []), ("pair_radio_driver_source_tests", [])):
            loop_names.append(name)
            if not selected(name):
                continue
            path = ROOT / "tests/host" / (name + ".py")
            if name == "enrollment_candidate_custody_tests":
                need(not extra, "custody_test_extra_arguments_refused")
                result["suites"][name] = custody_suite(commands, path, env)
            elif name in ("enrollment_candidate_capture_runner_tests",
                          "enrollment_candidate_predevice_resume_tests"):
                need(not extra, "grouped_test_extra_arguments_refused")
                # Each capture runner half takes about 260 s on an idle PC.
                timeout = 900 if name == "enrollment_candidate_capture_runner_tests" else 90
                for index, selectors in enumerate(unittest_groups(path, 2, name), 1):
                    sibling = f"{name}_part{index}"
                    completed = commands.run([sys.executable, "-X", "utf8", "-B", path, *selectors],
                                             env=env, check=True, timeout=timeout)
                    result["suites"][sibling] = {
                        "output": (completed.stdout + completed.stderr).strip(),
                        "result": "passed", "tests": selectors, "timeout_seconds": timeout}
                    print(sibling + " passed", flush=True)
                continue
            else:
                completed = commands.run([sys.executable, "-X", "utf8", "-B", path, *extra],
                    env=env, check=True, timeout={"enrollment_candidate_budget_adoption_tests": 600,
                             "enrollment_candidate_runner_tests": 600,
                             # 55 timing-based cases: about 45 s idle, over 90 s on a loaded PC.
                             "enrollment_candidate_operator_tests": 300,
                             # I-421: timed out at 90 s on loaded CI runners (#511, #517).
                             "enrollment_candidate_runtime_tests": 300}.get(name, 90))
                result["suites"][name] = {"output": (completed.stdout + completed.stderr).strip(),
                                          "result": "passed"}
            print(name + " passed", flush=True)
        if native:
            stubs = ROOT / "tests/host/security_invitation_target_stubs"
            target_common = [ROOT / "firmware/components" / name for name in
                ("persistence/src/persistent_storage_kv.cpp", "persistence/src/outbound_counter_lease_store.cpp", "security/src/aead_nonce.cpp")]
            for kind in ("invitation", "confirmation"):
                target = ROOT / "firmware/targets" / ("heltec_v4_" + kind + "_eval") / "main"
                more = [stubs, target, ROOT / "firmware/targets/heltec_v4_security_receipt_sync/main",
                        ROOT / "firmware/targets/heltec_v4_security_policy_eval/main", *base,
                        ROOT / "firmware/components/security_diagnostics/include"]
                wraps = ["sodium_init", "sodium_memzero"]
                if kind == "confirmation":
                    wraps += ["crypto_aead_chacha20poly1305_ietf_encrypt", "crypto_aead_chacha20poly1305_ietf_decrypt"]
                name = "security_" + kind + "_target_tests"
                suite(name, [*target_common, target / "app_main.cpp", ROOT / "tests/host" / (name + ".cpp")],
                      more, wraps, " actual " + kind + " target groups")
            target = ROOT / "firmware/targets/heltec_v4_bench/main"
            backend = [target / name for name in ("confirmation_evaluation_backend.cpp", "confirmation_nonowning_entropy.cpp", "heltec_v4_secure_random.cpp")]
            backend += [ROOT / "firmware/components" / name for name in ("security/src/serialized_secure_random.cpp", "persistence/src/persistent_storage_kv.cpp", "companion/src/companion_device_name_owner.cpp")]
            suite("security_confirmation_ble_backend_tests",
                  [*common, *backend, ROOT / "tests/host/security_confirmation_ble_backend_tests.cpp"],
                  [ROOT / "tests/host/security_confirmation_ble_stubs", stubs, target, *base,
                   ROOT / "firmware/components/companion/include", ROOT / "firmware/components/time/include"],
                  ["sodium_init", "ot_noise_xk_split", "crypto_aead_chacha20poly1305_ietf_encrypt", "crypto_aead_chacha20poly1305_ietf_decrypt"],
                  " actual protected confirmation backend groups")
        parts = (*NATIVE_PYTHON, *PYTHON_A, *PYTHON_B)
        need(len(parts) == len(set(parts)) and sorted(parts) == sorted(loop_names), "part_coverage_incomplete")
        need(before == {name: pin(Path(name)) for name in before}, "source_changed_during_test")
        result["source_pins"] = {Path(name).relative_to(ROOT).as_posix(): value for name, value in before.items()}
        result["result"] = "passed"
    except Exception as error:
        result["error"] = type(error).__name__ + ": " + str(error)
        raise
    finally:
        (output / "result.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-root", type=Path, required=True)
    parser.add_argument("--cached-component", type=Path,
                        help="Use an existing expanded component after exact 733-file verification, without network I/O")
    parser.add_argument("--part", choices=PARTS, default="all",
                        help="Run one CI part; the default runs the whole matrix in one process")
    args = parser.parse_args()
    run(args.output_root, args.cached_component, args.part)
