# Compatibility between app and firmware releases

Owner decisions: D-352 (policy), D-353 (V1 ships the check), D-354 (a major release may need both updated). The code is in `firmware/components/companion/include/opentrail/companion_compatibility.hpp` on the firmware side, and in the app's protocol module on the phone side. `tests/host/compatibility_registry_tests.py` checks that this page and the firmware code agree.

## The rule

- **Steps.** Each side has a protocol step: 1 for V1. A step goes up by 1 with each release that breaks something.
- **The window.** Each side also says the oldest partner step it still serves. Normally that is its own step minus 1, so each side works with the other's current and previous release. A major release (D-354) raises it to cut off older partners; it is an owner decision and is announced as "update both".
- **Out of window.**
  - If the app's step is below the board's oldest app step, the app shows "Update the MeshTrail app".
  - If the board's step is below the app's oldest device step, the app shows "Update your device".
  - In either case the app keeps already received messages readable.
- **Additive within a step.** These do not change the step:
  - new frame kinds and operations;
  - longer payloads (the receiver ignores bytes past the fields it knows);
  - new feature bits.

  Never move or resize a field, and never reuse a frame kind, an operation number or a feature bit.
- **Breaking changes ship app-first.** The app first supports both the old and the new form; the board raises its step afterwards.
- **Features.** A feature is used only when both sides advertise its bit. The app hides a feature the board lacks and says "Update your device to use this". Unknown bits are ignored.
- **Unknown means ignore.** A frame kind, family or version a side does not know is ignored, never parsed and never answered. It does not crash anything. On the radio, it is counted so the board can tell the phone that a newer partner is near.

## Phone and board

**At connect, before pairing,** the app reads the Authorization Protocol Info (`OTB0`, major 1):

| Bytes | Field |
|---|---|
| 0–3 | magic `OTB0` |
| 4 | major: 1. A reader refuses any other major. |
| 5 | minor: informational only |
| 6–17 | role, capabilities, fragment limits, provisional nonce (as before V1) |
| 18–19 | reserved, zero |
| 20–21 | `device_step` (u16 LE) |
| 22–23 | `oldest_app_step` (u16 LE) |
| 24–31 | `device_features` (u64 LE) |

The value is at least 32 bytes long. A reader ignores anything past what it knows.

**Each session after authorization,** the app first sends the compatibility frame: configuration kind `0x0d`, answered with kind `0x91`.
- **Header:** both payloads start with `'OTCV'`, version 1, then three bytes that a reader ignores.
- **Request:** `app_step` u16, `oldest_device_step` u16, `app_features` u64.
- **Response:** `status` u8 (0 ok, 1 app_update_needed, 2 device_update_needed), `device_step` u16, `oldest_app_step` u16, `device_features` u64.

When the app's step is below the board's oldest app step, the board answers group (`0x0b`), chat (`0x0c`), location (`0x0a`) and public profile (`8`) commands with a `0x91` app_update_needed answer. Status, name, time, region, device parameters and factory reset keep working, so the person can see what is wrong and reset. The app can also still collect the texts the board holds for it: group `read_group_messages` (operation 11), the chat `received` poll and the chat `collected` receipt (I-441). The answer applies to the link it was given on; a new link starts unknown again. The Protocol Info advertises the same oldest app step the gate uses. **Pre-V1 transition only:** the board serves an app that has not sent the frame (a pre-V1 build) as before; the V1 app always sends it and makes the authoritative check itself, and an app meeting a pre-V1 board (which refuses `0x0d` with ATT error 0x08) treats it as "step unknown". Both allowances go before the V1 release. V1 values are step 1 and oldest partner step 1 on both sides.

## Feature registry

The firmware advertises a bit only when its build serves that feature. The radio runtime is in Link Test, V1 production and gateway builds. A build without it advertises only bits 8, 9 and 10.

| Bit | Feature |
|---|---|
| 0 | group messages |
| 1 | group locations |
| 2 | QR group invite and join |
| 3 | member Leave (D-337) |
| 4 | end group and forget group |
| 5 | direct messages and pairing |
| 6 | timed location sharing |
| 7 | public profile and name |
| 8 | region configuration |
| 9 | factory reset |
| 10 | board GNSS position |
| 11 | people nearby |
| 12 | start a chat again from Contacts (D-295, D-306) |
| 13 | contacts-only setting and the blocked list |
| 14 | request someone's location in a chat (D-324) |
| 15 | an ended group's end progress: Group Delivery with number 0 (I-158) |
| 16 | Group Coming: group operation 18, the texts each member still has coming (D-377 part 3) |
| 17 | Group Admin: group operation 19, whether this board is a group's administrator (I-501) |
| 18 | groups nearby (OT-0658), group operations 20 to 28; no normal build has it |
| 19 | location after End chat: chat operations 30 and 31 and the chat state "ended" (I-538) |
| 20 | chat by code: the boards prove the code; chat statuses 9 to 11 (I-539) |
| 21 | private texts with a group's server (OT-0715), group operations 29 to 33; no normal build has it |
| 22 | an urgent chat text goes first: chat operation 32 (I-563) |

Bits 23–63 are free. A new feature takes the next free bit, in this table, in the same pull request as its code.

Bit 18 is kept for groups nearby. Only a development build with `OPENTRAIL_GROUPS_NEARBY` advertises it; a normal build leaves it out until the feature is in it. The app advertises it from OT-0743 on, and hides the feature with a board that does not.

Bit 21 is kept for private texts with a server in the same way (`OPENTRAIL_SERVER_DIRECT`). A gateway build never advertises it: there the texts belong to the server. The board also looks at the app's bit: with an app that does not advertise it, the server is told that this member's app cannot show private texts.

For bit 19 the board also looks at the app's bits: an app that does not advertise it never sees the state "ended" (it reads such a chat as an open one), see [End chat while someone shares location](../security/DIRECT_CONVERSATIONS_V1.md#end-chat-while-someone-shares-location-i-538).

**A command the board does not understand.** A board refuses at the GATT write any command it cannot decode, so the app must only send what the board's feature bits say it has. From OT-0632 the refusal tells two cases apart:
- ATT error **0x06** (request not supported) is for a well-formed command of the current session (right envelope, version and session nonce) whose kind or operation the board does not have, such as a newer group operation. The app should treat it as "this board lacks that feature" and keep the link.
- ATT error **0x11** (insufficient resources) means "busy": the command before this one is not finished, or the board had no room for its reply (from OT-0667 for an unfinished command). Nothing was done with the write. The app keeps the link, waits, and may send the same command again.
- ATT error **0x08** stays for everything else.

Boards from before OT-0667 answer 0x08 when busy, too. For a command they do not have, boards from before OT-0632 answer 0x08 as well, so for them the feature bits are the only guide.

## Board and board, over the radio

Every family of frames one board sends another carries its own version: there is no outer header that versions all of them.
- **Today:** each decoder accepts only the exact version it knows, and ignores everything else.
- **The rule for each family:** additive within its version. A newer version is a new value that older boards ignore and count.
- **When boards first meet,** they exchange their steps and feature bits: in the QR join admissions, in F5 pairing and in introduced pairs. Between two boards a feature is used only when both advertise its bit, kept per pair.
- **When one board is outside the other's window,** the exchange ends with a reason, and the phone says which device needs updating.

| Family | Magic | Version field | V1 version |
|---|---|---|---|
| Link-test beacon | `OTLT` | byte 4 | 1 |
| People nearby | `O D` | byte 2 | 1 |
| F5 board pairing | `O P` | high nibble of byte 2 | 1 (pairing), 2 and 3 (completions), 4 (chat by code with the code proof, I-539) |
| QR join | `OTGJ` | byte 4 | 1 |
| QR join Noise | `OTGN` | byte 4 | 1 |
| Introduced pairs | `OTGP` | byte 4 | 1 |
| F5 rekey and direct conversation start | `OTF5` | byte 4 | 2 |
| Pair packet (Packet-v1: group, direct, F5 status) | `O T`, binary byte 2, header 44 at byte 5 | byte 2 | 1 |
| [Repeater relay](REPEATER_RELAY_ENVELOPE_V1.md) (after V1) | `O R` | byte 2 | 1 |

`firmware/components/protocol/include/opentrail/air_frame_version.hpp` names them. A frame of a known family with a higher version is from a newer partner. It is ignored, counted, and never parsed or answered.

Inner payloads travel inside an authenticated pair packet and are checked after decryption:
- group plaintext: the kind byte selects the family; text (group frame byte 0) and position (`OTLP` byte 4) carry their own version; roster pieces carry the signed roster's format version; the Leave's signature domain names its version. A changed layout takes a new kind number;
- direct text `OTXT` and receipt `OTCR`: byte 4.

**When boards first meet** they exchange steps and features inside a signed frame:
- QR join: each admission frame (`Admission v3`) carries its board's step, oldest partner step and features. A board outside the other's window ends the join; the phone's join progress says `update_this_device` (9) or `update_other_device` (10). The other board's values are kept in RAM for that join.
  - A board's own step is never 0 and its oldest step is never above its step; a build that breaks this signs no admission, and an admission that breaks it is refused without a reason.
  - A board still on pre-V1 firmware (a 137-byte `Admission v2` frame) is not understood: its admission is ignored and the join ends at the deadline as `failed`, not as `update_other_device`.
  - A person cancelling during the 15 s in which a board keeps offering its admission is still reported with the update reason.
  - No behaviour depends on the other board's claimed step apart from this window check.
- F5 board pairing and introduced pairs (`OTGP`) carry no step exchange in V1 (owner's coordinator, 2026-12-21). Two binding rules keep D-352 (current plus previous release) true without it:
  1. A later release keeps speaking F5 pairing v1 and `OTGP` v1 to a board that only has v1, so a V1 board is never refused pairing or an introduced pair by a newer one. New versions of either are additive and app-first, with new frame kinds. Version 4 replaces version 3 for chats by code before the V1 release, so every V1 board has it: a board that would also accept version 3 there could be talked out of the code proof.
  2. A release that raises the oldest board step must first add the step exchange to F5 pairing and `OTGP`, together with persisting each partner's step and features in the pair records.
