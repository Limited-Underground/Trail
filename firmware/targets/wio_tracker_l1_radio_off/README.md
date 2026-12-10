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
- carries the internal-flash storage layer (issue #344 step 2, below) and
  probes it read-only at boot: it reports what the storage region holds and
  reads one shared configuration slot, but never formats, writes or erases;
- runs one shared-code self-check (companion device-name codec round trip) and
  prints a boot line, a storage line and a heartbeat on USB serial.

Bluetooth to the phone, OLED, buttons, GNSS, battery and the LoRa radio are
not ported yet. Nothing in this image transmits.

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

## Storage (internal flash)

The Heltec target keeps its state in ESP-IDF NVS. The nRF52840 has no NVS, so
this target has its own small page journal, written to the nRF52840's flash
rules, behind the same shared interface the Heltec serves from NVS
(`persistence::PersistentKvBackend`, with the same partition, namespace and
key names and the same 15-character limits).

- [`src/wio_l1_flash_journal.hpp`](src/wio_l1_flash_journal.hpp): the journal.
  Portable C++; it reaches flash only through `FlashPort`, so the host tests
  run the same code.
- [`src/wio_l1_journal_kv.hpp`](src/wio_l1_journal_kv.hpp): the shared
  key/value seam on top of it (`partition/namespace/key`). One staged
  mutation; `commit()` returns only after the value is programmed and read
  back.
- [`src/wio_l1_nvmc_flash.hpp`](src/wio_l1_nvmc_flash.hpp): the board's flash
  through the NVMC, refused while the SoftDevice is enabled.

**Where.** The 7 pages from 0xED000 to 0xF4000: outside the linked image
(the linker's flash ends at 0xED000) and directly below Seeed's bootloader.
The nRF52 core reserves these pages as application data. Whether the unit's
bootloader (0.9.2) leaves them alone on a serial DFU update is unverified and
belongs to the stage 2 check (pre-mortem R-18).

**Why not the core's file system.** The core's `InternalFS` (LittleFS 1.6 in
the same 7 pages) emulates 128-byte blocks on 4 KB pages through one RAM page
cache: every flush erases and rewrites a whole 4 KB page. A power cut between
that erase and the rewrite loses every block on the page, including other
files, so LittleFS's power-loss guarantee does not hold there. This target
never uses `InternalFS`; a target test refuses it. The core's Bluetooth
library (`Bluefruit`) calls `InternalFS.begin()`, which formats a region it
cannot mount, so the Bluetooth step drives the SoftDevice directly instead.

**How a write stays safe.** Each page starts with a header (magic,
generation, its complement, seal word). Exactly one sealed page is in use,
the one with the highest generation. A write appends one entry: header word,
its complement, CRC-32, key and value, then a commit word. Until the commit
word is programmed the old value stays the valid one. When the page is full,
the live entries are copied to the next page of the ring, that page is
sealed, and only then is the old page erased. Every word is programmed once
between erases (the nRF52840 allows two). A cut erase can only turn bits to
one, so it can never make a stale page look newer.

**Opening.** `open_read_only()` reads only. `open_read_write()` formats an
erased region and erases pages left over by an interrupted compaction or an
interrupted format. The first format only ever writes page 0 with
generation 1; a cut while it is written, or while it is erased again, leaves
every header word between erased and written and the rest of the page erased,
so that page is recognised as an unfinished format of ours and the region
formats again instead of staying closed. Any other unknown page counts as
somebody else's data. A
region holding anything else (for example the Meshtastic file system now on
the unit) is reported as `foreign` and never formatted automatically; only
`erase_region()` clears it, and only an owner-approved first provision or
factory reset may call it. The radio-off image calls neither.

**Old values and secrets.** Replacing or erasing a value appends a new
entry; the older entry stays in flash until its page compacts, as NVS keeps it
until its page is erased. For the namespaces that hold keys, secrets, owner and
pairing records (`kScrubbedNamespaces` in `wio_l1_journal_kv.hpp`: `ot_secret`,
`ot_owner`, `ot_v1_owner`, `ot_identity_v1`, `ot_pair`, `ot_direct`,
`ot_group_ipr`, `ot_group_ipl`) a commit compacts at once, so the page holding
the old value is erased before the commit reports success. That costs a
compaction per commit: normally one page erase (two if a cut left the ring's
next page dirty) and the copy of up to 2 KB, about 0.1 to 0.2 s by the
datasheet figures. If `ot_pair` or `ot_direct` records ever live on this
journal, a pairing service call that makes 18 such writes would block for
about 3.6 s and must be split into steps first (Portfolio I-255). If the power is cut during that compaction, the commit reports
uncertain and the old value can stay in flash until the next compaction. In
RAM, the journal's buffer, the adapter's staged copy and composed keys, and
the temporaries (including the buffers that check pages) are wiped on every
way out of a read, write, erase, compaction and commit, and in
the destructors. The shared `PersistentStorageKv` adapter keeps its own
64-byte working copies of the slots it serves; that is shared code, unchanged
here.

**Limits.** Values up to 512 bytes, keys up to 47 characters, at most
2,048 bytes of live entries (102 keys) per journal. That holds the V1 owner
record, a bond, the name, region, profile and configuration slots. It does not
hold the Heltec's full storage model (about 16,000 NVS entries planned in
`board_storage_budget.hpp`): the pairing, group and direct-chat stores need
the 2 MB QSPI flash, a later step.

**Wear and timing.** The ring spreads erases over all 7 pages. In the host
test, 20,000 writes of 32 to 64 bytes cost 76 to 77 erases per page. Nordic
rates the nRF52840's flash for 10,000 erase cycles per page, a word write at
up to 41 µs and a page erase at up to 85 ms (nRF52840 Product Specification;
these figures were not re-read or measured in this task). By those figures a
64-byte slot write (27 words) takes about 1 ms and a compaction (normally
one erase and up to 2 KB of copying) about 0.1 to 0.2 s; the first boot with storage measures
them (pre-mortem R-09).

### Heltec V4 and Wio, side by side

| | Heltec V4 (ESP32-S3, ESP-IDF) | Wio Tracker L1 Pro (nRF52840) |
|---|---|---|
| Store | NVS in the `nvs` partition | Own page journal in 7 internal-flash pages |
| Shared interface | `PersistentKvBackend` over NVS | The same interface over the journal (`JournalKvBackend`) |
| Replacing a value | NVS entry write and commit | One appended entry; the old value stays valid until the commit word |
| Wear | NVS rotates pages within its partition | Ring of 7 pages, one erase per page per lap; 10,000 cycles per page rated |
| Writes while Bluetooth runs | NVS works beside NimBLE | Refused while the SoftDevice runs, until the Bluetooth step adds the SoftDevice flash path |
| Encryption at rest | None in the V1 bench build: neither flash nor NVS encryption is set in `sdkconfig.defaults`; the encrypted `OAP0` store is design only (Decision 0028) | None. The nRF52840 has no counterpart of the HMAC eFuse key that protects encrypted NVS; `OAP0` is not provided here either |
| Physical readout | Plain NVS is readable over USB with the ROM download mode | Readable over SWD unless APPROTECT is set, and possibly through the UF2 bootloader's `CURRENT.UF2` (unverified, stage 2) |
| Corruption | NVS entry CRC | Entry CRC-32 and commit word; a page that is not ours is never formatted automatically |
| Replaced secrets | Stay in flash until NVS erases the page | Scrubbed at commit for the key, secret, owner and pairing namespaces; other values stay until compaction |

The security model is therefore the same as the Heltec V1 build: stored
records are protected against corruption and torn writes, not against someone
who holds the board and a cable. The companion link's authentication (LE Secure
Connections only, a six-digit PIN on the screen, 128-bit keys, an owner record
bound to a reference derived from the bond key) is the Bluetooth step's work;
its bond keys and owner record will live in this journal.

## Tests

- `tests/host/wio_l1_board_tests.cpp`: pin map equals the schematic table,
  pins unique and real, the radio-off hold drives only the SX1262 reset low.
- `tests/host/wio_l1_storage_tests.cpp`: the journal and its key/value seam
  against a fake flash that behaves like the nRF52840 NVMC (word aligned,
  bits only cleared, at most two writes per word, a SoftDevice-owned mode that
  refuses). A power cut at every single flash operation of a plain write and
  of a compacting write, an erase, a compacting erase, a compaction that wraps from page 6
  to page 0, a scrubbed write and a scrubbed erase, each followed by a cut at
  every flash operation of the repair at the next start; cuts at every step
  of the first format and of erasing its leftover page; scrubbed namespaces
  leave no old value in flash; no key or value bytes left in RAM; foreign
  pages that carry the magic bits stay untouched; a failing read is never
  taken as a missing key; 4,000 random steps with random cuts; wear spread; foreign and blank
  regions; the live limit; the shared `PersistentStorageKv` adapter across a
  restart.
- `tests/host/wio_tracker_l1_target_tests.py`: upload refused, no RadioLib or
  other library, shared sources equal the Heltec V4 default build's plus the
  key/value seam, `main.cpp` starts no Bluetooth, SPI, I2C or GNSS UART and
  never writes storage, no source uses the core's file system, the storage
  region is the 7 pages at 0xED000, the NVMC port refuses while the SoftDevice
  runs, the variant matches the board header, and `initVariant()` only holds
  the radio off.

Both run in `tools/Test-Host.ps1`.

## Porting-lessons preflight (`docs/firmware-porting-lessons.md`)

| Item | Result for this target |
|---|---|
| 1. Real target boundary | Board, MCU, memory, radio, GNSS, inputs, display, power and toolchain recorded from Seeed sources; unit SKU/revision pending owner. Every source is listed in `build_src_filter`. Unavailable: BLE, storage, display, GNSS, radio, battery (stated above). |
| 2. Reproducible bytes | Built twice from empty build directories; ELF, HEX and map compared (results in the PR). No hash-authoritative text inputs, so no new `.gitattributes` entries. |
| 3. Boot, USB, serial, reset | USB CDC carries only the boot line and heartbeat; no control protocol yet. Handshake, reset and reopen: skipped, no device work in this task. |
| 4. Concurrency | Storage has one owner (the Arduino loop task) and no callbacks. The SoftDevice is off, so the NVMC is not shared. The Bluetooth step must move flash work to the SoftDevice flash API and its completion events. |
| 5. Persistence | Own page journal (above). Power cut at every flash operation, double cuts, random cuts, wear and refusal are host-tested against a fake that refuses like the NVMC. A foreign region is never formatted. Not yet run on the board: timing and the bootloader's handling of the region are stage 2 and 5 checks. |
| 6. Composed target before hardware | Host tests plus static target tests above; target build. |
| 7. Hardware only after green | No hardware in this task. Flashing needs the owner's go-ahead and the device playbook. |
