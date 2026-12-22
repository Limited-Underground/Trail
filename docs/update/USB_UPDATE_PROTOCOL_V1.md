# Signed USB update, protocol LUUP1 (A11 step 3)

Status: host-tested and built (OT-0611, 2026-12-22). Not yet run on a board; the Firmware Loader side is not built yet. Part of [the production security plan](../firmware/PRODUCTION_SECURITY_PLAN.md), step 3 (owner D-372).

## What it is for

A board in production mode cannot take new firmware through the ROM flasher. This path lets the Firmware Loader install a newer signed image over the same USB serial port, with no esptool step:
- the board writes the image to the other OTA slot;
- ESP-IDF checks its signature;
- the board boots it once on trial;
- the new image either confirms itself or the board falls back to the old one.

Code: `firmware/components/update/include/opentrail/usb_update.hpp` (session, ESP-free, host-tested in `tests/host/usb_update_tests.cpp`), and `firmware/targets/heltec_v4_bench/main/usb_update_runtime.cpp` (the board side).

## Which images have it

- Every V1 production build (`OPENTRAIL_V1_PRODUCTION=ON`).
- A standard development build with `-DOPENTRAIL_USB_UPDATE=ON` and a release generation of 1 or more, for the bench.
- Never Link Test or the confirmation evaluation.

These images:
- have ESP-IDF's app rollback;
- have its signed-app check on update (`CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`, RSA-3072, secure boot v2 format);
- build **unsigned**. Every image must be signed with `espsecure sign-data --version 2` before it is written or sent. That includes the first image written to the board, because an update is accepted only if it is signed with a key of the running image.

## The image's generation descriptor

Each such image carries a 16-byte record right after the 256-byte ESP-IDF app description, at image offset 288:

| Bytes | Value |
|---|---|
| 0-3 | `LUGN` |
| 4 | format, 1 |
| 5 | board: 2 = Heltec V4.2, 3 = Heltec V4.3 |
| 6-7 | 0 |
| 8-11 | release generation, little-endian, 1 or more |
| 12-15 | 0 |

At boot the board reads its own descriptor back from flash and compares it with what it was built with. If they differ, the update path stays off that boot.

## Lines

The Loader writes text lines ending in `\n` to the board's USB console. Lines that do not start with `LUUP1 ` are ignored, and log lines from the board come back in between. The board answers each command with one line, `LUUP1 OK <verb> <value>` or `LUUP1 ERR <verb> <reason>`. One session at a time; lines are at most 320 bytes.

| Command | Meaning | Answer |
|---|---|---|
| `LUUP1 BEGIN <size> <sha256> <generation>` | Start: total image size in bytes (decimal), SHA-256 of the whole signed image (64 lower-case hex), its release generation (decimal). | `OK BEGIN <generation>` |
| `LUUP1 DATA <offset> <base64> <crc32>` | The next bytes: offset of the first byte (it must be the next one), 1 to 192 bytes in standard padded base64, CRC-32 (IEEE) of those bytes as 8 lower-case hex. | `OK DATA <bytes received>`; on `ERR DATA checksum` send the same line again |
| `LUUP1 END` | All bytes sent. | `OK END <generation> REBOOT`, then the board restarts into the new image |
| `LUUP1 ABORT` | Abandon the session. | `OK ABORT 0` |
| `LUUP1 STATUS` | Bytes received so far. | `OK STATUS <bytes>` |

Reasons in `ERR`:
- `malformed`, `busy`, `no-session`;
- `size`: larger than the other slot, or too small;
- `not-newer`: generation not above the running image and the board's floor;
- `out-of-order`, `checksum`, `overrun`;
- `wrong-board`, `descriptor`: the image's descriptor does not match the board or BEGIN;
- `incomplete`;
- `slot`: the slot could not be opened, written or activated;
- `rejected`: ESP-IDF refused the image, its format or its signature;
- `hash`: the slot's SHA-256 differs from BEGIN;
- `timed-out`: 30 s without a command.

Any error other than `checksum` ends the session: start again with BEGIN.

## After END

The new image boots in ESP-IDF's pending-verify state. It confirms itself once all of these hold:
- the boot self-check passed;
- the Bluetooth (and radio) runtime started;
- it has run for 60 s.

It then raises the board's floor (default NVS, namespace `ot_update`) to its own generation, so no older image is accepted from then on. A failed self-check marks it invalid and the board restarts into the previous image. So does any restart before confirmation, done by the bootloader. A factory reset does not lower the floor.

## Not covered here

- Hardware secure boot and flash encryption (steps 4 and 5): with them, the trusted keys come from eFuse instead of the running image.
- The Loader's side (L9, L11).
- A Bluetooth update route (after V1).
