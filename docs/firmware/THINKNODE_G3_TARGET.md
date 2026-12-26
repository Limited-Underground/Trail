# ThinkNode G3 target for the gateway build (design note)

**Status:** board layer built and host-tested 2026-12-23 (OT-0640); first started on the G3 on 2026-12-26. With the fix of OT-0695 it starts completely, keeps its identity and region over a power cut, and made a group from the admin page. The first phone join stopped (fixed in OT-0699, not yet tried on the board; see [Joining a group](#joining-a-group-without-a-display-ot-0699)). With D-396 (2026-12-23) I started the ELECROW ThinkNode G3 as the real gateway hardware, in parallel with the Heltec V4 gateway (`GATEWAY_BUILD_PROFILE.md`). It makes its own board identity at first start (OT-0660) and takes its region from the build's settings file (OT-0665; see [Set-up without a phone](#set-up-without-a-phone)), so it has what a group needs. One serial line restarts it into download mode, so the cover has to come off only once (OT-0693; see [Download mode](#download-mode-without-opening-the-case-ot-0693)).

The G3 (ELECROW SKU ILM13103D, PCB `ThinkNode-G3-V1.0`) is a single-channel LoRaWAN gateway: ESP32-S3-WROOM-1 N8R8 module, ELECROW LR1262 radio module (SX1262 family), Ethernet, a CH340 USB-to-serial bridge, separate BOOT and RESET buttons, 5 V 1 A input. It has no screen, no GNSS and no battery input. One unit is on the bench.

## How it is built

It is a third `OPENTRAIL_BOARD` value of the Heltec V4 bench target, beside `heltec_v4_2` and `heltec_v4_3` (D-371): the same application, a different board layer. A sibling target would have copied the whole component list and `app_main.cpp`.

```
idf.py -B <build dir outside the checkout> -DSDKCONFIG=<build dir>/sdkconfig \
  -DIDF_TARGET=esp32s3 -DOPENTRAIL_BOARD=thinknode_g3 -DOPENTRAIL_GATEWAY=ON \
  -DOPENTRAIL_GATEWAY_SETTINGS=<settings file outside the checkout> build
```

- **Gateway profile only.** The build refuses a G3 image without `OPENTRAIL_GATEWAY=ON`, with V1 production, the USB update path, Link Test, the confirmation evaluation or connection diagnostics, and with any release generation other than 0.
- **Band.** This unit's LR1262 is the US915 (902-928 MHz) variant: I confirmed that when I got it. The G3 uses the same bench radio profile as the Heltec boards (925.1 MHz, 500 kHz, SF7, D-135), at 2 dBm, and transmits like any board.
- **Board check.** The Heltec board probe drives GPIO7 and reads GPIO2; those are unknown nets on the G3, so a G3 image never runs it. Its check reads the flash and PSRAM sizes: the radio starts only with 8 MB of flash and 8 MB of PSRAM. A G3 image on a Heltec V4 (16 MB flash, 2 MB quad PSRAM) stops at PSRAM start-up anyway (octal mode, `CONFIG_SPIRAM_IGNORE_NOTFOUND=n`); the size check is the second guard. Boot log: `board_check g3 flash_bytes=… psram_bytes=… -> g3`, and `lu_ident … board=thinknode-g3 profile=gateway`.
- **What the files are.** `main/board_kind.hpp` (which board, what it carries, its radio pins, where `ot_state` is), `main/heltec_board_selection.hpp` (transmit settings and the radio check), `sdkconfig.thinknode-g3.defaults` (applied last), `partitions.thinknode-g3.csv`, `main/thinknode_g3_extram.lf` (statics in PSRAM), `main/serial_download_mode.cpp` (the serial command). The driver (`heltec_v4_lora.cpp`) takes its pins from `radio_pins()`.

## Pin map

| Signal | GPIO | Source | State |
|---|---|---|---|
| Radio SPI NSS | 39 | Two community reports; stock boot log sets it up; September SPI probes | **Checked**: status and error reads answered (2026-09-17, v0.2.0 to v0.5.0) |
| Radio SPI SCK | 42 | Community reports; September SPI probes | **Checked** |
| Radio SPI MOSI | 40 | Community reports; September SPI probes | **Checked** |
| Radio SPI MISO | 41 | Community reports; September SPI probes | **Checked** |
| Radio reset (active low) | 21 | Community reports; stock boot log; LR1262 datasheet (reset active low) | **Checked** (probes reset the radio) |
| Radio BUSY | 47 | Factory image; second community report; stock boot log; September probes (BUSY about 13.9 ms) | **Checked** |
| Radio DIO1 (interrupt) | 15 | Factory image; second community report; stock boot log | **Confirmed from the factory image**, not yet used on the board. The driver polls it for receive done, transmit done and channel scan; the radio check (step 8) is the first use. |
| RF switch supply (LR1262 pad 16 VDD_SW, high = on) | 45 | Factory image (antenna switch pin); community reports, which drive it high once at start; datasheet for the pad | **Confirmed from the factory image**, not yet used on the board. This firmware drives it high in receive and transmit, low in standby and at boot. GPIO45 is an ESP32-S3 strapping pin (flash voltage), read only at reset; the firmware drives it only after boot, as the stock firmware does. |
| RF switch TX/RX select (pad 15 TX/RX_EN) | from radio DIO2 | Datasheet: pad 15 high = transmit; DIO2 may drive it. The community builds use DIO2 and were heard on air | **Reported working by others**, not yet used on this unit. RadioLib sets DIO2 as the RF switch, as on the Heltec V4.3. |
| TCXO supply (DIO3) | radio | Factory image: TCXO on, setting 6 (3.0 V), start-up 300 ticks (about 4.7 ms); community reports | **3.0 V, confirmed from the factory image** (OT-0694). The September test at 1.8 V (2026-09-17, v0.4.0 and v0.5.0) only showed that the oscillator starts, not that the radio sends. By community reports a G3 at 1.8 V often starts but does not transmit, and one at 3.0 V was heard on air. The driver uses 3.0 V on the G3 and 1.8 V on the Heltec boards (`tcxo_voltage()` in `board_kind.hpp`). |
| LEDs | 5 (LINK), 6 (LoRa), both active low | Community reports; stock boot log sets up 5 and 6 at 479 ms | Reported by others; not used |
| External button (Reload) | 4 | Community reports | Reported by others; not used |
| BOOT button | 0 | ESP32-S3 (every module) | Bootloader entry only. The factory-reset hold asks for confirmation on the screen, so without one it cancels itself; the reset on a G3 is `erase-flash`. |
| Console | UART0 (43, 44) through the CH340 | Unplug/replug check (2026-09-16); September serial logs | Checked |
| Ethernet | unknown | Back label lists an Ethernet MAC (2026-12-23 photo) | Present; pins unknown. **Not used**: the community definitions overlap radio pins. |

**Sources for the pins and the TCXO.** The factory image is my own unit's flash, read on 2026-09-16. Its constant table holds, in this order: NSS 39, SCK 42, MOSI 40, MISO 41, reset 21, BUSY 47, DIO1 15, antenna switch 45, then the TCXO settings. The community reports are [Meshtastic discussion 9434](https://github.com/meshtastic/firmware/discussions/9434) and [pull request 12325](https://github.com/meshtastic/firmware/pull/12325), and MeshCore pull requests [3570](https://github.com/meshcore-dev/MeshCore/pull/3570) and [3786](https://github.com/meshcore-dev/MeshCore/pull/3786), all three still open on 2026-12-26. I used them for facts about the hardware only; no code comes from those projects.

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

`ot_state` keeps its type, subtype and size; only its address moves (`state_partition()` in `board_kind.hpp`). Two places check it against the partition they find: the pairing and group storage, and the factory-reset storage. The second still held the Heltec address until OT-0695.

This is not the stock layout (NVS 0x9000, factory 0x10000 of 0x240000, two update slots, a data partition at 0x6E0000). The September trials wrote only the stock app slot and kept the stock bootloader, table and NVS. That does not work here: the Trail firmware needs `ot_state`. So the first Trail write erases the chip and writes the bootloader, table and app built together, and the way back is a write of the whole verified 8 MB factory image (bench plan, steps 3 and 10). The full-image restore was rehearsed on 2026-12-26, before the first Trail write: written, and the digest of all 8 MB matched twice.

Flash runs in DIO mode at 40 MHz and PSRAM in octal mode at 40 MHz: the settings the September diagnostic ran with on this unit. The module allows faster; a gateway does not need it.

## What is left out

- **Screen:** none on the board.
- **GNSS:** none on the board. The gateway reports no board position; members' positions come over the radio.
- **Battery reading:** no battery and no divider on the board (5 V supply).
- **Ethernet:** present but unused; Wi-Fi only, as on the Heltec gateway. Pins unknown.
- **USB update path, V1 production, Link Test, evaluations:** refused by the build.
- **LEDs and the Reload button:** not used.

- **Bluetooth pairing:** closed, always (next section).

## Set-up without a phone

Pairing a phone needs the random six-digit code the board shows on its screen (`BLE_HS_IO_DISPLAY_ONLY`). The G3 has no screen, so no phone can pair with it. A fixed code, or pairing without one, would let anyone in radio range take the board, so neither is an option. The G3 is run by the server instead, through the [gateway link commands](GATEWAY_LINK_COMMANDS.md): the server creates the group on the board and shows the invite, and phones scan that.

**Pairing is refused cleanly.** On a board without a screen the pairing window never opens. The board advertises as an already-owned one does; a phone that tries to pair meets the closed window and is disconnected. Before this change a freshly erased G3 would have stopped at boot: opening the window failed at the code it could not show, and that failure ends the runtime.

**What a freshly erased board has for `group.create`** (read in the code, not tried on a board):

| Needs | Without a phone | Result |
|---|---|---|
| Group owner, storage, clock | Built at boot whether or not a phone connects; `ServerAuthority` stands in for the phone while a command runs | Ready |
| Group name and rule | In the command | Ready |
| Administrator's name in the roster | The board's public name, else `Admin` | Works as `Admin`; the gateway's own name would be clearer |
| **Board identity** (the key that signs rosters and invites) | On other boards the paired phone's first question about groups, or the first pairing with another board or person, creates it; both need a phone. The G3 makes it at its first start (below) | Built, not run on a board. Without it `group.create` and `group.list` answer `unavailable` |
| **Saved region** (US915) | On other boards only a phone command saves it. The G3 takes it from the settings file (below). Transmit is held until US915 is saved (decision 0104) | Built, not run on a board. Without it the board receives but never sends, so nobody can finish joining |

### Board identity at first start (OT-0660)

Only the G3 does this at its start; a board with a screen waits for its phone (OT-0663). It runs once per start, after the factory-reset check and before the first server command, with the same creation code (`EnrollmentIdentityStore::initialize()`), random source and storage as a pairing.

| Found at start | What the board does | Serial line |
|---|---|---|
| A stored identity | Uses it, writes nothing | `board identity: kept` |
| Nothing: no user data, no Bluetooth bond, and the identity storage was never used | Makes one, saves it and reads it back | `board identity: created` |
| A read failure, a damaged or half-saved record, or a factory reset under way | Writes nothing | `board identity: unreadable` |
| No identity, but other data is stored, or the identity storage was used before | Writes nothing. The flash storage drops an entry it finds damaged, so an empty used storage may once have held an identity | `board identity: missing` |
| The random source is not ready, or the save did not read back | Stops there | `board identity: failed` |

**Power loss during the first save.** Cut before the first write, the next start makes the identity. Cut after the last one, the next start keeps it. Cut in between, the board stays without an identity for good, because it cannot tell a half-saved record from a damaged one. The way out is `erase-flash` and writing the image again; no group can exist yet, so nothing is lost. The same holds after a factory reset, which leaves the used storage behind.

**The start check changed with it.** A board with stored data but no paired phone used to stop at its next start, since on a phone board that means damaged pairing data. A board without a screen never has a phone, so its identity, region and groups would have stopped it on the second start. It now accepts exactly that case, and only with no Bluetooth bond stored. Every other board keeps the strict check.

### Region from the settings file (OT-0665)

A `region=us915` line in the gateway settings file sets the region. The person who builds the image chooses it, in place of the person holding the phone. `us915` is the only value; anything else stops the build. A Heltec build ignores the line, because its region comes from its paired phone.

The board stores it once, right after the identity step, in the record a phone writes and with the same content as a phone's first choice.

| Found at start | What the board does | Serial line |
|---|---|---|
| A stored region, whatever it is | Uses it, writes nothing | `saved region: kept` |
| None, and the image has the line | Saves it and reads it back | `saved region: stored` |
| None, and the image has no line | Writes nothing; transmit stays held | `saved region: not-set` |
| None, and the board has no identity | Writes nothing. A stored region would make the board count as used, and a used board never makes its first identity | `saved region: no-identity` |
| A read failure, or a damaged or unknown record | Writes nothing; transmit stays held | `saved region: unreadable` |
| The save did not read back | Goes on to the next start, which reads what is there | `saved region: failed` |

An image built without the line can be replaced by one with it: the next start stores the region. The other way round changes nothing, since a stored region stays until a factory reset or a full erase. After a full erase the image sets it again. After a factory reset the board has no identity, so it needs `erase-flash` and the image again (above).

**Later: a set-up page.** A settings file suits a bench image, not a gateway someone else sets up. Once the bench below passes, the G3 gets a set-up page in the browser for the Wi-Fi network, the server address and the region, and the image no longer carries them. Not designed or built yet.

### Limits

Neither opens a new way in: the identity is made on the board and the region comes from the image, not from the radio or the link. The gateway build is a development build only (release generation 0, refused with V1 production), so neither can reach a release. A code on the USB console is not needed on this route. Who may command the gateway is still open question G-1 in the [build profile](GATEWAY_BUILD_PROFILE.md): the link has no sign-in, for a G3 as for a Heltec.

**Could Bluetooth be off?** Yes on this route, since nothing uses it, but not by a setting alone: the start-up that brings up Bluetooth also opens NVS, finishes an interrupted factory reset and builds the group owner, so it has to be split first. It would free about 23 KB of static internal RAM (Bluetooth libraries in the map file) plus the 8 KB host task stack and the controller's own heap, which only a board can show. The G3 has 233 KB of static room, so this is a later clean-up, not a condition for the bench.

## Download mode without opening the case (OT-0693)

Writing firmware needs the chip's download mode. On the G3 that means BOOT and RESET, which are under the cover: on 2026-12-26 six different DTR/RTS sequences on the CH340 gave no restart and no answer, and MeshCore pull request 3786 also reports that the CH340 has no reset wiring. ELECROW's wiki, product page and manual describe no other way. So the G3 image listens on the USB serial console (UART0, 115200) for one exact line, ended by CR or LF:

```
MESHTRAIL-G3 RESTART INTO DOWNLOAD MODE
```

It answers `serial_dl: restarting into download mode; …` and restarts into the ROM's download mode, where esptool can connect. The ROM then prints `DOWNLOAD(USB/UART0)` and `waiting for download`.

- **Serial only, G3 only.** The gateway link, the radio and Bluetooth cannot reach it, because the link has no sign-in. Whoever has the USB cable could already rewrite the board with the two buttons.
- **It works early.** Listening starts first in `app_main`, before the self-checks, Bluetooth, the radio and Wi-Fi, in a task of its own. A main loop that hangs, or a start that stopped on an error, does not stop it.
- **It works in a crash loop.** After a crash, a watchdog reset or a brown-out, the next start waits 3 seconds for the line before it goes on.
- **Normal starts stay normal.** RESET and a power cycle clear the request in hardware, and every start of the app clears it as well.

**What it cannot save:** an image that fails before `app_main` (a damaged bootloader or table, PSRAM not found, a crash in a static constructor), a crash with interrupts off that does not restart the board, and any firmware without this command, the factory firmware included. Those still need the cover off.

This sends the line until the ROM answers. Run it with esptool's Python (it needs pyserial), with nothing else holding the port. For a crash loop or a stuck board, start it first and then plug the G3 in, or power it off and on.

```python
import serial, sys, time
port = serial.Serial(sys.argv[1], 115200, timeout=0.05)
end, seen = time.time() + 60, b""
while time.time() < end and b"waiting for download" not in seen:
    port.write(b"\nMESHTRAIL-G3 RESTART INTO DOWNLOAD MODE\n")
    seen = (seen + port.read(4096))[-4096:]
print(seen.decode("ascii", "replace"))
```

**To leave download mode without RESET,** clear the request first, then use the watchdog reset: `write-mem 0x6000812C 0` with `--after watchdog-reset`. In esptool 5.3.1 the watchdog reset does not clear it, and the board could come back in download mode. Unplugging the power works too.

**To open the case** (needed once): take the foam feet off, undo the screws under them and unclip the base.

### Why it should work, and what only the board can show

MeshCore pull request 3786 reports a software command with the same register bit for this board, so the method has a precedent.

| Point | Source | State |
|---|---|---|
| Setting `RTC_CNTL_FORCE_DOWNLOAD_BOOT` and then resetting the CPU leads to Joint Download Boot; the hardware overrides the BOOT pin | ESP32-S3 Technical Reference Manual 1.8, section 8.2 | Documented |
| Joint Download Boot serves UART0 as well as USB, and prints its messages on UART0 | Same manual, sections 8.2 and 8.3; the ROM code (`main`, `detect_uart_usb_spi_boot_mode`) checks UART0 first | Documented, and read in the ROM |
| `esp_restart()` is such a CPU reset, and the ROM looks at the boot mode after it | ESP-IDF 6.0.2 `system_internal.c`; ROM code. ESP-IDF's own USB console uses the same bit with the same restart | Read in the code |
| The request survives the restart; RESET and a power cycle clear it | Manual section 7.1: a CPU reset leaves the RTC registers alone, a system or chip reset does not; the bit's reset value is 0 | Documented |
| The eFuses that would forbid it are not set | The app reads both at every start: `download mode: serial command ready`, or `blocked by this chip's eFuses` | **Shown at the first start** |
| The line arrives over the CH340, the restart happens, esptool connects | Bench, 2026-12-26 | **Shown:** the command works on the board |
| The chip stays in download mode. `esp_restart()` arms a watchdog for the next start from flash; the manual describes it for flash boot only | Manual section 13.2.2.4; bench, 2026-12-26 | **Shown:** the board waits in download mode |
| GPIO45 is low when download mode ends. It feeds the radio's RF switch and also selects the flash voltage at reset, so the firmware drives it low before the restart | Manual section 8.4 | **Not measured.** The app does start after the request is cleared and the watchdog resets the chip |

## Memory

RAM, not flash, is what failed on the first Heltec gateway image (I-507: `ESP_ERR_NO_MEM` in the radio's SPI bus set-up, with Wi-Fi and Bluetooth both on). OT-0641 fixed it for the gateway profile, and the G3 inherits those settings (`sdkconfig.gateway.defaults`: Wi-Fi and lwIP code in flash, fewer receive buffers). The G3 has 8 MB of PSRAM and no screen or GNSS, and its own configuration goes further:

- `CONFIG_SPIRAM_USE_MALLOC=y` with `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`: ordinary allocations above 4 KB go to PSRAM.
- `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=65536`: 64 KB of internal RAM is kept for DMA and internal-only allocations (the SPI bus, the radio's DMA block, Wi-Fi's DMA buffers), which ordinary allocations cannot use up.
- `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`: the NimBLE host keeps its pools in PSRAM.
- Wi-Fi and lwIP buffers in PSRAM where they can go (`sdkconfig.gateway.defaults`).
- `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y` with `main/thinknode_g3_extram.lf`: the application's own zero-initialised statics (`.bss` of `libmain.a`: radio, pairing, group and chat state, 188,354 bytes) go to PSRAM; lwIP's do too (ESP-IDF's own mapping). Nothing in `main` runs from an interrupt or with the flash cache off, and the radio copies SPI through its own internal DMA block (I-347), so none of it needs internal RAM. G3 builds only; the Heltec images keep their statics where they were.

Static RAM from `esp_idf_size` on each image's map file, ESP-IDF 6.0.2, Trail main `9d6bb703` plus this change, the same fake settings file (built outside the checkout, then deleted):

| Image | Internal RAM (DIRAM) used | Left of 341,760 | In PSRAM (static) | App image |
|---|---|---|---|---|
| Heltec V4.2 gateway (`heltec_v4_2`) | 214,848 | **126,912** | 98,108 | 1,684,928 bytes |
| ThinkNode G3 gateway (`thinknode_g3`) | 108,410 | **233,350** | 202,772 | 1,644,368 bytes |

For comparison, the Heltec V4.2 gateway image before OT-0641 (Trail main `d77a2418`) left 2,064 bytes, which fits the I-507 boot loop. The G3 app image fills 40 % of its 3.9 MB slot.

The heap numbers come only from the device: the bench reads `heap internal_free`, `internal_minimum`, `dma_free` and `dma_largest` from the heartbeat and applies the pass rule in `GATEWAY_BUILD_PROFILE.md` (internal minimum at least 16 KB, largest DMA block at least 8 KB, `spi_failed=0`, no panic).

## Band

The LR1262 comes in EU868 and US915 variants that look alike, and the label shows no band. I confirmed this unit is a 915 MHz unit when I got it, so the G3 build uses the US915 bench profile with no extra build flag. The radio check in the bench plan (step 8) shows both directions at a few metres.

## First start, 2026-12-26

The image from the merge of pull request 705 started and logged `download mode: serial command ready`; the self-check passed, the chat radio's memory was in PSRAM and the Bluetooth controller came up. Then it stopped at `companion security stage=7 detail=3`, so the identity, region, radio and Wi-Fi steps never ran.

**Cause:** at every start the factory-reset storage checks that `ot_state` is where it expects it. It had the Heltec address (0xf00000) written in, and on the G3 the partition is at 0x700000. The stored data was fine. It now takes address and size from `state_partition()` (OT-0695). The Heltec values are the same as before.

**The rest of the G3 path, read for the same kind of mistake:**

| Checked | Result |
|---|---|
| Pairing, group and message storage (`pairing_nvs_storage`) | Already per board |
| Identity, region, name, sharing and trust records | In the ordinary `nvs` partition, found by name; same place and size in both tables |
| Factory reset: start check, erase and the check after it | All three use the one address fixed here |
| Flash and PSRAM size | Used only by the board check, which expects 8 MB and 8 MB on the G3 |
| Update slots | The G3 build refuses the update path; nothing looks for a slot |
| Confirmation evaluation | The G3 build refuses it; the reset only erases its named records, if any |
| Running app offset in the boot line | Read from the chip, not fixed |
| Radio pins, oscillator voltage, RF switch | Per board (`board_kind.hpp`) |
| Screen, GNSS, battery input | Return "unavailable" on the G3 before setting any pin |
| `companion_authorization_nvs_context.cpp` | Holds 0xf00000 for an `ot_auth` partition that no table has. Nothing calls it, so it is left as it is |
| `heltec_v4_enrollment_candidate_eval` | A Heltec-only evaluation image; unchanged |

`factory_reset_state_partition_tests` runs the start check and the erase for each board against that board's own partition table. With the old address it fails on the G3 at the same check as the board did. It also fails if the address is written out anywhere else in the target.

## Joining a group without a display (OT-0699)

**What happened (2026-12-26, image `gateway-401de67e`).** A phone's board joined a group of the G3. The G3 did the handshake, logged `phase handshake -> admission`, and sent nothing more. The other board repeated its frames until the invitation ran out. No error was logged.

**Cause.** During a join each board goes through two review pages: the two board identities, then the comparison code. On the QR route nobody has to press anything; the pages are only there to look at. But the join waited until the display could show them. The G3's display never becomes available, and "not available yet" is not an error, so it asked again on every pass.

**Now.** On a board without a display each review runs without being drawn (`NoDisplayReviewPort`). It passes only the exact request that was asked about: which review, which side, both keys, the value, the group and the deadline. A review after the deadline is refused. The signatures, the handshake, the comparison of the transcript and the stored receipts are not touched. Boards with a display use the same code as before.

A join that waits longer than 2 s for its review now logs `review not ready for … ms; the join waits for it`, once per wait, on every board.

**Other places that use the review or the display:**

| Checked | Result |
|---|---|
| The code page of the same join | Same review; covered |
| The G3 as the joining board, and an approved request to join | Same review; covered |
| Pair keys between members, group messages | Use no review and no display |
| Board pairing and direct chats | Use the review with a phone's approval. They start only from a phone's request, and no phone can pair with a G3. Left as they are: they must not pass by themselves |
| Factory-reset hold | Cancels itself without a display, as before |

## Bench plan for the first G3 session

I am present and have approved the session; the G3 is marked in use for it. esptool 5.3.1 with its RAM helper. At 460800 baud the connection dropped once right after the speed change, then worked; 115200 was reliable for the writes. Automatic entry over the CH340 does not work. Enumerate the CH340 port fresh; record no port, MAC or address here.

**The cover comes off once.** One BOOT + RESET in step 1 starts download mode, and the board then stays in esptool's RAM helper through step 4: every call uses the same `-b` speed and ends with `--after no-reset-stub`, and from the second call on each starts with `--before no-reset-no-sync`. Keep the power on between the calls. The cover goes back on only after step 5 has shown that the serial command works.

| Step | Device | Action | Info |
|---|---|---|---|
| 1 | G3 | Antenna on, cover off. Hold BOOT, press and release RESET, release BOOT. `esptool --chip esp32s3 -b 460800 --before no-reset --after no-reset-stub flash-id`, then `get-security-info` in the same helper. | Expect secure boot and flash encryption off, 8 MB flash, 8 MB PSRAM (as 2026-09-16). Stop if anything differs. |
| 2 | G3 | Full read-only read, twice: `read-flash 0 0x800000` to two files in the G3 backup folder. SHA-256 both. | Both must match each other. Compare with the verified factory image of 2026-09-16 (SHA-256 `cc9a404c…eb86ba23`). Expected: equal outside NVS (0x9000-0xD000), since stock NVS changes in normal use; the same ranges check as 2026-09-20. Both reads hold the Wi-Fi settings saved on the factory page: private, never published. |
| 3 | G3 | Restore rehearsal: write the whole factory image `stock-read-1.bin` at 0x0 (`write-flash 0 …`), read 8 MB back, SHA-256. No restart. | Readback must equal `cc9a404c…`. This proves the full-image restore before any change (passed 2026-12-26). The stock firmware is not started here, because that would end download mode; the readback shows every byte is back. If it fails, stop and stay in the helper. |
| 4 | G3 | Still in the helper: `erase-flash`, then write the G3 gateway image: bootloader 0x0, table 0x8000, app 0x10000, from one build folder. Read back the three ranges and compare. Then `write-mem 0x6000812C 0` with `--after watchdog-reset`, and read the serial log. | Image built from the PR's merge commit with the bench's own settings file; never committed or backed up (it holds the Wi-Fi password). Boot log: `download mode: serial command ready`, `lu_ident … board=thinknode-g3 profile=gateway`, `board_check g3 … -> g3`, `lora_link … board=thinknode-g3 radio=lr1262 tx_setpoint_dbm=2`, `lora_link start ok`, `board identity: created`, `saved region: stored`, `lora_link transmit allowed region=1`. The settings file needs the `region=us915` line, and the antenna is on before power. Stop on a panic or boot loop, or on any other identity or region line. |
| 5 | G3 | Cover still off. Send the serial command ([script](#download-mode-without-opening-the-case-ot-0693)) and wait 10 s. `flash-id` with `--before no-reset --after no-reset-stub`, then leave as in step 4. Send the command once more and unplug the power instead. **Then close the cover.** | The ROM's `rst:` and `boot:` lines with `DOWNLOAD(USB/UART0)`, then `waiting for download`, and no app log in the 10 s; `flash-id` answers. After both ways out the app starts by itself, with `kept` for identity and region. If any of this fails, record the serial text and leave the cover off: the next write needs the buttons. |
| 6 | G3 | Memory: read the heartbeat for 15 minutes idle with Wi-Fi joined. | `internal_minimum` ≥ 16 KB, `dma_largest` ≥ 8 KB, `spi_failed=0`, no panic or `Failed to allocate`. |
| 7 | PC + G3 | Start `tools/gateway_link_client.py --port 8090 --server <TS-002>` on the PC (the image's `server_host` is the PC, port 8090). `list`, then `create "G3 bench" optional`, then `invite "G3 bench"`. No phone has touched the G3. | The client shows the board connected as dev-1; `create` answers OK, version 1; a QR code opens. `unavailable` means no identity. Serial: `lora_link transmit allowed region=1`; `held` means no saved region (see `saved region:` at start). |
| 8 | Phone + its Heltec board, G3 | Scan the QR code within 3 minutes and join, with sharing on, the Heltec board a few metres from the G3. Then `roster`, and `send "G3 bench" Hello`. This is the radio check in both directions: a join needs both. | `member.joined` in the client, `connected` in the roster, the text on the phone, `delivery` 1 of 1. G3 heartbeat: `rx` rising, `tx` completed equal to attempts. On a failure, use the table below. |
| 9 | Phone, TS-002 | Send a group text from the phone; wait for a position with a GPS fix. | Both show in the client and on TS-002. |
| 10 | G3 | Restore: serial command, `erase-flash`, write the whole factory image at 0x0, read back 8 MB, SHA-256 `cc9a404c…`; leave as in step 4, 30 s serial. Unless I decide to leave the Trail image on it. | Stock Wi-Fi logging back. The stock firmware has no serial command, so the next Trail write needs the cover off again. Delete the gateway image and its build folder. Mark the boards free. Record the session in the device record. |

### If step 8 fails: which radio pin

First check `lora_link transmit allowed` and `lora_link start ok`, and that the Heltec board hears another Heltec. Then read `lora_link counters` on the G3 after it has tried to send:

| G3 counters | Heltec hears the G3 | Points to | Next check |
|---|---|---|---|
| `tx=0/0` and the radio in fault after the first send; `rx=0` | No | **DIO1 (GPIO15).** Every send starts with a channel check that waits for DIO1 for 30 ms; no signal there is a fault. Reception waits for the same pin. | Poll the radio's interrupt status over SPI in a diagnostic image: done bits there with GPIO15 low confirm it. |
| `tx=n/n`; `rx=0` or only at a few centimetres | No, or only at a few centimetres | **Switch supply (GPIO45).** The radio finishes its sends, but the switch is unpowered, so both directions are weak. | Measure GPIO45 and LR1262 pad 16: high while the radio runs. |
| `tx=n/n`; `rx` rising at normal strength | No, or very weak | **DIO2 not reaching TX/RX_EN (pad 15).** The switch has power but stays in receive. | Pad 15 should go high during a send. |
| `tx=n/n`; both directions weak by about the same amount | Weak | Switch direction reversed, or the antenna path | Compare the received strength (RSSI) with a Heltec in the same spot, then pad 15 as above. |

The table comes from the driver code and the LR1262 datasheet; no fault has been seen on a board.

## Firmware porting preflight (`docs/firmware-porting-lessons.md`)

| Item | Result |
|---|---|
| 1. Target boundary | Recorded above: board and revision, MCU, flash and PSRAM, radio, table, app offset, inputs, console, reset (manual BOOT/RESET), toolchain ESP-IDF 6.0.2. Radio region US915 (confirmed when the unit was bought). Capabilities not present are left out, not advertised. |
| 2. Reproducible bytes | The target's reproducible-build settings apply unchanged. A second clean build and a byte comparison were not run for this increment (no image is being released); the bench builds from the merge commit. |
| 3. Boot, USB, serial, reset | The console is the CH340 on UART0, not native USB, so opening the port does not restart the board through USB re-enumeration; the CH340's DTR and RTS do not reset the board (six sequences tried, 2026-12-26). The first entry is by hand, later ones by the serial command (OT-0693). |
| 4. Concurrency | Same tasks as the Heltec gateway build. The G3 adds one task, which reads the serial console and shares no state with the rest, and one restart handler, which drives GPIO45 low; at Bluetooth start it leaves the pairing window closed. |
| 5. Persistence | The identity made at first start uses the existing record and is never written over a stored, damaged or lost one; host tests cut the power before and after each storage call of the first save. The region uses the record a phone writes and never replaces a stored, damaged or unknown one. `ot_state` only moves; the storage code checks the found partition against the address and size of the board. First boot on an erased chip, so no stock data is read as Trail data. |
| 6. Composed target | Host tests: the LoRa driver built for the G3 (every shared driver group, G3 pins and RF switch, memory check), the board selection rules, the target file inventory, the serial command (only the exact line counts), the factory-reset storage on each board's own partition table (OT-0695), a whole group join with no display on either side or both (OT-0699). The G3 gateway image builds with DIO / 8 MB / 40 MHz flash arguments, octal PSRAM, UART console and the 8 MB table (checked in the generated sdkconfig and flash arguments). |
| 7. Hardware | First start 2026-12-26, see [First start](#first-start-2026-12-26); the second start, with OT-0695, ran completely: identity, region, radio and Wi-Fi. A whole group join is still open. Restoration route: the verified 8 MB factory image, rehearsed before the first Trail write. |

## Open

- The radio on air with DIO1 15, VDD_SW 45, DIO2 as TX/RX switch and the TCXO at 3.0 V: the radio check (step 8) tests them together.
- Ethernet pins, if Ethernet is ever wanted instead of Wi-Fi.
- A whole group join, then a text both ways (steps 8 and 9).
- No ELECROW schematic or GPIO table exists that we have found; a request to ELECROW would settle most of the above.
