#!/usr/bin/env python3
"""Fail-closed source admission for the experimental Heltec V4 target."""

from __future__ import annotations

import csv
import hashlib
import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware" / "targets" / "heltec_v4_bench"
CONTRACT = TARGET / "target-contract.json"
PHYSICAL_FLASH_PLAN = TARGET / "physical-flash-plan.json"
OLED_STARTUP_FLASH_PLAN = TARGET / "oled-startup-flash-plan.json"
PROTECTED_STORAGE_CANDIDATE_PARTITIONS = (
    TARGET / "protected-storage-partitions.candidate.csv")
PROTECTED_STORAGE_PROVISIONING_PLAN = TARGET / "protected-storage-provisioning-plan.json"
SOURCE = TARGET / "main" / "app_main.cpp"
SELF_CHECK = TARGET / "main" / "companion_boot_self_check.cpp"
NIMBLE_GATT = TARGET / "main" / "companion_nimble_gatt.cpp"
NIMBLE_RUNTIME = TARGET / "main" / "companion_nimble_runtime.cpp"
V1_HELTEC_ADAPTER_HEADER = (
    TARGET / "main" / "companion_v1_heltec_adapters.hpp")
V1_HELTEC_ADAPTER = (
    TARGET / "main" / "companion_v1_heltec_adapters.cpp")
V1_BOND_OWNER_HEADER = (
    ROOT / "firmware" / "components" / "companion" / "include" /
    "opentrail" / "companion_v1_bond_owner.hpp")
V1_BOND_OWNER = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_v1_bond_owner.cpp")
ANDROID_TERMINATION_POLICY = (
    ROOT / "android" / "app" / "src" / "debug" / "kotlin" / "io" /
    "github" / "nbjelanovic" / "otclient" /
    "PublicLinkAutomaticTerminationPolicy.kt")
ANDROID_TERMINATION_INSTRUMENTATION = (
    ROOT / "android" / "app" / "src" / "androidTest" / "kotlin" / "io" /
    "github" / "nbjelanovic" / "otclient" /
    "PublicLinkProbeInstrumentation.kt")
ANDROID_APP_BUILD = ROOT / "android" / "app" / "build.gradle.kts"
ANDROID_GATT_FACADE = (
    ROOT / "android" / "app" / "src" / "main" / "kotlin" / "io" /
    "github" / "nbjelanovic" / "otclient" / "AndroidBluetoothGattFacade.kt")
ANDROID_BLE_RUNTIME = (
    ROOT / "android" / "app" / "src" / "main" / "kotlin" / "io" /
    "github" / "nbjelanovic" / "otclient" / "BleCompanionRuntime.kt")
ANDROID_BLE_PLATFORM_POLICY = (
    ROOT / "android" / "app" / "src" / "main" / "kotlin" / "io" /
    "github" / "nbjelanovic" / "otclient" / "AndroidBlePlatformPolicy.kt")
BLE_RUNTIME_OWNER = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_ble_runtime_owner.cpp"
)
GATT_SESSION = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_gatt_session.cpp"
)
GATT_AUTHORIZATION = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_gatt_authorization.cpp"
)
GATT_AUTHORIZATION_ADAPTER = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_gatt_authorization_adapter.cpp"
)
AUTHORIZATION_PERSISTENCE = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_authorization_persistence.cpp"
)
AUTHORIZATION_STORAGE = TARGET / "main" / "companion_authorization_storage.cpp"
AUTHORIZATION_NVS_BACKEND_HEADER = (
    TARGET / "main" / "companion_authorization_nvs_backend.hpp")
AUTHORIZATION_NVS_BACKEND = (
    TARGET / "main" / "companion_authorization_nvs_backend.cpp")
AUTHORIZATION_NVS_CONTEXT_HEADER = (
    TARGET / "main" / "companion_authorization_nvs_context.hpp")
AUTHORIZATION_NVS_CONTEXT = (
    TARGET / "main" / "companion_authorization_nvs_context.cpp")
PROTECTED_ROOT_KEY_ROSTER_HEADER = (
    TARGET / "main" / "companion_protected_root_key_roster_adapter.hpp")
PROTECTED_ROOT_KEY_ROSTER = (
    TARGET / "main" / "companion_protected_root_key_roster_adapter.cpp")
PROTECTED_ROOT_CONFIGURATION_SECURITY_HEADER = (
    TARGET / "main" /
    "companion_protected_root_configuration_security_adapter.hpp")
PROTECTED_ROOT_CONFIGURATION_SECURITY = (
    TARGET / "main" /
    "companion_protected_root_configuration_security_adapter.cpp")
MAIN_CMAKE = TARGET / "main" / "CMakeLists.txt"
COMPANION_SOURCES = (
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_protocol.cpp",
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_semantics.cpp",
    ROOT / "firmware" / "components" / "companion" / "src" /
    "companion_request_coordinator.cpp",
)
DEFAULTS = TARGET / "sdkconfig.defaults"
PARTITIONS = TARGET / "partitions.csv"
BUILD_SCRIPT = ROOT / "tools" / "Build-HeltecV4BenchTarget.ps1"
DISPLAY_OWNER_HEADER = TARGET / "main" / "heltec_startup_display.hpp"
DISPLAY_OWNER = TARGET / "main" / "heltec_startup_display.cpp"
BATTERY_HEADER = TARGET / "main" / "heltec_v4_battery.hpp"
BATTERY_SOURCE = TARGET / "main" / "heltec_v4_battery.cpp"
GNSS_HEADER = TARGET / "main" / "heltec_v4_gnss.hpp"
GNSS_SOURCE = TARGET / "main" / "heltec_v4_gnss.cpp"
FACTORY_RESET_INPUT_HEADER = (
    TARGET / "main" / "heltec_v4_factory_reset_input.hpp")
FACTORY_RESET_INPUT_SOURCE = (
    TARGET / "main" / "heltec_v4_factory_reset_input.cpp")
FACTORY_RESET_STORAGE_HEADER = (
    TARGET / "main" / "heltec_v4_factory_reset_storage.hpp")
FACTORY_RESET_STORAGE_SOURCE = (
    TARGET / "main" / "heltec_v4_factory_reset_storage.cpp")
RESET_RECEIPT_HEADER = (
    ROOT / "firmware" / "components" / "companion" / "include" /
    "opentrail" / "companion_reset_receipt.hpp")
PAIRING_WINDOW_HEADER = (
    ROOT / "firmware" / "components" / "companion" / "include" /
    "opentrail" / "companion_pairing_window.hpp")
SECURE_RANDOM_HEADER = TARGET / "main" / "heltec_v4_secure_random.hpp"
SECURE_RANDOM_SOURCE = TARGET / "main" / "heltec_v4_secure_random.cpp"
DISPLAY_ADAPTER_HEADER = TARGET / "main" / "heltec_v4_oled.hpp"
DISPLAY_ADAPTER = TARGET / "main" / "heltec_v4_oled.cpp"
DISPLAY_LOGO = TARGET / "main" / "trail_startup_logo.hpp"
COMPACT_FOOTER_HEADER = (
    ROOT / "firmware" / "components" / "ui" / "include" / "opentrail" /
    "compact_status_footer.hpp")
COMPACT_FOOTER = (
    ROOT / "firmware" / "components" / "ui" / "src" /
    "compact_status_footer.cpp")


def require(condition: bool, message: str) -> None:
    if not condition:
        raise AssertionError(message)


def without_lora_link_test(source: str) -> str:
    # V1 F5 step R1 (D-075): LoRa code in an application source is admitted only
    # inside blocks with the exact Link Test or one of the exact phone-test
    # guards and close with "#endif". Anything else mentioning these flags
    # (#ifdef, #else, #elif, extended conditions such as "|| 1") and any nested
    # conditional inside a block is refused, so the remaining text is exactly
    # what a normal build compiles and every original check still applies to it.
    # A11 step 1: the radio runtime blocks are guarded by OPENTRAIL_RADIO_RUNTIME
    # (Link Test or V1 production) under the same exact-block rule.
    # D-374: the gateway build (radio runtime plus the dev-0 link) the same way.
    # OT-0658: groups nearby the same way, and as the only block allowed inside
    # another one: exactly its guard, itself without a branch or a deeper block.
    nested_guard = "#if OPENTRAIL_GROUPS_NEARBY"
    flags = ("OPENTRAIL_LORA_LINK_TEST", "OPENTRAIL_RADIO_RUNTIME", "OPENTRAIL_LORA_F7_PHONE_TEST",
             "OPENTRAIL_LORA_F6_PHONE_TEST", "OPENTRAIL_GATEWAY", "OPENTRAIL_GROUPS_NEARBY")
    guards = {f"#if {flag}" for flag in flags}
    guards.add("#if OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST")
    kept, inside, nested = [], False, False
    for line in source.splitlines(keepends=True):
        directive = line.strip()
        if not inside:
            if directive in guards:
                inside, opened = True, directive
                continue
            require(all(flag not in line for flag in flags),
                    "LoRa link test flag used outside an exact opt-in block")
            kept.append(line)
            continue
        if directive == nested_guard and not nested and opened != nested_guard:
            nested = True
            continue
        require(not directive.startswith(("#if", "#else", "#elif")),
                "LoRa link test blocks must not nest or branch")
        if nested and directive.startswith("#endif"):
            nested = False
            continue
        if directive.startswith("#endif"):
            inside = False
    require(not inside, "LoRa link test block not closed")
    return "".join(kept)


def without_groups_nearby(source: str) -> str:
    # OT-0658: what every build without groups nearby compiles. The exact-text
    # checks of the V1 radio paths apply to this.
    guard = r"^[ ]*#if OPENTRAIL_GROUPS_NEARBY[ ]*\n(?:(?![ ]*#(?:if|el)).*\n)*?[ ]*#endif\b.*\n"
    kept = re.sub(guard, "", source, flags=re.MULTILINE)
    require("OPENTRAIL_GROUPS_NEARBY" not in kept, "groups nearby must stand in exact blocks of its own")
    return kept


def test_lora_link_test_filter() -> None:
    # Review F6 regressions: both bypasses Codex demonstrated must be refused.
    plain = "a\n#if OPENTRAIL_LORA_LINK_TEST\nRadioLib x;\n#endif\nb\n"
    require(without_lora_link_test(plain) == "a\nb\n", "exact opt-in block must be removed")
    phone = plain.replace("OPENTRAIL_LORA_LINK_TEST", "OPENTRAIL_LORA_F7_PHONE_TEST")
    require(without_lora_link_test(phone) == "a\nb\n", "exact phone test block must be removed")
    combined = phone.replace("OPENTRAIL_LORA_F7_PHONE_TEST",
                             "OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST")
    require(without_lora_link_test(combined) == "a\nb\n", "exact shared phone test block must be removed")
    nested = "a\n#if OPENTRAIL_RADIO_RUNTIME\nx\n#if OPENTRAIL_GROUPS_NEARBY\ny\n#endif\nz\n#endif\nb\n"
    require(without_lora_link_test(nested) == "a\nb\n", "the exact groups nearby block may stand inside another block")
    require(without_groups_nearby(nested) == nested.replace("#if OPENTRAIL_GROUPS_NEARBY\ny\n#endif\n", ""),
            "exactly the groups nearby block must be removed")
    for bypass in (
        nested.replace("GROUPS_NEARBY", "GROUPS_NEARBY || 1"),
        nested.replace("\ny\n", "\ny\n#else\nw\n"),
        nested.replace("\ny\n", "\n#if 1\ny\n#endif\n"),
        nested.replace("\ny\n", "\n#if OPENTRAIL_GROUPS_NEARBY\ny\n#endif\n"),
        combined.replace("OPENTRAIL_LORA_F6_PHONE_TEST", "OPENTRAIL_LORA_F6_PHONE_TEST || 1"),
        "#if OPENTRAIL_LORA_LINK_TEST\nx\n#else\nRadioLib y;\n#endif\n",
        "#if OPENTRAIL_LORA_LINK_TEST || 1\nSX126 z;\n#endif\n",
        "#ifdef OPENTRAIL_LORA_LINK_TEST\nSX126 z;\n#endif\n",
        "#if OPENTRAIL_LORA_LINK_TEST\n#if 1\nx\n#endif\n#endif\n",
        "#if OPENTRAIL_LORA_LINK_TEST\nx\n#elif 1\nRadioLib y;\n#endif\n",
        "#if OPENTRAIL_LORA_LINK_TEST\nx\n",
    ):
        try:
            without_lora_link_test(bypass)
        except AssertionError:
            continue
        raise AssertionError(f"LoRa filter accepted a bypass: {bypass!r}")
    # Review F1: with the radio enabled, the product build must use the pinned
    # bounded RadioLib generator and replace exactly its two translation units.
    root_cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    for needle in ('tools/pair_radio_driver_source.py"',
                   'NOT OPENTRAIL_RADIO_REPLACED EQUAL 2',
                   'set_property(TARGET ${OPENTRAIL_RADIO_TARGET} PROPERTY SOURCES "${OPENTRAIL_RADIO_NEW_SOURCES}")'):
        require(needle in root_cmake, f"bounded RadioLib substitution missing: {needle}")


def admitted_target_sources(cmake: str) -> list[str]:
    # OT-216 adds one ordinary codec plus seven strictly opt-in source units.
    root_cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    require('option(OPENTRAIL_CONFIRMATION_EVALUATION "Enable OT216 protected BLE confirmation evaluation" OFF)' in root_cmake,
            "confirmation evaluation must remain default OFF")
    config = (TARGET / "main/confirmation_evaluation_config.hpp").read_text(encoding="utf-8")
    require("#ifndef OPENTRAIL_CONFIRMATION_EVALUATION\n#define OPENTRAIL_CONFIRMATION_EVALUATION 0\n#endif" in config,
            "unconfigured sources must default to ordinary composition")
    evaluation, ordinary = cmake.split("endif()", 1)
    expected_evaluation = {
        "confirmation_evaluation_backend.cpp",
        "confirmation_nonowning_entropy.cpp",
        "${OPENTRAIL_CONFIRMATION_ADAPTER}/noise_xk_libsodium.c",
        "${OPENTRAIL_COMPONENT_ROOT}/security/src/serialized_secure_random.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/security/src/aead_nonce.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/persistent_storage_kv.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/outbound_counter_lease_store.cpp",
    }
    pattern = r'"([^"\n]+\.(?:cpp|c))"'
    evaluation_tokens = re.findall(pattern, evaluation)
    # V1 F5 step R1: the opt-in LoRa link test block adds exactly two sources.
    lora_start = ordinary.index("if(OPENTRAIL_RADIO_RUNTIME)")
    lora_end = ordinary.index("endif()", lora_start) + len("endif()")
    lora_tokens = re.findall(pattern, ordinary[lora_start:lora_end])
    # F5 radio runtime stays opt-in. F8 shares the protected partition in both modes.
    require(set(lora_tokens) == {"heltec_v4_lora.cpp", "${OPENTRAIL_RADIOLIB_HAL}/esp32_radiolib_hal.cpp",
                                 # I-347: the product radio HAL (SPI through one DMA block).
                                 "radio_hal/heltec_v4_radio_hal.cpp",
                                 "board_pairing_runtime.cpp",
                                 "board_messaging_runtime.cpp",
                                 "board_group_join_runtime.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_qr_receipts.cpp",
                                 # F8 member messages (Link Test only).
                                 "board_group_messages_runtime.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_pair_channel.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_member_messenger.cpp",
                                 # I-159 introduced pairs (Link Test only).
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_introduced_pairs.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_pair_records.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_qr_pair_lanes.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_frame.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_inbox.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_receive_state.cpp",
                                 # D-377 (I-465): received group texts kept until collected.
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_kept_inbox.cpp",
                                 # D-377 part 2: sent group texts kept until confirmed.
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_kept_outbox.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_message_numbers.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/protocol/src/packet_v1.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/protocol/src/quick_status_codec.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/direct_conversation_owner.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/direct_text_session.cpp",
                                 # F9 direct conversations (Link Test only, D-232).
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_direct_owner.cpp",
                                 # D-271 approval slots (the phone approves; no button).
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/phone_approval_authority.cpp",
                                 # D-271 checkpoint 2: people nearby (discovery, requests, the board's owner).
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_tokens.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_owner.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_requests.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_board.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/direct_conversation_radio.cpp",
                                 # MeshTrail Repeater: the relay form of chat frames.
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/relay_envelope.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/relay_route.cpp",
                                 "board_direct_runtime.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/delivery_controller.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/location/src/v1_location_frame.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/location/src/v1_location_sharing.cpp",
                                 # D-286 to D-288: sharing kept by the board.
                                 "${OPENTRAIL_COMPONENT_ROOT}/location/src/v1_location_stays_on.cpp",
                                 "companion_location_sharing_storage.cpp",
                                 # D-295: the trusted devices and contacts-only.
                                 "direct_trust_storage.cpp",
                                 # I-538: ended chats that still carry location.
                                 "direct_ended_storage.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_location_owner.cpp",
                                 "${OPENTRAIL_PAIRING_NOISE_ADAPTER}/noise_xk_libsodium.c",
                                 "${OPENTRAIL_COMPONENT_ROOT}/security/src/serialized_secure_random.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/security/src/aead_nonce.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/persistent_storage_kv.cpp",
                                 "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/outbound_counter_lease_store.cpp"} and
            len(lora_tokens) == 46 and ordinary.count("${OPENTRAIL_LORA_SOURCES}") == 1,
            "LoRa link test sources must remain exact and opt-in")
    ordinary = ordinary[:lora_start] + ordinary[lora_end:]
    # Groups nearby (OT-0658) adds exactly its sources, only with its switch.
    nearby_start = ordinary.index("if(OPENTRAIL_RADIO_RUNTIME AND OPENTRAIL_GROUPS_NEARBY)")
    nearby_end = ordinary.index("endif()", nearby_start) + len("endif()")
    require(set(re.findall(pattern, ordinary[nearby_start:nearby_end])) ==
            {"board_group_nearby_runtime.cpp", "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby_crypto.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby_board.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby_removed.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_group_nearby_configuration.cpp"} and
            "list(APPEND OPENTRAIL_LORA_SOURCES" in ordinary[nearby_start:nearby_end],
            "the groups nearby sources must stay exact and behind their switch")
    ordinary = ordinary[:nearby_start] + ordinary[nearby_end:]
    # OT-0713: direct messages with a server the same way.
    direct_start = ordinary.index("if(OPENTRAIL_RADIO_RUNTIME AND OPENTRAIL_SERVER_DIRECT)")
    direct_end = ordinary.index("endif()", direct_start) + len("endif()")
    require(set(re.findall(pattern, ordinary[direct_start:direct_end])) ==
            {"${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_wire.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_store.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/server_direct.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/server_direct_phone.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_server_direct_configuration.cpp"} and
            "list(APPEND OPENTRAIL_LORA_SOURCES" in ordinary[direct_start:direct_end],
            "the direct message sources must stay exact and behind their switch")
    ordinary = ordinary[:direct_start] + ordinary[direct_end:]
    # F12 B12: the power-cut hold adds exactly two sources, only to a Link Test image.
    cut_start = ordinary.index("if(OPENTRAIL_LORA_LINK_TEST AND OPENTRAIL_F12_CUT_TEST)")
    cut_end = ordinary.index("endif()", cut_start) + len("endif()")
    require(set(re.findall(pattern, ordinary[cut_start:cut_end])) ==
            {"f12_cut_hold.cpp", "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/f12_cut_point.cpp"} and
            "list(APPEND OPENTRAIL_LORA_SOURCES" in ordinary[cut_start:cut_end],
            "the F12 power-cut hold sources must stay exact and Link Test only")
    ordinary = ordinary[:cut_start] + ordinary[cut_end:]
    # The server's join commands: inside the gateway build's block, only with groups nearby.
    gateway_joins = ('    if(OPENTRAIL_GROUPS_NEARBY)\n        list(APPEND OPENTRAIL_GATEWAY_SOURCES '
                     '"${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_join_port.cpp")\n    endif()\n')
    require(ordinary.count(gateway_joins) == 1, "the gateway's join source must stay behind both switches")
    ordinary = ordinary.replace(gateway_joins, "")
    # D-374, D-385: the gateway build adds exactly its link sources, only with OPENTRAIL_GATEWAY.
    gateway_start = ordinary.index("if(OPENTRAIL_GATEWAY)")
    gateway_end = ordinary.index("endif()", gateway_start) + len("endif()")
    require(set(re.findall(pattern, ordinary[gateway_start:gateway_end])) ==
            {"gateway_link_runtime.cpp", "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_link_dev0.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_commands.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_group_port.cpp",
             "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_tls.cpp"} and
            "list(APPEND OPENTRAIL_GATEWAY_SOURCES" in ordinary[gateway_start:gateway_end] and
            ordinary.count("${OPENTRAIL_GATEWAY_SOURCES}") == 1,
            "the gateway link sources must stay exact and gateway build only")
    ordinary = ordinary[:gateway_start] + ordinary[gateway_end:]
    # OT-0719: and private texts only with their own switch as well.
    gateway_direct_start = ordinary.index("if(OPENTRAIL_GATEWAY AND OPENTRAIL_SERVER_DIRECT)")
    gateway_direct_end = ordinary.index("endif()", gateway_direct_start) + len("endif()")
    require(re.findall(pattern, ordinary[gateway_direct_start:gateway_direct_end]) ==
            ["${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_direct.cpp"],
            "the gateway's direct message source must stay behind both switches")
    ordinary = ordinary[:gateway_direct_start] + ordinary[gateway_direct_end:]
    # OT-0665, OT-0693: the G3 alone adds the region from its settings file and
    # the serial command into download mode.
    g3_start = ordinary.index('if(OPENTRAIL_BOARD STREQUAL "thinknode_g3")')
    g3_end = ordinary.index("endif()", g3_start) + len("endif()")
    require(re.findall(pattern, ordinary[g3_start:g3_end]) == ["first_region.cpp", "serial_download_mode.cpp"],
            "the G3 sources must stay exact and G3 only")
    ordinary = ordinary[:g3_start] + ordinary[g3_end:]
    # A11 step 4: the virtual-eFuse rehearsal adds exactly the software HMAC.
    rehearsal_start = ordinary.index("if(OPENTRAIL_EFUSE_REHEARSAL)")
    rehearsal_end = ordinary.index("endif()", rehearsal_start) + len("endif()")
    require(re.findall(pattern, ordinary[rehearsal_start:rehearsal_end]) == ["efuse_rehearsal_hmac.cpp"],
            "the rehearsal HMAC must stay exact and rehearsal only")
    ordinary = ordinary[:rehearsal_start] + ordinary[rehearsal_end:]
    ordinary_tokens = re.findall(pattern, ordinary)
    require("if(OPENTRAIL_CONFIRMATION_EVALUATION)" in evaluation and
            set(evaluation_tokens) == expected_evaluation and len(evaluation_tokens) == 7,
            "evaluation source set must remain exact and opt-in")
    group_sources = {
        "pairing_nvs_storage.cpp",
        # OT-0712: the direct message areas, known to every build.
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_areas.cpp",
        "companion_group_runtime.cpp",
        "heltec_group_roster_identity.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_group_owner.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/durable_group_roster.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/group_roster.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/group_pair.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/group_qr_invite.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_pair_index.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_join_claims.cpp",
        # D-179: Stop Trust wipes QR-joined pair keys in every build.
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_qr_pair_keys.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/configuration_store.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_direct_configuration.cpp",
    }
    # D-371: + heltec_board_check.cpp (V4.3 radio hold and the board check, every build).
    # A11 step 3: + usb_update_runtime.cpp and the shared usb_update.cpp (USB update builds).
    # I-515: + first_enrollment_identity.cpp (every build).
    require(len(ordinary_tokens) == 74 and len(set(ordinary_tokens)) == 74 and
            "first_enrollment_identity.cpp" in ordinary_tokens and
            "heltec_board_check.cpp" in ordinary_tokens and
            group_sources.issubset(ordinary_tokens) and
            "enrollment_identity_nvs_storage.cpp" in ordinary_tokens and
            "${OPENTRAIL_COMPONENT_ROOT}/device_parameters/src/device_parameters_codec.cpp" in ordinary_tokens and
            "${OPENTRAIL_COMPONENT_ROOT}/device_parameters/src/device_parameters_collector.cpp" in ordinary_tokens and
            not expected_evaluation.intersection(ordinary_tokens) and
            ordinary.count("${OPENTRAIL_CONFIRMATION_SOURCES}") == 1 and
            "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_confirmation_codec.cpp" in ordinary_tokens,
            "ordinary build must link the admitted shared group and parameter sources and retain both profile gates")
    return ordinary_tokens + evaluation_tokens


def test_contract() -> None:
    expected_files = {
        "CMakeLists.txt",
        "README.md",
        "dependencies.lock",
        "main/CMakeLists.txt",
        "main/app_main.cpp",
        "main/companion_boot_self_check.cpp",
        "main/companion_boot_self_check.hpp",
        "main/companion_authorization_storage.cpp",
        "main/companion_authorization_storage.hpp",
        "main/companion_authorization_nvs_backend.cpp",
        "main/companion_authorization_nvs_backend.hpp",
        "main/companion_authorization_nvs_context.cpp",
        "main/companion_authorization_nvs_context.hpp",
        "main/companion_protected_root_key_roster_adapter.cpp",
        "main/companion_protected_root_key_roster_adapter.hpp",
        "main/companion_protected_root_configuration_security_adapter.cpp",
        "main/companion_protected_root_configuration_security_adapter.hpp",
        "main/companion_gatt_layout.hpp",
        "main/companion_nimble_gatt.cpp",
        "main/companion_nimble_gatt.hpp",
        "main/companion_nimble_runtime.cpp",
        "main/companion_nimble_runtime.hpp",
        "main/companion_host_stack_observer.hpp",
        "main/companion_connection_diagnostics.hpp",
        "main/companion_connection_diagnostics.cpp",
        "main/diagnostic_sensor_display.hpp",
        "main/companion_configuration_lane.hpp",
        "main/companion_name_storage.cpp",
        "main/companion_name_storage.hpp",
        "main/companion_region_storage.cpp",
        "main/companion_region_storage.hpp",
        # D-286 to D-288: the kept location sharing choices (Link Test only).
        "main/companion_location_sharing_storage.cpp",
        "main/companion_location_sharing_storage.hpp",
        # D-295: the trusted devices and contacts-only (Link Test only).
        "main/direct_ended_storage.cpp",
        "main/direct_ended_storage.hpp",
        "main/direct_trust_storage.cpp",
        "main/direct_trust_storage.hpp",
        # D-337: a member board's waiting group leave.
        "main/group_ended_storage.hpp",
        "main/group_leave_storage.hpp",
        "main/companion_public_profile_storage.cpp",
        "main/companion_public_profile_storage.hpp",
        "main/companion_v1_heltec_adapters.cpp",
        "main/companion_v1_heltec_adapters.hpp",
        "partitions.csv",
        "main/heltec_startup_display.cpp",
        "main/heltec_startup_display.hpp",
        "main/heltec_v4_battery.cpp",
        "main/heltec_v4_battery.hpp",
        "main/heltec_v4_gnss.cpp",
        "main/heltec_v4_gnss.hpp",
        "main/heltec_v4_gnss_snapshot.hpp",
        "main/heltec_v4_factory_reset_input.cpp",
        "main/heltec_v4_factory_reset_input.hpp",
        "main/heltec_enrollment_input_arbiter.cpp",
        "main/heltec_enrollment_input_arbiter.hpp",
        "main/heltec_v4_factory_reset_storage.cpp",
        "main/heltec_v4_factory_reset_storage.hpp",
        "main/enrollment_identity_nvs_storage.cpp",
        "main/enrollment_identity_nvs_storage.hpp",
        "main/heltec_enrollment_identity_owner.cpp",
        "main/heltec_enrollment_identity_owner.hpp",
        # Retained as dormant history only. The build and application gates
        # below prove this former 3-second pairing input is unreachable.
        "main/heltec_v4_pairing_input.cpp",
        "main/heltec_v4_pairing_input.hpp",
        "main/heltec_v4_secure_random.cpp",
        "main/heltec_v4_secure_random.hpp",
        "main/heltec_v4_oled.cpp",
        "main/heltec_v4_oled.hpp",
        "main/heltec_oled_presentation.cpp",
        "main/heltec_oled_presentation.hpp",
        "main/trail_startup_logo.hpp",
        "oled-startup-flash-plan.json",
        "physical-flash-plan.json",
        "protected-storage-partitions.candidate.csv",
        "protected-storage-provider-plan.json",
        "protected-root-inventory-plan.json",
        "protected-root-inventory-reader-plan.json",
        "protected-root-configuration-security-plan.json",
        "protected-root-rollback-floor-descriptor-plan.json",
        "protected-root-secure-version-floor-plan.json",
        "protected-storage-provisioning-plan.json",
        "protected-storage-recovery-bundle-plan.json",
        "protected-storage-transition-read-plan.json",
        "protected-storage-transition-plan.json",
        # OT-216 admitted opt-in confirmation files; retain exact surface admission.
        "main/confirmation_evaluation_backend.cpp",
        "main/confirmation_evaluation_backend.hpp",
        "main/confirmation_evaluation_config.hpp",
        "main/confirmation_nonowning_entropy.cpp",
        "main/confirmation_nonowning_entropy.hpp",
        "main/confirmation_nvs_backend.hpp",
        "main/confirmation_runtime_guard.hpp",
        "sdkconfig.confirmation-eval.defaults",
        # I-051: link-test builds (board pairing) use the evaluation main-task stack.
        "sdkconfig.lora-link-test.defaults",
        "sdkconfig.defaults",
        "target-contract.json",
        # V1 F5 step R1: product LoRa transport and the opt-in bench link test.
        "main/heltec_v4_lora.cpp",
        "main/heltec_v4_lora.hpp",
        "main/lora_link_test.hpp",
        "main/lora_packet_status.hpp",
        # I-347: product radio HAL; the SPI copy rules are host-tested.
        "main/radio_hal/heltec_v4_radio_hal.cpp",
        "main/radio_hal/heltec_v4_radio_hal.hpp",
        "main/radio_hal/spi_bounce_transfer.hpp",
        # V1 F5 step R2a: board pairing storage (D-086).
        "main/pairing_nvs_storage.cpp",
        "main/companion_group_runtime.cpp",
        "main/companion_group_runtime.hpp",
        "main/heltec_group_roster_identity.cpp",
        "main/heltec_group_roster_identity.hpp",
        "main/pairing_nvs_storage.hpp",
        "main/direct_nvs_storage.hpp",
        "main/board_storage_budget.hpp",
        "main/pairing_nvs_reset.hpp",
        "main/pairing_storage_key.hpp",  # I-058: pure key -> slot mapping, host-tested
        "main/pairing_slot_cache.hpp",  # I-066: RAM copy of read slots, host-tested
        "main/board_pairing_runtime.cpp",
        "main/board_pairing_runtime.hpp",
        "main/board_messaging_runtime.cpp",
        "main/board_messaging_runtime.hpp",
        "main/board_group_join_runtime.cpp",  # F8 QR join over LoRa, Link Test only (D-170 b)
        "main/board_group_join_runtime.hpp",
        "main/board_device_features.hpp",
        "main/board_group_messages_runtime.cpp",  # F8 member messages, Link Test only (D-170 b)
        "main/board_group_messages_runtime.hpp",
        "main/board_direct_runtime.cpp",  # F9 direct conversations, Link Test only (D-232)
        "main/board_direct_runtime.hpp",
        "main/board_phone_text_backend.hpp",  # D-143 opt-in app-task F7 bridge
        "main/f12_cut_hold.cpp",  # F12 B12 power-cut hold, Link Test bench image only
        "main/f12_cut_hold.hpp",
        "main/companion_phone_text_gatt.hpp",  # D-143 route on existing protected attributes
        "main/board_pairing_result.hpp",  # D-111: guarded pure result projection, real-session tested
        # D-371: board selection (Heltec V4.2 or V4.3), the V4.3 KCT8103L front end
        # and board check, and the V4.3 bootloader hook link (V4.3 builds only).
        "main/heltec_board_selection.hpp",
        # A11 step 2: NVS encryption (HMAC) in V1 production builds only.
        "main/production_storage_policy.hpp",
        "sdkconfig.v1-production.defaults",
        # A11 step 3: the signed USB update path (production, or a bench build with it).
        "main/usb_update_runtime.cpp",
        "main/usb_update_runtime.hpp",
        "sdkconfig.usb-update.defaults",
        "main/kct8103l_front_end.hpp",
        "main/heltec_board_check.cpp",
        "main/heltec_board_check.hpp",
        # D-383: no board pair in V1 production firmware.
        "main/board_pair_policy.hpp",
        # Groups nearby with request to join (OT-0658), only with its switch.
        "main/board_group_nearby_runtime.cpp",
        "main/board_group_nearby_runtime.hpp",
        "main/group_nearby_storage.hpp",
        # D-374, D-385: the gateway build (Wi-Fi and the dev-0 link to Trail-Server).
        "main/gateway_link_runtime.cpp",
        "main/gateway_link_runtime.hpp",
        "main/gateway_settings.cmake",
        "sdkconfig.gateway.defaults",
        # A11 step 4: the virtual-eFuse rehearsal of the first production boot.
        "sdkconfig.efuse-rehearsal.defaults",
        "partitions.efuse-rehearsal.csv",
        "main/efuse_rehearsal_hmac.cpp",
        "gateway.settings.example",
        # D-396: the ThinkNode G3 board layer (gateway build only): board kind,
        # its 8 MB table and its flash, PSRAM and console settings.
        "main/board_kind.hpp",
        "main/first_enrollment_identity.cpp",
        "main/first_enrollment_identity.hpp",
        "main/first_region.cpp",
        "main/first_region.hpp",
        "main/serial_download_mode.cpp",
        "main/serial_download_mode.hpp",
        "main/thinknode_g3_extram.lf",
        "partitions.thinknode-g3.csv",
        "sdkconfig.thinknode-g3.defaults",
        "bootloader_components/radio_hold_boot_v43_link/CMakeLists.txt",
        "main/idf_component.yml",
        ".gitignore",
        # MeshTrail Repeater.
        "main/repeater.cmake",
        "main/repeater_main.cpp",
        "main/radio_pause.hpp",
        "main/repeater_gps.cpp",
        "main/repeater_gps.hpp",
        "main/repeater_screens.hpp",
        "main/repeater_settings.cmake",
        "repeater.settings.example",
    }
    observed_files = {
        path.relative_to(TARGET).as_posix()
        for path in TARGET.rglob("*")
        if path.is_file() and
        path.relative_to(TARGET).parts[0] not in {"build", "managed_components"} and
        path.relative_to(TARGET).as_posix() not in {"sdkconfig", "sdkconfig.old"}
    }
    require(observed_files == expected_files,
            "target file surface changed without admission review")

    document = json.loads(CONTRACT.read_text(encoding="utf-8"))
    require(document["schema"] == "OTTB0", "unexpected contract schema")
    require(document["schema_version"] == 0, "unexpected schema version")
    require(document["evidence_state"] == "experimented", "must remain experimental")
    require(document["framework"] == {
        "name": "esp-idf",
        "version": "v6.0.2",
        "target": "esp32s3",
    }, "framework must be exactly pinned")
    require(document["hardware"]["exact_received_revision"] == "HTIT-WB32LAF V4.2",
            "received revision must match owner-approved D1 qualification")
    require(document["hardware"] == {
        "family_candidate": "Heltec WiFi LoRa 32 V4",
        "evidence_unit": "OT-DEV-001",
        "processor": {
            "observed_family": "esp32s3",
            "observed_revision": "v0.2",
            "family_profile_part": "ESP32-S3R2",
        },
        "flash": {
            "observed_bytes": 16777216,
            "observed_io_capability": "quad",
            "build_mode": "qio",
            "build_frequency_mhz": 80,
            "physical_frequency_verified": False,
        },
        "psram": {
            "observed_bytes": 2097152,
            "observed_voltage": "AP_3v3",
            "build_mode": "quad",
            "build_frequency_mhz": 80,
            "physical_interface_and_frequency_verified": False,
        },
        "exact_received_revision": "HTIT-WB32LAF V4.2",
        "rf_variant": "US915",
        "display_candidate": {
            "controller": "SSD1315-compatible",
            "width": 128,
            "height": 64,
            "bits_per_pixel": 1,
            "i2c_address": "0x3c",
            "i2c_clock_hz": 400000,
            "sda_gpio": 17,
            "scl_gpio": 18,
            "reset_gpio": 21,
            "vext_control_gpio": 36,
            "vext_enable_level": 0,
            "exact_binding_physically_verified": True,
        },
        "supported": False,
    }, "hardware profile must match only recorded OT-DEV-001 evidence")
    require(document["hardware"]["supported"] is False,
            "candidate must not claim support")
    require(document["partition_layout"] == {
        "schema": "OTHP0",
        "schema_version": 1,
        "file": "partitions.csv",
        "flash_bytes": 16777216,
        "factory_slot_bytes": 5177344,
        "ota_slot_bytes": 5242880,
        "ota_slot_count": 2,
        "reserved_state_partition": "ot_state",
        "reserved_state_bytes": 1048576,
        "ordinary_v1_nvs_partition": "nvs",
        "ordinary_v1_nvs_bytes": 12288,
        "ends_at_flash_boundary": True,
        "updater_authority": False,
        "ota_authority": False,
        "storage_authority": False,
        "recovery_authority": False,
    }, "unexpected recovery partition contract")
    require(document["recovery"] == {
        "sacrificial_first_candidate": "OT-DEV-001",
        "sacrificial_first_unit": "OT-DEV-001",
        "physical_flash_plan": "physical-flash-plan.json",
        "oled_startup_flash_plan": "oled-startup-flash-plan.json",
        "meshcore_state_preservation_required": False,
        "meshcore_restore_route": "owner-operated official MeshCore web flasher",
        "prior_rom_entry_and_restore_recorded": True,
        "manual_rom_entry_exit_rehearsed": True,
        "meshcore_restore_executed": False,
        "physical_write_authorized": False,
        "authorized_physical_write_completed": True,
        "additional_physical_write_authorized": False,
        "public_region_verification_passed": True,
        "bounded_runtime_accepted": True,
        "oled_factory_app_write_completed": True,
        "public_link_factory_app_write_completed": True,
        "write_attempts": 5,
    }, "physical execution evidence must remain exact and further authority absent")


    capabilities = document["capabilities"]
    admitted = {
        "bounded_usb_heartbeat",
        "boot_companion_codec_self_check",
        "boot_companion_request_self_check",
        "boot_companion_gatt_session_self_check",
        "boot_companion_gatt_authorization_self_check",
        "boot_companion_gatt_authorization_adapter_self_check",
        "boot_companion_authorization_storage_self_check",
        "boot_companion_ble_runtime_owner_self_check",
        "nimble_gatt_definition_build_linked",
        "nimble_gatt_callback_adapter_build_linked",
        "companion_authorization_persistence_build_linked",
        "companion_authorization_storage_preflight_build_linked",
        "companion_authorization_storage_read_only_probe_build_linked",
        "companion_authorization_nvs_backend_build_compiled",
        "companion_authorization_nvs_context_build_compiled",
        "protected_root_key_roster_adapter_build_compiled",
        "protected_root_configuration_security_adapter_build_compiled",
        "nimble_runtime_owner_build_linked",
        "nimble_runtime_startup_coded",
        "nimble_bond_persistence_build_linked",
        "companion_v1_owner_bridge_build_linked",
        "companion_v1_owner_target_adapters_build_linked",
        "companion_v1_owner_runtime_injected",
        "companion_public_link_info_build_linked",
        "public_link_characteristic_runtime_coded",
        "bounded_public_link_window_host_tested",
        "public_link_connection_physically_observed",
        "public_link_info_physically_read",
        "public_link_automatic_termination_physically_observed",
        "public_link_compatible_advertiser_return_physically_observed",
        "private_service_advertising_coded",
        "evidence_bound_memory_profile_build_configured",
        "recovery_partition_layout_build_configured",
        "bounded_usb_heartbeat_physically_observed",
        "nimble_runtime_startup_physically_reached",
        "ble_service_advertising_physically_observed",
        "ble_pairing_window_host_tested",
        "ble_pairing_window_build_linked",
        "ble_pairing_window_secure_random_build_linked",
        "ble_pairing_input_gpio0_build_linked",
        "ble_pairing_input_physically_observed",
        "ble_pairing_six_digit_display_physically_observed",
        "ble_pairing_timeout_concealment_physically_observed",
        "ble_pairing_reset_concealment_physically_observed",
        "oled_startup_display_owner_host_tested",
        "oled_startup_display_build_linked",
        "oled_compact_status_footer_host_tested",
        "oled_compact_status_footer_build_linked",
        "oled_compact_status_footer_physically_observed",
        "oled_compact_status_footer_live_telemetry_bound",
        "oled_startup_logo_coded",
        "oled_ble_phase_status_coded",
        "oled_ble_link_status_physically_observed",
        "oled_startup_display_physically_observed",
    }
    require(capabilities["bounded_usb_heartbeat"] is True,
            "heartbeat must remain admitted")
    require(capabilities["boot_companion_codec_self_check"] is True,
            "boot companion-codec self-check must be admitted")
    require(capabilities["boot_companion_request_self_check"] is True,
            "boot companion-request self-check must be admitted")
    require(capabilities["boot_companion_gatt_session_self_check"] is True,
            "boot companion GATT-session self-check must be admitted")
    require(capabilities["boot_companion_gatt_authorization_self_check"] is True,
            "boot restricted authorization self-check must be admitted")
    require(capabilities["boot_companion_gatt_authorization_adapter_self_check"] is True,
            "boot callback-adapter self-check must be admitted")
    require(capabilities["boot_companion_authorization_storage_self_check"] is True,
            "boot authorization-storage self-check must be admitted")
    require(capabilities["boot_companion_ble_runtime_owner_self_check"] is True,
            "boot BLE-runtime-owner self-check must be admitted")
    require(capabilities["nimble_gatt_definition_build_linked"] is True,
            "NimBLE GATT definition build linkage must be admitted")
    require(capabilities["nimble_gatt_callback_adapter_build_linked"] is True,
            "NimBLE callback adapter build linkage must be admitted")
    require(capabilities["companion_authorization_persistence_build_linked"] is True,
            "authorization persistence build linkage must be admitted")
    require(capabilities["companion_authorization_storage_preflight_build_linked"] is True,
            "authorization storage preflight build linkage must be admitted")
    require(capabilities[
        "companion_authorization_storage_read_only_probe_build_linked"] is True,
            "read-only storage probe build linkage must be admitted")
    require(capabilities[
        "companion_authorization_nvs_backend_build_compiled"] is True,
            "dormant authorization NVS backend compilation must be admitted")
    require(capabilities[
        "companion_authorization_nvs_context_build_compiled"] is True,
            "dormant authorization NVS context compilation must be admitted")
    require(capabilities[
        "protected_root_key_roster_adapter_build_compiled"] is True,
            "dormant protected-root key-roster adapter must be build-compiled")
    require(capabilities[
        "protected_root_key_roster_adapter_runtime_injected"] is False and
            capabilities[
                "protected_root_key_roster_adapter_executed"] is False and
            capabilities[
                "protected_root_key_metadata_device_read_authorized"] is False and
            capabilities[
                "protected_root_key_roster_complete_inventory"] is False,
            "key-roster build evidence must not grant runtime, read, or inventory authority")
    require(capabilities[
        "protected_root_configuration_security_adapter_build_compiled"] is True,
            "configuration/security adapter must be build-compiled")
    require(capabilities[
        "protected_root_configuration_security_adapter_runtime_injected"] is False and
            capabilities[
                "protected_root_configuration_security_adapter_executed"] is False and
            capabilities[
                "protected_root_nvs_metadata_device_read_authorized"] is False and
            capabilities[
                "protected_root_security_state_device_read_authorized"] is False,
            "configuration/security build evidence must not grant runtime or read authority")
    require(capabilities["nimble_runtime_owner_build_linked"] is True and
            capabilities["nimble_runtime_startup_coded"] is True and
            capabilities["private_service_advertising_coded"] is True,
            "bounded NimBLE runtime code must be explicitly admitted")
    require(capabilities["nimble_bond_persistence_build_linked"] is True and
            capabilities["companion_v1_owner_bridge_build_linked"] is True and
            capabilities[
                "companion_v1_owner_target_adapters_build_linked"] is True and
            capabilities["companion_v1_owner_runtime_injected"] is True and
            capabilities["companion_v1_owner_physically_observed"] is False,
            "OT-166 V1 owner path must be build/runtime admitted without physical proof")
    require(capabilities["companion_public_link_info_build_linked"] is True and
            capabilities["public_link_characteristic_runtime_coded"] is True and
            capabilities["bounded_public_link_window_host_tested"] is True and
            capabilities["public_link_connection_physically_observed"] is True and
            capabilities["public_link_info_physically_read"] is True and
            capabilities[
                "public_link_automatic_termination_physically_observed"] is True and
            capabilities[
                "public_link_compatible_advertiser_return_physically_observed"] is True,
            "accepted public link read and automatic lifecycle must be recorded")
    require(capabilities["evidence_bound_memory_profile_build_configured"] is True and
            capabilities["recovery_partition_layout_build_configured"] is True,
            "memory profile and recovery layout must be build-configured")
    require(capabilities["bounded_usb_heartbeat_physically_observed"] is True and
            capabilities["nimble_runtime_startup_physically_reached"] is True and
            capabilities["ble_service_advertising_physically_observed"] is True,
            "physical heartbeat, runtime start, and BLE advertisement must be admitted")
    require(capabilities["ble_pairing_window_host_tested"] is True and
            capabilities["ble_pairing_window_build_linked"] is True and
            capabilities["ble_pairing_window_secure_random_build_linked"] is True and
            capabilities["ble_pairing_input_gpio0_build_linked"] is True,
            "fresh local pairing-window logic, entropy, and GPIO0 input must be build-admitted")
    require(capabilities["ble_pairing_input_physically_observed"] is True and
            capabilities["ble_pairing_six_digit_display_physically_observed"] is True and
            capabilities["ble_pairing_timeout_concealment_physically_observed"] is True and
            capabilities["ble_pairing_reset_concealment_physically_observed"] is True and
            capabilities["ble_pairing_android_exchange_physically_observed"] is False and
            capabilities["ble_pairing_bond_ownership_physically_observed"] is False,
            "physical local-window evidence must not claim Android exchange or bond ownership")
    require(capabilities["oled_startup_display_owner_host_tested"] is True and
            capabilities["oled_startup_display_build_linked"] is True and
            capabilities["oled_startup_logo_coded"] is True and
            capabilities["oled_ble_phase_status_coded"] is True,
            "host-tested, build-linked OLED startup/status surface must be admitted")
    require(capabilities["oled_compact_status_footer_host_tested"] is True and
            capabilities["oled_compact_status_footer_build_linked"] is True and
            capabilities[
                "oled_compact_status_footer_physically_observed"] is True and
            capabilities[
                "oled_compact_status_footer_live_telemetry_bound"] is True and
            capabilities[
                "oled_compact_status_footer_radio_activity_bound"] is False,
            "compact footer must bind live battery/GNSS while remaining radio-unbound")

    require(capabilities["oled_startup_display_physically_observed"] is True and
            capabilities["oled_ble_link_status_physically_observed"] is True and
            capabilities["display"] is False,
            "bounded OLED observations must not claim general display support")

    for name, enabled in capabilities.items():
        if name not in admitted:
            require(enabled is False, f"capability must remain disabled: {name}")

    require(document["write_policy"] == {
        "build_only": False,
        "flashing_authorized": False,
        "physical_flash_completed": True,
        "additional_flashing_authorized": False,
    }, "completed physical write must not grant further authority")


def test_executed_oled_startup_flash_plan() -> None:
    document = json.loads(OLED_STARTUP_FLASH_PLAN.read_text(encoding="utf-8"))
    require(document["schema"] == "OTOD0", "unexpected OLED flash-plan schema")
    require(document["schema_version"] == 0,
            "unexpected OLED flash-plan version")
    require(document["status"] == "EXECUTED-POSTWRITE-VERIFIED-OLED-RUNTIME-AND-BLE-ADVERTISEMENT-ACCEPTED",
            "OLED plan must retain the exact accepted runtime and BLE execution state")
    require(document["purpose"] ==
            "One bounded OT-DEV-001 factory-app update for the Trail startup logo and truthful BLE phase status on the candidate Heltec V4 OLED",
            "OLED plan purpose must remain exactly bounded")
    require(document["recorded_on"] == "2026-08-16" and
            document["target_id"] == "heltec-v4-bench-candidate" and
            document["base_commit"] ==
            "04cb2795d0a15a3a5101eafbc2aad0d6ec015118",
            "OLED plan must retain its recorded target and base commit")

    require(document["authorization"] == {
        "owner_intent_recorded": True,
        "exact_physical_write_authorized": False,
        "selected_unit": "OT-DEV-001",
        "authorized_execution_consumed": True,
        "excluded_units": ["OT-DEV-002"],
        "factory_app_write_authorized": False,
        "full_chip_erase_authorized": False,
        "other_partition_write_authorized": False,
        "recovery_write_authorized": False,
        "attempt_limit": 1,
        "executed_attempts": 1,
        "additional_attempts_authorized": False,
    }, "executed OLED plan must consume authority and preserve Unit 2 isolation")
    require(document["installed_state_precondition"] == {
        "required_receipt": "OT-061",
        "required_runtime": "accepted OpenTrail boot self-check, USB heartbeat, and BLE service advertisement",
        "repository_record_has_no_intervening_flash": True,
        "stop_if_current_state_is_not_confirmed": True,
    }, "OLED execution must fail closed unless the accepted OT-061 state is confirmed")
    require(document["candidate_binding"] == {
        "display_controller": "SSD1315-compatible",
        "width": 128,
        "height": 64,
        "i2c_address": "0x3c",
        "sda_gpio": 17,
        "scl_gpio": 18,
        "reset_gpio": 21,
        "vext_control_gpio": 36,
        "vext_enable_level": 0,
        "exact_received_revision": None,
        "binding_physically_verified": True,
    }, "OLED plan must retain the accepted candidate display binding")
    require(document["build_evidence"] == {
        "framework": "ESP-IDF v6.0.2",
        "build_evidence_bytes": 4131,
        "build_evidence_sha256":
            "45E4A4359E8014EA75AF0C7D026F615523EC9A755CC04558A5EEC1D843B3D249",
        "two_builds_byte_identical": True,
        "logo_source_bytes": 7422,
        "logo_source_sha256":
            "F9394C0EC3B7D4855C3A4198E660D4BC93E0EEC98C143E691446736623204CAA",
        "host_display_groups_passed": 3,
        "target_admission_groups_passed": 6,
        "status_before_execution": "NOT-FLASHED",
    }, "OLED plan must retain the exact accepted build-only evidence")
    require(document["unchanged_profile_evidence"] == {
        "bootloader_bytes": 22528,
        "bootloader_sha256":
            "E5C6CDDD63E974220360B7F110727B3D7A8B425CF8C3CAE23497D8588A9E8B62",
        "partition_table_bytes": 3072,
        "partition_table_sha256":
            "84569AA2BADF3F7294042129B19D0B480784A93A550ADA3253B57BC92A0671AB",
        "otadata_bytes": 8192,
        "otadata_sha256":
            "7D2C7AC4888BFD75CD5F56E8D61F69595121183AFC81556C876732FD3782C62F",
        "partitions_csv_bytes": 452,
        "partitions_csv_sha256":
            "4F064C125AA641697E0539EAF9EDA9D1CDECAB46DD8FF387988B900F3EFE2389",
        "sdkconfig_bytes": 107030,
        "sdkconfig_sha256":
            "878CB11FE8EF47BDACF548BA4DF9EE671BE21E9FD27900F312A3F5CD3AD1023F",
    }, "bootloader, partition table, OTA data, and profile must remain unchanged")
    require(document["factory_app"] == {
        "file": "build/targets/heltec_v4_bench/opentrail_heltec_v4_bench.bin",
        "offset": "0x010000",
        "bytes": 470928,
        "sha256":
            "A7D8E672CF9169F1D1D4E86EEFF80399C47A145E7D64904C207DD5F1B23F359B",
        "logical_end_exclusive": "0x082f90",
        "automatic_sector_erase_start": "0x010000",
        "automatic_sector_erase_end_exclusive": "0x083000",
        "partition_capacity_bytes": 5177344,
    }, "OLED plan must bind one exact factory-app image at 0x010000")
    require(document["execution_policy"] == {
        "tool": "esptool",
        "version": "5.3.1",
        "chip": "esp32s3",
        "baud": 115200,
        "before": "no-reset",
        "after": "no-reset",
        "flash_mode": "dio",
        "flash_size": "16MB",
        "flash_frequency": "80m",
        "manual_rom_entry_required": True,
        "only_one_fresh_unambiguous_rom_port": True,
        "exact_input_hash_recheck_required": True,
        "erase_all": False,
        "write_offsets": ["0x010000"],
        "verify_flash_before_boot_required": True,
        "manual_reset_after_verified": True,
        "stop_on_mismatch_or_failure": True,
        "operator_retry_without_new_authorization": False,
        "esptool_config_file": "build/targets/heltec_v4_bench/esptool-one-attempt.cfg",
        "esptool_config_bytes": 79,
        "esptool_config_sha256":
            "66672EFECB18272FA72C18EBD9198DE684D3A3DE97D9421CDD0D1A3F50AB233D",
        "write_block_attempts": 1,
        "open_port_attempts": 1,
        "connect_attempts": 1,
    }, "OLED execution must remain one app-only attempt verified before reset")
    require(document["physical_acceptance"] == {
        "startup_logo_readable": True,
        "startup_logo_orientation_correct": True,
        "limited_underground_trail_identity_recognizable": True,
        "ble_advertising_status_observed": True,
        "boot_self_checks_passed": True,
        "usb_heartbeat_count_minimum": 2,
        "usb_heartbeat_observed": 4,
        "android_exact_service_candidate_count": 1,
        "ble_connection_attempted": False,
        "ble_pairing_attempted": False,
        "android_scan_no_selection_connection_or_pairing": True,
        "android_scan_identifier_retained": False,
        "lora_started": False,
        "gnss_started": False,
        "panic_observed": False,
        "runtime_failure_observed": False,
        "unit2_touched": False,
    }, "OLED acceptance must remain exact, bounded, and privacy-safe")
    require(document["completion_policy"] == {
        "authority_consumed_after_first_write_invocation": True,
        "no_standing_write_authority_after_execution": True,
        "support_claim_allowed": False,
        "exact_board_binding_claim_allowed_only_after_visual_acceptance": True,
        "recovery_remains_owner_operated": True,
    }, "OLED completion must consume authority and preserve unsupported status")
    require(document["execution_result"] == {
        "executed_on": "2026-08-17",
        "write_invocations": 1,
        "additional_write_invocations": 0,
        "factory_app_write": "PASS",
        "verify_flash": "PASS",
        "verification_invocations": 2,
        "verification_note": "The first read-only verification completed without retained raw output but its success wording was rejected by the wrapper; an offline esptool 5.3.1 source check identified the parser mismatch, and one corrected read-only verification then passed.",
        "manual_reset_performed": True,
        "owner_visual_acceptance":
            "PASS: recognizable Trail startup logo followed by BLE ADVERTISING",
        "runtime_observation_seconds": 16,
        "runtime_heartbeat_count": 4,
        "boot_self_check_observed": True,
        "panic_or_runtime_failure_observed": False,
        "raw_device_identifiers_retained": False,
        "execution_complete": True,
    }, "OLED execution receipt must remain exact and retain no raw identifiers")


def test_physical_flash_plan() -> None:
    document = json.loads(PHYSICAL_FLASH_PLAN.read_text(encoding="utf-8"))
    require(document["schema"] == "OTFP0", "unexpected physical flash-plan schema")
    require(document["schema_version"] == 0, "unexpected flash-plan version")
    require(document["status"] == "EXECUTED-POSTWRITE-VERIFIED-RUNTIME-AND-BLE-ADVERTISEMENT-ACCEPTED",
            "physical plan must retain the exact accepted execution state")
    require(document["target_id"] == "heltec-v4-bench-candidate",
            "physical plan must bind the exact target")
    require(document["selection"] == {
        "candidate_unit": "OT-DEV-001", "selected_unit": "OT-DEV-001",
        "excluded_units": ["OT-DEV-002"], "exact_received_revision": None,
        "rf_variant": None, "require_only_selected_unit_connected": True,
        "require_manual_rom_identity_check": True,
    }, "physical plan must isolate the sacrificial-first candidate")
    require(document["owner_decisions"] == {
        "recorded_on": "2026-08-16", "preserve_existing_meshcore_state": False,
        "private_flash_backup": False,
        "restore_route": "owner-operated official MeshCore web flasher",
    }, "MeshCore preservation choice must remain explicit and privacy-safe")
    require(document["write_policy"] == {
        "physical_write_authorized": False, "full_chip_erase_authorized": False,
        "authorized_execution_consumed": True, "executed_attempts": 1,
        "additional_attempts_authorized": False, "attempt_limit": 1,
        "require_exact_input_hash_recheck": True,
        "require_public_region_verification": True,
        "require_unchanged_second_unit": True,
    }, "completed plan must not grant additional physical write authority")
    image = document["open_trail_image"]
    require({key: image[key] for key in (
        "framework", "chip", "generated_before", "generated_after",
        "execution_before", "execution_after", "manual_reset_after_verified",
        "stub", "flash_mode",
        "flash_size", "flash_frequency", "full_chip_erase_before_write",
    )} == {
        "framework": "ESP-IDF v6.0.2", "chip": "esp32s3",
        "generated_before": "default-reset", "generated_after": "hard-reset",
        "execution_before": "no-reset", "execution_after": "no-reset",
        "manual_reset_after_verified": True, "stub": True,
        "flash_mode": "dio", "flash_size": "16MB", "flash_frequency": "80m",
        "full_chip_erase_before_write": True,
    }, "physical plan must mirror the pinned ESP-IDF flash settings")
    require([
        (entry["role"], entry["offset"], entry["file"], entry["bytes"], entry["sha256"])
        for entry in image["files"]
    ] == [
        ("bootloader", "0x000000", "bootloader/bootloader.bin", 22528, "E5C6CDDD63E974220360B7F110727B3D7A8B425CF8C3CAE23497D8588A9E8B62"),
        ("partition-table", "0x008000", "partition_table/partition-table.bin", 3072, "84569AA2BADF3F7294042129B19D0B480784A93A550ADA3253B57BC92A0671AB"),
        ("otadata", "0x009000", "ota_data_initial.bin", 8192, "7D2C7AC4888BFD75CD5F56E8D61F69595121183AFC81556C876732FD3782C62F"),
        ("factory-app", "0x010000", "opentrail_heltec_v4_bench.bin", 437552, "F0E81310C62CA0C17CA2531AF9B0D5BD5E6E115E1649F84C97514F72D51D6A3A"),
    ], "physical plan must mirror the exact pinned file/offset/hash manifest")
    require(document["first_boot_acceptance"] == {
        "bounded_runtime_and_ble_advertisement_only": True, "boot_self_checks_required": True,
        "lora_enabled": False, "ble_service_advertising_expected": True,
        "gnss_enabled": False, "display_enabled": False,
        "gpio_sensitive_behavior_enabled": False,
        "protected_storage_expected": "DENIED", "supported_hardware_claim": False,
        "result": "PASS",
    }, "first physical boot must remain narrowly bounded")
    require(document["execution_result"] == {
        "date": "2026-08-16", "esptool_version": "5.3.1",
        "manual_rom_entry_exit_rehearsed": True,
        "full_chip_erase": "PASS", "write": "PASS",
        "public_region_verify": "PASS", "manual_reset_boot": "PASS",
        "ble_service_advertising_observed": True,
        "android_compatible_candidate_count": 1,
        "ble_connection_attempted": False, "ble_pairing_attempted": False,
        "android_api_level": 33,
        "android_apk_sha256": "9CE206EEEAE2B13FC5C1092CEF41C226607FD3A9905A5797D4EBE31F3DC7F01C",
        "heartbeat_period_ms": 5000,
        "heartbeat_count_observed_minimum": 2,
        "self_check_failure_observed": False,
        "runtime_failure_observed": False, "panic_observed": False,
        "unit2_touched": False,
    }, "physical execution receipt must remain exact and privacy-safe")

    require(document["recovery_reference"] == {
        "execution_authorized": False, "owner_operated": True,
        "source": "https://github.com/meshcore-dev/MeshCore/releases/tag/companion-v1.16.0",
        "asset": "heltec_v4_companion_radio_usb-v1.16.0-07a3ca9-merged.bin",
        "bytes": 724976,
        "sha256": "91A7AE8AABBF6DCDEE41880719FCAD849327C24CEC84CD23AFFAB1EF38CAA334",
        "offset": "0x000000", "erase_before_write": True,
    }, "recovery reference must stay exact and separately unauthorized")

def test_recovery_partition_layout() -> None:
    lines = PARTITIONS.read_text(encoding="utf-8").splitlines()
    require(lines[:5] == [
        "# OpenTrail Heltec V4 bench recovery layout OTHP0/v1.",
        "# Ordinary V1 NVS stores the NimBLE bond and opaque owner record. It is not the",
        "# historical encrypted OAP0 rollback-floor authority and grants no replacement.",
        "# The application-owned 0x40 partition type avoids ESP-IDF-reserved data subtypes.",
        "# Name, Type, SubType, Offset, Size, Flags",
    ], "partition layout must retain its exact V1 ordinary-storage boundary")
    rows = list(csv.reader(line for line in lines if line and not line.startswith("#")))
    require(rows == [
        ["otadata", "data", "ota", "0x9000", "0x2000", ""],
        ["nvs", "data", "nvs", "0xd000", "0x3000", ""],
        ["factory", "app", "factory", "0x10000", "0x4f0000", ""],
        ["ota_0", "app", "ota_0", "0x500000", "0x500000", ""],
        ["ota_1", "app", "ota_1", "0xa00000", "0x500000", ""],
        ["ot_state", "0x40", "0x00", "0xf00000", "0x100000", ""],
    ], "unexpected recovery partition rows")
    regions = [(int(row[3], 0), int(row[4], 0), row[0]) for row in rows]
    for (offset, size, name), (next_offset, _, _) in zip(regions, regions[1:]):
        require(offset + size <= next_offset, f"partition overlap after {name}")
    require(regions[-1][0] + regions[-1][1] <= 16777216,
            "partition layout exceeds the recorded 16 MB flash")
    app_sizes = {name: size for _, size, name in regions if name in {"factory", "ota_0", "ota_1"}}
    require(app_sizes == {"factory": 5177344, "ota_0": 5242880, "ota_1": 5242880},
            "factory and both equal OTA-capable slots must retain exact sizes")
    require(regions[-1][0] + regions[-1][1] == 16777216,
            "ot_state must end exactly at the 16 MB flash boundary")


def test_protected_storage_candidate_plan() -> None:
    plan = json.loads(PROTECTED_STORAGE_PROVISIONING_PLAN.read_text(
        encoding="utf-8"))
    require(plan["schema"] == "OTPSP0/v0",
            "unexpected protected-storage plan schema")
    require(plan["status"] == "DESIGN-ONLY-NOT-ACTIVE-NOT-AUTHORIZED" and
            plan["as_of"] == "2026-08-18" and
            plan["target"] == "heltec_v4_bench",
            "candidate plan must remain dated, target-bound, and inactive")
    require(plan["active_target_configuration_changed"] is False,
            "candidate plan must not claim an active target change")
    require(plan["candidate_partition_table"] ==
            "protected-storage-partitions.candidate.csv",
            "candidate plan must bind the exact candidate table")
    require(plan["provider_plan"] == "protected-storage-provider-plan.json",
            "candidate plan must bind the offline provider contract")
    require(plan["candidate_layout"] == {
        "flash_size_bytes": 16777216,
        "authorization_partition": {
            "label": "ot_auth", "type": "data", "subtype": "nvs",
            "offset": 15728640, "size_bytes": 65536,
            "encrypted_flag": True,
        },
        "remaining_state_partition": {
            "label": "ot_state", "type": "0x40", "subtype": "0x00",
            "offset": 15794176, "size_bytes": 983040,
        },
    }, "candidate partition layout must remain exact")
    require(plan["key_roles"] == {
        "provider_kind": "ESP32S3_HMAC_UP_EFUSE",
        "nvs_encryption_hmac_key_id": None,
        "bond_binding_prf_hmac_key_id": None,
        "provider_types_selected_offline": True,
        "physical_pair_admitted": False,
        "distinct_keys_required": True,
        "efuse_provisioning_authorized": False,
    }, "candidate plan must select only the provider type")
    require(plan["rollback_floor"] == {
        "provider": None,
        "provider_class_selected_offline_conditionally": False,
        "reviewed_custom_user_efuse_candidate":
            "REJECTED-RS-CODING-UNIT-SUPPORTS-ONE-WRITE-NOT-REPEATED-ADVANCES",
        "reviewed_secure_version_candidate":
            "REJECTED-FIRMWARE-COUPLED-NOT-INDEPENDENT",
        "external_monotonic_hardware": "NOT-SELECTED-OR-PRESENT",
        "exact_field_selected": False,
        "independent_from_authorization_partition_required": True,
        "provisioning_authorized": False,
    }, "candidate plan must keep the rejected floor unselected")
    require(all(value is False for value in plan["runtime"].values()),
            "candidate plan must enable no protected runtime capability")
    require(all(value is False for value in
                plan["physical_authority"].values()),
            "candidate plan must grant no physical authority")

    with PROTECTED_STORAGE_CANDIDATE_PARTITIONS.open(
            newline="", encoding="utf-8") as handle:
        rows = [row for row in csv.reader(handle)
                if row and not row[0].lstrip().startswith("#")]
    require(rows == [
        ["otadata", "data", "ota", "0x9000", "0x2000", ""],
        ["factory", "app", "factory", "0x10000", "0x4f0000", ""],
        ["ota_0", "app", "ota_0", "0x500000", "0x500000", ""],
        ["ota_1", "app", "ota_1", "0xa00000", "0x500000", ""],
        ["ot_auth", "data", "nvs", "0xf00000", "0x10000", "encrypted"],
        ["ot_state", "0x40", "0x00", "0xf10000", "0x0f0000", ""],
    ], "candidate protected-storage partition table must remain exact")
    active_partitions = PARTITIONS.read_text(encoding="utf-8")
    defaults = DEFAULTS.read_text(encoding="utf-8")
    contract = json.loads(CONTRACT.read_text(encoding="utf-8"))
    require("ot_auth" not in active_partitions and
            "nvs,data,nvs,0xd000,0x3000," in active_partitions and
            "CONFIG_NVS_ENCRYPTION=y" not in defaults and
            contract["capabilities"]["storage"] is False and
            contract["partition_layout"]["storage_authority"] is False,
            "ordinary V1 state must remain distinct from the dormant protected OAP0 plan")


def test_authorization_nvs_backend_surface() -> None:
    header = AUTHORIZATION_NVS_BACKEND_HEADER.read_text(encoding="utf-8")
    source = AUTHORIZATION_NVS_BACKEND.read_text(encoding="utf-8")

    for required in (
        "EspIdfCompanionAuthorizationNvsBackend",
        "CompanionAuthorizationProtectedKvBackend",
        "explicit EspIdfCompanionAuthorizationNvsBackend(nvs_handle_t handle)",
        "read_blob", "write_blob", "commit", "nvs_handle_t handle_{0}",
    ):
        require(required in header,
                f"missing dormant authorization NVS backend API: {required}")

    for required in (
        "kCompanionAuthorizationProtectedPartitionLabel",
        "kCompanionAuthorizationProtectedNamespace",
        "kCompanionAuthorizationProtectedSlotAKey",
        "kCompanionAuthorizationProtectedSlotBKey",
        "handle_ == 0",
        "capacity != kCompanionAuthorizationDurableRecordBytes",
        "size != kCompanionAuthorizationDurableRecordBytes",
        "nvs_get_blob(handle_, key, nullptr, &required_size)",
        "nvs_get_blob(handle_, key, output, &read_size)",
        "nvs_set_blob(handle_, key, data, size)",
        "nvs_commit(handle_)",
        "CompanionAuthorizationProtectedKvBackendError::uncertain",
    ):
        require(required in source,
                f"missing fail-closed authorization NVS binding: {required}")
    require(source.count("nvs_get_blob(") == 2,
            "NVS backend must use only size-query and exact-read blob calls")
    require(source.count("nvs_set_blob(") == 1 and
            source.count("nvs_commit(") == 1,
            "NVS backend must expose one exact set and commit path")

    combined_backend = header + "\n" + source
    forbidden_native_surface = (
        "nvs_open(", "nvs_open_from_partition(", "nvs_close(",
        "nvs_flash_init", "nvs_flash_secure_init", "nvs_flash_generate_keys",
        "nvs_erase_", "esp_efuse", "esp_hmac", "ESP_LOG", "printf(",
        "puts(", "std::cout", "Serial.",
    )
    for token in forbidden_native_surface:
        require(token not in combined_backend,
                f"dormant NVS backend gained forbidden authority: {token}")

    public_class = header.split(
        "class EspIdfCompanionAuthorizationNvsBackend", 1)[1]
    require("erase" not in public_class and "reset" not in public_class,
            "public NVS backend class must expose no erase/reset operation")

    runtime_sources = "\n".join((
        SOURCE.read_text(encoding="utf-8"),
        SELF_CHECK.read_text(encoding="utf-8"),
        NIMBLE_GATT.read_text(encoding="utf-8"),
        NIMBLE_RUNTIME.read_text(encoding="utf-8"),
        AUTHORIZATION_STORAGE.read_text(encoding="utf-8"),
    ))
    require("EspIdfCompanionAuthorizationNvsBackend" not in runtime_sources,
            "dormant NVS backend must not be instantiated by target runtime")
    require("companion_authorization_nvs_backend.hpp" not in runtime_sources,
            "target runtime must not include dormant NVS backend")
    cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    require("companion_authorization_nvs_backend.cpp" in cmake and
            "companion/src/companion_authorization_protected_kv_media.cpp" in cmake and
            "nvs_flash" in cmake,
            "inactive NVS backend and protected-KV media must be build-compiled")

    context_header = AUTHORIZATION_NVS_CONTEXT_HEADER.read_text(encoding="utf-8")
    context_source = AUTHORIZATION_NVS_CONTEXT.read_text(encoding="utf-8")
    for required in (
        "EspIdfCompanionAuthorizationNvsContext",
        "open_existing", "close", "backend", "snapshot",
        "kAuthorizationPartition[] = \"ot_auth\"",
        "kAuthorizationNamespace[] = \"ot_owner\"",
        "kAuthorizationOffset = 0x00F00000U",
        "kAuthorizationSize = 0x00010000U",
        "NVS_READWRITE", "exact_security_configuration_selected",
        "nvs_flash_get_default_security_scheme",
        "nvs_flash_read_security_cfg_v2",
        "nvs_flash_secure_init_partition",
        "nvs_open_from_partition",
        "secure_zero(&security_configuration",
        "return fail_uncertain()",
    ):
        require(required in context_header + "\n" + context_source,
                f"missing fail-closed authorization NVS context: {required}")
    for forbidden in (
        "nvs_flash_init(", "nvs_flash_generate_keys", "nvs_erase_",
        "esp_efuse", "esp_hmac", "provision", "ESP_LOG", "printf(",
        "puts(", "std::cout", "Serial.",
    ):
        require(forbidden not in context_source,
                f"inactive NVS context gained forbidden authority: {forbidden}")
    public_context = context_header.split(
        "class EspIdfCompanionAuthorizationNvsContext", 1)[1]
    require("erase" not in public_context and "reset" not in public_context and
            "retry" not in public_context,
            "public NVS context must expose no erase/reset/retry authority")
    configured_gate = context_source.index(
        "if (!exact_security_configuration_selected())")
    partition_find = context_source.index("esp_partition_find_first(")
    security_read = context_source.index("nvs_flash_read_security_cfg_v2(")
    secure_init = context_source.index("nvs_flash_secure_init_partition(")
    zero_after_init = context_source.index(
        "secure_zero(&security_configuration", secure_init)
    namespace_open = context_source.index("nvs_open_from_partition(")
    require(configured_gate < partition_find < security_read < secure_init <
            zero_after_init < namespace_open,
            "context must gate, read existing config, zero it, then open exactly")
    require("EspIdfCompanionAuthorizationNvsContext" not in runtime_sources and
            "companion_authorization_nvs_context.hpp" not in runtime_sources,
            "inactive NVS context must not enter target runtime composition")


def test_v1_heltec_adapters_surface() -> None:
    header = V1_HELTEC_ADAPTER_HEADER.read_text(encoding="utf-8")
    source = V1_HELTEC_ADAPTER.read_text(encoding="utf-8")
    owner_header = V1_BOND_OWNER_HEADER.read_text(encoding="utf-8")
    owner_source = V1_BOND_OWNER.read_text(encoding="utf-8")
    combined = header + "\n" + source

    for required in (
        'kCompanionV1OwnerNvsNamespace[] = "ot_v1_owner"',
        'kCompanionV1OwnerNvsKey[] = "owner_v0"',
        "public companion::CompanionV1OwnerStoragePort",
        "CompanionV1OwnerStorageSnapshot load() override",
        "commit_absent_and_readback(",
        "public companion::CompanionV1BondInventoryPort",
        "public companion::CompanionV1BondCleanupPort",
        "public companion::CompanionGattTrustedBindingAuthority",
        "CompanionV1BondInventorySnapshot snapshot()",
        "remove_exact_and_verify(",
        "CompanionGattTrustedBindingResult resolve(",
    ):
        require(required in header,
                f"missing V1 Heltec adapter surface: {required}")

    for required in (
        "nvs_open(kCompanionV1OwnerNvsNamespace, NVS_READWRITE",
        "nvs_get_blob(handle_, kCompanionV1OwnerNvsKey",
        "nvs_set_blob(handle_, kCompanionV1OwnerNvsKey",
        "nvs_commit(handle_)",
        "committed.record != record",
        "ble_store_util_bonded_peers",
        "ble_store_util_delete_peer",
        "ble_store_read_our_sec",
        "kMaximumBondReferences = 2",
        'kBondReferenceDomain[] = "OpenTrail/V1/bond-ref"',
        "psa_crypto_init()",
        "psa_hash_compute(PSA_ALG_SHA_256",
        "hash_error != PSA_SUCCESS || digest_size != digest.size()",
        "exact_authenticated_sc_ltk",
        "ble_gap_conn_find",
        "secure_clear(&security_record, sizeof(security_record))",
        "secure_clear(derivation.data(), derivation.size())",
        "secure_clear(digest.data(), digest.size())",
        "ScopedOperation operation(operation_active_)",
    ):
        require(required in source,
                f"missing V1 Heltec adapter gate: {required}")

    resolve = source[source.index(
        "HeltecV4CompanionV1NimbleBondAdapter::resolve("):]
    for required in (
        "next_session_challenge_{1}",
        "if (next_session_challenge_ == 0 ||",
        "next_session_challenge_ > UINT32_MAX)",
        "const std::uint64_t session_challenge = next_session_challenge_++",
        "claim.session_challenge = session_challenge",
    ):
        require(required in header + "\n" + resolve,
                f"missing boot-local monotonic session challenge gate: {required}")
    require(resolve.index("return cached_result_") <
            resolve.index("if (next_session_challenge_ == 0 ||") <
            resolve.index("next_session_challenge_++") <
            resolve.index("cached_ = true"),
            "same tuple must return cached challenge and only a successful new tuple may advance it")
    require("kPrivateConnectionBytes = sizeof(std::uint64_t)" in resolve and
            "static_cast<std::uint32_t>(session_challenge)" in resolve and
            "force_nonzero(session_challenge)" not in resolve and
            "force_nonzero(provisional_session_nonce)" not in resolve and
            "read_u32_be" not in resolve,
            "session challenge and normal-session nonce must share the bounded counter, not random bytes")
    require(resolve.index("next_session_challenge_ > UINT32_MAX)") <
            resolve.index("random_.state()") <
            resolve.index("random_.fill(") <
            resolve.index("next_session_challenge_++") <
            resolve.index("static_cast<std::uint32_t>(session_challenge)") <
            resolve.index("cached_ = true"),
            "nonce exhaustion must fail before entropy and narrowing, with allocation only after successful entropy")

    initial_commit = source[
        source.index("HeltecV4CompanionV1OwnerStorage::commit_absent_and_readback("):
        source.index("HeltecV4CompanionV1NimbleBondAdapter::")
    ]
    initial_mutation_tail = initial_commit[
        initial_commit.index("if (nvs_set_blob("):
    ]
    require(initial_mutation_tail.index("nvs_set_blob(") <
            initial_mutation_tail.index("nvs_commit(") <
            initial_mutation_tail.index("committed.record != record"),
            "V1 owner commit must set, commit, then require byte-exact readback")
    require(initial_mutation_tail.count(
                "CompanionV1OwnerStorageError::uncertain") >= 3 and
            "CompanionV1OwnerStorageError::failed" not in initial_mutation_tail and
            "CompanionV1OwnerStorageError::not_ready" not in initial_mutation_tail and
            "CompanionV1OwnerStorageError::conflict" not in initial_mutation_tail,
            "every failure after V1 owner mutation begins must remain uncertain")

    owner_surfaces = combined + "\n" + owner_header + "\n" + owner_source
    for forbidden in (
        "replace_exact_and_readback(",
        "stage_replacement(",
        "confirm_replacement(",
        "abort_replacement(",
        "authorize_replacement_controller(",
        "defer_replacement_publication(",
        "replacement_candidate_staged",
        "replacement_commit_in_progress",
        "replacement_cleanup_required",
        "replacement_ready",
    ):
        require(forbidden not in owner_surfaces,
                f"V1 owner/storage surfaces must expose no phone replacement capability: {forbidden}")

    claim_authority = owner_source[
        owner_source.index("CompanionV1GattAuthorizationAuthority::apply_claim("):
        owner_source.index("CompanionV1GattAuthorizationAuthority::release_connection(")
    ]
    replacement_gate = (
        "if (purpose == CompanionAuthorizationPurpose::replace_controller)")
    require(replacement_gate in claim_authority and
            "CompanionAuthorizationDenyReason::unsupported" in claim_authority,
            "legacy replace_controller decode must fail closed as unsupported in V1")
    require(claim_authority.index(replacement_gate) <
            claim_authority.index("if (!claim.link_encrypted") <
            claim_authority.index("owner_.authorize_controller("),
            "replace_controller must be rejected before claim validation or owner authority")
    require("CompanionAuthorizationClaimOutcome::replaced" not in claim_authority,
            "V1 owner authority must never publish a Replaced outcome")

    cleanup = source[
        source.index("HeltecV4CompanionV1NimbleBondAdapter::remove_exact_and_verify("):
        source.index("HeltecV4CompanionV1NimbleBondAdapter::resolve(")
    ]
    require(cleanup.index("find_exact_private_peer_identity(private_reference)") <
            cleanup.index("ble_store_util_delete_peer(") and
            cleanup.index("ble_store_util_delete_peer(") <
            cleanup.index("const auto verified = nimble_bond_snapshot()") <
            cleanup.index("verified.bond_count + 1U != prior_bond_count"),
            "V1 bond cleanup must resolve exactly, delete once, and verify fresh absence")
    require("ble_store_util_delete_oldest_peer" not in source and
            "ble_store_clear" not in source,
            "V1 bond cleanup must expose no broad or oldest-bond eviction")

    require(header.count("OAP0") == 1 and "OAP0" not in source and
            "CompanionAuthorizationProtectedStore" not in combined and
            "nvs_open_from_partition" not in combined and
            "ot_auth" not in combined,
            "ordinary V1 owner storage must have no protected OAP0 API or partition path")
    for forbidden in (
        "nvs_erase", "nvs_flash_", "ESP_LOG", "printf(", "puts(",
        "ble_addr_t", "ble_store_value_sec", "peer_id_addr", "ltk",
    ):
        require(forbidden not in header,
                f"V1 adapter header exposes forbidden private surface: {forbidden}")
    for forbidden in ("nvs_erase", "ESP_LOG", "printf(", "puts("):
        require(forbidden not in source,
                f"V1 adapter gained erase or logging surface: {forbidden}")

    cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    require('"companion_v1_heltec_adapters.cpp"' in cmake and
            "companion/src/companion_v1_bond_owner.cpp" in cmake,
            "target must link both the V1 Heltec adapters and shared bond owner")


def test_protected_root_key_roster_adapter_surface() -> None:
    header = PROTECTED_ROOT_KEY_ROSTER_HEADER.read_text(encoding="utf-8")
    source = PROTECTED_ROOT_KEY_ROSTER.read_text(encoding="utf-8")
    combined = header + "\n" + source

    for required in (
        "EspIdfProtectedRootKeyRosterAdapter",
        "ProtectedRootKeyRosterReadResult",
        "kProtectedRootKeyRosterSlotCount = 6U",
        "EFUSE_BLK_KEY0", "EFUSE_BLK_KEY1", "EFUSE_BLK_KEY2",
        "EFUSE_BLK_KEY3", "EFUSE_BLK_KEY4", "EFUSE_BLK_KEY5",
        "attempted_", "active_", "poisoned_", "proven_unused",
        "if (!normalize_purpose(raw_purpose, slot.purpose))",
        "proven_unused &&",
    ):
        require(required in combined,
                f"missing fail-closed key-roster boundary: {required}")

    allowed_apis = {
        "esp_efuse_get_key_purpose",
        "esp_efuse_get_key_dis_read",
        "esp_efuse_get_key_dis_write",
        "esp_efuse_get_keypurpose_dis_write",
        "esp_efuse_key_block_unused",
    }
    called_apis = set(re.findall(
        r"\b(esp_efuse_[a-z0-9_]+)\s*\(", source))
    require(called_apis == allowed_apis,
            "adapter must call exactly the five admitted decoded APIs")
    for api in allowed_apis:
        require(source.count(f"{api}(") == 1,
                f"adapter source must contain exactly one call site: {api}")

    purpose_gate = source.index(
        "if (!normalize_purpose(raw_purpose, slot.purpose))")
    first_following_read = source.index("esp_efuse_get_key_dis_read(")
    require(purpose_gate < first_following_read,
            "invalid purpose must deny before any other slot metadata read")

    for forbidden in (
        "esp_efuse_get_key(", "esp_efuse_read_block(",
        "esp_efuse_read_field_blob(", "esp_efuse_write",
        "esp_efuse_set_", "esp_efuse_batch", "esp_hmac",
        "nvs_", "ESP_LOG", "printf(", "puts(", "std::cout",
        "std::cerr", "fstream", "filesystem", "subprocess", "serial",
        "uart", "usb", "provisioned{", "reserved{",
    ):
        require(forbidden not in combined,
                f"key-roster adapter gained forbidden surface: {forbidden}")
    require("companion_protected_root_inventory" not in combined,
            "coarse roster must not publish complete inventory evidence")

    cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    linked_source_tokens = admitted_target_sources(cmake)
    other_linked_sources = []
    for token in linked_source_tokens:
        if token == "companion_protected_root_key_roster_adapter.cpp":
            continue
        if token.startswith("${OPENTRAIL_COMPONENT_ROOT}/"):
            suffix = token.removeprefix("${OPENTRAIL_COMPONENT_ROOT}/")
            path = ROOT / "firmware" / "components" / Path(suffix)
        elif token.startswith("${OPENTRAIL_CONFIRMATION_ADAPTER}/"):
            path = TARGET.parent / "heltec_v4_security_eval/main/noise_adapter" / token.removeprefix("${OPENTRAIL_CONFIRMATION_ADAPTER}/")
        else:
            path = TARGET / "main" / token
        require(path.is_file(), f"linked source is missing: {token}")
        other_linked_sources.append(path)
    require(len(other_linked_sources) == 80,  # D-371: + heltec_board_check.cpp; A11 step 3: + 2; I-515: + 1; OT-0712: + 1
            "non-injection gate must scan every other linked source")
    runtime_sources = "\n".join(
        path.read_text(encoding="utf-8") for path in other_linked_sources)
    require("EspIdfProtectedRootKeyRosterAdapter" not in runtime_sources and
            "companion_protected_root_key_roster_adapter.hpp" not in
            runtime_sources,
            "build-only key-roster adapter must have no runtime call path")


def test_protected_root_configuration_security_adapter_surface() -> None:
    header = PROTECTED_ROOT_CONFIGURATION_SECURITY_HEADER.read_text(
        encoding="utf-8")
    source = PROTECTED_ROOT_CONFIGURATION_SECURITY.read_text(encoding="utf-8")
    combined = header + "\n" + source

    for required in (
        "EspIdfProtectedRootConfigurationSecurityAdapter",
        "ProtectedRootConfigurationSecurityReadResult",
        "normalize_protected_root_nvs_build_configuration",
        "CONFIG_NVS_ENCRYPTION",
        "CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC",
        "CONFIG_NVS_SEC_KEY_PROTECT_USING_FLASH_ENC",
        "CONFIG_NVS_SEC_KEY_PROTECT_NONE",
        "CONFIG_NVS_SEC_HMAC_EFUSE_KEY_ID",
        "esp_secure_boot_enabled()",
        "esp_efuse_is_flash_encryption_enabled()",
        "esp_efuse_read_field_bit(ESP_EFUSE_ENABLE_SECURITY_DOWNLOAD)",
        "esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE)",
        "attempted_", "active_", "poisoned_",
    ):
        require(required in combined,
                f"missing configuration/security boundary: {required}")

    require(source.count("esp_secure_boot_enabled()") == 1 and
            source.count("esp_efuse_is_flash_encryption_enabled()") == 1 and
            source.count("esp_efuse_read_field_bit(") == 2,
            "configuration/security source must retain four exact call sites")
    secure_boot = source.index("esp_secure_boot_enabled()")
    flash_encryption = source.index(
        "esp_efuse_is_flash_encryption_enabled()")
    secure_download = source.index(
        "esp_efuse_read_field_bit(ESP_EFUSE_ENABLE_SECURITY_DOWNLOAD)")
    download_disabled = source.index(
        "esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE)")
    require(secure_boot < flash_encryption < secure_download < download_disabled,
            "configuration/security metadata call order drifted")

    for forbidden in (
        "nvs_flash_read_security_cfg", "nvs_flash_generate_keys",
        "esp_hmac", "esp_efuse_get_key", "esp_efuse_read_block",
        "esp_efuse_read_field_blob", "esp_efuse_write",
        "esp_efuse_set_", "esp_efuse_batch", "ESP_LOG", "printf(",
        "puts(", "std::cout", "std::cerr", "fstream", "filesystem",
        "subprocess", "SerialPort", "serial_", "uart_", "usb_",
        "reset", "erase",
    ):
        require(forbidden not in combined,
                f"configuration/security adapter gained forbidden surface: {forbidden}")

    cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    linked_source_tokens = admitted_target_sources(cmake)
    other_linked_sources = []
    for token in linked_source_tokens:
        if token == "companion_protected_root_configuration_security_adapter.cpp":
            continue
        if token.startswith("${OPENTRAIL_COMPONENT_ROOT}/"):
            suffix = token.removeprefix("${OPENTRAIL_COMPONENT_ROOT}/")
            path = ROOT / "firmware" / "components" / Path(suffix)
        elif token.startswith("${OPENTRAIL_CONFIRMATION_ADAPTER}/"):
            path = TARGET.parent / "heltec_v4_security_eval/main/noise_adapter" / token.removeprefix("${OPENTRAIL_CONFIRMATION_ADAPTER}/")
        else:
            path = TARGET / "main" / token
        require(path.is_file(), f"linked source is missing: {token}")
        other_linked_sources.append(path)
    require(len(other_linked_sources) == 80,  # D-371: + heltec_board_check.cpp; A11 step 3: + 2; I-515: + 1; OT-0712: + 1
            "configuration/security gate must scan every other linked source")
    runtime_sources = "\n".join(
        path.read_text(encoding="utf-8") for path in other_linked_sources)
    require("EspIdfProtectedRootConfigurationSecurityAdapter" not in
            runtime_sources and
            "companion_protected_root_configuration_security_adapter.hpp" not in
            runtime_sources,
            "build-only configuration/security adapter gained a runtime path")


def test_display_surface() -> None:
    source = without_lora_link_test(SOURCE.read_text(encoding="utf-8"))
    owner_header = DISPLAY_OWNER_HEADER.read_text(encoding="utf-8")
    owner = DISPLAY_OWNER.read_text(encoding="utf-8")
    battery_header = BATTERY_HEADER.read_text(encoding="utf-8")
    battery_source = BATTERY_SOURCE.read_text(encoding="utf-8")
    gnss_header = GNSS_HEADER.read_text(encoding="utf-8")
    gnss_source = GNSS_SOURCE.read_text(encoding="utf-8")
    adapter_header = DISPLAY_ADAPTER_HEADER.read_text(encoding="utf-8")
    adapter = DISPLAY_ADAPTER.read_text(encoding="utf-8")
    logo = DISPLAY_LOGO.read_text(encoding="utf-8")
    footer_header = COMPACT_FOOTER_HEADER.read_text(encoding="utf-8")
    footer = COMPACT_FOOTER.read_text(encoding="utf-8")

    exact_constants = (
        "kHeltecV4OledSdaGpio = 17",
        "kHeltecV4OledSclGpio = 18",
        "kHeltecV4OledResetGpio = 21",
        "kHeltecV4VextControlGpio = 36",
        "kHeltecV4VextEnableLevel = 0",
        "kHeltecV4OledAddress = 0x3C",
        "kHeltecV4OledClockHz = 400000",
    )
    for constant in exact_constants:
        require(constant in adapter_header,
                f"missing exact Heltec OLED candidate binding: {constant}")
    for required in (
        "kDisplayWidth = 128", "kDisplayHeight = 64",
        "esp_lcd_new_panel_ssd1306", "vendor_config.height = kDisplayHeight",
        "panel_config.bits_per_pixel = 1", "esp_lcd_panel_reset",
        "esp_lcd_panel_init", "esp_lcd_panel_mirror(panel_, true, true)",
        "esp_lcd_panel_disp_on_off(panel_, true)",
        "esp_lcd_panel_draw_bitmap",
    ):
        require(required in adapter,
                f"missing bounded SSD1315-compatible OLED adapter gate: {required}")
    require("kHeltecV4VextEnableLevel" in adapter and
            "gpio_set_level" in adapter,
            "documented Vext LOW-on candidate must be explicitly driven")
    require("record_failure" in adapter and
            "display unavailable step=%s code=%d" in adapter,
            "OLED adapter failures must become privacy-safe unavailability")

    require("display failure is latched unavailable" in owner_header and
            "never controls BLE or heartbeat" in owner_header,
            "display owner must document its fail-independent boundary")
    require("status_.available = false" in owner and
            "if (!started_ || !status_.available)" in owner,
            "display owner must latch initialization/render failure unavailable")
    require("start_companion_nimble_runtime" not in owner and
            "service_companion_nimble_runtime" not in owner,
            "display owner must not own BLE runtime authority")
    phase_frames = {
        "advertising": "StartupDisplayFrame::ble_advertising",
        "connected": "StartupDisplayFrame::ble_connected",
        "restart_wait": "StartupDisplayFrame::ble_retrying",
        "contained": "StartupDisplayFrame::ble_error",
    }
    for phase, frame in phase_frames.items():
        pattern = rf"CompanionBleRuntimePhase::{phase}.*?return {re.escape(frame)};"
        require(re.search(pattern, owner, re.DOTALL) is not None,
                f"typed BLE runtime phase lacks display mapping: {phase}")
    require('return "BLE ADVERTISING"' in owner,
            "advertising text must be available only through the typed frame")

    footer_codes = {
        "ble_starting": "BleCode::starting",
        "ble_advertising": "BleCode::advertising",
        "ble_connected": "BleCode::connected",
        "ble_retrying": "BleCode::retrying",
        "ble_error": "BleCode::error",
    }
    for frame, code in footer_codes.items():
        require(re.search(
            rf"StartupDisplayFrame::{frame}.*?snapshot\.ble = {code};",
            owner, re.DOTALL) is not None,
            f"typed BLE frame lacks compact footer code: {frame}")
    require("Snapshot snapshot{}" in owner and
            "snapshot.battery_percent = status.battery_percent" in owner and
            "snapshot.gps_satellites = status.gps_satellites" in owner and
            "status.freshness" in owner and
            "ActivityOwner activity{" in owner,
            "target footer must consume caller-owned live metrics and freshness")
    require("case StartupDisplayFrame::logo:" in owner and
            "case StartupDisplayFrame::self_check_failed:" in owner and
            "page = {};" in owner and "return false;" in owner,
            "logo and SELF CHECK FAIL must bypass the compact BLE footer")
    require("view.footer.columns.begin()" in adapter and
            "kStatusPage = 7" in adapter and
            "kDisplayWidth = 128" in adapter and
            "view.has_footer" in adapter and
            "view.footer.columns.end()" in adapter and
            "pixels.begin() + kStatusPage * kDisplayWidth" in adapter,
            "OLED adapter must copy the exact supplied 128-column page into page 7")
    presentation_header = (TARGET / "main" / "heltec_oled_presentation.hpp").read_text(encoding="utf-8")
    presentation = (TARGET / "main" / "heltec_oled_presentation.cpp").read_text(encoding="utf-8")
    render = adapter.split("bool HeltecV4Oled::render(const StartupDisplayView& view)", 1)[1].split(
        "bool HeltecV4Oled::render_pairing_pin", 1)[0]
    # D-081: the logo is drawn from a copy whose blank bottom row (row 7) carries
    # the firmware version; the artwork itself is not altered.
    require("auto logo = kTrailStartupLogoSsd1306;" in render and
            "logo, ui::oled_presentation::kRows - 1," in render and
            "kDisplayHeight, logo.data());" in render and
            "if (view.frame == StartupDisplayFrame::logo)" in render and
            "presentation_.present(view, now_ms," in render and "frame.pixels.data()" in render and
            "configuration_name_.data()" in render and "configuration_clock_" in render and
            "auto pixels" not in render and
            "HeltecOledPresentation presentation_{}" in adapter_header,
            "non-logo panel frames must use the tested presentation mapper while preserving the logo")
    # D-081: the version row only works while the logo leaves page 7 blank.
    logo_source = (TARGET / "main" / "trail_startup_logo.hpp").read_text(encoding="utf-8")
    logo_bytes = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{2})", logo_source)][-1024:]
    require(len(logo_bytes) == 1024 and not any(logo_bytes[7 * 128:]),
            "startup logo must keep its bottom row blank for the firmware version (D-081)")
    time_gate = adapter.split("bool HeltecV4Oled::admit_display_time", 1)[1].split(
        "bool HeltecV4Oled::initialize", 1)[0]
    pairing_render = adapter.split("bool HeltecV4Oled::render_pairing_pin", 1)[1].split(
        "bool HeltecV4Oled::conceal", 1)[0]
    require("esp_timer_get_time()" in time_gate and "observed_us < 0" in time_gate and
            "static_cast<std::uint64_t>(observed_us) < last_display_us_" in time_gate and
            "now_ms = last_display_us_ / 1'000" in time_gate and
            '(void)conceal();' in time_gate and 'record_failure("display-clock"' in time_gate and
            render.index("admit_display_time(now_ms)") < render.index("StartupDisplayFrame::logo") and
            pairing_render.index("admit_display_time(now_ms)") < pairing_render.index("draw_pairing_page") and
            '(void)conceal();' in render and
            'record_failure("panel-draw"' in render,
            "all display paths must admit time before drawing and conceal after time/draw failures")
    conceal = adapter.split("bool HeltecV4Oled::conceal()", 1)[1]
    require("static constexpr std::array<std::uint8_t, kTrailStartupLogoBytes> blank{}" in conceal and
            "initialized_ = false" in conceal,
            "concealment must avoid another stack framebuffer and latch display unavailable")
    require("view.footer" not in render and "draw_status_text" not in render,
            "normal presentation must not mix an old footer over exclusive safety surfaces")
    require("PresentationOwner owner_{}" in presentation_header and
            "return owner_.present(snapshot, now_ms)" in presentation and
            "snapshot.failure = true" in presentation and
            "snapshot.reset_confirmation = true" in presentation and
            "snapshot.reset_in_progress = true" in presentation,
            "mapper must preserve rollback containment and exact reset/failure surfaces")
    require("view.phone_ready ? PhoneState::ready : PhoneState::unknown" in presentation and
            "snapshot.region_configured = true" not in presentation and
            "view.footer" not in presentation and
            "snapshot.clock = clock" in presentation and
            "snapshot.device_name = name" in presentation and
            'return "SELF CHECK FAIL"' in owner,
            "mapper must take typed Ready/configuration/time while never inferring authority or telemetry from raw status")
    require("view_.phone_ready == view.phone_ready" in owner and
            "view.phone_ready = snapshot.phone_ready" in owner,
            "phone authority changes must invalidate the retained normal view")
    for required in (
        'kPairingLabel[] = "PAIR"',
        "kPairingDigitsScale = 2",
        "view.digits.data()",
        "view.digits.size()",
        "(kDisplayWidth - pixel_width) / 2",
        "pixels.fill(0)",
        'record_failure("pairing-draw", result)',
    ):
        require(required in adapter,
                f"pairing OLED page is missing: {required}")
    for digit in range(10):
        require(f"case '{digit}':" in adapter,
                f"pairing OLED font is missing digit {digit}")
    require("PairingPinDisplayPortAdapter final" in owner_header and
            "CompanionPairingPinDisplayPort" in owner_header and
            "pairing_view.digits.fill('\\0')" in owner and
            "pairing_pin_visible_" in owner_header and
            "port_.render(view_)" in owner and
            "port_.conceal()" in owner and
            "bool HeltecV4Oled::conceal()" in adapter and
            "esp_lcd_panel_disp_on_off(panel_, false)" in adapter and
            "1 - kHeltecV4VextEnableLevel" in adapter,
            "target pairing display must remain transient and restore normal view")
    require(re.search(r"ESP_LOG[^\n]*(digits|pin|passkey)", adapter,
                      re.IGNORECASE) is None,
            "pairing PIN must not enter OLED logs")
    require("kWidth = 128" in footer_header and
            "render_text(page, 1U, fields.battery)" in footer and
            "render_text(page, 51U, fields.gps)" in footer and
            "render_text(page, 89U, fields.ble)" in footer,
            "target must reuse the accepted compact footer geometry")
    for forbidden_binding in (
        "battery_metric_from_power", "GpsProvider", "RadioTransport",
    ):
        require(forbidden_binding not in "\n".join(
                    (source, owner_header, owner, adapter_header, adapter)),
                f"target gained an unadmitted telemetry binding: {forbidden_binding}")

    for required in (
        "GPIO_NUM_37", "ADC_CHANNEL_0", "kDividerNumerator = 490",
        "adc_cali_create_scheme_curve_fitting", "DividerGuard",
        "gpio_set_level(kAdcControl, 1) == ESP_OK",
    ):
        require(required in battery_source,
                f"missing audited Heltec V4 battery binding: {required}")
    require("voltage-derived and is not fuel-gauge accuracy" in battery_header and
            "kEmptyMillivolts = 3300" in battery_header and
            "kFullMillivolts = 4200" in battery_header,
            "battery percentage must remain explicitly approximate and bounded")

    for required in (
        "kHeltecV4GnssEnableGpio = 34",
        "kHeltecV4GnssResetGpio = 42",
        "kHeltecV4GnssRxGpio = 39",
        "kHeltecV4GnssTxGpio = 38",
        "kHeltecV4GnssBaud = 9'600",
        "kHeltecV4GnssEnableLevel = 0",
        "kHeltecV4GnssInactiveLevel = 1",
        "kHeltecV4GnssResetAssertedLevel = 0",
        "kHeltecV4GnssResetReleasedLevel = 1",
    ):
        require(required in gnss_header,
                f"missing audited Heltec V4 GNSS binding: {required}")
    require("uart_driver_install" in gnss_source and
            "uart_read_bytes" in gnss_source and
            "observer_.ingest" in gnss_source and
            "contain_failure" in gnss_source and
            "uart_driver_delete" in gnss_source,
            "GNSS adapter must remain a bounded UART satellite observer")
    # OT-0101e validates coordinate shape transiently so a receiver quality
    # flag with no usable position cannot be presented as a fix. The parser
    # clears its bounded probes on completion, rejection and idle timeout;
    # no coordinate is exposed by the adapter or written to diagnostics.
    require("clear_candidate_position();" in gnss_source and
            "observer_.expire_partial(now_ms)" in gnss_source,
            "GNSS coordinate probes must be cleared and timed out")
    for forbidden in ("altitude", "ESP_LOG", "printf("):
        require(forbidden not in gnss_source,
                f"GNSS adapter must not retain or emit private data: {forbidden}")

    for required in (
        "kBatterySamplePeriodMs = 30'000",
        "kBatteryFreshForMs = 60'000",
        "kGnssFreshForMs = 5'000",
        "g_gnss.service(elapsed_ms)",
        "opentrail::heltec_v4::battery_read()",
        "GnssSatelliteState::valid",
        "ObservationState::invalid",
        "show_compact_status",
    ):
        require(required in source,
                f"application lacks live compact-status binding: {required}")

    display_start = source.index("observe_display_result(g_startup_display.start())")
    self_check_start = source.index("if (!run_companion_codec_self_check() ||")
    pass_log = source.index("companion boot self-check PASS")
    runtime_start = source.index("start_companion_nimble_runtime(")
    runtime_service = source.index("service_companion_nimble_runtime(elapsed_ms)")
    typed_status = source.index("const auto runtime_status =")
    require(display_start < self_check_start < pass_log < runtime_start <
            runtime_service < typed_status,
            "logo, self-check, runtime, and typed status order changed")
    require("kMinimumLogoPeriodMs = 5000" in source and
            "render_now_ms - logo_shown_at_ms >= kMinimumLogoPeriodMs" in source and
            source.index("observe_display_result(g_startup_display.start())") <
            source.index("const auto logo_shown_at_ms =") and
            "boot_started_at_ms" not in source,
            "startup logo must remain visible before typed BLE status replaces it")
    require("startup display unavailable; runtime continues" in source,
            "display failure must explicitly preserve runtime progress")

    require("kTrailStartupLogoWidth = 128" in logo and
            "kTrailStartupLogoHeight = 64" in logo and
            "static_assert(kTrailStartupLogoSsd1306.size() == 1024)" in logo,
            "startup logo must remain an exact 128x64 one-bit asset")
    logo_array = re.search(
        r"kTrailStartupLogoSsd1306\s*=\s*\{(.*?)\};", logo, re.DOTALL)
    require(logo_array is not None, "startup logo byte array is missing")
    logo_bytes = [
        int(value, 16)
        for value in re.findall(r"0x([0-9A-Fa-f]{2})", logo_array.group(1))
    ]
    require(len(logo_bytes) == 1024, "startup logo must contain exactly 1024 bytes")
    require(any(value != 0 for value in logo_bytes) and
            any(value != 0xFF for value in logo_bytes),
            "startup logo must be neither blank nor all-on")
    require("LIMITED UNDERGROUND" in logo and "MeshTrail" in logo and "Linked Route" in logo,
            "startup asset must describe the accepted MeshTrail identity (D-091)")
    require(hashlib.sha256(bytes(logo_bytes)).hexdigest() ==
            "e6a3e6ffe9ad61aebb93a101597e3b9a4f9fd646081e50efee8921512e626227",  # D-091 Linked Route
            "startup logo bitmap changed without explicit visual admission")


def test_application_surface() -> None:
    source = without_lora_link_test(SOURCE.read_text(encoding="utf-8"))
    self_check = SELF_CHECK.read_text(encoding="utf-8")

    nimble_gatt = NIMBLE_GATT.read_text(encoding="utf-8")
    nimble_runtime = NIMBLE_RUNTIME.read_text(encoding="utf-8")
    runtime_owner = BLE_RUNTIME_OWNER.read_text(encoding="utf-8")
    require("run_companion_codec_self_check" in source,
            "missing deterministic boot codec self-check")
    require("kExpectedInfo" in source and
            "kExpectedAction" in source and
            "kExpectedFragment" in source,
            "self-check must compare exact OTB0, OTA0, and OTC0 vectors")
    require("companion boot self-check PASS" in source,
            "missing fixed combined PASS record")
    require("companion boot self-check FAIL" in source,
            "missing fixed combined FAIL record")
    require("run_companion_request_coordinator_self_check" in source,
            "missing coordinator self-check call")
    require("run_companion_gatt_session_self_check" in source,
            "missing GATT-session lifecycle self-check call")
    require("run_companion_gatt_authorization_self_check" in source,
            "missing restricted authorization lifecycle self-check call")
    require("run_companion_gatt_authorization_adapter_self_check" in source,
            "missing callback-adapter self-check call")
    require("run_ordinary_storage_self_check" in source,
            "missing authorization-storage self-check call")
    require("run_companion_ble_runtime_owner_self_check" in source,
            "missing BLE-runtime-owner self-check call")
    require("companion_nimble_gatt_definition_self_check" in source,
            "missing NimBLE GATT definition self-check call")
    require("start_companion_nimble_runtime" in source and
            "service_companion_nimble_runtime" in source,
            "application must own the bounded NimBLE runtime")
    require("FixedSnapshotAuthority" in self_check and
            "FixedActionAuthority" in self_check,
            "coordinator self-check must use fixed injected authorities")
    for vector in (
        "kActionRequest", "kActionResponse",
        "kSnapshotRequest", "kSnapshotResponse",
    ):
        require(vector in self_check,
                f"coordinator self-check missing exact vector: {vector}")
    require("replayed_cached_response" in self_check,
            "coordinator self-check must prove cached duplicate replay")
    require("observation.prepare_calls != 1" in self_check and
            "observation.commit_calls != 1" in self_check and
            "observation.applied_calls != 1" in self_check,
            "coordinator self-check must reject duplicate authority reapply")
    require("contain_self_check_failure" in source and
            "vTaskSuspend(nullptr)" in source,
            "codec failure must suspend before heartbeat")
    require("companion runtime started" in source and
            "companion runtime FAIL" in source,
            "missing fixed runtime startup/containment records")
    require("heartbeat elapsed_ms=%llu" in source,
            "missing privacy-safe heartbeat")
    require("esp_timer_get_time" in source,
            "heartbeat must use boot-local monotonic time")
    self_check_call = source.index("if (!run_companion_codec_self_check() ||")
    coordinator_call = source.index(
        "run_companion_request_coordinator_self_check()")
    gatt_session_call = source.index(
        "run_companion_gatt_session_self_check()")
    gatt_authorization_call = source.index(
        "run_companion_gatt_authorization_self_check()")
    gatt_adapter_call = source.index(
        "run_companion_gatt_authorization_adapter_self_check()")
    # A11 step 2: per-build wrapper (companion_authorization_storage.hpp).
    authorization_storage_call = source.index(
        "run_ordinary_storage_self_check()")
    runtime_owner_check_call = source.index(
        "run_companion_ble_runtime_owner_self_check()")
    gatt_definition_call = source.index(
        "companion_nimble_gatt_definition_self_check()")
    pass_log = source.index("companion boot self-check PASS")
    runtime_start = source.index("start_companion_nimble_runtime(")
    startup_log = source.index("companion runtime started")
    heartbeat_log = source.index("heartbeat elapsed_ms=%llu")
    require(self_check_call < coordinator_call < gatt_session_call < gatt_authorization_call < gatt_adapter_call < authorization_storage_call < runtime_owner_check_call < gatt_definition_call < pass_log < runtime_start < startup_log < heartbeat_log,
            "all self-checks must gate runtime startup and heartbeat")
    require("FixedBleRuntimePort" in self_check and
            "CompanionBleRuntimeOwner owner" in self_check and
            "authorization_claims_closed" in self_check and
            "normal_commands_closed" in self_check,
            "boot runtime-owner self-check must remain deterministic and denied")

    for vector in (
        "kAuthorizationProtocolInfo", "kAuthorizationClaimStart",
        "kAuthorizationPending", "kAuthorizationAccepted",
    ):
        require(vector in self_check,
                f"authorization self-check missing exact vector: {vector}")
    require("observation.authorization_calls != 0" in self_check and
            "observation.authorization_calls != 1" in self_check,
            "authorization check must prove no early and exactly one authority call")
    require("CompanionGattAuthorizationCallbackAdapter adapter" in self_check and
            "port.response_is(kAuthorizationPending)" in self_check and
            "port.response_is(kAuthorizationAccepted)" in self_check and
            "port.response_is(kActionResponse)" in self_check,
            "callback-adapter self-check must prove exact provisional promotion and normal response")

    gatt_authorization = GATT_AUTHORIZATION.read_text(encoding="utf-8")
    for required in (
        "kCompanionAuthorizationMinimumAttMtu",
        "kCompanionAuthorizationPendingDeliveryToken",
        "kCompanionAuthorizationTerminalDeliveryToken",
        "indication_sink_.reserve",
        "authority_.apply_claim",
        "CompanionGattAuthorizationPhase::awaiting_authority",
        "transport_generation",
        "ScopedOperation operation(operation_active_)",
    ):
        require(required in gatt_authorization,
                f"missing restricted authorization lifecycle gate: {required}")
    require(gatt_authorization.index("indication_sink_.reserve") <
            gatt_authorization.index("authority_.apply_claim"),
            "terminal capacity reservation must precede authorization mutation")

    gatt_session = GATT_SESSION.read_text(encoding="utf-8")
    gatt_adapter = GATT_AUTHORIZATION_ADAPTER.read_text(encoding="utf-8")
    authorization_persistence = AUTHORIZATION_PERSISTENCE.read_text(
        encoding="utf-8")
    authorization_storage = AUTHORIZATION_STORAGE.read_text(encoding="utf-8")
    for required in (
        "nimble_port_init", "register_companion_nimble_gatt_service",
        'extern "C" void ble_store_config_init(void);',
        "ble_store_config_init();",
        "xTaskCreatePinnedToCore", "ble_gap_adv_start",
        "BLE_HS_IO_DISPLAY_ONLY", "sm_bonding = 1", "sm_mitm = 1",
        "sm_sc = 1", "StaticQueue_t", "std::atomic<bool>",
        # A11 step 2: the admission each build runs with (nvs_encryption_not_configured
        # in bench builds) comes from companion_authorization_storage.hpp.
        "kOrdinaryStorageAdmission", "connection_termination_failed",
        "ble_gap_terminate", "45000", "2000",
        "observe_host_run_exit", "host_started_ && !host_run_exited_",
    ):
        require(required in nimble_runtime,
                f"missing bounded NimBLE runtime gate: {required}")
    configure_bonding = nimble_runtime[
        nimble_runtime.index("bool configure_secure_connections_bonding() override"):
        nimble_runtime.index("bool register_protected_service() override")
    ]
    initialize_stack = nimble_runtime[
        nimble_runtime.index("bool initialize_stack() override"):
        nimble_runtime.index("bool configure_secure_connections_bonding() override")
    ]
    runtime_start_sequence = nimble_runtime[
        nimble_runtime.index("start_companion_nimble_runtime("):
        nimble_runtime.index("service_companion_nimble_runtime(")
    ]
    owner_start_sequence = runtime_owner[
        runtime_owner.index("CompanionBleRuntimeOwner::start("):
        runtime_owner.index("CompanionBleRuntimeOwner::host_synced(")
    ]
    require("nimble_port_init()" in initialize_stack and
            runtime_start_sequence.index("nvs_flash_init()") <
            runtime_start_sequence.index("g_runtime_owner.start") and
            owner_start_sequence.index("port_.initialize_stack()") <
            owner_start_sequence.index(
                "port_.configure_secure_connections_bonding()"),
            "NVS must initialize before the owner starts NimBLE, then security/reset restoration")
    require(configure_bonding.count("ble_store_config_init();") == 1 and
            "g_factory_reset_marker == nullptr" in configure_bonding and
            configure_bonding.index("ble_store_config_init();") <
            configure_bonding.index(
                "g_factory_reset_bonds->set_store_access_ready(true)") <
            configure_bonding.index("g_factory_reset_marker->load()") <
            configure_bonding.index("g_v1_owner_bridge->restore()") <
            configure_bonding.rindex("g_factory_reset_executor->restore()"),
            "the live NimBLE store and marker must gate orphan-bond reconciliation before final reset-domain verification")
    committed_gate = configure_bonding[
        configure_bonding.index(
            "if (reset_marker_snapshot.state !="):
        configure_bonding.index("const auto owner_restored")
    ]
    require("DeviceFactoryResetPhase::completion_receipt_pending" in
                committed_gate and
            "g_factory_reset_executor->restore()" in committed_gate and
            "return complete_committed_reset();" in committed_gate and
            "consume_committed_receipt()" in committed_gate,
            "a committed marker must resume reset cleanup or consume its completion receipt before restoring an owner")
    reset_cleanup = configure_bonding[
        configure_bonding.index(
            "const auto complete_committed_reset"):
        configure_bonding.index(
            "DeviceFactoryResetResult reset_restored")
    ]
    require("show_factory_reset_confirmation()" not in reset_cleanup and
            reset_cleanup.index("show_factory_reset_in_progress()") <
            reset_cleanup.index("while (true)") <
            reset_cleanup.index("continue_cleanup()") <
            reset_cleanup.index(
                "DeviceFactoryResetPhase::") <
            reset_cleanup.index("esp_restart()") <
            reset_cleanup.index("vTaskDelay") and
            "kFactoryResetRetryDelayMs" in reset_cleanup and
            "return false" not in reset_cleanup,
            "cold committed-reset recovery must render RESETTING and retry verified erasure until reboot-unowned")
    require(owner_start_sequence.index(
                "port_.configure_secure_connections_bonding()") <
            owner_start_sequence.index("port_.register_protected_service()") <
            owner_start_sequence.index("port_.start_host_task()"),
            "reset and owner restoration must complete before GATT registration and host start")
    require(nimble_runtime.index("ble_store_config_init();") <
            nimble_runtime.index("bool start_host_task() override"),
            "NimBLE store callbacks must initialize before host task start")
    sdkconfig_defaults = (TARGET / "sdkconfig.defaults").read_text(
        encoding="utf-8")
    require("CONFIG_BT_NIMBLE_MAX_BONDS=2" in sdkconfig_defaults and
            "policy still admits exactly one" in sdkconfig_defaults and
            "CONFIG_LOG_MAXIMUM_LEVEL=3" in sdkconfig_defaults,
            "pairing build must retain one transient bond and compile out DEBUG passkey logs")
    require("CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM=y" in sdkconfig_defaults.splitlines() and
            "CONFIG_SPIRAM_USE_CAPS_ALLOC=y" in sdkconfig_defaults.splitlines(),
            "I-597: the storage library's tables belong in PSRAM")
    require("fields.mfg_data" not in nimble_runtime and
            "ble_hs_id_copy_addr" not in nimble_runtime and
            "ESP_LOG" not in nimble_runtime,
            "advertising/runtime must not expose or log identity")
    require("ui::setup_advertising_name(g_setup_label.code(), pairable)" in nimble_runtime and
            "if (pairable && setup_name.size != 6) return false;" in nimble_runtime and
            "fields.name_is_complete = 1" in nimble_runtime,
            "D1 setup display alias must use bounded six-character complete name only")
    require("companion_nimble_unowned_setup_code()" in source,
            "app owner must feed current unowned setup fallback into actual OLED metadata")
    setup_fallback = nimble_runtime[nimble_runtime.index("ui::SetupCode companion_nimble_unowned_setup_code()"):
                                   nimble_runtime.index("std::uint8_t companion_nimble_security_failure_stage()")]
    require("PairingLock lock" in setup_fallback and "!lock.locked()" in setup_fallback and
            "startup_unowned_setup_code(g_v1_owner_bridge->status(), g_setup_label.code())" in setup_fallback,
            "fallback requires serialized current owner status, not pairing timeout inference")
    unowned_window = nimble_runtime[nimble_runtime.index("case RuntimeEventKind::host_sync:"):
                                    nimble_runtime.index("case RuntimeEventKind::host_reset:")]
    require(unowned_window.index("g_setup_label.initialize(*g_setup_random)") <
            unowned_window.index("open_unowned_boot_window") <
            unowned_window.index("g_pairable_advertising.store(true"),
            "same boot-local label must bind OLED before PIN window and D1 advertising")
    setup_label = (ROOT / "firmware/components/ui/include/opentrail/setup_label.hpp").read_text(encoding="utf-8")
    require("32" in setup_label and "kSetupAdvertisingBytes = 3 + 18 + 2 + 6" in setup_label and
            "nvs_" not in setup_label and "mac" not in setup_label.lower(),
            "setup alias must be bounded random presentation without persistent or hardware identity")
    require(nimble_runtime.index("companion_authorization_storage_preflight") <
            nimble_runtime.index("g_runtime_owner.start"),
            "denied protected-storage preflight must precede host start")
    exited_service = nimble_runtime[
        nimble_runtime.index("g_host_exited.exchange"):
        nimble_runtime.index("g_event_overflow.exchange")
    ]
    require(exited_service.index("observe_host_run_exit") <
            exited_service.index("g_runtime_owner.host_reset"),
            "confirmed host exit must suppress stop before containment")
    contain_port = nimble_runtime[
        nimble_runtime.index("bool contain_stack() override"):
        nimble_runtime.index("void observe_host_run_exit()")
    ]
    require(contain_port.index("host_started_ && !host_run_exited_") <
            contain_port.index("vTaskDelete(host_task_)") <
            contain_port.index("nimble_port_deinit()"),
            "both normal and already-exited cleanup must delete before deinit")
    connect_case = nimble_runtime[
        nimble_runtime.index("case BLE_GAP_EVENT_CONNECT"):
        nimble_runtime.index("case BLE_GAP_EVENT_DISCONNECT")
    ]
    require("RuntimeEventKind::connection_opened" in connect_case and
            "security_initiation_accepted" in connect_case and
            "pairing_open" not in connect_case,
            "every unowned or owned link must immediately initiate Secure Connections")
    gatt_connect_case = nimble_gatt[
        nimble_gatt.index("case BLE_GAP_EVENT_CONNECT"):
        nimble_gatt.index("case BLE_GAP_EVENT_DISCONNECT")
    ]
    require("const auto connected" in gatt_connect_case and
            "g_adapter->connect(event->connect.conn_handle)" in
                gatt_connect_case and
            "return static_cast<int>(connected.error)" in
                gatt_connect_case and
            "(void)g_adapter->connect" not in gatt_connect_case,
            "GATT connect dispatch must propagate the exact adapter result")
    require("adapter_connection_error" in connect_case and
            "CompanionGattAdapterError::connection_in_use" in connect_case and
            "terminate_connection_or_contain(" in connect_case and
            "companion_nimble_gatt_adapter_status().connected" not in
                connect_case and
            connect_case.index("adapter_connection_error") <
            connect_case.index("PairingLock lock") <
            connect_case.index("RuntimeEventKind::connection_opened") <
            connect_case.index("security_initiation_accepted"),
            "a rejected second handle must terminate before pairing, runtime, or security state changes")
    adapter_rejection = connect_case[
        connect_case.index("if (adapter_connection_error !="):
        connect_case.index("std::uint64_t pairing_generation")
    ]
    require("CompanionGattAdapterError::connection_in_use" in
                adapter_rejection and
            adapter_rejection.index(
                "CompanionGattAdapterError::connection_in_use") <
            adapter_rejection.index("g_event_overflow.store") <
            adapter_rejection.index("terminate_connection_or_contain") and
            "return 0" in adapter_rejection,
            "expected second-controller rejection must preserve the original session while terminating only the new handle")
    disconnect_case = nimble_runtime[
        nimble_runtime.index("case BLE_GAP_EVENT_DISCONNECT"):
        nimble_runtime.index("case BLE_GAP_EVENT_ADV_COMPLETE")
    ]
    require("adapter_disconnect_error" in disconnect_case and
            "CompanionGattAdapterError::wrong_connection" in disconnect_case and
            disconnect_case.index("CompanionGattAdapterError::wrong_connection") <
            disconnect_case.index("PairingLock lock") <
            disconnect_case.index("RuntimeEventKind::connection_closed"),
            "the rejected handle's disconnect callback must not close the original exact session")
    for required in (
        "BLE_GAP_EVENT_PASSKEY_ACTION", "BLE_SM_IOACT_DISP",
        "ble_sm_inject_io", "BLE_GAP_EVENT_ENC_CHANGE",
        "description.sec_state.encrypted", "description.sec_state.authenticated",
        "description.sec_state.bonded", "BLE_SM_PAIR_KEY_SZ_MAX",
        "CompanionPairingWindow", "xSemaphoreCreateMutexStatic",
    ):
        require(required in nimble_runtime,
                f"missing dynamic pairing runtime gate: {required}")
    for required in (
        "BLE_HS_EALREADY", "BLE_HS_ENOTCONN",
        "BLE_GAP_EVENT_TERM_FAILURE",
        "handle_passkey_action_deferred_cleanup",
        "exact_active_attempt", "terminate_connection_or_contain",
    ):
        require(required in nimble_runtime,
                f"missing fail-closed pairing integration gate: {required}")
    enc_case = nimble_runtime[
        nimble_runtime.index("case BLE_GAP_EVENT_ENC_CHANGE"):
        nimble_runtime.index("default:")
    ]
    require("companion_nimble_gatt_gap_event" in enc_case and
            "if (exact_active_attempt)" in enc_case,
            "encryption changes must update GATT security and only close the exact attempt")
    require(enc_case.index("accept_initial_bond") <
            enc_case.index("companion_nimble_gatt_gap_event"),
            "initial-bond owner persistence must precede same-link GATT authorization")
    for required in (
        "CompanionPairingWindowPhase::attempt_active",
        "g_v1_bond_adapter->snapshot()",
        "inventory.bond_count == 1",
        "CompanionV1BondOwnerPhase::",
        "closed_unowned",
        "g_v1_owner_bridge->accept_initial_bond(",
        "g_boot_unowned = false",
        "set_pairable_advertising_state(false)",
    ):
        require(required in enc_case,
                f"initial claim ENC_CHANGE handling is missing: {required}")
    require(enc_case.index("g_v1_bond_adapter->snapshot()") <
            enc_case.index("g_v1_owner_bridge->accept_initial_bond(") <
            enc_case.index("g_boot_unowned = false") <
            enc_case.index("companion_nimble_gatt_gap_event"),
            "the exact initial owner must persist and close pairing before same-link GATT evaluation")
    require(
        enc_case.index("reserve_secure_bond_terminal(") <
        enc_case.index("g_v1_bond_adapter->snapshot()") <
        enc_case.index("g_v1_owner_bridge->accept_initial_bond("),
        "the strict callback deadline must be reserved before inventory or owner persistence")
    require(
        enc_case.index("set_pairable_advertising_state(false)") <
        enc_case.index("g_orphan_reconciliation_required.store(") and
        enc_case.index("g_orphan_reconciliation_required.store(") <
        enc_case.index("companion_nimble_gatt_gap_event"),
        "a rejected exact bond must clear D1 and schedule reconciliation before any GATT evaluation")
    orphan_reconciliation_service = nimble_runtime[
        nimble_runtime.index("g_orphan_reconciliation_required.exchange("):
        nimble_runtime.index("g_host_exited.exchange(")
    ]
    require(
        orphan_reconciliation_service.index("g_runtime_owner.callback_overflow()") <
        orphan_reconciliation_service.index("esp_restart()"),
        "orphan reconciliation must fully contain BLE in owner context before reboot")

    target_pairing_surface = nimble_runtime + "\n" + source
    for forbidden in (
        "CompanionPairingPurpose::replacement",
        "stage_replacement(",
        "confirm_replacement(",
        "abort_replacement(",
        "open_companion_pairing_window(",
        "g_replacement_",
        "replacement_confirmation_pending",
    ):
        require(forbidden not in target_pairing_surface,
                f"target must expose claim-only pairing with no lost-phone replacement route: {forbidden}")
    runtime_start = nimble_runtime[
        nimble_runtime.index("start_companion_nimble_runtime("):
        nimble_runtime.index("service_companion_nimble_runtime(")
    ]
    require("owner_storage, bond_adapter, bond_adapter" in runtime_start,
            "target owner bridge must bind exact bond inventory and cleanup to the same adapter")
    require("ble_npl_event_init(" not in runtime_start,
            "runtime entry must not touch the NPL event API before initialize_stack")

    pairing_window_header = PAIRING_WINDOW_HEADER.read_text(encoding="utf-8")
    require("kCompanionPairingWindowMs = 60000" in pairing_window_header,
            "the automatic unowned boot PIN window must remain exactly 60 seconds")
    for forbidden in (
        "CompanionPairingPurpose",
        "replacement_confirmation_pending",
        "replacement_confirmed",
        "confirm_replacement(",
        "complete_replacement(",
    ):
        require(forbidden not in pairing_window_header,
                f"pairing-window API must not retain phone replacement capability: {forbidden}")
    require(nimble_runtime.count("open_unowned_boot_window(") == 1,
            "only host sync may open the one automatic unowned boot window")
    host_sync_case = nimble_runtime[
        nimble_runtime.index("case RuntimeEventKind::host_sync"):
        nimble_runtime.index("case RuntimeEventKind::host_reset")
    ]
    require("if (g_boot_unowned)" in host_sync_case and
            "g_boot_pairing_attempted" in host_sync_case and
            host_sync_case.index("open_unowned_boot_window(") <
            host_sync_case.index("g_pairable_advertising.store(true") <
            host_sync_case.index("g_runtime_owner.host_synced("),
            "unowned host sync must show a PIN once before pairable advertising starts")
    require("} else {" in host_sync_case and
            "set_pairable_advertising_state(false)" in host_sync_case and
            configure_bonding.index("const bool owner_unowned") <
            configure_bonding.index("g_boot_unowned = owner_unowned"),
            "owned boot must not open a PIN or publish the pairable marker")

    advertising_fields = nimble_runtime[
        nimble_runtime.index("bool configure_advertising_fields()"):
        nimble_runtime.index("bool stack_initialized_")
    ]
    require(nimble_runtime.count("BLE_UUID128_INIT(") == 2 and
            "0xD0, 0xB7" in nimble_runtime and
            "0xD1, 0xB7" in nimble_runtime and
            advertising_fields.index("g_pairable_advertising.load") <
            advertising_fields.index(
                "fields.uuids128 = &kAdvertisingUuids[pairable ? 1 : 0]") <
            advertising_fields.index("fields.num_uuids128 = 1"),
            "advertising must expose exactly one fixed generic-or-pairable UUID without identity")
    android_runtime = ANDROID_BLE_RUNTIME.read_text(encoding="utf-8")
    android_policy = ANDROID_BLE_PLATFORM_POLICY.read_text(encoding="utf-8")
    android_gatt = ANDROID_GATT_FACADE.read_text(encoding="utf-8")
    require(
        'SERVICE_UUID = "5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d0"' in
        android_runtime and
        'PAIRABLE_ADVERTISING_UUID = "5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d1"' in
        android_runtime and
        "GATT_SERVICE_UUID = CompanionGattV0Contract.SERVICE_UUID" in
        android_policy and
        "RETURNING_OWNER_ADVERTISING_UUID = CompanionGattV0Contract.SERVICE_UUID" in
        android_policy and
        "PAIRABLE_ADVERTISING_UUID = CompanionGattV0Contract.PAIRABLE_ADVERTISING_UUID" in
        android_policy,
        "Android must distinguish the protected D0 GATT service from the D1 pairable marker")
    require(
        "scanner.startScan(null, settings, callback)" in android_gatt and
        "ScanFilter.Builder" not in android_gatt and
        "setServiceData(ParcelUuid(pairableAdvertisingUuid)" not in android_gatt and
        "AndroidPairableAdvertisementPolicy.accepts(advertisedUuids)" in android_gatt and
        "AndroidReturningOwnerAdvertisementPolicy.accepts(advertisedUuids, stillBonded)" in
            android_gatt and
        "FactoryResetReceiptAdvertisementCodec.decode(" in android_gatt and
        "callbackGatt.getService(gattServiceUuid)" in android_gatt,
        "Android must use one bounded unfiltered platform scan, revalidate D1/D0/reset receipts in software, and keep protected GATT on D0")
    require(
        "AndroidPairableAdvertisementPolicy.accepts(advertisedUuids)" in android_gatt and
        "AndroidReturningOwnerAdvertisementPolicy.accepts(advertisedUuids, stillBonded)" in
        android_gatt and
        "AndroidReturningOwnerBondAdmissionPolicy.accepts" in android_gatt and
        "hadBondedInventoryAtStart = bondedDevicesAtStart.isNotEmpty()" in android_gatt and
        "hasCurrentBondedInventory = currentBonds.isNotEmpty()" in android_gatt and
        "scanResultBondState = currentBondState(result.device)" in android_gatt and
        "result.device in bondedDevicesAtStart" not in android_gatt and
        "result.device in currentBonds" not in android_gatt and
        "allowSystemBondCreation = purpose == ScanPurpose.ADD_DEVICE" in android_gatt and
        "advertisedServiceUuids.none { it == gattServiceUuid }" in android_policy and
        "bonded &&" in android_policy and
        "advertisedServiceUuids.none { it == pairableAdvertisingUuid }" in android_policy,
        "returning-owner admission must require an existing bond plus D0 and reject D1; Add Device stays D1-only")

    notify_case = nimble_runtime[
        nimble_runtime.index("default: {"):
        nimble_runtime.index("CompanionBleRuntimeError apply_event")
    ]
    require(notify_case.index("application_authorized") <
            notify_case.index("RuntimeEventKind::connection_authorized"),
            "the terminal authorization indication must queue connection authorization")

    reset_case = nimble_runtime[
        nimble_runtime.index("case RuntimeEventKind::host_reset"):
        nimble_runtime.index("case RuntimeEventKind::advertising_interrupted")
    ]
    require("kCompanionBleInvalidConnectionHandle" in reset_case and
            "++g_pairing_transport_generation" in reset_case and
            "g_pairing_window->restart()" in reset_case and
            "set_pairable_advertising_state(false)" in reset_case,
            "host reset must invalidate stale transport state and clear the PIN")

    pairing_service = nimble_runtime[
        nimble_runtime.index("service_companion_pairing_window("):
        nimble_runtime.index("fault_companion_pairing_window()")
    ]
    require(pairing_service.index("g_pairing_window->service(now_ms)") <
            pairing_service.index("set_pairable_advertising_state(false)") <
            pairing_service.index(
                "terminate_connection_or_contain(terminate_handle, now_ms)"),
            "PIN expiry must clear pairable advertising before terminating an active attempt")
    pairing_terminal_case = nimble_runtime[
        nimble_runtime.index("case RuntimeEventKind::pairing_completed"):
        nimble_runtime.index("case RuntimeEventKind::pairing_closed")
    ]
    pairing_closed_case = nimble_runtime[
        nimble_runtime.index("case RuntimeEventKind::pairing_closed"):
        nimble_runtime.index("return CompanionBleRuntimeError::invalid_argument;\n}",
                             nimble_runtime.index(
                                 "case RuntimeEventKind::pairing_closed"))
    ]
    require("set_pairable_advertising_state(false)" in pairing_terminal_case and
            "set_pairable_advertising_state(false)" in pairing_closed_case,
            "pairing success, failure, and closure must remove the pairable marker")
    require("static_passkey" not in nimble_runtime.lower() and
            re.search(r"ESP_LOG[^\n]*(pin|passkey)", nimble_runtime,
                      re.IGNORECASE) is None,
            "runtime must not use or log a static/dynamic PIN")
    for required in (
        "operation_active_", "reentry_observed_", "callback_overflow",
        "max_restart_attempts", "restart_token", "contain_stack",
        "connection_termination_failed", "public_link_window_ms",
        "termination_ack_timeout_ms", "termination_pending",
    ):
        require(required in runtime_owner,
                f"missing serialized runtime-owner invariant: {required}")
    for required in (
        "kCompanionMaxResponseRecordBytes",
        "indication_sink_.reserve",
        "coordinator_.service",
        "indication_sink_.submit_reserved",
        "blocked_until_disconnect_",
        "pending_delivery_token_",
        "ScopedOperation operation(operation_active_)",
    ):
        require(required in gatt_session,
                f"missing fixed GATT lifecycle gate: {required}")
    require(gatt_session.index("indication_sink_.reserve") <
            gatt_session.index("coordinator_.service") <
            gatt_session.index("indication_sink_.submit_reserved"),
            "response reservation must precede coordinator mutation and submission")

    for required in (
        "BLE_GATT_SVC_TYPE_PRIMARY",
        "BLE_GATT_CHR_F_READ_ENC",
        "BLE_GATT_CHR_F_READ_AUTHEN",
        "BLE_GATT_CHR_F_READ_AUTHOR",
        "BLE_GATT_CHR_F_WRITE_ENC",
        "BLE_GATT_CHR_F_WRITE_AUTHEN",
        "BLE_GATT_CHR_F_WRITE_AUTHOR",
        "BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC",
        "BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN",
        "BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHOR",
        "ble_gap_conn_find",
        "ble_gatts_count_cfg",
        "ble_gatts_add_svcs",
        "register_companion_nimble_gatt_service",
        "ensure_exact_registered_handles",
        "BLE_GAP_EVENT_CONNECT",
        "BLE_GAP_EVENT_DISCONNECT",
        "BLE_GAP_EVENT_ENC_CHANGE",
        "BLE_GAP_EVENT_MTU",
        "BLE_GAP_EVENT_SUBSCRIBE",
        "BLE_GAP_EVENT_NOTIFY_TX",
        "BLE_GAP_EVENT_AUTHORIZE",
        "g_indication_port.pending_tuple()",
        "kPublicLinkInfoFlags", "BLE_GATT_CHR_F_READ",
        "encode_companion_public_link_info",
    ):
        require(required in nimble_gatt,
                f"missing fail-closed NimBLE GATT surface: {required}")
    command_access = nimble_gatt[
        nimble_gatt.rindex("int command_access(std::uint16_t connection_handle,"):
        nimble_gatt.rindex("int stream_access(std::uint16_t,")
    ]
    require("g_adapter->service_command" in command_access and
            "refresh_security(connection_handle)" in command_access and
            "BLE_ATT_ERR_INSUFFICIENT_AUTHOR" in command_access,
            "Command callback must refresh security and route only through the fail-closed adapter")
    public_access = nimble_gatt[
        nimble_gatt.rindex("int public_link_info_access("):
        nimble_gatt.rindex("int command_access(std::uint16_t connection_handle,")
    ]
    require("encode_companion_public_link_info" in public_access and
            "BLE_GATT_ACCESS_OP_READ_CHR" in public_access and
            "refresh_security" not in public_access and
            "g_adapter" not in public_access and
            "service_command" not in public_access,
            "public link-info callback must expose only the fixed read")
    public_flags = nimble_gatt[
        nimble_gatt.index("constexpr ble_gatt_chr_flags kPublicLinkInfoFlags"):
        nimble_gatt.index("CompanionGattAuthorizationCallbackAdapter*")]
    require("BLE_GATT_CHR_F_READ" in public_flags and
            "WRITE" not in public_flags and "AUTHOR" not in public_flags,
            "public link-info characteristic must be read-only and unprivileged")
    require("g_stream_handle + 1" not in nimble_gatt and
            "ble_gatts_find_dsc" in nimble_gatt and
            "BLE_GATT_DSC_CLT_CFG_UUID16" in nimble_gatt and
            "cccd == 0 || cccd == stream" in nimble_gatt,
            "Stream CCCD handle must never be inferred from its value handle")
    require("g_adapter->status().pending" not in nimble_gatt and
            "g_indication_port.pending_tuple()" in nimble_gatt,
            "NOTIFY_TX must consume the immutable submission-era tuple")
    for required in (
        "transport_generation_",
        "binding_authority_.resolve",
        "refresh_security_impl",
        "indication_port_.bind_exchange",
        "exact_pending(expected)",
        "ScopedOperation operation(operation_active_)",
    ):
        require(required in gatt_adapter,
                f"missing callback-adapter fail-closed gate: {required}")
    for required in (
        "CONFIG_NVS_ENCRYPTION",
        "CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC",
        "protected_nvs_initialized_and_verified",
        "kPrivateBondStoreImplemented = false",
        "kSeparateBindingPrfKeyProvisioned = false",
        "kAtomicRecordAndFloorBackendImplemented = false",
        "kIndependentRollbackFloorImplemented = false",
        "nvs_encryption_not_configured",
    ):
        require(required in authorization_storage,
                f"missing closed authorization-storage preflight: {required}")
    for required in (
        "esp_partition_find_first", "esp_efuse_get_key_purpose",
        "esp_efuse_get_key_dis_read", "esp_hmac_calculate",
        "secure_zero(message.data(), message.size())",
        "secure_zero(output.data(), output.size())",
    ):
        require(required in authorization_storage,
                f"missing read-only authorization-storage probe: {required}")
    for forbidden in (
        "nvs_flash_init", "nvs_flash_secure_init", "nvs_flash_generate_keys",
        "nvs_open", "nvs_set_", "nvs_commit", "nvs_erase",
        "esp_efuse_write", "esp_efuse_batch_write",
    ):
        require(forbidden not in authorization_storage,
                f"read-only storage probe must not mutate target state: {forbidden}")
    require("secure_zero(message.data(), message.size())" in
            authorization_persistence and
            "secure_zero(derived.data(), derived.size())" in
            authorization_persistence,
            "private bond reference and PRF scratch must be explicitly wiped")
    command_flags = nimble_gatt[
        nimble_gatt.index("constexpr ble_gatt_chr_flags kCommandFlags"):
        nimble_gatt.index("constexpr ble_gatt_chr_flags kStreamFlags")
    ]
    require("BLE_GATT_CHR_F_WRITE" in command_flags and
            "BLE_GATT_CHR_F_WRITE_NO_RSP" not in command_flags,
            "Command must remain Write With Response only")
    for uuid_tail in (
        "0x00, 0x2A, 0x0F, 0x5E",
        "0x01, 0x2A, 0x0F, 0x5E",
        "0x02, 0x2A, 0x0F, 0x5E",
        "0x03, 0x2A, 0x0F, 0x5E",
        "0x04, 0x2A, 0x0F, 0x5E",
    ):
        require(uuid_tail in nimble_gatt,
                f"missing exact v0 UUID tail: {uuid_tail}")

    cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    for required in (
        "companion/src/companion_protocol.cpp",
        "companion/src/companion_semantics.cpp",
        "companion/src/companion_request_coordinator.cpp",
        "companion/src/companion_gatt_session.cpp",
        "companion/src/companion_authorization_wire.cpp",
        "companion/src/companion_gatt_authorization.cpp",
        "companion/src/companion_gatt_authorization_adapter.cpp",
        "companion/src/companion_authorization.cpp",
        "companion/src/companion_authorization_persistence.cpp",
        "companion/src/companion_authorization_protected_kv_media.cpp",
        "companion/src/companion_v1_bond_owner.cpp",
        "companion_authorization_nvs_backend.cpp",
        "companion_authorization_nvs_context.cpp",
        "companion_v1_heltec_adapters.cpp",
        "companion_protected_root_key_roster_adapter.cpp",
        "companion_protected_root_configuration_security_adapter.cpp",
        "companion/src/companion_ble_runtime_owner.cpp",
        "companion/src/companion_public_link_info.cpp",
        "companion_authorization_storage.cpp",
        "companion_boot_self_check.cpp",
        "companion_nimble_gatt.cpp",
        "companion_nimble_runtime.cpp",
        "companion/include",
        "device_parameters/include",
        "heltec_startup_display.cpp",
        "heltec_v4_battery.cpp",
        "heltec_v4_gnss.cpp",
        "heltec_v4_oled.cpp",
        "heltec_oled_presentation.cpp",
        "ui/src/oled_presentation.cpp",
        "time/src/oled_clock.cpp",
        "time/include",
        "protocol/include",
        "ui/src/compact_status_footer.cpp",
        "ui/include",
        "radio/include",
    ):
        require(required in cmake,
                f"target must link accepted companion surface: {required}")
    require(len(admitted_target_sources(cmake)) == 81,  # D-371: + heltec_board_check.cpp; A11 step 3: + 2; I-515: + 1
            "target must admit 74 ordinary and seven evaluation source units")
    require("REQUIRES" in cmake and all(
        dependency in cmake for dependency in (
            "bt", "bootloader_support", "efuse", "esp_partition", "esp_security",
            "esp_adc", "esp_driver_gpio", "esp_driver_i2c", "esp_driver_uart",
            "esp_lcd", "nvs_flash")),
            "target must declare pinned Bluetooth and security dependencies")

    linked_source = self_check + "\n" + nimble_gatt + "\n" + gatt_session + "\n" + gatt_authorization + "\n" + gatt_adapter + "\n" + authorization_persistence + "\n" + authorization_storage + "\n" + "\n".join(
        path.read_text(encoding="utf-8") for path in COMPANION_SOURCES)
    forbidden_initializers = (
        "esp_ble_", "esp_bt_controller", "nimble_port_init",
        "esp_nimble_hci_init", "ble_gap_adv_start",
        "ble_gap_ext_adv_start",
        "esp_wifi_init", "nvs_flash_init", "gpio_config",
        "spi_bus_initialize", "uart_driver_install", "radiolib",
        "sx126", "gnss_init", "gps_init", "gnss.begin", "gps.begin",
    )
    for token in forbidden_initializers:
        require(token not in linked_source.lower(),
                f"linked codec source contains forbidden initializer: {token}")

    forbidden = (
        "WiFi", "RadioLib",
        "SX126", "LoRa", "NVS", "nvs_", "SPIFFS", "FATFS",
        "OTA", "efuse", "MAC", "secret", "private_key", "identity",
    )
    for token in forbidden:
        require(token.lower() not in source.lower(),
                f"forbidden application capability token: {token}")


def test_build_only_tooling() -> None:
    defaults = DEFAULTS.read_text(encoding="utf-8")
    require("CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y" in defaults,
            "USB Serial/JTAG console must be explicit")
    competing_console_options = (
        "CONFIG_ESP_CONSOLE_UART_DEFAULT=y",
        "CONFIG_ESP_CONSOLE_UART_CUSTOM=y",
        "CONFIG_ESP_CONSOLE_USB_CDC=y",
        "CONFIG_ESP_CONSOLE_NONE=y",
        "CONFIG_ESP_CONSOLE_UART_NONE=y",
    )
    for option in competing_console_options:
        require(option not in defaults,
                f"competing or deprecated console selection present: {option}")
    require("CONFIG_APP_COMPILE_TIME_DATE=n" in defaults,
            "compile time must not be embedded")
    required_profile = (
        "CONFIG_ESPTOOLPY_OCT_FLASH=n",
        "CONFIG_ESPTOOLPY_FLASH_MODE_AUTO_DETECT=n",
        "CONFIG_ESPTOOLPY_FLASHMODE_QIO=y",
        "CONFIG_ESPTOOLPY_FLASH_SAMPLE_MODE_STR=y",
        "CONFIG_ESPTOOLPY_FLASHFREQ_80M=y",
        "CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y",
        "CONFIG_ESPTOOLPY_HEADER_FLASHSIZE_UPDATE=n",
        "CONFIG_PARTITION_TABLE_CUSTOM=y",
        "CONFIG_APP_REPRODUCIBLE_BUILD=y",
        'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"',
        "CONFIG_SPIRAM=y",
        "CONFIG_SPIRAM_MODE_QUAD=y",
        "CONFIG_SPIRAM_TYPE_ESPPSRAM16=y",
        "CONFIG_SPIRAM_SPEED_80M=y",
        "CONFIG_SPIRAM_BOOT_HW_INIT=y",
        "CONFIG_SPIRAM_BOOT_INIT=y",
        "CONFIG_SPIRAM_IGNORE_NOTFOUND=n",
        "CONFIG_SPIRAM_MEMTEST=y",
        "CONFIG_SPIRAM_USE_CAPS_ALLOC=y",
    )
    forbidden_profile = (
        "CONFIG_ESPTOOLPY_FLASHMODE_DIO=y",
        "CONFIG_ESPTOOLPY_FLASHSIZE_2MB=y",
        "CONFIG_PARTITION_TABLE_SINGLE_APP=y",
        "CONFIG_SPIRAM_MODE_OCT=y",
        "CONFIG_SPIRAM_IGNORE_NOTFOUND=y",
    )
    for option in required_profile:
        require(option in defaults, f"missing exact OT-DEV-001 profile selection: {option}")
    for option in forbidden_profile:
        require(option not in defaults, f"generic or unsafe profile selection present: {option}")
    required_nimble = (
        "CONFIG_BT_ENABLED=y",
        "CONFIG_BT_CONTROLLER_ENABLED=y",
        "CONFIG_BT_NIMBLE_ENABLED=y",
        "CONFIG_BT_NIMBLE_ROLE_CENTRAL=y",
        "CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=y",
        "CONFIG_BT_NIMBLE_GATT_CLIENT=y",
        "CONFIG_BT_NIMBLE_GATT_SERVER=y",
        "CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1",
        "CONFIG_BT_NIMBLE_SECURITY_ENABLE=y",
        "CONFIG_BT_NIMBLE_SM_SC=y",
        "CONFIG_BT_NIMBLE_LL_CFG_FEAT_LE_ENCRYPTION=y",
        "CONFIG_BT_NIMBLE_SM_LVL=3",
        "CONFIG_BT_NIMBLE_SM_SC_ONLY=1",
        "CONFIG_BT_NIMBLE_NVS_PERSIST=y",
    )
    forbidden_nimble = (
        "CONFIG_BT_NIMBLE_ROLE_BROADCASTER=y",
        "CONFIG_BT_NIMBLE_ROLE_OBSERVER=y",
        "CONFIG_BT_NIMBLE_SM_LEGACY=y",
        "CONFIG_BT_NIMBLE_SM_SC_DEBUG_KEYS=y",
    )
    for option in required_nimble:
        require(option in defaults,
                f"missing required NimBLE security selection: {option}")
    for option in forbidden_nimble:
        require(option not in defaults,
                f"forbidden NimBLE selection enabled: {option}")

    target_production_sources = "\n".join(
        path.read_text(encoding="utf-8")
        for pattern in ("*.cpp", "*.hpp")
        for path in sorted((TARGET / "main").glob(pattern))
    )
    for forbidden_central_call in (
        "ble_gap_disc(",
        "ble_gap_ext_disc(",
        "ble_gap_connect(",
        "ble_gap_ext_connect(",
        "ble_gattc_disc_",
        "ble_gattc_read",
        "ble_gattc_write",
    ):
        require(forbidden_central_call not in target_production_sources,
                "Heltec must compile peer-indication receive support without "
                f"initiating central behavior: {forbidden_central_call}")

    script = BUILD_SCRIPT.read_text(encoding="utf-8")
    require("ESP-IDF v6.0.2" in script, "build script must pin ESP-IDF")
    for exact_toolchain_evidence in (
        "7101770dc6db2667b3c477cc31365dd1acd6db4e",
        "5f703be3a915433f63206a28260357ad807ec83ae0a8589c684c9c08516a7a40",
        "xtensa-esp32s3-elf-gcc",
        "15.2.0",
        "esp-15.2.0_20251204",
        "20e70278d1fa041c1305e0e70e6f35dde01b7eb21f2c7bbc0013456493a011a5",
        "cmake version 4.0.3",
        "392ab4d6c3c91543fd297ed6c7e7354bf62edcd26fdf2706ad8613ad620cc45e",
        "1.12.1",
        "68865c3276d449d746cea5065fdec2baf755d7813e161ab04205b0907b2629b8",
        "Python 3.14.6",
        "199ce15a9f0d4f9522edba59338e4879d28cf61f88e377b8164bcb716275ed22",
        "framework_tracked_source_clean = $true",
        "compiler_sha256 = $requiredCompilerSha256",
    ):
        require(exact_toolchain_evidence in script,
                f"OT-093 exact toolchain evidence missing: {exact_toolchain_evidence}")
    require("[ValidateSet('standard', 'ot093-a', 'ot093-b')]" in script and
            "OT-093 requires an absent, independent build directory" in script and
            "$env:CCACHE_DISABLE = '1'" in script,
            "OT-093 must use two absent independent build roots with shared cache disabled")
    require("CONFIG_APP_REPRODUCIBLE_BUILD=y" in script and
            "995ce0b6c1a557b0132208af3744fc6672b3a026719c47d1cd50580004373fa6" in script and
            "reproducible_build_paths_normalized = $true" in script and
            "future_ot005_candidate_builds_require_same_baseline_config = $true" in script,
            "OT-093 must bind path-normalized defaults for this and future candidate builds")
    require("diff --quiet $acceptedFirmwareBaseCommit -- firmware/components firmware/targets/heltec_v4_bench" in script and
            "$requiredFirmwareInputManifestFileCount = 307" in script and
            "$requiredFirmwareInputManifestSha256 = '6738195a7da53eb3d03c4a47552f6c0b6489559a2d81c0ba068489fe9faf7bc3'" in script and
            "ls-files --stage" in script and
            "ls-files --others --exclude-standard" in script and
            "status --porcelain --untracked-files=all" in script and
            "firmware_input_manifest_kind = 'git-index-stage-zero-v1'" in script and
            "working_tree_manifest_kind = 'sha256-raw-bytes-path-v1'" in script and
            "$requiredFirmwareWorkingTreeManifestSha256 = '3837dbce866a3fc7cef76fd374bf242bb0125c042e8de15273a9e44bafff3324'" in script and
            "$requiredGitCoreAutocrlf = 'true'" in script and
            "firmware_input_manifest_sha256 = $sourceManifestSha256" in script,
            "OT-093 must bind a clean firmware scope and deterministic input manifest")
    require("$requiredOt093ProjectVersion = 'ot093-precrypto-v0'" in script and
            'PROJECT_VER=$requiredOt093ProjectVersion' in script and
            "project_description.json" in script and
            "application image does not embed the stable OT-093 project version" in script,
            "OT-093 must freeze and verify a Git-state-independent embedded project version")
    require('$env:PYTHONPYCACHEPREFIX = $ot093PythonCacheRoot' in script and
            'ot093-python-cache-$BuildProfile' in script and
            "$env:PYTHONNOUSERSITE = '1'" in script and
            "independent_python_cache = $true" in script,
            "OT-093 Python imports must use a fresh per-profile cache and no user site")
    for artifact_role in (
        "'application'", "'application_elf'", "'linker_map'", "'bootloader'",
        "'partition_table'", "'generated_sdkconfig'", "'partition_csv'",
    ):
        require(f"Role = {artifact_role}" in script,
                f"OT-093 receipt is missing ordered artifact role {artifact_role}")
    require("applicationHeadroomBytes = $smallestAppSlotBytes - $applicationImageBytes" in script and
            "headroom_bytes = $applicationHeadroomBytes" in script,
            "OT-093 must prove the exact application-slot headroom equation")
    require("NO-OT005-CANDIDATE-OR-SECURE-LORA-ADAPTER-IMPORTED-OR-EXECUTED" in script,
            "OT-093 must state the candidate-specific pre-selection claim")
    require(script.count("ot005_pre_selection_baseline") == 1 and
            "$evidence['ot005_pre_selection_baseline']" in script,
            "standard evidence must omit the OT-093-only frozen baseline receipt")
    require("BUILD-RUN-CAPTURED; OTCBL0-RECONCILIATION-PENDING; OTCB0-EXECUTION-BLOCKED" in script and
            "BUILD-BASELINE-FROZEN" not in script,
            "one helper run must not claim aggregate two-run baseline acceptance")
    for denied_claim in (
        "ot005_candidate_imported = $false",
        "secure_lora_adapter_imported = $false",
        "secure_lora_adapter_executed = $false",
        "suite_selected = $false",
        "handshake_implemented = $false",
        "packet_v1_wire_selected = $false",
        "radio_enabled = $false",
        "hardware_or_device_accessed = $false",
        "key_or_entropy_operation = $false",
        "score_credit_added = $false",
    ):
        require(denied_claim in script,
                f"OT-093 build receipt is missing denied authority: {denied_claim}")
    for forbidden_link_token in (
        "'libsodium'", "'sodium_'", "'monocypher'", "'noise_xk'",
        "'secure_lora'", "'otsl0'", "'otcb0'",
    ):
        require(forbidden_link_token in script,
                f"OT-093 link-map guard is missing {forbidden_link_token}")
    require(re.search(r"set-target\s+esp32s3", script, re.IGNORECASE) is not None,
            "build script must select ESP32-S3")
    require("if ($requiresTargetSelection)" in script,
            "target selection must be conditional for incremental rebuilds")
    require("CONFIG_IDF_TARGET=\"esp32s3\"" in script,
            "incremental admission must check the exact generated target")
    require("preserving incremental build state" in script,
            "accepted incremental path must remain explicit")
    require(re.search(r"(?m)^\s*build(?:\s+2>&1\))?\s*$", script) is not None,
            "build script must invoke the build action")
    require(re.search(r"(?m)^\s*size\s*$", script) is not None,
            "build script must run image-size analysis")
    require('SDKCONFIG=$sdkconfigPath' in script,
            "generated sdkconfig must stay below the ignored build root")
    require("status = 'NOT-FLASHED'" in script,
            "build evidence must deny physical write evidence")
    for suffix in (".bin'", ".elf'", ".map'", "partition-table.bin'"):
        require(suffix in script, f"missing artifact evidence surface: {suffix}")
    require("console_primary = 'USB_SERIAL_JTAG'" in script,
            "build evidence must record the inspected primary console")
    require("framework_log_surface = 'UNREVIEWED-RUNTIME'" in script,
            "build evidence must preserve the runtime log-review gap")
    require("$requiredGeneratedProfileSelections" in script and
            "$requiredDisabledGeneratedProfileSelections" in script and
            'CONFIG_ESPTOOLPY_FLASHMODE="dio"' in script and
            'CONFIG_ESPTOOLPY_FLASHSIZE="16MB"' in script and
            'CONFIG_PARTITION_TABLE_FILENAME="partitions.csv"' in script,
            "build helper must reject or regenerate a stale generated profile")
    require("observed_flash_size_bytes = 16777216" in script and
            "observed_psram_size_bytes = 2097152" in script and
            "partition_layout = 'OTHP0/v1'" in script and
            "ordinary_v1_nvs_bytes = 12288" in script and
            "nimble_bond_persistence = 'BUILD-LINKED'" in script and
            "companion_v1_owner = 'BUILD-LINKED-ORDINARY-NVS-NOT-OAP0'" in script,
            "build evidence must record the exact memory/layout profile")
    require("image_header_flash_mode = 'DIO-bootstrap'" in script and
            "image_header_flash_size = '16MB'" in script and
            "image_header_flash_frequency = '80MHz'" in script,
            "build helper must verify and record the exact image header")
    require("partition_binary_verified = $partitionBinaryVerified" in script and
            "factory_slot_bytes = 5177344" in script and
            "ota_slot_bytes = 5242880" in script,
            "build helper must verify the recovery partition binary")
    require("companion_codec_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime self-check evidence")
    require("companion_request_coordinator_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime coordinator evidence")
    require("companion_gatt_session_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime GATT-session evidence")
    require("companion_gatt_authorization_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime authorization evidence")
    require("companion_gatt_authorization_adapter_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime callback-adapter evidence")
    require("companion_authorization_storage_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime storage self-check evidence")
    require("companion_ble_runtime_owner_self_check = 'BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny runtime-owner self-check evidence")
    require("companion_authorization_persistence = 'BUILD-LINKED-PROTECTED-BACKEND-NOT-INJECTED'" in script and
            "companion_authorization_storage_preflight = 'DENIED-NVS-ENCRYPTION-NOT-CONFIGURED'" in script,
            "build evidence must preserve closed protected-storage admission")
    require("companion_authorization_nvs_backend = 'BUILD-COMPILED-NOT-RUNTIME-INJECTED'" in script,
            "build evidence must distinguish compilation from runtime injection")
    require("companion_authorization_nvs_context = 'BUILD-COMPILED-NOT-RUNTIME-INJECTED'" in script,
            "build evidence must keep the context owner outside runtime")
    require("protected_root_key_roster_adapter = 'BUILD-COMPILED-NOT-RUNTIME-INJECTED'" in script and
            "protected_root_key_roster_execution = 'NOT-AUTHORIZED-NOT-RUN'" in script,
            "build evidence must keep the key-roster adapter inactive")
    require("$protectedRootRosterHeaderPath" in script and
            "$protectedRootRosterSourcePath" in script and
            "protected_root_key_roster_build_evidence = $protectedRootRosterBuildEvidence" in script,
            "build receipt must bind the exact adapter header and source")
    for required_receipt_field in (
        "name = Split-Path -Leaf $protectedRootRosterHeaderPath",
        "name = Split-Path -Leaf $protectedRootRosterSourcePath",
        "name = $protectedRootRosterObject.Name",
        "sha256 = (Get-FileHash -LiteralPath $protectedRootRosterObject.FullName",
    ):
        require(required_receipt_field in script,
                f"build receipt is missing roster revision evidence: {required_receipt_field}")
    require("protected_root_configuration_security_adapter = 'BUILD-COMPILED-NOT-RUNTIME-INJECTED'" in script and
            "protected_root_configuration_security_execution = 'NOT-AUTHORIZED-NOT-RUN'" in script,
            "build evidence must keep the configuration/security adapter inactive")
    require("$configurationSecurityHeaderPath" in script and
            "$configurationSecuritySourcePath" in script and
            "protected_root_configuration_security_build_evidence = $configurationSecurityBuildEvidence" in script,
            "build receipt must bind the exact configuration/security sources")
    for required_receipt_field in (
        "name = Split-Path -Leaf $configurationSecurityHeaderPath",
        "name = Split-Path -Leaf $configurationSecuritySourcePath",
        "name = $configurationSecurityObject.Name",
        "sha256 = (Get-FileHash -LiteralPath $configurationSecurityObject.FullName",
    ):
        require(required_receipt_field in script,
                f"build receipt is missing configuration/security evidence: {required_receipt_field}")
    for expected_hash in (
        "CD6C5462CB1B2ADFE7735915810461EDE96ECF0B830A0761E4CAF2E6CB982C73",
        "66A12FA28B11642385C54A249CEC8EBEE139BF7A5BF562B9D5AFF29A3B8CF3F4",
        "0B22F89D2B0F7EE315046DE5108C1DDDA8F46BB451985C7F66EB753301BFA69E",
        "4D488D3F2A75F0E55B903410987E08DCBAA550E11344032E93B315BEC87648A7",
        "B5299EE67627C912C5E7A0E4A908D1678FD0D2F12D5AFD7A58D849FC1BADAA30",
    ):
        require(expected_hash in script,
                f"build helper must pin OT-080 metadata source: {expected_hash}")
    for expected_hash in (
        "2589E0573A1F32C3CBF69D07AB1CF591A5A55935FBDCD76E12A59DA1DACA8B3D",
        "4D488D3F2A75F0E55B903410987E08DCBAA550E11344032E93B315BEC87648A7",
        "66A12FA28B11642385C54A249CEC8EBEE139BF7A5BF562B9D5AFF29A3B8CF3F4",
        "E7C04ACDF54CDA0EFF2F2AC7551D6B25CB782E62A2F221C0E4B31DDC37D57AB5",
        "B83AE97309A1AF3A7AE114C30033FDC88AB55842B0CF54ABBF64717C3AE9B8F7",
        "DA8BA0B51CEA533541E139D88F612ABECA447ACEB73F822A70C1A7A4D43E3234",
        "0B22F89D2B0F7EE315046DE5108C1DDDA8F46BB451985C7F66EB753301BFA69E",
        "28C92CF756E98CDBDC31FBBE0A4C7C23E0415E620CB51323D06B66939B33EEFB",
        "B73B8946370A4815391F90067C2A760466C60B68E67EB69FA725C14668430FDA",
        "ED0199B6407A1E920C9FC6169FB6E0EBA97241D01320FC52255E2AB16E1BDB06",
        "60C5EA67B4B957DEDF74477C3B618BE1C9B311099974EFD373E1500A58D181F9",
    ):
        require(expected_hash in script,
                f"build helper must pin OT-082 configuration/security source: {expected_hash}")
    require("companion_public_link_info = 'BUILD-LINKED-PUBLIC-READ-NOT-RUN'" in script and
            "bounded_public_link_window = 'HOST-TESTED-BUILD-LINKED-NOT-RUN'" in script and
            "public_link_hardware_observation = 'NOT-RUN'" in script,
            "build evidence must keep the public link at build-only status")
    require("$publicLinkInfoHeaderPath" in script and
            "$publicLinkInfoSourcePath" in script and
            "companion_public_link_info_build_evidence = $publicLinkInfoBuildEvidence" in script,
            "build receipt must bind the exact public link-info sources")
    for required_receipt_field in (
        "name = Split-Path -Leaf $publicLinkInfoHeaderPath",
        "name = Split-Path -Leaf $publicLinkInfoSourcePath",
        "name = $publicLinkInfoObject.Name",
        "sha256 = (Get-FileHash -LiteralPath $publicLinkInfoObject.FullName",
    ):
        require(required_receipt_field in script,
                f"build receipt is missing public link revision evidence: {required_receipt_field}")
    require("companion_public_link_info.cpp.obj" in script,
            "build helper must verify the public link-info object in the link map")
    require("companion_nimble_gatt = 'BUILD-LINKED-RUNTIME-PATH-NOT-RUN'" in script and
            "companion_nimble_runtime = 'CODED-BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must deny GATT/runtime execution evidence")
    require("heltec_v4_bench_nimble_order_tests.py" in script and
            "--idf-path $env:IDF_PATH" in script,
            "build helper must enforce pinned NimBLE disconnect ordering")
    require("oled_startup_display = 'CODED-BUILD-LINKED-NOT-RUN'" in script and
            "oled_controller_candidate = 'SSD1315-COMPATIBLE-128X64-NOT-PHYSICALLY-VERIFIED'" in script and
            "oled_ble_phase_status = 'HOST-TESTED-BUILD-LINKED-NOT-RUN'" in script,
            "build evidence must preserve the OLED execution and binding gap")
    require("oled_logo_source_sha256 = (Get-FileHash" in script and
            "$logoPath" in script,
            "build evidence must hash the exact admitted startup logo source")
    require("nimble_controller = 'CODED-BUILD-LINKED-NOT-RUN'" in script and
            "advertising = 'CODED-PRIVATE-SERVICE-ONLY-NOT-RUN'" in script and
            "application_authorization = 'BUILD-LINKED-V1-OWNER-BRIDGE-NOT-RUN'" in script,
            "build evidence must distinguish linked V1 authorization from runtime proof")
    require("companion_protocol.cpp.obj" in script and
            "companion_semantics.cpp.obj" in script and
            "companion_request_coordinator.cpp.obj" in script and
            "companion_gatt_session.cpp.obj" in script and
            "companion_authorization_wire.cpp.obj" in script and
            "companion_gatt_authorization.cpp.obj" in script and
            "companion_gatt_authorization_adapter.cpp.obj" in script and
            "companion_authorization.cpp.obj" in script and
            "companion_authorization_persistence.cpp.obj" in script and
            "companion_boot_self_check.cpp.obj" in script and
            "companion_nimble_gatt.cpp.obj" in script and
            "companion_authorization_storage.cpp.obj" in script,
            "build helper must verify all companion/self-check objects in the link map")
    require("companion_nimble_runtime.cpp.obj" in script and
            "companion_ble_runtime_owner.cpp.obj" in script,
            "build helper must verify runtime objects in the link map")
    require("companion_authorization_nvs_backend.cpp.obj" in script and
            "companion_authorization_protected_kv_media.cpp.obj" in script and
            "companion_authorization_nvs_context.cpp.obj" in script,
            "build helper must verify all inactive storage objects were compiled")
    require("companion_protected_root_key_roster_adapter.cpp.obj" in script,
            "build helper must verify the inactive key-roster adapter object")
    require("companion_protected_root_configuration_security_adapter.cpp.obj" in script,
            "build helper must verify the inactive configuration/security object")
    require("protected_nvs = 'NOT-INITIALIZED-NOT-VERIFIED'" in script and
            "private_bond_store = 'NIMBLE-NVS-BUILD-LINKED-NOT-RUN'" in script and
            "binding_prf_key = 'NOT-PROVISIONED-NOT-VERIFIED'" in script and
            "rollback_floor = 'NOT-IMPLEMENTED'" in script,
            "build evidence must distinguish ordinary V1 bonding from protected OAP0 gaps")
    require("heltec_startup_display.cpp.obj" in script and
            "heltec_v4_oled.cpp.obj" in script,
            "build helper must verify OLED owner and adapter objects in the link map")

    require("Generated sdkconfig did not select USB Serial/JTAG" in script,
            "build helper must inspect the generated console selection")

    forbidden_commands = (
        r"\bidf\.py\s+flash\b",
        r"\bwrite_flash\b",
        r"\besptool(?:\.py)?\b",
        r"\berase_flash\b",
        r"\b--port\b",
        r"\bCOM\d+\b",
    )
    combined = "\n".join(
        path.read_text(encoding="utf-8")
        for path in (BUILD_SCRIPT, TARGET / "CMakeLists.txt",
                     TARGET / "main" / "CMakeLists.txt")
    )
    for pattern in forbidden_commands:
        require(re.search(pattern, combined, re.IGNORECASE) is None,
                f"device-write surface present: {pattern}")

    destructive_idf_actions = (
        "flash", "app-flash", "app_flash", "bootloader-flash",
        "bootloader_flash", "partition-table-flash", "partition_table_flash",
        "encrypted-flash", "encrypted_flash", "erase-flash", "erase_flash",
        "erase-otadata", "erase_otadata",
    )
    for action in destructive_idf_actions:
        require(re.search(
            rf"(?m)^\s*{re.escape(action)}\s*$", script,
            re.IGNORECASE) is None,
            f"destructive ESP-IDF action present: {action}")


def test_automatic_termination_acceptance_surface() -> None:
    runtime = NIMBLE_RUNTIME.read_text(encoding="utf-8")
    policy = ANDROID_TERMINATION_POLICY.read_text(encoding="utf-8")
    instrumentation = ANDROID_TERMINATION_INSTRUMENTATION.read_text(
        encoding="utf-8")
    android_build = ANDROID_APP_BUILD.read_text(encoding="utf-8")

    require(
        re.search(
            r"kRuntimePolicy\s*\{\s*10000\s*,\s*1000\s*,\s*3\s*,"
            r"\s*45000\s*,\s*2000\s*\}",
            runtime,
        ) is not None,
        "target automatic termination policy must remain exactly 45 seconds",
    )
    require("TARGET_WINDOW_MILLIS = 15_000L" in policy,
            "Android acceptance must pin the exact target window")
    require(
        "TARGET_WINDOW_MILLIS - EARLY_CALLBACK_ALLOWANCE_MILLIS" in policy and
        "TARGET_WINDOW_MILLIS + LATE_CALLBACK_ALLOWANCE_MILLIS" in policy and
        "MAX_ACCEPTED_MILLIS + WAIT_MARGIN_MILLIS" in policy,
        "Android timing bounds must derive from the pinned target window",
    )
    for required in (
        "SystemClock.elapsedRealtime()",
        "AtomicLong(0L)",
        "stage.compareAndSet(Stage.HOLDING, Stage.DISCONNECTED)",
        "status == BluetoothGatt.GATT_SUCCESS",
        "PublicLinkAutomaticTerminationPolicy.acceptsElapsed(elapsedMillis)",
        "initial.size == 1",
        "setServiceUuid(ParcelUuid(SERVICE_UUID))",
        "postTermination.size == 1",
        "OT085B_PUBLIC_READ=",
        "OT085B_AUTOMATIC_TERMINATION=",
        "OT085B_COMPATIBLE_ADVERTISER_RETURNED=",
        "OT085B_PHONE_ACCEPTANCE=",
    ):
        require(required in instrumentation,
                f"missing bounded automatic-termination gate: {required}")
    for forbidden in (
        "gatt.disconnect(",
        ".requestDisconnect(",
        "BluetoothDevice.EXTRA_DEVICE",
        "result.device.address",
        "result.device.name",
        "selectedDevice in scan(",
    ):
        require(forbidden not in instrumentation,
                f"phone-driven or identity-bearing harness surface: {forbidden}")
    require(
        '"io.github.nbjelanovic.otclient.PublicLinkProbeInstrumentation"' in
        android_build and
        "androidx.test.runner.AndroidJUnitRunner" not in android_build,
        "the built test APK must register the bounded OT-085B instrumentation",
    )


def test_factory_reset_surfaces() -> None:
    input_header = FACTORY_RESET_INPUT_HEADER.read_text(encoding="utf-8")
    input_source = FACTORY_RESET_INPUT_SOURCE.read_text(encoding="utf-8")
    storage_header = FACTORY_RESET_STORAGE_HEADER.read_text(encoding="utf-8")
    storage_source = FACTORY_RESET_STORAGE_SOURCE.read_text(encoding="utf-8")
    receipt_header = RESET_RECEIPT_HEADER.read_text(encoding="utf-8")

    for required in (
        "kHeltecV4FactoryResetButtonGpio = 0",
        "kHeltecV4FactoryResetButtonPressedLevel = 0",
        "bool initialize()",
        "bool sample(bool& pressed)",
    ):
        require(required in input_header,
                f"factory-reset input header is missing: {required}")
    for required in (
        "GPIO_NUM_0",
        "GPIO_MODE_INPUT",
        "GPIO_PULLUP_ENABLE",
        "GPIO_PULLDOWN_DISABLE",
        "GPIO_INTR_DISABLE",
        "gpio_get_level(kFactoryResetButton)",
        "level != 0 && level != 1",
    ):
        require(required in input_source,
                f"factory-reset input source is missing: {required}")
    arbiter = (TARGET / "main/heltec_enrollment_input_arbiter.cpp").read_text(encoding="utf-8")
    arbiter_header = (TARGET / "main/heltec_enrollment_input_arbiter.hpp").read_text(encoding="utf-8")
    require("CompanionFactoryResetGesture gesture_" in arbiter_header and
            "EnrollmentReviewDeviceIo" in arbiter_header and
            "const auto raw_us=esp_timer_get_time()" in arbiter and
            "input_.sample(pressed)" in arbiter and
            "handle_event(gesture_.observe(button_down_,now_ms_))" in arbiter and
            "token==generation_" in arbiter and "token!=consumed_generation_" in arbiter and
            "fresh_release_sample_=true" in arbiter and
            "service_tick() && context_bound_" in arbiter,
            "actual arbiter must own checked sampling, reset priority, exact mutation tokens and post-frame observation")
    observe_body = arbiter[arbiter.index("bool HeltecEnrollmentInputArbiter::observe("):
                           arbiter.index("bool HeltecEnrollmentInputArbiter::acquire(")]
    require("esp_timer_get_time" not in observe_body and "input_.sample" not in observe_body,
            "review observation must remain cache-only")
    require("bind_admitted_context(" not in SOURCE.read_text(encoding="utf-8"),
            "target must not activate enrollment from this input adapter increment")
    for forbidden in (
        "gpio_isr_handler_add",
        "gpio_install_isr_service",
        "xTaskCreate",
        "vTaskDelay",
        "esp_timer_get_time",
        "CompanionPairingWindow",
        "nvs_",
        "esp_partition_erase",
    ):
        require(forbidden not in input_header + "\n" + input_source,
                f"factory-reset input must remain a caller-polled GPIO adapter: {forbidden}")

    for required in (
        'kHeltecV4FactoryResetMarkerNamespace[] = "ot_reset_v1"',
        'kHeltecV4FactoryResetRecordKey[] = "record_v1"',
        'kHeltecV4FactoryResetLegacyMarkerKey[] = "intent_v1"',
        'kHeltecV4FactoryResetLegacyReceiptKey[] = "receipt_v1"',
        "kHeltecV4FactoryResetRecordBytes = 16",
        "kHeltecV4FactoryResetRecordVersion = 1",
        "kHeltecV4FactoryResetMarkerValue = 0xa5",
        "kHeltecV4FactoryResetReceiptPendingValue = 0x5a",
        'kHeltecV4FactoryResetStatePartitionLabel[] = "ot_state"',
        "kHeltecV4FactoryResetStatePartitionType = 0x40",
        "kHeltecV4FactoryResetStatePartitionSubtype = 0x00",
        "state_partition(target::heltec_v4_bench::kBuiltBoard).address",
        "state_partition(target::heltec_v4_bench::kBuiltBoard).bytes",
        "kHeltecV4FactoryResetHasActiveMapPackageStorage = false",
        "HeltecV4FactoryResetMarkerStorage final",
        "HeltecV4FactoryResetUserDomainStorage final",
        "HeltecV4FactoryResetNimbleBondStorage final",
        "set_store_access_ready(bool ready)",
        "std::atomic<bool> store_access_ready_{false}",
    ):
        require(required in storage_header,
                f"factory-reset storage header is missing: {required}")
    for required in (
        "nvs_find_key(",
        "nvs_get_blob(",
        "nvs_set_blob(",
        "nvs_erase_key(",
        "nvs_commit(",
        "nvs_erase_all(",
        "nvs_get_used_entry_count(",
        "esp_partition_find_first(",
        "esp_partition_erase_range(",
        "bytes[index] != 0xff",
        "ble_store_config_read",
        "ble_store_config_write",
        "ble_store_config_delete",
        "ble_store_iterate(",
        "ble_store_clear()",
    ):
        require(required in storage_source,
                f"factory-reset storage source is missing: {required}")

    marker_commit = storage_source[
        storage_source.index("commit_intent_and_readback("):
        storage_source.index("complete_cleanup_and_readback()")
    ]
    require(marker_commit.count("set_marker_record(") == 1 and
            marker_commit.index("set_marker_record(") <
            marker_commit.index("nvs_commit(") <
            marker_commit.rindex("read_marker(handle_)"),
            "reset receipt and intent must use one record, commit, and exact readback")
    marker_complete = storage_source[
        storage_source.index("complete_cleanup_and_readback()"):
        storage_source.index("consume_completion_receipt_and_readback()")
    ]
    require("DeviceFactoryResetMarkerState::receipt_pending" in marker_complete and
            marker_complete.count("set_marker_record(") == 1 and
            marker_complete.count("nvs_erase_key(") == 1 and
            marker_complete.index("nvs_commit(") <
            marker_complete.rindex("read_marker(handle_)"),
            "app reset cleanup must durably transition to receipt-pending before reboot")
    marker_consume = storage_source[
        storage_source.index("consume_completion_receipt_and_readback()"):
        storage_source.index(
            "HeltecV4FactoryResetUserDomainStorage::inspect_absence()")
    ]
    require(marker_consume.count("nvs_erase_key(") == 1 and
            marker_consume.index("nvs_erase_key(") <
            marker_consume.index("nvs_commit(") <
            marker_consume.rindex("read_marker(handle_)"),
            "receipt marker may clear only after one record erase, commit, and exact readback")
    require("nvs_set_u8(" not in marker_commit + marker_complete + marker_consume and
            "nvs_set_u64(" not in marker_commit + marker_complete + marker_consume,
            "factory-reset state mutations must never return to split NVS keys")
    user_erase = storage_source[
        storage_source.index(
            "HeltecV4FactoryResetUserDomainStorage::erase_all_and_verify_absent()"):
        storage_source.index(
            "HeltecV4FactoryResetNimbleBondStorage::inspect_empty()")
    ]
    require(user_erase.index("erase_owner_namespace_and_verify()") <
            user_erase.index("esp_partition_erase_range(") <
            user_erase.index("inspect_state_partition()") <
            user_erase.rindex("inspect_absence()"),
            "complete owner/state erasure must be verified before reset proceeds")
    bond_erase = storage_source[
        storage_source.index(
            "HeltecV4FactoryResetNimbleBondStorage::erase_all_and_verify_empty()"):
    ]
    require("store_access_ready_.load(std::memory_order_acquire)" in
                storage_source and
            bond_erase.index("store_access_ready_.load") <
            bond_erase.index("exact_nimble_store_config_installed()") <
            bond_erase.index("ble_store_clear()") <
            bond_erase.index("inspect_nimble_store_empty()"),
            "all NimBLE bonds must clear only through a live initialized store and installed callbacks")
    for forbidden in (
        "nvs_flash_erase",
        "esp_flash_erase_region",
        "esp_ota_",
        "esp_efuse_",
        "bootloader_",
    ):
        require(forbidden not in storage_source,
                f"factory reset must not gain broad firmware/platform erasure: {forbidden}")

    app_main = SOURCE.read_text(encoding="utf-8")
    nimble_runtime = NIMBLE_RUNTIME.read_text(encoding="utf-8")
    main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    for required in (
        "kCompanionResetReceiptPayloadBytes = 13",
        "kCompanionResetReceiptServiceDataBytes =",
        "encode_companion_reset_receipt_service_data",
        "if (receipt == 0) return encoded",
        "encoded.bytes[16] = 'O'",
        "encoded.bytes[17] = 'T'",
        "encoded.bytes[18] = 'R'",
        "encoded.bytes[19] = 'R'",
        "encoded.bytes[20] = 0x01",
        "receipt >> (index * 8U)",
        "static_assert(kCompanionResetReceiptServiceDataBytes == 29)",
    ):
        require(required in receipt_header,
                f"reset receipt encoder is missing: {required}")
    reset_loop = app_main[
        app_main.rindex("const auto reset_event"):
        app_main.index("g_gnss.service(elapsed_ms)")
    ]
    require("heltec_enrollment_input_arbiter.hpp" in app_main and
            "g_factory_reset_input.poll()" in reset_loop and
            reset_loop.index(
                "CompanionFactoryResetGestureEvent::prompt_requested") <
            reset_loop.index("show_factory_reset_confirmation()") <
            reset_loop.index("g_factory_reset_input.cancel(reset_generation)") <
            reset_loop.index(
                "CompanionFactoryResetGestureEvent::prompt_cancelled") <
            reset_loop.index("clear_factory_reset_confirmation()") <
            reset_loop.index(
                "CompanionFactoryResetGestureEvent::commit_requested") <
            reset_loop.index("begin_companion_factory_reset()") <
            reset_loop.index("reset_result.accepted()") <
            reset_loop.index("DeviceFactoryResetPhase::") <
            reset_loop.index("show_factory_reset_in_progress()") <
            reset_loop.index("esp_restart()"),
            "app owner must render/cancel the prompt, show progress only for verified intent, and reboot after a contained commit attempt")

    begin_reset = nimble_runtime[
        nimble_runtime.index("begin_companion_factory_reset()"):
        nimble_runtime.index("service_companion_pairing_window(")
    ]
    require("FactoryResetLock reset_lock" in begin_reset and
            begin_reset.index("reset_lock.locked()") <
            begin_reset.index(
                "DeviceFactoryResetPhase::idle_old_state") and
            begin_reset.index("g_runtime_owner.callback_overflow()") <
            begin_reset.index("set_pairable_advertising_state(false)") <
            begin_reset.index("g_factory_reset_executor->begin()"),
            "physical reset must serialize with protected reset, contain BLE, then commit its marker")

    contained_recovery = nimble_runtime[
        nimble_runtime.index(
            "begin_contained_companion_factory_reset_recovery()"):
        nimble_runtime.index(
            "service_companion_pairing_window(",
            nimble_runtime.index(
                "begin_contained_companion_factory_reset_recovery()"))
    ]
    require("CompanionBleRuntimePhase::contained" in contained_recovery and
            "stack_shutdown_complete" in contained_recovery and
            "set_pairable_advertising_state(false)" in contained_recovery and
            "DeviceFactoryResetPhase::idle_old_state" in contained_recovery and
            "DeviceFactoryResetPhase::not_restored" in contained_recovery and
            "DeviceFactoryResetPhase::reconciliation_required" in
                contained_recovery and
            "begin_confirmed_recovery()" in contained_recovery and
            "start_advertising" not in contained_recovery,
            "contained runtime recovery must remain reset-only and use the physical-recovery executor entry")

    runtime_failure = app_main[
        app_main.index(
            "[[noreturn]] void contain_runtime_failure(const char* site, unsigned code)"):
        app_main.index("}  // namespace")
    ]
    require("fault_companion_pairing_window()" in runtime_failure and
            "contain_companion_nimble_runtime_for_recovery()" in runtime_failure and
            "if (!ble_containment_verified)" in runtime_failure and
            "StartupDisplayFrame::ble_error" in runtime_failure and
            "g_factory_reset_input.poll()" in runtime_failure and
            runtime_failure.index("fault_companion_pairing_window()") <
            runtime_failure.index("contain_companion_nimble_runtime_for_recovery()") <
            runtime_failure.index("if (!ble_containment_verified)") <
            runtime_failure.index("g_factory_reset_input.poll()") and
            runtime_failure.index(
                "CompanionFactoryResetGestureEvent::prompt_requested") <
            runtime_failure.index("show_factory_reset_confirmation()") <
            runtime_failure.index(
                "CompanionFactoryResetGestureEvent::commit_requested") <
            runtime_failure.index(
                "begin_contained_companion_factory_reset_recovery()") <
            runtime_failure.index("verified_intent") <
            runtime_failure.index("reconciliation_required") <
            runtime_failure.index("esp_restart()") <
            runtime_failure.index("rearm_after_noncommit(reset_generation)"),
            "BLE failure containment must independently verify stack shutdown, reboot only durable/uncertain intent, and otherwise rearm")

    containment_gate = nimble_runtime[
        nimble_runtime.index("bool contain_companion_nimble_runtime_for_recovery()"):
        nimble_runtime.index("void observe_companion_app_factory_reset_command(")
    ]
    require(containment_gate.index("set_pairable_advertising_state(false)") <
            containment_gate.index("g_runtime_owner.callback_overflow()") <
            containment_gate.index("stack_shutdown_complete"),
            "reset recovery must suppress D1 and independently verify complete BLE shutdown")
    for forbidden in (
        "service_companion_nimble_runtime",
        "service_companion_pairing_window",
        "g_gnss.service",
        "battery_read",
        "heartbeat elapsed_ms",
    ):
        require(forbidden not in runtime_failure,
                f"ordinary runtime work is forbidden in BLE failure containment: {forbidden}")

    input_initialization = app_main[
        app_main.index("const auto started_at_ms"):
        app_main.index("ESP_LOGI(kLogTag, \"companion runtime started\")")
    ]
    require(input_initialization.index(
                "g_factory_reset_input.initialize()") <
            input_initialization.index("start_companion_nimble_runtime("),
            "physical reset input must be available before companion runtime startup can fail")

    contain_stack = nimble_runtime[
        nimble_runtime.index("bool contain_stack() override"):
        nimble_runtime.index("void observe_host_run_exit()")
    ]
    require(contain_stack.index("nimble_port_stop()") <
            contain_stack.index("FactoryResetLock reset_lock") <
            contain_stack.index("continue_cleanup()") <
            contain_stack.index("set_store_access_ready(false)") <
            contain_stack.index("nimble_port_deinit()") and
            "CompanionAppFactoryResetPhase::response_confirmed" in
                contain_stack and
            "CompanionAppFactoryResetPhase::response_unknown" in
                contain_stack,
            "app reset must clean through the live stopped NimBLE store before deinit")

    nimble_gatt = NIMBLE_GATT.read_text(encoding="utf-8")
    command_access = nimble_gatt[
        nimble_gatt.rindex("int command_access("):
        nimble_gatt.rindex("int stream_access(")
    ]
    require(command_access.index("is_factory_reset_command(encoded)") <
            command_access.index(
                "acquire_companion_factory_reset_serialization()") <
            command_access.index("g_adapter->service_command(") <
            command_access.index(
                "observe_companion_app_factory_reset_command(") <
            command_access.index(
                "release_companion_factory_reset_serialization()"),
            "protected and physical reset entry must share one target mutex")

    cold_cleanup = nimble_runtime[
        nimble_runtime.index("const auto complete_committed_reset"):
        nimble_runtime.index("DeviceFactoryResetResult reset_restored")
    ]
    require(cold_cleanup.index("while (true)") <
            cold_cleanup.index("continue_cleanup()") <
            cold_cleanup.index("esp_restart()") <
            cold_cleanup.index("vTaskDelay") and
            "return false" not in cold_cleanup,
            "a committed reset must retry internally instead of falling into permanent suspend")
    receipt_retry = cold_cleanup[cold_cleanup.index(
        "const auto consume_committed_receipt"):]
    require(receipt_retry.index("while (true)") <
            receipt_retry.index("consume_completion_receipt()") <
            receipt_retry.index("vTaskDelay") <
            receipt_retry.index("esp_restart()") and
            "return false" not in receipt_retry,
            "durable receipt consumption must reboot/retry instead of entering BLE-error suspend")
    receipt_boot = nimble_runtime[
        nimble_runtime.index("DeviceFactoryResetResult reset_restored"):
        nimble_runtime.index("const auto owner_restored")
    ]
    require(receipt_boot.index("consume_committed_receipt()") <
            receipt_boot.index("g_boot_reset_receipt.store(") and
            "DeviceFactoryResetPhase::completion_receipt_pending" in
                receipt_boot,
            "boot must consume the durable receipt before publishing it from RAM")
    advertising = nimble_runtime[
        nimble_runtime.index("bool configure_advertising_fields()"):
        nimble_runtime.index("bool stack_initialized_")
    ]
    require("fields.uuids128 = &kAdvertisingUuids[pairable ? 1 : 0]" in
                advertising and
            "encode_companion_reset_receipt_service_data(receipt)" in
                advertising and
            "response.svc_data_uuid128 = encoded.bytes.data()" in
                advertising and
            "ble_gap_adv_rsp_set_fields(&response)" in advertising,
            "D1 must remain primary while the exact OTRR receipt is scan-response service data")
    observer = nimble_runtime[
        nimble_runtime.index("void observe_companion_app_factory_reset_command("):
        nimble_runtime.index("void observe_companion_app_factory_reset_response(")
    ]
    require("g_factory_reset_action_authority->status()" in observer and
            ".protected_operations_blocked" in observer and
            observer.index("protected_operations_blocked") <
            observer.index("g_app_factory_reset_phase.compare_exchange_strong"),
            "a queued rejected reset must not enter runtime containment")
    require(observer.index(
                "g_app_factory_reset_response_started_ms.compare_exchange_strong") <
            observer.index("g_app_factory_reset_phase.compare_exchange_strong"),
            "reset response timestamp must publish before response-pending phase")
    require("xQueueOverwrite(g_verified_gatt_progress_queue" in nimble_runtime and
            "xQueueCreateStatic(\n            1, sizeof(VerifiedGattProgress)" in
                nimble_runtime,
            "verified GATT progress must coalesce outside the bounded event queue")
    apply_event = nimble_runtime[
        nimble_runtime.index("CompanionBleRuntimeError apply_event("):
        nimble_runtime.index("}  // namespace")
    ]
    require("companion_nimble_gatt_adapter_status()" not in apply_event and
            "g_owner_gatt_transport_generation" in apply_event,
            "the owner task must validate GATT progress without reading callback-owned adapter state")
    for forbidden in (
        "heltec_v4_pairing_input.hpp",
        "g_pairing_input",
        "PairingInputEvent",
        "open_companion_pairing_window(",
    ):
        require(forbidden not in app_main + "\n" + nimble_runtime,
                f"old manual pairing input must be unreachable: {forbidden}")
    require('"heltec_v4_pairing_input.cpp"' not in main_cmake and
            '"heltec_v4_factory_reset_input.cpp"' in main_cmake and
            '"heltec_v4_factory_reset_storage.cpp"' in main_cmake and
            "companion_factory_reset_gesture.cpp" in main_cmake and
            "device_factory_reset_executor.cpp" in main_cmake and
            "companion_factory_reset_authority.cpp" in main_cmake,
            "target must unlink old pairing input and link the complete reset path")


def test_live_heltec_snapshot_authority_mapping() -> None:
    runtime = NIMBLE_RUNTIME.read_text(encoding="utf-8")
    helper = (TARGET / "main/heltec_v4_gnss_snapshot.hpp").read_text(
        encoding="utf-8")

    denied = re.search(
        r"class DeniedSnapshotAuthority final.*?^};",
        runtime,
        flags=re.MULTILINE | re.DOTALL,
    )
    require(denied is not None and
            "CompanionAuthorityError::not_ready" in denied.group(0),
            "intentional denied snapshot authority must remain available")

    live = re.search(
        r"^\s*(?P<type>[A-Za-z_][A-Za-z0-9_]*)\s+"
        r"g_snapshot_authority\s*(?:\{\s*\})?\s*;\s*(?://.*)?$",
        runtime,
        flags=re.MULTILINE,
    )
    require(live is not None, "missing live Heltec snapshot authority binding")
    require(live.group("type") == "HeltecV4SnapshotAuthority",
            "live Heltec runtime must not bind the always-not_ready snapshot authority")

    admitted = re.search(
        r"class HeltecV4SnapshotAuthority final.*?^};",
        runtime,
        flags=re.MULTILINE | re.DOTALL,
    )
    require(admitted is not None,
            "missing truthful Heltec snapshot authority")
    authority = admitted.group(0)
    require("HeltecV4GnssSnapshot g_gnss_snapshot;" in runtime and
            "portMUX_TYPE g_snapshot_mux = portMUX_INITIALIZER_UNLOCKED;" in runtime,
            "Heltec authority must bind the complete synchronized GNSS publication")
    read = "g_gnss_snapshot.read("
    require(authority.count(read) == 1 and
            authority.index("portENTER_CRITICAL(&g_snapshot_mux)") <
            authority.index(read) <
            authority.index("portEXIT_CRITICAL(&g_snapshot_mux)") <
            authority.index("return result;"),
            "Heltec authority must return one locked request-time snapshot")
    require("esp_timer_get_time() / 1000" in authority,
            "snapshot freshness must use the target monotonic clock")
    for forbidden in ("uart_", "adc_", "nvs_", "g_gnss."):
        require(forbidden not in authority,
                f"snapshot callback must not acquire sensor/storage state: {forbidden}")
    publication = runtime.split("void publish_companion_gnss_observation(", 1)[1].split(
        "CompanionBleRuntimeError service_companion_nimble_runtime(", 1)[0]
    require(publication.index("portENTER_CRITICAL(&g_snapshot_mux)") <
            publication.index("g_gnss_snapshot.publish(initialized, fix, observed_at_ms)") <
            publication.index("portEXIT_CRITICAL(&g_snapshot_mux)") and
            "publish_companion_gnss_observation(" in SOURCE.read_text(encoding="utf-8"),
            "the app task must publish a complete observation under the same lock")
    snapshot_body = helper.split(
        "[[nodiscard]] companion::CompanionSnapshotAuthorityResult read(", 1)[1].split(
        "private:", 1)[0]
    require(re.search(
        r"\bCompanionStatusSnapshot\s+snapshot\s*\{\s*\}\s*;",
        snapshot_body,
    ) is not None, "Heltec authority must build one explicit snapshot value")
    assignments = (
        (r"\bsnapshot\.revision\s*=\s*revision_\s*;",
         "coherent observation revision"),
        # I-422: the radio's published state (unavailable until published).
        (r"\bsnapshot\.radio\s*=\s*radio_\s*;", "published radio state"),
        (r"\bsnapshot\.gnss\s*=\s*state_\s*;",
         "published coarse GNSS state"),
        (r"\bsnapshot\.power\s*=\s*CompanionPowerState::unknown\s*;",
         "power unknown"),
        (r"\bsnapshot\.position_sharing\s*=\s*"
         r"CompanionPositionSharingState::stopped\s*;",
         "position sharing stopped"),
    )
    for pattern, description in assignments:
        require(len(re.findall(pattern, snapshot_body)) == 1,
                f"Heltec snapshot must assign exactly one {description}")
    require("radio_{companion::CompanionRadioState::unavailable};" in helper,
            "the radio reads unavailable until its state is published (I-422)")
    require(snapshot_body.count("snapshot.") == len(assignments),
            "Heltec snapshot must not mutate undocumented fields")
    semantics = (ROOT / "firmware/components/companion/include/opentrail/"
                 "companion_semantics.hpp").read_text(encoding="utf-8")
    defaults = re.search(r"struct CompanionStatusSnapshot\s*\{.*?^};",
                         semantics, flags=re.MULTILINE | re.DOTALL)
    require(defaults is not None, "snapshot value defaults must remain explicit")
    for field in ("queued_action_count", "pending_critical_alert_id"):
        require(re.search(r"\b" + field + r"\s*\{\s*0\s*\}\s*;", defaults.group(0))
                is not None,
                f"value-initialized snapshot must retain zero {field}")
    require("std::uint32_t revision_{1};" in helper and
            "if (exhausted_) return {CompanionAuthorityError::not_ready, {}};" in helper,
            "snapshot revisions must start nonzero and fail closed at exhaustion")
    for state in ("unknown", "unavailable", "searching", "current", "stale", "fault"):
        require("CompanionGnssState::" + state in helper,
                f"GNSS bridge must retain the accepted {state} mapping")
    require(re.search(
        r"return\s*\{\s*CompanionAuthorityError::none\s*,\s*snapshot\s*\}\s*;",
        snapshot_body,
    ) is not None,
            "Heltec authority must return the exact populated snapshot as ready")

    composition = runtime[
        runtime.index("static CompanionRequestCoordinator request_coordinator{"):
        runtime.index("static CompanionV1BondOwnerBridge owner_bridge{")
    ]
    require("g_snapshot_authority" in composition,
            "Heltec request coordinator must receive the admitted authority")
    require("DeniedSnapshotAuthority" not in composition,
            "Heltec production composition must not receive the denied authority")


def test_secure_random_surface() -> None:
    header = SECURE_RANDOM_HEADER.read_text(encoding="utf-8")
    source = SECURE_RANDOM_SOURCE.read_text(encoding="utf-8")
    for required in (
        "final : public security::SecureRandomSource",
        "set_entropy_state", "state() const override", "fill(",
        "kMaximumSecureRandomRequestBytes", "esp_fill_random",
    ):
        require(required in header + "\n" + source,
                f"secure random adapter is missing: {required}")
    for forbidden in ("ESP_LOG", "printf", "snprintf", "%06"):
        require(forbidden not in header + "\n" + source,
                f"secure random adapter must retain/log no PIN: {forbidden}")
    app_main = SOURCE.read_text(encoding="utf-8")
    main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    require("HeltecV4SecureRandom g_pairing_random" in app_main and
            "set_entropy_state" in app_main,
            "app owner must gate target entropy on synchronized NimBLE state")
    require('"heltec_v4_secure_random.cpp"' in main_cmake and
            '"${OPENTRAIL_COMPONENT_ROOT}/security/include"' in main_cmake and
            "companion_pairing_window.cpp" in main_cmake,
            "target build must admit RNG and shared pairing component")


def test_configuration_transport_and_storage_surface() -> None:
    cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    gatt = (TARGET / "main" / "companion_nimble_gatt.cpp").read_text(encoding="utf-8")
    runtime = (TARGET / "main" / "companion_nimble_runtime.cpp").read_text(encoding="utf-8")
    storage = (TARGET / "main" / "companion_name_storage.cpp").read_text(encoding="utf-8")
    reset = FACTORY_RESET_STORAGE_SOURCE.read_text(encoding="utf-8")
    for token in ("companion_name_storage.cpp", "companion_region_storage.cpp",
                  "companion_region_owner.cpp", "companion_configuration_codec.cpp",
                  "companion_public_profile_codec.cpp", "companion_public_profile_owner.cpp",
                  "companion_public_profile_storage.cpp",
                  "companion_configuration_dispatcher.cpp", "companion_device_name_codec.cpp",
                  "companion_device_name_owner.cpp", "oled_time_admission.cpp"):
        require(cmake.count(token) == 1, f"configuration source must link exactly once: {token}")
    for gate in ("life.application_authorized", "life.normal_session_active",
                 "life.indication_subscribed", "life.att_mtu >= 151",
                 "status.secure_bond", "life.encrypted", "life.authenticated_bond",
                 "g_configuration_blocked_generation", "g_configuration_revoked"):
        require(gate in gatt, f"configuration authority gate missing: {gate}")
    require("#if OPENTRAIL_CONFIRMATION_EVALUATION\nconstexpr std::uint8_t kSelectedConfigurationMinor = kConfirmationEvaluationMinor;\nconstexpr std::uint8_t kSelectedConfigurationCapabilities = kConfirmationEvaluationCapabilities;\n#else\nconstexpr std::uint8_t kSelectedConfigurationMinor = kPublicProfileMinor;\nconstexpr std::uint8_t kSelectedConfigurationCapabilities = 0xff;\n#endif" in gatt and
            "encode_configuration_info({kSelectedConfigurationCapabilities, kSelectedConfigurationMinor}" in gatt and
            "g_adapter->read_protocol_info(" in gatt,
            "selected normal0.5 must retain the restricted claim ProtocolInfo path")
    for surface in ("kConfigurationRecordBytes", "decode_configuration_frame",
                    "g_indication_port.reserve(", "g_configuration_lane.matches(",
                    "g_configuration_lane.can_execute(", "work.admitted_ms",
                    "g_configuration_lane.response_ready = true",
                    "configuration_response_event", "ble_npl_eventq_put"):
        require(surface in gatt, f"bounded configuration handoff missing: {surface}")
    require("decode_configuration_frame(encoded.data, encoded.size, kSelectedConfigurationMinor)" in gatt and
            "companion_configuration_region()" in gatt and
            "erase_user_namespace_and_verify(kCompanionRegionNvsNamespace)" in reset and
            "inspect_user_namespace(kCompanionRegionNvsNamespace)" in reset,
            "region must use strict profile3 and whole-namespace reset admission")
    lane = (TARGET / "main" / "companion_configuration_lane.hpp").read_text(encoding="utf-8")
    # I-245: command_access admits kinds only through the host-tested predicate,
    # with the direct-chat backend the dispatcher was given.
    require("selected_command_kind_admissible(frame.value, gate, g_parameters_continuation," in gatt and
            "g_location_backend != nullptr, g_direct_backend != nullptr," in gatt and
            "g_direct_backend = direct;" in gatt and
            "return gate.selected_minor == companion::kPublicProfileMinor;" in lane and
            "case companion::kConfigurationDirectCommandKind:" in lane,
            "selected Command kind admission must use the shared predicate and the wired direct backend")
    # I-246: chat requests (0x0c) are wiped from every copy, like location (0x0a).
    require(gatt.count("configuration_request_wiped(") == 4 and
            "== kConfigurationLocationCommandKind" not in gatt and
            "kind == companion::kConfigurationDirectCommandKind" in lane,
            "the four request wipe sites must use the shared predicate covering chat requests")
    require("kSelectedConfigurationMinor == kPublicProfileMinor ? public_profile : nullptr" in gatt and
            "companion_public_profile_storage()" in runtime and
            "kCompanionPublicProfileNvsNamespace" in reset,
            "public profile must use exact negotiated operation, actual storage and reset inventory")
    command = gatt.split("int command_access(", 2)[-1].split("int stream_access", 1)[0]
    require("g_configuration_dispatcher->execute" not in command and
            "g_configuration_dispatcher->submit" not in command and
            "nvs_" not in command,
            "configuration callbacks must only admit/copy, never execute storage owners")
    require("try_acquire_companion_factory_reset_serialization()" in command and
            "xSemaphoreTake(g_factory_reset_mutex, 0)" in runtime,
            "legacy reset callback must not wait behind the app reset/GATT lock order")
    for surface in ("kCompanionNameNvsNamespace", "kCompanionNameNvsKey",
                    "DeviceNameCommitStatus::possibly_committed", "nvs_get_used_entry_count",
                    "DeviceNameLoadStatus::unsupported", "nvs_close(handle)"):
        require(surface in storage, f"name storage containment missing: {surface}")
    require("inspect_user_namespace(kCompanionNameNvsNamespace)" in reset and
            "erase_user_namespace_and_verify(kCompanionNameNvsNamespace)" in reset,
            "name persistence must participate in reset erase and fresh absence verification")


def test_retained_identity_runtime_surface():
    runtime = (TARGET / "main/companion_nimble_runtime.cpp").read_text()
    owner = (TARGET / "main/heltec_enrollment_identity_owner.cpp").read_text()
    configure = runtime[runtime.index("const auto owner_restored ="):runtime.index("bool register_protected_service()")]
    require(configure.index("if (owner_unowned !=") < configure.index("load_retained_enrollment_identity()") < configure.index("g_boot_unowned ="),
            "retained identity must load only after reset restoration and owner consistency")
    require("#if !OPENTRAIL_CONFIRMATION_EVALUATION" in configure,
            "product retained identity must remain excluded from confirmation profile")
    contain = runtime[runtime.index("bool contain_stack() override"):runtime.index("bool contain_stack() override")+800]
    require(contain.index("retire_retained_enrollment_identity()") < contain.index("if (contained_)"),
            "every containment including repeated/failed teardown must retire first")
    require("identity_.load_existing()" in owner and "identity_.initialize()" not in owner and
            "if(retired) return" in owner and "retired=true" in owner,
             "boot must not provision; preconstruction retirement must be terminal")


def test_selected_enrollment_request_route():
    gatt = (TARGET / "main/companion_nimble_gatt.cpp").read_text()
    runtime = (TARGET / "main/companion_nimble_runtime.cpp").read_text()
    base = runtime[runtime.index("class ConfigurationBaseAuthority final"):
                   runtime.index("ConfigurationBaseAuthority g_configuration_base;")]
    require("CompanionActionKind::start_enrollment" in base and
            "admit_selected_enrollment_request(request_context," in base and
            "#if OPENTRAIL_CONFIRMATION_EVALUATION\n                return false;" in base,
            "normal selected kind-2 action must route only to pending admission")
    # R2a review: busy, invalid and retired get a correlated rejected result;
    # lane and gate failures (refused) stay unanswered.
    require("if (admission == SelectedEnrollmentAdmission::refused) return false;" in base and
            "admission == SelectedEnrollmentAdmission::busy ? CompanionActionRejectReason::busy" in base and
            "admission == SelectedEnrollmentAdmission::invalid ? CompanionActionRejectReason::policy_denied" in base,
            "pairing admission reply must distinguish busy, invalid and unanswered refusals")
    admission = gatt[gatt.index("SelectedEnrollmentAdmission admit_selected_enrollment_request("):
                     gatt.index("bool companion_nimble_gatt_definition_self_check()")]
    for gate in ("#if OPENTRAIL_CONFIRMATION_EVALUATION", "GattLock lock;",
                 "selected_enrollment_lane_admissible(", "g_phone_status.ready(",
                 "decode_configuration_frame(", "CompanionActionKind::start_enrollment",
                 "g_selected_enrollment_requests.admit(",
                 # D-085: phone-chosen role and pairing code reach the request.
                 "action.value.enrollment_role, action.value.pairing_code",
                 # R2a review: request-level refusals map to distinct results.
                 "case SelectedEnrollmentRequestResult::busy: return SelectedEnrollmentAdmission::busy;"):
        require(gate in admission, f"selected enrollment admission gate missing: {gate}")
    disconnect = gatt[gatt.index("case BLE_GAP_EVENT_DISCONNECT: {"):
                      gatt.index("case BLE_GAP_EVENT_ENC_CHANGE:")]
    require(disconnect.index("const auto pending_enrollment") <
            disconnect.index("g_adapter->disconnect(handle)") <
            disconnect.index("if (disconnected == CompanionGattAdapterError::none)") <
            disconnect.index("cancel_exact(") and
            "pending_enrollment.authority.transport_generation" in disconnect and
            "pending_enrollment.authority.session_nonce" in disconnect,
            "only accepted exact active-link disconnect may cancel pending request")
    require("if (g_configuration_lane.occupied && g_configuration_lane.expired(now_ms()))" in gatt and
            "if (!delivered_current)\n                    cancel_enrollment_for_lane" in gatt,
            "every lane phase and late indication must release pending request")
    contain = runtime[runtime.index("bool contain_stack() override"):
                      runtime.index("bool contain_stack() override") + 900]
    require(contain.index("retire_retained_enrollment_identity()") <
            contain.index("if (!retire_selected_enrollment_request()) return false;") <
            contain.index("if (contained_)"),
            "both identity and pending request must retire before fallible teardown")
    retirement = gatt[gatt.index("bool retire_selected_enrollment_request()"):
                      gatt.index("void service_companion_configuration()")]
    require("if (!lock) return false;" in retirement and
            "invalidate_companion_configuration_locked(true);" in retirement and
            "g_configuration_revoked && !g_configuration_lane.occupied" in retirement,
            "selected containment must retire and invalidate under one checked lock")


def test_pairing_result_protected_route():
    """D-111 target composition: discovery is metadata; results need owned Ready."""
    gatt = NIMBLE_GATT.read_text()
    runtime = NIMBLE_RUNTIME.read_text()
    companion = ROOT / "firmware/components/companion"
    dispatcher = (companion / "src/companion_configuration_dispatcher.cpp").read_text()
    lane = (TARGET / "main/companion_configuration_lane.hpp").read_text()
    pairing = (TARGET / "main/board_pairing_runtime.cpp").read_text()

    metadata = gatt[gatt.index("int pairing_result_feature_access("):
                    gatt.index("ble_gatt_dsc_def kPairingResultDescriptors[]")]
    require("BLE_GATT_ACCESS_OP_READ_DSC" in metadata and
            "constexpr std::uint8_t version = 2;" in metadata and
            "os_mbuf_append(context->om, &version, sizeof(version))" in metadata and
            metadata.count("os_mbuf_append(") == 1 and
            "g_pairing_result" not in metadata and "snapshot" not in metadata,
            "pairing feature descriptor may expose only its one-byte version")
    definitions = gatt[gatt.index("ble_gatt_dsc_def kPairingResultDescriptors[]"):
                       gatt.index("const ble_gatt_svc_def kServices[]")]
    require("BLE_ATT_F_READ, 0, pairing_result_feature_access" in definitions and
            definitions.index("{&kProtocolInfoUuid.u, protocol_info_access") <
            definitions.index("kPairingResultDescriptors,", definitions.index("const ble_gatt_chr_def")) <
            definitions.index("{&kCommandUuid.u, command_access"),
            "feature discovery must be the read-only ProtocolInfo descriptor")

    protected = gatt[gatt.index("bool companion_pairing_result_snapshot("):
                     gatt.index("bool companion_nimble_gatt_definition_self_check()")]
    for gate in ("GattLock lock;", "g_configuration_revoked",
                 "update_configuration_authority();",
                 "kSelectedConfigurationMinor != kPublicProfileMinor",
                 "g_configuration_authority.phase != DeviceNamePhase::connected",
                 "g_configuration_authority.context != context",
                 "!g_phone_status.ready(g_configuration_authority, status.transport_generation)"):
        require(gate in protected, f"pairing result read lacks owned-Ready gate: {gate}")
    require(protected.index("!g_phone_status.ready(") <
            protected.index("g_pairing_result.read(g_configuration_authority)"),
            "result owner may be read only after current protected Ready")

    base = runtime[runtime.index("class ConfigurationBaseAuthority final"):
                   runtime.index("ConfigurationBaseAuthority g_configuration_base;")]
    status = base[base.index("if (request.kind == 1)"):base.index("} else if (request.kind == 2)")]
    require("decode_companion_pairing_snapshot_request(payload).decoded()" in status and
            "!decode_companion_snapshot_request(payload).decoded()" in status and
            "if (pairing_read)" in status and
            status.index("companion_pairing_result_snapshot(request_context, pairing)") <
            status.index("encode_companion_pairing_status_snapshot(") and
            "} else {" in status and "encode_companion_status_snapshot(snapshot.snapshot," in status,
            "opt-in status must read authorized results while ordinary status keeps V0")
    require("(selected_minor_!=kPublicProfileMinor || !ready_)" in dispatcher and
            "if(request.kind==1 && !pairing_snapshot) ready_=true;" in dispatcher,
            "version1 result polling requires Ready and cannot establish bootstrap Ready")
    phone_status = lane[lane.index("class ConfigurationPhoneStatus"):]
    require("decode_companion_status_snapshot(" in phone_status and
            "decode_companion_pairing_status_snapshot(" not in phone_status and
            phone_status.index("if (!snapshot.decoded()) return;") <
            phone_status.index("ready_ = true;"),
            "acknowledged V0 snapshot remains the phone Ready bootstrap")

    completion_start = gatt.index("companion_pairing_request_complete(")
    completion = gatt[completion_start:gatt.index("\n}\n", completion_start) + 2]
    require("GattLock lock;" in completion and
            "g_selected_enrollment_requests.cancel_exact(request)" in completion and
            "g_pairing_result" not in completion,
            "ending one runtime must release only its exact request and retain the independent result")
    ending = pairing[pairing.index("void BoardPairingRuntime::end("):
                     pairing.index("void BoardPairingRuntime::service(")]
    require(ending.index("session_.reset();") <
            ending.index("companion_pairing_request_complete(phone_)"),
            "the original phone request must stay admitted through session cleanup and final resend linger")

    projection = pairing[pairing.index("void BoardPairingRuntime::publish_result("):
                         pairing.index("void BoardPairingRuntime::end(")]
    helper = (TARGET / "main/board_pairing_result.hpp").read_text()
    require("project_board_pairing_result(" in projection and
            "record, successful_start_, session_ && session_->pairing_archive_recovery(), fallback, reason" in projection and
            "projection.state, projection.reason, projection.peer_short_id" in projection,
            "production must use the tested projection with successful-start and archive-recovery guards")
    require("if (!successful_start || archive_recovery) return result;" in helper and
            helper.index("if (!successful_start || archive_recovery)") <
            helper.index("Completion::peer_confirmed") and
            "record.phase == Completion::peer_confirmed || record.phase == Completion::committed" in helper and
            "record.phase == Completion::peer_confirmed ? State::paired_both : State::paired_local" in helper and
            "record.peer[30]" in helper and "record.peer[31]" in helper,
            "failed starts and archived replies cannot project old success; current success needs durable proof")
    startup = pairing[pairing.index("bool BoardPairingRuntime::start("):
                      pairing.index("void BoardPairingRuntime::publish_result(")]
    require(startup.index("successful_start_ = false;") <
            startup.index("companion_pairing_result_claim(phone_)") and
            startup.index("session_->start_pairing(") <
            startup.index("successful_start_ = coordinator_->begin(now_ms);") and
            "return successful_start_;" in startup and
            ending.index("session_.reset();") < ending.index("successful_start_ = false;"),
            "successful-start evidence must be reset per request, set after bound begin, and cleared after cleanup")
    service = pairing[pairing.index("void BoardPairingRuntime::service("):
                      pairing.index("void BoardPairingRuntime::sent(")]
    require("!session_->pairing_archive_recovery()" in service and
            "PairingCompletionPhase::committed" in service and
            "PairingCompletionPhase::peer_confirmed" in service and
            "publish_result(" in service,
            "service must publish local and bilateral durable stages without attributing archive replies")
    require("Store::completion), &*storage_)" in pairing and
            "route_pairing_archive_challenge(*session_, frame," in pairing and
            "limits.recovery_completion = true;" in pairing,
            "production next-contact recovery must use the durable store and exact archived-transaction route")



def test_board_pair_phone_wait_logged():
    """I-324: a board pair logs when it starts and stops waiting for its phone's approval."""
    pairing = (TARGET / "main/board_pairing_runtime.cpp").read_text(encoding="utf-8")
    service = pairing[pairing.index("void BoardPairingRuntime::service("):]
    require("phone_approver_.waiting_for_phone() != phone_wait_logged_" in service and
            "\"waiting for the phone's approval\"" in service and "!direct_" in service,
            "the board pair must log when its review waits for the phone (I-324)")
    end = pairing[pairing.index("void BoardPairingRuntime::end("):pairing.index("void BoardPairingRuntime::service(")]
    require("phone approval wait over: attempt ended" in end and "phone_wait_logged_ = false;" in end,
            "an attempt that ends while waiting must close the logged wait (I-324)")


def test_pairing_end_leaves_the_chat_to_the_next_pass():
    """I-418 (bench 2026-12-18): ending a pairing attempt and opening the chat never share a main-loop pass."""
    pairing = (TARGET / "main/board_pairing_runtime.cpp").read_text(encoding="utf-8")
    end = pairing[pairing.index("void BoardPairingRuntime::end("):pairing.index("void BoardPairingRuntime::service(")]
    service = pairing[pairing.index("void BoardPairingRuntime::service("):]
    require("ended_in_service_ = true;" in end and "attempt end took %lu ms (session close %lu ms)" in end,
            "ending an attempt must mark the pass and log its cost (I-418)")
    require(service.index("ended_in_service_ = false;") < service.index("if (busy_ || phase_ == Phase::closed) return;"),
            "each pairing service call must clear the mark first (I-418)")
    app = (TARGET / "main/app_main.cpp").read_text(encoding="utf-8")
    chats = app[app.index("const bool chats_allowed ="):]
    chats = chats[:chats.index(";")]
    require("!g_board_pairing.ended_in_last_service()" in chats,
            "no chat may open in the pass that ended a pairing attempt (I-418)")


def test_waiting_pairing_leaves_room_for_group_texts():
    """I-463: a pairing nobody answers, or one that waits for a person, does not silence the groups."""
    app = (TARGET / "main/app_main.cpp").read_text(encoding="utf-8")
    group = app[app.index("const bool group_may_send ="):]
    group = group[:group.index(";")]
    require("(!g_board_pairing.active() || g_board_pairing.leaves_room(elapsed_ms))" in group and
            "pairing_size == 0" in group and "!g_pairing_frame_queued" in group,
            "group frames go during a pairing only while its exchange stands still (I-463)")
    pairing = (TARGET / "main/board_pairing_runtime.hpp").read_text(encoding="utf-8")
    require("phase_ == Phase::running && !lingering_ && coordinator_ && coordinator_->leaves_room(now_ms)" in pairing,
            "the coordinator decides when a pairing leaves room (I-463)")


def test_join_pace_in_the_main_loop():
    """I-550: join frames go in their own pass, group work waits only for a join's exchange."""
    app = (TARGET / "main/app_main.cpp").read_text(encoding="utf-8")
    join = app[app.index("if (g_group_join.next(join_frame)) {"):app.index("const bool group_may_send =")]
    require(join.index("g_group_join.sent(accepted);") < join.index("g_lora.launch_queued(") <
            join.index("g_group_join.unsent();") < join.index("g_group_join.launched();"),
            "a join frame launches in its own pass and a dropped one is offered again (I-550)")
    group = app[app.index("const bool group_may_send ="):]
    require("!g_group_join.holds_group_messages(elapsed_ms) && !g_join_frame_queued" in group[:group.index(";")],
            "group messages wait for a join, not for its answers to repeats (I-550)")
    require("if (g_group_join.exchanging(elapsed_ms)) g_group_messages.skip_pass(elapsed_ms);" in group,
            "slow group work waits while join frames come and go (I-550)")
    runtime = (TARGET / "main/board_group_join_runtime.cpp").read_text(encoding="utf-8")
    after = runtime[runtime.index("if (finished && linger_until_ == 0 &&"):]
    require(after.index("!pace_.last_receipt_first(conversation.owes_last_receipt(), now_ms)") <
            after.index("activate_pair(parts, transmit, receive);") < after.index("add_member(*group, parts);"),
            "the last receipt goes out before the slow work after a join (I-550)")
    # Chats, people nearby, groups nearby and beacons still wait for the whole join.
    require(app.count("!g_group_join.active() && !g_join_frame_queued") == 4,
            "every other sender still waits for the whole join (I-550)")


def test_loop_sections_timed():
    """I-418 (bench 2026-12-18): each part of a main-loop pass is timed and logged with long passes."""
    app = (TARGET / "main/app_main.cpp").read_text(encoding="utf-8")
    loop = app[app.index("    while (true) {"):]
    parts = ("phone", "radio", "pairing", "join", "group", "chat", "nearby", "gnss", "display", "rest")
    marks = [loop.index(f"sections.mark(LoopSections::{part});") for part in parts]
    require(marks == sorted(marks), "the loop sections must be marked in pass order (I-418)")
    require("loop_sections_ms phone=%lu" in app and "if (loop_pass_max_us >= 200000)" in app,
            "long passes must log their sections (I-418)")
    require("group_steps_ms introduced=%lu messenger=%lu" in app and
            "if (sections.most[LoopSections::group] >= 200000)" in app,
            "a long group part must log its steps (I-418)")
    group = (TARGET / "main/board_group_messages_runtime.cpp").read_text(encoding="utf-8")
    for step in ("introduced", "messenger", "local", "pairs", "owns", "views", "rosters", "positions", "links"):
        require(f"Timed timed(*this, Step::{step});" in group, f"the group step {step} must be timed (I-418)")


def test_group_leave_and_command_log():
    """D-337 (I-425): a member's Leave reaches the messenger, the admin removes it, and group commands are logged."""
    runtime = (TARGET / "main/companion_group_runtime.cpp").read_text(encoding="utf-8")
    require("class LoggedGroupBackend" in runtime and "\"op=%u status=%u group=%08lx\"" in runtime and
            "case Op::leave_group:" in runtime, "group commands that change groups must be logged (D-337)")
    require("bool request_leave(std::uint64_t group) noexcept override" in runtime,
            "the group platform must pass a Leave to the messenger (D-337)")
    messages = (TARGET / "main/board_group_messages_runtime.cpp").read_text(encoding="utf-8")
    require("register_leave_handler(" in messages and "messaging_remove_member(group, member)" in messages,
            "the group messages runtime must take Leaves and remove a leaving member (D-337)")
    identity = (TARGET / "main/heltec_group_roster_identity.cpp").read_text(encoding="utf-8")
    require("group_member_wire::leave_signing_input(bytes, size)" in identity,
            "the board identity signs a leave body only in its exact shape (D-337)")
    wipe = runtime[runtime.index("bool wipe_group_pair_keys(std::uint64_t group) noexcept override"):]
    wipe = wipe[:wipe.index("    }\n\n")]
    require("load_leave(leave) && leave.group == group" in wipe and "leave.keys_held = true;" in wipe,
            "a Stop Trust keeps the pair keys a waiting leave goes over (D-340)")
    require("kGroupLeaveNvsNamespace" in (TARGET / "main/heltec_v4_factory_reset_storage.cpp").read_text(encoding="utf-8"),
            "factory reset erases the kept group leave (D-337)")
    require("kGroupEndedNvsNamespace" in (TARGET / "main/heltec_v4_factory_reset_storage.cpp").read_text(encoding="utf-8"),
            "factory reset erases the ended groups' progress (I-499)")
    join = (TARGET / "main/board_group_join_runtime.cpp").read_text(encoding="utf-8")
    require("group_join_completed(d.group)" in join and "register_join_completed_handler(" in messages and
            "void group_leave_dropped(std::uint64_t group)" in runtime,
            "a completed QR join ends a kept leave of that group, keeping the keys (#549 review)")


def test_join_review_without_a_display():
    """I-552: only a board without a display takes the review port that shows nothing, and only the QR join uses it."""
    join = (TARGET / "main/board_group_join_runtime.cpp").read_text(encoding="utf-8")
    require("if constexpr (!board_has_display(kBuiltBoard)) return &no_display.emplace(owner.now_);\n"
            "        else return &device.emplace(input);" in join,
            "a board with a display keeps its display's review port (I-552)")
    require(join.index("parts.desk->poll();") < join.index("parts.log_review_wait();") and
            'ESP_LOGW(kTag, "review not ready for %u ms' in join,
            "a join that waits for its review says so in the log (I-552)")
    users = [path.name for path in sorted((TARGET / "main").glob("*.[ch]pp"))
             if "NoDisplayReviewPort" in path.read_text(encoding="utf-8")]
    require(users == ["board_group_join_runtime.cpp"], "no other review may pass without a display (I-552)")


def test_qr_join_keys_staged_before_commit():
    """#546 review (I-427, D-338): a QR join's pair keys are staged before the prepared receipt and put in place only from the committed receipt, at start too."""
    join = (TARGET / "main/board_group_join_runtime.cpp").read_text(encoding="utf-8")
    require("bool stage_pair_keys(" in join and "keys->stage(d.group, entry)" in join,
            "the join must stage its pair keys before the prepared receipt (#546)")
    require("keys->promote(kept->decision.transaction)" in join and "keys->replace(" not in join,
            "the committed receipt must promote only the staged keys (#546)")
    require("reconcile_staged_keys(parts);" in join and "keys->promote(transaction)" in join and
            "keys->drop_staged()" in join, "kept commits must promote staged keys at start (#546)")
    storage = (TARGET / "main/pairing_nvs_storage.cpp").read_text(encoding="utf-8")
    require("QrPairKeys::kStageKey" in storage, "the pair key stage record must be admitted (#546)")
    require("return {companion::kProtocolStep, kBoardOldestPartnerStep, kBoardDeviceFeatures};" in join and
            "Step::update_this_device" in join and "Step::update_other_device" in join,
            "QR join admissions carry this board's step and features; an out-of-window end names the board (D-353)")
    gatt = (TARGET / "main/companion_nimble_gatt.cpp").read_text(encoding="utf-8")
    nimble = (TARGET / "main/companion_nimble_runtime.cpp").read_text(encoding="utf-8")
    require("kBoardOldestAppStep);  // D-353, I-441" in gatt and "kBoardOldestAppStep}};" in nimble,
            "the Protocol Info and the compatibility gate must use the same oldest app step (I-441)")
    runtime = (TARGET / "main/companion_group_runtime.cpp").read_text(encoding="utf-8")
    require("group_qr_join_running(running_group_);" in join and "group_qr_join_running(0);" in join and
            "bool qr_join_running(std::uint64_t group) noexcept override" in runtime,
            "a running admin join must block a new Invite for its group (#579 review)")
    stage = join[join.index("bool stage_pair_keys("):join.index("keys->stage(d.group, entry)")]
    require("!keys->can_take(d.group, peer)" in stage and
            "reclaim_pair_key_places(*keys, d.group, owner.fresh_groups_.data()" in stage and
            "messaging_held_groups(held, held_count)" in join and "group_leave_kept(room.leave_group, version)" in join and
            "persistence::free_pair_key_room(keys, room, dropped)" in join,
            "a join with no room must first free pair-key places of groups no longer held (I-424)")
    require("free_removed_member_place(*keys, d);" in stage and
            "group->qr_join_roster(d, join_current)" in join and
            "kept->state.roster_version == d.roster_version" in join and
            "persistence::free_pair_place(keys, room, dropped)" in join,
            "a join with no room in its own group must free a removed member's place, never a present one's (I-562)")
    activate = join[join.index("void BoardGroupJoinRuntime::activate_pair("):join.index("void BoardGroupJoinRuntime::note_fresh_group(")]
    reconcile = join[join.index("void BoardGroupJoinRuntime::reconcile_staged_keys("):]
    require("note_fresh_group(d.group)" in activate and "note_fresh_group(group)" in reconcile,
            "a group joined since start keeps its pair keys until its roster comes (#568 review)")


def test_pairing_queued_launch_behavior():
    app = SOURCE.read_text(encoding="utf-8")
    grant = app[app.index("bool lora_transmit_permitted("):app.index("\n}\n", app.index("bool lora_transmit_permitted(")) + 2]
    require(grant.index("link_test::transmit_allowed(") < grant.index("queued_launch_allowed(") and
            "if (!g_pairing_frame_queued) return true;" in grant and
            "esp_timer_get_time() / 1000" in grant,
            "every queued pairing launch must retain region permission and sample a fresh clock")
    require(app.count("bool g_pairing_frame_queued = false;") == 1 and
            "if (accepted) g_pairing_frame_queued = true;" in app and
            "if (pairing_dropped) g_board_pairing.unsent();" in app,
            "the app task must tag exact queue ownership and refund only a prelaunch drop")
    pairing = (TARGET / "main/board_pairing_runtime.cpp").read_text(encoding="utf-8")
    start = pairing.index("bool BoardPairingRuntime::queued_launch_allowed(")
    guard = pairing[start:pairing.index("\n}\n", start) + 2]
    require("busy_ || !active() || !coordinator_" in guard and
            "current().phase != companion::DeviceNamePhase::connected" in guard and
            guard.index("current().phase") < guard.index("esp_timer_get_time() / 1000") and
            "fresh_ms < now_ms || fresh_ms < last_ms_" in guard and
            "fresh_ms >= linger_until_ms_" in guard and
            "coordinator_->queued_launch_allowed(fresh_ms)" in guard,
            "runtime must validate the original request and use a post-authority clock sample")
    # Exercise the actual app callback and real transport/coordinator; SDK/chip
    # and session I/O remain simulated. Keep each run's complete command log.
    import importlib.util
    import time
    spec = importlib.util.spec_from_file_location(
        "heltec_v4_pairing_launch_tests", ROOT / "tests/host/heltec_v4_pairing_launch_tests.py")
    require(spec is not None and spec.loader is not None, "launch regression loader missing")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    result = module.run(ROOT / "build" / "i073-bench-admission-launch" / str(time.time_ns()))
    require(result["result"] == "PASS", f"actual queued-launch path failed: {result['output_root']}")


def test_f5_messaging_runtime_surface() -> None:
    app = without_groups_nearby(SOURCE.read_text(encoding="utf-8"))
    owner = (TARGET / "main/board_messaging_runtime.cpp").read_text(encoding="utf-8")
    storage = (TARGET / "main/pairing_nvs_storage.hpp").read_text(encoding="utf-8")
    gate = app[app.index("bool lora_transmit_permitted("):app.index("#endif", app.index("bool lora_transmit_permitted("))]
    require("g_board_messaging.queued_launch_allowed(" in gate and "esp_timer_get_time()" in gate and
            "g_board_pairing.queued_launch_allowed(" in gate,
            "F5 and pairing must retain exact-copy fresh-time launch checks")
    loop = app[app.index("if (g_lora.running() || lora_ran_before_pause) {"):]
    require(loop.index("g_lora.receive(") < loop.index("g_board_messaging.service(") < loop.index("g_lora.launch_queued("),
            "RX must be processed before service and queued launch")
    require("!g_board_messaging.owns_radio()" in loop,
            "a retained F5 owner must exclude unauthenticated beacon fallback")
    require("rekey_->frame_eligible(queued_frame_)" in owner and "packets_->frame_eligible(" in owner and
            "fresh<=queued_latest_ms_" in owner and "phase_completed_ms_+kRetryMs" in owner,
            "each queued class needs phase/deadline authority after CAD and actual phase quiet spacing")
    require("self.trust_view_->read(scope)" in owner and "Rekey::Trust{&read_trust,this,&seed_allowed,&trust_guard}" in owner,
            "raw local R2 commit cannot bypass D-112 peer-confirmed trust")
    # I-321: at boot and for its first seed the board pair counts only its own
    # F5 history; chats' packet records (F9) share the inventory under their
    # own owners. The global footprint counted them and muted every board
    # that ever had a chat.
    require("storage_->board_pair_history_absent()" in owner and
            "board_pair_seed_allowed(self.rekey_->packet_owner())" in owner and
            "f5_packet_footprint_absent" not in owner,
            "the board pair's boot and seed checks must be owner-scoped (I-321)")
    require("const PacketClaim claim_" in storage and "claim_packets(" in storage,
            "successor packet borrowers require immutable allocation views")
    start_packets = owner[owner.index("bool BoardMessagingRuntime::start_packets("):
                          owner.index("void BoardMessagingRuntime::on_receive(")]
    require(start_packets.index("retire_packet_queue()") < start_packets.index("packets_.reset()") <
            start_packets.index("release_retired_leases()") < start_packets.index("claim_packets(") <
            start_packets.index("packets_.emplace("),
            "the active queue and retired borrowers must drain before reclaim")
    require(start_packets.index("claim_packets(") < start_packets.index("base_permitted(claimed_at)") <
            start_packets.index("packets_->start(") < start_packets.index("base_permitted(ready_at)") <
            start_packets.index("phase_=Phase::exchanging"),
            "persistent reclaim and packet initialization must finish inside the live arm")
    retire = owner[owner.index("void BoardMessagingRuntime::fail()"):]
    require(retire.index("radio_.discard_queued()") < retire.index("packets_.reset()") < retire.index("rekey_->close()"),
            "retirement cancels queued work before closing packet and key owners")



def test_companion_gatt_layout_migration() -> None:
    """Pin the shipped Companion attribute profile and its change signal."""
    import re

    gatt = (TARGET / "main/companion_nimble_gatt.cpp").read_text(encoding="utf-8")
    runtime = (TARGET / "main/companion_nimble_runtime.cpp").read_text(encoding="utf-8")
    defaults = (TARGET / "sdkconfig.defaults").read_text(encoding="utf-8")

    for name, le_bytes in (
        ("kServiceUuidBytes", "d0 b7 43 1f 4f 0c 10 a2 a3 4e 6b 7c 00 2a 0f 5e"),
        ("kProtocolInfoUuidBytes", "d0 b7 43 1f 4f 0c 10 a2 a3 4e 6b 7c 01 2a 0f 5e"),
        ("kCommandUuidBytes", "d0 b7 43 1f 4f 0c 10 a2 a3 4e 6b 7c 02 2a 0f 5e"),
        ("kStreamUuidBytes", "d0 b7 43 1f 4f 0c 10 a2 a3 4e 6b 7c 03 2a 0f 5e"),
        ("kPublicLinkInfoUuidBytes", "d0 b7 43 1f 4f 0c 10 a2 a3 4e 6b 7c 04 2a 0f 5e"),
        ("kPairingResultFeatureUuid", "84 aa 60 74 52 8a 8b 86 d3 4c b7 1d 1d dc 53 8d"),
    ):
        definition = re.search(rf"\b{name}\s*(?:\{{([^}}]*)\}}|=\s*BLE_UUID128_INIT\(([^)]*)\))", gatt)
        require(definition is not None, f"{name} UUID definition missing")
        actual = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]+)", definition[1] or definition[2]))
        require(actual == bytes.fromhex(le_bytes), f"shipped {name} changed")
        if name.endswith("Bytes"):
            wire_name = name.removesuffix("Bytes")
            wire = re.search(rf"\b{wire_name}\s*=\s*BLE_UUID128_INIT\(([^)]*)\)", gatt)
            require(wire is not None and
                    bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]+)", wire[1])) == actual,
                    f"registered {wire_name} differs from its pinned UUID bytes")

    table = gatt[gatt.index("const ble_gatt_chr_def kCharacteristics[]"):gatt.index("const ble_gatt_svc_def kServices[]")]
    require(re.findall(r"\{&(\w+Uuid)\.u", table) == [
        "kProtocolInfoUuid", "kCommandUuid", "kStreamUuid", "kPublicLinkInfoUuid",
    ], "shipped Companion characteristic order changed")
    flags = {
        "kProtocolInfoFlags": ["READ", "READ_ENC", "READ_AUTHEN", "READ_AUTHOR"],
        "kCommandFlags": ["WRITE", "WRITE_ENC", "WRITE_AUTHEN", "WRITE_AUTHOR"],
        "kStreamFlags": ["INDICATE", "NOTIFY_INDICATE_ENC", "NOTIFY_INDICATE_AUTHEN", "NOTIFY_INDICATE_AUTHOR"],
        "kPublicLinkInfoFlags": ["READ"],
    }
    for name, expected in flags.items():
        declaration = re.search(rf"\b{name}\s*=([^;]+);", gatt)
        require(declaration is not None and re.findall(r"BLE_GATT_CHR_F_(\w+)", declaration[1]) == expected,
                f"shipped {name} changed")
    require("kPairingResultDescriptors" in table and
            "{&kPairingResultFeatureUuid.u, BLE_ATT_F_READ, 0," in gatt,
            "shipped capability descriptor changed")
    require(runtime.index("ble_svc_gap_init();") < runtime.index("ble_svc_gatt_init();") <
            runtime.index("register_companion_nimble_gatt_service(g_callback_adapter)"),
            "GAP, GATT and Companion registration order changed")
    require("CONFIG_BT_NIMBLE_GATT_CACHING=y" not in defaults, "Database Hash would shift Companion handles")
    require("ble_svc_gatt_changed(" in runtime, "bonded peers with the shipped legacy handle map never receive Service Changed")
    require("companion_gatt_layout::matches_current(" in gatt,
            "registered SDK handles must match the reviewed layout before use")


def test_f7_link_test_text_surface() -> None:
    build = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = (TARGET / "main/CMakeLists.txt").read_text(encoding="utf-8")
    owner = (TARGET / "main/board_messaging_runtime.cpp").read_text(encoding="utf-8")
    require(bool(re.search(r'option\(OPENTRAIL_LORA_F7_TEXT_TEST "[^"]+" OFF\)', build)),
            "typed text needs an explicit development build opt-in")
    require("if(OPENTRAIL_LORA_F7_TEXT_TEST AND NOT OPENTRAIL_LORA_LINK_TEST)" in build and
            'message(FATAL_ERROR "The F7 text test requires the LoRa link test")' in build,
            "typed text must refuse configuration outside the LoRa Link Test")
    require("OPENTRAIL_LORA_F7_TEXT_TEST=$<BOOL:${OPENTRAIL_LORA_F7_TEXT_TEST}>" in component,
            "the opt-in must reach the compiled target")
    require("kTextTest ? &text_arm_ : nullptr" in owner,
            "only the text variant may select the typed session")
    require("packets_->send_text(" in owner and "packets_->send_status(" in owner and
            '"MeshTrail text test."' in owner,
            "the test must send a fixed MeshTrail sample through the existing packet session")
    require("packets_->received_text()" in owner and "std::memcmp(text.data, kTestText" in owner and
            'ESP_LOGI(kTag, "peer text authenticated: %s", kTestText)' in owner and
            '"peer text fixture mismatch bytes=%u"' in owner,
            "USB logs must distinguish the checked sample from other peer content")


def test_f7_phone_text_surface() -> None:
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = (TARGET / "main/CMakeLists.txt").read_text(encoding="utf-8")
    app = SOURCE.read_text(encoding="utf-8")
    runtime = (TARGET / "main/board_messaging_runtime.cpp").read_text(encoding="utf-8")
    require(bool(re.search(r'option\(OPENTRAIL_LORA_F7_PHONE_TEST "[^"]+" OFF\)', cmake)),
            "phone text must be an explicit bench opt-in")
    require("NOT OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_LORA_F7_TEXT_TEST" in cmake and
            "OPENTRAIL_LORA_LINK_TEST AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL" in cmake,
            "phone text needs Link Test, excludes the fixed text fixture and excludes releases")
    require("OPENTRAIL_LORA_F7_PHONE_TEST=$<BOOL:${OPENTRAIL_LORA_F7_PHONE_TEST}>" in component and
            "install_companion_phone_text_backend(g_phone_text)" in app,
            "only the compiled phone-test app installs the protected backend")
    require("kPhoneTrial = kPhoneText || kPhoneStatus" in runtime and
            "!kPhoneTrial && !payload_sent" in runtime and "if constexpr (kFixedTextTest)" in runtime,
            "the phone test sends only app-submitted payloads and omits the fixture text log")


def test_f5_exchange_fits_status_session_cap() -> None:
    """Bench session 1 rerun (2026-11-30): a 120 s boot arm (D-212) passed to
    F5StatusSession::start, which accepts at most 60 s, so every exchange failed
    right after the session committed ("exchange unavailable phase=2")."""
    runtime = (TARGET / "main/board_messaging_runtime.cpp").read_text(encoding="utf-8")
    session = (ROOT / "firmware/components/companion/include/opentrail/f5_status_session.hpp").read_text(encoding="utf-8")
    cap = re.search(r"deadline - now > (\d+)", session)
    arm = re.search(r"constexpr std::uint64_t kArmMs=(\d+)", runtime)
    exchange = re.search(r"constexpr std::uint64_t kExchangeMaxMs=(\d+);", runtime)
    require(cap is not None and arm is not None and exchange is not None,
            "the status-session cap, boot arm and exchange limit must stay explicit")
    require(int(exchange.group(1)) <= int(cap.group(1)),
            "the exchange window must fit the F5 status session's own limit")
    clamp = "deadline_ms_ = std::min(deadline_ms_, claimed_at + kExchangeMaxMs);"
    start = "if (!packets_->start(claimed_at, deadline_ms_)) return false;"
    require(clamp in runtime and start in runtime and runtime.index(clamp) < runtime.index(start),
            "the deadline is clamped to the exchange limit before the status session starts")
    require(int(arm.group(1)) <= int(cap.group(1)) or clamp in runtime,
            "a boot arm longer than the status-session cap needs the clamp")


def test_f5_start_offer_repeats_while_attempt_open() -> None:
    """Bench session 1 rerun (2026-11-30, I-140): each board sent its START only
    twice right after boot, so a peer that was off, or transmitting at the same
    moment, never heard it and no session formed. A START now repeats, bounded,
    with a random spread, while the rekey attempt keeps it eligible."""
    runtime = (TARGET / "main/board_messaging_runtime.cpp").read_text(encoding="utf-8")
    rekey = (ROOT / "firmware/components/security_evaluation/include/opentrail/f5_rekey_session.hpp").read_text(encoding="utf-8")
    limits = re.search(r"constexpr unsigned kQuickOffers=(\d+), kMaxStartOffers=(\d+);", runtime)
    spacing = re.search(r"constexpr std::uint64_t kReofferMs=(\d+), kReofferSpreadMs=(\d+);", runtime)
    attempt = re.search(r"static constexpr std::uint64_t kAttemptMs=(\d+);", rekey)
    require(limits is not None and spacing is not None and attempt is not None,
            "the offer limits, spacing and rekey attempt length must stay explicit")
    quick, most = int(limits.group(1)), int(limits.group(2))
    every, spread = int(spacing.group(1)), int(spacing.group(2))
    require(quick == 2 and most > quick, "a START repeats beyond the first two sends")
    require(spread > 0 and every >= 2000, "repeats are spaced and spread so colliding boards drift apart")
    require((most - quick) * every <= int(attempt.group(1)),
            "the repeats stay bounded within one rekey attempt")
    require("const bool start_offer=pending_.size>5 && pending_.bytes[5]==1;" in runtime and
            "const unsigned offer_limit=start_offer?kMaxStartOffers:kQuickOffers;" in runtime and
            "accepted_offers_<offer_limit" in runtime and "accepted_offers_<2" not in runtime,
            "only START frames repeat; later handshake frames keep two sends")
    require("send({pending_.bytes.data(),pending_.size},fresh,false,true)" in runtime and
            "!rekey_->frame_eligible(copy)" in runtime,
            "every repeat still passes the rekey owner's exact-frame eligibility check")
    require("random_.fill(bytes.data(),bytes.size())" in runtime,
            "the spread comes from the board's secure random source")


def test_f6_phone_status_surface() -> None:
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = (TARGET / "main/CMakeLists.txt").read_text(encoding="utf-8")
    app = SOURCE.read_text(encoding="utf-8")
    runtime = (TARGET / "main/board_messaging_runtime.cpp").read_text(encoding="utf-8")
    require(bool(re.search(r'option\(OPENTRAIL_LORA_F6_PHONE_TEST "[^"]+" OFF\)', cmake)),
            "phone quick statuses must be a bench opt-in")
    production_switches = re.search(r"foreach\(bench_switch IN ITEMS([^)]*)\)", cmake)
    require(production_switches is not None and
            "OPENTRAIL_LORA_F6_PHONE_TEST" in production_switches[1].split(),
            "the production build guard must report the enabled F6 bench switch")
    require("NOT OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_LORA_F7_TEXT_TEST OR OPENTRAIL_LORA_F7_PHONE_TEST" in cmake and
            "OPENTRAIL_LORA_LINK_TEST AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL" in cmake,
            "phone quick statuses need Link Test and exclude F7 modes and releases")
    require("OPENTRAIL_LORA_F6_PHONE_TEST=$<BOOL:${OPENTRAIL_LORA_F6_PHONE_TEST}>" in component and
            "#if OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST" in app and
            "install_companion_phone_text_backend(g_phone_text)" in app,
            "the status trial must use the same protected backend registration as F7")
    require("kPhoneStatus ? &status_arm_ : nullptr" in runtime and
            "packets_->send_status(id, static_cast<protocol::QuickStatusKind>(status), admitted_at)" in runtime and
            "phone status acknowledged (authenticated ACK)" in runtime,
            "phone quick statuses must enter the bounded F5 packet session and report its correlated ACK")


def test_f12_cut_hold_surface() -> None:
    # F12 B12: the power-cut hold is a Link Test bench opt-in, refused by a V1
    # production build, and compiles to nothing in every other image.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = (TARGET / "main/CMakeLists.txt").read_text(encoding="utf-8")
    app = SOURCE.read_text(encoding="utf-8")
    hold = (TARGET / "main/f12_cut_hold.hpp").read_text(encoding="utf-8")
    hook = (ROOT / "firmware/components/persistence/include/opentrail/f12_cut_point.hpp").read_text(encoding="utf-8")
    require(bool(re.search(r'option\(OPENTRAIL_F12_CUT_TEST "[^"]+" OFF\)', cmake)),
            "the F12 power-cut hold must be a default-off bench opt-in")
    production_switches = re.search(r"foreach\(bench_switch IN ITEMS([^)]*)\)", cmake)
    require(production_switches is not None and "OPENTRAIL_F12_CUT_TEST" in production_switches[1].split(),
            "a V1 production build must refuse the F12 power-cut hold")
    require("if(OPENTRAIL_F12_CUT_TEST AND NOT OPENTRAIL_LORA_LINK_TEST)" in cmake,
            "the F12 power-cut hold must require Link Test")
    require("OPENTRAIL_F12_CUT_TEST=$<AND:$<BOOL:${OPENTRAIL_LORA_LINK_TEST}>,$<BOOL:${OPENTRAIL_F12_CUT_TEST}>>"
            in component, "the F12 define must be off unless Link Test is on")
    require(bool(re.search(r'option\(OPENTRAIL_F12_CUT_INTRODUCED_ONLY "[^"]+" OFF\)', cmake)) and
            "if(OPENTRAIL_F12_CUT_INTRODUCED_ONLY AND NOT OPENTRAIL_F12_CUT_TEST)" in cmake,
            "holding on introduced pairs only must be a default-off choice of the F12 cut image")
    require('set(OPENTRAIL_F12_CUT_HOLD_MS "8000" CACHE STRING' in cmake and
            "OPENTRAIL_F12_CUT_HOLD_MS LESS 500 OR OPENTRAIL_F12_CUT_HOLD_MS GREATER 60000" in cmake and
            "OPENTRAIL_F12_CUT_HOLD_MS=${OPENTRAIL_F12_CUT_HOLD_MS}U" in component and
            "kF12CutHoldMs = OPENTRAIL_F12_CUT_HOLD_MS;" in hold,
            "the F12 hold must last 8 s unless the build sets another bounded time")
    require("opentrail::target::heltec_v4_bench::install_f12_cut_hold();" in app and
            "OPENTRAIL_F12_CUT_TEST" not in app,
            "app_main registers the hold only through the Link Test block")
    require("inline void install_f12_cut_hold() {}" in hold and
            "inline void f12_cut_point(PersistentStorage&, StorageDomain, CutPath, unsigned, std::size_t,"
            in hook, "without the opt-in the hold and the hook are empty inline functions")


def test_radio_hal_spi_never_allocates_per_transfer() -> None:
    """I-347: the product radio HAL copies every SPI transfer through one DMA block made once."""
    hal_dir = TARGET / "main" / "radio_hal"
    implementation = (hal_dir / "heltec_v4_radio_hal.cpp").read_text(encoding="utf-8")
    declaration = (hal_dir / "heltec_v4_radio_hal.hpp").read_text(encoding="utf-8")
    code = re.sub(r"//[^\n]*", "", implementation)

    def body(signature: str) -> str:
        start = code.index(signature)
        brace = code.index("{", start)
        depth = 0
        for index in range(brace, len(code)):
            depth += {"{": 1, "}": -1}.get(code[index], 0)
            if depth == 0:
                return code[brace + 1:index]
        raise AssertionError(f"unterminated function: {signature}")

    begin = body("void HeltecV4RadioHal::spiBegin()")
    transfer = body("void HeltecV4RadioHal::spiTransfer(")
    require(code.count("heap_caps_aligned_alloc(") == 1 and "heap_caps_aligned_alloc(" in begin and
            "MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL" in begin and "if (dma_ == nullptr)" in begin,
            "the DMA bounce block must be made once, in spiBegin, from internal DMA memory")
    require("alloc" not in transfer and "free(" not in transfer and "new " not in transfer,
            "an SPI transfer must not allocate")
    require("radio_hal::spi_bounce_transfer(" in transfer and "transaction.tx_buffer = tx_dma;" in transfer and
            "transaction.rx_buffer = rx_dma;" in transfer,
            "the SPI bus must only see the fixed bounce buffers")
    require("ESP_ERROR_CHECK" not in transfer and "== ESP_OK" in transfer and "++spi_failures_;" in transfer,
            "a failed transfer is counted and returned to RadioLib, never aborts")
    require("heap_caps_free" not in code and "free(dma_" not in code,
            "the bounce block lives for the life of the board")
    require("class HeltecV4RadioHal final : public RadioLibHal" in declaration and
            "Esp32RadioLibHal pins_;" in declaration and "uint32_t spi_failures() const" in declaration,
            "pins and timing stay with the shared HAL; the failure count is readable")
    lora = (TARGET / "main" / "heltec_v4_lora.hpp").read_text(encoding="utf-8")
    require('#include "heltec_v4_radio_hal.hpp"' in lora and "HeltecV4RadioHal hal_{radio_pins(kBuiltBoard).sck, radio_pins(kBuiltBoard).miso," in lora and
            # D-396: the pins come from the board kind (Heltec 9, 11, 10; G3 42, 41, 40).
            "kHeltecRadioPins{9, 11, 10, 8, 14, 12, 13}" in
            (TARGET / "main" / "board_kind.hpp").read_text(encoding="utf-8") and
            "Esp32RadioLibHal hal_" not in lora,
            "the product LoRa driver must use the product HAL")
    application = SOURCE.read_text(encoding="utf-8")
    require("heap internal_free=%u dma_free=%u dma_largest=%u internal_minimum=%u" in application and
            "spi_failed=%lu" in application,
            "the heartbeat must log internal and DMA heap and SPI failures (I-347)")


def test_groups_nearby_switch() -> None:
    # OT-0658: groups nearby is not in V1. Off by default, refused in a V1
    # production build, and every use in the target is behind the switch.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = MAIN_CMAKE.read_text(encoding="utf-8")
    require(bool(re.search(r'option\(OPENTRAIL_GROUPS_NEARBY "[^"]+" OFF\)', cmake)),
            "groups nearby must be a default-off build switch")
    require("if(OPENTRAIL_GROUPS_NEARBY AND NOT OPENTRAIL_RADIO_RUNTIME)" in cmake and
            "OPENTRAIL_GROUPS_NEARBY=$<BOOL:${OPENTRAIL_GROUPS_NEARBY}>" in component,
            "groups nearby needs the radio runtime and one define for the whole target")
    guard = re.compile(r"#\s*(if|ifdef|ifndef|else|elif|endif)\b(.*)")
    for name in ("app_main.cpp", "board_group_join_runtime.cpp", "companion_group_runtime.cpp",
                 "companion_nimble_gatt.cpp", "board_device_features.hpp", "gateway_link_runtime.cpp"):
        stack: list[bool] = []
        for line in (TARGET / "main" / name).read_text(encoding="utf-8").splitlines():
            directive = guard.match(line.strip())
            if directive is None:
                require(any(stack) or line.strip().startswith("//") or
                        re.search(r"board_group_nearby_runtime|group_nearby_|companion_group_nearby", line) is None,
                        f"{name}: groups nearby code outside its switch: {line.strip()}")
            elif directive[1] in {"if", "ifdef", "ifndef"}:
                stack.append(directive[1] == "if" and directive[2].strip() == "OPENTRAIL_GROUPS_NEARBY")
            elif directive[1] == "endif":
                stack.pop()
            else:
                stack[-1] = False
    direct = [(TARGET / "main" / name).read_text(encoding="utf-8")
              for name in ("board_direct_runtime.cpp", "board_direct_runtime.hpp")]
    require(all("direct_conversation_owner()" not in without_groups_nearby(text) for text in direct),
            "the direct chats' owner is handed out only to groups nearby")
    # An approval is one join: used up when the join ends, whatever its result,
    # on both boards; and no other approval while a roster N+1 is unsettled.
    join = (TARGET / "main/board_group_join_runtime.cpp").read_text(encoding="utf-8")
    ended = join[join.index("if ((linger_until_ != 0 && now_ms >= linger_until_) || idle_admin) {"):]
    ended = ended[:ended.index("parts.conversation.reset();")]
    require("phase != Phase::committed && conversation.side() == qr::Side::admin &&\n"
            "                route_of(conversation) == qr::Route::approved" in ended and
            ended.count("group->revoke_qr_join_invite(d)") == 2 and "group->join_ended(*last_opened_)" in ended and
            "parts_->recovery->pending()" in join,
            "an ended join uses up its approval")
    # D-400: only the server admin's removal is remembered, never a Leave.
    port = (TARGET.parents[1] / "components/gateway/src/gateway_group_port.cpp").read_text(encoding="utf-8")
    messages = (TARGET / "main/board_group_messages_runtime.cpp").read_text(encoding="utf-8")
    require("if (owner_.last_remove_step() == Step::removed) links_.removed_by_admin(group, member);" in port and
            "removed_by_admin" not in messages, "a member's own Leave is not a removal by the admin")
    # Factory reset erases the kept choice in every build, also one that no
    # longer has the feature.
    reset = (TARGET / "main/heltec_v4_factory_reset_storage.cpp").read_text(encoding="utf-8")
    storage = (TARGET / "main/group_nearby_storage.hpp").read_text(encoding="utf-8")
    require("kGroupNearbyNvsNamespace" in reset and "OPENTRAIL_GROUPS_NEARBY" not in reset and
            'kGroupNearbyNvsNamespace[] = "ot_grpnear_v1"' in storage and
            "ot_state" not in (TARGET / "main/board_group_nearby_runtime.cpp").read_text(encoding="utf-8"),
            "factory reset must erase the discoverable choice in every build")


def test_secure_gateway_link() -> None:
    # D-465: with a server certificate in the settings the link is TLS and
    # nothing else, and no log line holds the key, the certificate or Wi-Fi.
    link = (TARGET / "main/gateway_link_runtime.cpp").read_text(encoding="utf-8")
    logged = re.findall(r"ESP_LOG[EWID]\((?:[^;\"]|\"[^\"]*\")*;", link)
    require(len(logged) == link.count("ESP_LOG") and not any(
        secret in line for line in logged
        for secret in ("_KEY", "_CERT", "_WIFI_", "kCertificates", "hello", "ssid", "password")),
            "no log line may hold the key, the certificate or the Wi-Fi values")
    require(link.count("OPENTRAIL_GATEWAY_KEY") == 1 and "g_guard.key_for_hello(OPENTRAIL_GATEWAY_KEY)" in link and
            link.count("OPENTRAIL_GATEWAY_SERVER_CERT") == 1, "the key goes out only as the link's rules say")
    serve = link[link.index("void serve_server() {"):link.index("void link_task(void*) {")]
    require("#if OPENTRAIL_GATEWAY_SECURE\n    if (!check_server(socket)) return;\n"
            "    gw::LinkStream& link = *g_tls;\n"
            "    const bool certificate_checked = g_tls->certificate_checked();\n#else\n" in serve and
            serve.index("check_server") < serve.index("open_websocket(link)") <
            serve.index("g_guard.opened(certificate_checked);") < serve.index("run_link(link, socket);") and
            "gw::LinkGuard g_guard{kSecure};" in link and
            "constexpr bool kSecure = OPENTRAIL_GATEWAY_SECURE != 0;" in link,
            "with a certificate there is no way around the check")
    run = link[link.index("void run_link("):link.index("void serve_server() {")]
    require("if (!g_guard.may_talk()) return;" in run and "g_guard.takes_commands() && g_server_dev1.load()" in link and
            "const auto wait = g_guard.closed();" in link, "the link follows its rules")
    defaults = (TARGET / "sdkconfig.gateway.defaults").read_text(encoding="utf-8")
    require("CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y" in defaults and "TLS1_3" not in defaults,
            "the TLS buffers must stay out of the radio's internal RAM")


def test_server_direct_switch() -> None:
    # OT-0713: direct messages with a server are not in V1. Off by default,
    # refused in a V1 production build (test_v1_production_radio_runtime).
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = MAIN_CMAKE.read_text(encoding="utf-8")
    require(bool(re.search(r'option\(OPENTRAIL_SERVER_DIRECT "[^"]+" OFF\)', cmake)),
            "direct messages must be a default-off build switch")
    require("if(OPENTRAIL_SERVER_DIRECT AND NOT OPENTRAIL_RADIO_RUNTIME)" in cmake and
            "OPENTRAIL_SERVER_DIRECT=$<BOOL:${OPENTRAIL_SERVER_DIRECT}>" in component,
            "direct messages need the radio runtime and one define for the whole target")
    # OT-0719, OT-0722: the gateway offers them only after it checked the
    # server's certificate; only a bench image offers them on any other link.
    require(bool(re.search(r'option\(OPENTRAIL_SERVER_DIRECT_BENCH_LINK "[^"]+" OFF\)', cmake)) and
            "if(OPENTRAIL_SERVER_DIRECT_BENCH_LINK AND NOT (OPENTRAIL_GATEWAY AND OPENTRAIL_SERVER_DIRECT))" in cmake and
            "OPENTRAIL_SERVER_DIRECT_BENCH_LINK=$<BOOL:${OPENTRAIL_SERVER_DIRECT_BENCH_LINK}>" in component,
            "private texts over the plain link must be a default-off bench switch")
    link = (TARGET / "main/gateway_link_runtime.cpp").read_text(encoding="utf-8")
    require("constexpr bool kDirectOnAnyLink = OPENTRAIL_SERVER_DIRECT_BENCH_LINK != 0;" in link and
            link.count("kDirectOnAnyLink") == 3 and
            "g_direct_link.store((g_guard.secure() || kDirectOnAnyLink) && message.direct);" in link and
            "g_direct_link.load() ? g_commands->direct.due" in link and
            "const bool direct = g_guard.certificate_checked() || kDirectOnAnyLink;" in link,
            "nothing private may go over a link that does not offer it")
    groups = (TARGET / "main/companion_group_runtime.cpp").read_text(encoding="utf-8")
    require("g_gateway_forget_check(command.scope.group_id)" in groups and "register_gateway_forget_check(" in link,
            "the gateway's own phone must not clear a group whose private texts still go to the server")


def test_repeater_build() -> None:
    # MeshTrail Repeater: its own program with a short list of sources, a
    # development build whose device list never comes from the repository.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    component = MAIN_CMAKE.read_text(encoding="utf-8")
    listed = (TARGET / "main/repeater.cmake").read_text(encoding="utf-8")
    program = (TARGET / "main/repeater_main.cpp").read_text(encoding="utf-8")
    for switch in ("OPENTRAIL_REPEATER", "OPENTRAIL_RELAY", "OPENTRAIL_BENCH_RELAY_ONLY"):
        require(re.search(rf'option\({switch} "[^"]+" OFF\)', cmake) is not None, f"{switch} must be off by default")
    block = component.index("if(OPENTRAIL_REPEATER)\n    include(\"${CMAKE_CURRENT_LIST_DIR}/repeater.cmake\")\n    return()\nendif()")
    require(block < component.index("OPENTRAIL_LORA_SOURCES") and component.count("OPENTRAIL_REPEATER") == 1,
            "the repeater must take none of the ordinary board's sources")
    require(set(re.findall(r'"([^"\n]+\.(?:cpp|c))"', listed)) == {
        "repeater_main.cpp", "repeater_gps.cpp", "heltec_v4_factory_reset_input.cpp", "heltec_v4_lora.cpp", "${OPENTRAIL_RADIOLIB_HAL}/esp32_radiolib_hal.cpp",
        "radio_hal/heltec_v4_radio_hal.cpp", "heltec_board_check.cpp", "heltec_v4_secure_random.cpp",
        "heltec_v4_battery.cpp",
        "heltec_v4_oled.cpp", "heltec_startup_display.cpp", "heltec_oled_presentation.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/oled_presentation.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/compact_status_footer.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/time/src/oled_clock.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/relay_envelope.cpp",
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/repeater_relay.cpp"},
            "the repeater holds no Bluetooth, pairing, chat, group or storage code")
    require("nvs" not in program and "g_radio.send" not in program and "launch_queued" not in program and
            program.count("loop.pass(now)") == 1 and "profile=repeater" in program and '"REPEATER %.30s"' in program and
            program.index("self_check()") < program.index("g_radio.start()"),
            "the repeater sends only through its loop, says what it is, and checks itself first")
    # The screen, the button and the GPS never hold up the radio: one step each
    # per pass, none in a pass that took a frame, and nothing waits for them.
    gps = (TARGET / "main/repeater_gps.cpp").read_text(encoding="utf-8")
    main_loop = program[program.index("    for (;;) {\n        const auto now = now_ms();"):]
    require(main_loop.count("g_pump.step()") == 1 and "while" not in main_loop and main_loop.count("vTaskDelay(1);") == 1 and
            main_loop.count("vTaskDelay") == 1 and main_loop.index("if (!heard) {") < main_loop.index("gps.service(") <
            main_loop.index("g_pump.step()") and "uart_read_bytes(kUart, bytes, sizeof(bytes), 0)" in gps and
            "vTaskDelay" not in gps and "show_rows" not in program,
            "drawing and GPS must not hold up the repeater's radio")
    screen = (TARGET / "main/heltec_v4_oled.cpp").read_text(encoding="utf-8")
    light = screen[screen.index("bool HeltecV4Oled::light("):screen.index("bool HeltecV4Oled::render_pairing_pin(")]
    require("esp_lcd_panel_io_tx_param(io_, on ? kDisplayOn : kDisplayOff, nullptr, 0)" in light and
            "esp_lcd_panel_disp_on_off(" not in light.replace("// esp_lcd_panel_disp_on_off()", "") and
            screen.count("esp_lcd_panel_disp_on_off(panel_, ") == 2,
            "the repeater's display goes on and off without the driver's 100 ms sleep; ordinary boards keep it")
    # A stopped repeater says so on its screen, and no position is read or kept.
    require(program.count('stop("') == 3 and "while (g_pump.step()) {}" in program[:program.index("void log_counters")] and
            "pager.alert(true, now)" in main_loop and "NmeaSatelliteObserver" not in gps and "position(" not in gps + program,
            "the repeater shows when it stopped and never takes a position from GPS")
    # The relay-only bench switch: only in a Link Test image, checked twice.
    runtime = (TARGET / "main/board_direct_runtime.cpp").read_text(encoding="utf-8")
    require("#if OPENTRAIL_BENCH_RELAY_ONLY && (OPENTRAIL_V1_PRODUCTION || !OPENTRAIL_LORA_LINK_TEST)\n#error" in runtime and
            "if(OPENTRAIL_BENCH_RELAY_ONLY AND NOT (OPENTRAIL_RELAY AND OPENTRAIL_LORA_LINK_TEST))" in cmake and
            "#if OPENTRAIL_RELAY\n        radio->use_repeater(true);" in runtime,
            "a board uses a repeater, or ignores direct frames, only when its build says so")


def test_v1_production_radio_runtime() -> None:
    # A11 step 1 (D-372): OPENTRAIL_V1_PRODUCTION builds the radio, chats,
    # groups and pairing without Link Test; the #301 guard still refuses every
    # bench switch; only Link Test sends or hears the unauthenticated beacons.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    application = SOURCE.read_text(encoding="utf-8")
    require("MeshTrail V1 production is unavailable" not in cmake,
            "the V1 production build must no longer be refused as a whole")
    switches = re.search(r"foreach\(bench_switch IN ITEMS([^)]*)\)", cmake)
    require(switches is not None and set(switches[1].split()) == {
        "OPENTRAIL_CONNECTION_DIAGNOSTICS", "OPENTRAIL_CONFIRMATION_EVALUATION",
        "OPENTRAIL_LORA_LINK_TEST", "OPENTRAIL_LINK_TEST_QUIET",
        "OPENTRAIL_LORA_F7_TEXT_TEST", "OPENTRAIL_LORA_F7_PHONE_TEST",
        "OPENTRAIL_LORA_F6_PHONE_TEST", "OPENTRAIL_F12_CUT_TEST", "OPENTRAIL_GROUPS_NEARBY",
        "OPENTRAIL_SERVER_DIRECT", "OPENTRAIL_SERVER_DIRECT_BENCH_LINK", "OPENTRAIL_RELAY", "OPENTRAIL_BENCH_RELAY_ONLY"},
            "V1 production must refuse every bench switch")
    require('MeshTrail V1 production rejects enabled bench switches' in cmake,
            "the refusal must name the enabled bench switches")
    # D-374: and in the gateway build, a development build that refuses Link Test,
    # the evaluations, the USB update path, V1 production and a release generation.
    require("if(OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_V1_PRODUCTION OR OPENTRAIL_GATEWAY OR OPENTRAIL_REPEATER)\n"
            "    set(OPENTRAIL_RADIO_RUNTIME ON CACHE INTERNAL" in cmake,
            "the radio runtime is built in Link Test, gateway, repeater and V1 production builds only")
    gateway = re.search(r"foreach\(gateway_excluded IN ITEMS([^)]*)\)", cmake)
    require(gateway is not None and set(gateway[1].split()) == {
        "OPENTRAIL_V1_PRODUCTION", "OPENTRAIL_LORA_LINK_TEST", "OPENTRAIL_CONFIRMATION_EVALUATION",
        "OPENTRAIL_USB_UPDATE", "OPENTRAIL_CONNECTION_DIAGNOSTICS"} and
            "The gateway build is a development build only (release generation 0)" in cmake,
            "the gateway build must stay a development build apart from the other profiles")
    require("if(OPENTRAIL_V1_PRODUCTION AND OPENTRAIL_RELEASE_GENERATION STREQUAL \"0\")" in cmake,
            "a V1 production build must carry a release generation")
    require("OPENTRAIL_LORA_LINK_TEST AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL" in cmake,
            "Link Test stays a development build")
    require("if(OPENTRAIL_RADIO_RUNTIME)\n    idf_build_get_property(OPENTRAIL_RADIO_PYTHON" in cmake,
            "the bounded RadioLib units must be built whenever the radio is")
    require("if(OPENTRAIL_RADIO_RUNTIME AND" in cmake and "LESS 24576" in cmake,
            "the radio runtime keeps the 24576-byte main task stack (I-051)")
    require("OPENTRAIL_RADIO_RUNTIME=$<BOOL:${OPENTRAIL_RADIO_RUNTIME}>" in main_cmake and
            "OPENTRAIL_V1_PRODUCTION=$<BOOL:${OPENTRAIL_V1_PRODUCTION}>" in main_cmake,
            "the radio runtime and production flags must reach the sources")
    require(main_cmake.count("if(OPENTRAIL_RADIO_RUNTIME)") == 2 and
            "if(OPENTRAIL_LORA_LINK_TEST)" not in main_cmake,
            "sources and the RadioLib link follow the radio runtime, not Link Test")
    require("constexpr bool kLinkTestBeacons = OPENTRAIL_LORA_LINK_TEST && !OPENTRAIL_LINK_TEST_QUIET;" in application and
            application.count("kLinkTestBeacons") == 5 and
            "if (kLinkTestBeacons && link_test::decode(" in application,
            "bench beacons are sent and heard only in Link Test builds")
    require(re.search(r'option\(OPENTRAIL_LINK_TEST_QUIET "[^"]+" OFF\)', cmake) is not None and
            "if(OPENTRAIL_LINK_TEST_QUIET AND NOT OPENTRAIL_LORA_LINK_TEST)" in cmake and
            "OPENTRAIL_LINK_TEST_QUIET=$<BOOL:${OPENTRAIL_LINK_TEST_QUIET}>" in main_cmake,
            "the quiet image is a Link Test build and only when asked")
    frame_log = application.split("if (kLinkTestBeacons) {", 1)[1].split("link_test::Beacon incoming{};", 1)[0]
    require("g_lora.measure_noise(kMeasureRadio);" in application and
            "constexpr bool kMeasureRadio = kLinkTestBeacons || OPENTRAIL_BENCH_RELAY_ONLY;" in application and
            "kMeasureRadio && g_lora.read_chip_counts(chip)" in application and
            application.count("measure_noise(") == 1 and
            application.count("lora_link frame ") == 1 and "lora_link frame " in frame_log,
            "frame levels and idle noise are measured only in Link Test builds")
    # OT-0765: every radio build reads the radio during the loop's pause, and what
    # happened there is compared with the counts from before it.
    pause = application.split("sections.mark(LoopSections::rest);", 1)[1]
    require(pause.index("lora_before_pause = g_lora.counters();") <
            pause.index("lora_ran_before_pause = g_lora.running();") <
            pause.index("pause_reading_radio(") < pause.index("continue;") < pause.index("#endif") <
            pause.index("vTaskDelay(pdMS_TO_TICKS(100));") and
            "g_lora, pdMS_TO_TICKS(100), [] { vTaskDelay(1); }," in pause and
            "if (g_lora.running() || lora_ran_before_pause) {" in application and
            "const auto before = lora_before_pause;" in application,
            "the loop's pause must keep reading the radio")
    require("#if OPENTRAIL_LORA_LINK_TEST" not in application,
            "the application's radio blocks follow the radio runtime")


def test_v1_production_has_no_board_pair() -> None:
    # D-383 (2026-12-22): no "Pair two boards" in V1 production firmware. The
    # phone's request is answered as an unsupported action before any
    # admission, the retained-pair messaging runtime never starts, and chats
    # do not wait for it; bench builds keep both.
    main = TARGET / "main"
    policy = (main / "board_pair_policy.hpp").read_text(encoding="utf-8")
    runtime = (main / "companion_nimble_runtime.cpp").read_text(encoding="utf-8")
    application = SOURCE.read_text(encoding="utf-8")
    require("inline constexpr bool kBoardPairAvailable = OPENTRAIL_V1_PRODUCTION == 0;" in policy,
            "the board pair is available only outside V1 production")
    request = runtime.index("if (action.value.kind == CompanionActionKind::start_enrollment) {")
    gate = runtime.index("if constexpr (!kBoardPairAvailable) {", request)
    admit = runtime.index("admit_selected_enrollment_request(request_context,", request)
    require(gate < admit and "CompanionActionRejectReason::unsupported_action}" in runtime[gate:admit],
            "production refuses the board-pair request as unsupported before admission")
    require(application.count("kBoardPairAvailable") == 2 and
            "if (!opentrail::target::heltec_v4_bench::kBoardPairAvailable) {\n"
            "                } else if (g_board_messaging.phase() == Messaging::Phase::not_started) {"
            in application.replace("\r\n", "\n"),
            "production never starts the retained-pair messaging runtime")
    require("(!opentrail::target::heltec_v4_bench::kBoardPairAvailable ||\n"
            "                     g_board_messaging.phase() == Messaging::Phase::absent) &&"
            in application.replace("\r\n", "\n"),
            "production chats do not wait for the messaging runtime")


def test_no_pairing_window_without_a_screen() -> None:
    # D-396: the pairing PIN is shown on the board's screen only. A board
    # without one (ThinkNode G3) never opens the window: opening it would fail
    # at the PIN and stop the runtime at every first boot. A phone meets the
    # closed window; the code is never fixed, skipped or logged.
    kinds = (TARGET / "main" / "board_kind.hpp").read_text(encoding="utf-8")
    runtime = (TARGET / "main" / "companion_nimble_runtime.cpp").read_text(encoding="utf-8").replace("\r\n", "\n")
    require("constexpr bool board_has_display(HeltecBoard board) { return board != HeltecBoard::thinknode_g3; }" in kinds,
            "only the G3 has no screen")
    sync = runtime[runtime.index("case RuntimeEventKind::host_sync: {"):]
    sync = sync[:sync.index("case RuntimeEventKind::host_reset:")]
    closed = sync.index("if constexpr (!board_has_display(kBuiltBoard)) {")
    other = sync.index("} else if (g_boot_unowned) {")
    require(closed < sync.index("set_pairable_advertising_state(false);") < other < sync.index("open_unowned_boot_window(") and
            runtime.count("open_unowned_boot_window(") == 1 and "->open_window(" not in runtime,
            "a board without a screen never opens the pairing window")
    require("sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;" in runtime and runtime.count("sm_io_cap") == 1 and
            "ble_hs_cfg.sm_mitm = 1;" in runtime, "pairing always needs the displayed code")


def test_first_identity_only_without_a_screen() -> None:
    # D-396: a board without a screen cannot pair, so its first start makes its
    # identity. No other board and no phone build calls that.
    main = TARGET / "main"
    text = lambda name: (main / name).read_text(encoding="utf-8").replace("\r\n", "\n")
    runtime, cmake, first = text("companion_nimble_runtime.cpp"), text("CMakeLists.txt"), text("first_enrollment_identity.cpp")
    guard = "#if OPENTRAIL_GATEWAY && OPENTRAIL_BOARD_THINKNODE_G3\n"
    require(cmake.count("first_enrollment_identity.cpp") == 1, "one source for both ways to a first identity")
    require(guard + '#include "first_enrollment_identity.hpp"\n#include "first_region.hpp"\n'
            '#include "gateway_settings.h"\n#endif\n' in runtime and
            runtime.count("ensure_first_enrollment_identity(") == 1, "one guarded call only")
    configure = runtime[runtime.index("const auto owner_restored ="):runtime.index("bool register_protected_service()")]
    call = configure.index("ensure_first_enrollment_identity(")
    require("#endif" not in configure[configure.rindex(guard, 0, call):call] and
            configure.index("return fail_security_configuration(9);") < call <
            configure.index("load_retained_enrollment_identity()"),
            "after the reset and owner checks, before the retained identity is loaded")
    # An identity without a phone owner is accepted at the next start of a board
    # without a screen, and only with no Bluetooth bond stored.
    require("reset_marker, reset_user_domain, reset_bonds,\n        !board_has_display(kBuiltBoard)};" in runtime and
            "if constexpr (board_has_display(kBuiltBoard)) return false;" in configure and
            "bonds.verified_absent;" in configure and
            "!(owner_unowned && server_run_board())" in configure, "every other board keeps the strict start check")
    # Load first; create only on a blank board whose identity store was never used.
    start = first[first.index("FirstIdentity ensure(security::"):first.index("}  // namespace\n")]
    require(start.index("stored_identity()") < start.index("return stored;") <
            start.index("EnrollmentIdentityNvsStorage::never_used()") < start.index("return create(random);") and
            first.index("random.state()") < first.index("identity.initialize()") and
            first.count("initialize()") - first.count("// initialize()") == 1 and "erase" not in first,
            "a stored, damaged or lost identity is never replaced")


def test_region_from_the_settings_file() -> None:
    # OT-0665: only the G3 takes its region from the gateway settings file, once
    # its identity exists: a stored region makes a board count as used, and a
    # used board never makes its first identity.
    main = TARGET / "main"
    text = lambda path: path.read_text(encoding="utf-8").replace("\r\n", "\n")
    runtime, region = text(main / "companion_nimble_runtime.cpp"), text(main / "first_region.cpp")
    guard = "#if OPENTRAIL_GATEWAY && OPENTRAIL_BOARD_THINKNODE_G3\n"
    callers = sorted(path.name for path in main.glob("*.[ch]pp") if "ensure_first_region(" in text(path))
    require(callers == ["companion_nimble_runtime.cpp", "first_region.cpp", "first_region.hpp"] and
            runtime.count("ensure_first_region(") == 1, "one caller only")
    users = sorted(path.name for path in main.glob("*.[ch]pp") if "OPENTRAIL_GATEWAY_REGION_ID" in text(path))
    require(users == ["companion_nimble_runtime.cpp"], "the setting is read in one place")
    call = runtime.index("ensure_first_region(")
    require("#endif" not in runtime[runtime.rindex(guard, 0, call):call] and
            runtime.index("ensure_first_enrollment_identity(") < call <
            runtime.index("load_retained_enrollment_identity();", call) and
            "identity == FirstIdentity::created || identity == FirstIdentity::kept" in runtime[call:call + 300],
            "G3 gateway only, and after the identity")
    order = ["storage.load()", "FirstRegion::kept", "FirstRegion::unreadable", "selection == 0", "!has_identity",
             "storage.commit(", "FirstRegion::stored"]
    body = region[region.index("FirstRegion ensure_first_region("):]
    require([body.index(item) for item in order] == sorted(body.index(item) for item in order) and
            region.count("storage.commit(") == 1 and "nvs_" not in region,
            "a stored region is never replaced, and only the phone's record is written")


def test_serial_download_mode_is_g3_and_serial_only() -> None:
    # OT-0693: the G3's USB lines do not reset it, so one exact serial line
    # restarts it into download mode. No other board has it, and nothing that
    # arrives over the gateway link, the radio or Bluetooth can reach it.
    main = TARGET / "main"
    text = lambda path: path.read_text(encoding="utf-8").replace("\r\n", "\n")
    application, source = text(SOURCE), text(main / "serial_download_mode.cpp")
    sources = [path for folder in (main, ROOT / "firmware/components") for path in folder.rglob("*.[ch]pp")]
    using = lambda word: sorted(path.name for path in sources if word in text(path))
    own = ["serial_download_mode.cpp", "serial_download_mode.hpp"]
    require(using("start_serial_download_mode") == ["app_main.cpp", *own] and
            using("FORCE_DOWNLOAD_BOOT") == own[:1] and using("SerialDownloadCommand") == own and
            using("kSerialDownloadCommand") == own[1:] and using("RESTART INTO DOWNLOAD MODE") == own[1:],
            "one caller, and the line and the register bit in one place each")
    require('extern "C" void app_main() {\n#if OPENTRAIL_BOARD_THINKNODE_G3\n' in application and
            application.count("start_serial_download_mode()") == 1 and
            application.index("start_serial_download_mode();\n#endif\n") <
            application.index("apply_board_radio_hold();"),
            "G3 only, and before everything else in app_main")
    require("#if !OPENTRAIL_BOARD_THINKNODE_G3\n#error" in source and
            source.count("uart_read_bytes(kConsole,") == 1 and "CONFIG_ESP_CONSOLE_UART_NUM" in source and
            not re.search(r"gateway|nimble|lora\.|socket|esp_wifi", source), "it reads the console UART only")
    restart = source[source.index("void restart_into_download_mode()"):source.index("void reader_task(")]
    order = ["g_requested = true;", "esp_rom_printf(", "REG_SET_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);",
             "esp_restart();"]
    require([restart.index(item) for item in order] == sorted(restart.index(item) for item in order) and
            "ESP_LOG" not in restart and source.count("REG_SET_BIT(") == 1,
            "it says so without the log's lock, sets the bit, then restarts")
    start = source[source.index("void start_serial_download_mode() {"):]
    order = ["REG_CLR_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);", "ESP_EFUSE_DIS_FORCE_DOWNLOAD",
             "ESP_EFUSE_DIS_DOWNLOAD_MODE", "esp_register_shutdown_handler(&before_restart)", "uart_driver_install(",
             "xTaskCreate(", "started_after_trouble()", "vTaskDelay("]
    require([start.index(item) for item in order] == sorted(start.index(item) for item in order),
            "every start clears the bit, listens, and only then waits after a crash")
    # GPIO45 also selects the flash voltage at reset: low before download mode.
    require("if (g_requested) (void)gpio_set_level(static_cast<gpio_num_t>(kG3RfSwitchSupplyGpio), 0);" in source,
            "the RF switch supply goes low")
    g3 = text(TARGET / "sdkconfig.thinknode-g3.defaults")
    require("CONFIG_ESP_CONSOLE_UART_DEFAULT=y" in g3, "the G3 console is UART0, behind the CH340")


def test_first_identity_for_the_owners_phone() -> None:
    # I-515: a board with a screen makes its identity when its owner's phone
    # asks about groups, never in a read that background work also uses.
    main = TARGET / "main"
    text = lambda path: path.read_text(encoding="utf-8").replace("\r\n", "\n")
    runtime, first = text(main / "companion_group_runtime.cpp"), text(main / "first_enrollment_identity.cpp")
    callers = [path.name for path in main.glob("*.[ch]pp") if "ensure_owned_enrollment_identity(" in text(path)]
    require(sorted(callers) == ["companion_group_runtime.cpp", "first_enrollment_identity.cpp",
                                "first_enrollment_identity.hpp"] and
            runtime.count("ensure_owned_enrollment_identity(") == 1 and runtime.count("ensure_identity()") == 2,
            "one caller only")
    step = runtime[runtime.index("void ensure_identity() noexcept {"):]
    step = step[:step.index("\n    }\n")]
    for holder in ("inputs_.pairing->owns_enrollment_identity()", "inputs_.messaging->owns_enrollment_identity()",
                   "direct_identity_holder() != nullptr"):
        require(holder in step, "whoever holds the identity is asked first")
    require(step.index("if (!rosters.ready()) return;") < step.index("ensure_owned_enrollment_identity(inputs_.entropy, held)"),
            "the group storage must be readable first")
    phone = runtime[runtime.index("void prepare_for_phone("):]
    phone = phone[:phone.index("\n    }\n")]
    require(phone.index("phone.owner_generation == 0 || phone.owner_generation != companion_owner_generation()") <
            phone.index("companion_app_factory_reset_blocks_protected_access()") < phone.index("ensure_identity()"),
            "only the phone that owns the board, and not during a factory reset")
    components = ROOT / "firmware/components"
    users = sorted(path.name for path in [*components.rglob("*.cpp"), *main.glob("*.cpp")]
                   if "prepare_for_phone(" in text(path))
    require(users == ["companion_configuration_dispatcher.cpp", "companion_group_runtime.cpp"],
            "no server command and no poll reaches the step")
    # A record in ot_state means an earlier identity, so nothing else may write
    # there: one file opens it (groups, pairings, chats; the other opener has
    # its own partition), and the update generation stays in default NVS.
    openers = sorted(path.name for path in main.glob("*.cpp") if "nvs_open_from_partition(" in text(path))
    require(openers == ["companion_authorization_nvs_context.cpp", "pairing_nvs_storage.cpp"] and
            'kAuthorizationPartition[] = "ot_auth"' in text(main / openers[0]) and
            "nvs_open(kFloorNamespace, NVS_READWRITE" in text(main / "usb_update_runtime.cpp"),
            "a new writer of ot_state needs a look at state_records()")
    owned = first[first.index("FirstIdentity ensure_owned_enrollment_identity("):]
    order = ["if (held)", "retained_enrollment_identity_open()", "stored_identity()", "state_records()",
             "contact_records()", "random.state()", "hand_off_retained_enrollment_identity()", "return create(random);"]
    require([owned.index(item) for item in order] == sorted(owned.index(item) for item in order),
            "every check comes before the first write")


def test_v1_production_quiet_pairing_screens() -> None:
    # D-388 (2026-12-22): a V1 production board draws no enrollment review
    # pages and no pairing status row; the Bluetooth PAIR page stays. Review
    # approval never depends on the display (the quiet owner still runs the
    # lease and revisions; host-tested in heltec_startup_display_tests).
    main = TARGET / "main"
    policy = (main / "board_pair_policy.hpp").read_text(encoding="utf-8")
    owner = DISPLAY_OWNER.read_text(encoding="utf-8")
    application = SOURCE.read_text(encoding="utf-8").replace("\r\n", "\n")
    require("inline constexpr bool kQuietPairingScreens = OPENTRAIL_V1_PRODUCTION != 0;" in policy,
            "quiet pairing screens in V1 production only")
    require("(!quiet_review_ && !port_.render_enrollment_review(layout))" in owner and
            "(review_.lease && !quiet_review_)" in owner,
            "a quiet review draws nothing and leaves the normal view updating")
    require("g_startup_display.set_quiet_enrollment_review(opentrail::target::heltec_v4_bench::kQuietPairingScreens);\n"
            "    observe_display_result(g_startup_display.start());" in application,
            "the display owner is quiet before it starts")
    require("opentrail::target::heltec_v4_bench::kQuietPairingScreens ? PairingLine::none :" in application,
            "no pairing status row in production")
    require("render_pairing_pin" in DISPLAY_OWNER.read_text(encoding="utf-8") and
            application.count("kQuietPairingScreens") == 2,
            "the Bluetooth PAIR page is untouched")


def test_v1_production_nvs_encryption() -> None:
    # A11 step 2 (D-372): a V1 production image opens `nvs` and `ot_state`
    # with NVS encryption (HMAC key in eFuse KEY5); every other image refuses
    # it, because the first boot of an encrypted image burns the key.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    defaults = (TARGET / "sdkconfig.v1-production.defaults").read_text(encoding="utf-8")
    settings = {line.strip() for line in defaults.splitlines() if line.strip() and not line.startswith("#")}
    require(settings == {"CONFIG_NVS_ENCRYPTION=y", "CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC=y",
                         "CONFIG_NVS_SEC_HMAC_EFUSE_KEY_ID=5", "CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM=n"},
            "the production defaults set exactly NVS encryption, the HMAC scheme and KEY5, and keep the "
            "storage keys out of PSRAM until flash encryption is on (I-597)")
    for name in ("sdkconfig.defaults", "sdkconfig.lora-link-test.defaults", "sdkconfig.confirmation-eval.defaults"):
        text = (TARGET / name).read_text(encoding="utf-8")
        require("CONFIG_NVS_ENCRYPTION=y" not in text and "NVS_SEC_KEY_PROTECT_USING_HMAC=y" not in text,
                f"{name} must never enable NVS encryption")
    production_defaults = cmake.index("if(OPENTRAIL_V1_PRODUCTION)\n    if(NOT SDKCONFIG_DEFAULTS)")
    require('sdkconfig.v1-production.defaults")' in cmake[production_defaults:production_defaults + 300],
            "only the production build appends the production defaults")
    require(cmake.count("sdkconfig.v1-production.defaults") == 1,
            "the production defaults are appended in one place")
    require("NOT CONFIG_NVS_SEC_HMAC_EFUSE_KEY_ID EQUAL 5" in cmake and
            "elseif(CONFIG_NVS_ENCRYPTION)\n    message(FATAL_ERROR \"Only a MeshTrail V1 production build may enable NVS encryption" in cmake,
            "configure checks both directions: production must, every other build must not")
    policy = (TARGET / "main" / "production_storage_policy.hpp").read_text(encoding="utf-8")
    require("inline constexpr bool kNvsEncrypted = OPENTRAIL_V1_PRODUCTION != 0;" in policy and
            "inline constexpr int kNvsHmacEfuseKeyId = 5;" in policy,
            "the policy header follows the production switch and names KEY5")
    storage = (TARGET / "main" / "pairing_nvs_storage.cpp").read_text(encoding="utf-8")
    require(storage.count("nvs_flash_init_partition_ptr(") == 1 and
            storage.count("nvs_flash_secure_init_partition(") == 1 and
            "if (p == nullptr || !init_partition(p)) return false;" in storage and
            "if constexpr (kNvsEncrypted) {" in storage and
            "nvs_flash_read_security_cfg_v2(scheme, &keys)" in storage and
            storage.count("wipe_keys(keys);") == 2,
            "ot_state mounts through one function that uses the secure init in production and wipes the keys")
    # Every NVS mount in the target goes through the reviewed paths: the default
    # partition through nvs_flash_init(), ot_state through init_partition(), the
    # unused OAP0 candidate through its own secure init.
    mounts = []
    for path in sorted((TARGET / "main").rglob("*.cpp")):
        text = path.read_text(encoding="utf-8")
        for call in ("nvs_flash_init(", "nvs_flash_init_partition(", "nvs_flash_init_partition_ptr(",
                     "nvs_flash_secure_init_partition(", "nvs_flash_secure_init("):
            mounts += [(path.name, call)] * text.count(call)
    require(sorted(mounts) == sorted([
        ("companion_authorization_nvs_context.cpp", "nvs_flash_secure_init_partition("),
        ("companion_nimble_runtime.cpp", "nvs_flash_init("),
        ("pairing_nvs_storage.cpp", "nvs_flash_init_partition_ptr("),
        ("pairing_nvs_storage.cpp", "nvs_flash_secure_init_partition("),
    ]), f"unexpected NVS mount surface: {mounts}")
    for path in sorted((TARGET / "main").rglob("*.cpp")):
        text = path.read_text(encoding="utf-8")
        require("esp_partition_write(" not in text and "esp_partition_write_raw(" not in text,
                f"{path.name}: no raw writes to a partition (NVS encryption covers NVS writes only)")
    table = (TARGET / "partitions.csv").read_text(encoding="utf-8")
    for row in table.splitlines():
        if row.startswith(("nvs,", "ot_state,")):
            require(not row.rstrip().endswith("encrypted"), "NVS partitions are not flash-encrypted")
    header = (TARGET / "main" / "companion_authorization_storage.hpp").read_text(encoding="utf-8")
    require("kNvsEncrypted\n            ? opentrail::companion::CompanionAuthorizationTargetAdmissionError::protected_nvs_not_verified" in header,
            "the ordinary storage admission follows NVS encryption")
    runtime = (TARGET / "main" / "companion_nimble_runtime.cpp").read_text(encoding="utf-8")
    require("if (admission != kOrdinaryStorageAdmission) {" in runtime and
            "nvs_encryption_not_configured) {" not in runtime,
            "the runtime accepts the build's ordinary storage admission only")


def test_signed_usb_update_path() -> None:
    # A11 step 3 (D-372): the signed USB update path is built in every V1
    # production build and, for the bench, in a standard development build
    # with OPENTRAIL_USB_UPDATE; never with Link Test. Its image carries
    # rollback and RSA signed-app checks; no other image does.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    defaults = (TARGET / "sdkconfig.usb-update.defaults").read_text(encoding="utf-8")
    settings = {line.strip() for line in defaults.splitlines() if line.strip() and not line.startswith("#")}
    require(settings == {"CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y", "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=y",
                         "CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME=y", "CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT=y",
                         "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES=n"},
            "the update defaults set rollback, RSA signed-app checks on update and unsigned build output only")
    for name in ("sdkconfig.defaults", "sdkconfig.lora-link-test.defaults", "sdkconfig.confirmation-eval.defaults",
                 "sdkconfig.v1-production.defaults"):
        text = (TARGET / name).read_text(encoding="utf-8")
        require("ROLLBACK" not in text and "SECURE_SIGNED" not in text and "SECURE_BOOT" not in text,
                f"{name} must not carry the update settings")
    require('if(OPENTRAIL_V1_PRODUCTION)\n    set(OPENTRAIL_USB_UPDATE ON CACHE BOOL' in cmake,
            "every V1 production build has the update path")
    require("if(OPENTRAIL_USB_UPDATE AND (OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_CONFIRMATION_EVALUATION))" in cmake,
            "Link Test and the confirmation evaluation never carry the update path")
    require(cmake.count("sdkconfig.usb-update.defaults") == 1 and
            "elseif(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE OR CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT)" in cmake and
            "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES)" in cmake,
            "configure checks both directions for the update settings")
    block = main_cmake[main_cmake.index("if(OPENTRAIL_USB_UPDATE)\n    list(APPEND OPENTRAIL_UPDATE_SOURCES"):]
    block = block[:block.index("endif()")]
    require(set(re.findall(r'"([^"\n]+\.(?:cpp|c))"', block)) ==
            {"usb_update_runtime.cpp", "${OPENTRAIL_COMPONENT_ROOT}/update/src/usb_update.cpp"},
            "the update block adds exactly the runtime and the shared session")
    require('target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lu_generation_descriptor")' in main_cmake,
            "the generation descriptor is kept by the linker")
    runtime = (TARGET / "main" / "usb_update_runtime.cpp").read_text(encoding="utf-8")
    require('__attribute__((section(".rodata_custom_desc"), used))' in runtime and
            "esp_ota_get_next_update_partition(nullptr)" in runtime and
            "partition_ == esp_ota_get_running_partition()" in runtime and
            "esp_ota_end(handle_)" in runtime and "esp_ota_set_boot_partition(partition_)" in runtime and
            "esp_ota_mark_app_valid_cancel_rollback()" in runtime and
            "esp_ota_mark_app_invalid_rollback_and_reboot()" in runtime,
            "the runtime writes the other slot, lets ESP-IDF check the signature, and confirms or rolls back")
    for forbidden in ("esp_efuse_write", "esp_efuse_burn", "esp_secure_boot_enable", "esp_flash_encryption_enable",
                      "esp_ota_erase_last_boot_app_partition"):
        require(forbidden not in runtime, f"the update runtime must not call {forbidden}")
    application = SOURCE.read_text(encoding="utf-8")
    require(application.count("#if OPENTRAIL_USB_UPDATE") == 6 and
            "usb_update_self_check(false);\n        opentrail::target::heltec_v4_bench::usb_update_tick(0);\n#endif\n        contain_self_check_failure();" in application,
            "the application starts the update path, reports the self-check both ways and ticks the trial")


def test_efuse_rehearsal_build() -> None:
    # A11 step 4 (docs/firmware/EFUSE_REHEARSAL.md): secure boot and flash
    # encryption are built only with both virtual eFuse options, so no build of
    # this target can burn real eFuses for them.
    cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
    main_cmake = MAIN_CMAKE.read_text(encoding="utf-8")
    defaults = (TARGET / "sdkconfig.efuse-rehearsal.defaults").read_text(encoding="utf-8")
    settings = {line.strip() for line in defaults.splitlines() if line.strip() and not line.startswith("#")}
    require({"CONFIG_EFUSE_VIRTUAL=y", "CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH=y",
             'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.efuse-rehearsal.csv"',
             "CONFIG_PARTITION_TABLE_OFFSET=0x10000",
             "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES=n"} <= settings,
            "the rehearsal keeps virtual eFuses in flash and builds unsigned output")
    for path in sorted(TARGET.glob("sdkconfig*.defaults")):
        if path.name == "sdkconfig.efuse-rehearsal.defaults":
            continue
        text = path.read_text(encoding="utf-8")
        for setting in ("CONFIG_SECURE_BOOT=y", "CONFIG_SECURE_FLASH_ENC_ENABLED=y", "CONFIG_EFUSE_VIRTUAL=y"):
            require(setting not in text, f"{path.name} must not carry {setting}")
    require("option(OPENTRAIL_EFUSE_REHEARSAL " in cmake and
            cmake.count("sdkconfig.efuse-rehearsal.defaults") == 1 and
            'message(FATAL_ERROR "The eFuse rehearsal is a V1 production build' in cmake,
            "the rehearsal is an explicit V1 production option")
    guard = cmake[cmake.index("if(OPENTRAIL_EFUSE_REHEARSAL)\n    if(NOT CONFIG_EFUSE_VIRTUAL OR"):]
    guard = guard[:guard.index("\nendif()\n")]
    require("if(NOT CONFIG_EFUSE_VIRTUAL OR NOT CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH)\n        message(FATAL_ERROR" in guard and
            "elseif(CONFIG_SECURE_BOOT OR CONFIG_SECURE_FLASH_ENC_ENABLED OR CONFIG_EFUSE_VIRTUAL)\n    message(FATAL_ERROR" in guard,
            "configure refuses a rehearsal without either virtual option, and these settings in every other build")

    def rows(name: str) -> list[str]:
        return [line for line in (TARGET / name).read_text(encoding="utf-8").splitlines()
                if line and not line.startswith("#")]
    rehearsal = rows("partitions.efuse-rehearsal.csv")
    # The larger bootloader moves the table to 0x10000 and the rows up to factory
    # after it; the update slots and ot_state stay where every board has them.
    require(rehearsal[:4] == ["otadata,data,ota,0x11000,0x2000,", "efuse_em,data,efuse,0x13000,0x2000,",
                              "nvs,data,nvs,0x15000,0x3000,", "factory,app,factory,0x20000,0x4e0000,"] and
            rehearsal[4:] == rows("partitions.csv")[3:] and len(rehearsal) == 7,
            "the rehearsal table moves only otadata, nvs and factory, and adds efuse_em")
    require('if(OPENTRAIL_EFUSE_REHEARSAL)\n    list(APPEND OPENTRAIL_UPDATE_SOURCES "efuse_rehearsal_hmac.cpp")' in main_cmake and
            main_cmake.count("efuse_rehearsal_hmac.cpp") == 1 and
            'if(OPENTRAIL_EFUSE_REHEARSAL)\n    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_hmac_calculate"' in main_cmake,
            "only the rehearsal replaces the HMAC unit")
    hmac = (TARGET / "main" / "efuse_rehearsal_hmac.cpp").read_text(encoding="utf-8")
    require("#if !defined(CONFIG_EFUSE_VIRTUAL) || !defined(CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH)\n#error" in hmac and
            "sodium_memzero(key.data(), key.size());" in hmac and "ESP_LOG" not in hmac,
            "the software HMAC compiles with virtual eFuses only, wipes the key and logs nothing")


def main() -> int:
    tests = (test_contract, test_repeater_build, test_groups_nearby_switch, test_server_direct_switch, test_secure_gateway_link,
             test_lora_link_test_filter, test_executed_oled_startup_flash_plan,
             test_physical_flash_plan, test_recovery_partition_layout,
             test_protected_storage_candidate_plan,
             test_authorization_nvs_backend_surface,
             test_v1_heltec_adapters_surface,
             test_protected_root_key_roster_adapter_surface,
             test_protected_root_configuration_security_adapter_surface,
             test_display_surface,
             test_application_surface,
             test_live_heltec_snapshot_authority_mapping,
             test_build_only_tooling,
             test_automatic_termination_acceptance_surface,
             test_factory_reset_surfaces, test_secure_random_surface,
             test_configuration_transport_and_storage_surface, test_retained_identity_runtime_surface,
             test_selected_enrollment_request_route, test_pairing_result_protected_route,
             test_pairing_queued_launch_behavior, test_board_pair_phone_wait_logged,
             test_pairing_end_leaves_the_chat_to_the_next_pass, test_waiting_pairing_leaves_room_for_group_texts,
             test_join_pace_in_the_main_loop,
             test_loop_sections_timed,
             test_group_leave_and_command_log, test_qr_join_keys_staged_before_commit,
             test_join_review_without_a_display)
    tests = (*tests, test_f5_messaging_runtime_surface, test_companion_gatt_layout_migration,
             test_f7_link_test_text_surface, test_f7_phone_text_surface, test_f6_phone_status_surface,
             test_f5_exchange_fits_status_session_cap,
             test_f5_start_offer_repeats_while_attempt_open, test_f12_cut_hold_surface,
             test_radio_hal_spi_never_allocates_per_transfer, test_v1_production_radio_runtime,
             test_v1_production_has_no_board_pair, test_v1_production_quiet_pairing_screens,
             test_v1_production_nvs_encryption, test_signed_usb_update_path,
             test_efuse_rehearsal_build,
             test_no_pairing_window_without_a_screen, test_first_identity_only_without_a_screen,
             test_region_from_the_settings_file,
             test_serial_download_mode_is_g3_and_serial_only,
             test_first_identity_for_the_owners_phone)
    for test in tests:
        test()
        print(f"PASS: {test.__name__}")
    print(f"{len(tests)} Heltec V4 bench target admission groups passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
