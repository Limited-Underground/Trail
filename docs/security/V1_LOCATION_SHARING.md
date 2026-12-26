# MeshTrail V1 location sharing

Design for F10/A7 and requirements 6 and 7. Sharing stays on until the person turns it off, and the position comes from the device's own GPS when it has a fix (D-286, D-287, D-288 and D-291, location build details). This replaces the phone-only, screen-only lease that D-155 selected. [Milestone #102](https://github.com/Limited-Underground/Trail/issues/102) · [Consent #119](https://github.com/Limited-Underground/Trail/issues/119) · [Protected location #120](https://github.com/Limited-Underground/Trail/issues/120) · [Acceptance checklist](../testing/OT-176-LOCATION-SHARING-ACCEPTANCE-CHECKLIST.md)

## The rule in short

- Each person turns their own sharing on or off, per chat and per group. While it is on, their device sends its position every 5 minutes. It keeps going when MeshTrail is closed, the phone is locked or out of Bluetooth range, after new keys and after a device restart.
- It ends only when the person turns it off, blocks or removes the other person, leaves the group or is removed from it, the group admin sets the group's rule to Off, or the device is erased. End chat does not end it (D-416).
- In a chat, either person can ask the other for a fresh position with **Request location**, but only when the other person shares with them.

## Group consent (requirement 6)

The admin chooses the group's rule. The device applies the current signed roster, and the app shows the verified rule before joining. [Group pair design](GROUP_PAIRWISE_V1.md)

| Rule | Join choice and effect |
| --- | --- |
| Off | Join or cancel. Nobody's position goes to the group. When the admin sets the rule to Off, every member's sharing for that group is turned off; each member turns it on again themselves if the admin allows sharing again (D-291). |
| Preferred | Share and join, or join without sharing. Either choice completes the join. A member who does not share can still see the positions of those who do, and can start sharing later. |
| Required | Agree to share or cancel. Refusing leaves the person outside the roster. |

Sharing with a group stays on through roster updates. The admin adds each new member, and the admin-signed roster is the consent: the members' devices pair with the new one by themselves, with no tap (D-375, which replaced D-059 part 4), and it then gets the positions of those who share. When a member stops sharing under Required, their device stops sending at once; the roster entry stays and group participation pauses until they share again or leave.

A device that has not heard from a member with the current roster for 10 minutes stops sending that member positions at the normal interval and sends one every 30 minutes instead, so two people who walk out of range and come back resume sharing by themselves; the full rate resumes once the member is heard (D-059 part 3, D-309 (5), D-313; built in [Trail PR #462](https://github.com/Limited-Underground/Trail/pull/462), I-338).

## Direct consent (requirement 7)

The invitation offers Share when accepted to the inviter and Share back to the recipient; each starts off. The phone holds the choice until the chat is Ready and then turns sharing on in its device. From then on the device keeps the choice. Either person can start or stop their own sharing at any time while the [chat](DIRECT_CONVERSATIONS_V1.md) exists. End chat leaves sharing as it is, both ways: the device keeps the chat's encrypted link, for location only, until both people have stopped ([how](DIRECT_CONVERSATIONS_V1.md#end-chat-while-someone-shares-location-i-538)). Block and Remove from contacts end the device's sharing for that chat and clear its pins. An app without that feature still ends the chat and its sharing together.

## Where the position comes from

- **The device's own GPS.** Both bench Heltec V4 boards have the GNSS module (device record). The NMEA reader keeps only the last fix that the receiver marks valid, rounded to 4 decimal places (about 11 m), with the time it arrived. A sentence without a fix clears it. The device uses it while it is under 5 s old.
- **The phone, when the device has no fix.** The phone sends its own fix to its device (the phone position command below). The device uses it while it is under 15 s old. To keep sending while MeshTrail is closed the phone needs Android's "Allow all the time" location permission and a location-type foreground service (the app's part, below); Google Play reviews both before release.
- **Neither:** nothing is sent that round. Sharing stays on; the other person's pin ages as below.

The GNSS module stays powered all the time. Sleeping it between fixes is a battery question for after a current measurement (I-268).

## Interval and pins

- A position goes at once when sharing is turned on (and after a restart), then every 5 minutes, at the first moment the interval has passed and a fresh fix is held (D-288).
- A received position shows as current until it is 12.5 minutes old, as old until 20 minutes, and then disappears. These keep today's ratios to the interval (2.5 and 4 intervals).
- When sharing ends, the device sends one "stopped" frame to each person who may hold its position. The pin is cleared on receipt. In a chat it is sent again until the other device acknowledges it, 3 times in all, 30 seconds apart (I-538). If none arrives, the pin ages out.
- A restart does not lose that (I-537). A device keeps no record of whom it sent a position. So in its first 20 minutes after a start, every chat and group member it already had gets one "stopped" if sharing with them is off, or is turned off before a new position went. After 20 minutes nobody shows a position from before the start. While the stored choices cannot be read, sharing counts as unknown, not as off, and nothing is sent.
- Pins and the interval survive new keys. Before this change a key renewal cleared them.

## Stop always wins

1. Turning sharing off acts on the device's memory first, so nothing more is sent from that moment.
2. A position already waiting in the radio queue is checked again just before it goes on air, and is dropped if sharing has ended (chats and groups). A group link may try that frame a few more times; each try is refused the same way.
3. A "stopped" frame follows.
4. Then the stored choice is cleared. If that write fails, the device removes the whole record instead, so after a restart every choice is off rather than this one back on, and writes the full record again later. Only if that also fails is the phone told "unavailable"; it sends the off again, and the device keeps retrying every 10 seconds.

Block, Remove from contacts and an End that deletes the chat's keys clear the chat's choice at once. Leaving the group, removal and a rule set to Off are found within 10 seconds, and at once when a new roster is stored on this device (so a rule set Off and back On quickly still clears every member's sharing); the roster checks already refuse any frame to a group this device is no longer on, and a group position already handed to the radio is refused if its member pair has gone. Any off from either version of the phone command ends both kinds of sharing. A request never turns sharing on.

## Request location (chats only)

- **Who can ask:** the phone's command is refused unless the other person shares with this device (their last frame was a position, not a stop, and that pin has not expired). One request per chat at a time: a second within 60 seconds is refused, answered or not.
- **The frame:** the existing OTLP location frame with event 3, "request" (16 bytes plain, 76 bytes on air, about 35 ms at the bench profile), sent as one ACKed DATA in the chat like a position. Devices with older firmware refuse the unknown event. Groups refuse it until a member-picker design goes to the owner (D-291).
- **The answer:** the other device answers only if it shares with the asker: one position at once if it holds a fresh fix, otherwise as soon as it gets one within 45 seconds, otherwise nothing. It answers at most once per 60 seconds per chat. The answer restarts its 5-minute interval.
- A position, a request and an answer each start only after the frames the device owes the other one (such as the ACK for the request), so none spends its attempt on a busy radio.
- Logs show counts only.

## Kept on the device

- The choices sit in one record in the device's default NVS (namespace `ot_locshare_v1`): "OTLS", version 1, then up to 8 chat and 4 group scope IDs (116 bytes). No position, time or name is stored.
- It is written only when the person turns sharing on or off, or when a choice ends with its chat or group.
- A record this device did not write turns every choice off and is replaced by an empty one. A store that cannot be read at the moment is never written over: every choice stays off meanwhile, the device reads it again every 10 seconds, and an off asked for meanwhile wins once it is read.
- Factory reset erases the namespace with the other user data.

## Privacy

Coordinates exist only in RAM: the device's last fix, the phone's last fix and each received pin. They never go to a log, the event log, an export or the stored inbox. Logs show counts and the source only, for example `location sent total=3 source=board`. Live coordinates are shown only while the chat or group allows it. Review external copy and open actions under [coordinate details #121](https://github.com/Limited-Underground/Trail/issues/121).

## Protected phone commands

Profile 5 location command (kind 0x0a) and reply (kind 0x8c), on the existing authenticated owner session, selected configuration session, Ready snapshot, nonce and exchange fence. The 112-byte body: body version, operation, scope kind and slot, then big-endian scope ID, generation, lease and sample (8 bytes each), fix age in ms, latitude and longitude in E4 (4 bytes each), then the 32-byte admin fingerprint and 32-byte roster digest. A group uses slot 0 to 3 and its roster version as generation; a chat uses slot 255, its traffic generation and zero roster fields. The 28-byte reply: body version, operation, status (1 accepted, 2 denied, 3 unavailable), byte 3, scope ID, generation and lease.

**Version 1 (the app before I-343):** operations 1 to 5, Consent, Start, Renew, Stop and Withdraw. Sharing lasts while the app renews a 15-second lease every 5 seconds with a fresh phone fix; only Start and Renew return a lease ID. A lease needs the exact traffic generation, so it ends with new keys. Kept until the app moves to version 2.

**Version 2 (stays on):** byte 0 is 2, and byte 3 of the reply carries flags: 0x01 this device shares this scope, 0x02 its own GPS has a fresh fix, 0x04 it holds a phone fix under 15 s; with Request location also 0x08 the other person shares with this device and 0x10 a request is outstanding. Version 2 replies have no lease.

| Operation | Scope | Effect |
| --- | --- | --- |
| 6 Share on | The exact verified scope, as Consent | Turns the choice on and stores it. Denied for a group whose rule is Off, or with 8 chats or 4 groups already on; unavailable if it could not be stored. |
| 7 Share off | Kind, slot and ID only (generation and roster may be zero) | Turns the choice and any lease off. Always accepted for a valid scope. |
| 8 Phone position | All zero; the reply's ID is 0 | A phone fix (sample, age under 15 s, E4). Samples rise within one Bluetooth attachment. |
| 9 State | Kind, slot and ID only | The flags, nothing changed. |
| 10 Request location | The exact verified chat scope | Asks the other device for a fresh position (rules above). |

A body version and an operation from the other version are refused.

## The app's part (I-343)

The app sends only version 2 commands and keeps no sharing state of its own: what it shows comes from the device's flags.

- **Reading the state.** While the connected-device service runs, the app reads State for every Ready chat and every group whose rule allows sharing every 30 seconds, and every 5 seconds for the chat or group on screen. It remembers only the flags, in memory.
- **Share my location / Stop sharing.** One Share on or Share off command. A tap made while the link is busy waits its turn and goes first (one per chat or group; a newer tap replaces it), so a busy moment never turns it away. A Share off that gets no answer, or the device's "unavailable", goes again 2 seconds later until the device takes it, and no earlier answer can show sharing on again meanwhile. Leaving the chat, closing the app or a new key changes nothing. The invitation's Share choice turns sharing on once the chat is Ready; a group joined with Share does the same once the group shows.
- **This phone's fix.** Only while the device shares something and its last answer says its own GPS has no fix (flag 0x02 clear), the service starts the phone's GPS and sends Phone position at most every 5 seconds, as an immediate write, with a fix under 15 s old. It stops as soon as an answer shows the device's own fix, nothing is shared, or the last shared chat or group goes away (ended, blocked, left, rule set to Off); a chat or group that is gone never counts. Only while the GPS has really started does the service add the `location` type to its connected-device foreground service; it drops it when it stops.
- **Permissions.** Asked one at a time and only while sharing is on and the device has no fix: precise location, then turning on phone location, then "Allow all the time" after an in-app explanation (where the position goes, that nothing goes to the internet, how to stop). If Background connection is off, the card says that the phone can feed its device only while MeshTrail is open.
- **Request location.** Shown in a chat only when flag 0x08 says the other person shares; it can be tapped again 60 seconds after the last one (the app's clock and flag 0x10 both count). Groups never show it.
- **Pins.** A chat pin is current or old as the device reports it (OTDC 14) and its age counts on from the read: old from 750 s, gone at 1200 s. A group pin is old when the device marks it old (OTGC 13).
- No position goes anywhere but the user's own device over Bluetooth; the app stores none and logs none.

## Direct location on the radio

A chat's location scope ID is the first 8 bytes of its scope, read little-endian. Each frame is a direct OTLP frame in the chat's Packet-v1 lease, the same one that carries text. Only one DATA waits at a time; text and receipts go before location. Location frames use message IDs 0x80000001 to 0xbfffffff (collected receipts use 0xc0000001 and up). A location frame has one attempt and a short expiry; losing it ends only that frame and never starts a key renewal. Location frames never enter the phone's delivery records or text inbox. The device keeps the other person's latest position per chat in RAM.

The phone reads a pin with OTDC operation 14 (`location`): slot, pin state (1 current, 2 stale), two zero bytes, u64 generation, u32 age in seconds, i32 latitude and longitude in E4, little-endian. The codec refuses an age of 1200 s or more and a pin state that does not match the age (current below 750 s). Shared vectors: `tests/fixtures/companion_direct_configuration_v1.tsv`.

One chat holds the radio at a time (I-190, I-333). With two chats, positions go only to the chat that has the radio; each chat keeps its own pin.

## Group location on the radio

A group position is content type 5 over each member's pair link (I-212): the OTLP group frame naming the group, the roster version and digest the sending device holds, and the position and fix age, or "stopped". It goes to each other member, ACKed, with up to 4 tries 5 seconds apart. A receiving device takes it only from a member of its current roster naming that roster. The phone reads group pins with OTGC 13.

## Radio fit and acceptance

Sizes on air (bench profile, 925.1 MHz, 500 kHz, SF7): chat position 88 B (38.5 ms) plus a 68 B ACK, group position 125 B (52.5 ms) per member plus ACK, request 76 B (34.6 ms) plus ACK. At 5 minutes a 6-person group where everyone shares uses about 0.8 % of the bench channel and about 3 % of one channel on the planned 125 kHz hopping profile, before texts, rosters and key renewals. D-133 and D-136 select the US 64-channel 125 kHz hybrid route on 902.3 to 914.9 MHz, pending exact qualification; D-135 sets the interim bench channel; D-134 keeps Repeater transmit off in the first US release; D-138 requires fresh pairing on the hopping profile.

Verify with two real devices and phones: sharing continues with the app closed and the phone away; a position every 5 minutes from the device's own GPS (outdoors or at a window); the phone's positions when the device has no fix; Stop, Block, leaving the group and the rule set to Off each end sending at once; a restart keeps sharing; End chat keeps sharing until both have stopped; Request location gets one answer, a second within 60 s is refused, and it is refused when the other does not share; no coordinates in device logs or the exported app log. Keep bench-profile evidence separate from hopping measurements.
