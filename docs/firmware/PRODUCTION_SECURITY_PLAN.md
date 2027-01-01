# Production security plan for the Heltec V4 boards (A11)

**Plan only, 2026-12-22 (OT-0601).** Nothing in this document has been done, and nothing in it permits doing anything. No eFuse has been burned, no key has been made, and no signing key or secret is written here or anywhere in this repository. Each device step needs the owner present and the owner's go-ahead for that session, like any device session.

V1 checklist item: A11, "Production mode switched on once firmware security is done" (`Portfolio/requirements/TRAIL-V1.md`). Related decisions: D-309 (2) production boards turn on flash encryption and secure boot, while Link Test and bench boards stay open; D-366 the restore marker comes after V1, and production mode closes the restore gap for released boards.

## Where things stand

- The build guards from [PR #301](https://github.com/Limited-Underground/Trail/pull/301) exist: `OPENTRAIL_V1_PRODUCTION=ON` refuses every bench switch (connection diagnostics, confirmation evaluation, Link Test, F7, F6, F12 cut). It then also refused the Heltec V4 bench target outright, because without Link Test that target had no radio or messaging. **Step 1 (2026-12-22, OT-0609):** a production build now builds the radio, chats, groups and pairing (`OPENTRAIL_RADIO_RUNTIME`), for the Heltec V4.2 and V4.3, without the Link Test beacons; it needs a release generation of 1 or more. **No board pair (D-383, 2026-12-22, OT-0624):** a production image has no "Pair two boards": it answers that phone request as an unsupported action and never starts the retained paired link, so a board pair can never block chats there (D-232 and D-212 apply to bench builds only, which keep it for the F5, F6, F7 and F12 Part R tests). **Quiet pairing screens (D-388, OT-0627):** a production board shows no enrollment review pages (group join, direct chat by code, people nearby) and no "PAIRING..." status row; the app shows all progress. Since D-271 nobody compares or approves those pages on the board, so no check is lost. The Bluetooth "PAIR" passkey page stays. Its log levels and other release flags (table below) are not set yet. **Step 2 (2026-12-22, OT-0610):** a production image opens `nvs` and `ot_state` with NVS encryption (HMAC key in eFuse KEY5, made and burnt on the chip at the first boot); every other build refuses NVS encryption at configure time. **Step 3 (2026-12-22, OT-0611):** a production image has the signed USB update path ([LUUP1](../update/USB_UPDATE_PROTOCOL_V1.md)): the other slot, ESP-IDF's signature check against the running image's key, a trial boot that confirms or falls back, and a generation floor; host-tested and built, not yet run on a board, and the Loader side is still to do.
- The radio, direct chats, groups and pairing that testers use all run inside the Link Test build (`OPENTRAIL_LORA_LINK_TEST`), the open bench image.
- The firmware has no update path of its own. Every update today is a full serial write (esptool, or the Firmware Loader, which uses the same route). Once a board is in production mode, that route can no longer put new firmware on it (see step 5).
- The boards have no secure boot and no flash encryption. Anyone holding a board can read its storage (group keys, chat keys, contacts) over USB, or write an older copy back (I-316).

## What gets turned on

| What | What it does | How on the ESP32-S3 (ESP-IDF 6.0.2) |
|---|---|---|
| **Secure boot (v2)** | The chip only starts a bootloader and firmware signed with the owner's key. Firmware someone else built, or changed firmware, does not start. | RSA-3072 signatures (the S3 has no ECDSA secure boot). The chip stores a hash of up to 3 public keys in eFuses; a key can later be revoked. |
| **Flash encryption, release mode** | Everything in flash (firmware, `ot_state`, `nvs`) is encrypted with a key that never leaves the chip. A copy read off the flash is unreadable, and plain writes over USB no longer make a working image. | XTS-AES-256 (the S3 supports 256-bit; it uses two eFuse key blocks). The bootloader makes the key on the first production boot and encrypts the flash in place. |
| **NVS encryption** | NVS data (pairing, owner record, `ot_state`, which is an NVS partition of our own type 0x40) gets its own encryption on top. | HMAC scheme (`CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC`): a key in one more eFuse block, made on the chip; no `nvs_keys` partition. `ot_state` must be opened with `nvs_flash_secure_init_partition` (the code already does this for the `ot_auth` candidate). |
| **JTAG off** | No debugger can attach and read memory. | Release mode burns `DIS_PAD_JTAG` and `DIS_USB_JTAG`. The USB serial port itself stays, so the app's console and a future update path over USB still work. |
| **ROM download mode: secure** | The chip's built-in USB flasher can no longer read flash, read memory or burn eFuses. | `CONFIG_SECURE_ENABLE_SECURE_ROM_DL_MODE` (Espressif's recommended choice). The alternative, `SECURE_DISABLE_ROM_DL_MODE`, turns the ROM flasher off completely. |
| **Release build flags** | The production image carries no test hooks and says little on its console. | `OPENTRAIL_V1_PRODUCTION=ON` (#301 guards), bootloader log level Warning, app log level Warning or Info without key material, panic reboots instead of waiting for a debugger, `CONFIG_APP_REPRODUCIBLE_BUILD=y`, no virtual eFuses. |

**Anti-rollback of firmware (SECURE_VERSION): not turned on.** [Decision 0027](../decisions/0027-reject-esp32s3-secure-version-authorization-floor.md) rejected that eFuse field: it allows only 16 steps, and ESP-IDF's anti-rollback needs a layout without our factory slot. Without it, any older firmware signed with the same key will still start. The future update path must refuse older versions itself.

## Which steps cannot be undone

Every item below is an eFuse burn. Once burned, a board **never** goes back.

| eFuse burn | When | What it means afterwards |
|---|---|---|
| Secure boot on (`SECURE_BOOT_EN`), public key hashes in `KEY_PURPOSE` blocks | First boot of a signed production bootloader | The board only starts images signed with the owner's key. Lose every key whose hash is on the chip and the board can never be updated again. |
| Flash encryption on (`SPI_BOOT_CRYPT_CNT`), key in two key blocks | First production boot | All flash stays encrypted; release mode cannot be turned back to plain. |
| NVS HMAC key in a key block | First production boot | Data on that board can be read only on that board. |
| `DIS_PAD_JTAG`, `DIS_USB_JTAG` | First production boot (release mode) | No debugger, ever. |
| `DIS_DOWNLOAD_MANUAL_ENCRYPT` and the secure download mode bit | First production boot (release mode) | esptool can no longer read flash, burn eFuses or write encrypted data. Plain writes are still allowed, but on an encrypted board they only make a board that does not start until a valid signed image is written through an update path. |
| Key revocation (later, only if a key leaks) | Owner's choice | That key's images stop starting. |

Secure boot and flash encryption share the board's 6 eFuse key blocks. Here: 3 for secure boot hashes at most, 2 for the AES-256 key, 1 for the NVS HMAC key. Using all 3 secure boot places leaves no spare block.

## What it means for test boards, the Loader and restoring

**Test boards.** A board in production mode can no longer run the open Link Test image or any bench switch, and it cannot be put back. Per D-309 the bench boards and Link Test boards (A, B, C and the Wio Tracker) stay open. Only boards meant to be production units are switched. The dry run uses one spare board that is given up for good (see the order below).

**Firmware Loader (L9, L11).** Today the Loader installs by a serial write, the route secure download mode closes.
- First install on a new board: the Loader can still write the signed production bootloader, partition table and firmware **before** the first production boot. That first boot burns the eFuses and encrypts the flash. The Loader's L9 flow (pick board, flash, confirm) needs a new choice, "production board", with its own wording about the permanent step, and a check that refuses a board that is already in production mode.
- Updates afterwards: not through the ROM flasher. The firmware needs a signed update path, over USB serial driven by the Loader, or over Bluetooth driven by the app. It writes the new image to `ota_0`/`ota_1`, the chip encrypts it on the way in, secure boot checks the signature, and the old image is kept until the new one confirms itself. The `docs/update` records (OTU0 checkpoint) are the starting design. **Until that path exists, a production board can never take new firmware.**
- L11 (installer signing) is a separate key. It signs the Windows installer, not the board firmware.

**Restoring storage (D-366, I-316).**
- With flash encryption and secure download mode, no one can read a production board's storage over USB. So no old copy can be taken and written back, which is the gap I-316 describes.
- What stays open: someone with the board open and a flash programmer on the flash chip could copy the encrypted storage and write it back later. The copy is still encrypted with that chip's own key, so it only works on the same board. Closing that needs the restore marker, a counter that survives a rewrite, or newer hardware, all after V1 (D-366).
- The bench rule from D-366 stays for open boards. On a production board there is no bench restore at all: a lost or damaged storage means a factory reset, then pair, groups and chats again.

## Who holds which keys

| Key | Who holds it | Where it lives | Never |
|---|---|---|---|
| **Secure boot signing key** (RSA-3072 private key), 1 used and 1 or 2 spares | The owner | Made offline on the owner's PC. Kept on two encrypted USB drives (or a hardware token) in two places, protected by a passphrase. | In any repository, record, Portfolio file, build folder, CI secret, Claude or Codex session, or cloud drive. |
| Its public key hashes | Anyone may see them | On each board's eFuses; the public keys can be in the release record. | — |
| **Flash encryption key** | No person | Made by each chip on its first production boot; read-protected in eFuse. | Made on a PC or copied out (a key made on a PC would let anyone holding it decrypt every board). |
| **NVS HMAC key** | No person | Made on the chip, as above. | — |
| Windows installer signing (L11) and Android app signing (A12) | The owner | Their own places, under their own items | Mixed with the firmware key. |

Signing happens on the owner's PC, offline. The build makes an unsigned image, and the owner signs it with `espsecure` using the key from the drive, then removes the drive. A session (Claude, Codex or a person) can prepare the unsigned image and the steps but never handles the key.

## Known gaps

- **The production boot self-check is shorter (A11 step 2, OT-0610).** A V1 production image skips the in-memory reboot part of `run_companion_authorization_storage_self_check()`. It runs only the admission check (`run_ordinary_storage_self_check()`: the closed-target preflight must stop exactly at the unimplemented OAP0 protected store).
  - Reason: the full check's first gate expects NVS encryption to be off. Its source, `companion_authorization_storage.cpp`, is pinned historical evidence (OTRBC0 raw-byte checkout), so it must stay byte-identical and cannot learn the production case.
  - The skipped part is component logic, the same in every build; bench builds and the host tests still run it.
  - **The step 4 rehearsal and the step 5 dry run must check this:** the production image logs `companion boot self-check PASS` with NVS encryption on.

## Recommended order

1. **Product target.** Make a firmware target where `OPENTRAIL_V1_PRODUCTION=ON` builds: the radio, chats, groups and pairing without the Link Test switch, with the #301 guards still refusing every bench switch. Host tests and both builds. *PC only.*
2. **Storage under encryption.** Open `ot_state` and `nvs` with NVS encryption (HMAC scheme), and check that every write path works with encrypted partitions (encrypted flash writes are 16-byte aligned; NVS handles this, raw partition writes do not). Add `encrypted` to the partition flags where needed. Host tests where possible. *PC only.*
3. **Signed update path.** Build the firmware update over USB serial: the Loader sends a signed image, the board writes it to the other slot, it boots once on trial and confirms, or falls back. It must refuse an older version. Host tests first. *PC, then bench on an open board.*
4. **Rehearsal with virtual eFuses.** Build the production image with `CONFIG_EFUSE_VIRTUAL` and `CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH`. On an open bench board, the first-boot sequence runs (secure boot check, flash encryption, key blocks written) with the eFuses kept in flash instead of burned, so the board can be fully restored afterwards. ESP-IDF allows this only with flash encryption in development mode, so release mode is not rehearsed here. The JTAG-off and secure download bits are written to the virtual eFuses only and have no effect on the chip. Real flash encryption, the chip's HMAC unit and the ROM's own signature check are also first seen in step 5. With flash encryption on, also set `CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM=y` in the production settings (OT-0773): a board with many records needs the internal memory, and the PSRAM is encrypted from then on. Fix whatever breaks. The build, the guards and the bench table are in [Rehearsal with virtual eFuses](EFUSE_REHEARSAL.md). *Device session, nothing permanent.*
5. **Dry run on one spare board.** The owner makes the signing key offline. One spare Heltec V4, not A, B or C, gets the signed production image through the Loader's production choice. First boot burns the eFuses. Then check:
   - it starts;
   - `espefuse summary` is refused (secure download mode) and the security info shows the expected bits;
   - a read of flash over USB is refused;
   - an unsigned image does not start;
   - an image signed with a wrong key does not start;
   - pairing, chats and groups work against an open board;
   - the signed update path installs a newer version and refuses an older one;
   - a factory reset works.

   That board stays a production board for good. *Device session, permanent for that one board.*
6. **Release record and Loader.** Record the public key hashes, the image hashes and the exact sdkconfig in the release record. Finish the Loader's production choice and its wording (L9, L11).
7. **Switch the production units.** One board at a time, each with the owner's go-ahead.

## Decisions for the owner

| # | Decision | Recommendation |
|---|---|---|
| 1 | Which boards go into production mode for V1? | **The units given to limited-release testers, only after steps 1 to 5 pass.** Bench boards A, B, C and the Wio Tracker stay open (D-309). If V1 testers must start before then, they start on open boards, and the restore rule and storage exposure are accepted for that period. |
| 2 | ROM download mode on production boards: secure mode or fully off? | **Secure mode.** Fully off removes even the basic write the Loader needs for a first install and for recovery. Secure mode already blocks reading flash, memory and eFuses. |
| 3 | Where the flash encryption key comes from: made on each chip, or made on the PC and burned by the Loader? | **Made on each chip.** No copy exists anywhere. The cost: an encrypted image cannot be prepared on the PC, so updates must go through the board's own update path (step 3). |
| 4 | Encryption strength: AES-128 or AES-256? | **AES-256.** The S3 supports it. It uses one more key block, which still leaves room for 3 secure boot keys and the NVS key. |
| 5 | How many secure boot keys, and how they are kept? | **Burn 2 key hashes now (one in use, one spare), keep the third place free.** Each private key on two encrypted drives in two places. If the key in use leaks, revoke it and switch to the spare. |
| 6 | Which update route production boards get in V1? | **USB serial from the Loader first** (the Loader already talks to the board over USB). Bluetooth updates from the app after V1. |
| 7 | Firmware anti-rollback (SECURE_VERSION)? | **No** (Decision 0027). The update path refuses older versions in firmware instead. |
| 8 | The dry-run board | **One spare Heltec V4 bought for it, not A, B or C**, given up permanently to production mode. |

## Not covered here

- The Wio Tracker (nRF52840): its own production security. It is a different chip with different steps (secure boot through its bootloader, APPROTECT). It gets its own plan when it reaches A11.
- Phone-side release signing and store upload (A12), and website changes.
- The board-specific open items that block A11 independently: firmware security admission (F12) and the product radio path.

Sources: ESP-IDF 6.0.2 `components/bootloader/Kconfig.projbuild` (secure boot, flash encryption and download mode options), `components/soc/esp32s3/include/soc/soc_caps.h` (RSA secure boot, 3 key hashes, key revocation, XTS-AES-256), `components/nvs_sec_provider/Kconfig` (HMAC scheme), `components/efuse/Kconfig` (virtual eFuses); `firmware/targets/heltec_v4_bench/CMakeLists.txt` and `partitions.csv` on main.
