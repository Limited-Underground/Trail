# Wio Tracker L1 Pro: engineering journal

Append-only. One entry per working session on the MeshTrail Firmware port to
the Seeed Wio Tracker L1 Pro (#344), newest at the bottom. Entries are never
rewritten: a correction is a new entry with `corrects: W-nnn`, and the only
addition allowed to an earlier entry is a dated line in its Later findings
(see [the journal template](../../templates/journal-entry.md) and
[ID scheme](../../README.md#ids)).

Related records: [pre-mortem](PREMORTEM.md) · [pin map](PINMAP.md) · owner's
workbook in the Portfolio, `devices/WIO-TRACKER-L1-PRO.md` (summary).

## W-001: Baseline, the build-only radio-off target (PR #349) and its history

- date: 2026-12-03
- stage: 1, 3 and 4 (the stages the earlier work reached)
- author: Claude (Firmwright phase 1 session), reconstructed from Git, GitHub and the Portfolio records; not a record of a live session
- hardware: none (this entry and the work it reconstructs used no device)
- go-ahead: none needed (no hardware, D-234)
- commits: 415c4227, 948ad8dc, merge 1b68b1ec
- pr: #349
- issue: #344
- refs: I-033, OT-0360

### Goal

Give the Wio journal a starting point that matches what already exists, so
the first entry for new code starts from known facts (D-252, Wio firmware
record proposal decision 5). Only facts found in Git, GitHub or the Portfolio
records are written here; everything else is marked unknown.

### Done

History before the port, from the records:

| Date | What | Source |
|---|---|---|
| 2026-08-13 | Read-only USB check of the unit (inventory ID `OT-CAND-004`), as a MeshCore companion candidate, not a MeshTrail target. It already ran MeshCore USB Companion `v1.17.0-727fc05`; USB ID `2886:1667` "Seeed Wio Tracker L1"; the bootloader (DFU) was not entered; the shipped firmware was not saved. | `hardware/WIO_TRACKER_L1_PRO_BRINGUP.md`, `tests/hardware/OT-020-2026-08-13.md` |
| 2026-08-14 | Windows-side Loader recognition and GNSS contracts for the Wio (commits `167fe35e`, `763ede9d`, `b11f3959`). No Wio firmware. | Git |
| 2026-11-12 | Review of an earlier Codex test workbook found the board is an nRF52840, which the Wio plan of D-045 (Heltec-identical firmware) had not accounted for. | Portfolio workbook log, I-033 |
| 2026-11-17 | Wio removed from Trail V1 (D-123). I-033 keeps one open need: the board label and PCB revision. | Portfolio DECISIONS, ISSUES |
| 2026-11-25 | MeshParty device session (D-185), owner present: Meshtastic 2.7.26.54e0d8d installed through the UF2 drive, no backup, no erase. Bootloader 0.9.2 with SoftDevice S140 7.3.0, as read from the unit's bootloader drive. The unit stays MeshParty's Meshtastic test radio. | Portfolio workbook, LOG |
| 2026-12-01 | Stage 1 desk work: Seeed wiki, both datasheets, schematic Rev v1.3, FCC certificate and the Wio-SX1262 module datasheet read and saved with SHA-256 (D-235); pin map traced from the schematic. | Portfolio workbook |

The build-only target, 2026-12-01 (OT-0360, PR #349):

1. `415c4227` (18:09 -05:00): new PlatformIO target
   `firmware/targets/wio_tracker_l1_radio_off`. It compiles, unchanged, the
   41 shared `firmware/components` sources of the Heltec V4 default build,
   with its own board definition, its own Arduino variant (identity pin map)
   and a pin map in `src/wio_l1_board.hpp`. `initVariant()` holds the SX1262
   reset (P1.07) low before `setup()`; the SoftDevice is never enabled, so
   Bluetooth is off; upload is refused. USB serial prints a boot line, one
   shared-code self-check (device-name codec round trip) and a heartbeat. Host
   tests `tests/host/wio_l1_board_tests.cpp` and
   `tests/host/wio_tracker_l1_target_tests.py`, registered in
   `tools/Test-Host.ps1`.
2. `948ad8dc` (18:56 -05:00): review fixes. Technical identifiers carry no
   product name (board `wio-tracker-l1-nrf52840-radio-off`, variant
   `wio_tracker_l1_radio_off`, namespace `opentrail::wio_l1`); the heartbeat
   also checks the reset pin is still an output; README wording on the
   window before `initVariant()`; line-anchored target-test checks.
3. Merged as `1b68b1ec` on 2026-12-01 at 19:40 -05:00 (GitHub: 2026-12-02 00:40:51 UTC).

Nothing was flashed. The unit still runs Meshtastic.

### Commands

From the target README (repository root, `WIO_L1_TOOLCHAIN_DIR` set to a
forward-slash path of the prepared xPack toolchain):

    python -m platformio run -d firmware/targets/wio_tracker_l1_radio_off

The builds of 2026-12-01 were run offline with
`D:\LimitedUnderground\Build\trl-wio-build\Build-WioL1.ps1 -Name <label>`.
That script sets a local PlatformIO core and package folder under
`D:\LimitedUnderground\Build\trl-wio-build`, the toolchain from
`D:\LimitedUnderground\Build\codex-repeater-prework\toolchain`, a dead proxy
(no network), and runs:

    C:\Python314\python.exe -B -m platformio run -j 2 -d <worktree>\firmware\targets\wio_tracker_l1_radio_off -c <out>\<label>.ini

The `<worktree>` was `D:\LimitedUnderground\Build\worktrees\trl-wio`, which has
since been removed, so the script does not run as it stands.

The exact host-test command lines: unknown (the PR names the tests and the
compiler flags, `g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror`, not the
full command).

Toolchain, as pinned in `platformio.ini` and the target README:

| Part | Version |
|---|---|
| PlatformIO | 6.1.18 |
| Platform | Seeed `platform-seeedboards` commit `a6fd41debbbcda13b5340fff50c9092ed3289194` |
| Framework | Seeed Adafruit nRF52 Arduino core 1.10101.0 |
| Compiler | xPack arm-none-eabi GCC 12.2.1 (from `WIO_L1_TOOLCHAIN_DIR`, not pinned by the build itself) |
| Other packages | tool-adafruit-nrfutil 1.503.0, framework-cmsis 2.50700.210515, tool-scons 4.40801.0 |
| Linker layout | S140 7.3.0, matching Seeed's `wio_tracker_l1_bootloader-0.10.0_s140_7.3.0.zip` |
| Python | `C:\Python314` (exact version: unknown) |

### Results

| Check | Result | Source |
|---|---|---|
| Build of `415c4227` (build "a", 17:28) | Pass: 48,812 B flash of 811,008 B, 7,604 B RAM of 237,568 B; 7 newlib stub link warnings, as on the SenseCAP P1-Pro target | PR #349 body; `D:\LimitedUnderground\Build\trl-wio-build\out\build-a.log` |
| Reproducibility of `415c4227` | 3 builds, 2 from empty build folders: identical ELF (`16ed2f24…5152`) and HEX (`9f8cded3…e46a`); maps differ only by folder name | PR #349 body |
| Build of `948ad8dc` (builds "d" and "e", 18:53 and 18:55) | Pass: 48,828 B flash, 7,604 B RAM | `build-d.log`, `build-e.log`; commit message |
| Reproducibility of `948ad8dc` | Two builds from empty folders: identical ELF and HEX | commit message `948ad8dc` |
| Image hashes of the merged code | **Unknown.** The full SHA-256 of the merged ELF and HEX was not recorded, and the ELF and HEX files are no longer in the build folder (only logs and maps). The PR gives only shortened hashes, and those are for `415c4227`. | checked 2026-12-03 |
| `wio_l1_board_tests.cpp` | Pass | PR #349 body |
| `wio_tracker_l1_target_tests.py` | Pass | PR #349 body |
| `heltec_v4_bench_target_tests.py` | 29 groups pass | PR #349 body |
| Repository docs checks | 48 tests OK, check passes | PR #349 body |
| CI on PR #349 | 12 of 12 checks pass | `gh pr checks 349`, read 2026-12-03 |
| Full `tools/Test-Host.ps1` locally | Not run (CI ran it) | PR #349 body |

### Dead ends

- The task first assumed the Heltec V4.3 radio-off approach (an ESP-IDF
  sibling project, D-142) would carry over. It cannot: the Wio is an
  nRF52840. The port followed the existing nRF52840 SenseCAP P1-Pro target
  instead (PlatformIO, Seeed nRF52 core). (Portfolio workbook Problems,
  2026-12-01.)
- The Seeed XIAO nRF52840 board definition was not reused: its start-up drives
  pins that are other signals on the Wio (the GNSS line P0.26, OLED SDA and
  LoRa SCK). The target has its own variant that drives only the radio reset.
- Seeed publishes no pin map as text and the schematic PDF has no readable
  layout; the pins were traced to net labels from the PDF's drawing
  coordinates.

### Decisions

- decision: D-045 (Wio may start once the device playbook exists), D-123 (not
  V1), D-234 (no-hardware work proceeds), D-235 (official downloads), D-142
  (radio-off first, the Heltec V4.3 counterpart)
- No ADR was written for the target.

### Back-references

- lesson: L-02 (applied: no hash-checked text inputs, so no new
  `.gitattributes` entries; target README preflight item 2)
- The target README records the porting-lessons preflight: items 3 to 5
  skipped (no device, no Bluetooth, no storage yet), item 7 no hardware.
- risk: R-01, R-02, R-16, R-18 (see the [pre-mortem](PREMORTEM.md))

Open unknowns carried forward (from the Portfolio workbook): the unit's SKU
(114993649 or 100030144) and PCB revision (I-033); the OLED I2C address (0x3C
or 0x3D); the buzzer drive pin; the TCXO voltage; the SX1262 module band
variant; the GNSS antenna type; whether the UF2 bootloader can read the app
back; whether the FCC ID covers LoRa; whether bootloader 0.9.2 on the unit
behaves like the 0.10.0 package the linker layout was matched to.

### Next

1. Owner: read the SKU and PCB revision from the board (I-033). Desk, a few
   minutes.
2. Firmwright phases 2 and 3 (hooks, checker) before the first new Wio code
   (D-252).
3. Next build-only step of #344: storage and Bluetooth (SoftDevice) board
   layer, with its pre-mortem rows (R-03, R-07, R-09, R-10) as test steps.
4. Stage 2 (recovery) needs an owner-present session.

### Later findings

## W-002: Names of other mesh firmware removed from this device's records (D-262)

- date: 2026-12-07
- stage: 3 (build records)
- author: Claude (D-262 public-names session), coordinator's task
- hardware: none (records and comments only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #392
- refs: R-04, R-17
- decision: D-262

### Goal

Apply the owner's decision D-262: files that are or may become public do not
name other mesh firmware projects.

### Done

1. PREMORTEM.md (R-04, R-17), PINMAP.md (USB row) and the schematic citation
   in `wio_l1_board.hpp` (comment only) no longer name other firmware; the
   schematic link is described instead of quoted.
2. W-001 still names the firmware the unit ran and runs. Earlier entries are append-only, so they keep their wording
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

## W-003: D-262 cleanup reverted (scope corrected)

- date: 2026-12-07
- stage: 3 (build records)
- author: Claude (coordinator)
- hardware: none (records and comments only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #392
- refs: R-04, R-17
- decision: D-262

### Goal

Undo W-002. The owner corrected the scope of D-262: it covers only the
Firmware Loader's board-identification research, not this device's records.

### Done

1. PREMORTEM.md (R-04, R-17), PINMAP.md (USB row) and the schematic citation in `wio_l1_board.hpp` are restored to their wording before Trail PR #393.
2. W-002 stays as written, because journal entries are append-only; this entry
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

- journal-entry: W-002

### Next

Unchanged from the previous entry.

### Later findings
