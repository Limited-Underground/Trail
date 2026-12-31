# MeshTrail Repeater build

Status: on a Heltec V4.3 since 2026-12-31 (OT-0763); the screens and the clock
(OT-0766) too. The design, the frames and the limits are in
[Relayed frames](../protocol/REPEATER_RELAY_ENVELOPE_V1.md). This page is about the images and the first bench.

It passes private texts, their confirmations and the chat's key renewals through one Heltec V4.3. A development build only.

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

## The screens

The logo with `REPEATER <version>` for about 3 seconds, then screen 1. The PRG button goes to the next screen.

| Screen | Shows |
| --- | --- |
| 1 | Time, battery, uptime, messages passed on. |
| 2 | Region and frequency; how long ago the last frame of any kind was heard, its signal and signal-to-noise. |
| 3 | Frames since the start: heard, passed on, refused, other traffic (not for a repeater), and how often it waited for a clear channel. |
| 4 | Version, this start's repeater number, how many devices it serves, free memory, and GPS: `SEARCHING`, `IDLE` (it has the time and rests) or `NOT FOUND`. |

```
REPEATER          1/4

TIME 3:05 PM
BAT 4.01V 80%
UP 2H 05M

MESSAGES PASSED ON
12 SINCE START
```

- **Screen saver.** 30 seconds after the last press the logo returns; after 3 minutes the display goes off. PRG then brings
  back screen 1.
- **Stopped.** A failed check, an unusable list, the wrong board or a radio error lights the display with
  `REPEATER STOPPED` and the reason. It stays; PRG doesn't change it. After a radio error the board restarts by itself.
- **Messages passed on** counts each message once, however often its sender repeated it, and only when it left. It never
  counts confirmations or key renewals. The repeater can't tell a text from a location: both are encrypted. A restart
  begins at zero, as the row says.
- **Battery.** The board's own reading, not corrected against a meter; the percentage is calculated from it. `BAT ?` means
  no valid reading.
- **Radio first.** Each pass of the loop sends at most one eighth of the picture (about 3.5 ms by calculation) and only
  what changed, and a pass that took a frame sends none. So the radio is read about every 10 to 15 ms.
  Turning the display on or off is one short command as well.

The paging, the screen saver and the step-by-step drawing are in `ui/screen_pager.hpp`, free of repeater code. Ordinary
boards don't use them yet.

## The clock

The time comes from the board's GPS module; the repeater has no other source. GPS runs from the start until two valid
readings agree, then goes off, and runs again once a day.

- No module (nothing heard for 15 seconds) or no time yet: the time row stays empty.
- Without reception after a start GPS stays on until there is some, which uses battery. A later daily reading gives up
  after 15 minutes and tries again after an hour; the clock goes on meanwhile. After 7 days without a reading it is no
  longer shown.
- Only the time and the date are read. The position is skipped, never kept, shown or logged.

## The settings file

Until the app sets a repeater up, its list comes from a local file (`repeater.settings.example` is a template):

```
region=us915
timezone=us-eastern
device=<64 hex characters>
device=<64 hex characters>
```

- 1 to 16 devices, each by its public identity key. The keys aren't secret, but they name real devices: the build refuses
  a file inside the checkout, prints only how many devices there are, and such an image is not published.
- `timezone` is optional: `us-eastern`, `us-central`, `us-mountain` or `us-pacific`, each with summer time, or `utc`,
  which is also used without the line.
- A bench board prints its own line once a chat has opened, and again every minute: `relay settings line: device=...`.
- Changing the list means building and flashing again.

## What the repeater logs

Every 5 seconds, and nothing about contents or keys:

| Line | Meaning |
| --- | --- |
| `lu_ident ... profile=repeater self_check=PASS` | The image, and its check of a fixed signed frame at start. |
| `counters heard= passed_on= sent= not_sent= expired= not_relay= refused= messages=` | `not_relay` is everything on the air that isn't for a repeater. |
| `refused <reason>=` | One line per reason that occurred. |
| `signature checks= last_ms= most_ms=` | The time of one check on this board. |
| `battery mv= percent= uptime_s=` | The last reading, at most 30 seconds old; `?` without a valid one. |
| `radio tx= ... uptime_s= heap_low= stack_low=` | The radio's own counters and the memory left. |
| `loop most_us= screen_most_us= gps_most_us= log_us= clock=` | The longest pass since the last line, its screen and GPS parts, and the time these log lines took. Each pass is followed by a sleep of up to 10 ms. |
| `GPS on`, `GPS off, ...` | When the module's power changed. |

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
| 1 | Board A, Board B | Flash the bench image and restart. | Log: `relay BENCH ONLY: chat and key renewal frames are taken from a repeater, never directly`. |
| 2 | Phone A, Phone B | Connect. Open the chat between them, or add the other person. | Adding still goes directly; the chat's keys now need the repeater. Each board logs `relay settings line: device=...`. |
| 3 | Phone A | Send a text. | Not delivered after 30 s: no repeater yet. Board B's `bench_ignored=` rises. |
| 4 | PC | Put both `device=` lines in the settings file and build the repeater image. | The build says `2 devices served`. |
| 5 | Repeater board | Flash it and restart. | Screen 1: battery and uptime. Log: `start id=... devices=2`, `radio started transmit=allowed`. `battery mv=` and the screen's battery line show a value although nothing ever connected. |
| 6 | Board A, Board B | Wait up to a minute. | Both log `relay: repeater for this chat found`. |
| 7 | Phone A | Send a text. | It arrives after about 5 s and shows Delivered. Repeater: `passed on` twice (text, confirmation). Both boards: `relay: contact reached through the repeater`. |
| 8 | Phone A, Phone B | Send five texts each way. | Each arrives in about a second, once. Ten minutes after step 7 one text takes about 5 s again. |
| 9 | Repeater board | Read `signature checks`. | Note `most_ms`, and `sign_most_ms` on both boards. |
| 10 | Repeater board | Unplug it. Send a text. | Not delivered. After at most 200 s: `relay: repeater for this chat gone`. |
| 11 | Repeater board | Plug it in, wait up to a minute, send a text. | A new `id=`. Delivered without touching anything. |
| 12 | Board A, Board B | Flash the board image with relay, without the bench switch. Send texts both ways. | Delivered at once. `relay ... sent=` stays 0: direct comes first. |

Passed when steps 7, 8, 11 and 12 deliver every text exactly once, steps 3 and 10 deliver none, and the repeater's
`sent` never exceeds `passed_on`.

## Second bench: key renewals

The same devices, all running images with OT-0768, the boards with the bench switch. `keys_sent` and `keys_taken` are in
each board's `relay` log line.

| Step | Device | Action | Info |
| --- | --- | --- | --- |
| 1 | Phone A, Phone B | Send a text each way through the repeater. | Delivered. |
| 2 | Board A | Restart it. Wait up to two minutes and touch nothing. | First `relay: repeater for this chat found`, up to a minute later new keys. `keys_sent` and `keys_taken` rise on both boards. |
| 3 | Phone A, Phone B | Send a text each way. | Each arrives in about a second, once. |
| 4 | Board B | Restart it and repeat step 3. | As before. |
| 5 | Board A, Board B | Restart both and repeat step 3. | As before. |
| 6 | Repeater board | Unplug it, restart board A, wait two minutes, send a text. | Not delivered: no keys without the repeater. |
| 7 | Repeater board | Plug it in, wait up to three minutes. | New keys, and the waiting text arrives once. |
| 8 | Repeater board | Read `refused`. | `bad signature` and `too often` stay 0 or nearly so. |
| 9 | Board A, Board B | Flash the board image without the bench switch, restart board A and send texts, first with the repeater, then without it. | New keys and texts as quickly as before. |

Passed when steps 3, 4, 5, 7 and 9 deliver every text exactly once and step 6 delivers none.

## Tests

`repeater_screens_tests` (screens, paging, screen saver, drawing steps, clock, GPS sentences; with a folder as argument it
draws every screen as a picture), `relay_tests` (the rules, the loop between radio and rules, the self-check), `direct_protected_text_tests repeater` (two
whole chat radios and a repeater: switch off, no repeater, both in reach, out of reach, back in reach, bench switch; key renewals with restarts, lost, forged and repeated frames and an older contact),
`repeater_settings_tests.py`, `part_version_tests.py` and `heltec_v4_bench_target_tests.py`.
