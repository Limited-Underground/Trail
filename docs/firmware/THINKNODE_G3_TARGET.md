# ThinkNode G3 target for the gateway build (design note)

**Status:** board layer built and host-tested 2026-12-23 (OT-0640); never run on the G3. With D-396 (2026-12-23) I started the ELECROW ThinkNode G3 as the real gateway hardware, in parallel with the Heltec V4 gateway (`GATEWAY_BUILD_PROFILE.md`). Nothing in this note has been tried on the device.

The G3 (ELECROW SKU ILM13103D, PCB `ThinkNode-G3-V1.0`) is a single-channel LoRaWAN gateway: ESP32-S3-WROOM-1 N8R8 module, ELECROW LR1262 radio module (SX1262 family), Ethernet, a CH340 USB-to-serial bridge, separate BOOT and RESET buttons, 5 V 1 A input. It has no screen, no GNSS and no battery input. One unit is on the bench.

## How it is built

It is a third `OPENTRAIL_BOARD` value of the Heltec V4 bench target, beside `heltec_v4_2` and `heltec_v4_3` (D-371): the same application, a different board layer. A sibling target would have copied the whole component list and `app_main.cpp`.

```
idf.py -B <build dir outside the checkout> -DSDKCONFIG=<build dir>/sdkconfig \
  -DOPENTRAIL_BOARD=thinknode_g3 -DOPENTRAIL_GATEWAY=ON \
  -DOPENTRAIL_GATEWAY_SETTINGS=<settings file outside the checkout> build
```

- **Gateway profile only.** The build refuses a G3 image without `OPENTRAIL_GATEWAY=ON`, with V1 production, the USB update path, Link Test, the confirmation evaluation or connection diagnostics, and with any release generation other than 0.
- **Band.** This unit's LR1262 is the US915 (902-928 MHz) variant: I confirmed that when I got it. The G3 uses the same bench radio profile as the Heltec boards (925.1 MHz, 500 kHz, SF7, D-135), at 2 dBm, and transmits like any board.
- **Board check.** The Heltec board probe drives GPIO7 and reads GPIO2; those are unknown nets on the G3, so a G3 image never runs it. Its check reads the flash and PSRAM sizes: the radio starts only with 8 MB of flash and 8 MB of PSRAM. A G3 image on a Heltec V4 (16 MB flash, 2 MB quad PSRAM) stops at PSRAM start-up anyway (octal mode, `CONFIG_SPIRAM_IGNORE_NOTFOUND=n`); the size check is the second guard. Boot log: `board_check g3 flash_bytes=… psram_bytes=… -> g3`, and `lu_ident … board=thinknode-g3 profile=gateway`.
- **What the files are.** `main/board_kind.hpp` (which board, what it carries, its radio pins, where `ot_state` is), `main/heltec_board_selection.hpp` (transmit settings and the radio check), `sdkconfig.thinknode-g3.defaults` (applied last), `partitions.thinknode-g3.csv`, `main/thinknode_g3_extram.lf` (statics in PSRAM). The driver (`heltec_v4_lora.cpp`) takes its pins from `radio_pins()`.

## Pin map

| Signal | GPIO | Source | State |
|---|---|---|---|
| Radio SPI NSS | 39 | Two community reports; stock boot log sets it up; September SPI probes | **Checked**: status and error reads answered (2026-09-17, v0.2.0 to v0.5.0) |
| Radio SPI SCK | 42 | Community reports; September SPI probes | **Checked** |
| Radio SPI MOSI | 40 | Community reports; September SPI probes | **Checked** |
| Radio SPI MISO | 41 | Community reports; September SPI probes | **Checked** |
| Radio reset (active low) | 21 | Community reports; stock boot log; LR1262 datasheet (reset active low) | **Checked** (probes reset the radio) |
| Radio BUSY | 47 | Second community report; stock boot log; September probes (BUSY about 13.9 ms) | **Checked** |
| Radio DIO1 (interrupt) | 15 | Second community report and the stock boot log only; the first report could not find it | **Unconfirmed.** The driver polls it for receive done, transmit done and channel scan. If it is wrong, nothing is ever received; the first bench step that would show it is the radio check (step 7). |
| RF switch supply (LR1262 pad 16 VDD_SW, high = on) | 45 | Both community reports; stock boot log; datasheet for the pad | **Unconfirmed** routing. Driven high in receive and transmit, low in standby and at boot. GPIO45 is an ESP32-S3 strapping pin (flash voltage), read only at reset; the firmware drives it only after boot, as the stock firmware does. |
| RF switch TX/RX select (pad 15 TX/RX_EN) | from radio DIO2 | Datasheet: pad 15 high = transmit; DIO2 may drive it | **Unconfirmed** routing. RadioLib sets DIO2 as the RF switch, as on the Heltec V4.3. |
| TCXO supply (DIO3) | radio | Datasheet: 1.8 to 3.3 V; 1.8 V / 10 ms accepted and the oscillator started (2026-09-17, v0.4.0 and v0.5.0) | **Checked** for start-up at 1.8 V; the exact TCXO voltage on the PCB is not known. The driver uses 1.8 V, as on the Heltec. |
| LEDs | 5, 6 | Community reports; stock boot log sets up 5 and 6 at 479 ms | Unconfirmed; not used |
| External button | 4 | Community report | Unconfirmed; not used |
| BOOT button | 0 | ESP32-S3 (every module) | Used for the factory-reset hold, as on the Heltec |
| Console | UART0 (43, 44) through the CH340 | Unplug/replug check (2026-09-16); September serial logs | Checked |
| Ethernet | unknown | Back label lists an Ethernet MAC (2026-12-23 photo) | Present; pins unknown. **Not used**: the community definitions overlap radio pins. |

Pins never touched on a G3 build because they are something else there: Heltec OLED reset 21 (radio reset), GNSS RX 39 (radio NSS), GNSS reset 42 (radio SCK), Vext 36 and battery ADC control 37 (octal PSRAM lines), GPIO2 and GPIO7 (Heltec board probe). The screen, GNSS and battery drivers return "unavailable" on a G3 build before any pin is set, and the board check reads no pin.

## Flash layout (8 MB)

The Heltec layout needs 16 MB (`ot_state` at 0xF00000). The G3 has 8 MB, and the gateway build has no update path, so the G3 table has no update slots:

| Name | Type | Offset | Size |
|---|---|---|---|
| (bootloader) | | 0x0 | |
| (partition table) | | 0x8000 | |
| otadata | data, ota | 0x9000 | 0x2000 |
| nvs | data, nvs | 0xD000 | 0x3000 |
| factory | app | 0x10000 | 0x3F0000 (about 3.9 MB) |
| (free, for a later update slot) | | 0x400000 | 0x300000 |
| ot_state | 0x40, 0x00 | 0x700000 | 0x100000 (1 MB, as on the Heltec) |

`ot_state` keeps its type, subtype and size; only its address moves (`state_partition()` in `board_kind.hpp`, which the storage code checks against the partition it finds).

This is not the stock layout (NVS 0x9000, factory 0x10000 of 0x240000, two update slots, a data partition at 0x6E0000). The September trials wrote only the stock app slot and kept the stock bootloader, table and NVS. That does not work here: the Trail firmware needs `ot_state`. So the first Trail write erases the chip and writes the bootloader, table and app built together, and the way back is a write of the whole verified 8 MB factory image (bench plan, steps 3 and 9). A full-image restore has not been tried on the G3 yet; step 3 tries it before anything changes.

Flash runs in DIO mode at 40 MHz and PSRAM in octal mode at 40 MHz: the settings the September diagnostic ran with on this unit. The module allows faster; a gateway does not need it.

## What is left out

- **Screen:** none on the board.
- **GNSS:** none on the board. The gateway reports no board position; members' positions come over the radio.
- **Battery reading:** no battery and no divider on the board (5 V supply).
- **Ethernet:** present but unused; Wi-Fi only, as on the Heltec gateway. Pins unknown.
- **USB update path, V1 production, Link Test, evaluations:** refused by the build.
- **LEDs and the external button:** unused until confirmed.

Bluetooth stays on, as in gateway step 1: the board is set up and joins its group from a phone.

## Memory

RAM, not flash, is what failed on the first Heltec gateway image (I-507: `ESP_ERR_NO_MEM` in the radio's SPI bus set-up, with Wi-Fi and Bluetooth both on). OT-0641 fixed it for the gateway profile, and the G3 inherits those settings (`sdkconfig.gateway.defaults`: Wi-Fi and lwIP code in flash, fewer receive buffers). The G3 has 8 MB of PSRAM and no screen or GNSS, and its own configuration goes further:

- `CONFIG_SPIRAM_USE_MALLOC=y` with `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`: ordinary allocations above 4 KB go to PSRAM.
- `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=65536`: 64 KB of internal RAM is kept for DMA and internal-only allocations (the SPI bus, the radio's DMA block, Wi-Fi's DMA buffers), which ordinary allocations cannot use up.
- `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`: the NimBLE host keeps its pools in PSRAM.
- Wi-Fi and lwIP buffers in PSRAM where they can go (`sdkconfig.gateway.defaults`).
- `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y` with `main/thinknode_g3_extram.lf`: the application's own zero-initialised statics (`.bss` of `libmain.a`: radio, pairing, group and chat state, 187,163 bytes) go to PSRAM; lwIP's do too (ESP-IDF's own mapping). Nothing in `main` runs from an interrupt or with the flash cache off, and the radio copies SPI through its own internal DMA block (I-347), so none of it needs internal RAM. G3 builds only; the Heltec images are unchanged.

Static RAM from `esp_idf_size` on each image's map file, ESP-IDF 6.0.2, Trail main `f97462d5` plus this change, the same fake settings file (built outside the checkout, then deleted):

| Image | Internal RAM (DIRAM) used | Left of 341,760 | In PSRAM (static) | App image |
|---|---|---|---|---|
| Heltec V4.2 gateway (`heltec_v4_2`) | 213,616 | **128,144** | 98,108 | 1,671,856 bytes |
| ThinkNode G3 gateway (`thinknode_g3`) | 108,378 | **233,382** | 201,572 | 1,632,192 bytes |

For comparison, the Heltec V4.2 gateway image before OT-0641 (Trail main `d77a2418`) left 2,064 bytes, which fits the I-507 boot loop. The G3 app image fills 40 % of its 3.9 MB slot.

The heap numbers come only from the device: the bench reads `heap internal_free`, `internal_minimum`, `dma_free` and `dma_largest` from the heartbeat and applies the pass rule in `GATEWAY_BUILD_PROFILE.md` (internal minimum at least 16 KB, largest DMA block at least 8 KB, `spi_failed=0`, no panic).

## Band

The LR1262 comes in EU868 and US915 variants that look alike, and the label shows no band. I confirmed this unit is a 915 MHz unit when I got it, so the G3 build uses the US915 bench profile with no extra build flag. The radio check in the bench plan (step 7) shows both directions at a few metres.

## Bench plan for the first G3 session

I am present and have approved the session; the G3 is marked in use for it. esptool 5.3.1 at 460800 baud with its RAM helper (proven on this unit); BOOT/RESET by hand (automatic entry failed in September). Enumerate the CH340 port fresh; record no port, MAC or address here.

| Step | Device | Action | Info |
|---|---|---|---|
| 1 | G3 | Hold BOOT, press and release RESET, release BOOT. `esptool --chip esp32s3 -b 460800 --before no-reset --after no-reset get-security-info` and `flash-id`. | Expect secure boot and flash encryption off, 8 MB flash, 8 MB PSRAM (as 2026-09-16). Stop if anything differs. |
| 2 | G3 | Full read-only read, twice: `read-flash 0 0x800000` to two files in the G3 backup folder. SHA-256 both. | Both must match each other. Compare with the verified factory image of 2026-09-16 (SHA-256 `cc9a404c…eb86ba23`). Expected: equal outside NVS (0x9000-0xD000), since stock NVS changes in normal use; the same ranges check as 2026-09-20. Both reads hold the Wi-Fi settings saved on the factory page: private, never published. |
| 3 | G3 | Restore rehearsal: write the whole factory image `stock-read-1.bin` at 0x0 (`write-flash 0 …`), read 8 MB back, SHA-256. Then `watchdog_reset()` and 30 s of serial. | Readback must equal `cc9a404c…`. Stock `lorahub` Wi-Fi logging must come back. This proves the full-image restore (never tried) before any change. If it fails, stop: the G3 stays on stock. |
| 4 | G3 | Manual BOOT/RESET. `erase-flash`, then write the G3 gateway image: bootloader 0x0, table 0x8000, app 0x10000, from one build folder. Read back the three ranges and compare. Reset. | Image built from the PR's merge commit with the bench's own settings file; never committed or backed up (it holds the Wi-Fi password). Boot log: `lu_ident … board=thinknode-g3 profile=gateway`, `board_check g3 … -> g3`, `lora_link … board=thinknode-g3 radio=lr1262 tx_setpoint_dbm=2`, `lora_link start ok`. Stop on a panic or boot loop. |
| 5 | G3 | Memory: read the heartbeat for 15 minutes idle with Wi-Fi joined. | `internal_minimum` ≥ 16 KB, `dma_largest` ≥ 8 KB, `spi_failed=0`, no panic or `Failed to allocate`. |
| 6 | G3 + phone | Set the G3 up from the app (Bluetooth, as any board), join the Heltec board's group. | Bluetooth name `Trail-XXXXXX`; group joined. |
| 7 | G3 + Heltec board | Radio check both ways: a Heltec V4 board (also marked in use) a few metres away, in the same group. Watch both heartbeats for 5 minutes. | G3 `rx_frames` rising with RSSI and raw packet status per frame (proves DIO1 and receive); the Heltec board receives the G3's frames at 2 dBm (proves the RF switch on GPIO45 and DIO2). |
| 8 | G3 + TS-002 | Gateway link: the G3 joins Wi-Fi and opens dev-0 to TS-002. A group text from the Heltec board, and its position. | TS-002 shows the gateway's `hello`, the member's position on the map and the group text. |
| 9 | G3 | Restore: manual BOOT/RESET, `erase-flash`, write the whole factory image at 0x0, read back 8 MB, SHA-256 `cc9a404c…`; `watchdog_reset()`, 30 s serial. Unless I decide to leave the Trail image on it. | Stock Wi-Fi logging back. Delete the gateway image and its build folder. Mark the boards free. Record the session in the device record. |

## Firmware porting preflight (`docs/firmware-porting-lessons.md`)

| Item | Result |
|---|---|
| 1. Target boundary | Recorded above: board and revision, MCU, flash and PSRAM, radio, table, app offset, inputs, console, reset (manual BOOT/RESET), toolchain ESP-IDF 6.0.2. Radio region US915 (confirmed when the unit was bought). Capabilities not present are left out, not advertised. |
| 2. Reproducible bytes | The target's reproducible-build settings apply unchanged. A second clean build and a byte comparison were not run for this increment (no image is being released); the bench builds from the merge commit. |
| 3. Boot, USB, serial, reset | The console is the CH340 on UART0, not native USB, so opening the port does not restart the board through USB re-enumeration; the CH340's DTR/RTS reset wiring is unknown (automatic entry failed once). The bench uses manual entry and keeps the log port open for each step. |
| 4. Concurrency | Unchanged from the Heltec gateway build: same tasks, same owners. The G3 adds no callback or task. |
| 5. Persistence | `ot_state` only moves; the storage code checks the found partition against the expected address and size. First boot on an erased chip, so no stock data is read as Trail data. |
| 6. Composed target | Host tests: the LoRa driver built for the G3 (every shared driver group, G3 pins and RF switch, memory check), the board selection rules, the target file inventory. The G3 gateway image builds with DIO / 8 MB / 40 MHz flash arguments, octal PSRAM, UART console and the 8 MB table (checked in the generated sdkconfig and flash arguments). |
| 7. Hardware | Not yet; the bench plan above. Restoration route: the verified 8 MB factory image, rehearsed in step 3 before any change. |

## Open

- DIO1 15, VDD_SW 45 and DIO2 to TX/RX_EN routing: the radio check (step 7) tests them.
- The TCXO voltage on the PCB (1.8 V starts the oscillator).
- Ethernet pins, if Ethernet is ever wanted instead of Wi-Fi.
- Whether automatic bootloader entry through the CH340 works.
- No ELECROW schematic or GPIO table exists that we have found; a request to ELECROW would settle most of the above.
