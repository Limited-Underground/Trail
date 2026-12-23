# Groups nearby and request to join

Status: design, 2026-12-23 (OT-0647, D-355, D-398). Step 1 of the [build order](#build-order) exists as host-tested code that no firmware image includes (OT-0651); the rest is not built. It ships after bench testing and is off until then; the V1 scope does not change. The [choices](#choices-made) at the end are settled (D-400).

A person opens **Groups nearby**, sees the groups that can be found around them, and taps **Request to join**. The group's admin sees the name and a short code, checks the code with that person, and taps **Approve** or **Deny**. After Approve, the two boards finish the join over the radio by themselves. QR invites stay as they are.

This extends the accepted discovery design (D-271, D-272) that people nearby already uses. The code it builds on:

| Part | Reused as it is | New |
|---|---|---|
| Finding | `DiscoveryProber`, one-time reply tokens, heard filter, random reply slots, the `O D` frame family | group reply (type 3), a group responder |
| Asking | request frame, kind `join` (already reserved), 5-minute wait, blocked-device check | code check (types 6 and 7), its own limits |
| Joining | signed invite, `qr::Session`, Noise XK, single-use claim, receipts, roster N+1 | invite sent sealed over the radio (type 11), bound to one joiner |
| After the join | introduced pairs, no taps by other members (D-375) | nothing |

It replaces two parts of [the older broadcast and PIN design](GROUP_BROADCAST_PIN_JOIN_V1.md): there is no beacon, and the invite's route byte 2 means "approved by the admin" (3 is kept for PIN). Joining by PIN is not part of this work; the group reply keeps room for it.

## What people see

**Admin.** A group setting, **Discoverable**: "People nearby can see this group's name and ask to join." Off for every group until its admin turns it on (D-272). A group with no name, a full group (6 members) or an ended group is never shown.

**Joiner.** Groups nearby lists group names. Picking one shows the name and the group's location rule, and the person makes the sharing choice before **Request to join**. Then: "Ask the admin to check this code: **K7-42**".

**Admin again.** One notification and a card: "Someone using the name *Eve* wants to join *Hike group*. Code **K7-42**. Approve only if it matches the code on their phone." **Approve** (asks for the phone's own unlock, D-272) and **Deny**. When two waiting requests use the same or a look-alike name (compared as people nearby compares names), the card says so.

The codes are shown in the app and on the server's admin screen, never on a board's screen (D-388).

## No announcements, only answers

A discoverable group "announces itself" only when someone nearby is looking. A board that has Groups nearby open sends a probe; the admin's board answers it. A board that nobody asks sends nothing.

A periodic beacon was the alternative. It would show groups about as fast, but it costs airtime all day, and anyone could follow a group by its beacon. Answers cost nothing when nobody is looking.

Only the admin's board answers. Members never do, so a group is found only within radio range of its admin (or its gateway).

### The group reply

| Field | Bytes |
|---|---:|
| Header `O D`, version and type 3 | 3 |
| Probe ID | 4 |
| Salt, fresh for each group and probe | 8 |
| Group's one-time token: `SHA-256("MeshTrail group reply v1", admin identity key, probe ID, salt, hidden value)`, first 10 bytes | 10 |
| Join mode and location rule | 1 |
| Name length and group name, cut to 24 bytes at a character | 1 + up to 24 |
| **Total** | **up to 51** |

The **hidden value** is 8 random bytes made for each reply. It goes only to an approved joiner, inside the sealed answer. Person replies have no such value, because contacts are meant to recognise them.

Join mode uses the same numbers as the invite's route byte: admin approves (2), PIN (3, reserved). The remaining bits of that byte are zero; one is reserved for "accepting devices without a phone".

**In the clear, to anyone in range who asks:** that a group with this name is run from around here, its join mode, and its location rule.

**Never sent:** the number of members, who they are, any location, the group ID, the admin's name or its identity key. The salt and token change for every probe, so the group's name is the only thing linking one answer to the next. Because of the hidden value, even someone who knows the admin's identity key (a member, a former member, a contact) cannot tell whose answer it is. A radio receiver can also tell that two answers came from the same place.

The app says this next to the switch: "People nearby can see the group's name and location rule. They can't see who is in it or where anyone is."

**Rate.** The same rules as person replies: a random one of 24 slots, first answers at least 15 s apart, at most 40 an hour, 10 of them kept for repeats. The group budget is separate from the person budget and is shared by all of the board's groups; the 15 s gap applies per group. Two people searching within 15 s may therefore need a second look.

## Asking to join

```
joiner board                                        admin board
  request   target token, own token and salt,
            commitment c, name               ---->
                                             <----  check    own ephemeral key E_A
  reveal    own ephemeral key E_J            ---->
       both boards now have the code; the admin's card appears
                                                    Approve or Deny
                                             <----  answer   sealed: signed invite, or "not approved"
  the existing join (Start, Reply, Noise XK, ...) runs with that invite
```

| Type | Frame | Fields after the 3-byte header | Bytes |
|---|---|---|---:|
| 4 | Request, kind `join` | kind 1, group's token 10, joiner's token 10, its salt 8, commitment 8, name length 1, name up to 13 | up to 54 |
| 6 | Join check | joiner's token 10, first 8 bytes of `SHA-256(request frame)`, `E_A` 32 | 53 |
| 7 | Join reveal | joiner's token 10, first 8 bytes of `E_A`, `E_J` 32 | 53 |
| 11 | Join answer | joiner's token 10, sealed body, tag 16 | up to 235 |

The request layout does not change: the commitment travels in its 8-byte nonce field.

- `E_J` and `E_A` are fresh X25519 public keys, made for this request only.
- `c = SHA-256("MeshTrail join commit v1", group's token, joiner's token, joiner's salt, E_J)`, first 8 bytes.
- `T = SHA-256("MeshTrail join transcript v1", group reply, request, check, reveal)`, each frame as sent, with its length first. It covers both names and the location rule.
- **Code** = the first 20 bits of `SHA-256("MeshTrail join code v1", T)`, as four characters of digits and capital letters without I, L, O and U, written `K7-42`.
- **Answer key** = HKDF-SHA256 with salt `T` over X25519(`E_J`, `E_A`), info `"MeshTrail join answer v1"`. An all-zero shared value ends the attempt.
- The answer is sealed with ChaCha20-Poly1305 (the cipher Packet-v1 uses), nonce 1 for an invite and 2 for "not approved". The header and token are authenticated with it. The board makes one answer per request, erases the answer key as soon as it has sealed it, and repeats those exact bytes. A request is never approved twice: if the invite runs out, the person asks again. So a key and nonce never cover two contents.
- An answer that does not open is ignored; it does not end the attempt.

These are primitives the firmware already links. The order of steps is the known one from ZRTP and Bluetooth numeric comparison: one side commits before it sees the other side's value.

**One check per request.** The joiner's board takes the first check that names its request and answers only that one. A later, different check is ignored. The admin's board makes one check per request, repeats those same bytes for each copy of the request it hears, and takes only the reveal that opens the commitment. A request is known by its whole frame: a copy with another name is another request, and the joiner ignores the check made for it. Without this rule an attacker could try values until the codes agree. The limit of 6 new requests per 10 minutes counts each request when its check is sent, not when a card appears: a stranger can work out their own code before the reveal and silently drop every attempt that does not match, so those attempts must count too. At most 2 requests per group may wait for their reveal, for 10 s each. A request that takes longer gives up that place but keeps its one check, so a reveal that was lost on the way can still finish it.

### Why not a code made from the request alone

A code computed from the request (or a short form of the device ID) would be readable by everyone in range. A stranger could copy the name and try salts until their own request gave the same four characters, about a million tries, well under a second. A longer code only makes that slower and is harder to read out.

With the commitment, each side's value is fixed before it sees the other's, so a stranger cannot search for a match. They can only try again: the joiner's code can be worked out by anyone who heard its reveal, and every request the stranger sends the admin is one more chance. The limits allow 6 tries in 10 minutes, 12 at worst across two windows. Finding two values for one 8-byte commitment takes about 2^32 work and doubles the chance. **At worst that is about 1 in 40,000 for one honest request, and usually nearer 1 in 100,000.** The stranger has to be in range, ready at that moment, and use the same name.

## Approval and the join

**There is no group key to hand over.** V1 groups have none: each two members hold their own pair keys. Approval lets the joiner's board run the same join as a QR invite, which makes its pair with the admin and puts it on the next signed roster. The other members' boards then pair with it from that roster by themselves.

On Approve, the admin's board:

1. checks again that the group is active, still discoverable by this admin, has room, and that the board is not already running a join or holding an approved invite, in any of its groups. It runs one join at a time, and a second invite would run out while it waits;
2. takes back an unused QR invite for the same group. The board keeps one live invite per group, and that one would be out of date after this join anyway;
3. signs a fresh invite: new invite ID, route byte 2, the group's name as its label, cut to 39 bytes at a character (the full name comes with the roster). Both times in its `Timing` are the moment of approval. Using the request's arrival would leave an invite approved late only seconds to live;
4. stores with that invite the joiner's token, salt and probe ID;
5. sends it sealed, together with the hidden value of the group reply. The first 8 bytes of an invite are constant and are left out, so the largest answer is 235 of the 236 bytes a frame may have.

The joiner's board opens it, checks the signature, that the admin key and hidden value give the token it picked, that the label cut to 24 bytes is the name it picked, and that the location rule is the one the person agreed to. A difference ends the attempt. It then claims the invite ID and enters the existing pending join. From there nothing is different from QR.

Today `ConfigurationGroupOwner::join` takes an invite only as pages from the phone. The radio needs a second way in that shares all of its checks: not already in the group, at most 4 groups, room for message records, the single-use claim. The person's consent is the Request to join they tapped; an answer to a request this board did not make, or has cancelled, is ignored.

**The invite works for one device only.** `resolve_start` must refuse a Start for a route 2 invite unless the Start's identity key matches the stored token. The QR route does not need this, because its invite is never sent by radio. In this route it is the check that turns "approved Eve's request" into "added Eve's device", and it holds even if the sealed answer were read by someone else.

**Both devices confirm each other** without a tap: each board checks the other's full identity key against the token that went into the code, and the signed join proves that the board holds that key.

**The route is part of the interface.** Today `issue_descriptor` writes route 1 and `verify_descriptor` accepts only 1. `Descriptor` gets a route field, `verify_descriptor` takes the one route its caller expects, and `LocalInvite` gets the joiner's token, which a route 2 invite must have. The QR and paste path keeps asking for route 1, so a route 2 invite that is scanned or pasted is refused. The check must not simply be relaxed to accept both.

**Taking an approval back.** Turning Discoverable off, blocking that device, or ending the group withdraws an approved invite whose join has not started.

**Deny** sends the sealed "not approved" answer, and the joiner sees "Request ended. Ask the group's admin." (D-400). The wording is neutral because the joiner's board cannot be sure who answered: a stranger who gets their check in first can send the same thing. A denied or expired request does not come back as a card, and its copies are ignored until it would have expired.

**Time limits.** 5 minutes for the admin to answer (D-110), then the join's own existing limits (3 minutes to start, 3 minutes to finish).

**Repeats on the air.** The request repeats every 3 s until a check arrives, and stops after 5 minutes. The reveal goes 4 times 3 s apart, then every 30 s until there is an answer. The answer goes at most 4 times 3 s apart, and again for each reveal heard, until the Start arrives. A check goes once per copy of the request heard.

**The two clocks.** The admin's 5 minutes start when its check goes out. The joiner waits from the check it received, plus 15 s for an answer given at the last moment.

**A renamed group** (or a changed rule) forgets the answers it sent under the old name and ends the requests made under it. Someone who picked the old name searches again.

**Request numbers** are random 64-bit numbers. An Approve meant for an old card, even one from before a restart, never reaches another.

**A restart** of either board forgets every request. The person asks again.

## Who can be kept out

| Tool | Effect |
|---|---|
| Discoverable off | No answers, waiting requests are dropped, later ones ignored. Existing members and QR invites are not affected. |
| Admin blocked a device (D-296) | Its probes get no group answer and its requests are dropped, silently. This holds for devices running MeshTrail as released. Changed firmware can leave its token out of a probe and still see the group, or make itself a new identity and ask as a stranger. The admin's Approve is what keeps it out. |
| Joiner blocked the admin | The board learns who the admin is only from the invite. It then drops it, and nothing is joined. |
| Deny | Ends this request. |

- A group's Discoverable is separate from the person's own. An admin can hide themselves and still run a group people can find, and the other way round. "Only my contacts can ask to chat" is about chats and does not affect joining.
- There is no Mute on this card. A request carries a new token each time, so muting one hides nothing from someone who keeps asking. Turning Discoverable off is the tool that works, and the card points to it after the third request in 10 minutes.
- A member still on the roster whose device lost the group can rejoin a full group by QR, as today. A full group does not answer searches, so this route is not for that case.
- **Removed members.** The board keeps the keys of the last 8 people removed from each group. Their request still shows, marked "You removed this device before", and the admin decides. The D-271 design refused them on every route. That suited PIN joins, where nobody looks; here it would only stop an admin from undoing a mistake (D-400).

## Security review

What the attacker can do: hear everything, send anything, repeat old frames, run many boards, change the firmware on their own boards. What they cannot do: break the primitives, or read the two phones' screens.

| # | Attack | Outcome |
|---|---|---|
| 1 | A stranger asks to join under a friend's name | The admin sees the stranger's code, which is not on the friend's phone. **If the admin approves without checking, the stranger is in** and gets texts and positions from then on. This is the main remaining risk, and the card's wording is built around it. |
| 2 | A stranger sits between the two and passes on changed frames | The two codes differ, except at worst about once in 40,000 honest requests (see above). |
| 3 | A stranger copies the request to get the same code | Copying gives nothing: the code also depends on a value the admin's board makes afterwards. Repeated tries are what the odds above count. |
| 4 | Old frames are played back | Group tokens are forgotten after 5 minutes, and a new `E_A` changes the code. A replayed request can at most put up a card; it cannot join, because the Start needs the private identity key. |
| 5 | Someone captures the invite | It is sealed, single-use, lives 3 minutes, and works only for the approved key. |
| 6 | A fake group with a familiar name | Its admin's code is not the one the real admin sees. A person who doesn't check joins a stranger's group, and shares location there if they agreed to its rule. The request screen says "Ask the admin to check this code". Leave ends it. |
| 7 | Flooding with requests | **Cheap, and it blocks joining.** Six short requests every 10 minutes use up the board's limit, so nobody can join by asking while it lasts. The sender does not even have to listen. No cards appear from that, nobody gets in, chats have their own limit, and QR still works. The limit cannot simply be raised, because it also sets the odds of matching a code. |
| 8 | Racing a false check or answer | The attempt fails, or the codes differ. A stranger who is first can also end the request on the joiner's phone, hence the neutral wording. The person asks again, or uses QR. |
| 9 | Wearing out the answer budget with probes | The group becomes slower to find, as people nearby already accepts. |
| 10 | Following an admin or a joiner | The admin: tokens change every time, cannot be recognised even with the admin's key, and the invite is sealed. **The joiner is less protected.** The existing Start frame carries its identity key in clear, as in a QR join, and here the request before it carries the name. A listener learns that this key, using this name, joined this group, and can recognise that device's later searches and requests. Hiding the key in Start would change the QR join too, so it is a separate step. |
| 11 | An admin's unlocked phone is picked up | Approve asks for the phone's unlock. |
| 12 | Someone opens the server's admin screen | They can approve. The link and the page have no sign-in during development, so server ownership and sign-in must come first (see [gateway build](../firmware/GATEWAY_BUILD_PROFILE.md), G-1). |

The check protects the group only when the two people really compare, face to face or by voice. Reading the code over the group chat is also fine when a member asks for the newcomer. Sending it through an unknown contact proves nothing.

**Needs attention in the build**

- The commitment, the one-check rule and the key-to-token check in `resolve_start` carry the security. Each needs a host test that fails when it is removed; `tests/host/group_nearby_mutants.py` removes them one by one and checks that.
- All ephemeral keys and answer keys are wiped when the request ends, whatever the reason.
- `frame_signing_input` keeps invites out of the radio signer; route 2 invites go through the existing invite signer and nothing else.
- Compare tokens, commitments and tags in constant time.
- `discovery_frame.hpp` refuses frames over 54 bytes before it looks at the type. The answer needs its own length rule; the limit stays for all other types.
- The invite's times, its route, the one answer per request and the ignored answers above are each easy to get subtly wrong. Each gets a test.

An independent review of this design on 2026-12-23 found no way into a group without the admin's approval. Its findings (the hidden value, honest odds, the cost of flooding, neutral wording after Deny, and the interface rules) are built in above. It did not cover the app, the gateway commands or the storage figures.

A second independent review, of the host-tested code and of those three plans, also found no way into a group without approval. What it found in the code is fixed and tested. What it found in the plans is in [What the next steps must handle](#what-the-next-steps-must-handle).

## Airtime

Calculated with the SX1262 formula at SF7, CR 4/5; not measured. "Bench" is the 500 kHz profile in use, "US" the planned 125 kHz one.

| Frame | Bytes | Bench | US |
|---|---:|---:|---:|
| Probe with asker token | 46 | 23 ms | 92 ms |
| Group reply, request | 51 to 54 | 26 ms | 103 ms |
| Check, reveal | 53 | 26 ms | 103 ms |
| Answer with invite | up to 235 | up to 92 ms | up to 369 ms |
| Existing join, one copy of each frame | | 0.77 s | 3.1 s |

- **A discoverable group nobody looks for:** nothing.
- **The most an admin's board can spend on group answers:** 40 an hour, 1.0 s (bench) or 4.1 s (US), 0.03 % or 0.11 % of the time.
- **One request, approved after 5 minutes:** about 0.8 s (bench) before the join itself.
- **A request nobody answers:** at most 100 copies in 5 minutes, 2.6 s (bench) or 10.3 s (US). On the US profile the repeat slows to every 10 s after the first minute, which makes that about 4.5 s.

The short frames fit the 112 ms limit of the US hopping plan. The answer does not. It needs the same splitting step as the existing join frames, so this adds no new blocker there.

## Older devices

- **New feature bit** "groups nearby", the next free one in [the registry](../protocol/COMPATIBILITY.md) when the code lands. A build advertises it only when the feature is switched on in that build. The app hides Groups nearby and the Discoverable switch without it and says "Update your device to use this".
- **Frames:** types 3, 6, 7 and 11 are unknown to V1 boards, which drop them. A V1 board already reads the "groups" question in a probe and does not answer it. No version number changes and no protocol step is raised.
- **Mixed groups:** members on V1 need no update. They see an ordinary new roster. Only the joiner and the admin need the feature.
- **The joiner's version** is checked in the join itself, as for QR: a board outside the window ends the join and the phone says which device to update.

## Phone commands

Group operations, numbered when the code lands: set and read a group's Discoverable; search and read the groups found; request to join one; read the request's state and code; cancel it; read waiting requests (name, code, seconds left, removed before); approve or deny one. The join's progress is the existing Join Progress.

A phone that disconnects cancels its own request. Requests waiting for an admin stay until their 5 minutes end, so they are there when the admin's phone comes back.

## MeshTrail Server as admin

A gateway board is the group's admin, so it does everything above, with the server in the phone's place. The commands and events are in the gateway contract: [Asking to join (planned)](../firmware/GATEWAY_LINK_COMMANDS.md#asking-to-join-planned-not-built).

**Sign-in comes first.** The server must not offer any of these commands on a page that is open to everyone, and it must not offer Approve until both the gateway link and the admin page have sign-in. Before that, anyone on the network who opens the page could let a stranger in.

What changes in the server's "asking to join" panel:

- The title is the name the person chose ("Uncle Mike, asking to join"). The board does not know the device's model before it joins, and nothing is sent to say so.
- "Check the short code matches the one on its screen or label" becomes "Check the short code matches the one on their phone".
- "It gets the group key over the radio" becomes "It joins over the radio".
- The name goes into the roster. Colour and kind (radio with phone, tracker, relay) are the server's own notes; the group never sees them.

## Devices without a phone (designed for, not built)

A tracker has no screen for a code and nobody to pick a group.

- It asks only while it is in no group and someone has just pressed its button, for 10 minutes. It never asks because it was switched on.
- It asks only groups whose admin has opened **Add a device**, shown by the reserved bit in the group reply.
- Its request uses a new kind (5), so today's boards ignore it.
- **The label replaces the code.** The label's QR holds the tracker's public identity key and a random secret. Scanning it lets the admin's board recognise exactly that tracker and prove to the tracker that this admin holds the label. A short code printed on a label would not do: it never changes, so anyone who has seen it can build a device that matches.
- The same request list, approval and sealed answer are used. Only the check before Approve differs.

A tracker's first group could otherwise be a stranger's who approved faster. The secret on the label is what prevents that.

## Storage and memory

- **Flash:** Discoverable per group, and up to 8 removed keys for each of 4 groups: one new namespace, about 1.1 KB, 39 to 49 entries depending on the record layout. The planned total is 14,470 of 16,128 today. The new namespace joins the storage budget check in the same pull request.
- **RAM:** requests, group tokens, keys and codes are only in RAM: about 8 KB when both roles are in use (group answers 2.3, the admin's requests 4.3, the joiner's request 0.8, the search 0.6), measured on a PC build. An image without the feature uses none of it. The gateway image keeps them in PSRAM where it can.

## Build order

1. **Firmware, host only:** frames 3, 6, 7 and 11; commitment, code and sealing, with vectors from an independent implementation; the group responder and request owner; route 2 invites with the key check. Two simulated boards, with a third that attacks as in rows 1 to 8.
2. **Firmware, board:** storage, phone commands, feature bit, a build switch that is off by default.
3. **App:** Groups nearby, the request screen with the code, the admin's card, the Discoverable switch, in all ten languages.
4. **Gateway:** the commands and events above.
5. **Bench:** two boards and two phones, then the gateway board as admin. Includes a deliberate wrong code, Deny, a blocked device, a full group, a restart during a request, and an existing V1 member in the group.

## What the next steps must handle

From the second review, checked against the code of 2026-12-23.

**Board**

- **Pass the route everywhere.** These callers still ask for QR invites only, so an approved join would stop there: `group_qr_join_board_authority.hpp` (pending invite and issued invites), `board_group_join_runtime.cpp` (every `verify_descriptor` and the joiner's `open`) and `companion_group_owner.cpp` (invite list, join, revoke). The pending join has to carry its route. Reading an invite for the phone must refuse route 2.
- **The approved name is the name that joins.** Today the roster takes the name sent later, inside the join, so a request approved as "Eve" could appear as "Dad". The board keeps the approved name with the invite and uses that one. The server's own `name` goes the same way.
- **"You removed this device before" is for removals by the admin only.** The only removal today is a member's own Leave, which must not be recorded.
- **Restarts.** The joiner's claim on the invite survives a restart but the pending join does not, so a restart in between uses the invite up. The admin's board then answers `busy` until that invite ends, up to 3 minutes. Either let a new approval replace one that has not started, or say it on the card.
- **Searches carry the asker's token.** The board adds it with `add_asker`; without it a blocked device still gets an answer.
- The new storage namespace goes into the key table and scope list of `pairing_nvs_storage.cpp`, and Forget clears it.

**App**

- **The phone never sees this invite.** With QR it reads the group, its name and the location rule from the code. Here the board has to report the group ID, admin and rule in the request's state, and the app keeps the person's sharing choice until then.
- New results are needed for busy, full and a name that is not usable, and new operation numbers.
- Approve needs a phone-unlock step that the app does not have yet.
- **A short Bluetooth drop must not cancel a request**, most likely while the person is calling the admin. The board allows a short grace period, and says what happens to an answer that arrives with no phone connected.
- Names with a joined or styled emoji are valid group names but cannot be shown nearby. The Discoverable switch says so.

**Gateway**

- **The board enforces sign-in too.** The link is plain, so anything that answers as the server could send `join.approve`. The board answers `unsupported` until the link is authenticated.
- The request desk reports why a request ended, for `join.ended` and `invite.ended`.
- The gateway's outbox holds 16 texts and positions and refuses more when full. Join events need reserved places, and a `join.requested` is dropped once its request has ended.

## Choices made

Settled 2026-12-23 (D-400).

| # | Choice | Settled as | Replaces |
|---|---|---|---|
| 1 | How a group is found | It answers when someone nearby is looking. No constant broadcast. | "Announces itself" in D-355 |
| 2 | Who checks the code | The admin compares it with the joiner's phone and taps Approve. The joiner sees the same code and taps nothing more. | |
| 3 | After Deny | The joiner sees "Request ended. Ask the group's admin." at once. A blocked device hears nothing. | |
| 4 | Someone removed before asks again | The admin sees "You removed this device before" and decides. | The automatic refusal in the D-271 design |
| 5 | Joining by PIN | Left out for now, with the room kept for it. | PIN as a second method in the first version (D-272) |
