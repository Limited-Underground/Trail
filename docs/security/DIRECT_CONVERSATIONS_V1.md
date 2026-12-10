# MeshTrail V1 direct conversations

Design for F9/A6 and requirement 5. D-155 accepts the direct-conversation decisions below. Requirement 6 governs group location and grants no direct-contact permission. Requirement 7 governs each person's independent location choice. [Milestone #100](https://github.com/Limited-Underground/Trail/issues/100) · [Discovery #113](https://github.com/Limited-Underground/Trail/issues/113) · [Consent #114](https://github.com/Limited-Underground/Trail/issues/114) · [Block #115](https://github.com/Limited-Underground/Trail/issues/115)

## Invite, protect and end a conversation

| Stage | Proposed behavior |
| --- | --- |
| Find and invite | People nearby shows the chosen public name and fresh presence only. Visibility defaults on. Turning it off cancels queued and future presence transmissions. Exchange a short-lived invite code in person. Both owners verify the same attempt and the expected peer boards. Bind the durable identity during the verified invitation. Freeze discovery freshness, work and airtime limits after measurement. Discovery, a shared group, a name match and a code alone grant no permission. |
| Accept or decline | The recipient explicitly accepts or declines. The boards persist matching consent and reconcile the committed results using the existing pairing recovery pattern. Show Finishing connection while only the local result is known. Enable the composer and release any staged draft only after both boards have confirmed and fresh protected F5 traffic is ready. Decline, cancel, expiry or a changed peer keeps content gated. |
| Reconnect | The board owns the exact conversation, peer and current session. The app reads live state over the protected link and binds responses to the current attachment. Rekey accepted peers after restart under D-059. Retire the old traffic and queued work before admitting the successor. A pending invitation cannot inherit prior consent. |
| End or block | Ending retires local conversation authority and cancels queued messages and positions. Blocking persists a denial for the verified peer that covers direct discovery actions, invites, traffic and recovery. Report success after durable readback. Require a fresh invite after End or Unblock. Group membership follows its own authorization. |

Offer default-off sharing choices in the invite and acceptance flows. Hold each choice on the phone until the authenticated direct conversation is active. A change of peer, expired operation or lost context clears the pending intent. Discovery and invitations carry no coordinates or group state. They never start GPS or request location permission. Once Ready, each person who chose to share can use their phone GPS under the foreground permission and board lease in the [location design](V1_LOCATION_SHARING.md). Missing location permission or a fix leaves the direct conversation usable. Ending or blocking clears pending positions and the affected sharing and pin state.

## Radio and storage

Reuse the pairwise [Packet-v1 profile](PACKET-V1-HOST-PROFILE.md) with a distinct direct-conversation scope and [pairing recovery](F5-R2-BOARD-PAIRING-PLAN.md). D-133 and D-136 select the US 64-channel, 125 kHz hybrid profile on 902.3–914.9 MHz, pending qualification for the exact board and firmware. D-135 reserves 925.1 MHz at 500 kHz for the interim bench. Keep profiles separate and require fresh pairing for hopping (D-138). The first US release keeps Repeater transmit off (D-134).

D-137 caps the complete LoRa payload at 236 B. Packet-v1 overhead is 60 B, leaving at most 176 B before application fields. Smaller codec or profile limits still apply. Keep direct text to one frame (D-060), prioritize protected traffic over discovery and positions, and budget each invitation stage, channel wait, ACK and retry inside the existing pairing and F5 deadlines. The 236 B limit is a size check. A possible 112 ms burst ceiling still needs confirmation and measured fit. Bring costed options to the owner before changing deadlines or frame splitting.

D-059 permits eight direct conversations per board. The current 32-allocation F5 store budget can exhaust within repeated rekey sweeps (I-080). Prove bounded reuse of retired slots with fresh logical generations and counter domains while group and direct records coexist. Bring a revised storage budget to the owner if the stores cannot coexist. Refuse exhaustion or uncertain storage with existing records intact.

## Collected receipts (I-213, D-264)

A received text the phone has not collected lives only in the receiving board's RAM (D-247: no message text in flash), so a restart loses it. D-264 closes that end to end instead. The sending app keeps the text and resends it with the same message ID until a receipt arrives; the receiving app drops a copy whose sender ID it already holds. The sender shows Delivered to the device until the receipt arrives, then Delivered.

- **To the phone.** OTDC 12 `received` now also names the sender's message ID. The ok body is the slot, three zero bytes, the u64 generation, the u32 receive serial (the phone's cursor), the u32 sender ID (1 to 0x7fffffff), then the text: 28 bytes plus up to 90. A copy that arrives again before the phone has taken the first is kept once on the board.
- **From the phone.** OTDC 15 `collected` uses the poll layout (slot, three zero bytes, u64 generation, u32 message ID) and names the sender ID the phone has stored. The answer is a bare status: ok means the board holds a receipt for the other board (holding the same ID again is ok and takes no second place); busy means no room yet, so the phone asks again later; stale and unavailable as for the polls; the codec refuses ID 0 and IDs with the top bit.
- **On the radio.** A receipt is a 20-byte payload inside the conversation's own Packet-v1 lease: `OTCR`, version 1, kind 1 (collected), two zero bytes, the u64 conversation scope ID (as for direct location) and the u32 collected ID, big-endian like OTXT and OTLP. The board admits it only when the scope ID is this conversation's. It is ACKed like a text, and an unanswered one ends the lease as a text does. It is never shown as a received text. One DATA waits at a time: text first, then receipts, then location.
- **Message IDs.** Phone texts use 1 to 0x7fffffff. The board's own frames use the top half, split in two: location 0x80000001 to 0xbfffffff, receipts 0xc0000001 and up.
- **Held in RAM only.** The board keeps up to 8 waiting receipts. One stays until the other board ACKs it, the conversation ends or is blocked, another conversation takes the slot, or 4 sends went unanswered (then the sender resends the text and the phone says collected again). It survives a rekey: the receipt names the sender's ID, which a resend keeps under new keys, and an unanswered receipt itself causes a rekey. Logs show counts only: `receipt sent total=n`, `receipt received total=n` and `receipt dropped total=n`.
- **On the sending board.** OTDC 13 `delivery` gains phase 5, collected. A receipt marks the matching send collected; without a record (for example after a restart) the board makes one, with the usual rule that the oldest of 8 records gives way. A later ACK of a resend never turns collected back into delivered. A send with an ID that is already collected answers ok and does not go on air again.

Host acceptance exercises both owners and the protected app boundary, including refusal, expiry, stale actions, interrupted saves, restart, group isolation, block persistence and capacity. Owner acceptance uses two boards and two phones for a successful conversation in both directions and for denial and recovery cases.

## No button on the board (D-271, checkpoint 1)

D-271 removes every button press between people. Pairing a phone with its own board (the Bluetooth PIN, the protected link, factory reset) is unchanged. The board review pages stay as the place where the exact peer, attempt and transcript are bound, but nothing on the board waits for the button any more: each review owner gets an approver for its pages (`EnrollmentReviewApprover`), bound together with its review context.

- **Chats by code (F9).** The pages are approved by the route itself. Each phone already accepts the exact authenticated binding (peer key and transcript-derived scope) before anything is committed (OTDC 3 `accept`, the pairing's direct-consent step), so that Accept is the consent. The app shows the other device's Device ID (below). When the board's attempt ends without pairing (a refused review, no reply, expiry), OTDC 2 `review` answers refused, and OTDC 5 `finish` answers refused if it ended after this phone's Accept; the request ends at once and the app says the devices couldn't connect.
- **QR group join (F8).** The pages are approved by the route itself: showing and scanning the invitation is the consent, and the join session's peer is fixed by the signed invitation and the Start. The invitation screen is secure (no screenshots or screen recording).
- **Pair two boards (F5, Debug builds).** The PEER ID page opens an approval slot on the board naming the full peer key. Only this board's own phone can approve it, over the protected link, by naming the slot exactly. The COMPARE CODE page is then approved by the board, because the handshake reached exactly the key the phone approved. Both phones show both Device IDs so two people standing together can compare them.

**Approval slots.** A slot is made by the board: 16 random bytes (the attempt), a kind (7 is a board pairing), this board's key, the expected peer key, an optional value (zero before a handshake) and a deadline of at most 5 minutes (D-110). It lives in RAM, at most 4 at a time, and survives a reconnect of the phone, so the phone can still answer before the deadline. Factory reset closes every slot. The phone reads the oldest open slot and answers it:

- OTDC 16 `approval`: no body. Ok returns the attempt, the kind, three zero bytes, the u32 time left in ms, this board's key, the peer key and the value (128 bytes in all); busy means none is open.
- OTDC 17 `approve`: the attempt, the kind, three zero bytes, the peer key and the value, from the card the person tapped (never from a second read). Ok approved it; stale means no open slot has that attempt (ignored); refused means a field differed, and the board closed the slot; expired means its time ran out.
- OTDC 18 `reject`: the attempt. Ok closed it; stale and expired as for approve.

**Device ID.** The one ID a person sees for a device: the first 10 bytes (80 bits) of SHA-256("MeshTrail device ID v1" || identity key), written as 16 Crockford base32 characters in four groups ("7K2Q M4XB 9RTA 3WEH"). It replaces the 12-hex-digit check code. Vectors: `tests/fixtures/meshtrail_device_id_v1.tsv`; OTDC vectors: `tests/fixtures/companion_direct_configuration_v1.tsv`.

Discovery of people nearby, the request and answer frames, contact memory, QR share for people and the group PIN join are later checkpoints of the same design.

## People nearby (D-271, checkpoint 2)

Slice 1 (host only, not on the radio yet): `opentrail/discovery_frame.hpp`, `discovery_tokens`, `discovery_owner`.

- **Frames**, family 'O' 'D' version 1, every one at most 54 bytes: probe (probe ID 4, ask 1, heard filter 16, listening 4), person reply (probe ID, salt 8, token 10, flags, name up to 20 bytes), request (kind, target token or QR proof, own token, own salt, nonce, name up to 13 bytes), answer (both tokens, both nonces, "accepted" only). Decoding is strict.
- **Names** in these frames are claims, not authenticated. They must be well-formed UTF-8 without controls, format or default-ignorable characters, or a leading or trailing space; a stored name is cut at a character boundary to fit.
- **Reply token** SHA-256("MeshTrail reply v1" || identity key || probe ID || salt)[0:10], fresh salt per search, so replies cannot be linked except by the name. **Heard filter**: 4 bits per heard reply from SHA-256("MeshTrail heard v1" || probe ID || token).
- **Limits**: a search is one probe ID, at most 3 probes, at most 6 probes per board per 10 minutes. A discoverable board answers a search once (one of 24 random slots) and again only when the search's filter did not hear it; first replies at least 15 s apart; 40 replies an hour, 10 of them only for answering a search again. Discoverable off answers nothing and forgets the tokens it sent; the last 32 sent tokens are kept 5 minutes so a request can name one.
- Vectors: `tests/fixtures/discovery_v1.tsv` (Python hashlib).
