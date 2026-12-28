# Heltec WiFi LoRa 32 V4.3: engineering journal

Append-only. One entry per working session on MeshTrail Firmware for the
Heltec WiFi LoRa 32 V4.3 (PCB print `HTIT-WB32LAF V4.3`), issue #385, newest
at the bottom. Entries are never rewritten: a correction is a new entry with
`corrects: W-nnn`, and the only addition allowed to an earlier entry is a
dated line in its Later findings (see [the journal template](../../templates/journal-entry.md)
and [ID scheme](../../README.md#ids)).

The first V4.3 unit for MeshTrail is **board C**, the third board for group
tests (Trail V1 F8 step M8). It is the second of the owner's two V4.3 boards;
the first one runs Meshtastic as MeshParty's test radio and is not part of
this work.

Related records: [pre-mortem](PREMORTEM.md) · [pin map](PINMAP.md) · owner's
workbook in the Portfolio, `devices/HELTEC-V4.3.md` (summary).

## W-001: Baseline, the V4.3 records, photos and the earlier candidate

- date: 2026-12-04
- stage: 1 (desk) and 3 to 4 (the earlier local candidate)
- author: Claude (session heltec-v43-radio-off), reconstructed from the Portfolio records and Git; not a record of a live session
- hardware: none (this entry and the work it reconstructs used no device)
- go-ahead: none needed (no hardware, D-234)
- commits: 453a50c8 (local branch `feat/v43-radio-off`, never pushed)
- issue: #385
- refs: I-085, D-142

### Goal

Give the V4.3 journal a starting point that matches what already exists,
before the first code written under Firmwright (W-002). Only facts found in
the Portfolio records, the Codex reports and Git are written here; everything
else is marked unknown.

### Done

History, from the records:

| Date | What | Source |
|---|---|---|
| 2026-11-19 | Owner photos of the two new Heltec V4 boards show the PCB print `HTIT-WB32LAF V4.3`. One photo of a current board shows `HTIT-WB32LAF V4.2` (boards A and B). | Portfolio ISSUES I-085 |
| 2026-11-20 | Codex desk assessment: the V4.3 drawing uses a KCT8103L front end with CTX moved to GPIO5 and CPS to SX1262 DIO2; GPIO46 no longer controls the front end. The V4.2 image drives GPIO7, 2 and 46, so it must not run on V4.3. USB, chip family and flash size cannot tell V4.2 from V4.3. | `D:\LimitedUnderground\Build\codex-v43-research\out\REPORT.md` |
| 2026-11-20 | Owner decision D-142: a radio-off V4.3 build first, for the documented R2 / KCT8103L population; transmit off until Heltec answers the FCC inquiry and a separate RF check is approved. | Portfolio DECISIONS D-142 |
| 2026-11-20 | Local candidate `453a50c8` (Codex): a sibling ESP-IDF project `heltec_v43_r2_radio_off` that wraps `app_main` of the V4.2 bench application, checks 16 MiB flash and 2 MiB PSRAM, then drives GPIO2, GPIO7 and GPIO12 low and starts the full shared application (Bluetooth included). Two identical 608,272 B images, 0 warnings, 12 host cases. Built on base `3cd0e123`, before the 16,384 B main-task floor (I-149). Never pushed; bundle `v43-radio-off.bundle`. GPIO5 (CTX) was left undriven. | `REPORT-2.md` in the same folder |
| 2026-12-01 | Owner photos while unpacking: back of one board with the `HTIT-WB32LAF V4.3` print, FCC and CE marks (no FCC ID visible), the ESP32-S3 package, the IPEX socket and the 8-pin GNSS socket; front with OLED, "V4" mark, PRG and RST buttons, USB-C; a close-up of two parts marked `9A2A` and one marked `K`. Chip, PSRAM and front-end markings are not readable in the photos. | Portfolio `devices/HELTEC-V4.3.md` log |
| 2026-12-01 | Owner assembled one V4.3 board in a case of a different colour from boards A and B and installed Meshtastic on it for MeshParty (version, region and MAC not recorded). The second V4.3 board was not assembled. | Same |
| 2026-12-03 | Lessons from boards A and B applied to the V4.3 plan (L-06, L-07, L-12, L-22, L-23, L-24, L-18, L-25). | Same, "Lessons to apply" |

### Commands

None in this entry (records only).

### Results

| Check | Result | Source |
|---|---|---|
| Unit identity of board C (PCB print, SKU, front-end marking, MAC) | Unknown: not read yet | Portfolio workbook |
| Factory firmware of board C | Unknown: not saved, not read | Portfolio workbook |
| Earlier candidate `453a50c8` images | 608,272 B, SHA-256 `44d196c3…629a`, two equal builds; never on hardware | `REPORT-2.md` |

### Dead ends

- The earlier candidate started the whole V4.2 bench application on V4.3
  (Bluetooth, buttons, battery, GNSS) behind an `app_main` wrapper, left CTX
  (GPIO5) undriven and held the radio only from `app_main`. W-002 replaces it
  with a small target in the pattern of the Wio radio-off target and a
  bootloader hook; `453a50c8` is not used.

### Decisions

- decision: D-142 (radio-off V4.3 build first), D-234 (no-hardware work
  proceeds), D-248 (device records in detail), D-250 to D-255 (Firmwright)

### Back-references

- lesson: L-01 (board identity first), L-07 (stack floor)

### Next

W-002: the radio-off target written and documented with Firmwright.

### Later findings

## W-002: Radio-off build-only target, pin map from the exact-print schematic, stage-1 bench plan

- date: 2026-12-04
- stage: 1 (desk: pin map), 3 (build), 4 (host tests)
- author: Claude (session heltec-v43-radio-off, started from the Firmwright coordinator session)
- hardware: none (build only)
- go-ahead: none needed (no hardware, D-234)
- commits: 5165d4ff
- issue: #385
- refs: I-085, D-142, R-01, R-02, R-07, R-10, R-11

### Goal

Build the D-142 radio-off MeshTrail Firmware target for the Heltec V4.3,
documented with Firmwright from the first line: pin map from the exact-print
schematic, front end unpowered and SX1262 in reset from the earliest point,
display and USB serial working, upload refused, host tests, an offline build
with its hashes, and the owner-present stage-1 plan for board C.

### Done

1. Downloaded Heltec's exact-print `HTIT-WB32LAF_V4.3.pdf` and the V4.2
   `WiFi_LoRa_32_V4.2.pdf` (official Heltec download servers, D-235), and
   PyMuPDF 1.26.5 from PyPI to read them (the local xpdf `pdftotext` has no
   word positions and there is no `pdftoppm`). Rendered the MCU, power, RF and
   SX1262 areas of each sheet and traced every net to its ESP32-S3 pin:
   [PINMAP.md](PINMAP.md).
2. Found on the drawing, not in the earlier records: the Vfem enable (GPIO7)
   has a 5.1 MΩ pull-up (R41) and CSD has a 10 kΩ pull-up **to Vfem** (R33),
   while V4.2 pulls CSD down (R4). So on V4.3, whenever GPIO7 and GPIO2 are
   not driven, the front end is powered and in LNA receive (CTX is pulled
   down by R40, so never transmit). This is why the hold must start in the
   bootloader (pre-mortem R-02).
3. New target `firmware/targets/heltec_v43_radio_off` (commit `5165d4ff`):
   - `board/heltec_v43_board.h`: C/C++ header with the pin map and the hold
     sequence (`PA_CTX` GPIO5, `PA_CSD` GPIO2, `VFEM_Ctrl` GPIO7, `LoRa_RST`
     GPIO12, all low, latch before output) behind a small GPIO port, so the
     bootloader, the app and the host tests share one table;
   - `board/heltec_v43_radio_hold_esp.h`: the ESP32-S3 register port (ROM GPIO
     helpers, GPIO and IO MUX registers only), refusing any pin but the four;
   - `bootloader_components/radio_hold_boot`: `bootloader_before_init()`
     applies the hold at the very start of the second-stage bootloader;
   - `main/app_main.cpp`: applies the hold again as its first statement, then
     boot line, build identity, unit MAC, per-pin hold state, self-check
     (shared-code device-name round trip, hold readback, ESP32-S3, 16 MiB
     flash, 2 MiB PSRAM), OLED, and a heartbeat every 10 s with uptime, hold
     state, main-task stack low-water mark and free heap; a hold readback
     fault is printed and the hold driven again;
   - the 41 shared component sources of the V4.2 default build, unchanged;
     no Bluetooth (`CONFIG_BT_ENABLED=n`), no Wi-Fi, no SPI, no RadioLib, no
     component manager;
   - every flash and erase target depends on `v43_upload_refused`, which fails;
   - V4.2 partition table, 16 MiB QIO flash, quad PSRAM (a missing or octal
     PSRAM does not stop the boot; the self-check reports it), 16,384 B
     main-task floor.
4. Host tests `tests/host/heltec_v43_board_tests.cpp` and
   `tests/host/heltec_v43_radio_off_target_tests.py`, registered in
   `tools/Test-Host.ps1`.
5. Registered the device `heltec-v4.3` in `.claude/hooks/firmwright/config.json`
   ahead of `heltec-v4` (the first matching hint wins): hint
   `heltec[_-]?v4[.]?3`, paths `firmware/targets/heltec_v43_*` and this
   folder, this journal, transcripts to
   `D:\LimitedUnderground\Backup\TRL-FW\heltec-v4.3\transcripts`. This
   session was started from the workspace folder, which does not load Trail's
   hooks, so it could change `config.json` (README, "Changing the hooks").
6. Built the committed target twice from empty folders, offline; inspected
   the bootloader and app ELF files.
7. Created GitHub issue #385 for the V4.3 port.

### Commands

Worktree `D:\LimitedUnderground\Build\worktrees\trl-v43-fwr`, branch
`feat/heltec-v43-radio-off` from `origin/main` `34594e25`.

Builds, by `D:\LimitedUnderground\Build\trl-v43-fwr\Build-HeltecV43RadioOff.ps1 -Label <a|b>`
from PowerShell 7 (ESP-IDF's export refuses Git Bash / MSYS). The script sets
a dead proxy (no network), `IDF_COMPONENT_CHECK_NEW_VERSION=0`,
`SOURCE_DATE_EPOCH` = the commit time of `HEAD`, dot-sources
`export.ps1` of the ESP-IDF v6.0.2 install (`%USERPROFILE%\esp\esp-idf-v6.0.2`), and runs in
`firmware\targets\heltec_v43_radio_off`:

    idf.py --no-ccache -B D:\LimitedUnderground\Build\trl-v43-fwr\out\build-<label> -DSDKCONFIG=D:\LimitedUnderground\Build\trl-v43-fwr\out\build-<label>\sdkconfig -DIDF_TARGET=esp32s3 -DCCACHE_ENABLE=0 build

ELF checks (xtensa `nm` from the ESP-IDF toolchain):

    xtensa-esp32s3-elf-nm.exe <build>\bootloader\bootloader.elf | Select-String 'bootloader_before_init|bootloader_hooks_include'
    xtensa-esp32s3-elf-nm.exe -C <build>\heltec_v43_radio_off.elf | Select-String 'esp_wifi_init|esp_bt_controller|nimble|ble_hs|RadioLib|SX126|SX1262|esp_phy_enable'

Flash refusal: every flash and erase rule in `<build>\build.ninja` was read
for the order-only dependency `|| v43_upload_refused` (no flash command run).

Host tests, from the worktree root:

    C:\msys64\ucrt64\bin\g++.exe -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 tests\host\heltec_v43_board_tests.cpp -o D:\LimitedUnderground\Build\trl-v43-fwr\out\heltec_v43_board_tests.exe
    D:\LimitedUnderground\Build\trl-v43-fwr\out\heltec_v43_board_tests.exe
    python -X utf8 -B tests\host\heltec_v43_radio_off_target_tests.py
    python -X utf8 -B tests\host\firmwright_hooks_tests.py
    python -X utf8 -B tests\host\wio_tracker_l1_target_tests.py
    python tools\firmwright\fwr.py check --base origin/main --portfolio C:\Projects\LimitedUnderground\Portfolio

Downloads (D-235), stored in `D:\LimitedUnderground\Build\trl-v43-fwr\`:

| File | Source | SHA-256 |
|---|---|---|
| `sources\HTIT-WB32LAF_V4.3.pdf` | `https://resource.heltec.cn/download/WiFi_LoRa_32_V4/Schematic/HTIT-WB32LAF_V4.3.pdf` | `b846f7bbdb156ad938e3df34b8803de63e8180b9895417d6206e2094f429a2e1` |
| `sources\WiFi_LoRa_32_V4.2.pdf` | `https://s.heltec.cn/download/WiFi_LoRa_32_V4/Schematic/WiFi_LoRa_32_V4.2.pdf` | `397c5d470be4185ea84597f7fa604e940d90849bcfada22be5820031c3f5866b` |
| `wheels\pymupdf-1.26.5-cp39-abi3-win_amd64.whl` | PyPI, `pymupdf==1.26.5` | `39a6fb58182b27b51ea8150a0cd2e4ee7e0cf71e9d6723978f28699b42ee61ae` |

Toolchain:

| Part | Version |
|---|---|
| ESP-IDF | v6.0.2 at `%USERPROFILE%\esp\esp-idf-v6.0.2` |
| Compiler | xtensa-esp-elf GCC 15.2.0 (`esp-15.2.0_20251204`) |
| Python (ESP-IDF venv) | 3.14.6 (`idf6.0_py3.14_env`) |
| Host compiler | MSYS2 UCRT64 g++ |

### Results

Build of commit `5165d4ff` (`build-a` and `build-b`, empty folders,
offline): both pass with **0 warnings**, and every output file is
byte-identical between the two builds. Logs and receipts:
`D:\LimitedUnderground\Build\trl-v43-fwr\out\build-a.log`, `build-a.json`,
`build-b.log`, `build-b.json`.

| File (flash offset) | Bytes | SHA-256 (both builds) |
|---|---|---|
| `heltec_v43_radio_off.bin` (0x10000, app) | 182,464 | `c993f990302ceac4bc4ece9ddbe3c73c839365f15cfa6509e4312e939a9c645b` |
| `bootloader\bootloader.bin` (0x0) | 22,816 | `b67d9aed6555d283446af5ce18aeec45c232a56baebc6a5e988e02f14710fd50` |
| `partition_table\partition-table.bin` (0x8000) | 3,072 | `f3372a1f30cbdd98d6fbcf7808c85c46dcaa249105ba9da883ef21e05efe90a4` |
| `ota_data_initial.bin` (0x9000; written too, see W-003) | 8,192 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `heltec_v43_radio_off.elf` | 4,019,608 | `3b05bf0aee48b2bfb70d55607921eeccaff46548c13f8d25e358e40c0ecd754f` |

The app partition is 0x4F0000 (5,177,344 B), so the app uses 3.5 % of it.
ELF size: text 126,559 B, data 55,796 B, bss 360,037 B.

| Check | Result |
|---|---|
| Bootloader ELF has the hook | `bootloader_before_init` and `bootloader_hooks_include` present (`T`) |
| App ELF free of radio code | 0 symbols matching Wi-Fi init, BT controller, NimBLE, RadioLib, SX126x, PHY enable |
| Shared code linked | `encode_device_name_payload`, `draw_text_row` present |
| Generated sdkconfig | `# CONFIG_BT_ENABLED is not set`, `CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384`, `CONFIG_ESPTOOLPY_FLASHSIZE="16MB"`, `CONFIG_SPIRAM_IGNORE_NOTFOUND=y` |
| Flash refusal in `build.ninja` | `flash`, `app-flash`, `bootloader-flash`, `partition-table-flash`, `otadata-flash`, `erase-flash`, `erase-otadata`: each has `v43_upload_refused` as an order-only dependency, so the refusal fails before the esptool command |
| `heltec_v43_board_tests.exe` | PASS |
| `heltec_v43_radio_off_target_tests.py` | PASS |
| Mutations | CTX hold level set to 1: board test fails (4 failures); bootloader hook body emptied: target test fails. Both reverted. |
| `firmwright_hooks_tests.py` with the new config | 43 tests OK |
| `wio_tracker_l1_target_tests.py` | PASS |
| `fwr.py check --base origin/main --portfolio …` | 0 problems |
| `check_repository_docs.py --base-ref origin/main` | passed |
| Full `tools/Test-Host.ps1` locally | Not run (CI runs it) |
| Firmwright evidence log | No automatic entries: this session's hooks were not loaded (session started from the workspace folder; see Portfolio I-227). The builds are recorded here and in the receipts above instead. |

The trial builds before the commit (`trial1` failed, see Dead ends; `trial3`
passed) produced the same app and bootloader bytes as `5165d4ff`.

This file set is superseded by the `8484fa51` builds in W-003 (RTC pad-hold
release); use those for the bench.

### Dead ends

- First trial build failed on `-Werror=format-truncation` in the OLED line
  buffer (22 bytes for a formatted memory line); the buffer is now 48 bytes
  and `draw_text_row` clips to one row.
- A first `config.json` edit wrote the hint with a backslash (`v4\.?3`),
  which is invalid JSON; the hint now uses a character class (`v4[.]?3`).
- Building from Git Bash fails: ESP-IDF's `export.ps1` refuses MSYS. Builds
  run from PowerShell 7.
- `CONFIG_ESP_WIFI_ENABLED` cannot be set off (it has no prompt in Kconfig),
  so the build checks Bluetooth only and the host test checks no component
  asks for `esp_wifi`; the ELF check confirms no Wi-Fi symbols.
- An `ESP_SYSTEM_INIT_FN` early hook in the app was not used: it is a private
  ESP-IDF interface checked in ESP-IDF's own CI. The bootloader hook is
  earlier anyway.

### Decisions

- decision: D-142, D-234, D-235 (downloads), D-255 (go-ahead for the bench
  write)
- Claude's design choices, for owner review in the PR: a small Wio-style
  target instead of the earlier `app_main` wrapper around the V4.2
  application; hold order CTX, CSD, VFEM, RESET; hold from the bootloader;
  boot on with a self-check failure for wrong PSRAM instead of stopping, so
  the screen can say why.

### Back-references

- lesson: L-01, L-06, L-07, L-12, L-24
- risk: R-01, R-02, R-07, R-10, R-11 (see the [pre-mortem](PREMORTEM.md))
- pin: PA_CTX, PA_CSD, VFEM_Ctrl, LoRa_RST

### Next

Stage-1 bench session for board C: the step table is in W-003, Next. It
replaces the first version written here (review of PR #386: enter download
mode on first power-up, write the OTA data too, restore command).

After stage 1: the Bluetooth and storage board layer (build-only), then F8 M8
needs the full MeshTrail application with the radio, which waits for the pin
confirmation above and the D-142 RF review.

### Later findings

- 2026-12-15 commit 5165d4ff is not on main: PR #386 was squash-merged as 5ab055c4 (found by the I-218 checker work, W-013)

## W-003: Review fixes: RTC pad-hold release, KCT8103L mode table, bench plan corrected

- date: 2026-12-04
- stage: 3 (build), 4 (host tests)
- author: Claude (session heltec-v43-radio-off), from the independent review of PR #386 at `b4849b32` relayed by the coordinator session
- hardware: none (build only)
- go-ahead: none needed (no hardware, D-234)
- commits: 8484fa51
- pr: #386
- issue: #385
- refs: I-085, D-142, R-02, R-06, R-15

### Goal

Fix what the review of PR #386 found before it is merged: a CI failure, text
damaged by escape sequences, the CTX role, a way round the hold, a test gap
and four bench-plan steps.

### Done

1. **RTC pad holds (code, `8484fa51`).** The hold now first releases any RTC
   pad hold on each of its four pins (bit n of `RTC_CNTL_PAD_HOLD_REG`; on the
   ESP32-S3 the RTC IO number of GPIO0 to 21 is the GPIO number, checked in
   ESP-IDF's `rtc_io_periph.c`) and clears the pad's RTC mux bit (`MUX_SEL`,
   bit 19 of `RTC_IO_TOUCH_PADn_REG`), then presets the latch and enables the
   output. Meshtastic, which runs on the owner's other V4.3, calls
   `rtc_gpio_hold_en` on GPIO2, 5, 7 and 12 before sleep, and a pad hold
   survives a software reset, so a leftover hold would have frozen the pins
   against the register writes. The fault readback now also reports an
   engaged hold or RTC mux. The image does not latch a hold itself: a later
   image (a restored factory or Meshtastic image) would otherwise find the
   pads stuck low. New pre-mortem row R-15.
2. **CTX role.** CTX was described as "transmit path". From the KCT8103L
   table quoted in Meshtastic `variants/esp32s3/heltec_v4/variant.h` (read
   2026-12-04; the datasheet itself was not available): CSD=0 is shutdown;
   with CSD=1 and CPS=0, CTX=0 is receive with the LNA and CTX=1 is receive
   bypass; transmit needs CSD=1, CTX=1 and CPS=1. Fixed in
   `heltec_v43_board.h` and [PINMAP.md](PINMAP.md), which now holds the mode
   table marked as vendor-derived and not verified. The hold (all low) is
   shutdown either way.
3. **Target test.** `heltec_v43_radio_off_target_tests.py` now requires every
   `pin_bit_mask` and `gpio_set_level` in `app_main.cpp` to name only
   `HV43_GPIO_VEXT_CTRL`, forbids pad-hold calls in the app, and checks the
   register port's release and hold bits. It also had a backspace byte where
   the `\b` of the forbidden-API regex belonged (the same escape problem as
   item 4), so that check matched nothing; fixed.
4. **Journal text.** W-002 had a local Windows user path (the CI
   publication-safety scan failed on it) and two paths damaged by escape
   sequences when the entry was written by a script (a TAB and two backspace
   bytes). Corrected in W-002, which is not merged yet; the file has no
   control characters left.
5. **Bench plan** (Next, below; replaces the W-002 version): enter download
   mode on the first power-up, so the unknown factory firmware never runs
   (it might transmit); write `ota_data_initial.bin` at 0x9000 with the other
   three files, so the factory app boots for certain; the exact restore
   command next to the last step (R-06).
6. Rebuilt `8484fa51` twice from empty folders.

### Commands

Same build script and checks as W-002, labels `c` and `d`:

    D:\LimitedUnderground\Build\trl-v43-fwr\Build-HeltecV43RadioOff.ps1 -Label c
    D:\LimitedUnderground\Build\trl-v43-fwr\Build-HeltecV43RadioOff.ps1 -Label d

Host tests and mutations, from the worktree root:

    C:\msys64\ucrt64\bin\g++.exe -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 tests\host\heltec_v43_board_tests.cpp -o <out>\heltec_v43_board_tests.exe
    python -X utf8 -B tests\host\heltec_v43_radio_off_target_tests.py
    python tools\firmwright\fwr.py check --base origin/main --portfolio C:\Projects\LimitedUnderground\Portfolio
    python tools\check_repository_docs.py --base-ref origin/main

### Results

Build of commit `8484fa51` (`build-c` and `build-d`, empty folders,
offline): both pass with **0 warnings**, and every output file is
byte-identical between the two builds. Receipts:
`D:\LimitedUnderground\Build\trl-v43-fwr\out\build-c.json` and `build-d.json`,
logs beside them. **This is the file set for the bench.**

| File (flash offset) | Bytes | SHA-256 (both builds) |
|---|---|---|
| `bootloader\bootloader.bin` (0x0) | 22,992 | `ca61ded0c7e0057778562e55fc0a18740d9593b7c959c465d9e4c4474cb91abc` |
| `partition_table\partition-table.bin` (0x8000) | 3,072 | `f3372a1f30cbdd98d6fbcf7808c85c46dcaa249105ba9da883ef21e05efe90a4` |
| `ota_data_initial.bin` (0x9000) | 8,192 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |
| `heltec_v43_radio_off.bin` (0x10000, app) | 182,688 | `07488dcce3728dfc5d541e4d43b47235db29ace62a255017c65d846563b863b5` |
| `heltec_v43_radio_off.elf` | 4,021,328 | `54778251d225dc4229484d72225a7d3fbb1a7c19abb43b034471f63559f6fccb` |

| Check | Result |
|---|---|
| Bootloader ELF has the hook | `bootloader_before_init` present (`T`); the bootloader grew by 176 B with the release code |
| App ELF free of radio code | 0 symbols matching Wi-Fi init, BT controller, NimBLE, RadioLib, SX126x, PHY enable |
| `heltec_v43_board_tests.exe` | PASS, including the new `test_leftover_rtc_hold_is_released` |
| Mutation: release call removed from the hold | board test fails (8 failures); reverted |
| `heltec_v43_radio_off_target_tests.py` | PASS |
| Mutation: `pin_bit_mask = (1ULL << HV43_GPIO_VEXT_CTRL) \| (1ULL << 7)` in `app_main.cpp` | target test fails; reverted |
| `Test-PublicationSafety.py --root <worktree>` | PASS (the CI failure on W-002's user path is gone) |
| `fwr.py check --base origin/main --portfolio …` | 0 problems |
| `check_repository_docs.py --base-ref origin/main` | passed |
| Control characters in the records, target and tests | none |
| Full `tools/Test-Host.ps1` locally | Not run (CI runs it) |

### Dead ends

None.

### Decisions

- decision: D-142, D-234, D-255
- Not latching the pad hold after driving low (the review offered it as an
  option): it would keep the pins low through software resets, but a
  restored factory or Meshtastic image that does not release holds would
  then find its front end stuck off. The bootloader hook already re-drives
  the pins on every reset.

### Back-references

- corrects: W-002
- risk: R-02, R-06, R-15 (see the [pre-mortem](PREMORTEM.md))
- pin: PA_CTX, PA_CSD, VFEM_Ctrl, LoRa_RST

### Next

Stage-1 bench session for board C. Owner present, one device at a time, only
board C on the USB dock (D-142, AGENTS.md "Devices"). File set: the `build-c`
files of `8484fa51` (Results above), or a rebuild of the merged commit whose
hashes then go in that session's entry. `<build>` below is that folder; its
name contains `heltec_v43`, so the flash gate assigns the commands to
`heltec-v4.3`. The esptool commands need the owner's go-ahead first (D-255):
`New-GoAhead.ps1 -Device heltec-v4.3 -Session <id>`, run by the owner.

| Step | Device | Action | Info |
|---|---|---|---|
| 1 | Board C (the unassembled V4.3), owner | Read and photograph the PCB print, the front-end part U8 marking, the ESP32-S3 marking and the label; put a "C" label on the case. | Must read `HTIT-WB32LAF V4.3`, U8 `KCT8103L` (or record what it says), ESP32-S3R2. Anything else: stop, no write (R-03). Keep MeshParty's V4.3 and boards A and B unplugged (R-04). |
| 2 | Board C, PC, owner | Antenna on the IPEX LoRa socket. **Hold PRG while plugging in USB** and release it after Windows has found the device, so the board starts in ROM download mode and the unknown factory firmware never runs (it might transmit). Note the COM port. Then read the identity: `python -m esptool --chip esp32s3 --port COMn --before no-reset --after no-reset read-mac` and `… flash-id`. | Record MAC, flash size (16 MiB expected) and chip revision. The MAC is board C's identity for every later step (R-04). If the board was plugged in without PRG by mistake, unplug at once and note it. |
| 3 | Board C, PC | Save the whole flash twice: `python -m esptool --chip esp32s3 --port COMn --before no-reset --after no-reset read-flash 0x0 0x1000000 D:\LimitedUnderground\Backup\TRL-FW\<date>_heltec-v4.3-boardC-factory\heltec-v4.3-boardC-factory-a.bin`, then the same to `…-b.bin`. | Each 16,777,216 B; the two must be byte-identical with equal SHA-256. If the whole chip reads as 0xFF, record "blank". A failed read stops the session (R-05, L-12). |
| 4 | Board C | Still in download mode: measure Vfem (U3 output, C15/C16) to GND, and the USB current. | M-01 Vfem in ROM download mode (R-02 expects about 3.3 V), M-02 current in download mode. |
| 5 | Board C, PC, owner | Write the radio-off file set once, all four parts: `python -m esptool --chip esp32s3 --port COMn --before no-reset --after hard-reset write-flash 0x0 <build>\bootloader\bootloader.bin 0x8000 <build>\partition_table\partition-table.bin 0x9000 <build>\ota_data_initial.bin 0x10000 <build>\heltec_v43_radio_off.bin` | Check the four SHA-256 values against Results before writing. Not the app alone: the bootloader carries the hold (R-11); the OTA data makes the factory app the one that boots. |
| 6 | Board C, PC | Open a log tool that keeps the port open (L-06), then power-cycle the board by unplugging and replugging (without PRG). | Expect: boot line `MeshTrail Firmware: Heltec V4.3 radio-off build-only image. Radio held off.`, `build heltec_v43_radio_off v43-radio-off-dev`, `unit mac` equal to step 2, `radio hold: PA_CTX(GPIO5)=low PA_CSD(GPIO2)=low VFEM_Ctrl(GPIO7)=low LoRa_RST(GPIO12)=low`, `self-check PASS`, `display on`, then a heartbeat every 10 s with `radio_hold=held`. |
| 7 | Board C | Check the display. | `MESHTRAIL`, `HELTEC V4.3 TEST`, `RADIO OFF`, `SELF-CHECK PASS`, `FLASH 16M PSRAM 2M`, uptime counting, `BUILD ONLY`. A dark screen with `display on` on USB points at Vext polarity (R-09). |
| 8 | Board C | With the image running: measure Vfem and the voltage at GPIO7 (R41 side) and GPIO2 (R33 side); USB current. | M-03 Vfem running (expect 0 V), M-04 GPIO7 (expect 0 V), M-05 GPIO2 (expect 0 V), M-06 current running. A non-zero Vfem means the hold is not holding: stop and unplug. |
| 9 | Board C, PC | Press RST once; reopen the log if the port dropped. | Same boot lines; heartbeat resumes; `stack_free_min` recorded (L-07). |
| 10 | Board C | Leave it running for 10 minutes. | Heartbeats continuous, `radio_hold=held` every time, no restart. |
| 11 | Owner | Decide the board's next state: keep the radio-off image (default) or restore the saved flash. | To restore: enter download mode as in step 2, then `python -m esptool --chip esp32s3 --port COMn --before no-reset --after no-reset write-flash 0x0 D:\LimitedUnderground\Backup\TRL-FW\<date>_heltec-v4.3-boardC-factory\heltec-v4.3-boardC-factory-a.bin` (the whole 16 MiB, image and storage from the same moment, R-06), then `read-flash 0x0 0x1000000 <…-restored.bin>` and compare its SHA-256 with copy a. Record the result in the session's W-entry and the Portfolio workbook; MEASUREMENTS.md gets M-01 to M-06; PINMAP rows checked go to Verified on hardware only with W- and step numbers. |

Stop conditions at any step: wrong PCB print or front-end marking, a second
V4.3 or a V4.2 board on the dock, the factory firmware started (no PRG), a
failed or unequal backup, `radio hold` showing FAULT, Vfem not near 0 V with
the image running, a boot loop.

### Later findings

- 2026-12-05 corrected-by: W-004 (KCT8103L mode table source and receive-LNA row)
- 2026-12-15 commit 8484fa51 is not on main: PR #386 was squash-merged as 5ab055c4 (found by the I-218 checker work, W-013)

## W-004: KCT8103L mode table from Heltec, Meshtastic citations removed

- date: 2026-12-05
- stage: 3 (build records)
- author: Claude (coordinator session), owner's request to add the MeshTrail orientation skill
- hardware: none (records and comments only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- pr: #388
- issue: #385
- refs: I-085, R-15
- corrects: W-003

### Goal

Remove Meshtastic source as the evidence for V4.3 hardware facts, as the
clean-room rule in AGENTS.md (item 15) requires, and cite the board maker
instead.

### Done

1. W-003 took the KCT8103L mode table from Meshtastic
   `variants/esp32s3/heltec_v4/variant.h`. It now comes from Heltec's "LNA
   Guide" (https://wiki.heltec.org/news/lna/lna, dated 2026-07-30, read
   2026-12-05), which lists the FEM control pins for the WiFi LoRa 32 V4.3
   (VFEM_Ctrl GPIO7, PA_CSD GPIO2, PA_CTX GPIO5, PA_CPS on SX1262 DIO2) and
   the mode table. PINMAP.md and the comment in `heltec_v43_board.h` now cite
   it.
2. One row differs from W-003: Heltec gives receive with the LNA as CSD=1,
   CTX=0 with CPS either level (W-003 had CPS=0). The other rows agree. The
   radio-off hold drives everything low, which is shutdown in both tables,
   so the image is unaffected.
3. The reason for releasing RTC pad holds (R-15, `heltec_v43_board.h`, the
   host test comment) no longer cites Meshtastic code; it rests on ESP-IDF's
   pad hold surviving a software reset. The behaviour is unchanged.
4. The KCT8103L datasheet itself is still not public: Kangxi's product
   portfolio marks it for NDA customers only.

### Commands

    python -B tools/check_repository_docs.py --base-ref origin/main
    python -B tests/host/repository_docs_tests.py
    python -B tests/host/heltec_v43_radio_off_target_tests.py
    python -B tools/firmwright/fwr.py check

### Results

All on commit 52b85ddb's tree, 2026-12-05:

- `check_repository_docs.py --base-ref origin/main`: "Repository documentation checks passed."
- `repository_docs_tests.py`: OK.
- `heltec_v43_radio_off_target_tests.py`: PASS.
- `fwr.py check --base origin/main`: 134 records, 0 problems.

No code changed (comments only in `heltec_v43_board.h` and the host test), so
no target rebuild was needed.

### Dead ends

Searched for the KCT8103L datasheet from Kangxi and distributors; only
gated downloads were found.

### Decisions

None.

### Back-references

- risk: R-15

### Next

Bench stage 1 on board C still waits for the owner (W-003 bench plan).

### Later findings

## W-005: Names of other mesh firmware removed from this device's records (D-262)

- date: 2026-12-07
- stage: 3 (build records)
- author: Claude (D-262 public-names session), coordinator's task
- hardware: none (records and comments only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #392
- refs: R-04
- decision: D-262

### Goal

Apply the owner's decision D-262: files that are or may become public do not
name other mesh firmware projects.

### Done

1. The journal introduction and PREMORTEM.md (R-04) now call the owner's
   other V4.3 "MeshParty's test radio" instead of naming its firmware.
2. W-001, W-003 and W-004 still name that firmware. Earlier entries are append-only, so they keep their wording
   unless the owner makes an exception; the list is in #392.

### Commands

    python -B tools/firmwright/fwr.py check --base origin/main --portfolio C:\Projects\LimitedUnderground\Portfolio
    python -B tools/check_repository_docs.py --base-ref origin/main

### Results

`fwr.py check`: 0 problems. Documentation check passed. No code changed for
this device, so no rebuild was needed.

### Dead ends

None.

### Decisions

- decision: D-262

### Back-references

None.

### Next

Unchanged from the previous entry.

### Later findings

## W-006: D-262 cleanup reverted (scope corrected)

- date: 2026-12-07
- stage: 3 (build records)
- author: Claude (coordinator)
- hardware: none (records and comments only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #392
- refs: R-04
- decision: D-262

### Goal

Undo W-005. The owner corrected the scope of D-262: it covers only the
Firmware Loader's board-identification research, not this device's records.

### Done

1. The journal introduction and PREMORTEM.md (R-04) are restored to their wording before Trail PR #393.
2. W-005 stays as written, because journal entries are append-only; this entry
   supersedes it.

### Commands

    python -B tools/firmwright/fwr.py check --base origin/main --portfolio C:\Projects\LimitedUnderground\Portfolio
    python -B tools/check_repository_docs.py --base-ref origin/main

### Results

`fwr.py check`: 0 problems. Documentation check passed. No code changed for
this device, so no rebuild was needed.

### Dead ends

None.

### Decisions

- decision: D-262

### Back-references

- journal-entry: W-005

### Next

Unchanged from the previous entry.

### Later findings

## W-007: Shared OTDC codec gains collected and the sender ID (I-213), radio-off rebuild

- date: 2026-12-07
- stage: 3 (build records)
- author: Claude (I-213 firmware subagent)
- hardware: none (build only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #366
- refs: I-213
- decision: D-264

### Goal

Trail OT-0395 changes the shared OTDC direct-conversation codec
(`companion_direct_configuration.cpp`) and the configuration dispatcher, both
compiled into this device's radio-off target. Check that the target still
builds.

### Done

1. Built `firmware/targets/heltec_v43_radio_off` from the topic branch. No
   board-layer file of this device changed; the direct conversation radio is
   not in this target.

### Commands

    idf.py --no-ccache -C D:\LimitedUnderground\Build\worktrees\trl-i213\firmware\targets\heltec_v43_radio_off -B D:\LimitedUnderground\Build\task-i213\v43 -DSDKCONFIG=D:\LimitedUnderground\Build\task-i213\v43\sdkconfig -DIDF_TARGET=esp32s3 -DCCACHE_ENABLE=0 build

### Results

Exit 0, 0 warnings. `heltec_v43_radio_off.bin` 182,688 bytes, SHA-256
`07488dcce3728dfc5d541e4d43b47235db29ace62a255017c65d846563b863b5`. Log:
`D:\LimitedUnderground\Build\task-i213\heltec-v43-radio-off.log`.

### Dead ends

None.

### Decisions

- decision: D-264

### Back-references

None.

### Next

Unchanged from the previous entry.

### Later findings

## W-008: Radio-on research: grant limits, Heltec's measured output, the front-end sequence

- date: 2026-12-08
- stage: 1 (desk research)
- author: Claude (coordinator session, two research agents; written up by the V4.3 radio-on session)
- hardware: none (public sources only)
- go-ahead: none needed (no hardware, D-233)
- commits: none (this entry's own commit)
- issue: #385
- refs: I-085, I-079, R-13
- decision: D-266, D-267, D-268

### Goal

Record the public research that the radio-on code (W-009) is built on: what
the FCC grant allows, what the V4.3 front end does to the SX1262 setting,
and the order in which to switch it on.

### Done

1. The owner lifted the "wait for Heltec" condition on V4.3 transmit
   (D-266) and on frequency hopping (D-267), and made the assembled V4.3
   board C (D-268). The coordinator ran two research agents on public
   sources only; neither opened mesh-firmware source (clean-room rule,
   AGENTS.md item 15). The coordinator reviewed and saved both reports:

   | Report | SHA-256 |
   |---|---|
   | `D:\LimitedUnderground\Build\radio-research-1208\REPORT-V43.md` | `1c8535e80306871086c58f976ac2d008fa8d7358624252b8f0a067bd9d2e134b` |
   | `D:\LimitedUnderground\Build\radio-research-1208\REPORT-FCC.md` | `b3b47dab248839e8636706368243e4da6ceec3fa80c76e6a6ca5875e0439cfc0` |

   Every downloaded source, its URL and SHA-256 is listed in
   `sources\v43\SOURCES.md` and `sources\fcc\SOURCES.md` beside the reports.
2. **Coordinator correction (read first in both reports).** REPORT-FCC
   estimated the front-end gain at about +6 dB and proposed an SX1262 cap of
   0 dBm. Heltec's measured V4.3.1 table shows about +13 dB, so 0 dBm would
   give about 13 dBm, over the 8 dBm hopping grant. That cap is superseded
   for the V4.3: the US hopping cap is SX1262 −6 dBm. The V4.2 (GC1109) has
   no published table, so its setting stays an open measurement (I-079).
3. In the V4.3 session (W-009) the whole Heltec spreadsheet was read
   directly (`sources\v43\heltec-HTIT-WB32LAF_V4.3.1_Transmi-Power-Comparison.xlsx`,
   SHA-256 `d25626c50203ddf68a4e7486675600c4ec767ad1a6ad6a9e14a8cd16f859522e`):
   it lists every setting from −9 to +22, while REPORT-V43 section 2.1 shows
   a subset. The rows used for the caps are in Results.

### Commands

None for the research (browser and download work by the agents, recorded in
the reports). The spreadsheet rows were read from its sheet XML with a
short Python script (no Excel library installed), output kept in this
session's scratch folder.

### Results

FCC ID 2A2GJ-HTIT-WBR2H (Heltec, granted 2026-06-03), tested on a board
printed `HTIT-WB32LAF V4.3`:

| Grant line | Band | Power | Test |
|---|---|---|---|
| 15C DSS | 902.3–914.9 MHz, 64 × 125 kHz hopping | 0.0063 W (about 8.0 dBm) conducted | peak 7.90–8.01 dBm, software setting "7" |
| 15C DTS | 923.3–927.5 MHz, 500 kHz | 0.0155 W (about 11.9 dBm) | 11.66–11.89 dBm, software setting "11" |

Heltec measured board output, dBm (two V4.3.1 samples at 868 and 915 MHz;
measurement point not stated, probably conducted at the IPEX socket):

| SX1262 setting | 868 #1 | 868 #2 | 915 #1 | 915 #2 | Worst |
|---|---|---|---|---|---|
| −9 | 4.24 | 3.77 | 4.80 | 4.26 | 4.80 |
| −8 | 5.30 | 4.89 | 5.90 | 5.41 | 5.90 |
| −7 | 6.28 | 5.80 | 6.83 | 6.33 | 6.83 |
| −6 | 7.19 | 6.77 | 7.82 | 7.40 | 7.82 |
| −5 | 8.73 | 8.30 | 9.30 | 8.91 | 9.30 |
| −4 | 9.37 | 9.04 | 9.92 | 9.64 | 9.92 |
| −3 | 10.06 | 9.64 | 10.63 | 10.33 | 10.63 |
| −2 | 11.12 | 10.90 | 11.71 | 11.44 | 11.71 |
| −1 | 12.09 | 11.84 | 12.71 | 12.41 | 12.71 |
| 0 | 13.09 | 12.80 | 13.64 | 13.33 | 13.64 |

Saturation is near 29 dBm (+17 and up). There is no transmit bypass on the
V4.3 (Heltec LNA Guide), so every transmit passes the PA: the board minimum
is about 4 dBm.

KCT8103L front end (Heltec LNA Guide; the Kangxi datasheet is NDA-only):

| CSD (GPIO2) | CTX (GPIO5) | CPS (SX1262 DIO2) | Mode |
|---|---|---|---|
| 0 | any | any | Shutdown |
| 1 | 0 | any | Receive, LNA on |
| 1 | 1 | 0 | Receive, LNA bypassed |
| 1 | 1 | 1 | Transmit |

Proposed radio-on sequence (REPORT-V43 section 6, from Heltec's library
order and waits and the Semtech SX1262 datasheet Rev 2.2): core up with the
front end off; DIO2 as the RF switch before the front end gets power; Vfem,
1 ms, CSD, 1 ms; CTX for receive, 1 ms; before transmit, standby and CTX=1
for 2 ms; never CTX=0 while DIO2 may be high; off in the order standby,
CTX, CSD, Vfem. First transmit at −9 dBm (about 4 dBm), PA config
04 07 00 01, ramp 200 µs, antenna always fitted, receiver at least 2 m away.

Open gaps (REPORT-V43 section 8), carried into W-009 and the pre-mortem:

| # | Gap | Bench check |
|---|---|---|
| U-1 | KCT8103L logic levels and switching times | Keep Heltec's 1–2 ms waits; scope if available |
| U-2 | Bypass loss and LNA gain on board C | RSSI with CTX toggled, fixed transmitter |
| U-3 | Board C's output per setting | RSSI steps −9 to the cap, about 1 dB each |
| U-4 | SAW filter at U10 fitted or not | Inspect U10/R32, photograph |
| U-5 | Vfem start-up | Measure Vfem with the front end on |
| U-6 | TCXO voltage (Heltec uses 1.8 V) | Device errors clean, packets received |
| U-7 | RSSI/SNR offset of the external LNA | Compare with a V4.2 |
| U-8 | Front-end ruggedness without an antenna | Not tested: antenna always fitted |
| U-9 | Whether the grant covers MeshTrail's waveform | Open; does not block (D-266, D-267) |
| U-10 | Heltec's undocumented 0x08B5 register write | Left out |
| U-11 | Board C's antenna and gain | Read the label (the FCC unit used 2.39 dBi) |

### Dead ends

- apps.fcc.gov returned HTTP 403 to command-line tools; the FCC agent saved
  the exhibits from the browser pane (hashes match earlier copies).
- The Kangxi KCT8103L datasheet is not public; only a summary row
  (Psat 28 dBm, TX gain 33 dB, RX gain 21 dB, NF 1.9 dB at 3.3 V).

### Decisions

- decision: D-266, D-267, D-268
- Coordinator: REPORT-FCC's 0 dBm cap superseded for the V4.3; US hopping
  cap SX1262 −6 dBm until board C is measured.

### Back-references

- risk: R-13 (its D-142 condition is removed by D-266)
- journal-entry: W-004 (the KCT8103L mode table, same source)

### Next

W-009: the radio-on code built on this research.

### Later findings

## W-009: Radio check target: front-end sequence, hard power cap, board C bench plan

- date: 2026-12-08
- stage: 3 (build), 4 (host tests)
- author: Claude (V4.3 radio-on session, started from the coordinator session)
- hardware: none (build only)
- go-ahead: none needed (no hardware, D-233)
- commits: 2cc14266, 7974c459
- issue: #385
- refs: I-085, R-13, R-16, R-17, R-18, R-19, R-20, R-21
- decision: D-266, D-267, D-268, D-135

### Goal

Firmware that turns the radio on safely on board C (Heltec V4.3), from the
W-008 research: the KCT8103L sequence, a per-board and per-profile power cap
that no command can exceed, host tests, two identical builds, and the plan
for the first owner-present radio check. Desk work only.

### Done

1. New build-only target `firmware/targets/heltec_v43_radio_check`
   (`2cc14266`, cap corrected in `7974c459`):
   - `board/hv43_radio.hpp`, header only and host-testable: the power cap
     table, the transmit power governor, board identification, and an
     SX1262 command layer written from the Semtech datasheet Rev 2.2 and
     Semtech's reference driver (no RadioLib, no component manager);
   - `board/hv43_radio_esp.hpp`: SPI2 (SCK 9, MISO 11, MOSI 10, NSS 8,
     mode 0, 2 MHz), BUSY 13 and DIO1 14 inputs; the four front-end and
     reset pins written only through the radio-off register port, which
     refuses any other pin;
   - `main/app_main.cpp`: hold first, board probe, self-check, then a USB
     console (`status`, `rx [lna]`, `lna on|off`, `power <dBm>`,
     `tx [1..20]`, `off`); nothing transmits without a typed `tx`; OLED
     shows board, radio state, power and cap, last RSSI;
   - the bootloader is the radio-off target's hook, pulled in by
     `bootloader_components/radio_hold_boot_link` (the bootloader binary is
     byte-identical to the radio-off one);
   - upload refused as on the radio-off target; no Bluetooth, no Wi-Fi.
2. Front-end sequence, as REPORT-V43 section 6 (W-008), with Heltec's
   waits:
   - core up with the front end off: reset (200 µs low), standby, TCXO
     1.8 V / 5 ms, calibrate, clear and check device errors, DC-DC,
     **DIO2 as the RF switch**, LoRa, image calibration E1 E9, frequency,
     PA config 04 07 00 01, **SetTxParams −9 dBm / 200 µs**, TX clamp fix
     (15.2), modulation, packet (IQ fix 15.4), sync word 0x1424, IRQs;
     device errors and standby checked again;
   - front end on: **Vfem, 1 ms, CSD, 1 ms**; receive: CTX (1 bypass by
     default, 0 LNA), 1 ms, continuous receive;
   - transmit: standby confirmed by GetStatus, **CTX=1, 2 ms**, the 500 kHz
     modulation fix (15.1), power, payload, SetTx; after TxDone, standby
     confirmed, then CTX for receive;
   - **CTX=0 only after a GetStatus has confirmed standby**, so CTX=0 never
     meets DIO2=1 (R-16);
   - stop: standby, CTX, CSD, Vfem, reset. Fault (SPI or BUSY failure,
     device errors, no TxDone within 500 ms): CSD (shutdown) first, then
     the SX1262 reset (DIO2 drops), then CTX, then Vfem; no more SPI.
3. Power cap (SX1262 `SetTxParams` values; board output is about 13 dB
   higher, W-008):

   | Board, profile | Grant | Cap | Reasoning |
   |---|---|---|---|
   | V4.3, D-135 bench (925.1 MHz, 500 kHz, fixed) | DTS 923.3–927.5 MHz, 0.0155 W = 11.9 dBm | **−3** | Highest setting whose worst sample stays at least 1 dB under 11.9 dBm: −3 measured 9.64 to 10.63 dBm, worst 1.27 dB under. −2 measured up to 11.71 dBm (0.19 dB under), the level Heltec's DTS test ran at (11.66–11.89). |
   | V4.3, US hopping (902.3–914.9 MHz, 125 kHz) | DSS, 0.0063 W = 8.0 dBm | **−6** | Coordinator's cap (W-008): −6 measured 6.77 to 7.82 dBm, matching the tested 7.90–8.01 dBm peak; −5 reaches 9.30. |
   | Any other board, profile, band or bandwidth (e.g. the 915.0 MHz legacy profile) | none | refused | |

   - First transmit after every start: −9 (about 4 dBm, 3.77–4.80
     measured).
   - Up 1 dB at a time, only above a level whose TxDone was seen; down at
     any time. A timed-out transmit does not count.
   - Enforced twice: the governor refuses the request, and the driver keeps
     its own copy of the cap and step rule and refuses any `SetTxParams`
     above its cap.
   - Board C runs the bench profile only (the profile boards A and B use);
     the hopping cap is in the table for the hopping work that follows.
     The profile's own +2 dBm setpoint is the V4.2 SX1262 value and is not
     used on the V4.3.
   - The first commit used −4 from interpolating the subset in REPORT-V43
     section 2.1; reading the full spreadsheet gave −3 (Dead ends).
4. Board identification before any radio use (R-18): CSD is pulled up to the
   switched Vfem rail on the V4.3 (R33) and down on the V4.2 (R4). The probe
   reads GPIO2 with Vfem off and the pad pull-up (V4.3: 0, waits up to
   500 ms for the rail to discharge), then with Vfem on and the pad
   pull-down (V4.3: 1), and ends in the hold. CSD is never driven high
   during the probe; the front end sits in its own power-on state (LNA
   receive, SX1262 in reset). Any other reading, a failed self-check or a
   failed SPI bus gives no cap: no receive and no transmit.
5. Interoperation with boards A and B: the image uses the D-135 bench
   profile (`bench_us915_v2`: 925.1 MHz, 500 kHz, SF7, CR 4/5, sync 0x12,
   preamble 8, explicit header, CRC 2 bytes, no LDRO) and sends the V4.2
   Link Test beacon (`OTLT` v1, 21 bytes, tag = low four MAC bytes), whose
   header and packet-status decoder it includes unchanged from
   `heltec_v4_bench/main`. Boards A and B log board C's beacons as
   `lora_link rx from=… rssi=… snr_q=…`; board C logs theirs with the raw
   packet-status bytes and the front-end mode (L-22).
6. Host tests: `tests/host/heltec_v43_radio_tests.cpp` (cap table,
   governor with an exhaustive request range and 2,000 random walks,
   identification with V4.3, V4.2, no-resistor and slow-discharge models,
   and the full sequence through a fake SX1262 that checks at every pin
   write and command: no CTX=0 with DIO2 high, no control pin high without
   Vfem, Vfem off only after the control pins, CSD at least 1 ms after
   Vfem, DIO2 switch set before Vfem, SetTx only with Vfem/CSD/CTX high and
   CTX high for 2 ms, the 500 kHz bit clear, every SetTxParams within
   −9..cap with a 200 µs ramp, no command while BUSY or in reset) and
   `tests/host/heltec_v43_radio_check_target_tests.py` (source admission).
   Both registered in `tools/Test-Host.ps1`.
7. Nothing of the V4.2 targets changed (no file under
   `firmware/targets/heltec_v4_*` is in the diff); the radio-off target's
   files are unchanged and its rebuild is byte-identical to W-003.

### Commands

Worktree `D:\LimitedUnderground\Build\worktrees\trl-v43-radio-on`, branch
`feat/heltec-v43-radio-on` from `origin/main` `1ddcb8ca`. Scratch, logs and
receipts: `D:\LimitedUnderground\Build\trl-v43-radio-on\`.

Builds, from PowerShell 7, each from an empty folder, offline (dead proxy,
`IDF_COMPONENT_CHECK_NEW_VERSION=0`, `SOURCE_DATE_EPOCH` = commit time of
HEAD), by `D:\LimitedUnderground\Build\trl-v43-radio-on\Build-V43Target.ps1 -Target <target> -Label <c|d>`,
which dot-sources ESP-IDF v6.0.2's `export.ps1` and runs in the target
folder:

    idf.py --no-ccache -B D:\LimitedUnderground\Build\trl-v43-radio-on\out\<target>-<label> -DSDKCONFIG=D:\LimitedUnderground\Build\trl-v43-radio-on\out\<target>-<label>\sdkconfig -DIDF_TARGET=esp32s3 -DCCACHE_ENABLE=0 build

ELF checks:

    xtensa-esp32s3-elf-nm.exe <build>\bootloader\bootloader.elf | Select-String 'bootloader_before_init|bootloader_hooks_include'
    xtensa-esp32s3-elf-nm.exe -C <build>\heltec_v43_radio_check.elf | Select-String 'esp_wifi_init|esp_bt_controller|nimble|ble_hs|RadioLib|esp_phy_enable'

Host tests, from the worktree root:

    C:\msys64\ucrt64\bin\g++.exe -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 -I firmware\components\radio\include tests\host\heltec_v43_radio_tests.cpp -o <out>\heltec_v43_radio_tests.exe
    <out>\heltec_v43_radio_tests.exe
    python -X utf8 -B tests\host\heltec_v43_radio_check_target_tests.py
    python -X utf8 -B tests\host\heltec_v43_radio_off_target_tests.py
    C:\msys64\ucrt64\bin\g++.exe -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 tests\host\heltec_v43_board_tests.cpp -o <out>\heltec_v43_board_tests.exe
    python -X utf8 -B tests\host\firmwright_hooks_tests.py
    python tools\Test-PublicationSafety.py --root .
    python -B tools\firmwright\fwr.py check --base origin/main --portfolio C:\Projects\LimitedUnderground\Portfolio
    python -B tools\check_repository_docs.py --base-ref origin/main

Mutation runs (scripts `mutate.py`, `mut2.py` in the scratch folder) edit
`hv43_radio.hpp` one change at a time, rebuild the host test and restore
the file.

### Results

Toolchain: ESP-IDF v6.0.2 (`%USERPROFILE%\esp\esp-idf-v6.0.2`),
xtensa-esp-elf GCC 15.2.0 (`esp-15.2.0_20251204`), ESP-IDF Python 3.14.6,
esptool 5.3.1; host MSYS2 UCRT64 g++.

`heltec_v43_radio_check` at `7974c459` (`heltec_v43_radio_check-c` and `-d`, empty folders, offline): both pass with **0 warnings**, every listed file byte-identical between the two builds. Receipts `D:\LimitedUnderground\Build\trl-v43-radio-on\out\heltec_v43_radio_check-c.json` and `-d.json`, logs beside them.

| File (flash offset) | Bytes | SHA-256 (both builds) |
|---|---|---|
| `heltec_v43_radio_check.bin` (0x10000, app) | 221,968 | `03d48db5f25a924f5d333a3b35e4eab7f5209fe992d3afb273c48bd4d04f35e0` |
| `heltec_v43_radio_check.elf` | 4,463,800 | `5ee8a6a7543a16384dfd939d76b2c7071d8cdf9ea9b6db7afe25adbdda3f1ba1` |
| `bootloader\bootloader.bin` (0x0) | 22,992 | `ca61ded0c7e0057778562e55fc0a18740d9593b7c959c465d9e4c4474cb91abc` |
| `bootloader\bootloader.elf` | 626,236 | `65bba4ba199d811a2010115ef7982862222a7e54812972e9236b8bf03e2c0f37` |
| `partition_table\partition-table.bin` (0x8000) | 3,072 | `f3372a1f30cbdd98d6fbcf7808c85c46dcaa249105ba9da883ef21e05efe90a4` |
| `ota_data_initial.bin` (0x9000) | 8,192 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |

`heltec_v43_radio_off` at `7974c459` (`heltec_v43_radio_off-c` and `-d`, empty folders, offline): both pass with **0 warnings**, every listed file byte-identical between the two builds. Receipts `D:\LimitedUnderground\Build\trl-v43-radio-on\out\heltec_v43_radio_off-c.json` and `-d.json`, logs beside them.

| File (flash offset) | Bytes | SHA-256 (both builds) |
|---|---|---|
| `heltec_v43_radio_off.bin` (0x10000, app) | 182,688 | `07488dcce3728dfc5d541e4d43b47235db29ace62a255017c65d846563b863b5` |
| `heltec_v43_radio_off.elf` | 4,021,328 | `54778251d225dc4229484d72225a7d3fbb1a7c19abb43b034471f63559f6fccb` |
| `bootloader\bootloader.bin` (0x0) | 22,992 | `ca61ded0c7e0057778562e55fc0a18740d9593b7c959c465d9e4c4474cb91abc` |
| `bootloader\bootloader.elf` | 626,236 | `65bba4ba199d811a2010115ef7982862222a7e54812972e9236b8bf03e2c0f37` |
| `partition_table\partition-table.bin` (0x8000) | 3,072 | `f3372a1f30cbdd98d6fbcf7808c85c46dcaa249105ba9da883ef21e05efe90a4` |
| `ota_data_initial.bin` (0x9000) | 8,192 | `7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f` |

The radio-off files are the same bytes as W-003 (`8484fa51`): app, ELF, bootloader, partition table and OTA data. The radio check bootloader (bin and ELF) is the same as the radio-off one.

| Check | Result |
|---|---|
| Radio check bootloader ELF | `bootloader_before_init` and `bootloader_hooks_include` present (`T`); `bootloader.bin` byte-identical to the radio-off one |
| Radio check app ELF | 0 symbols matching Wi-Fi init, BT controller, NimBLE, RadioLib, PHY enable; `spi_bus_initialize` and `draw_text_row` present; text 155,079 B, data 66,765 B, bss 371,316 B; app uses 4.3 % of the 0x4F0000 slot |
| Generated sdkconfig | `# CONFIG_BT_ENABLED is not set`, `CONFIG_ESP_MAIN_TASK_STACK_SIZE=16384`, `CONFIG_FREERTOS_HZ=100` |
| Flash refusal in `build.ninja` | `flash`, `app-flash`, `bootloader-flash`, `partition-table-flash`, `otadata-flash`, `erase-flash`, `erase-otadata` and the encrypted variants depend on `v43_upload_refused` |
| `heltec_v43_radio_tests.exe` | PASS |
| `heltec_v43_radio_check_target_tests.py` | PASS |
| `heltec_v43_radio_off_target_tests.py`, `heltec_v43_board_tests.exe` | PASS (unchanged target) |
| `firmwright_hooks_tests.py` | 43 tests OK |
| `Test-PublicationSafety.py` | PASS |
| Mutations of `hv43_radio.hpp` (15) | 14 caught: bench cap −2, hopping cap −5, first transmit −8, no 2 ms CTX wait, CSD before Vfem, driver step rule off, no 500 kHz fix, no standby check before receive, governor step rule off, board check off, looser identification, DIO2 switch not set, fault path CTX first, fault path reset last. One not caught: removing the cap check inside the `SetTxParams` builder, which no caller can reach because `transmit()` checks the same cap first (kept as defence in depth). |
| Control characters in new and changed files | none (one backspace byte from a script edit was found in the target test and fixed before commit) |
| Full `tools/Test-Host.ps1` locally | Not run (CI runs it on the PR) |
| Firmwright evidence log | This session was started from the workspace folder, so Trail's hooks did not log the builds (I-227); they are recorded here and in the receipts. |

### Dead ends

- The first build linked no bootloader hook: a component from
  `BOOTLOADER_EXTRA_COMPONENT_DIRS` is only built when one of the project's
  own `bootloader_components` requires it (ESP-IDF example
  `custom_bootloader/bootloader_extra_dir`). The `radio_hold_boot_link`
  component fixes that; the bootloader is now the radio-off bytes.
- The first cap commit (`2cc14266`) used −4, interpolated from REPORT-V43
  section 2.1, which lists only some settings. The spreadsheet itself lists
  every setting; −3 has 1.27 dB margin, so `7974c459` raises the cap to the
  highest setting that keeps the 1 dB margin, as the task asked.
- In a fault during a transmit the first fault order (CSD, CTX, Vfem,
  reset) wrote CTX=0 while DIO2 was still high (harmless behind CSD=0, but
  against R-16); the fake chip caught it, and the reset now comes before CTX.

### Decisions

- decision: D-266, D-267, D-268, D-135, D-233
- Claude's design choices, for review in the PR: a separate bench image
  rather than radio in the full application; own SX1262 command layer
  rather than RadioLib (full control of every front-end step, testable on
  the host, offline build); radio held off until `rx`; receive in bypass by
  default; the bench profile only on air; board identity from the CSD
  resistor; Heltec's waits kept.

### Back-references

- journal-entry: W-008
- risk: R-13, R-16, R-17, R-18, R-19, R-20, R-21
- pin: PA_CTX, PA_CSD, VFEM_Ctrl, PA_CPS, LoRa_RST, LoRa_NSS, LoRa_BUSY, DIO1
- lesson: L-06, L-07, L-12, L-22, L-24

### Next

First board C session, owner present (D-255), one board written at a time.
Board C is the **assembled V4.3 in the different-colour case**, still
running Meshtastic as MeshParty's test radio; it leaves that role only once
Heltec V3 unit 1 runs Meshtastic (D-268). File sets: the `c` builds in
Results (or a rebuild of the merged commit, whose hashes then go in that
session's entry). `<off>` is
`D:\LimitedUnderground\Build\trl-v43-radio-on\out\heltec_v43_radio_off-c`,
`<chk>` is `…\heltec_v43_radio_check-c`; both names contain `heltec_v43`, so
the flash gate assigns the commands to `heltec-v4.3`. The backup folder is
`D:\LimitedUnderground\Backup\TRL-FW\<date>_heltec-v4.3-boardC-meshtastic\`.

Go-ahead lines for the owner to record with `New-GoAhead.ps1`, in a normal
PowerShell window in the Trail checkout, with the session ID the flash gate
shows (Claude never runs it):

    pwsh -File .claude\hooks\firmwright\New-GoAhead.ps1 -Device heltec-v4.3 -Session <session ID>

| For | Owner's words to type when it asks |
|---|---|
| Parts a and b | Board C, the assembled V4.3 in the different-colour case, on COM<n>: read it in download mode, save its whole flash twice and verify, then erase it and write the heltec_v43_radio_off files from W-009 once. |
| Parts c and d | Board C on COM<n>: write the heltec_v43_radio_check files from W-009 once, then the first radio check with board A receiving at 2 m or more: transmit from -9 dBm up to the -3 dBm cap only, and the RSSI checks U-2, U-3 and U-4. |

A go-ahead lasts 12 hours and covers one session; record the second line
before part c if it is a new session.

**a. Identify and save (read-only).**

| Step | Device | Action | Info |
|---|---|---|---|
| a1 | Owner | Confirm Heltec V3 unit 1 already runs Meshtastic for MeshParty (D-268). Only board C on the USB dock; boards A and B, the V3 and the other V4.3 unplugged. | If the V3 is not ready, stop: board C keeps its MeshParty role. |
| a2 | Board C, owner | Antenna fitted on the LoRa IPEX socket. Read the PCB print, the front-end part U8 marking, the ESP32-S3 marking, the antenna label (U-11) and, if the case opens without strain, whether U10 is fitted or R32 bridges it (U-4); photograph each; put a "C" label on the case. | Must read `HTIT-WB32LAF V4.3` and U8 `KCT8103L` (else stop, R-03). U10 fitted means newer SAW build, about −2.5 dB RSSI; record "not inspected" if the case stays shut. |
| a3 | Board C, PC, owner | **Hold PRG while plugging in USB**, release once Windows has found it: ROM download mode, so Meshtastic never runs (it would transmit). Note COM<n>. Then `python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after no-reset read-mac`, `… chip-id`, `… flash-id`, `… get-security-info`. | Record MAC (board C's identity from here on, R-04), chip revision, flash 16 MiB, security info (flash encryption and secure boot expected off). Plugged in without PRG by mistake: unplug at once and note it. |
| a4 | Board C, PC | Save the whole flash: `python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after no-reset read-flash 0x0 0x1000000 D:\LimitedUnderground\Backup\TRL-FW\<date>_heltec-v4.3-boardC-meshtastic\heltec-v4.3-boardC-meshtastic-a.bin`, then the same to `…-b.bin`. | Each 16,777,216 B; the two byte-identical (equal SHA-256). If a full read fails (L-12): replug with PRG held, `read-mac` again (same MAC), then read in four 4 MiB parts (0x0, 0x400000, 0x800000, 0xC00000, length 0x400000) twice each and join them. |
| a5 | Board C, PC | Verify on the chip: `python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after no-reset verify-flash 0x0 D:\LimitedUnderground\Backup\TRL-FW\<date>_heltec-v4.3-boardC-meshtastic\heltec-v4.3-boardC-meshtastic-a.bin` | Must say the flash matches (L-24: image and storage from one moment). Any mismatch: stop, no write. Note the backup in Portfolio BACKUP.md. |

**b. Radio-off image.**

| Step | Device | Action | Info |
|---|---|---|---|
| b1 | Board C, PC | Still in download mode, `read-mac` (same MAC), then `python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after no-reset erase-flash` | Only after a4 and a5 passed. Clears Meshtastic's data from regions MeshTrail uses later. |
| b2 | Board C, PC, owner | Check the four SHA-256 values against Results, then `python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after hard-reset write-flash 0x0 <off>\bootloader\bootloader.bin 0x8000 <off>\partition_table\partition-table.bin 0x9000 <off>\ota_data_initial.bin 0x10000 <off>\heltec_v43_radio_off.bin` | Bootloader too: it carries the hold (R-11). |
| b3 | Board C, PC | Open a log tool that keeps the port open (L-06), unplug and replug without PRG. | Expect the W-003 boot lines: `Radio held off.`, `unit mac` equal to a3, all four hold pins `low`, `self-check PASS`, `display on`, heartbeats `radio_hold=held`. |
| b4 | Board C | Display; then, if a meter is at hand, Vfem (U3 output) and USB current. | `RADIO OFF`, `SELF-CHECK PASS`. Vfem about 0 V (M-03); a non-zero Vfem: stop and unplug. |
| b5 | Board C | Leave 5 minutes; press RST once. | Heartbeats continuous, `stack_free_min` recorded (L-07), same boot lines after RST. |

**c. Radio check image and first transmit.**

| Step | Device | Action | Info |
|---|---|---|---|
| c1 | Board C, PC, owner | Enter download mode (PRG held while plugging in), `read-mac` (same MAC), check the four SHA-256 values against Results, then `python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after hard-reset write-flash 0x0 <chk>\bootloader\bootloader.bin 0x8000 <chk>\partition_table\partition-table.bin 0x9000 <chk>\ota_data_initial.bin 0x10000 <chk>\heltec_v43_radio_check.bin` | Only board C on the dock while writing. |
| c2 | Board C, PC | Log tool open, replug without PRG. | Expect `radio check image. Radio held off until a command.`, `unit mac` as a3 and `beacon_tag=` (its last 8 hex digits), `board probe csd_vfem_off_pull_up=0 csd_vfem_on_pull_down=1 -> heltec-v4.3`, all hold pins `low`, `self-check … PASS`, `profile … cap_dbm=-3`, `spi ready`, `radio allowed on command`. Any `NOT IDENTIFIED` or `REFUSED`: stop and record the probe values (R-18). |
| c3 | Board A, owner | Board A (COM10) on its own USB, with its current Link Test image and region US915 saved, **at least 2 m** from board C, antennas fitted on both. Open its log. | Board A beacons about every 5 s at its usual +2 dBm (V4.2 setting) and logs `lora_link rx from=…` for beacons it hears. |
| c4 | Board C | Antenna check, then type `rx`. | `rx on fe=bypass ctx=1`, no `RADIO FAULT`. Within 10 s, `rx beacon from=<A tag> … rssi=… fe=bypass`. A fault with `chip-error`: record `device_errors` (U-6) and stop. |
| c5 | Board C | `status` | `power_dbm=-9 cap_dbm=-3 highest_done_dbm=none`. |
| c6 | Board C, board A | `tx 1` | Board C: `tx start seq=1 setting_dbm=-9`, `tx done seq=1 setting_dbm=-9`. Board A: `lora_link rx from=<C tag> seq=1 … rssi=…`. **First MeshTrail transmit on a V4.3, about 4 dBm.** No `tx done` or A hears nothing: `off`, stop, record. |
| c7 | Board A, owner | Move board A to a far position (another room or at least 5 m) where `tx 5` at −9 gives an RSSI at A between −70 and −45 dBm. | Close range saturates the receivers (R-19, L-22). Keep this position for c8 and d1. |
| c8 | Board C, board A | At −9: `tx 20`. Then for each of −8, −7, −6, −5, −4, −3: `power <n>`, then `tx 20`. | U-3. Per step, board A's mean RSSI should rise about 1 dB (Heltec: −9 to −3 adds about 5.8 dB). **Stop** and type `power -9` if one step rises more than 2.5 dB, the total exceeds 8 dB, or any `tx TIMEOUT` or fault. `power -2` must print `refused: above the cap` (check it once). |
| c9 | Board C | `power -9`, `status`. | Stepping down is always allowed; `highest_done_dbm=-3` if all steps ran. |

**d. Receive checks with RSSI.**

| Step | Device | Action | Info |
|---|---|---|---|
| d1 | Board C, board A | Board A at the c7 position, beaconing. On board C: 20 beacons in bypass (`lna off`), then `lna on` and 20 beacons, then `lna off` and 20 again. | U-2: RSSI(LNA) − RSSI(bypass) = LNA gain plus bypass loss (Kangxi: 21 dB LNA). The second bypass set checks drift. If an LNA reading goes above −25 dBm, move A further and repeat (R-19). |
| d2 | Board C, board B | Optional, same position: repeat c8 at −9 and −3 with board B (COM3) as the receiver. | Separates board C's output from board A's receiver. |
| d3 | Owner | U-4 from a2: U10 fitted or not; if fitted, d1 RSSI is expected about 2.5 dB lower than without. | Photo and note in the session entry. |
| d4 | Board C | `off`, then `status`. | `radio=off`, hold pins `low`. Board C keeps the radio check image until the next MeshTrail image (Bluetooth and storage layer). |

Stop conditions at any step: wrong PCB print or front-end marking, a board
other than C on the dock during a write, Meshtastic started (no PRG),
unequal or failed backup, `verify-flash` mismatch, a probe that does not
identify a V4.3, `RADIO FAULT`, `tx TIMEOUT`, a step jump as in c8, an
antenna missing.

Restore of the Meshtastic state if ever needed: download mode as in a3, then
`python -m esptool --chip esp32s3 --port COM<n> --before no-reset --after no-reset write-flash 0x0 D:\LimitedUnderground\Backup\TRL-FW\<date>_heltec-v4.3-boardC-meshtastic\heltec-v4.3-boardC-meshtastic-a.bin`
and `verify-flash` against the same file (R-06).

Record the results in that session's W-entry and the Portfolio workbook:
the c8 and d1 RSSI tables (mean, min, max, raw status bytes), MAC, probe
values, U-2/U-3/U-4/U-11 answers, Vfem and current as M- rows.

### Later findings

- 2026-12-08 causes: W-010 (board C, step c4: a 163-byte frame faulted the radio, one SPI transaction over the 64-byte non-DMA limit; the c builds must not be written again)

## W-010: SPI frames over 64 bytes fault the radio check (found on board C at c4)

- date: 2026-12-08
- stage: 3 (build), 4 (host tests)
- author: Claude (V4.3 radio-on session, asked by the coordinator session)
- hardware: none in this entry (the fault was seen by the coordinator session on board C, owner present)
- go-ahead: none needed (no hardware, D-233)
- commits: none (this entry's own commit)
- issue: #385
- refs: I-085
- decision: D-266

### Goal

Fix the fault seen on board C at bench step c4 (W-009, Next): receiving a
long frame stopped the radio. Every SPI transaction of the radio check
target must fit the ESP32-S3 host limit, and long frames must still be
received and sent intact.

### Done

1. What happened on board C (coordinator session, owner present,
   2026-12-08 09:18), image from main `507c459b`, the W-009 `c` builds (app
   SHA-256 `03d48db5f25a924f5d333a3b35e4eab7f5209fe992d3afb273c48bd4d04f35e0`):
   the probe gave `heltec-v4.3`, cap −3, `spi ready`; `rx` printed
   `rx on fe=bypass ctx=1 chip_status=0xa2`. About 7 s later board A sent a
   163-byte group message (its image sends group traffic and holds back
   Link Test beacons while a group message is pending). Board C logged:

       E (204870) spi_master: check_trans_valid(1117): txdata transfer > host maximum
       RADIO FAULT error=spi-failure chip_status=0xd4 device_errors=0x0000; front end off, SX1262 in reset

   Nothing was transmitted (tx=0). The fault path did what it was built
   for: CSD, reset, CTX, Vfem off.
2. Cause: `board/hv43_radio_esp.hpp` starts SPI2 with `SPI_DMA_DISABLED`.
   Without DMA the ESP-IDF SPI master takes at most
   `SOC_SPI_MAXIMUM_BUFFER_SIZE` = 64 bytes per transaction on the
   ESP32-S3 (`components/soc/esp32s3/include/soc/soc_caps.h`, ESP-IDF
   6.0.2); `max_transfer_sz` does not raise it, and `check_trans_valid`
   in `spi_master.c` refuses anything longer. `read_buffer()` sent
   `bytes + 3` bytes in one frame and `write_buffer()` `bytes + 2`, so any
   received frame over 61 bytes or sent frame over 62 failed. The W-009
   fake SX1262 had no transaction limit, so the host tests passed.
3. Fix in `board/hv43_radio.hpp`:
   - `kMaxTransferBytes = 64`: the longest SPI frame the driver ever asks
     for. `transfer()` refuses a longer one before it reaches the port,
     with the new error `spi-too-long`.
   - `write_buffer()` writes in frames of at most 62 data bytes (opcode,
     offset, data) at offsets 0, 62, 124, …; `read_buffer()` reads in
     frames of at most 61 data bytes (opcode, offset, NOP status, data) from
     the frame's start offset upwards, wrapping at 256 as the chip's buffer
     does. Each frame goes through `transfer()`, which waits for BUSY low
     first.
   - The scratch buffers are 64 bytes, so a longer frame cannot be built.
4. `board/hv43_radio_esp.hpp`: DMA stays off (short polling frames, no
   DMA-capable buffers or descriptors needed, and the split costs at most
   five frames for a 255-byte packet). `max_transfer_sz` is 64,
   `transfer()` refuses more than 64 bytes before calling the SPI driver,
   the port's buffers are 64 bytes, and
   `static_assert(kMaxTransferBytes <= SOC_SPI_MAXIMUM_BUFFER_SIZE)` stops
   the build if the SoC limit is ever lower.
5. Host tests (`tests/host/heltec_v43_radio_tests.cpp`):
   - the fake SX1262 refuses any transaction over 64 bytes (as the ESP
     host does), keeps a 256-byte data buffer with wrapping offsets, raises
     BUSY briefly after every command, and records the bytes the chip
     would send at each SetTx;
   - new `test_long_frames`: receive of 163 bytes (3 ReadBuffer frames)
     and of 255 bytes placed at offset 0xC0 so it wraps (5 frames, last
     one at offset 0xB4), transmit of 63, 200 and 255 bytes; every payload
     arrives intact, the longest frame is exactly 64 bytes, no rule broken.
   - `tests/host/heltec_v43_radio_check_target_tests.py` checks the limit,
     the split, the port refusal, the bus size and the build-time check.
6. Audit of every SPI transaction in the V4.3 targets: the radio-off target
   and the bootloader hook use no SPI; the radio check app reaches the
   SX1262 only through `Hv43Radio`; every other command is a fixed array or
   initializer list of at most 9 bytes (SetDioIrqParams). The OLED is on
   I2C, a separate bus. No other transaction can exceed 64 bytes, and
   `transfer()` now refuses one if a later change tried.

### Commands

    g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 -I firmware/components/radio/include tests/host/heltec_v43_radio_tests.cpp
    .\tools\Test-Host.ps1
    python -B tests/host/heltec_v43_radio_check_target_tests.py
    pwsh -File D:\LimitedUnderground\Build\trl-v43-radio-on\Build-V43Target.ps1 -Target heltec_v43_radio_check -Label <label>

### Results

- The new test on the W-009 driver (header from `507c459b`, new test file):
  25 failures, all in `test_long_frames`, with the violation
  `SPI transaction over the 64-byte host limit`. On the fixed driver: PASS.
- Mutations of the fixed driver, each caught: read offset not advanced
  (3 failures), read frames of 62 data bytes (25), write offset always 0
  (3), write data not advanced (3), read destination not advanced (2), no
  BUSY wait before a frame (15).
- Builds: see the PR and the merge-commit builds `e` and `f` reported to
  the coordinator session.

### Dead ends

- Turning DMA on instead: it would raise the limit but needs DMA-capable
  buffers and changes the SPI path that board C has already run; the split
  keeps the known path and makes the limit explicit.

### Decisions

- decision: D-266

### Back-references

- caused-by: W-009 (the driver and fake chip this fixes; bench step c4)
- lesson: L-20 (strengthened)

### Next

Rebuild `heltec_v43_radio_check` from the merge commit (labels `e` and `f`,
two identical builds) and give the coordinator session the four file paths
and SHA-256 values; the board C session goes on from step c1 with those
files in place of the `c` builds. Receive of long group frames from board A
is then part of c4.

### Later findings

## W-011: Board C bench session: backup, radio-off image, first V4.3 transmit and receive at −9 dBm

- date: 2026-12-08
- stage: 2 (backup), 5 (first boot), 6 (first radio check)
- author: Claude (coordinator session ran the bench; written up by the V4.3 radio-on session)
- hardware: board C (Heltec V4.3, assembled, battery fitted, MAC as recorded in the private Portfolio device record, COM16); board A (Heltec V4.2, COM10) as the receiver and beacon source
- go-ahead: recorded by the owner with New-GoAhead.ps1 at 2026-12-08 08:56 for session 21ef3f93, owner-words "Board C, the assembled V4.3: erase it, write the radio-off files, then the radio check files, and run the first radio check with board A receiving: transmit from -9 dBm up to the -3 dBm cap only, plus the RSSI checks."
- commits: none (this entry's own commit)
- issue: #385
- refs: I-004, I-243, I-244, R-04, R-05, R-07, R-09, R-15, R-17, R-18, R-19, R-20, R-22, R-23
- decision: D-266, D-268

### Goal

Run the W-009 bench plan (Next) on board C with the owner present: save
board C's Meshtastic flash, run the radio-off image, then the radio check
image with a first transmit at SX1262 −9 dBm to board A, the 1 dB steps up
to the −3 dBm cap, and the receive checks U-2, U-3, U-4.

### Done

Only board C was on USB for every write, and its MAC was read before each
one. Steps a, b, c1 to c7, d1 and d4 were run; c8, d2 and d3 were not.

1. **a. Identify and save (read-only).** Download mode, then `read-mac`,
   `chip-id`, `flash-id`, `get-security-info`. The case was not opened, so
   the PCB print, the U8 front-end marking, U10 (U-4) and the antenna label
   (U-11) were not read. Full 16 MiB reads failed (Results); the flash was
   read in 4 KiB pieces with `read-chunks.py` (a failing piece re-read in
   1 KiB parts), twice, and the two copies were identical; `verify-flash`
   of copy a on the chip passed.
2. **b. Radio-off image.** `erase-flash` (6.5 s), then the radio-off files of
   W-009 written with hashes checked and `Hash of data verified` for all
   four. The board did not run the image after esptool's reset or a USB
   replug: a battery is fitted, so the replug did not power it off, and the
   chip stayed in the download mode entered with PRG + RST (strap register
   0x1: GPIO0 low at the last reset). RST alone started it. Five minutes of
   heartbeats, then RST. After a RST at 09:08:34 USB failed to enumerate for
   about 6 minutes on two PC ports and in download mode while the firmware
   kept running (I-244); it cleared after the owner changed the cable or
   port.
3. **c1 to c4, first try.** The radio check `c` build (`507c459b`) written
   and verified. `rx` faulted at 09:18:40 on a 163-byte frame from board A
   (`spi_master: check_trans_valid(1117): txdata transfer > host maximum`,
   `RADIO FAULT error=spi-failure`); nothing transmitted. Fixed in W-010.
4. **c1 to c7 again.** The `e` build from the W-010 merge `6f868752` (app
   `7066d2cc…aeee`) written and verified, then RST. Boot checks, `rx`,
   `status`, then `tx 1` at −9 with board A about 2 m away. Board A was
   then moved about 3 to 4 m away, with a monitor, an air purifier and power
   cables between the boards, and board C sent `tx 5` twice at −9 (10:31
   and 10:45, board A moved again between them).
5. **c8 not run.** Board A's RSSI of board C stayed at −30 to −32 dBm at both
   positions while board C's RSSI of board A fell from about −74 to about
   −85 dBm between them. A radio path is the same in both directions, so
   board A's reading is not following the real level and cannot guard the
   1 dB steps (I-243). Board C stayed at −9.
6. **d1 (U-2)** at the final position, board A's frames: 20 in bypass
   (`lna off`), 20 with the LNA (`lna on`), 20 in bypass again; script
   `run-d1.py`, results in `d1-results.txt`.
7. **d4.** `off`, `status`. Board C is left on the radio check `e` image with
   the radio off.

### Commands

    python -m esptool --chip esp32s3 --port COM16 --before no-reset --after no-reset read-mac   (also chip-id, flash-id, get-security-info)
    python D:\LimitedUnderground\Build\trl-v43-boardC\read-chunks.py COM16 D:\LimitedUnderground\Backup\TRL-FW\2026-12-08_heltec-v4.3-boardC-meshtastic\heltec-v4.3-boardC-meshtastic-a.bin   (and -b.bin)
    python -m esptool --chip esp32s3 --port COM16 --before no-reset --after no-reset verify-flash 0x0 D:\LimitedUnderground\Backup\TRL-FW\2026-12-08_heltec-v4.3-boardC-meshtastic\heltec-v4.3-boardC-meshtastic-a.bin
    python -m esptool --chip esp32s3 --port COM16 --before no-reset --after no-reset erase-flash
    python -m esptool --chip esp32s3 --port COM16 --before no-reset --after hard-reset write-flash 0x0 <files>\bootloader\bootloader.bin 0x8000 <files>\partition_table\partition-table.bin 0x9000 <files>\ota_data_initial.bin 0x10000 <files>\<app>.bin
    console (D:\LimitedUnderground\Build\trl-v43-boardC\console.py, port kept open): rx, status, tx 1, tx 5, lna off, lna on, off

`<files>`: the W-009 `heltec_v43_radio_off-c` and `heltec_v43_radio_check-c`
folders, then the W-010 `heltec_v43_radio_check-e` folder, all under
`D:\LimitedUnderground\Build\trl-v43-radio-on\out\`.

### Results

Board C identity (step a):

| Item | Value |
|---|---|
| MAC | read and recorded in the private Portfolio device record; the same in every boot line and before every write |
| Chip | ESP32-S3 (QFN56) v0.2, embedded PSRAM 2 MB (AP_3v3), USB-Serial/JTAG |
| Flash | 16 MB, manufacturer 0x68, device 0x4018 |
| Security | secure boot and flash encryption off, key blocks empty |
| Backup | `D:\LimitedUnderground\Backup\TRL-FW\2026-12-08_heltec-v4.3-boardC-meshtastic\heltec-v4.3-boardC-meshtastic-a.bin`, 16,777,216 B, SHA-256 `d4a08c2a1cb9dd344c70b4f4647d452c04b25e324a38eb1201c38cdafb6c9d75`; second read identical; `verify-flash`: "Verification successful (digest matched)" |
| Full-read failure | whole 16 MiB, 4 MiB parts and 64 KiB pieces failed ("No more data to read from the serial port"); in 4 KiB pieces only 0x0A7000 and 0x136000 fail ("Packet content transfer stopped"), every time; 1 KiB reads of them work; 134 s per copy |

Boot checks:

| Image | Line | Seen |
|---|---|---|
| radio-off (`c`) | hold | `PA_CTX(GPIO5)=low PA_CSD(GPIO2)=low VFEM_Ctrl(GPIO7)=low LoRa_RST(GPIO12)=low` |
| radio-off | self-check | `shared_code=PASS radio_held=PASS chip=PASS flash=16777216 (PASS) psram=2097152 (PASS)`, `display on` |
| radio-off | 5 minutes | 31 heartbeats `radio_hold=held`, `stack_free_min` 13,912 B, heap 2,449,908 B steady |
| radio check (`e`) | start | `Heltec V4.3 radio check image. Radio held off until a command.`, `unit mac` line equal to the MAC read in step a, with its beacon tag |
| radio check | probe | `board probe csd_vfem_off_pull_up=0 csd_vfem_on_pull_down=1 -> heltec-v4.3` |
| radio check | self-check, profile | `chip=PASS flash=16777216 (PASS) psram=2097152 (PASS) -> PASS`; `bench_us915_v2 frequency_hz=925100000 bandwidth_hz=500000 sf=7 cr=4/5 sync=0x12 first_tx_dbm=-9 cap_dbm=-3`; `spi ready`; `radio allowed on command (rx); held off now` |
| radio check | `rx` | `rx on fe=bypass ctx=1 chip_status=0xa2`; board A's 163-byte frames received at −61 dBm in bypass at about 2 m (SNR about 13 dB) |

Transmit at SX1262 −9 dBm (board C to board A):

| Time | Position | Board C | Board A RSSI of C | Board C RSSI of A (bypass) |
|---|---|---|---|---|
| 10:18:47 | about 2 m | `tx 1`: seq 1, `tx done` after 27.2 ms | −14 dBm (SNR 12.5 dB) | −60 to −61 dBm |
| 10:31:23 | about 3–4 m, obstacles | `tx 5`: seq 2–6, each `tx done` after 27.3–27.5 ms | −30 to −32 dBm (SNR 12 dB) | −73 to −75 dBm |
| 10:45:41 | moved again | `tx 5`: seq 7–11, each `tx done` after 27.3–27.5 ms | −31 to −32 dBm (SNR 12.5–13.5 dB) | −85 to −86 dBm |

11 of 11 transmits completed and all 11 were heard by board A; 0 timeouts,
0 faults.

d1, board A's frames at the final position (`d1-results.txt`; raw
packet-status bytes logged beside each reading):

| Set | n | RSSI mean | min | max | SNR mean |
|---|---|---|---|---|---|
| bypass 1 | 20 | −83.3 dBm | −86 | −80 | 1.4 dB |
| LNA | 20 | −56.6 dBm | −59 | −54 | 0.4 dB |
| bypass 2 | 20 | −84.0 dBm | −86 | −83 | −0.1 dB |

- **U-2:** RSSI(LNA) − RSSI(bypass) = 26.6 dB; bypass drift −0.7 dB.
- **U-3:** open. The 1 dB steps were not run (I-243).
- **U-4:** not inspected (case shut). **U-11:** antenna label not read.
- d4 `status`: `radio=off error=none ctx=0 … highest_done_dbm=-9 tx=11/11
  tx_timeouts=0 rx=249 rx_errors=0 chip_status=0x22 device_errors=0x0000`;
  `radio off; hold faults=0x0`. Main-task `stack_free_min` 14,056 B
  through the whole radio session.

Logs: `D:\LimitedUnderground\Build\trl-v43-boardC\` (`boardC-radio-off.log`,
`boardC-radio-check.log`, `boardC-radio-check2.log`, `boardA.log`,
`d1-results.txt`, `flash-b.log`, `flash-c.log`, `flash-c2.log`).

### Dead ends

- Full and 4 MiB / 64 KiB flash reads, as in the W-009 plan's L-12 fallback:
  they failed at the same two 4 KiB pieces every time. Reading in 4 KiB pieces
  with a 1 KiB fallback worked.
- Restarting board C by USB replug or esptool's reset after a write: the
  battery keeps it powered and the chip stays in download mode; only RST
  starts the image.
- Using board A's RSSI as the meter for the power steps: it did not follow
  distance (I-243).

### Decisions

- decision: D-266
- decision: D-268

### Back-references

- journal-entry: W-009 (the bench plan and the `c` builds run here)
- journal-entry: W-010 (the SPI fix found at this session's step c4; its `e` build is on board C now)
- lesson: L-12 (strengthened), L-22, L-29, L-30
- risk: R-05, R-17, R-19, R-22, R-23

### Next

1. An independent measure of board C's output before any power step: board
   B (COM3) as the receiver with an RSSI-versus-distance check first (W-009
   d2), or an instrument (power meter or SDR). Check board A's transmit and
   RSSI against board B at the same time (I-243).
2. Then c8 (U-3): 20 beacons at each setting from −9 up to the −3 cap, with
   the W-009 stop rules.
3. U-4 and U-11 when the case is opened; Vfem and idle current when a meter
   is at hand (R-02, R-03).
4. Watch for a repeat of the USB enumeration failure (I-244). A new go-ahead
   is needed for the next session (this one expired 20:56).
5. The plan for that session starts this device's `TESTS.md`: the fixed
   smoke test T-01 to T-06 and steps for the output measurement and c8, so
   the PINMAP rows board C exercised move to Verified on hardware with real
   run records (`W-nnn, T-nn`).

### Later findings

## W-012: Pre-mortem row R-24 from lesson L-43 (Heltec V4.2 RAM panics, I-347)

- date: 2026-12-15 (first attempted 2026-12-13 in the I-347 session and reverted there)
- stage: 3 (pre-mortem)
- author: Claude (I-347 firmware session, OT-0435)
- hardware: none (records only)
- go-ahead: none needed (no hardware)
- commits: none (this entry's own commit)
- issue: #385
- refs: I-347, L-43, R-24

### Goal

Carry lesson L-43 into this device's pre-mortem, as the lesson template asks
for a lesson that can be checked before hardware.

### Done

1. On 2026-12-13 the I-347 session (Trail PR #437, merged) added this row in
   its worktree, then reverted it with `git checkout` before committing, to
   keep that PR to the Heltec V4.2 fix; nothing of this device changed then.
   The journal gate still saw the edit, so the row is added now on its own.
2. Added R-24: free RAM running short under load (static RAM growth,
   a library allocating per SPI transfer) makes a driver allocation fail.
   Prevention: heartbeat memory counts, a static RAM comparison with the last
   good image at each build, no per-transfer allocation in a driver, a
   15-minute soak before a feature bench.

### Commands

Worktree `D:\LimitedUnderground\Build\worktrees\trl-i347-dma`, branch
`docs/i347-premortem-l43` from `origin/main` `3f19918d`.

    python -B tools/check_repository_docs.py --base-ref origin/main
    python -B tests/host/repository_docs_tests.py
    python -B tests/host/firmwright_tests.py

### Results

The three checks passed. No firmware, build or board touched.
## W-013: R-22 names its problem, I-386 (I-218 checker change)

- date: 2026-12-15
- stage: 1 (records)
- author: Claude (Firmwright session)
- hardware: none (records only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #370
- refs: I-218, I-386, R-22

### Goal

The checker now requires a `happened` risk to name its Portfolio issue
(I-218). R-22 read `happened (W-011: board C stayed in download mode after
the radio-off write until RST)`, with no issue.

### Done

1. Opened Portfolio I-386 for the W-011 event. It was closed the same day:
   it was handled at the time by L-29 (RST for every restart on board C).
2. R-22's status now starts `happened (I-386; W-011: ...)`; the note is
   unchanged.
3. W-002 and W-003 name commits `5165d4ff` and `8484fa51`, which are not on
   `main`: PR #386 was squash-merged as `5ab055c4`. Each got a dated line
   under its Later findings saying so. W-001's `453a50c8` already says it was
   a local branch, never pushed.

### Commands

Working folder `D:\LimitedUnderground\Build\worktrees\trl-i218` (branch
`fix/i218-checker-hashes-trailers` from `origin/main` `84d0a51d`).

    python tools/firmwright/fwr.py check --portfolio C:\Projects\LimitedUnderground\Portfolio
    python tests/host/firmwright_tests.py

### Results

0 problems after the change; 69 checker tests OK. No board touched.

### Dead ends

None.

### Decisions

None.

### Back-references

- risk: R-22
- lesson: L-29

### Next

Nothing more for this board from this change.

### Later findings

## W-014: Full MeshTrail firmware for the V4.3 (bench target with a board selection)

- date: 2026-12-22
- stage: 3 (build), 4 (host tests)
- author: Claude (firmware session)
- hardware: none (PC only; no board read or written)
- go-ahead: none needed (no hardware, D-233); owner decision D-371 ("start the V4.3 port now")
- commits: this entry's own commit
- issue: #385
- refs: I-085, I-240, I-243, R-01, R-02, R-11, R-16, R-17, R-18

### Goal

Board C on the full MeshTrail firmware (Bluetooth companion, direct chats,
groups, location): one application for V4.2 and V4.3, differing only in the
board layer, with the V4.3 transmit setting capped at what board C passed.

### Done

1. The Heltec V4 bench target takes `-DOPENTRAIL_BOARD=heltec_v4_2` (default)
   or `heltec_v4_3`; `main/heltec_board_selection.hpp` holds everything that
   differs. A V4.3 build is release generation 0 only and refuses the
   confirmation evaluation.
2. V4.3 front end (`main/kct8103l_front_end.hpp`), around the same RadioLib
   transport as V4.2, with the W-009 sequence: no RadioLib switch table
   (RadioLib's `begin()` already sets DIO2 as the RF switch, so DIO2 drives
   CPS); hold before `begin()`; Vfem, 1 ms, CSD, 1 ms only after a GetStatus
   that reports standby; CTX = 1 for 2 ms immediately before SetTx; CTX = 0
   only after `finishTransmit()` and a GetStatus that reports standby;
   otherwise the fault order CSD, reset, CTX, Vfem. GPIO46 is never driven
   (compile-time check). The GetStatus frame is the radio check image's
   (0xC0, NOP; chip mode in bits 6-4), sent through the product HAL, because
   RadioLib's own `getStatus()` returns no data byte.
3. Transmit setting: SX1262 -5 dBm (`kV43TestedCapDbm`), the highest setting
   that passed W-011's output check on 2026-12-09; below the W-009 grant cap
   of -3 on this profile. Every allowed setting is checked at compile time
   against `heltec_v43::power_cap()`; V4.2 keeps 2 dBm and neither board
   accepts the other's setting. Logged at radio start:
   `board=heltec-v4.3 front_end=kct8103l tx_setpoint_dbm=-5 tx_cap_dbm=-5`.
4. Board identity and check: `lu_ident … board=heltec-v4.3`. Before the radio
   starts, the W-009 CSD probe (`heltec_v43::probe_board`); the transport
   refuses `start()` unless it ran and matches the built board (R-01, R-18).
   On V4.2 builds the probe touches GPIO2 and GPIO7 only.
5. Radio-off hold: the V4.3 build links the radio-off target's bootloader hook
   (`bootloader_components/radio_hold_boot_v43_link`, left out of V4.2 builds
   with `BOOTLOADER_IGNORE_EXTRA_COMPONENT`) and applies the hold again first in
   `app_main` (R-02, R-11).
6. Host tests: `heltec_v4_lora_driver_tests.cpp` builds for both boards;
   a recording GPIO stub and a GetStatus fake check every pin write against
   the rules (R-16). Bench plan: Portfolio `playbooks/V43-FULL-FIRMWARE-SESSION.md`.

### Commands

Working folder `D:\LimitedUnderground\Build\worktrees\trl-v43` (branch
`feat/v43-full-firmware` from `origin/main` `2fda414d`). ESP-IDF 6.0.2, bench
recipe (`Build-Fw.ps1`) plus `-DOPENTRAIL_BOARD=<board>`.

    idf.py -C firmware/targets/heltec_v4_bench -B <out> -DOPENTRAIL_BOARD=heltec_v4_3 -DOPENTRAIL_LORA_LINK_TEST=ON ... build
    g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -DOPENTRAIL_BOARD_HELTEC_V43=<0|1> ... heltec_v4_lora_driver_tests.cpp

### Results

- Builds (ESP-IDF 6.0.2, xtensa GCC 15.2.0, bench recipe, 0 warnings each):
  V4.2 Link Test app 1,167,024 B (main `2fda414d`: 1,166,064 B; +960 B for
  the probe and `board=`), V4.2 standard 744,272 B, V4.3 Link Test 1,167,824 B,
  V4.3 standard 744,784 B.
- V4.2 bootloader unchanged: SHA-256 `96e83ebe4434…`, the same bytes as the
  main build. V4.3 bootloader 22,992 B SHA-256
  `ca61ded0c7e0057778562e55fc0a18740d9593b7c959c465d9e4c4474cb91abc`, the same
  bytes as the radio check build e that runs on board C (W-010); the ELF
  holds `bootloader_before_init` (R-11). Partition table `f3372a1f…`,
  `ota_data_initial` `7d2c7ac4…`, as before.
- V4.3 Link Test built twice with `SOURCE_DATE_EPOCH=1792973531`:
  byte-identical, app SHA-256
  `46f72dfda42d8d7658468f5d7334318356d384118766824b75b9cd71f116e770`. Without
  it two builds differ only in RadioLib's `__DATE__`/`__TIME__` info string
  (`.flash.rodata`), as on V4.2.
- Host: LoRa driver tests PASS for both boards (15 groups V4.2, 18 V4.3);
  12 mutations of the V4.3 rules (standby checks, CTX settle, Vfem/CSD order,
  fault order, cap -4, board check, GetStatus mode, GPIO46, switch table on
  V4.3) all caught. Bench target admission (36 groups), pairing launch (134
  cases), the Native and SecurityNative host shards: all pass.
- No board touched.

### Dead ends

- RadioLib's `getStatus()` sends the opcode and the status byte only, so its
  data byte is never copied: it always returns 0. Replaced by a two-byte frame
  through the HAL.
- I-240 (the duplicated V4.3 OLED and self-check code of the two V4.3 images)
  did not fall out of this work: the full firmware uses the bench target's own
  display and self-check, and the two V4.3 images are unchanged.

### Decisions

- decision: D-371 (owner, 2026-12-22): port the full firmware to the V4.3 now.
- Transmit setting -5 dBm on V4.3, the coordinator's task (the highest step
  passed in W-011); -4 and up after the owner bench (I-243).

### Back-references

- builds on: W-009 (sequence, probe, cap table), W-010 (SPI limits: the product
  HAL copies through one DMA block, so the 64-byte frame limit does not apply),
  W-011 (output check)
- risk: R-01, R-02, R-11, R-16, R-17, R-18

### Next

The first run on board C: Portfolio `playbooks/V43-FULL-FIRMWARE-SESSION.md`
(owner present, recorded go-ahead).

### Later findings

## W-015: Direct message storage areas in every build, no hardware

- date: 2026-12-27
- stage: 3 (build), 4 (host tests)
- author: Claude (session "TRL direct messages")
- hardware: none
- go-ahead: none needed (no hardware)
- commits: 6c92d104, 5ae7997b
- pr: #723
- issue: #100

### Goal

Every build knows the storage areas of direct messages (OT-0712), so that a
board can go back to a build without them. This entry covers the V4.3 images.

### Done

1. Added three record areas to the shared storage code and its budget. No build
   writes there yet.
2. Built the V4.3 gateway and V1 production images.
3. Added `delivery/src/server_direct_areas.cpp` to the V4.3 radio-off target as
   its first shared source, and built it. Its admission test keeps its list
   equal to the V4 default build's and failed without it.

### Commands

In `D:\LimitedUnderground\Build\trl-direct`, with ESP-IDF v6.0.2 and
`IDF_TARGET=esp32s3`; `$t` is the target's folder, `$o` that build folder:

    idf.py -C $t -B "$o\gw43" -DIDF_TARGET=esp32s3 "-DSDKCONFIG=$o\gw43.sdkconfig" -DOPENTRAIL_GATEWAY=ON -DOPENTRAIL_BOARD=heltec_v4_3 "-DOPENTRAIL_GATEWAY_SETTINGS=$o\fake.settings" reconfigure
    ninja -C "$o\gw43" -j3 all
    idf.py -C $t -B "$o\prod43" -DIDF_TARGET=esp32s3 "-DSDKCONFIG=$o\prod43.sdkconfig" -DOPENTRAIL_V1_PRODUCTION=ON -DOPENTRAIL_RELEASE_GENERATION=1 -DOPENTRAIL_BOARD=heltec_v4_3 reconfigure
    ninja -C "$o\prod43" -j3 all
    idf.py -C $t -B "$o\v43off" -DIDF_TARGET=esp32s3 "-DSDKCONFIG=$o\v43off.sdkconfig" reconfigure
    ninja -C "$o\v43off" -j2 all

`fake.settings` is the example settings file. In the worktree:

    python -X utf8 -B tests/host/heltec_v43_radio_off_target_tests.py
    python -X utf8 -B tests/host/heltec_v43_radio_check_target_tests.py
    python -X utf8 -B tests/host/heltec_v4_bench_target_tests.py

### Results

| Image | Exit | App size | Free in its partition |
|---|---|---|---|
| Gateway | 0 | 0x1a4290 | 67% |
| V1 production | 0 | 0x140000 | 75% |
| Radio-off | 0 | 0x2c9a0 | 96% |

- The gateway and production images were built before the change moved onto the
  `main` that has PR #722, and were not built again after that. The radio-off
  image has the target files of `5ae7997b`; only the progress record changed
  after its build. Its app SHA-256 is
  `e7e18cefcba0a43b662cd9bdc0fad6698de1df0006c52d1face8828b71df0fe9`.
- `heltec_v43_radio_off_target_tests`: FAIL before step 3 ("V4.3 shared sources
  must equal the Heltec V4 default build's shared component sources, in
  order"), PASS after it. The radio check test passes, and the bench target
  test passes with 51 groups.
- No image was flashed.

### Dead ends

- The radio-off source was first added last in the list; the test also checks
  the order.

### Decisions

None.

### Back-references

- builds on: W-014 (the V4.3 build of the full firmware)

### Next

Direct messages themselves, behind `OPENTRAIL_SERVER_DIRECT` (off by default).
They need a bench before they are in any normal build.

### Later findings

## W-016: Direct message commands on the gateway link, no hardware

- date: 2026-12-27
- stage: 3 (build), 4 (host tests)
- author: Claude (session "TRL direct messages")
- hardware: none
- go-ahead: none needed (no hardware)
- commits: ed2e8606, 6e9554be
- pr: #730
- issue: #100

### Goal

The gateway image takes the server's commands for private texts with one member
(OT-0719), behind `OPENTRAIL_SERVER_DIRECT`.

### Done

1. Added the commands, the texts and events, and what waits for the server's
   answer (`gateway_direct.cpp`) to the gateway image with the switch on.
2. Added the bench switch `OPENTRAIL_SERVER_DIRECT_BENCH_LINK`. Without it the
   gateway offers no private texts, because its link is not protected.
3. Built five V4.3 images.

### Commands

In `D:\LimitedUnderground\Build\trl-direct`, with ESP-IDF v6.0.2 and
`IDF_TARGET=esp32s3`; `$t` is the target's folder, `$o` that build folder,
`fake.settings` the example settings file. Each image: this configure step with
its options, then `ninja -C "$o\<name>" -j2 all`.

    idf.py -C $t -B "$o\<name>" -DIDF_TARGET=esp32s3 "-DSDKCONFIG=$o\<name>.sdkconfig" <options> reconfigure

    gw43d   -DOPENTRAIL_GATEWAY=ON -DOPENTRAIL_SERVER_DIRECT=ON -DOPENTRAIL_BOARD=heltec_v4_3 "-DOPENTRAIL_GATEWAY_SETTINGS=$o\fake.settings"
    gwb43   as gw43d, and -DOPENTRAIL_SERVER_DIRECT_BENCH_LINK=ON
    gwoff   -DOPENTRAIL_GATEWAY=ON -DOPENTRAIL_BOARD=heltec_v4_3 "-DOPENTRAIL_GATEWAY_SETTINGS=$o\fake.settings"
    lt43d   -DOPENTRAIL_LORA_LINK_TEST=ON -DOPENTRAIL_SERVER_DIRECT=ON -DOPENTRAIL_BOARD=heltec_v4_3
    lt43dn  as lt43d, and -DOPENTRAIL_GROUPS_NEARBY=ON

### Results

| Image | Exit | App size | Free in its partition |
|---|---|---|---|
| gw43d | 0 | 0x1ab000 | 66% |
| gwb43 | 0 | 0x1ab010 | 66% |
| gwoff | 0 | 0x1a4b80 | 67% |
| lt43d | 0 | 0x12cbb0 | 76% |
| lt43dn | 0 | 0x133fd0 | 76% |

- The normal gateway image (gwoff) does not contain `direct_text` or
  `direct.send`.
- `heltec_v4_bench_target_tests` passes with 52 groups; the radio-off and
  radio check target tests pass.
- Internal RAM was not measured. No image was flashed.

### Dead ends

- The first build run failed: started from Git Bash, the ESP-IDF setup script
  does not find its tools. It works from PowerShell.
- gwb43 and gwoff were built twice. Tests that change the sources for a moment
  ran during the first build, so its result was not trusted.

### Decisions

None.

### Back-references

- builds on: W-015 (the storage areas)

### Next

A bench with two boards and `tools/gateway_link_client.py --direct`, with
made-up texts only. Note the free internal RAM of the gateway image.

### Later findings

## W-017: Secure gateway link, no hardware

- date: 2026-12-28
- stage: 3 (build), 4 (host tests)
- author: Claude (session "TRL direct messages")
- hardware: none
- go-ahead: none needed (no hardware)
- commits: f469d594
- pr: #733

### Goal

The gateway image speaks TLS to the server's own certificate and shows the
server its own key (OT-0722), when its settings file holds both. Part of
Limited-Underground/Trail-Server#144.

### Done

1. Added the settings lines `server_cert` and `gateway_key`, the TLS code
   (`gateway_tls.cpp`) and the rules of the link (`gateway_secure_link.hpp`).
2. Moved Mbed TLS's allocations to PSRAM in every gateway image; the link
   task's stack there grows from 6 KB to 16 KB when the link is secure.
3. Built four V4.3 images with made-up settings, one of them from the main
   branch before the change.

### Commands

In `firmware/targets/heltec_v4_bench`, ESP-IDF 6.0.2, for each image:

    idf.py -B <folder> -DIDF_TARGET=esp32s3 -DSDKCONFIG=<file> -DOPENTRAIL_GATEWAY=ON -DOPENTRAIL_BOARD=heltec_v4_3 -DOPENTRAIL_GATEWAY_SETTINGS=<file> reconfigure
    ninja -C <folder> -j4 all
    python -m esp_idf_size <folder>/opentrail_heltec_v4_bench.map

### Results

| Image | Exit | App size | Free in its partition | Static internal RAM left |
|---|---|---|---|---|
| plain link, main 5fc91f52 | 0 | 0x1a4c50 | 67% | 120272 |
| plain link | 0 | 0x1a4ed0 | 67% | 120272 |
| secure link | 0 | 0x1afd10 | 66% | 120176 |
| secure link, OPENTRAIL_SERVER_DIRECT=ON | 0 | 0x1b61d0 | 65% | 113680 |

- The gateway key is not in the build logs. It is in the secure images, as
  designed; those stay private.
- Host tests pass; the numbers are in the OT-0722 progress record.
- No handshake ran on a board, so its time and memory are unknown. No image
  was flashed.

### Dead ends

- Certificate dates were first left to the build option that turns their check
  off. The PC tests, where it is on, refused an old certificate; the code now
  ignores the dates itself.

### Decisions

None.

### Back-references

- builds on: W-016 (private texts, which need this link)

### Next

The bench table for the secure link in `docs/firmware/GATEWAY_BUILD_PROFILE.md`.

### Later findings
