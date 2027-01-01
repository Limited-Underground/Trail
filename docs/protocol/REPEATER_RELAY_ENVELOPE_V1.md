# MeshTrail Repeater: relayed frames

Status: design, shared code and [development images](../firmware/REPEATER_BUILD_PROFILE.md), 2026-12-31; nothing was on
the air yet. Off in every normal build. This page replaces the candidate of 2026-12-01, which was never on the air, so the version byte stays 1. Part of issue #281.

A MeshTrail Repeater passes on what two devices send each other when they can't hear each other. It holds public keys
only, reads nothing, stores nothing and needs no phone. This page is the first step: private texts and their
confirmations through one repeater. Without a repeater nearby, boards send exactly what they send today.

## What changed since the candidate, and why

| Candidate | Now | Why |
| --- | --- | --- |
| The repeater holds a group's signed roster and one epoch | A list of allowed devices: their public identity keys | Keys are per pair of devices, private chats have no roster, and the epoch changes after a restart and about every 6 hours. A repeater that must know it would refuse good frames after every renewal. |
| The signature names the group | It names the repeater and the purpose | A private chat has no group. The purpose keeps the signature from being used elsewhere; the repeater ID stops a second repeater from passing the same frame on, and ends the life of captured frames when the repeater restarts. |
| The replay key is alias, epoch and message ID with a highest number seen | Exact frames are remembered | A private chat and a group pair between the same two people count separately, so one highest number would refuse good frames. |
| One kind of envelope | A kind byte: message, key renewal, announcement | A renewal frame of 236 bytes plus a second signature would be 308 bytes, more than the radio's 255. |

The decision that the sender signs what is relayed (D-277) stands.

## Frames

All integers are big endian. Every frame starts with the same 8 bytes:

```
'O' 'R' | version 1 | kind | repeater ID (4)
```

| Kind | After the 8 bytes | Largest |
| --- | --- | ---: |
| 1 message | the exact Packet-v1 frame, then the sender's signature (64) | 163 + 72 = 235 |
| 2 key renewal | sender (4), recipient (4), the exact `OTF5` frame | 236 + 16 = 252 |
| 3 announcement | number (4), count (1), a 4-byte tag per allowed device (16 at most) | 77 |

**The repeater's copy.** In kinds 1 and 2 the repeater sets the top bit of the kind byte (0x81, 0x82) in the copy it sends.
Nothing else changes. So no repeater passes a frame on twice, and a board can tell the repeater's copy from the sender's
own, which is how it knows whether it still hears the contact directly. The bit is not signed: it only steers.

A confirmation is 68 bytes, 140 relayed. The boards never send a Packet-v1 frame above 163 bytes
(`DirectTextSession`, `GroupPairChannel`), and a larger one is refused rather than wrapped. `relay_envelope.hpp` checks
the largest sizes when it is compiled, and `relay_tests` builds them.

**Message signature:** the sender's Ed25519 identity key over
`"MeshTrail relay message v1" NUL | every frame byte before the signature`, with that bit clear. The board's identity signs it only as
exactly this input: the purpose text, a well-formed header and one whole Packet-v1 frame.

**Key renewal:** an `OTF5` frame already ends in its sender's signature over its own first bytes. The repeater checks
that one. The two 4-byte names (the start of each device's key) only choose which allowed key to check with; changing
them makes the check fail or the frame go to a device that ignores it. The repeater ID is not signed here, so a second
repeater could be made to pass a captured renewal on once more. The two devices refuse old renewals themselves.

**Older firmware** does not know `O R`. It ignores the frame, never answers it, and does not call it newer: see
[COMPATIBILITY.md](COMPATIBILITY.md). A later version or kind is ignored the same way by the firmware that has this page.

## What the repeater does

It decides from the frame and its list of allowed keys. It needs no group, no epoch and no message key. The checks run
cheapest first, and only a frame that passes all of them is sent, once, with only the bit above added:

1. an `O R` frame of version 1 and a known kind, with an exact shape, not passed on already;
2. names this repeater;
3. the sender and the recipient are both allowed devices;
4. not the same frame within 2 s (an echo), and not passed on 4 times already;
5. room in the sender's share, in the total and in the queue;
6. the sender's signature over the exact bytes.

A refused frame never causes a transmission, and each refusal is counted with its reason.

| Limit | Value | Reason |
| --- | --- | --- |
| Echo window | 2 s | Shorter than the 4 s between a chat's attempts, so a real second attempt goes. |
| Passes per frame | 4; key renewal 8 | A sender uses at most 3 relayed attempts of a text. A renewal frame goes again until its answer comes, for up to a minute. |
| Per sender | 10 at once, then one per 2 s | A text and its confirmation are one frame each. |
| All together | 20 at once, then one per second | At 92 ms a frame, at most about 9 % of the air. |
| Signature checks | 20 at once, then 5 per second | Forged frames can't take the processor. Only a valid signature spends a sender's share. |
| Waiting to be sent | 4 frames, 1.5 s | After that the sender's next attempt is the better copy. |
| Frames remembered | 512 | At the highest rate, the last 8.5 minutes. |

The repeater ID is random and new at every start. The list survives a restart; the memory of passed frames does not, and
does not need to: a frame captured earlier names an ID that no longer exists. There is nothing to write to flash.

**Memory:** about 14 KB of RAM on the repeater and under 2 KB on a board. The repeater's code writes nothing to storage.

## How a board knows a repeater is there for it

The repeater announces itself three times in the first 15 seconds, then once a minute. The announcement carries one tag
per allowed device: the first 4 bytes of `SHA-256("MeshTrail relay served v1" NUL | repeater ID | number | public key)`.
A board looks for its own tag and its contact's. Both must be there. Without that, everything goes directly. Three missed
announcements and a little (200 s) end it. An announcement with a number already heard is ignored.

The announcement is a hint and is not signed. Someone who knows both public keys, or repeats a recorded announcement of
an earlier start, can make a board address a repeater that is not there until the real one is heard again, at most about
a minute later. That can cost relayed attempts, as jamming can. It can't make a text count as delivered, reveal one or
send it to anyone else. A signed announcement can be added as a new kind once the app sets repeaters up and boards know
the repeater's key.

## When a board uses the relayed form

**A text** has 3 attempts, 4 s apart, within 30 s (`DirectTextSession`). That is the policy for private chats; the 5 s,
4 attempts and 40 s belong to the pair channels of groups. Neither changes.

| Situation | Attempt 1 | Attempt 2 | Attempt 3 |
| --- | --- | --- | --- |
| No repeater for both devices | direct | direct | direct |
| Repeater there, contact not known to read this form | direct | relayed | direct |
| Repeater there, contact known to read it | direct | relayed | relayed |
| Contact reached only through the repeater | relayed | relayed | relayed |

- The relayed attempt comes 4 s after the direct one. That is the existing interval, and close to the 5 s planned.
- A contact is known to read the form once a relayed frame from it was accepted. A contact with older firmware still gets
  two of the three attempts in a form it reads.
- The repeater's copy accepted from a contact means "reached through the repeater" for 10 minutes on that side. More of
  them do not extend it: after 10 minutes one text goes directly first again. A frame heard from the contact's own radio,
  in either form, ends it at once. A frame that arrived twice proves nothing either way.
- Each copy carries the same Packet-v1 bytes. The recipient's existing replay check takes the first and drops the rest.

**A confirmation** goes back in the form its text came in. When the recipient heard the relayed form from the
sender itself, it waits 400 ms first, so that the repeater's copy of the text is over, and it ignores that copy: one text,
one confirmation. If the confirmation is lost, the sender's
next attempt asks for it again, as today. "Delivered" still means only that the other person's device confirmed it; the
repeater confirms nothing.

**Key renewals** (the seven `OTF5` frames) go through the repeater too, so a chat goes on after either board restarts,
after about 6 hours, or when a board turns to another chat (a board keeps one chat's keys at a time).

| Situation | Copies of one renewal frame |
| --- | --- |
| No repeater for both devices | All direct, at the same times as without this page |
| Repeater there | Direct and relayed in turn, the first one direct |
| Contact reached only through the repeater | Relayed at once; after three relayed copies one direct |

- Relayed copies of one frame are at least 2.5 s apart, because the repeater drops the same frame within 2 s.
- An answer to a relayed frame heard from its sender itself waits the same 400 ms, and the repeater's copy of it is
  dropped.
- A renewal frame that the board accepted for the first time shows which way the contact is reached, like a text. So the
  first text after a restart need not try directly first.
- The board checks a relayed renewal exactly as a direct one. The names and the bit around it decide nothing else.
- A board that restarted knows no repeater until its next announcement, up to a minute later. Until then it asks directly.
- A contact with step 1 firmware ignores relayed renewals. It gets about half the copies directly while a repeater is there.

**The chat's other frames** (name, collected receipt, position) are protected frames like a text and follow the same
table. A position has one attempt, so it is relayed only while the contact is reached through the repeater.

**Always direct:** adding a person, people nearby and joining a group. Groups stay direct until step 2.

A repeater never passes on a people nearby search, but a board now also ignores its own search when it hears it back
(I-557), so nothing on the air can make it answer itself.

## What an outsider sees and can do

| Someone nearby can | Result |
| --- | --- |
| Listen | Sees what direct frames already show (which two devices, when, how long) plus that a repeater is used. No text. The signature proves who sent the frame to anyone who knows the key. |
| Match announcement tags | Only for a public key they already have: whether that device is allowed at this repeater. |
| Repeat a captured frame | The repeater passes one frame on at most 4 times while it remembers it. After 512 newer frames it can be passed on again, always within the sender's and the total share, until the repeater restarts. The recipient drops it. |
| Use up a sender's share that way | Possible with enough captured frames of that sender. It slows that sender's relayed texts; direct ones are untouched. |
| Set or clear the repeater's bit, or pass a direct frame on in the relayed form | The recipient still accepts only what decrypts, once. It may use the relayed form for a while. |
| Send forged frames | Refused; they can use up the 5 signature checks a second and so delay relaying. Jamming the channel does the same more simply. |

## Airtime

SF7, coding rate 4/5, from the datasheet formula, not measured:

| Frame | Bytes | 500 kHz (Heltec V4) | 125 kHz |
| --- | ---: | ---: | ---: |
| Text, direct / relayed | 163 / 235 | 66.624 / 92.224 ms | 266.496 / 368.896 ms |
| Confirmation, direct / relayed | 68 / 140 | 30.784 / 57.664 ms | 123.136 / 230.656 ms |
| Renewal offer, direct / relayed | 236 / 252 | 92.224 / 98.624 ms | 368.896 / 394.496 ms |
| Announcement, 2 / 16 devices | 21 / 77 | 14.144 / 34.624 ms | 56.576 / 138.496 ms |

All stay below 400 ms. `tools/repeater_power_session.py relay-budget` has 72-hour battery cases.

## Code and tests

| File | What |
| --- | --- |
| `firmware/components/delivery/include/opentrail/relay_envelope.hpp` | The frames: read, build, sign input, check. |
| `firmware/components/delivery/include/opentrail/repeater_relay.hpp` | The repeater: list, limits, queue, announcements, counters. |
| `firmware/components/delivery/include/opentrail/repeater_loop.hpp` | One pass between the repeater's radio and its rules. |
| `firmware/components/delivery/include/opentrail/relay_route.hpp` | A board's side: presence, which form, confirmations. |
| `firmware/components/companion/src/direct_conversation_radio.cpp` | The chat radio: signs, sends and takes the relayed form. |
| `tests/host/relay_tests.cpp` | Real Ed25519 and the real Packet-v1 codec: every changed byte and every other length refused, one purpose per signature, copies, retries, replays, floods, announcements, both sides' choices. |
| `tests/host/direct_protected_text_tests.cpp` (`repeater`) | Two whole chat radios that hear only a repeater. |

The older host candidates (`single_repeater_forwarder`, `single_repeater_replay_coordinator`,
`repeater_dispatch_controller`, `repeater_lifecycle_controller`) are not used by this path: they need a group, an epoch
and saved replay state. They stay as they are until the first relay passes on the bench.

## Still open

- The time of one signature check on the board, and everything on the air: the bench of step 1.
- Group messages and joins' later traffic through the repeater: step 2.
- Setting the list from the app: step 3. Until then a bench build takes it from a local file.
