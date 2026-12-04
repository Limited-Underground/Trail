#!/usr/bin/env python3
"""Fail-closed source checks for the Heltec V4.3 radio-off build-only target (D-142, I-085)."""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware" / "targets" / "heltec_v43_radio_off"
PROJECT_CMAKE = TARGET / "CMakeLists.txt"
MAIN_CMAKE = TARGET / "main" / "CMakeLists.txt"
APP_MAIN = TARGET / "main" / "app_main.cpp"
SDKCONFIG = TARGET / "sdkconfig.defaults"
BOARD = TARGET / "board" / "heltec_v43_board.h"
ESP_PORT = TARGET / "board" / "heltec_v43_radio_hold_esp.h"
BOOT_HOOK = TARGET / "bootloader_components" / "radio_hold_boot" / "radio_hold_boot.c"
BOOT_CMAKE = TARGET / "bootloader_components" / "radio_hold_boot" / "CMakeLists.txt"
HELTEC_CMAKE = ROOT / "firmware" / "targets" / "heltec_v4_bench" / "main" / "CMakeLists.txt"
HOOK_CONFIG = ROOT / ".claude" / "hooks" / "firmwright" / "config.json"
DEVICE_RECORDS = ROOT / "docs" / "firmwright" / "devices" / "heltec-v4.3"

FAILURES: list[str] = []


def check(condition: bool, message: str) -> None:
    if not condition:
        FAILURES.append(message)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return re.sub(r"(?m)^\s*#(?!include|define|if|endif|else|ifdef|ifndef).*$", "", text)


def cmake_code(text: str) -> str:
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


def shared_sources(cmake: Path) -> list[str]:
    text = cmake.read_text(encoding="utf-8")
    block = text[text.index("idf_component_register("):text.index("INCLUDE_DIRS")]
    return re.findall(r'"\$\{OPENTRAIL_COMPONENT_ROOT\}/([^"]+)"', block)


def test_shared_sources_match_heltec_default_build() -> None:
    expected = shared_sources(HELTEC_CMAKE)
    actual = shared_sources(MAIN_CMAKE)
    check(len(expected) > 30, "could not read the Heltec V4 shared source list")
    check(actual == expected,
          "V4.3 shared sources must equal the Heltec V4 default build's shared component sources, in order")
    text = MAIN_CMAKE.read_text(encoding="utf-8")
    block = text[text.index("idf_component_register("):text.index("INCLUDE_DIRS")]
    local = [s for s in re.findall(r'"([^"$]+\.(?:c|cpp))"', block)]
    check(local == ["app_main.cpp"], "app_main.cpp must be the only target source")
    for source in actual:
        check((ROOT / "firmware" / "components" / source).is_file(), f"missing shared source {source}")


def test_nothing_radio_is_built() -> None:
    main_cmake = cmake_code(MAIN_CMAKE.read_text(encoding="utf-8"))
    for forbidden in ("bt", "esp_wifi", "jgromes__radiolib", "esp_driver_spi", "espressif__libsodium", "nvs_flash"):
        check(re.search(rf"\b{re.escape(forbidden)}\b", main_cmake.split("PRIV_REQUIRES", 1)[-1]) is None,
              f"main component must not require {forbidden}")
    check(not (TARGET / "main" / "idf_component.yml").exists(), "no component manifest: nothing is fetched (no RadioLib)")
    check(not (TARGET / "dependencies.lock").exists(), "no managed dependencies")
    sdk = SDKCONFIG.read_text(encoding="utf-8")
    check(re.search(r"^CONFIG_BT_ENABLED=n$", sdk, flags=re.M) is not None, "Bluetooth must be disabled")
    check(re.search(r"^CONFIG_ESP_MAIN_TASK_STACK_SIZE=(\d+)$", sdk, flags=re.M) is not None and
          int(re.search(r"^CONFIG_ESP_MAIN_TASK_STACK_SIZE=(\d+)$", sdk, flags=re.M).group(1)) >= 16384,
          "main-task stack floor 16384 (L-07)")
    check('CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="../heltec_v4_bench/partitions.csv"' in sdk,
          "same partition layout as the Heltec V4 builds")
    app = strip_comments(APP_MAIN.read_text(encoding="utf-8"))
    for forbidden in ("esp_wifi", "esp_bt", "nimble", "ble_", "RadioLib", "SX126", "spi_bus_initialize",
                      "spi_bus_add_device", "esp_phy", "uart_driver_install"):
        check(re.search(rf"\b{re.escape(forbidden)}", app, flags=re.I) is None,
              f"app_main.cpp must not use {forbidden}")
    # The application may touch the radio pins only through the hold.
    for name in ("PA_CSD", "PA_CTX", "VFEM_CTRL", "LORA_RST", "LORA_NSS", "LORA_SCK", "LORA_MOSI",
                 "LORA_MISO", "LORA_BUSY", "LORA_DIO1"):
        check(f"HV43_GPIO_{name}" not in app, f"app_main.cpp must not use HV43_GPIO_{name} directly")
    for raw in ("GPIO_NUM_2", "GPIO_NUM_5", "GPIO_NUM_7", "GPIO_NUM_12", "GPIO_NUM_46"):
        check(raw not in app, f"app_main.cpp must not name {raw}")
    # Every GPIO the app configures itself is the display supply switch, so a
    # raw `1ULL << 7` (or any other pin) cannot slip into a gpio_config.
    masks = re.findall(r"pin_bit_mask\s*=\s*([^;]+);", app)
    check(len(masks) >= 1, "app_main.cpp configures the Vext pin through pin_bit_mask")
    for mask in masks:
        check(re.fullmatch(r"1ULL\s*<<\s*HV43_GPIO_VEXT_CTRL", mask.strip()) is not None,
              f"pin_bit_mask must be exactly 1ULL << HV43_GPIO_VEXT_CTRL, found: {mask.strip()}")
    for call in re.findall(r"gpio_set_level\(([^,]+),", app):
        check("HV43_GPIO_VEXT_CTRL" in call, f"gpio_set_level only on the Vext pin, found: {call.strip()}")
    check("rtc_gpio_hold_en" not in app and "gpio_hold_en" not in app,
          "the app must not latch pad holds (a later image would find the pads stuck)")


def test_hold_runs_first_everywhere() -> None:
    app = strip_comments(APP_MAIN.read_text(encoding="utf-8"))
    body = re.search(r'extern "C" void app_main\(void\)\s*\{\s*(.*?);', app, flags=re.S)
    check(body is not None and body.group(1).strip() == "hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr)",
          "the first statement of app_main must apply the radio hold")
    check("hv43_radio_hold_faults" in app, "the self-check and heartbeat must read the hold back")
    hook = strip_comments(BOOT_HOOK.read_text(encoding="utf-8"))
    before = re.search(r"void bootloader_before_init\(void\)\s*\{(.*?)\}", hook, flags=re.S)
    check(before is not None and before.group(1).strip() == "hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, 0);",
          "bootloader_before_init must only apply the radio hold")
    check("void bootloader_hooks_include(void)" in hook, "the hook file must define bootloader_hooks_include")
    check("-u bootloader_hooks_include" in BOOT_CMAKE.read_text(encoding="utf-8"),
          "the bootloader link must keep the hook (-u bootloader_hooks_include)")
    port = strip_comments(ESP_PORT.read_text(encoding="utf-8"))
    # Only the four hold pins have an IO MUX register in the port; any other pin is refused.
    muxes = re.findall(r"case (HV43_GPIO_\w+): return PERIPHS_IO_MUX_GPIO(\d+)_U;", port)
    check(sorted(muxes) == sorted([("HV43_GPIO_PA_CSD", "2"), ("HV43_GPIO_PA_CTX", "5"),
                                   ("HV43_GPIO_VFEM_CTRL", "7"), ("HV43_GPIO_LORA_RST", "12")]),
          "the register port supports exactly the four hold pins, each with its own IO MUX register")
    check(re.search(r"default: return 0;", port) is not None, "the register port refuses any other pin")
    board = strip_comments(BOARD.read_text(encoding="utf-8"))
    apply_body = re.search(r"hv43_radio_hold_apply\(.*?\{(.*?)\n\}", board, flags=re.S)
    check(apply_body is not None, "the board header must define hv43_radio_hold_apply")
    if apply_body:
        release = apply_body.group(1).find("release_hold")
        latch = apply_body.group(1).find("set_latch")
        output = apply_body.group(1).find("enable_output")
        check(0 <= release < latch < output,
              "the hold releases any RTC pad hold, then presets the latch, then enables the output")
    # The register port clears the RTC pad hold and the RTC mux for each hold pin.
    release = re.search(r"hv43_esp_release_hold\(.*?\{(.*?)\n\}", port, flags=re.S)
    check(release is not None and "CLEAR_PERI_REG_MASK(RTC_CNTL_PAD_HOLD_REG" in release.group(1)
          and "BIT(19)" in release.group(1), "the register port must clear the pad hold and the RTC mux")
    holds = re.findall(r"case (HV43_GPIO_\w+): return RTC_CNTL_TOUCH_PAD(\d+)_HOLD_M;", port)
    check(sorted(holds) == sorted([("HV43_GPIO_PA_CSD", "2"), ("HV43_GPIO_PA_CTX", "5"),
                                   ("HV43_GPIO_VFEM_CTRL", "7"), ("HV43_GPIO_LORA_RST", "12")]),
          "each hold pin's RTC pad hold bit is its own GPIO number")


def test_upload_refused() -> None:
    text = cmake_code(PROJECT_CMAKE.read_text(encoding="utf-8"))
    check(re.search(r"add_custom_target\(v43_upload_refused\b", text) is not None, "a refusing target must exist")
    refusal = text[text.index("add_custom_target(v43_upload_refused"):]
    check("-E false" in refusal.split(")", 1)[0] + refusal, "the refusal must fail")
    loop = re.search(r"foreach\(device_target IN ITEMS(.*?)\)", text, flags=re.S)
    check(loop is not None, "flash targets must be listed")
    if loop:
        names = loop.group(1).split()
        for required in ("flash", "app-flash", "bootloader-flash", "partition-table-flash", "otadata-flash",
                         "erase-flash", "erase_flash", "erase-otadata", "encrypted-flash", "encrypted-app-flash"):
            check(required in names, f"{required} must be refused")
    check("add_dependencies(${device_target} v43_upload_refused)" in text, "each flash target must depend on the refusal")
    for switch in ("OPENTRAIL_LORA_LINK_TEST", "OPENTRAIL_LORA_F7_TEXT_TEST", "OPENTRAIL_CONFIRMATION_EVALUATION",
                   "OPENTRAIL_V1_PRODUCTION"):
        check(switch in text, f"{switch} must be refused")
    check("CONFIG_BT_ENABLED" in text, "the project must refuse a Bluetooth configuration")


def test_firmwright_registration() -> None:
    config = json.loads(HOOK_CONFIG.read_text(encoding="utf-8"))
    devices = config["devices"]
    ids = [device["id"] for device in devices]
    check("heltec-v4.3" in ids, "the hook config must register heltec-v4.3")
    if "heltec-v4.3" in ids and "heltec-v4" in ids:
        check(ids.index("heltec-v4.3") < ids.index("heltec-v4"),
              "heltec-v4.3 must come before heltec-v4 (the first matching hint wins)")
        device = devices[ids.index("heltec-v4.3")]
        check("firmware/targets/heltec_v43_*" in device.get("paths", []), "V4.3 target files belong to heltec-v4.3")
        check(device.get("journal") == "docs/firmwright/devices/heltec-v4.3/JOURNAL.md", "V4.3 journal path")
        check(any(re.search(h, "heltec_v43_radio_off", re.I) for h in device.get("hints", [])),
              "a V4.3 build command must be assigned to heltec-v4.3")
        v42 = devices[ids.index("heltec-v4")]
        check(not any(re.search(h, "firmware/targets/heltec_v4_bench", re.I) for h in device.get("hints", [])),
              "V4.2 bench commands must not be assigned to heltec-v4.3")
        check(not any(p.rstrip("*").startswith("firmware/targets/heltec_v43") for p in v42.get("paths", [])),
              "the V4.2 device must not claim V4.3 files")
    for name in ("JOURNAL.md", "PREMORTEM.md", "PINMAP.md"):
        check((DEVICE_RECORDS / name).is_file(), f"docs/firmwright/devices/heltec-v4.3/{name} must exist")


def main() -> int:
    for test in (test_shared_sources_match_heltec_default_build, test_nothing_radio_is_built,
                 test_hold_runs_first_everywhere, test_upload_refused, test_firmwright_registration):
        test()
    if FAILURES:
        for failure in FAILURES:
            print(f"FAIL: {failure}")
        return 1
    print("heltec_v43_radio_off_target_tests: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
