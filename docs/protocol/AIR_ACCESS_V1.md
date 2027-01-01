# Waiting for the channel, version 1

How a board waits before it sends, and what it does when the channel is busy.
This is behaviour of the sending board only. No frame has a field for it, so
other boards cannot see how urgent a frame is, and boards with older firmware
work with it unchanged. Power, channel and region rules are not affected.

Source: `firmware/components/radio/include/opentrail/air_access.hpp`, used by the
board's radio driver (`heltec_v4_lora.cpp`) on every board, the repeater and the
gateway included.

## Waits

| Frame | Before the first check | After a busy check | Grows to |
| --- | --- | --- | --- |
| Confirmation, an answer another board waits for, pairing | none | 10 to 80 ms | 160 ms |
| "Need assistance" | 0 to 20 ms | 10 to 60 ms | 240 ms |
| Text, member list, first frame of new keys, "stopped sharing" | 20 to 100 ms | 60 to 240 ms | 960 ms |
| Location, name, people and groups nearby, test beacon | 60 to 300 ms | 120 to 480 ms | 1200 ms |

- Every wait is random and none depends on the frame's own length. The upper end
  doubles after each busy check, so two urgent senders do not keep meeting.
- A frame is given up after 3 seconds in the radio, never after a number of
  checks. A frame given up this way never left the board: a text, member list or
  location gets its attempt back and is offered again. The message's own time
  limit still ends it.
- A frame refused just before sending, for example a location after sharing was
  turned off, is not offered again.
- The waits also run in the pause between two passes of the main loop, so they
  are not rounded up to a whole pass.

## Through a repeater

- **The repeater's own copies** keep the times they had: no first wait, 60 to
  270 ms after a busy check, given up after about 0.8 s. The sender repeats an
  unanswered text after 4 seconds, so a late copy helps nobody.
- **A frame in the relay form** has the priority of the chat frame inside it.
- **A copy that never left** is no step towards the repeater. The direct attempt
  still comes first, and the relayed one 4 seconds after the direct one left.
- **Two relayed copies of one frame** are at least 2.5 seconds apart, counted
  from when the first one left. The repeater drops the same frame within 2 s.

## One waiting frame

The radio holds one frame. When "Need assistance" waits behind another frame,
that frame takes the urgent waits and goes sooner. "Need assistance" is then
handed over before everything else the group messages have waiting.

## A frame on its way in

Checking the channel ends reception. While the radio is receiving a frame whose
header it has read, the channel counts as busy without a check, so the frame is
not cut off. A header whose frame does not end within 120 ms is ignored.

## Member list

The administrator's board used to send the whole member list after every
unanswered text. It now sends it again:

- at once, when the member was heard meanwhile and still does not confirm texts;
- two seconds later, the first time a text stays unanswered under a list the
  member never confirmed a text with;
- otherwise after the second unanswered round in a row.

If that list stays unanswered too, the texts go on asking on their own times.
"Need assistance" is tried every 30 seconds while the member was heard in the
last 10 minutes.

## Tests

`air_access_tests` checks the rules and runs several boards on one simulated
channel, before and after. It is a model: it shows the direction and rough size,
not what a board does outdoors.
