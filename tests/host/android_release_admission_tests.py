#!/usr/bin/env python3
"""Deterministic tests for the OTAR0 Android release-plan boundary."""

from __future__ import annotations

import ast
import json
import re
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import android_release_admission as admission  # noqa: E402


PLAN_PATH = (
    ROOT
    / "tests"
    / "release-plans"
    / "OT-086-ANDROID-OPERATIONAL-RELEASE-PLAN-V0.json"
)


def plan() -> dict:
    return json.loads(PLAN_PATH.read_text(encoding="utf-8"))


def expect_error(value: dict, contains: str) -> None:
    try:
        admission.validate_plan(value)
    except admission.AdmissionError as exc:
        assert contains in str(exc), (contains, str(exc))
        return
    raise AssertionError(f"expected AdmissionError containing {contains!r}")


def ready_plan() -> dict:
    value = plan()
    value["application"]["candidate_version_code"] = 1
    value["application"]["candidate_version_name"] = "1.0.0"
    value["application"]["production_variant_configured"] = True
    value["release_identity"]["clearance"] = "professionally_cleared"
    value["release_identity"]["owner_approved_for_candidate"] = True
    value["signing"]["custody_model"] = "owner_offline"
    value["signing"]["certificate_sha256"] = "1" * 64
    value["signing"]["custody_approved"] = True
    value["supported_platforms"]["matrix_approved"] = True
    value["blockers"] = []
    value["plan_status"] = "ready_for_separate_execution_authorization"
    return value


def test_checked_in_plan_is_accepted_but_execution_blocked() -> None:
    report = admission.validate_plan(plan())
    assert report["plan_status"] == "PLAN-ACCEPTED-EXECUTION-BLOCKED"
    assert report["release_gate_status"] == "NOT-EVALUATED"
    assert report["execution_authority_granted"] is False
    assert report["blockers"] == [
        "physical_acceptance_matrix_not_approved",
        "release_identity_not_approved",
        "signer_and_custody_not_approved",
    ]
    application = plan()["application"]
    assert application["candidate_version_code"] == 1
    assert application["candidate_version_name"] == "1.0.0"
    assert application["production_variant_configured"] is True
    assert plan()["supported_platforms"] == {
        "minimum_api_level": 31,
        "required_phone_roles": ["phone-a", "phone-b"],
        "required_physical_phones": 2,
        "matrix_approved": False,
    }


def test_canonical_digest_is_key_order_independent() -> None:
    value = plan()
    reordered = dict(reversed(list(value.items())))
    assert admission.canonical_sha256(value) == admission.canonical_sha256(reordered)


def test_exact_shape_rejects_missing_and_extra_fields() -> None:
    value = plan()
    del value["application"]
    expect_error(value, "keys differ")
    value = plan()
    value["unexpected"] = False
    expect_error(value, "keys differ")


def test_release_baseline_and_version_coherence_fail_closed() -> None:
    value = plan()
    value["application"]["target_sdk"] = 37
    expect_error(value, "accepted baseline")
    value = plan()
    value["application"]["candidate_version_code"] = 2
    expect_error(value, "accepted source baseline")
    value = plan()
    value["application"]["candidate_version_name"] = "1.0.1"
    expect_error(value, "accepted source baseline")
    value = ready_plan()
    value["application"]["candidate_version_name"] = "1.0.0-debug"
    expect_error(value, "stable X.Y.Z")
    value = ready_plan()
    value["application"]["candidate_version_name"] = "1.0.0-rc.1"
    expect_error(value, "stable X.Y.Z")
    value = plan()
    value["upgrade_mode"] = "in-place-upgrade-required"
    expect_error(value, "first supported release")
    checks = value["required_acceptance_checks"]
    assert "in_place_upgrade_and_state_boundary" not in checks
    assert "first_release_uninstall_reinstall_and_state_boundary" in checks
    assert "uninstall_and_data_removal" in checks


def test_private_sideload_scope_is_frozen_without_store_authority() -> None:
    value = plan()
    value["distribution"]["scope"] = "google-play"
    expect_error(value, "private-sideload-v1-pilot")
    value = plan()
    value["distribution"]["artifact_format"] = "aab"
    expect_error(value, "private-sideload-v1-pilot")
    value = plan()
    value["distribution"]["external_account_authority_included"] = True
    expect_error(value, "external account authority")


def test_signing_shape_and_custody_fail_closed() -> None:
    value = ready_plan()
    value["signing"]["certificate_sha256"] = "A" * 64
    expect_error(value, "lowercase SHA-256")
    value = plan()
    value["signing"]["custody_model"] = "managed_store"
    expect_error(value, "not valid for private sideload")
    value = plan()
    value["signing"]["sensitive_material_included"] = True
    expect_error(value, "cannot include signing material")


def test_blocker_list_must_be_exact_sorted_and_current() -> None:
    value = plan()
    value["blockers"] = value["blockers"][1:]
    expect_error(value, "derived blocker set")
    value = plan()
    value["blockers"] = list(reversed(value["blockers"]))
    expect_error(value, "derived blocker set")
    value = ready_plan()
    value["plan_status"] = "accepted_execution_blocked"
    expect_error(value, "does not match")


def test_operational_policy_is_exact_candidate_bound_and_approved() -> None:
    value = plan()
    operational = value["operational_policy"]
    assert admission.OPERATIONAL_POLICY_ID == (
        "OT-088-ANDROID-PRIVATE-PILOT-OPERATIONAL-POLICY-V0"
    )
    assert admission.SUPPORT_POLICY["policy_id"] == "OT-088-SUPPORT-V0"
    assert operational["policy_id"] == admission.OPERATIONAL_POLICY_ID
    assert operational["candidate_binding"] == {
        "application_id": value["application"]["application_id"],
        "version_code": value["application"]["candidate_version_code"],
        "version_name": value["application"]["candidate_version_name"],
        "distribution_scope": value["distribution"]["scope"],
    }
    for key, expected in (
        ("privacy_data_safety", admission.PRIVACY_DATA_SAFETY_POLICY),
        ("rollback", admission.ROLLBACK_POLICY),
        ("support", admission.SUPPORT_POLICY),
    ):
        actual = dict(operational[key])
        assert actual.pop("owner_approved") is True
        assert actual == expected


def test_ot089_two_phone_scope_supersedes_the_historical_four_phone_plan() -> None:
    value = plan()
    assert value["supported_platforms"]["minimum_api_level"] == (
        admission.MINIMUM_PHYSICAL_API_LEVEL
    )
    assert value["supported_platforms"]["required_phone_roles"] == (
        admission.REQUIRED_PHONE_ROLES
    )
    assert value["supported_platforms"]["required_physical_phones"] == (
        admission.REQUIRED_PHYSICAL_PHONES
    )
    assert value["operational_policy"]["support"]["scope"] == (
        "two_owner_approved_private_pilot_phones_only"
    )

    value = plan()
    value["supported_platforms"]["required_phone_roles"] = [
        "phone-a",
        "phone-b",
        "phone-c",
        "phone-d",
    ]
    expect_error(value, "canonical matrix")
    value = plan()
    value["supported_platforms"]["required_physical_phones"] = 4
    expect_error(value, "exactly two")
    value = plan()
    value["supported_platforms"]["minimum_api_level"] = 30
    expect_error(value, "canonical matrix")
    value = plan()
    value["operational_policy"]["support"]["scope"] = (
        "four_owner_approved_private_pilot_phones_only"
    )
    expect_error(value, "canonical policy")


def test_ot088_canonical_digest_remains_historical_evidence() -> None:
    historical_digest = (
        "aaed611ea5e5853f030d950c0ae725be817650dd1e3b45bb424fb70143b1cab9"
    )
    evidence = (ROOT / "tests" / "hardware" / "OT-088-2026-08-19.md").read_text(
        encoding="utf-8"
    )
    assert historical_digest in evidence
    assert admission.canonical_sha256(plan()) != historical_digest


def test_operational_policy_shape_binding_and_content_drift_fail_closed() -> None:
    value = plan()
    value["operational_policy"]["policy_id"] = "OT-088-drift"
    expect_error(value, "policy_id is not canonical")

    value = plan()
    del value["operational_policy"]["candidate_binding"]["version_name"]
    expect_error(value, "keys differ")
    value = plan()
    value["operational_policy"]["candidate_binding"]["unexpected"] = False
    expect_error(value, "keys differ")
    value = plan()
    value["operational_policy"]["candidate_binding"]["version_code"] = True
    expect_error(value, "must be an integer")
    value = plan()
    value["operational_policy"]["candidate_binding"]["distribution_scope"] = (
        "different-scope"
    )
    expect_error(value, "differs from the candidate")

    value = plan()
    del value["operational_policy"]["privacy_data_safety"][
        "network_or_server_collection"
    ]
    expect_error(value, "keys differ")
    value = plan()
    value["operational_policy"]["rollback"]["unexpected"] = "none"
    expect_error(value, "keys differ")
    value = plan()
    value["operational_policy"]["support"]["service_level"] = "guaranteed"
    expect_error(value, "canonical policy")
    value = plan()
    value["operational_policy"]["privacy_data_safety"]["account_required"] = 0
    expect_error(value, "must be a Boolean")
    value = plan()
    value["operational_policy"]["rollback"]["owner_approved"] = "true"
    expect_error(value, "must be a Boolean")


def test_each_policy_false_approval_derives_one_exact_blocker() -> None:
    cases = (
        ("privacy_data_safety", "privacy_data_safety_not_approved"),
        ("rollback", "rollback_policy_not_approved"),
        ("support", "support_policy_not_approved"),
    )
    canonical_blockers = plan()["blockers"]
    for policy, blocker in cases:
        value = plan()
        value["operational_policy"][policy]["owner_approved"] = False
        value["blockers"] = sorted(canonical_blockers + [blocker])
        report = admission.validate_plan(value)
        assert report["blockers"] == value["blockers"]
        assert report["plan_status"] == "PLAN-ACCEPTED-EXECUTION-BLOCKED"
        assert report["release_gate_status"] == "NOT-EVALUATED"
        assert report["execution_authority_granted"] is False

        stale = plan()
        stale["operational_policy"][policy]["owner_approved"] = False
        expect_error(stale, "derived blocker set")


def test_synthetic_ready_plan_is_not_release_acceptance_or_authority() -> None:
    report = admission.validate_plan(ready_plan())
    assert (
        report["plan_status"]
        == "PLAN-ACCEPTED-READY-FOR-SEPARATE-AUTHORIZATION"
    )
    assert report["release_gate_status"] == "NOT-EVALUATED"
    assert report["execution_authority_granted"] is False
    assert report["blockers"] == []
    assert "PASS" not in json.dumps(report)


def test_permission_checklist_platform_and_policy_drift_fail_closed() -> None:
    value = plan()
    value["artifact_policy"]["authored_permissions"].append(
        "android.permission.INTERNET"
    )
    expect_error(value, "authored_permissions")
    value = plan()
    assert value["artifact_policy"]["generated_permissions"] == [
        "io.github.nbjelanovic.otclient.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION"
    ]
    value["artifact_policy"]["generated_permissions"] = []
    expect_error(value, "generated_permissions")
    value = plan()
    value["required_acceptance_checks"] = value["required_acceptance_checks"][:-1]
    expect_error(value, "required_acceptance_checks")
    value = plan()
    value["supported_platforms"]["required_phone_roles"] = ["phone-a"]
    expect_error(value, "canonical matrix")
    value = plan()
    value["artifact_policy"]["require_test_components_absent"] = False
    expect_error(value, "must be true")


def test_plan_baseline_matches_android_source() -> None:
    build = (ROOT / "android" / "app" / "build.gradle.kts").read_text(
        encoding="utf-8"
    )
    manifest = (
        ROOT / "android" / "app" / "src" / "main" / "AndroidManifest.xml"
    ).read_text(encoding="utf-8")
    application = plan()["application"]

    def build_value(pattern: str) -> str:
        match = re.search(pattern, build)
        assert match is not None, pattern
        return match.group(1)

    source_application_id = build_value(r'applicationId\s*=\s*"([^"]+)"')
    assert build_value(r'namespace\s*=\s*"([^"]+)"') == source_application_id
    assert source_application_id == admission.APPLICATION_ID
    assert application["application_id"] == source_application_id

    source_version_code = int(build_value(r"versionCode\s*=\s*([0-9]+)"))
    source_version_name = build_value(r'versionName\s*=\s*"([^"]+)"')
    source_min_sdk = int(build_value(r"minSdk\s*=\s*([0-9]+)"))
    source_target_sdk = int(build_value(r"targetSdk\s*=\s*([0-9]+)"))
    assert source_version_code == admission.CURRENT_VERSION_CODE
    assert application["current_version_code"] == source_version_code
    assert source_version_name == admission.CURRENT_VERSION_NAME
    assert application["current_version_name"] == source_version_name
    assert source_min_sdk == admission.MIN_SDK
    assert application["min_sdk"] == source_min_sdk
    assert source_target_sdk == admission.TARGET_SDK
    assert application["target_sdk"] == source_target_sdk

    source_permissions = re.findall(
        r'<uses-permission\b[^>]*android:name="([^"]+)"', manifest
    )
    authored_permissions = plan()["artifact_policy"]["authored_permissions"]
    assert len(source_permissions) == len(set(source_permissions)) == 12
    assert set(source_permissions) == set(admission.AUTHORED_PERMISSIONS)
    assert authored_permissions == admission.AUTHORED_PERMISSIONS
    # A permission cannot be both authored and forbidden (review of #380: RECEIVE_BOOT_COMPLETED).
    assert set(admission.AUTHORED_PERMISSIONS).isdisjoint(admission.FORBIDDEN_PERMISSIONS)
    assert set(authored_permissions).isdisjoint(plan()["artifact_policy"]["forbidden_permissions"])
    assert set(source_permissions).isdisjoint(admission.GENERATED_PERMISSIONS)


def test_ot088_source_privacy_boundary_is_explicit() -> None:
    main = ROOT / "android" / "app" / "src" / "main"
    manifest_path = main / "AndroidManifest.xml"
    manifest = manifest_path.read_text(encoding="utf-8")
    root = ET.fromstring(manifest)
    android = "{http://schemas.android.com/apk/res/android}"
    application = root.find("application")
    assert application is not None
    assert application.attrib[f"{android}allowBackup"] == "false"
    assert application.attrib[f"{android}fullBackupContent"] == "@xml/backup_rules"
    assert (
        application.attrib[f"{android}dataExtractionRules"]
        == "@xml/data_extraction_rules"
    )

    permissions = {
        element.attrib[f"{android}name"] for element in root.findall("uses-permission")
    }
    assert permissions == set(admission.AUTHORED_PERMISSIONS)
    assert "android.permission.INTERNET" not in permissions

    expected_exclusions = sorted(
        (domain, ".")
        for domain in ("root", "file", "database", "sharedpref", "external")
    )

    def exclusions(element: ET.Element) -> list[tuple[str | None, str | None]]:
        children = list(element)
        assert all(child.tag == "exclude" for child in children)
        return sorted(
            (child.attrib.get("domain"), child.attrib.get("path"))
            for child in children
        )

    backup = ET.parse(main / "res" / "xml" / "backup_rules.xml").getroot()
    assert backup.tag == "full-backup-content"
    assert exclusions(backup) == expected_exclusions

    extraction = ET.parse(
        main / "res" / "xml" / "data_extraction_rules.xml"
    ).getroot()
    assert extraction.tag == "data-extraction-rules"
    branches = list(extraction)
    assert [branch.tag for branch in branches] == ["cloud-backup", "device-transfer"]
    for branch in branches:
        assert exclusions(branch) == expected_exclusions

    production_paths = sorted((main / "kotlin").rglob("*.kt"))
    production_by_path = {
        path: path.read_text(encoding="utf-8") for path in production_paths
    }
    production_sources = "\n".join(production_by_path.values())

    # OT-168 has one deliberately durable, non-identifying reset-correlation
    # receipt. Admit only its exact MODE_PRIVATE synchronous backend. Backup and
    # device-transfer exclusion above remains mandatory. OT-175 separately
    # approves phone-local custom templates, never BLE secrets. The OT-171
    # pending-setup draft store was removed with "Prepare setup choices" (OT-0348).
    # D-221 Q-8 (task 3, OT-0351) adds one read mark: the number of the last
    # received message the person saw, never message text or identity.
    # D-229 (task 4, OT-0352) adds group names: per group, the name typed at
    # Create or carried by the accepted invitation, and whether this phone's
    # device created it. Never keys, rosters, members or locations.
    gatt_facade_path = (
        main
        / "kotlin"
        / "io"
        / "github"
        / "nbjelanovic"
        / "otclient"
        / "AndroidBluetoothGattFacade.kt"
    )
    gatt_facade = production_by_path[gatt_facade_path]
    package = gatt_facade_path.parent
    templates_path = package / "V1MessagesScreen.kt"
    read_mark_path = package / "V1Conversations.kt"
    group_names_path = package / "V1GroupNames.kt"
    support_path = package / "V1SupportScreen.kt"
    # D-080 (owner, 2026-11-14) separately approves one phone-local display
    # choice: whether the app build label is shown. Admit only its exact private
    # store and single boolean key; it holds no identity, location or BLE data,
    # and the backup and device-transfer exclusions above still cover it.
    display_path = package / "AppDisplayPreferences.kt"
    # I-223 (owner: "Yes, fix them", 2026-12-03) keeps the person's Background
    # connection choice: one boolean in its own private store, nothing else.
    background_path = package / "V1BackgroundConnectionChoice.kt"
    # OT-0774 (I-635) keeps which calls for assistance this phone hid or answered, so the bar stays away after a
    # restart: a short hash and the time per call, and the ready answer given. No chat, person or received text.
    call_marks_path = package / "V1CallMarks.kt"
    assert all(
        "SharedPreferences" not in source
        for path, source in production_by_path.items()
        if path not in {gatt_facade_path, templates_path, display_path, read_mark_path, group_names_path,
                        background_path, call_marks_path}
    )
    call_marks = production_by_path[call_marks_path]
    assert call_marks.count("getSharedPreferences(") == 1
    assert 'getSharedPreferences("v1-calls", Context.MODE_PRIVATE)' in call_marks
    assert re.findall(r'put(?:String|Boolean|Long)\([^()]*\)', call_marks) == [
        "putLong(SINCE, since)", "putBoolean(HIDDEN + it, true)", "putString(ANSWER + call.id, text)"]
    for forbidden in ("putStringSet(", "putInt(", "putFloat(", "call.name"):
        assert forbidden not in call_marks
    calls = production_by_path[package / "V1Calls.kt"]
    assert calls.count('V1CallLine(id(it.text, ') == 4
    assert 'MessageDigest.getInstance("SHA-256")' in calls
    background = production_by_path[background_path]
    assert background.count("getSharedPreferences(") == 1
    assert 'getSharedPreferences("v1-background-connection", Context.MODE_PRIVATE)' in background
    # D-309 (I-249) adds one more boolean to the same store: the person tapped
    # Disconnect and has not asked to connect since. Still one store, opened once.
    # I-589 adds the last one: that choice was a confirmed Disconnect from a connected device.
    assert re.findall(r'getBoolean\("([^"\n]+)"', background) == ["stay-disconnected", "disconnected-device", "stopped-search", "on"]
    assert re.findall(r'putBoolean\("([^"\n]+)"', background) == ["stay-disconnected", "disconnected-device", "stopped-search", "on"]
    assert "KEY" not in background.replace("KEY_ON", "")
    for forbidden in ("getString(", "putString(", "getStringSet(", "putStringSet(",
                      "getLong(", "putLong(", "getInt(", "putInt(", "getFloat(", "putFloat("):
        assert forbidden not in background
    group_names = production_by_path[group_names_path]
    assert group_names.count("getSharedPreferences(") == 1
    assert 'getSharedPreferences("v1-group-names", Context.MODE_PRIVATE)' in group_names
    # I-542 adds the group's members as the device last listed them (name, administrator or not, sender tag), so the
    # chat can name its senders while the device is away. The store stays out of backup and device transfer.
    assert re.findall(r'getString\("([^"\n]+)"', group_names) == ["name-", "members-", "members-"]
    assert re.findall(r'putString\("([^"\n]+)"', group_names) == ["name-", "members-"]
    # The second one reads a kept member's row (I-542), not the store.
    assert re.findall(r'(\w+)\.getBoolean\(([^,)\n]+)', group_names) == [("preferences", "role"), ("row", "1")]
    assert re.findall(r'putBoolean\("([^"\n]+)"', group_names) == ["admin-"]
    for forbidden in ("getStringSet(", "putStringSet(", "getLong(", "putLong(",
                      "getInt(", "putInt(", "getFloat(", "putFloat("):
        assert forbidden not in group_names
    read_mark = production_by_path[read_mark_path]
    assert read_mark.count("getSharedPreferences(") == 1
    assert 'getSharedPreferences("v1-conversation-read", Context.MODE_PRIVATE)' in read_mark
    assert re.findall(r'getLong\("([^"\n]+)"', read_mark) == ["paired-seen-through"]
    assert re.findall(r'putLong\("([^"\n]+)"', read_mark) == ["paired-seen-through"]
    for forbidden in ("getString(", "putString(", "getStringSet(", "putStringSet(",
                      "getInt(", "putInt(", "getFloat(", "putFloat(", "getBoolean(", "putBoolean("):
        assert forbidden not in read_mark
    display = production_by_path[display_path]
    assert display.count("getSharedPreferences(") == 1
    assert 'getSharedPreferences("v1-app-settings", Context.MODE_PRIVATE)' in display
    # D-274 / D-339: the look (dark or light) and the app version the logo screen last finished for
    # (so an update says "Updated to") are the only other keys; no first-open chooser state.
    assert re.findall(r'getBoolean\("([^"\n]+)"', display) == ["show-build-label"]
    assert re.findall(r'putBoolean\("([^"\n]+)"', display) == ["show-build-label"]
    # OT-0775 (I-640): whether the practice is still offered after an update, and which hints were read.
    # OT-0776 (D-560): how a call for assistance is sent.
    assert re.findall(r'getString\("([^"\n]+)"', display) == ["look", "last-version-run", "practice-offer", "tips-done", "urgent-way"]
    assert re.findall(r'putString\("([^"\n]+)"', display) == ["look", "last-version-run", "practice-offer", "tips-done", "urgent-way"]
    for forbidden in ("getStringSet(", "putStringSet(",
                      "getLong(", "putLong(", "getInt(", "putInt(", "getFloat(", "putFloat("):
        assert forbidden not in display

    assert all("v1-pending-setup" not in source for source in production_by_path.values())
    assert package / "V1SetupDraft.kt" not in production_by_path
    assert package / "V1SetupDraftScreen.kt" not in production_by_path

    templates = production_by_path[templates_path]
    assert templates.count("getSharedPreferences(") == 1
    assert 'getSharedPreferences("v1-local-templates", 0)' in templates
    assert re.findall(r'preferences\.getString\("([^"\n]+)"', templates) == ["template-$index"]
    assert re.findall(r'\.putString\("([^"\n]+)"', templates) == ["template-$index"]
    assert "(0 until V1QuickMessages.MAX_CUSTOM)" in templates
    assert "V1QuickMessages::normalize" in templates
    assert "persist(V1QuickMessages" in templates
    quick_model = production_by_path[package / "V1QuickMessages.kt"]
    assert "const val MAX_CUSTOM = 12" in quick_model
    assert "const val MAX_CHARS = 160" in quick_model
    for source in (templates,):
        for forbidden in ("putLong(", "putInt(", "putBoolean(", "putFloat(", "putStringSet(",
                          "receipt_bits", "issued_at_epoch_millis", "expires_at_epoch_millis"):
            assert forbidden not in source

    # Support and operation-log attachments share the reviewed bounded cache and
    # the same narrow FileProvider path. The rotating history stays app-private.
    support = production_by_path[support_path]
    assert support.count("cacheDir") == 1
    assert 'File(context.cacheDir, "support-reports")' in support
    for required in ("V1SupportShareRetentionPolicy.plan", "File.createTempFile(",
                     "reportFile.writeText(report.text, Charsets.UTF_8)",
                     '"${context.packageName}.support-files"', "Intent.FLAG_GRANT_READ_URI_PERMISSION"):
        assert required in support
    retention = production_by_path[package / "V1SupportShareRetention.kt"]
    assert "V1_SUPPORT_SHARED_REPORT_MAX_FILES = 8" in retention
    assert "24L * 60L * 60L * 1_000L" in retention
    provider_paths = ET.parse(main / "res" / "xml" / "support_file_paths.xml").getroot()
    assert provider_paths.tag == "paths"
    assert len(list(provider_paths)) == 1
    assert provider_paths[0].tag == "cache-path"
    assert provider_paths[0].attrib == {"name": "support_reports", "path": "support-reports/"}
    android_ns = "{http://schemas.android.com/apk/res/android}"
    manifest_root = ET.parse(main / "AndroidManifest.xml").getroot()
    application = manifest_root.find("application")
    assert application is not None
    providers = application.findall("provider")
    assert len(providers) == 1
    assert providers[0].attrib == {
        android_ns + "name": "androidx.core.content.FileProvider",
        android_ns + "authorities": "${applicationId}.support-files",
        android_ns + "exported": "false",
        android_ns + "grantUriPermissions": "true",
    }
    metadata = list(providers[0])
    assert len(metadata) == 1 and metadata[0].tag == "meta-data"
    assert metadata[0].attrib == {
        android_ns + "name": "android.support.FILE_PROVIDER_PATHS",
        android_ns + "resource": "@xml/support_file_paths",
    }
    forbidden_file_class = re.compile(r"java\.io\.File(?!NotFoundException\b)")
    assert forbidden_file_class.search("import java.io.File") is not None
    assert forbidden_file_class.search("import java.io.FileInputStream") is not None
    assert forbidden_file_class.search("import java.io.FileNotFoundException") is None
    history_path = package / "MeshTrailOperationLog.kt"
    history_owner_path = package / "MeshTrailOperationLogging.kt"
    history = production_by_path[history_path]
    history_owner = production_by_path[history_owner_path]
    # OT-0664: the size comes from the build variant; a release keeps 32 KiB segments and a 128 KiB attachment.
    assert 'SEGMENT_BYTES = OPERATION_LOG_SEGMENT_BYTES' in history
    variant = Path("kotlin/io/github/nbjelanovic/otclient/V1TextTraceVariant.kt")
    release_trace = (main.parent / "release" / variant).read_text(encoding="utf-8")
    assert "OPERATION_LOG_SEGMENT_BYTES = 32 * 1024\n" in release_trace
    assert "OPERATION_LOG_ATTACHMENT_MAX_BYTES = 128 * 1024\n" in release_trace
    # A release has no text trace, so it never writes a text's states to the log or tells another app.
    assert release_trace.rstrip().endswith("openTextTrace(log: (String) -> Unit): V1TextTrace? = null")
    assert history_owner.count("MeshTrailLogKind.TEXT_STATE") == 1
    # Nothing outside src/debug names the walk logger (the V1-Test build doesn't either).
    source_root = main.parent
    named = {
        path.relative_to(source_root).parts[0]
        for path in source_root.rglob("*")
        if path.suffix in {".kt", ".java", ".xml"} and "walklogger" in path.read_text(encoding="utf-8").lower()
    }
    assert named <= {"debug", "testDebug"}, named
    assert "debug" in named
    assert 'require(segmentBytes in 128..SEGMENT_BYTES)' in history
    assert 'ByteArray(segmentBytes + 1)' in history
    assert re.findall(r'File\(directory, "([^"]+)"\)', history) == [
        "previous.log", "current.log", "readings-previous.log", "readings-current.log",
    ]
    # I-504: board readings have two smaller files of their own beside the events, in the same private folder.
    assert 'readingSegmentBytes = (segmentBytes / 2).coerceAtLeast(128)' in history
    assert 'shape.matches(value)' in history and 'checksum(row.substringBeforeLast' in history
    assert 'ArrayBlockingQueue(128)' in history_owner
    assert 'context.noBackupFilesDir.resolve("meshtrail-operation-log")' in history_owner
    assert 'variant?.onState(state)' in history_owner and 'variant?.close()' in history_owner
    outbox_path = package / "AndroidV1TextOutboxStorage.kt"
    # D-271 (DESIGN.md 5.1): the phone's contact memory, one private file not backed up. It holds boards'
    # public identity keys and the devices' own names (D-287; no Verified, D-289); never a secret or a message.
    contacts_path = package / "V1Contacts.kt"
    contacts = production_by_path[contacts_path]
    # I-336, I-337 (D-290, D-285 item 7): beside it, in the same folder and through the same atomic write, one
    # more private file: the person's nicknames for contacts and the chats they muted, by public identity key.
    assert 'const val PREFS_NAME = "v1-contact-prefs"' in contacts
    assert "AtomicFile(file.baseFile.resolveSibling(PREFS_NAME))" in contacts
    contact_prefs = production_by_path[package / "V1ContactPrefs.kt"]
    assert 'HEADER = "MTP1"' in contact_prefs
    assert "const val MAX_ENTRIES = 512" in contact_prefs
    # A file it cannot read whole is kept aside ("v1-contacts.kept1" to "kept4", one copy per different file)
    # and never written over.
    assert 'const val FILE_NAME = "v1-contacts"' in contacts
    assert 'const val KEPT_NAME = "v1-contacts.kept"' in contacts
    assert "AtomicFile(file.baseFile.resolveSibling(KEPT_NAME + it))" in contacts
    assert "const val KEPT_COPIES = 4" in contacts
    assert contacts.count("startWrite()") == 1
    assert re.findall(r"stream\.write\(([^\n]+)\)", contacts) == ["bytes"]
    outbox = production_by_path[outbox_path]
    # This store holds real message bodies. Only authenticated ciphertext may
    # reach its one private file. The Keystore alias is local to the app.
    for required in (
        'const val KEYSTORE = "AndroidKeyStore"',
        'const val TRANSFORMATION = "AES/GCM/NoPadding"',
        "cipher.init(Cipher.ENCRYPT_MODE, key)",
        "cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(",
        "val bytes = byteArrayOf(FILE_VERSION) + cipher.iv + cipher.doFinal(cleartext)",
        "val output = file.startWrite()",
        "readFile().contentEquals(bytes)",
    ):
        assert required in outbox
    assert re.findall(r"output\.write\(([^\n]+)\)", outbox) == ["bytes"]
    assert outbox.count("file.startWrite()") == 1
    # I-236: the chats outside a group (history, and sent texts the other phone has not
    # collected yet) are kept across an app restart. They are message bodies too, so their
    # one private file follows the same rule as the outbox: authenticated ciphertext only,
    # under an app key of its own, never in a backup.
    # I-504: group chats are kept the same way. Both go through one class, which holds the only write.
    sealed = production_by_path[package / "AndroidV1SealedFile.kt"]
    for required in (
        'const val KEYSTORE = "AndroidKeyStore"',
        'const val TRANSFORMATION = "AES/GCM/NoPadding"',
        "AtomicFile(context.noBackupFilesDir.resolve(fileName))",
        "cipher.init(Cipher.ENCRYPT_MODE, key)",
        "cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(",
        "val bytes = byteArrayOf(FILE_VERSION) + cipher.iv + cipher.doFinal(cleartext)",
        "val output = file.startWrite()",
        "readFile(file).contentEquals(bytes)",
    ):
        assert required in sealed, required
    assert re.findall(r"output\.write\(([^\n]+)\)", sealed) == ["bytes"]
    assert sealed.count("file.startWrite()") == 1
    # #467 review: an unreadable file is moved aside to exactly one sibling before a new
    # save, as its raw bytes (ciphertext, never decrypted); nothing else is written there.
    assert 'private val badName = "$fileName.bad"' in sealed
    assert "AtomicFile(file.baseFile.resolveSibling(badName))" in sealed
    assert re.findall(r"aside\.write\(([^\n]+)\)", sealed) == ["raw"]
    assert sealed.count("bad.startWrite()") == 1
    # Each store names its own file and its own key, and writes nothing itself.
    for kind, name in (("Direct", "v1-direct-chats"), ("Group", "v1-group-chats")):
        store = production_by_path[package / f"AndroidV1{kind}ChatStorage.kt"]
        assert (f'AndroidV1SealedFile(context, "{name}.bin", "{name}", '
                f"V1{kind}ChatSnapshotCodec.MAX_BYTES)") in store
        for forbidden in ("startWrite", ".write(", "AtomicFile", "java.io", "getSharedPreferences"):
            assert forbidden not in store, forbidden
    # D-333 (owner, 2026-12-18; I-380): a Stop sharing that waits for the device survives an app or phone restart.
    # One private file, not backed up, holding only the waiting Stops: which other device (its public identity key)
    # or group, and the chat or group ID. Never a position, message or other location data.
    pending_stops_path = package / "V1PendingStops.kt"
    pending_stops = production_by_path[pending_stops_path]
    for required in (
        'const val FILE_NAME = "v1-pending-stops"',
        'const val HEADER = "MTS1"',
        'const val PREVIOUS_NAME = "v1-pending-stops.previous"',
        "file.baseFile.resolveSibling(PREVIOUS_NAME)",
        "const val MAX_BYTES = 8 * 1024L",
        "const val MAX_STOPS = 64",
        "fun line() = \"${kind.name}:${peer ?: \"-\"}:$scopeId\"",
    ):
        assert required in pending_stops, required
    assert re.findall(r"stream\.write\(([^\n]+)\)", pending_stops) == ["bytes"]
    assert pending_stops.count("file.startWrite()") == 1
    for forbidden in ("latitude", "longitude", "Latitude", "PhoneLocationFix", "text.text", "V1DirectMessage"):
        assert forbidden not in pending_stops, forbidden
    # D-346 (owner, 2026-12-20; I-431): whom this phone shares its location with, so a new chat with that person
    # shares again by itself. One private file, not backed up, holding only the other device's public identity key
    # and the on flag. Never a position, message, name or other location data.
    shared_people_path = package / "V1RememberedSharing.kt"
    shared_people = production_by_path[shared_people_path]
    for required in (
        'const val FILE_NAME = "v1-shared-people"',
        'const val HEADER = "MTP1"',
        'const val PREVIOUS_NAME = "v1-shared-people.previous"',
        "file.baseFile.resolveSibling(PREVIOUS_NAME)",
        "const val MAX_BYTES = 8 * 1024L",
        "const val MAX_PEOPLE = 64",
        'storage?.save(people.map { "$it:1" }.toSet())',
    ):
        assert required in shared_people, required
    assert re.findall(r"stream\.write\(([^\n]+)\)", shared_people) == ["bytes"]
    assert shared_people.count("file.startWrite()") == 1
    for forbidden in ("latitude", "longitude", "Latitude", "PhoneLocationFix", "text.text", "V1DirectMessage",
                      "deviceName", "alias"):
        assert forbidden not in shared_people, forbidden
    for path, source in production_by_path.items():
        if path not in (support_path, history_path):
            assert forbidden_file_class.search(source) is None
        if path != support_path:
            assert "cacheDir" not in source
        if path in (package / "AndroidV1InboxStorage.kt", outbox_path, contacts_path,
                    pending_stops_path, shared_people_path):
            assert source.count("noBackupFilesDir") == 1
            assert "AtomicFile(context.noBackupFilesDir.resolve(FILE_NAME))" in source
        elif path == package / "AndroidV1SealedFile.kt":
            # Its two owners name the file (checked above).
            assert source.count("noBackupFilesDir") == 1
        elif path != history_owner_path:
            assert "noBackupFilesDir" not in source
    # Admit the actual private store and its bounded data, not occurrences of a
    # type name (including explanatory comments). The verified-reset marker is
    # navigation state, never a persisted peer, PIN, key or authorization proof.
    assert re.findall(r'context\.getSharedPreferences\(([^\n]+)\)', gatt_facade) == [
        "PREFERENCES_NAME, Context.MODE_PRIVATE"
    ]
    receipt_store = gatt_facade[
        gatt_facade.index("internal class AndroidFactoryResetReceiptStore("):
        gatt_facade.index("class AndroidBluetoothGattFacade(")
    ]
    assert set(re.findall(r'const val (\w+_KEY) = "([^"]+)"', receipt_store)) == {
        ("RECEIPT_KEY", "receipt_bits"),
        ("ISSUED_AT_KEY", "issued_at_epoch_millis"),
        ("EXPIRY_KEY", "expires_at_epoch_millis"),
        ("FRESH_SETUP_KEY", "verified_reset_requires_fresh_setup"),
    }
    assert set(re.findall(r'(\w+_KEY)\s+to\s+', receipt_store)) == {
        "RECEIPT_KEY", "ISSUED_AT_KEY", "EXPIRY_KEY", "FRESH_SETUP_KEY"
    }
    for forbidden in ("putString(", "putStringSet(", "putInt(", "putBoolean(", "putFloat("):
        assert forbidden not in gatt_facade
    for required in (
        "import android.content.SharedPreferences",
        "private class SharedPreferencesFactoryResetReceiptStorage(",
        "private val preferences: SharedPreferences,",
        "SharedPreferencesFactoryResetReceiptStorage(",
        "context.getSharedPreferences(PREFERENCES_NAME, Context.MODE_PRIVATE)",
        "values.forEach { (key, value) -> editor.putLong(key, value) }",
        "keys.forEach(editor::remove)",
        "return editor.commit()",
        'PREFERENCES_NAME = "trail_pending_factory_reset_receipt_v1"',
        'RECEIPT_KEY = "receipt_bits"',
        'ISSUED_AT_KEY = "issued_at_epoch_millis"',
        'EXPIRY_KEY = "expires_at_epoch_millis"',
        "if (receipt == 0uL || load() != receipt) return false",
        "mapOf(FRESH_SETUP_KEY to 1L)",
        "setOf(RECEIPT_KEY, ISSUED_AT_KEY, EXPIRY_KEY)",
        "removeKeys.forEach(editor::remove)",
        "storage.remove(setOf(FRESH_SETUP_KEY))",
        "ANDROID_FACTORY_RESET_RECEIPT_TTL_MILLIS = 120_000L",
    ):
        assert required in gatt_facade
    for forbidden in (
        "android.util.Log",
        "Timber.",
        "println(",
        "DataStore",
        "RoomDatabase",
        "SQLiteDatabase",
        "filesDir",
        "getExternalFilesDir",
        "java.net.",
        "okhttp3.",
        "retrofit2.",
    ):
        assert forbidden not in production_sources

    notification_contract = (
        main
        / "kotlin"
        / "io"
        / "github"
        / "nbjelanovic"
        / "otclient"
        / "ConnectedDeviceServiceContract.kt"
    ).read_text(encoding="utf-8")
    assert (
        'CONNECTED_DEVICE_NOTIFICATION_TEXT = "MeshTrail is running in the background."'
        in notification_contract
    )


def test_ot087_release_variant_and_artifact_gate_are_explicit() -> None:
    build = (ROOT / "android" / "app" / "build.gradle.kts").read_text(
        encoding="utf-8"
    )
    foundation = (ROOT / "android" / "Test-AndroidFoundation.ps1").read_text(
        encoding="utf-8"
    )
    inspector = (
        ROOT / "android" / "Test-AndroidUnsignedReleaseArtifact.ps1"
    ).read_text(encoding="utf-8")

    release = re.search(
        r'getByName\("release"\)\s*\{(?P<body>.*?)\n\s*\}',
        build,
        re.DOTALL,
    )
    assert release is not None
    release_body = release.group("body")
    assert "isDebuggable = false" in release_body
    assert "isJniDebuggable = false" in release_body
    assert "isMinifyEnabled = false" in release_body
    assert "signingConfig = null" in release_body
    assert 'versionNameSuffix = "-dev"' in build

    for task in (
        ":app:testReleaseUnitTest",
        ":app:lintRelease",
        ":app:assembleRelease",
    ):
        assert task in foundation
    assert "Test-AndroidUnsignedReleaseArtifact.ps1" in foundation
    assert "$apksigner verify --verbose" in inspector
    assert "$apksigner sign " not in inspector
    assert "uses-permission(?:-sdk-[0-9]+)?" in inspector
    assert "256MB" in inspector
    assert "64MB" in inspector
    assert "$cloudRules" in inspector
    assert "$transferRules" in inspector
    assert "OT087_SIGNATURE=UNSIGNED" in inspector
    assert "OT087_TEMP_CLEANUP=PASS" in inspector
    assert inspector.rstrip().endswith("exit 0")

    common_test = (
        ROOT
        / "android"
        / "app"
        / "src"
        / "test"
        / "kotlin"
        / "io"
        / "github"
        / "nbjelanovic"
        / "otclient"
        / "PublicLinkAutomaticTerminationPolicyTest.kt"
    )
    debug_test = (
        ROOT
        / "android"
        / "app"
        / "src"
        / "testDebug"
        / "kotlin"
        / "io"
        / "github"
        / "nbjelanovic"
        / "otclient"
        / "PublicLinkAutomaticTerminationPolicyTest.kt"
    )
    assert not common_test.exists()
    assert debug_test.is_file()


def test_ot085_test_only_components_are_explicitly_forbidden() -> None:
    components = plan()["artifact_policy"]["forbidden_release_components"]
    assert components == [
        "io.github.nbjelanovic.otclient.PublicLinkAutomaticTerminationPolicy",
        "io.github.nbjelanovic.otclient.PublicLinkProbeInstrumentation",
    ]
    value = plan()
    value["artifact_policy"]["forbidden_release_components"] = components[1:]
    expect_error(value, "forbidden_release_components")


def test_privacy_and_execution_authority_cannot_be_relaxed() -> None:
    value = plan()
    value["privacy"]["device_identifiers_included"] = True
    expect_error(value, "must be false")
    value = plan()
    value["execution_authority"]["store_upload"] = True
    expect_error(value, "must be false")
    value = plan()
    value["execution_authority"]["device_install"] = True
    expect_error(value, "must be false")


def test_private_fields_and_values_are_rejected_without_echo() -> None:
    value = plan()
    value["signing"]["private_key"] = "not-public"
    expect_error(value, "prohibited field name")
    value = plan()
    value["release_identity"]["public_name"] = "captured on COM44"
    try:
        admission.validate_plan(value)
    except admission.AdmissionError as exc:
        assert "COM44" not in str(exc)
    else:
        raise AssertionError("private transport value should fail")


def test_cli_reports_blocked_plan_and_invalid_input_deterministically() -> None:
    command = [
        sys.executable,
        str(ROOT / "tools" / "android_release_admission.py"),
        "validate-plan",
        "--input",
        str(PLAN_PATH),
    ]
    first = subprocess.run(command, check=False, capture_output=True, text=True)
    second = subprocess.run(command, check=False, capture_output=True, text=True)
    assert first.returncode == 0
    assert first.stdout == second.stdout
    assert (
        json.loads(first.stdout)["plan_status"]
        == "PLAN-ACCEPTED-EXECUTION-BLOCKED"
    )
    with tempfile.TemporaryDirectory() as directory:
        bad = Path(directory) / "bad.json"
        bad.write_text("{}\n", encoding="utf-8")
        failed = subprocess.run(
            command[:-1] + [str(bad)],
            check=False,
            capture_output=True,
            text=True,
        )
        assert failed.returncode == 2
        assert json.loads(failed.stderr)["plan_status"] == "PLAN-INVALID"

        private_field = "\\".join(("C:", "Users", "private-owner", "COM44"))
        private_plan = plan()
        private_plan[private_field] = False
        private_input = Path(directory) / "private-field.json"
        private_input.write_text(
            json.dumps(private_plan) + "\n", encoding="utf-8"
        )
        private_failed = subprocess.run(
            command[:-1] + [str(private_input)],
            check=False,
            capture_output=True,
            text=True,
        )
        assert private_failed.returncode == 2
        assert private_field not in private_failed.stderr
        assert "private-owner" not in private_failed.stderr
        assert "COM44" not in private_failed.stderr

        ancestor_field = "unknown_ancestor_marker"
        private_value = f"captured on {'COM'}{44}"
        ancestor_plan = plan()
        ancestor_plan[ancestor_field] = {"child": private_value}
        ancestor_input = Path(directory) / "private-child.json"
        ancestor_input.write_text(
            json.dumps(ancestor_plan) + "\n", encoding="utf-8"
        )
        ancestor_failed = subprocess.run(
            command[:-1] + [str(ancestor_input)],
            check=False,
            capture_output=True,
            text=True,
        )
        assert ancestor_failed.returncode == 2
        assert ancestor_field not in ancestor_failed.stderr
        assert private_value not in ancestor_failed.stderr
        assert "COM44" not in ancestor_failed.stderr


def test_load_is_bounded_duplicate_safe_utf8_and_sanitized() -> None:
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        cases = {
            "private-COM44-duplicate.json": b'{"schema":"OTAR0","schema":"OTAR0"}',
            "private-COM44-utf8.json": b"\xff\xfe",
            "private-COM44-large.json": b" " * (admission.MAX_PLAN_BYTES + 1),
        }
        for name, encoded in cases.items():
            path = root / name
            path.write_bytes(encoded)
            try:
                admission.load_plan(path)
            except admission.AdmissionError as exc:
                message = str(exc)
                assert "COM44" not in message
                assert str(root) not in message
            else:
                raise AssertionError(f"{name} should have failed")

        deep = root / "private-COM44-deep.json"
        deep.write_text("[" * 2000 + "0" + "]" * 2000, encoding="utf-8")
        assert deep.stat().st_size <= admission.MAX_PLAN_BYTES
        try:
            admission.load_plan(deep)
        except admission.AdmissionError as exc:
            assert str(exc) == (
                "plan JSON is malformed or contains duplicate fields"
            )
            assert "COM44" not in str(exc)
            assert str(root) not in str(exc)
        else:
            raise AssertionError("deeply nested plan should have failed")

        missing = root / "private-COM44-missing.json"
        try:
            admission.load_plan(missing)
        except admission.AdmissionError as exc:
            assert str(exc) == "plan JSON could not be read"
            assert "COM44" not in str(exc)
            assert str(root) not in str(exc)
        else:
            raise AssertionError("missing plan should have failed")

        command = [
            sys.executable,
            str(ROOT / "tools" / "android_release_admission.py"),
            "validate-plan",
            "--input",
            str(missing),
        ]
        failed = subprocess.run(
            command, check=False, capture_output=True, text=True
        )
        assert failed.returncode == 2
        assert "COM44" not in failed.stderr
        assert str(root) not in failed.stderr

        deep_failed = subprocess.run(
            command[:-1] + [str(deep)],
            check=False,
            capture_output=True,
            text=True,
        )
        assert deep_failed.returncode == 2
        deep_report = json.loads(deep_failed.stderr)
        assert deep_report["plan_status"] == "PLAN-INVALID"
        assert deep_report["error"] == (
            "plan JSON is malformed or contains duplicate fields"
        )
        assert "Traceback" not in deep_failed.stderr
        assert "COM44" not in deep_failed.stderr
        assert str(root) not in deep_failed.stderr


def test_validator_has_no_execution_or_output_creation_surface() -> None:
    source = (ROOT / "tools" / "android_release_admission.py").read_text(
        encoding="utf-8"
    )
    tree = ast.parse(source)
    imports = {
        alias.name.split(".")[0]
        for node in ast.walk(tree)
        if isinstance(node, ast.Import)
        for alias in node.names
    }
    imports.update(
        node.module.split(".")[0]
        for node in ast.walk(tree)
        if isinstance(node, ast.ImportFrom) and node.module
    )
    assert imports <= {
        "__future__",
        "argparse",
        "hashlib",
        "json",
        "pathlib",
        "re",
        "sys",
        "typing",
    }
    for forbidden in (
        "subprocess",
        "socket",
        "requests",
        "urllib",
        "write_text",
        "write_bytes",
        "adb",
        "apksigner",
        "keytool",
    ):
        assert forbidden not in source


def main() -> None:
    tests = [
        test_checked_in_plan_is_accepted_but_execution_blocked,
        test_canonical_digest_is_key_order_independent,
        test_exact_shape_rejects_missing_and_extra_fields,
        test_release_baseline_and_version_coherence_fail_closed,
        test_private_sideload_scope_is_frozen_without_store_authority,
        test_signing_shape_and_custody_fail_closed,
        test_blocker_list_must_be_exact_sorted_and_current,
        test_operational_policy_is_exact_candidate_bound_and_approved,
        test_ot089_two_phone_scope_supersedes_the_historical_four_phone_plan,
        test_ot088_canonical_digest_remains_historical_evidence,
        test_operational_policy_shape_binding_and_content_drift_fail_closed,
        test_each_policy_false_approval_derives_one_exact_blocker,
        test_synthetic_ready_plan_is_not_release_acceptance_or_authority,
        test_permission_checklist_platform_and_policy_drift_fail_closed,
        test_plan_baseline_matches_android_source,
        test_ot088_source_privacy_boundary_is_explicit,
        test_ot087_release_variant_and_artifact_gate_are_explicit,
        test_ot085_test_only_components_are_explicitly_forbidden,
        test_privacy_and_execution_authority_cannot_be_relaxed,
        test_private_fields_and_values_are_rejected_without_echo,
        test_cli_reports_blocked_plan_and_invalid_input_deterministically,
        test_load_is_bounded_duplicate_safe_utf8_and_sanitized,
        test_validator_has_no_execution_or_output_creation_surface,
    ]
    for test in tests:
        test()
    print(
        f"PASS: {len(tests)} Android operational-release admission scenario groups"
    )


if __name__ == "__main__":
    main()
