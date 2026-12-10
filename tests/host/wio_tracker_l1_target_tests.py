#!/usr/bin/env python3
"""Fail-closed source checks for the Wio Tracker L1 Pro radio-off build-only target."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware" / "targets" / "wio_tracker_l1_radio_off"
INI = TARGET / "platformio.ini"
MAIN = TARGET / "src" / "main.cpp"
BOARD_HEADER = TARGET / "src" / "wio_l1_board.hpp"
VARIANT_H = TARGET / "variants" / "wio_tracker_l1_radio_off" / "variant.h"
VARIANT_CPP = TARGET / "variants" / "wio_tracker_l1_radio_off" / "variant.cpp"
BOARD_JSON = TARGET / "boards" / "wio-tracker-l1-nrf52840-radio-off.json"
JOURNAL_HPP = TARGET / "src" / "wio_l1_flash_journal.hpp"
NVMC_CPP = TARGET / "src" / "wio_l1_nvmc_flash.cpp"
TARGET_SOURCES = [
    "targets/wio_tracker_l1_radio_off/src/main.cpp",
    "targets/wio_tracker_l1_radio_off/src/wio_l1_flash_journal.cpp",
    "targets/wio_tracker_l1_radio_off/src/wio_l1_journal_kv.cpp",
    "targets/wio_tracker_l1_radio_off/src/wio_l1_nvmc_flash.cpp",
]
# Shared sources the Wio compiles beyond the Heltec V4 default build: the
# key/value seam its storage layer serves (the Heltec LoRa builds use it too).
EXTRA_SHARED_SOURCES = ["components/persistence/src/persistent_storage_kv.cpp"]
HELTEC_CMAKE = ROOT / "firmware" / "targets" / "heltec_v4_bench" / "main" / "CMakeLists.txt"

FAILURES: list[str] = []


def check(condition: bool, message: str) -> None:
    if not condition:
        FAILURES.append(message)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def ini_list(text: str, key: str) -> list[str]:
    match = re.search(rf"^{key}\s*=\s*(.*?)(?=^\S|\Z)", text, flags=re.M | re.S)
    if not match:
        return []
    return [line.strip() for line in match.group(1).splitlines() if line.strip()]


def board_constants() -> dict[str, int]:
    text = strip_comments(BOARD_HEADER.read_text(encoding="utf-8"))
    values: dict[str, int] = {}
    for name, port, pin in re.findall(r"inline constexpr std::uint8_t (k\w+) = p([01])\((\d+)\);", text):
        values[name] = int(port) * 32 + int(pin)
    return values


def variant_macros() -> dict[str, int]:
    text = strip_comments(VARIANT_H.read_text(encoding="utf-8"))
    return {name: int(value) for name, value in re.findall(r"#define (\w+) \((\d+)\)", text)}


def heltec_shared_sources() -> list[str]:
    text = HELTEC_CMAKE.read_text(encoding="utf-8")
    block = text[text.index("idf_component_register("):text.index("INCLUDE_DIRS")]
    return ["components/" + path for path in re.findall(r'\$\{OPENTRAIL_COMPONENT_ROOT\}/([^"]+)"', block)]


def test_upload_refused_and_no_radio_library() -> None:
    text = INI.read_text(encoding="utf-8")
    check(re.search(r"^upload_protocol = custom$", text, flags=re.M) is not None,
          "upload protocol must be the refusing custom command")
    check(re.search(r"^upload_command = python -c \"raise SystemExit\(", text, flags=re.M) is not None,
          "upload command must refuse")
    check("lib_deps" not in text, "radio-off build must not pull libraries (no RadioLib)")
    check("RadioLib" not in text, "radio-off build must not reference RadioLib")
    check(re.search(r"^board = wio-tracker-l1-nrf52840-radio-off$", text, flags=re.M) is not None,
          "target must use its own board definition")
    check("a6fd41debbbcda13b5340fff50c9092ed3289194" in text, "Seeed platform must stay pinned")
    board = BOARD_JSON.read_text(encoding="utf-8")
    check('"protocol": "custom"' in board, "board definition must not offer a real upload protocol")
    check('"sd_version": "7.3.0"' in board, "SoftDevice must match Seeed's S140 7.3.0 bootloader package")


def test_shared_sources_match_heltec_default_build() -> None:
    sources = [entry[2:-1] for entry in ini_list(INI.read_text(encoding="utf-8"), "build_src_filter")
               if entry.startswith("+<")]
    check(sources[:len(TARGET_SOURCES)] == TARGET_SOURCES, "target sources must be main.cpp and the storage layer")
    shared = sources[len(TARGET_SOURCES):]
    expected = heltec_shared_sources()
    check(len(expected) > 30, "could not read the Heltec V4 shared source list")
    check(shared == expected + EXTRA_SHARED_SOURCES,
          "Wio shared sources must equal the Heltec V4 default build's shared component sources, in order, "
          "plus the listed storage seam")
    for source in sources:
        check((ROOT / "firmware" / source).is_file(), f"missing source {source}")


def test_storage_is_own_journal_and_read_only_here() -> None:
    for path in sorted((TARGET / "src").glob("*.[ch]pp")):
        text = strip_comments(path.read_text(encoding="utf-8"))
        for forbidden in ("InternalFS", "InternalFileSystem", "Adafruit_LittleFS", "lfs_"):
            check(forbidden not in text, f"{path.name} must not use the core's file system ({forbidden})")
    main = strip_comments(MAIN.read_text(encoding="utf-8"))
    check("journal.open_read_only()" in main, "main.cpp must open storage read-only")
    for forbidden in ("open_read_write", "erase_region", "journal.write(", "journal.erase(", "write_slot",
                      "sync_slot", "erase_slot", "write_blob", "erase_key", "commit(", "program_word",
                      "erase_page"):
        check(forbidden not in main, f"the radio-off image must not write storage ({forbidden})")
    header = strip_comments(JOURNAL_HPP.read_text(encoding="utf-8"))
    start = re.search(r"kRegionStart = 0x([0-9A-F]+);", header)
    pages = re.search(r"kRegionPages = (\d+);", header)
    check(start is not None and int(start.group(1), 16) == 0xED000,
          "storage region must start where the linked image ends (0xED000)")
    check(pages is not None and int(pages.group(1)) == 7, "storage region must be the 7 pages below the bootloader")
    nvmc = strip_comments(NVMC_CPP.read_text(encoding="utf-8"))
    for function in ("erase_page", "program_word"):
        body = re.search(rf"FlashResult NvmcFlashPort::{function}\(.*?\n\}}", nvmc, flags=re.S)
        check(body is not None, f"NVMC port lacks {function}")
        if body:
            refuse = body.group(0).find("softdevice_enabled()")
            first_write = body.group(0).find("NRF_NVMC->CONFIG")
            check(0 <= refuse < first_write, f"{function} must refuse while the SoftDevice runs, before any NVMC write")


def test_main_starts_nothing_that_transmits() -> None:
    text = strip_comments(MAIN.read_text(encoding="utf-8"))
    for forbidden in ("bluefruit", "Bluefruit", "RadioLib", "SPI.begin", "SPI.h", "sd_softdevice_enable",
                      "Wire.begin", "Serial1.begin"):
        check(forbidden not in text, f"main.cpp must not use {forbidden}")
    clear = text.find("nrf_gpio_pin_clear(action.gpio);")
    output = text.find("nrf_gpio_cfg_output(action.gpio);")
    check(clear >= 0, "the radio-off hold must preset the latch low")
    check(output >= 0, "the radio-off hold must make the pin an output")
    check(0 <= clear < output, "latch preset must come before nrf_gpio_cfg_output")
    check("nrf_gpio_pin_dir_get" in text, "the heartbeat must check the reset pin is still an output")


def test_variant_matches_board_header() -> None:
    board = board_constants()
    macros = variant_macros()
    pairs = {
        "PIN_SPI_SCK": "kLoraSck", "PIN_SPI_MOSI": "kLoraMosi", "PIN_SPI_MISO": "kLoraMiso",
        "PIN_WIRE_SDA": "kOledSda", "PIN_WIRE_SCL": "kOledScl",
        "PIN_SERIAL1_RX": "kGnssRx", "PIN_SERIAL1_TX": "kGnssTx",
        "PIN_QSPI_SCK": "kQspiSck", "PIN_QSPI_CS": "kQspiCsn", "PIN_QSPI_IO0": "kQspiIo0",
        "PIN_QSPI_IO1": "kQspiIo1", "PIN_QSPI_IO2": "kQspiIo2", "PIN_QSPI_IO3": "kQspiIo3",
        "LED_YELLOW": "kMeshLed", "PIN_BUTTON1": "kMenuKey", "PIN_VBAT": "kBatteryAdc",
        "PIN_VBAT_CONTROL": "kBatteryAdcControl",
    }
    for macro, constant in pairs.items():
        check(macro in macros, f"variant.h lacks {macro}")
        check(constant in board, f"board header lacks {constant}")
        if macro in macros and constant in board:
            check(macros[macro] == board[constant], f"variant {macro}={macros[macro]} != {constant}={board[constant]}")
    check(macros.get("PINS_COUNT") == 48, "identity map covers all 48 nRF52840 GPIOs")
    ss = re.search(r"static const uint8_t SS = (\d+);", VARIANT_H.read_text(encoding="utf-8"))
    check(ss is not None and int(ss.group(1)) == board.get("kLoraNss"), "SS must be the LoRa chip select")


def test_variant_is_identity_and_holds_radio_first() -> None:
    text = strip_comments(VARIANT_CPP.read_text(encoding="utf-8"))
    table = re.search(r"g_ADigitalPinMap\[\]\s*=\s*\{(.*?)\};", text, flags=re.S)
    check(table is not None, "variant.cpp must define g_ADigitalPinMap")
    if table:
        values = [int(v) for v in re.findall(r"\d+", table.group(1))]
        check(values == list(range(48)), "g_ADigitalPinMap must be the identity 0..47")
    body = re.search(r"void initVariant\(\)\s*\{(.*?)\}", text, flags=re.S)
    check(body is not None and body.group(1).strip() == "wio_l1_hold_radio_off();",
          "initVariant must only hold the radio off")


def main() -> int:
    for test in (test_upload_refused_and_no_radio_library, test_shared_sources_match_heltec_default_build,
                 test_storage_is_own_journal_and_read_only_here, test_main_starts_nothing_that_transmits, test_variant_matches_board_header,
                 test_variant_is_identity_and_holds_radio_first):
        test()
    if FAILURES:
        for failure in FAILURES:
            print(f"FAIL: {failure}")
        return 1
    print("wio_tracker_l1_target_tests: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
