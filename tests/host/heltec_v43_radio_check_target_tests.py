#!/usr/bin/env python3
"""Fail-closed source checks for the Heltec V4.3 radio check build-only target (board C; #385)."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware" / "targets" / "heltec_v43_radio_check"
RADIO_OFF = ROOT / "firmware" / "targets" / "heltec_v43_radio_off"
PROJECT_CMAKE = TARGET / "CMakeLists.txt"
MAIN_CMAKE = TARGET / "main" / "CMakeLists.txt"
APP_MAIN = TARGET / "main" / "app_main.cpp"
SDKCONFIG = TARGET / "sdkconfig.defaults"
RADIO = TARGET / "board" / "hv43_radio.hpp"
RADIO_ESP = TARGET / "board" / "hv43_radio_esp.hpp"
BOOT_LINK = TARGET / "bootloader_components" / "radio_hold_boot_link" / "CMakeLists.txt"
OFF_BOOT_HOOK = RADIO_OFF / "bootloader_components" / "radio_hold_boot" / "radio_hold_boot.c"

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


def test_build_contents() -> None:
    main_cmake = cmake_code(MAIN_CMAKE.read_text(encoding="utf-8"))
    requires = main_cmake.split("PRIV_REQUIRES", 1)[-1]
    for forbidden in ("bt", "esp_wifi", "esp_phy", "jgromes__radiolib", "espressif__libsodium", "nvs_flash"):
        check(re.search(rf"\b{re.escape(forbidden)}\b", requires) is None, f"main component must not require {forbidden}")
    check(not (TARGET / "main" / "idf_component.yml").exists(), "no component manifest: nothing is fetched (no RadioLib)")
    check(not (TARGET / "dependencies.lock").exists(), "no managed dependencies")
    sources = re.findall(r'"([^"]+\.(?:c|cpp))"', main_cmake.split("INCLUDE_DIRS", 1)[0])
    check(sources == ["app_main.cpp", "${OPENTRAIL_COMPONENT_ROOT}/ui/src/oled_presentation.cpp"],
          "sources: app_main.cpp and the shared OLED renderer only")
    sdk = SDKCONFIG.read_text(encoding="utf-8")
    check(re.search(r"^CONFIG_BT_ENABLED=n$", sdk, flags=re.M) is not None, "Bluetooth must be disabled")
    stack = re.search(r"^CONFIG_ESP_MAIN_TASK_STACK_SIZE=(\d+)$", sdk, flags=re.M)
    check(stack is not None and int(stack.group(1)) >= 16384, "main-task stack floor 16384 (L-07)")
    check('CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="../heltec_v4_bench/partitions.csv"' in sdk,
          "same partition layout as the Heltec V4 builds")
    project = cmake_code(PROJECT_CMAKE.read_text(encoding="utf-8"))
    check("if(CONFIG_BT_ENABLED)" in project and "FATAL_ERROR" in project, "the build refuses Bluetooth")
    check('set(ENV{IDF_COMPONENT_MANAGER} 0)' in project, "component manager off")


def test_upload_refused() -> None:
    text = cmake_code(PROJECT_CMAKE.read_text(encoding="utf-8"))
    check(re.search(r"add_custom_target\(v43_upload_refused\b", text) is not None, "a refusing target must exist")
    refusal = text[text.index("add_custom_target(v43_upload_refused"):] if "v43_upload_refused" in text else ""
    check("-E false" in refusal, "the refusal must fail")
    loop = re.search(r"foreach\(device_target IN ITEMS(.*?)\)", text, flags=re.S)
    check(loop is not None, "flash targets must be listed")
    if loop:
        names = loop.group(1).split()
        for required in ("flash", "app-flash", "bootloader-flash", "partition-table-flash", "otadata-flash",
                         "erase-flash", "erase_flash", "erase-otadata", "encrypted-flash", "encrypted-app-flash"):
            check(required in names, f"{required} must depend on the refusal")
    check("add_dependencies(${device_target} v43_upload_refused)" in text, "each flash target depends on the refusal")


def test_hold_from_bootloader_and_first_in_app() -> None:
    link = cmake_code(BOOT_LINK.read_text(encoding="utf-8"))
    check(re.search(r"idf_component_register\(\s*REQUIRES\s+radio_hold_boot\s*\)", link) is not None,
          "the bootloader wrapper requires the radio-off hook component")
    check(not list((TARGET / "bootloader_components").rglob("*.c")),
          "no second copy of the hook: the radio-off hook is the only source")
    project = cmake_code(PROJECT_CMAKE.read_text(encoding="utf-8"))
    check(re.search(r"BOOTLOADER_EXTRA_COMPONENT_DIRS\s+\"\$\{CMAKE_CURRENT_LIST_DIR\}/\.\./heltec_v43_radio_off/"
                    r"bootloader_components/radio_hold_boot\"", project) is not None,
          "the bootloader takes the hook from the radio-off target")
    check(OFF_BOOT_HOOK.is_file(), "the radio-off hook exists")
    app = strip_comments(APP_MAIN.read_text(encoding="utf-8"))
    body = re.search(r'extern "C" void app_main\(void\)\s*\{\s*(.*?);', app, flags=re.S)
    check(body is not None and body.group(1).strip() == "hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr)",
          "the first statement of app_main must apply the radio hold")


def test_app_reaches_the_radio_only_through_the_board_layer() -> None:
    app = strip_comments(APP_MAIN.read_text(encoding="utf-8"))
    for forbidden in ("esp_wifi", "esp_bt", "nimble", "ble_", "RadioLib", "esp_phy", "uart_driver_install",
                      "spi_bus_initialize", "spi_device", "kSetTx", "kSetTxParams", "0x8E", "0x83",
                      "rtc_gpio_hold_en", "gpio_hold_en"):
        check(re.search(rf"\b{re.escape(forbidden)}", app) is None, f"app_main.cpp must not use {forbidden}")
    for name in ("PA_CSD", "PA_CTX", "VFEM_CTRL", "LORA_RST", "LORA_NSS", "LORA_SCK", "LORA_MOSI", "LORA_MISO",
                 "LORA_BUSY", "LORA_DIO1"):
        check(f"HV43_GPIO_{name}" not in app, f"app_main.cpp must not use HV43_GPIO_{name} directly")
    for raw in ("GPIO_NUM_2", "GPIO_NUM_5", "GPIO_NUM_7", "GPIO_NUM_12", "GPIO_NUM_46"):
        check(raw not in app, f"app_main.cpp must not name {raw}")
    masks = re.findall(r"pin_bit_mask\s*=\s*([^;]+);", app)
    check(masks == ["1ULL << HV43_GPIO_VEXT_CTRL"], "the app configures only the Vext pin itself")
    for call in re.findall(r"gpio_set_level\(([^,]+),", app):
        check("HV43_GPIO_VEXT_CTRL" in call, f"gpio_set_level only on the Vext pin, found: {call.strip()}")
    # One transmit call site, inside send_beacon, fed by the governor.
    check(len(re.findall(r"->transmit\(", app)) == 1, "exactly one transmit call in the app")
    send = re.search(r"bool send_beacon\(Bench& bench\)\s*\{(.*?)\n\}", app, flags=re.S)
    check(send is not None and "->transmit(frame.data(), frame.size(), *bench.governor)" in send.group(1),
          "the transmit call passes the governor")
    check(len(re.findall(r"send_beacon\(bench\)", app)) == 1, "send_beacon is called from the burst loop only")
    # The cap comes from power_cap(); the app cannot write its own.
    check(re.search(r"TxPowerGovernor governor\{hv43::power_cap\(bench\.board, \*bench\.profile\)\}", app) is not None,
          "the governor is built from power_cap() for the probed board and the profile")
    check("PowerCap{" not in app and "PowerCap " not in app, "the app never builds a PowerCap itself")
    check(len(re.findall(r"governor->completed\(", app)) == 1 and
          re.search(r"case Kind::tx_done:\s*bench\.governor->completed\(event\.tx_dbm\);", app) is not None,
          "a step up is credited only on TxDone")
    check(re.findall(r"RadioProfileId::(\w+)", app) == ["bench_us915_v2"], "the image uses the D-135 bench profile only")
    check("start(bench.board, *bench.profile" in app, "the radio starts with the probed board and the profile")
    # Nothing transmits on its own: the burst counter is only set by the tx command.
    sets = re.findall(r"bench\.burst_left = ([^;]+);", app)
    check(all(value.strip() == "0" for value in sets if "count" not in value), "the burst is only armed by tx <count>")
    check(len([value for value in sets if "count" in value]) == 1, "one place arms a burst")


def test_board_layer() -> None:
    radio = strip_comments(RADIO.read_text(encoding="utf-8"))
    for forbidden in ("esp_", "driver/", "freertos", "soc/"):
        check(forbidden not in radio, f"hv43_radio.hpp stays host-testable: no {forbidden}")
    check(re.search(r"inline constexpr int kBenchDtsCapDbm = -3;", radio) is not None, "bench cap -3 dBm")
    check(re.search(r"inline constexpr int kUsHoppingCapDbm = -6;", radio) is not None, "US hopping cap -6 dBm")
    check(re.search(r"inline constexpr int kFirstTransmitDbm = -9;", radio) is not None, "first transmit -9 dBm")
    check(len(re.findall(r"sx::kSetTxParams,", radio)) == 1, "one SetTxParams builder")
    tx_power = re.search(r"bool set_tx_power\(std::int8_t dbm\)\s*\{(.*?)\n    \}", radio, flags=re.S)
    check(tx_power is not None and "within_cap(cap_, dbm)" in tx_power.group(1),
          "the SetTxParams builder checks the cap")
    check(len(re.findall(r"kSetTx,", radio)) == 1, "one SetTx builder")
    check("governor.launch_setting(dbm)" in radio and "dbm > step_limit" in radio,
          "transmit takes the setting from the governor and keeps its own step rule")
    esp = strip_comments(RADIO_ESP.read_text(encoding="utf-8"))
    write_pin = re.search(r"void write_pin\(int gpio, int level\) override\s*\{(.*?)\}", esp, flags=re.S)
    check(write_pin is not None and write_pin.group(1).strip() == "hv43_esp_set_latch(nullptr, gpio, level);",
          "pin writes go through the radio-off register port, which refuses any other pin")
    check("gpio_set_level" not in esp, "the ESP port never drives a pin through the GPIO driver")
    check("SPI_DMA_DISABLED" in esp, "SPI without DMA (short polling transfers)")
    # W-010: without DMA one SPI transaction is at most 64 bytes.
    check(re.search(r"inline constexpr std::size_t kMaxTransferBytes = 64;", radio) is not None,
          "SPI frames are at most 64 bytes")
    check("bytes > kMaxTransferBytes" in radio, "the driver refuses a longer frame before the port")
    check("kMaxTransferBytes - 2" in radio and "kMaxTransferBytes - 3" in radio,
          "WriteBuffer and ReadBuffer are split to fit")
    check("bytes > kMaxTransferBytes" in esp and "max_transfer_sz = static_cast<int>(kMaxTransferBytes)" in esp,
          "the ESP port refuses a frame over 64 bytes and sizes the bus to match")
    check("kMaxTransferBytes <= SOC_SPI_MAXIMUM_BUFFER_SIZE" in esp, "the limit is checked against the SoC at build time")
    check("kMtu + 3" not in radio and "kMtu + 3" not in esp, "no SPI buffer sized for a whole packet")


def main() -> int:
    test_build_contents()
    test_upload_refused()
    test_hold_from_bootloader_and_first_in_app()
    test_app_reaches_the_radio_only_through_the_board_layer()
    test_board_layer()
    if FAILURES:
        for failure in FAILURES:
            print(f"FAIL: {failure}")
        return 1
    print("heltec_v43_radio_check_target_tests: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
