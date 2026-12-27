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

- 2026-12-15 causes: I-175 (the buzzer pin and OLED address left open here; buzzer traced in W-006)
- 2026-12-15 causes: I-176 (FCC coverage of LoRa left open here; checked in W-007)
- 2026-12-15 causes: I-216 (full image hashes of 948ad8dc not recorded; rebuilt and recorded in W-008)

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

## W-004: Storage layer on internal flash (issue #344 step 2, storage part)

- date: 2026-12-10
- stage: 3 and 4 (build and host tests)
- author: Claude (session started by the coordinator for #344 step 2)
- hardware: none (build only; the unit stays MeshParty's Meshtastic radio)
- go-ahead: none needed (no hardware, D-234)
- commits: b3d85da6, 4e306865, merge 8337a95a, 8feef94f, merges 5f8e977d and a4f115bc, 0739a6f1
- pr: #412
- issue: #344
- refs: R-08, R-09, R-10, R-20, R-21

### Goal

Give the Wio target the storage half of step 2: a store in the nRF52840's
internal flash behind the shared key/value interface the Heltec serves from
ESP-IDF NVS, build-only, with host tests. Bluetooth is the other half.

### Done

1. Read the core's storage code before choosing it. Its `InternalFS`
   (LittleFS 1.6, the 7 pages at 0xED000) emulates 128-byte blocks on 4 KB
   pages through one RAM page cache (`flash_cache.c`): each flush erases and
   rewrites a whole page, so a power cut there can lose unrelated files.
   Its Bluetooth library calls `InternalFS.begin()` from `bond_init()`, which
   erases and formats a region it cannot mount.
2. Wrote an own page journal for the same 7 pages
   (`src/wio_l1_flash_journal.*`), the shared `PersistentKvBackend` on top of
   it (`src/wio_l1_journal_kv.*`) and an NVMC port that refuses while the
   SoftDevice runs (`src/wio_l1_nvmc_flash.*`).
3. `main.cpp` probes storage read-only at boot and prints a storage line; the
   image never formats, writes or erases.
4. Host tests `tests/host/wio_l1_storage_tests.cpp` with a fake that behaves
   like the NVMC (R-08), registered in `tools/Test-Host.ps1`; target tests
   extended.
5. Two offline builds from empty folders; target README storage section with
   the Heltec and Wio side by side.
6. An independent review (separate agent, code only) found two defects,
   fixed in `4e306865`: a power cut while the first format programs a page
   header, or while a leftover header is erased, left a page that read as
   foreign, so the region stayed closed until an explicit erase; and a failed
   flash read during a key lookup was taken as a missing key. New test groups
   for both fail on `b3d85da6` and pass on `4e306865`. Two more offline
   builds (`s2-c`, `s2-d`) after the fix.
7. Merged origin/main (`8337a95a`; one conflict in `LESSONS.md`, L-33 to L-35
   from #409 kept before L-36).
8. Coordinator review, fixed in `8feef94f`: wipe key and value copies from
   RAM on every exit (journal buffer, staged copy, temporaries, destructors);
   scrub replaced or erased values from flash in the key, secret, owner and
   pairing namespaces (`kScrubbedNamespaces`; the commit compacts at once); a
   tighter foreign-data guard; wider cut sweeps. The requested "seal word
   still erased" condition did not hold for real pages: the sweep found a
   cut seal followed by a cut erase, which leaves the seal word arbitrary. The
   guard instead allows only page 0 at generation 1 (the only page the first
   format writes), with every header word between erased and written and an
   erased or entries-only body. Two more builds (`s2-e`, `s2-f`).
9. Coordinator recheck: the page-check chunks and the adapter's composed
   keys were still left on the stack; now wiped on every exit. The scrub
   cost note said two erases per commit; it is one compaction, normally one
   erase. Two more builds (`s2-g`, `s2-h`): 57,320 B flash, 10,428 B RAM,
   ELF `6411cff71d9dc622f7833ad69bdaec5be5598e72fd1b34eb30b52ed47aac83f3`,
   HEX `fb4bb998c7350b4d962bf6ac97d1380d47bae7b8acb217a8458f9a5647103c1e` in
   both.

### Commands

    D:\LimitedUnderground\Build\worktrees\trl-wio> g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -O1 -I firmware/components/persistence/include tests/host/wio_l1_storage_tests.cpp firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_flash_journal.cpp firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_journal_kv.cpp firmware/components/persistence/src/persistent_storage_kv.cpp -o D:/LimitedUnderground/Build/trl-wio-build/out/host/wio_l1_storage_tests.exe
    python -B tests/host/wio_tracker_l1_target_tests.py
    D:\LimitedUnderground\Build\trl-wio-build\Build-WioL1.ps1 -Name s2-a
    D:\LimitedUnderground\Build\trl-wio-build\Build-WioL1.ps1 -Name s2-b
    D:\LimitedUnderground\Build\trl-wio-build\Build-WioL1.ps1 -Name s2-c
    D:\LimitedUnderground\Build\trl-wio-build\Build-WioL1.ps1 -Name s2-d
    tools\Test-Host.ps1 -Shard Native

The offline build uses `D:\LimitedUnderground\Build\trl-wio-build\out\platformio.local.ini`,
regenerated from the target's `platformio.ini` (the step 1 copy is kept as
`platformio.local.step1.ini`).

### Results

- `wio_l1_storage_tests`: pass, 0.8 s. Power cut at every flash operation
  of a plain write (21 operations) and a compacting write (111), each also
  with a second cut during the repair at the next start: the key is always
  the old or the new value, other keys survive, the next write works.
  4,000 random steps with 93 cuts: consistent. 20,000 writes of 32-64 B:
  76 to 77 erases per page. No word written twice, no bit set by a program.
  After the review fixes: cuts at every one of the 4 operations of the first
  format, each followed by a cut at every point of the repair: all 24 pairs
  end in a working journal; cuts while erasing leftover pages: all recover;
  failing reads return not_ready and change nothing.
- `wio_tracker_l1_target_tests.py`: PASS.
- Build `s2-a` and `s2-b` (`b3d85da6`): 56,064 B flash, 10,428 B static RAM;
  ELF `edb72819e4869d43c2e3727cbe2d04a911991eea448bd21e38a7a96dcc24c312`, HEX
  `0baf65eb82e56b175aeb4a918bce73a85d812075ac6cf66a98282470c3443352` in both.
- Build `s2-c` and `s2-d` (`4e306865`, the PR head's code): 55,776 B flash,
  10,428 B static RAM; ELF
  `8de21ea287ad67ac4be15ce2c3a3a3593cfc6f667dfd106e74175379a380dd52`, HEX
  `660511da7e05e846e7a3137b6595dc0eb9b05f3e04a341b20cf3c4767a17557c` in both;
  only the 7 newlib stub link warnings; no `InternalFS` or LittleFS symbol
  in the ELF.
- After `8feef94f`: all storage tests pass. Sweeps with a cut at every
  operation and then at every operation of the repair: plain write 21
  operations (22 trials), compacting write 111 (202), wrap from page 6 to 0
  111 (202), erase 5 (6), compacting erase 95 (186), scrubbed write 60 (100),
  scrubbed erase 23 (42); first format 4 operations, 24 cut pairs; foreign
  pages with the magic bits untouched; scrubbed values absent from flash; no
  key or value bytes left in RAM. Build `s2-e` and `s2-f`: 57,080 B flash,
  10,428 B static RAM; ELF
  `7ab90cba3bdbe14ab6d03e66566e2535c92b6bab9cf2a68f483c24a28b620d45`, HEX
  `8fdac4b817801624a69941f10feda0e93fbf7f18d9869366a10647ec3466bf64` in both.
- Native host shard: the first run stopped at the Firmwright records test,
  which read this entry's draft (a PR-number placeholder and a bare W-004 in
  a lesson heading); fixed, rerun recorded in the PR.

### Dead ends

- The first test run took minutes: every lookup re-read and re-checked every
  entry (quadratic, and slow on the board too, R-09). Replaced by a RAM index
  of live keys built once when the journal opens.
- Two test mistakes, not journal faults: a page filler loop that never ended
  (a filler write compacted the page and freed it again) and a check that
  expected a cut write to keep the new value.

### Decisions

- No owner decision needed. Own journal instead of `InternalFS` (reason
  above); the Bluetooth step drives the SoftDevice directly instead of the
  core's Bluetooth library, so `InternalFS` is never started.

### Back-references

- risk: R-08
- risk: R-09
- risk: R-10
- lesson: L-24
- lesson: L-36

### Next

Step 2, Bluetooth part (build only, next PR): SoftDevice S140 driven
directly, a SoftDevice flash path for the journal, the Heltec GATT layout with
Service Changed, LE Secure Connections bonding with keys in the journal, no
advertising until the owner's first-boot session.

### Later findings

- 2026-12-10 causes: I-283

## W-005: Capture backfilled for W-004; the hooks did not run in that session

- date: 2026-12-10
- stage: 3 and 4 (records)
- author: Claude (the same session as W-004)
- hardware: none (records only)
- go-ahead: owner, 2026-12-10, in the session: "Yes, backfill now"
- commits: none (this entry's own commit)
- pr: #418
- issue: #344
- refs: I-283, R-22, L-37

### Goal

Record the gap the owner found and backfill what the Firmwright phase 2 hooks
should have captured during W-004 (D-250, D-252).

### Done

1. The owner asked whether every Wio step was logged. Checking the capture
   store showed that it was not: `D:\LimitedUnderground\Build\firmwright\evidence`
   had nothing newer than 2026-12-08, and no Wio transcript had been
   archived.
2. Cause: the hooks are switched on by `.claude/settings.json` in the Trail
   repository, so they load only in a Claude Code session whose project
   folder is the Trail checkout. W-004's session was started in
   `C:\Projects\LimitedUnderground` (the workspace) by the coordinator
   session, and worked in a Trail worktree by path. No build command was
   captured, no transcript was archived, and nothing enforced the journal
   entry or the flash gate. The journal entry W-004 and the other records
   were written by hand.
3. Backfilled 24 evidence records into
   `D:\LimitedUnderground\Build\firmwright\evidence\wio-tracker-l1-pro.jsonl`, in the
   hooks' format, each marked `"backfilled": true`:
   - 8 target builds (`s2-a` to `s2-h`): log hash, commit, ELF and HEX
     hashes;
   - 10 test runs with log files (native host shard runs and docs tests),
     including the two failed runs;
   - 6 summary records for runs that left no log file (ad-hoc storage test
     builds, target tests, Firmwright and docs checks, the debug and
     mutation harnesses, CI), each pointing at the archived transcript.
4. Archived the session transcript, with its review subagent, as
   `D:\LimitedUnderground\Backup\TRL-WIO\transcripts\2026-12-10_bbe7a0ab_wio-storage-session.zip`,
   with the backfill script next to it.
5. Started this device's `PROBLEMS.md` with I-273, I-274, I-275 and I-283;
   added pre-mortem R-22 and lesson L-37.

### Commands

    python -I D:\LimitedUnderground\Backup\TRL-WIO\transcripts\backfill_wio_evidence.py

The script ran from a temporary folder; this is the copy kept next to the transcript.

### Results

24 records appended. The backfilled image hashes equal the ones W-004
records: `s2-a`/`s2-b` `edb72819`/`0baf65eb`, `s2-c`/`s2-d`
`8de21ea2`/`660511da`, `s2-e`/`s2-f` `7ab90cba`/`8fdac4b8`, `s2-g`/`s2-h`
`6411cff7`/`fb4bb998` (ELF/HEX, first 8 hex digits).

### Dead ends

None.

### Decisions

- Backfill, as the owner asked. How to stop it recurring (start Wio sessions
  only in the Trail checkout, or switch the same hooks on for the workspace
  folder) is the owner's decision, still open (I-283).

### Back-references

- caused-by: W-004
- risk: R-22
- lesson: L-37

### Next

The owner decides how the capture is guaranteed for the next Wio session;
no Wio code until then (L-37). Then the Bluetooth part of #344 step 2.

### Later findings

## W-006: Pre-mortem row R-23 from lesson L-43 (Heltec V4.2 RAM panics, I-347)

- date: 2026-12-15 (first attempted 2026-12-13 in the I-347 session and reverted there)
- stage: 3 (pre-mortem)
- author: Claude (I-347 firmware session, OT-0435)
- hardware: none (records only)
- go-ahead: none needed (no hardware)
- commits: none (this entry's own commit)
- issue: #344
- refs: I-347, L-43, R-23

### Goal

Carry lesson L-43 into this device's pre-mortem, as the lesson template asks
for a lesson that can be checked before hardware.

### Done

1. On 2026-12-13 the I-347 session (Trail PR #437, merged) added this row in
   its worktree, then reverted it with `git checkout` before committing, to
   keep that PR to the Heltec V4.2 fix; nothing of this device changed then.
   The journal gate still saw the edit, so the row is added now on its own.
2. Added R-23: free RAM running short under load (static RAM growth,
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

### Dead ends

None.
## W-007: Checker: commit hashes, commit trailers and happened risks (I-218)

- date: 2026-12-15
- stage: 3 (records)
- author: Claude (Firmwright session)
- hardware: none (records and checker only)
- go-ahead: none needed (no hardware, D-234)
- commits: none (this entry's own commit)
- issue: #370
- refs: I-218, I-216, R-16

### Goal

Close I-218: teach the Firmwright checker to check commit hashes against
Git, the commit trailers against the journal, and that a risk marked
`happened` names its problem; set R-16 to `happened (I-216)`.

### Done

1. `tools/firmwright/fwr.py`: a `happened` risk must name an I-number. With
   `--history` (which needs `--base`, and which CI passes on pull requests
   only), commit hashes newly named in the records must be in the
   repository's history. The trailers of the commits since the base are
   checked too: `Wio-Stage:` is required on Wio commits from 2026-12-16, and
   `Journal:` and `Refs:` must resolve.
2. R-16's status was `happened (W-001: merged image hashes unknown)`. It is
   now `happened (I-216; W-001: merged image hashes unknown)`. Pre-mortem
   rows are not append-only.
3. On `main`, only the Firmwright phase 1 and phase 3 commits carry
   `Wio-Stage:`. None of the Wio code commits do (PR #349, PR #412). So the
   missing-trailer rule starts on 2026-12-16 instead of failing on history.

### Commands

Working folder `D:\LimitedUnderground\Build\worktrees\trl-i218` (branch
`fix/i218-checker-hashes-trailers` from `origin/main` `84d0a51d`).

    python tools/firmwright/fwr.py check --portfolio C:\Projects\LimitedUnderground\Portfolio
    python tools/firmwright/fwr.py check --base origin/main --history --portfolio C:\Projects\LimitedUnderground\Portfolio
    python tests/host/firmwright_tests.py

### Results

- Before the R-16 fix: 2 problems, both `risk-happened` (this R-16 and
  heltec-v4.3/R-22).
- After: 0 problems with `--base origin/main --history` and the Portfolio.
- `firmwright_tests.py`: 69 tests, OK.

### Dead ends

The first version checked every commit hash in the records against Git on
every run. It passed locally but failed in CI on PR #473: three Heltec V4.3
entries name commits that are not on `main` (`453a50c8`, a local branch
never pushed, as its entry says; `5165d4ff` and `8484fa51`, squashed into
`5ab055c4` by PR #386). Locally they still existed as old objects. Entries
are append-only and squash merges are allowed, so the check now covers only
hashes newly named in a pull request.

### Decisions

None new. The 2026-12-16 start for the missing-trailer rule is a checker
setting, documented in the README.

### Back-references

- risk: R-16

### Next

Every Wio commit from 2026-12-16 carries `Wio-Stage:`. The next Wio code
session (#344 step 2, Bluetooth) is the first to be checked.
## W-008: Buzzer pin traced in the schematic; OLED address still needs the unit

- date: 2026-12-15
- stage: 1 (records)
- author: Claude
- hardware: none (schematic only)
- go-ahead: none needed (desk work, D-234)
- commits: none (this entry's own commit)
- issue: #344
- refs: I-175

### Goal

Settle the two board facts I-175 left open: which nRF52840 pin drives the
buzzer, and which OLED I2C address resistor is fitted.

### Done

1. Read the positioned text and wire geometry out of Seeed's schematic PDF
   (Rev v1.3, `D:\LimitedUnderground\Build\trl-wio-build\sources\Wio_Tracker_L1_Pro_SCH_PDF.pdf`)
   with a short script, because the plain text layer loses which label sits
   on which pin and no PDF renderer is installed here.
2. Sheet 6 (nRF52840): the `BUZ_PWM` global label's outline ends at x 52500,
   on the pin whose number is AD22 and whose name is `P1.00@AD22`. The same
   method on the neighbouring `Flash_QSPI_CSN` label gives P0.25 (AC21),
   which matches the pin map's earlier reading.
3. Sheet 5 (Display&Buzzer): `BUZ_PWM` goes through R65 (100 Ω) to the gate
   of Q13 (LBSS138WT1G, N-channel MOSFET) that switches buzzer BUZ1
   (2700 Hz) with R39 (10 Ω) in series and D12 (1N4148WS) across it; R64
   (100 kΩ) and C97 (220 pF) sit at the gate. Sheet 3: the buzzer supply
   BUZ_3V3 comes from its own regulator U8 (ME6230A33M3G, three pins, no
   enable).
4. OLED address: sheet 5 only gives the option (R11 fitted = 0x3D, R12
   fitted = 0x3C) and does not mark either as not fitted. The schematic
   cannot settle it.

### Commands

    python -I <scratch>\tool\kitext.py Wio_Tracker_L1_Pro_SCH_PDF.pdf

The script decompressed the PDF's page streams and listed each text item
with its position; scratch removed afterwards.

### Results

- Buzzer: P1.00 (Arduino pin 32), From schematic. High turns the buzzer
  on (low-side N-channel switch).
- OLED address: still Unknown.

### Dead ends

- A first reading put `BUZ_PWM` on Q14 from text that only happened to be
  nearby in the layout text; the revision history says Q14 is not fitted
  (v1.1 item 5, e-ink reset). Part positions showed the driver is Q13.

### Decisions

None.

### Back-references

- caused-by: W-001

### Next

- OLED address: a clear photo of the board area around R11/R12 (stage 1,
  together with the SKU and PCB revision the owner is reading), or probe
  both addresses at stage 6.
- Buzzer: confirm that R64 pulls the gate low and that the buzzer stays
  silent with P1.00 untouched, at stage 6; add `BUZ_PWM` to
  `wio_l1_board.hpp` with the buzzer bring-up.

### Later findings

## W-009: FCC coverage of LoRa on the Wio checked (I-176)

- date: 2026-12-15
- stage: 1 (records)
- author: Claude
- hardware: none (desk work)
- go-ahead: none needed (desk work, D-234)
- commits: none (this entry's own commit)
- issue: #344
- refs: I-176, R-24

### Goal

Find out whether any FCC grant covers MeshTrail LoRa transmit (902-928 MHz)
on the Wio, before any Wio radio work.

### Done

1. Read Seeed's saved certificate (`Wio Tracker L1 FCC Certification.pdf`,
   SHA-256 `a7f02238…d861`): FCC ID Z4T-TRACKER-L1, granted 2025-08-24 by
   Kiwa, class DTS, part 15C, 2402.0-2480.0 MHz, 0.0016 W conducted. Its
   grant note gives a "simultaneous transmission" SAR value, so a second
   transmitter was assessed in that filing.
2. Read the public grant lists (fccid.io; fcc.report and the FCC EAS page
   refused automated reads with HTTP 403):
   - https://fccid.io/Z4T-TRACKER-L1: one grant only, the Bluetooth one
     above; "Modular Equipment: Does not apply"; no LoRa exhibit title.
   - https://fccid.io/Z4T-WIO-SX1262 (the Wio-SX1262 LoRa module, single
     modular approval, for OEM integration, 20 cm separation in its notes):
     2024-10-16 grants, DSS 902.3-914.9 MHz and DTS 903.0-914.2 MHz, both
     0.092 W conducted; 2026-12-11 Class II permissive change "Add model
     series Wio-SX1262-N", DTS 902.5-926.5 MHz (0.081 W) and DSS
     902.2-927.8 MHz (0.092 W).
3. Schematic Rev v1.3 names the radio part Wio-SX1262 once (which variant:
   not shown).
4. MeshTrail's US plan (`region_radio_plan.hpp`, US915): one listed channel,
   925.1 MHz, 500 kHz bandwidth (D-135 bench profile).

### Commands

    pdftotext -layout "Wio Tracker L1 FCC Certification.pdf" fcc.txt

Grant pages read through a web-fetch subagent (three pages read, two
refused with 403).

### Results

- No LoRa grant exists under Z4T-TRACKER-L1 in the readable records.
- 925.1 MHz is outside the module's 2024 grants and inside the 2026-12-11
  ranges, which were added for the Wio-SX1262-N model series. Whether that
  covers the module fitted in this Wio is not shown by any source read.
- Not a legal conclusion; the owner decides (R-24).

### Dead ends

- fcc.report and apps.fcc.gov returned HTTP 403 to the automated read; the
  FCC record itself was not read directly.

### Decisions

None. R-24 holds Wio LoRa transmit until the owner's check.

### Back-references

- caused-by: W-001

### Next

Owner, together with the SKU and PCB revision reading: read the unit's label
for a "Contains FCC ID" line. Then ask Seeed which module and grant cover
LoRa on the Wio Tracker L1 Pro at 925.1 MHz (recommended), or decide a Wio
channel inside 903.0-914.2 MHz.

### Later findings

## W-010: Full image hashes of the merged radio-off build; build script fixed (I-216)

- date: 2026-12-15
- stage: 3 (build only)
- author: Claude
- hardware: none (builds on the PC; nothing flashed)
- go-ahead: none needed (desk work, D-234)
- commits: none (this entry's own commit); built 948ad8dc, 415c4227 and 84d0a51d
- issue: #344
- refs: I-216

### Goal

Record the full SHA-256 of the image merged by PR #349 (`948ad8dc`), which
W-001 lacked, and make the offline build script take the source tree as a
parameter instead of the removed worktree `trl-wio`.

### Done

1. `D:\LimitedUnderground\Build\trl-wio-build\Build-WioL1.ps1` now takes
   `-Name <label> -Worktree <Trail checkout>`. It builds the target's own
   `platformio.ini` from that checkout and replaces only the platform and
   package sources (local archives), `src_dir`, `build_dir` and the map
   path. It refuses if an override does not apply, if a download URL is
   left, or if the output name already exists. It writes
   `out\<Name>.hashes.txt` with the commit, whether tracked files were
   changed, the exit code and the full SHA-256 and size of `firmware.elf`
   and `firmware.hex`. Before, it built a private copy of the ini
   (`out\platformio.local.ini`) with its own source list, so a change to the
   target's ini on `main` would not have reached the offline build.
2. The first build failed: `arm-none-eabi-g++` not found. The 2026-12-13
   Build cleanup had cleared every folder named `bin` under
   `D:\LimitedUnderground\Build`, including the compiler's `bin` and
   `arm-none-eabi\bin` in the three toolchain copies
   (`codex-repeater-prework\toolchain\g`, `...\k\toolchain-gccarmnoneeabi`,
   `trl-wio-build\packages\toolchain-gccarmnoneeabi`); list in
   `D:\LimitedUnderground\Deleted\2026-12-13_build-output-cleared.tsv`.
   Restored them from the archive already on disk,
   `codex-repeater-prework\toolchain\downloads\xpack-arm-none-eabi-gcc-12.2.1-1.2-win32-x64.zip`
   (SHA-256 `5662a2d95bd5b28d24797709864fa8e1379a3bd103112f3c96a6c16db1e2e44a`),
   no download. The result equals the cleared folders: `g\bin` 71 files,
   96,746,051 bytes; `arm-none-eabi\bin` 10 files, 12,748,287 bytes.
3. Built each commit from a clean detached worktree with empty output
   folders.

### Commands

    Build-WioL1.ps1 -Name i216-948-a  -Worktree D:\LimitedUnderground\Build\worktrees\trl-i216-948
    Build-WioL1.ps1 -Name i216-948-b  -Worktree D:\LimitedUnderground\Build\worktrees\trl-i216-948
    Build-WioL1.ps1 -Name i216-main-a -Worktree D:\LimitedUnderground\Build\worktrees\trl-i216-main
    Build-WioL1.ps1 -Name i216-main-b -Worktree D:\LimitedUnderground\Build\worktrees\trl-i216-main
    Build-WioL1.ps1 -Name i216-415-a  -Worktree D:\LimitedUnderground\Build\worktrees\trl-i216-415

Logs, maps and hash files are in `D:\LimitedUnderground\Build\trl-wio-build\out\i216-*`.

### Results

All five builds exit 0, with no tracked changes in the source trees.

| Commit | Builds | `firmware.elf` SHA-256 (bytes) | `firmware.hex` SHA-256 (bytes) |
|---|---|---|---|
| `948ad8dc` (PR #349 merged) | 2, identical | `208242d519d936ef4bfd83d5783a03e7845e7026bc4817fe7a0e52f82a03846b` (137,824) | `387989f6b320a25987edb43aa1de0338d81c160bca91a5b1ce044f60be8fd5b3` (137,413) |
| `415c4227` (PR #349 body) | 1 | `16ed2f24b2db83f7c9be8b4618b1129fb3d0337ad8043bfa86016d17f6425152` (137,836) | `9f8cded3518ba6ef18a3e4fd9ed0aa143c3edca58ebe8729c6a941f979c9e46a` (137,368) |
| `84d0a51d` (`main` today) | 2, identical | `6411cff71d9dc622f7833ad69bdaec5be5598e72fd1b34eb30b52ed47aac83f3` (144,916) | `fb4bb998c7350b4d962bf6ac97d1380d47bae7b8acb217a8458f9a5647103c1e` (161,287) |

`415c4227` gives exactly the short hashes in the PR #349 body
(`16ed2f24…5152`, `9f8cded3…e46a`), and `main` gives exactly W-004's
(`6411cff7…83f3`, `fb4bb998…1c1e`; the Wio target has not changed since
PR #412). So the changed script and the restored compiler reproduce the
earlier builds, and the `948ad8dc` row is the merged image's identity.

### Dead ends

- The first build `i216-948-a` failed (compiler missing, item 2). Its output
  was moved to `D:\LimitedUnderground\Deleted\2026-12-15_TRL-WIO_i216-948-a`
  and `..._failed-i216`, and the name was reused after the fix.

### Decisions

None.

### Back-references

- caused-by: W-001

### Next

`out\platformio.local.ini` is no longer read by the script; keep it until
the coordinator has reviewed this, then move it to Deleted. The Bluetooth
part of #344 step 2 builds with the new `-Worktree` form.

### Later findings

## W-011: Shared source list follows the V4 again, image unchanged

- date: 2026-12-27
- stage: 3 (build), 4 (host tests)
- author: Claude (session "TRL direct messages")
- hardware: none
- go-ahead: none needed (no hardware)
- commits: 5ae7997b
- pr: #723
- issue: #100

### Goal

Keep this target's shared sources equal to the Heltec V4 default build's,
after OT-0712 added `delivery/src/server_direct_areas.cpp` there.

### Done

1. The V4 change went into PR #723 without this target. Its admission test
   failed in the pull request's native host tests.
2. Added the file as the first shared source in `platformio.ini`, the place it
   has in the V4 list, and set the count in the README to 42.
3. Built the image once, offline, from the packages W-010 used.

### Commands

In `D:\LimitedUnderground\Build\worktrees\trl-direct-check`:

    python -X utf8 -B tests/host/wio_tracker_l1_target_tests.py

In `D:\LimitedUnderground\Build\trl-direct\wio`:

    python -m pip download --no-deps --no-binary :none: -d dl platformio==6.1.18
    python -m pip install --target pio dl/*
    pwsh -NoProfile -File build.ps1 -Name ot0712 -Worktree D:\LimitedUnderground\Build\worktrees\trl-direct-check

`build.ps1` is a copy of `trl-wio-build\Build-WioL1.ps1` with another output
folder and `PYTHONPATH`; `core` and `packages` are copies too.

### Results

- `wio_tracker_l1_target_tests`: FAIL before the change ("Wio shared sources
  must equal the Heltec V4 default build's shared component sources, in order,
  plus the listed storage seam"), PASS after it.
- Build exit 0, no tracked changes in the source tree. RAM 10,428 B, flash
  57,320 B. `server_direct_areas.cpp` is compiled; nothing calls it yet.

| File | SHA-256 (bytes) |
|---|---|
| `firmware.elf` | `7c87af3693071a0a382d3cdbe834af6cd6125e66e383c63c3f6d9d2bc15ff71f` (144,916) |
| `firmware.hex` | `fb4bb998c7350b4d962bf6ac97d1380d47bae7b8acb217a8458f9a5647103c1e` (161,287) |

The HEX is the same as W-010's `main` build. The ELF differs; I did not look
into why. The source was committed with the same target files as `5ae7997b`;
only the progress record changed after the build.

- PlatformIO 6.1.18 wheel from PyPI, SHA-256
  `94ef70a242ddcb93e020b0250c4f61e65b347411e8dfe36f79efb759c09324fa`, equal to
  the value PyPI lists.

### Dead ends

- `Build-WioL1.ps1 -Name ot0712` failed: "No module named platformio". It takes
  PlatformIO and the package archives from
  `D:\LimitedUnderground\Build\codex-repeater-prework\toolchain`, which no
  longer exists. The shared script is unchanged and still fails.
- The file was first added last in the list; the test also checks the order.

### Decisions

None.

### Back-references

- builds on: W-010 (packages, script and the hashes compared with)

### Next

Repair the shared build script or its toolchain folder before the next Wio
build. No hardware step follows from this change.

### Later findings
