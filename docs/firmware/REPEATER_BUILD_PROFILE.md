# MeshTrail Repeater build

Status: built 2026-12-31 (OT-0763), not yet on a board. The design, the frames and the limits are in
[Relayed frames](../protocol/REPEATER_RELAY_ENVELOPE_V1.md). This page is about the images and the first bench.

Step 1 passes private texts and their confirmations through one Heltec V4.3. A development build only.

## The images

| Image | Switches | What it does |
| --- | --- | --- |
| Repeater | `OPENTRAIL_REPEATER=ON`, `OPENTRAIL_BOARD=heltec_v4_3`, `OPENTRAIL_REPEATER_SETTINGS=<file>` | Its own program: radio, screen, the list and the rules. No Bluetooth, pairing, chat, group or message-key code. It writes nothing to flash. |
| Board with relay | Link Test or gateway build with `OPENTRAIL_RELAY=ON` | An ordinary board whose private chats may use a repeater. Without one nearby it sends what it always sent. |
| Bench board | The Link Test image above with `OPENTRAIL_BENCH_RELAY_ONLY=ON` | Also takes no chat frame from the other board's own radio, only the repeater's copy. Two boards on one desk then prove the repeater. |

All three switches are off by default. V1 production refuses the last two, and the repeater build refuses V1 production,
Link Test, the gateway and every other profile. The bench switch needs Link Test, checked by the build and again in the
source. Same channel, power and limits as every V4.3 image.

The repeater has its own number in [`versions.json`](../../versions.json). Its `lu_ident` line ends in
`profile=repeater`.

## The screen

The logo with `REPEATER <version>` for about 3 seconds, then this page, renewed every 30 seconds with the battery reading.
No phone or computer has to be connected for it:

```
MESHTRAIL REPEATER
1.0.0-dev-c28870e2

BAT 4.01V 79%

UP 2H 05M
```

It stays on, as on every board today, so there is nothing to wake; it uses some of the battery. The voltage is the
board's own reading, not corrected against a meter, and the percentage is calculated from it. `BAT ?` means no valid
reading. If the program stops with an error, the logo stays.

## The settings file

Until the app sets a repeater up, its list comes from a local file (`repeater.settings.example` is a template):

```
region=us915
device=<64 hex characters>
device=<64 hex characters>
```

- 1 to 16 devices, each by its public identity key. The keys aren't secret, but they name real devices: the build refuses
  a file inside the checkout, prints only how many devices there are, and such an image is not published.
- A bench board prints its own line once a chat has opened, and again every minute: `relay settings line: device=...`.
- Changing the list means building and flashing again.

## What the repeater logs

Every 5 seconds, and nothing about contents or keys:

| Line | Meaning |
| --- | --- |
| `lu_ident ... profile=repeater self_check=PASS` | The image, and its check of a fixed signed frame at start. |
| `counters heard= passed_on= sent= not_sent= expired= not_relay= refused=` | `not_relay` is everything on the air that isn't for a repeater. |
| `refused <reason>=` | One line per reason that occurred. |
| `signature checks= last_ms= most_ms=` | The time of one check on this board. |
| `battery mv= percent= uptime_s=` | The last reading, at most 30 seconds old; `?` without a valid one. |
| `radio tx= ... uptime_s= heap_low= stack_low=` | The radio's own counters and the memory left. |

A failed self-check, an unusable list or the wrong board leaves the radio off. A radio fault restarts the board after
10 seconds.

A bench image of a board also logs `lora_link lost` with its counters. `chip_received` above `rx` + `rx_err` + `dropped`
means frames overwritten in the radio chip; `restarts_busy` counts receptions restarted while someone was sending, so a
frame was probably cut off.

## First bench

Devices: boards A and B with the bench image, each with its phone, and the V4.3 for the repeater. Have the images they
run now ready to put back. All on one desk.

| Step | Device | Action | Info |
| --- | --- | --- | --- |
| 1 | Board A, Board B | Flash the bench image and restart. | Log: `relay BENCH ONLY: chat frames are taken from a repeater, never directly`. |
| 2 | Phone A, Phone B | Connect. Open the chat between them, or add the other person. | Adding and new keys still go directly. Each board logs `relay settings line: device=...`. |
| 3 | Phone A | Send a text. | Not delivered after 30 s: no repeater yet. Board B's `bench_ignored=` rises. |
| 4 | PC | Put both `device=` lines in the settings file and build the repeater image. | The build says `2 devices served`. |
| 5 | Repeater board | Flash it and restart. | Screen: `MESHTRAIL REPEATER`, the version, battery and uptime. Log: `start id=... devices=2`, `radio started transmit=allowed`. `battery mv=` and the screen's battery line show a value although nothing ever connected. |
| 6 | Board A, Board B | Wait up to a minute. | Both log `relay: repeater for this chat found`. |
| 7 | Phone A | Send a text. | It arrives after about 5 s and shows Delivered. Repeater: `passed on` twice (text, confirmation). Both boards: `relay: contact reached through the repeater`. |
| 8 | Phone A, Phone B | Send five texts each way. | Each arrives in about a second, once. Ten minutes after step 7 one text takes about 5 s again. |
| 9 | Repeater board | Read `signature checks`. | Note `most_ms`, and `sign_most_ms` on both boards. |
| 10 | Repeater board | Unplug it. Send a text. | Not delivered. After at most 200 s: `relay: repeater for this chat gone`. |
| 11 | Repeater board | Plug it in, wait up to a minute, send a text. | A new `id=`. Delivered without touching anything. |
| 12 | Board A, Board B | Flash the board image with relay, without the bench switch. Send texts both ways. | Delivered at once. `relay ... sent=` stays 0: direct comes first. |

Passed when steps 7, 8, 11 and 12 deliver every text exactly once, steps 3 and 10 deliver none, and the repeater's
`sent` never exceeds `passed_on`.

Don't restart A or B between steps 3 and 11 with the boards apart: their new keys go directly until step 2 of the plan.

## Tests

`relay_tests` (the rules, the loop between radio and rules, the self-check), `direct_protected_text_tests repeater` (two
whole chat radios and a repeater: switch off, no repeater, both in reach, out of reach, back in reach, bench switch),
`repeater_settings_tests.py`, `part_version_tests.py` and `heltec_v4_bench_target_tests.py`.
