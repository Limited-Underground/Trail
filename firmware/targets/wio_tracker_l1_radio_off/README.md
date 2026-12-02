# MeshTrail Firmware · Seeed Wio Tracker L1 Pro, radio-off build target

**Build only. Never upload this image.** The upload command refuses, and the
board definition offers no real upload protocol.

This is the first step of the Wio port (D-045, D-234), the nRF52840
counterpart of the Heltec V4.3 radio-off candidate (D-142). The Wio Tracker
L1 Pro is a Nordic nRF52840 board, so the ESP-IDF Heltec application cannot be
rebuilt for it. Instead this target:

- compiles, unchanged, the same 41 shared `firmware/components` sources that
  the Heltec V4 default build compiles (a host test keeps the two lists equal);
- adds a board layer of its own: a pin map read from Seeed's schematic, its
  own Arduino variant (identity pin map) and a radio-off start-up; technical
  identifiers carry no product name (AGENTS.md);
- holds the SX1262 reset line low from `initVariant()`, before `setup()`, so
  the LoRa radio stays in reset for the rest of the run (before that, from
  power-on through the bootloader, the radio sits in standby and is never
  commanded);
- never enables the SoftDevice, so Bluetooth stays off;
- runs one shared-code self-check (companion device-name codec round trip) and
  prints a boot line and a heartbeat on USB serial.

Bluetooth to the phone, storage, OLED, buttons, GNSS, battery and the LoRa
radio are not ported yet. Nothing in this image transmits.

## Board facts

The pin map, with its source, is in [`src/wio_l1_board.hpp`](src/wio_l1_board.hpp):
Seeed's schematic `Wio_Tracker_L1_Pro_SCH_PDF.pdf`, Rev v1.3. The device
record is kept in the workspace Portfolio (`devices/WIO-TRACKER-L1-PRO.md`).
The physical unit's SKU and PCB revision are not yet confirmed, so the map is
unverified on hardware.

## Build

Same pinned platform, framework and compiler as the SenseCAP P1-Pro target:
PlatformIO 6.1.18, Seeed `platform-seeedboards` commit `a6fd41de`, Seeed
Adafruit nRF52 core 1.10101.0, xPack arm-none-eabi GCC 12.2.1. The S140 7.3.0
linker layout matches Seeed's Wio Tracker L1 bootloader package
(`wio_tracker_l1_bootloader-0.10.0_s140_7.3.0.zip`).

Set `WIO_L1_TOOLCHAIN_DIR` to a forward-slash path of the prepared xPack
toolchain (as for the P1-Pro target), then from the repository root:

```
python -m platformio run -d firmware/targets/wio_tracker_l1_radio_off
```

Never add `--target upload`.

## Tests

- `tests/host/wio_l1_board_tests.cpp`: pin map equals the schematic table,
  pins unique and real, the radio-off hold drives only the SX1262 reset low.
- `tests/host/wio_tracker_l1_target_tests.py`: upload refused, no RadioLib or
  other library, shared sources equal the Heltec V4 default build's, `main.cpp`
  starts no Bluetooth, SPI, I2C or GNSS UART, the variant matches the board
  header, and `initVariant()` only holds the radio off.

Both run in `tools/Test-Host.ps1`.

## Porting-lessons preflight (`docs/firmware-porting-lessons.md`)

| Item | Result for this target |
|---|---|
| 1. Real target boundary | Board, MCU, memory, radio, GNSS, inputs, display, power and toolchain recorded from Seeed sources; unit SKU/revision pending owner. Every source is listed in `build_src_filter`. Unavailable: BLE, storage, display, GNSS, radio, battery (stated above). |
| 2. Reproducible bytes | Built twice from empty build directories; ELF, HEX and map compared (results in the PR). No hash-authoritative text inputs, so no new `.gitattributes` entries. |
| 3. Boot, USB, serial, reset | USB CDC carries only the boot line and heartbeat; no control protocol yet. Handshake, reset and reopen: skipped, no device work in this task. |
| 4. Concurrency | Skipped: no BLE, callbacks or tasks in this target yet. Applies to the next step (Bluetooth layer). |
| 5. Persistence | Skipped: no storage in this target yet. |
| 6. Composed target before hardware | Host tests plus static target tests above; target build. |
| 7. Hardware only after green | No hardware in this task. Flashing needs the owner's go-ahead and the device playbook. |
