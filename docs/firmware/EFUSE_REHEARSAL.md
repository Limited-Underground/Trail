# Rehearsal with virtual eFuses (A11 step 4)

**Prepared on the PC, not yet run on a board (OT-0650, 2026-12-23).** This is step 4 of [the production security plan](PRODUCTION_SECURITY_PLAN.md). The bench needs me present and my approval for that session.

The rehearsal runs the first production boot (secure boot, flash encryption, key blocks, NVS encryption, signed updates) on an open bench board. ESP-IDF keeps the eFuses in a small flash partition instead of burning them, so the board can be put back afterwards.

## The build

`-DOPENTRAIL_V1_PRODUCTION=ON -DOPENTRAIL_EFUSE_REHEARSAL=ON -DOPENTRAIL_RELEASE_GENERATION=<n>`, with a fresh sdkconfig. It is the V1 production image plus:

| File in `firmware/targets/heltec_v4_bench` | What it adds |
|---|---|
| `sdkconfig.efuse-rehearsal.defaults` | Virtual eFuses kept in flash, secure boot v2 (RSA-3072), AES-256 flash encryption in development mode, secure download mode |
| `partitions.efuse-rehearsal.csv` | Table at 0x10000 instead of 0x8000 (see below), `efuse_em` at 0x13000 for the virtual eFuses, `nvs` at 0x15000, `factory` at 0x20000. The update slots and `ot_state` stay where they are. |
| `main/efuse_rehearsal_hmac.cpp` | The HMAC for the NVS keys, in software (see the limits below) |

## Found while building: production boards need another flash layout

With secure boot and flash encryption the bootloader is 45,056 bytes, 49,152 with its signature. Today's layout has 32,768 bytes for it, before the partition table at 0x8000. The plan's log level Warning is not enough (40,960 bytes signed). Only a bootloader without any log text fits, at exactly 32,768 bytes signed; then a failed first boot would say nothing about why. These are sizes with virtual eFuses; the real build has a little less code, and I have not built it.

The rehearsal therefore has the partition table at 0x10000, which leaves 64 KB for the bootloader. `otadata` and `nvs` follow it, and the first app slot starts at 0x20000 and is 64 KB shorter (4.9 MB, for an app of about 1.3 MB). The update slots and `ot_state` do not move, and open boards keep today's layout.

### Which layout for production boards

Two choices are open for the step 5 build. It must be right before the first production board: the bootloader and the table cannot be written over USB afterwards.

| | Table at 0x10000 | Table stays at 0x8000, bootloader without log text |
|---|---|---|
| Room for the bootloader | 65,536 bytes | 32,768 bytes |
| Bootloader with its signature | 49,152 bytes | 32,768 bytes, the whole space |
| Room left before the build stops fitting | About 19 KB | About 3.6 KB (25,024 bytes of program in 28,672) |
| What moves | `otadata`, `nvs`, the first app slot (0x20000, 64 KB shorter) | Nothing |
| What stays | Update slots, `ot_state` | Everything |
| A new production board | Full erase at the first install | The same |
| A board already in use | Full erase: groups, chats, contacts and identity are lost | The same. Its `nvs` and `ot_state` are not encrypted, and the production build reads only encrypted ones |
| If the first boot fails | The bootloader says why | No bootloader text; only the chip's own ROM lines |
| Firmware Loader | The app offset, the flash layout, the protected range and the expected `partition=0x10000` start-up line are constants for today's layout, and a release pins the digest of `partitions.csv` | Offsets still match. The Loader has no install or update path for a locked board yet, so it needs new work here too |

Log level Warning with the table moved to 0xA000 would keep `nvs` and the app in place, but leaves only 512 bytes.

I recommend the table at 0x10000. Keeping today's layout saves nobody's data, because either way a board in use needs a full erase. It would cost the only explanation of a failed first boot, on the one start that burns eFuses for good, and most of the room for a later ESP-IDF version. The price is a second layout for the Firmware Loader to know. Open boards keep today's layout.

## The guards

1. **Build.** Configure stops if the rehearsal lacks `CONFIG_EFUSE_VIRTUAL` or `CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH`. It also stops any other build that has secure boot, flash encryption or virtual eFuses, so today no build of this target can burn eFuses for secure boot or flash encryption. (An ordinary production build still burns the NVS key; never write one to a bench board.)
2. **Image.** `tools/efuse_rehearsal.py check` reads the linked bootloader and app. In ESP-IDF 6.0.2 every eFuse burn goes through one function, `efuse_hal_program`; with virtual eFuses it is not in the program at all. The check refuses an image that contains it, or that holds the address of one of the ROM's own burn functions. It then compares the `.bin` files with those programs byte for byte, so the proof covers the files that get written.
3. **Flash.** `tools/efuse_rehearsal.py flash` repeats the check on the signed pack and compares every file with its recorded SHA-256. Only then does it show the write command, and that command line starts with the same check. The tool never starts the write itself.

## Making the packs (PC only)

The test signing keys are made for the rehearsal only and stay outside the repository; the tool refuses a key or a pack inside it. Run in the ESP-IDF 6.0.2 environment:

```
python tools/efuse_rehearsal.py keygen --key <folder>/test-key.pem
python tools/efuse_rehearsal.py keygen --key <folder>/other-key.pem
python tools/efuse_rehearsal.py pack --build <build folder> --key <folder>/test-key.pem --out <folder>/gen1
```

Make the packs shortly before the bench, all from the same commit on `main`. The bench needs four: `gen1`, `gen2` and `gen3` signed with the test key, and `gen3-other` (generation 3 signed with the other key).

## The board

**Board A** (Heltec V4.2).
- Board B's USB has stopped answering several times, and a USB drop in the middle of a write would look like a rehearsal failure.
- Board C is the running gateway, and is a V4.3.

**What is lost.** The write erases the whole flash: the firmware, the Bluetooth bond and board identity, the name and region, the direct chats, the groups with their keys, and all counters. Texts already on the phone stay on the phone.

**What is saved first**, right before the write, with no restart in between:

| Region | Address, size | Holds |
|---|---|---|
| Boot area | 0x0, 0x10000 | Bootloader, partition table, `otadata`, `nvs` |
| `ot_state` | 0xF00000, 0x100000 | Pairing, groups, counters |
| App | none read | A 3 MB read fails on this board; keep the exact image file and confirm it with `verify-flash` |

**How it is put back.** Erase the whole flash, then write the boot area file at 0x0, the kept app image at 0x10000 and the `ot_state` file at 0xF00000. This restores the old bootloader and partition table as well, and removes the virtual eFuses. The flash is never really encrypted in the rehearsal, so plain writes keep working. Then confirm all three with `verify-flash` before the first start.

The saved state is only good if the board has not been used since the save. Restore it once, and do not write it back later over newer state (the restore rule for open boards).

## Bench table

Phone: the one paired with Board A. A second open board (Board B) with its phone is needed for step 12. Capture the serial log from step 6 on.

| Step | Device | Action | Info |
|---|---|---|---|
| 1 | PC | Check that Board A is free, claim it, confirm port and MAC | Stop if the MAC is not Board A's. |
| 2 | PC | `efuse_rehearsal.py check --pack` for all four packs | Pass: `CHECK OK virtual eFuses only` four times. |
| 3 | Board A | Download mode. Save the real eFuses: `espefuse summary --format json`, output to `before.json`; then `efuse_rehearsal.py efuses --file before.json` | Pass: `OPEN BOARD`. Stop otherwise. |
| 4 | Board A | Save the boot area and `ot_state`; confirm the installed app with `verify-flash` against its kept file | Pass: 65,536 and 1,048,576 bytes, and the app matches. **Stop here if anything is missing: it is the way back.** |
| 5 | Board A | `efuse_rehearsal.py flash --pack gen1`, then run the line it shows | Pass: both writes end with a verified hash. |
| 6 | Board A | Start the serial log, tap RST. Leave it alone for 3 minutes | First boot. Pass lines, in this order: `[Virtual] try loading efuses from flash`; `[Virtual] no efuses found in flash`; `Secure boot permanently enabled`; `Flash encryption completed`; `Flash encryption not really completed. Must disable virtual efuses`; then, after its own restart, `eFuse virtual mode is enabled`. **If the first line is missing, put the board in download mode and stop.** |
| 7 | Board A | Read the rest of the same log | Pass: `companion boot self-check PASS`, with no `nvs_sec_provider` error before it. This is the open step 2 check: the production image passes with NVS encryption on. Also `usb_update: generation=1 floor=0 board=heltec_v4_2 trial=0`. |
| 8 | Board A | Tap RST | Second boot. Pass: `[Virtual] Loading virtual efuse blocks from flash`, `secure boot v2 is already enabled`, `companion boot self-check PASS`, and no second encryption pass. |
| 9 | Board A | Download mode. Save the real eFuses to `after-boot.json`; `efuse_rehearsal.py efuses --file after-boot.json --same-as before.json` | Pass: `REAL EFUSES UNCHANGED`. **Any change stops the bench.** |
| 10 | Board A, phone | Start normally. Forget the old bond on the phone, pair, set a name and a region | Pass: pairing works with the passkey on the screen. |
| 11 | Board A, phone | Tap RST, reconnect | Pass: still paired, name and region kept (encrypted `nvs` reads back). |
| 12 | Boards A and B, both phones | Direct chat by code and one group, a text each way in both; then tap RST on A and send again | Pass: every text arrives once; the chat and the group are still there after the restart (encrypted `ot_state` reads back). |
| 13 | Board A | **Good update.** `efuse_rehearsal.py update --pack gen2` | Pass: ends with `LUUP1 OK END 2 REBOOT`. The board restarts with `generation=2 floor=0` and `trial=1`; after about 60 s `trial image confirmed; floor=2`. |
| 14 | Board A, phone | Look at chats, group and name | Pass: all still there. |
| 15 | Board A | **Older version.** `update --pack gen1` | Pass: refused at once with `LUUP1 ERR BEGIN not-newer`. Tap RST: still `generation=2`. |
| 16 | Board A | **Wrong key.** `update --pack gen3-other` | Pass: `LUUP1 ERR END rejected`. Tap RST: still `generation=2`. |
| 17 | Board A | **Pulled cable.** `update --pack gen3`, pull the USB cable about halfway, wait 40 s, plug it in again | Pass: the PC reports an error and the board keeps working on its battery. Tap RST: still `generation=2`, `trial=0`. |
| 18 | Board A | **Power cut during a transfer.** Repeat step 17, but tap RST instead of pulling the cable | Pass: starts with `generation=2`, `trial=0`. |
| 19 | Board A | **Restart during the trial.** `update --pack gen3` to the end; tap RST within 30 s of the restart | Pass: the first start shows `generation=3` and `trial=1`; after RST the board is back on `generation=2`. |
| 20 | Board A | `update --pack gen3` once more, leave it alone for 2 minutes | Pass: `trial image confirmed; floor=3`. |
| 21 | Board A | Factory reset with the button | Pass: the state is gone, the board starts, self-check PASS, and the update floor is still 3. |
| 22 | Board A | Download mode. Save the real eFuses to `after.json`, compare with `before.json` | Pass: `REAL EFUSES UNCHANGED`. |
| 23 | Board A | Put the board back: erase, write the three saved files, `verify-flash` each, start | Pass: all three match; the phone connects to the old state and the old chats and groups are there. Set the phone's bond up again if it was replaced in step 10. |
| 24 | PC | Release the board. Delete the packs and both test keys | The keys were for this rehearsal only. |

The step fails if its pass line is missing, even if the board seems to work. Record the firmware commit, the pack hashes from each `manifest.json`, the region and the log file names.

## What the rehearsal does not show

| Not rehearsed | Why | First seen |
|---|---|---|
| The chip's HMAC unit for NVS encryption | It reads the key from the real eFuse block, which stays empty. Without the software replacement `nvs` would never open and the self-check would fail. The replacement runs the same key making, key block, derivation and encrypted storage. | Step 5 |
| Real encryption of the flash | The real chip stays in plain mode, so the data in flash is readable, and speed and alignment effects do not show. | Step 5 |
| The ROM checking the bootloader's signature | The ROM reads the real eFuses. The bootloader's check of the app does run. | Step 5 |
| Release mode of flash encryption | ESP-IDF refuses it with virtual eFuses. | Step 5 |
| JTAG off and secure download mode taking effect | The bits are set in the virtual eFuses only. | Step 5 |

## What still blocks step 5

1. **This rehearsal has passed**, with every failure fixed and rerun.
2. **A production security build.** The guard above refuses secure boot and flash encryption without virtual eFuses. Step 5 needs its own build with release mode, real eFuses and the layout above, reviewed on its own. I have not made it.
3. **The signing keys**, made offline by me: one in use and one spare, on two encrypted drives in two places. The image must be signed so that both key hashes are burned.
4. **The Loader's production choice** (L9): first install of the signed bootloader, table and app, with a check that refuses a board already in production mode. The Loader must also speak LUUP1, because after the first boot it is the only way to put new firmware on the board; `efuse_rehearsal.py update` is a bench tool, not that route.
5. **A spare board to give up for good: a Heltec V4.3.** New orders deliver V4.3, so testers will get V4.3 boards, and its bootloader differs (it holds the radio off). A V4.2 spare would prove the wrong bootloader. It must not be A, B or C.
6. **The V4.3 itself.** The Loader admits only V4.2 today, and the V4.3 transmit setting above its cap waits for its own bench. The V4.3 rehearsal image must build and pass `check` as well.
