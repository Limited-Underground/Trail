# MeshTrail Firmware · Heltec WiFi LoRa 32 V4.3, radio-off build target

**Build only. Never flash it from this project.** Every flash and erase
target (`idf.py flash`, `app-flash`, `bootloader-flash`, `erase-flash` and the
rest) depends on `v43_upload_refused`, which fails before esptool starts. A
bench write is done once, with the owner present and the owner's recorded
go-ahead (D-255), from the built files, after the unit's flash is saved: see
the stage-1 bench plan in the
[V4.3 journal](../../../docs/firmwright/devices/heltec-v4.3/JOURNAL.md).

This is the D-142 / I-085 radio-off image for the Heltec V4.3 (PCB print
`HTIT-WB32LAF V4.3`, ESP32-S3R2, 16 MiB flash, 2 MiB quad PSRAM, SX1262 with a
KCT8103L front end), issue #385. The V4.2 image must not run on this board:
the front-end control pins differ. This target:

- compiles, unchanged, the same 41 shared `firmware/components` sources as
  the Heltec V4 default build (a host test keeps the lists equal);
- adds a V4.3 board layer, `board/heltec_v43_board.h`, read from Heltec's
  exact-print V4.3 schematic: the pin map and the radio-off hold;
- holds the radio off from the earliest point the image controls: a
  second-stage bootloader hook (`bootloader_components/radio_hold_boot`,
  `bootloader_before_init`) drives, in order, `PA_CTX` (GPIO5) low, `PA_CSD`
  (GPIO2) low, `VFEM_Ctrl` (GPIO7) low and `LoRa_RST` (GPIO12) low, each
  latch preset before its output is enabled. `app_main` applies the same hold
  again as its first statement, reads it back in the self-check and in every
  heartbeat, and drives it again if a read ever differs;
- never starts Bluetooth (`CONFIG_BT_ENABLED=n`) or Wi-Fi, and has no radio
  driver or RadioLib;
- shows `MESHTRAIL / HELTEC V4.3 TEST / RADIO OFF`, the self-check result,
  memory sizes and uptime on the OLED (Vext on GPIO36 low, SDA 17, SCL 18,
  reset 21);
- prints on USB serial a boot line, the build identity, the unit MAC, the
  state of each hold pin, a self-check (shared-code round trip, radio hold,
  ESP32-S3, 16 MiB flash, 2 MiB PSRAM) and a heartbeat every 10 s with the
  main-task stack low-water mark.

Before the bootloader hook runs (power-on and the ROM bootloader, and ROM
download mode) nothing drives these pins and the board resistors decide: the
front-end supply enable is pulled up (R41, 5.1 MΩ), CSD follows that rail
(R33), CTX is pulled down (R40) and the SX1262 leaves reset (R42) into
standby, never commanded. That is the front end's receive state, not
transmit. The hook only runs if this image's own bootloader is on the board,
so the bench plan writes bootloader, partition table and app together.

## Board facts

The pin map, with its status, is in
[`docs/firmwright/devices/heltec-v4.3/PINMAP.md`](../../../docs/firmwright/devices/heltec-v4.3/PINMAP.md);
the numbers the code uses are in [`board/heltec_v43_board.h`](board/heltec_v43_board.h).
Nothing is verified on hardware yet.

## Build

ESP-IDF v6.0.2, target esp32s3, from an exported ESP-IDF PowerShell, with a
fresh build folder and sdkconfig:

```
idf.py -C firmware/targets/heltec_v43_radio_off -B <build> -DSDKCONFIG=<build>/sdkconfig build
```

The project uses no component manager (nothing is fetched). The partition
table is the Heltec V4 one (`../heltec_v4_bench/partitions.csv`).

## Tests

- `tests/host/heltec_v43_board_tests.cpp`: the pin map equals the schematic
  table; pins unique, real and off the flash/PSRAM bus; the hold is the four
  documented steps, all low, latch before output, nothing else touched;
  faults are detected per step; GPIO46 (the V4.2 CPS pin) is never driven.
- `tests/host/heltec_v43_radio_off_target_tests.py`: shared sources equal the
  Heltec V4 default build's; no Bluetooth, Wi-Fi, SPI or radio code; the hold
  is the first statement of `app_main` and the only statement of the
  bootloader hook; flash targets refused; the Firmwright device registration.

Both run in `tools/Test-Host.ps1`.

## Porting-lessons preflight (`docs/firmware-porting-lessons.md`)

| Item | Result for this target |
|---|---|
| 1. Real target boundary | Board, MCU, memory, radio, front end, display, USB and power from Heltec's exact-print V4.3 schematic; the physical unit is not yet confirmed (stage 1). Unavailable: Bluetooth, storage, buttons, GNSS, battery, radio. |
| 2. Reproducible bytes | Built twice from empty folders at the same commit; results in the journal. No hash-checked text inputs. |
| 3. Boot, USB, serial, reset | USB serial carries only the boot lines and the heartbeat; reset and reopen are bench steps. |
| 4. Concurrency | One task; nothing else runs. |
| 5. Persistence | None: the image writes nothing to flash. |
| 6. Composed target before hardware | Host tests and the target build above. |
| 7. Hardware only after green | No hardware in this work. The bench plan needs the owner and a go-ahead. |
