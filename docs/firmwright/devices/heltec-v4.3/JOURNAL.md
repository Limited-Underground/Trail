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
