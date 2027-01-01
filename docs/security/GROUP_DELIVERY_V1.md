# Group text delivery: keep, retry and gap check (D-377)

**Status:** design 2026-12-22. All three parts are built: part 1 (OT-0617, closes I-465), parts 2 and 3 (OT-0618), and timed tries (OT-0676). Owner decision D-377 (2026-12-22) replaces D-260 part 3 ("a text that failed is not sent again"). It belongs with [GROUP_PAIRWISE_V1.md](GROUP_PAIRWISE_V1.md), "Group messages".

## What went wrong

At the 2026-12-22 bench, B sent a group text to C:
- C's board acknowledged it, and B showed "Delivered to 1 of 2".
- C restarted before its owner read the text.
- After the restart the owner found nothing.

The board had kept received texts in RAM only (16, for the phone). Meanwhile:
- the board's receive window, which is stored, already counted the text's number;
- the sender held the ACK and never sent it again.

So an acknowledged text could be lost. The same probably happened to "gA from A" earlier that day.

## Rules

1. **An ACK means "stored on this board".**
   - The receiving board keeps a group text in storage before its Packet-v1 ACK goes.
   - It keeps it until the owner's phone collects it.
   - A text it cannot keep is refused, with no ACK, and its sender tries again.
2. **A sender keeps what was not confirmed.** Every copy of a group text that a member has not acknowledged stays in the sender's storage. The sender sends it again when it next hears that member.
3. **Gaps are visible and asked for.**
   - Each sender numbers its group texts per group (this already exists, I-211).
   - A receiver that sees a gap asks the sender for the missing number.
   - The phone is told "N from <member> still coming".
4. **Later, not V1:**
   - members relaying for each other (A's text passed on by B to C);
   - server catch-up.

   The format keeps room for both (see "Relaying later").

## Part 1: kept received texts (built, OT-0617)

`delivery::GroupKeptInbox` (`firmware/components/delivery`), used by the group messenger.

**Storage**
- 16 slots in `ot_state`, namespace `ot_group_in`, keys `i00` to `i15`, one 140-byte record each.
- Each record holds: magic `OTI1`, state, serial, group id, sender key, message number, conflict flag, missing count, size, up to 80 bytes of text, CRC-32.
- Storage model: +129 NVS entries; resident entries 13,381 of 16,128.

**Order of work for an incoming text**, all at the Packet-v1 admission gate, before the replay floor moves and before the ACK:
1. Check room. When every slot holds an uncollected text, refuse the text: no ACK, `inbox_full` counted.
2. Run the durable receive window, which shows each number once.
3. Keep the text. A duplicate (for example, a resend after the sender restarted) is acknowledged and not kept again.

**Reading and collecting**
- The phone reads the oldest kept text after its last serial.
- A read with `after` tells the board the phone holds everything up to `after`, and those records are erased.

**Serials only grow, across restarts too.** When every text is collected, the highest serial stays in a record marked "collected". That marker keeps no text, sender or group.

**After a restart** the phone reads from 0 (a new boot) and gets every uncollected text again.

**Clear** (I-160) drops the group's kept texts. A factory reset erases them with `ot_state`.

**Residual cases**
- A flash failure after the receive window moved, but before the record was written, loses that one text. It is counted in `storage_errors`, and the kept inbox stops until restart.
- A text the phone read, but whose collection had not reached the board before a restart (the next read carries `after`), is handed out again. The app should drop a repeat of the same group, sender and number (see "What the app needs").

## Part 2: the sender keeps and retries (built, OT-0618)

**Storage** (`GroupKeptOutbox`, `firmware/components/delivery`)
- In `ot_state`, namespace `ot_group_out`, keys `o00` to `o23`, one 176-byte record per sent text.
- A record holds:
  - the plaintext group frame (95 bytes) the pair channel sends;
  - for each recipient (at most 5), its pair position, the first 8 bytes of its public key, and its state: waiting, delivered or failed;
  - the text's order and its age in board running time.
- Bounds (D-377, owner-confirmed): **24 kept texts** on the board, at most **8 per group**, for **24 hours of board running time**. The board has no reliable clock while off, so time it is switched off does not count. The age is saved with each change, so time since the last change before a power cut is not counted either.
- When a group already has 8, or the board 24, the oldest text whose recipients all answered goes first, otherwise the oldest regular one ([urgent texts](#need-assistance-goes-first-d-481-ot-0732) stay); that eviction is counted (`texts_evicted`). A copy of the evicted text already in flight on a pair still finishes its own retries.

**Sending**
- A text is stored before its first copy goes. A text the board cannot store is not sent now. The phone gets "uncertain", because the store may still hold it and a restart would then send it ([answers](GROUP_PAIRWISE_V1.md)). A restart reads the kept texts back, and each waiting one goes once.
- A text round a member leaves unanswered (the pair channel's own retries ran out) no longer marks it failed. That member's texts wait until it is heard again: any authentic frame or ACK from it (`heard_at`). Then its waiting texts go again, an urgent one first, then oldest first, one in flight per pair, as before. A new text to that member is one more try at once.
- **Timed tries (I-533, OT-0676).** A member that is near but has nothing to send is never heard, so waiting for that alone could take hours. The first waiting text therefore also goes again on a timer:
  - 1, 2 and 5 minutes after each unanswered round, then every 10 minutes, or every 30 minutes once the member has been silent for 10 minutes (the D-313 rate for positions);
  - one text per round, at most 4 frames in about 20 s. Its ACK counts as hearing the member, and the other waiting texts follow;
  - "Need assistance" goes again every 30 seconds while the member was heard in the last 10 minutes (OT-0769);
  - one timed round at a time on the whole board, and none for 30 s after an unanswered one. So silent members use at most one of the three open links;
  - being heard, or a new text to that member, starts the short waits again. A restart does too: each waiting text's member gets one try at once.
- Each resend is a new Packet-v1 DATA over the pair. The group message number is unchanged, so the receiver's window de-duplicates it.
- A recipient stops counting (failed) when its pair ends or is replaced, or when the pair at its position names another peer after a restart. Clear and Stop Trust drop the group's kept texts (`forget_outbound`).
- **Member list (OT-0769).** The administrator's board no longer sends the member list again after every unanswered text. When it does is in [Waiting for the channel](../protocol/AIR_ACCESS_V1.md#member-list).
- A text waiting only for members not heard since their last unanswered round is not "work" (`has_work`) until its next timed try is due.

**Delivery line:** "delivered n of m". A member that has not confirmed shows as waiting (not delivered, not failed) until 24 h of running time pass; then it shows as failed. An evicted text is no longer known to the board: the delivery answer for its number is "missing", which the app shows as not delivered.

## Part 3: gap check (built, OT-0618)

**Asking**
- New member-message kinds over the pair: **8, "want"** and **9, "gone"**. Each is the kind and a message number (5 bytes). Kind 7 is the leave (D-337). The pair names the group and both members.
- A receiver whose window for a sender shows missing numbers asks that sender for them:
  - the newest 8 missing numbers are tracked per member;
  - each number is asked for at most once per 10 minutes;
  - asks go only to a member heard (an authentic frame or ACK) within the last 10 minutes.
- Asks go after the roster and texts and before positions, one frame in flight per pair as before. A number that arrives is no longer asked for.
- The window starts at the first number seen from that member, so earlier numbers (from before this board joined) never count.

**Answering**
- If the sender still keeps the text for that member, it goes again (`resent_on_want`). This includes a recipient that stopped counting when its pair ended and that the same member's pair now holds again.
- Otherwise (evicted, given up after 24 h, never sent to that member, or already confirmed) the sender answers "gone" once. The receiver then never asks for that number again on this boot, and it no longer counts as coming. After a restart it may ask once more and get "gone" again.

**Telling the phone**
- New companion operation **Group Coming (18)**. Its command is the group, like Group Pairs.
- The result has the Group Pairs layout (every other member, in roster order). Each entry's last byte is the count of that member's numbers this board still expects (missing and not answered "gone", at most 255) instead of the pair state.
- A member with no pair counts 0.

**Counters:** `wants_sent`, `wants_received`, `resent_on_want`, `gone_sent`, `gone_received`.

## Need assistance goes first (D-481, OT-0732)

A group text that is exactly "Need assistance" is urgent. The board reads this from the text itself, also from kept texts after a restart, so no record and no link changed. The app's alert uses the same words. A person who types exactly these words gets the same treatment.

**Sending**
- To each member who misses texts, a waiting urgent text goes before the older ones; several go oldest first. A frame already in flight finishes first.
- It passes an older text only while that text is less than 32 numbers behind it. A receiver never shows a text further back, so such an older text goes first.

**Keeping**
- When a group has 8 texts, or the board 24, the oldest answered text makes room first, then the oldest regular one.
- An urgent text somebody still misses makes room only for another urgent text, the oldest first.
- When only such texts are left, a regular text is not taken: the phone gets "stale": not taken, it may be sent again. It uses no number, so it leaves no gap. The counter is `texts_no_place`.

**Receiving**
- The window takes numbers in any order, so every passed text is still shown once. Texts are shown in the order they arrive.
- An urgent text does not count the texts it passed as missing. The next regular text counts the numbers before it that no regular text told about yet. Otherwise a sender goes oldest first, so those numbers are not coming any more.
- Numbers that an urgent text puts 32 or more behind can never be shown. It tells those itself.
- **A lost text with no later regular text is not told on any message.** It counts as "still coming" until the sender answers "gone".
- The passed texts follow within seconds, so the receiver asks for missing numbers only 2 minutes after an urgent text, or as soon as a regular text shows that some are lost.

**Older firmware on the receiving board:** every text is still shown once, but the urgent text says "3 earlier messages from this person didn't arrive." for the texts it passed, and that line stays. The board also asks for those numbers at once.

## Relaying later

Two things keep relaying (and server catch-up) open without a format break:
- Message numbers are per sender per group, and every copy carries the sender's number.
- Content kinds 7 (leave), 8 ("want") and 9 ("gone") are taken; kind **10** is reserved for a relayed text. Nothing sends or accepts it yet.

A relayed text needs to prove who wrote it, because the relay re-encrypts it for the next member. So kind 10 will carry the original author's Ed25519 signature over (group id, author key, number, text). That signature is 64 bytes and does not fit beside an 80-byte text in one 103-byte Packet-v1 plaintext. Kind 10 therefore travels as a two-frame pair (text, then signature) over the relay's pair. When relaying is built, senders also sign each text at send time and keep the signature with the kept copy (part 2).

## Security notes

- **No new trust.** Every kept or resent text came over an authenticated pair. The kept inbox stores only texts that passed admission (roster member, pair, roster version and digest), and nothing kept is used as authority.
- **Storage contents.**
  - Kept texts are plaintext in `ot_state`. On production boards, NVS encryption covers them (A11 step 2). On open bench boards they are readable by anyone with the board, as all of `ot_state` is today.
  - A collected text is erased; only its serial survives.
- **Flooding.**
  - A member can fill the 16 kept slots only with texts the owner has not collected; further texts are refused and retried, never dropped silently.
  - The sender bounds (24 texts, 8 per group, 24 h) cap what one board can make another hold.
  - Timed tries to a member that never answers settle at one round (at most 4 frames) per 30 minutes, however many texts wait for it, and end after 24 h with the texts.
  - "want" is limited to once per number per 10 minutes and to members heard recently. A sender queues at most 4 "gone" answers per pair and drops further ones (the member asks again later).
- **Replay.** Resends are new Packet-v1 frames with fresh counters. The group number de-duplicates them, and the conflict rule still flags reuse of a number with different content.
- **Removed members.** A removed member's texts are refused by the roster check. The sender stops keeping copies for them.

## What the app needs

- **Now (part 1):**
  - Drop an incoming group text that repeats a group, sender and number already shown.
  - Treat a text received again after a board restart as old news (it already does, "catching up").
- **Part 2 (built):** the delivery line counts waiting members as waiting (delivered and failed both short of the total) until the board says "failed" (24 h) or the number is "missing" (evicted).
- **Part 3 (built):** read Group Coming (operation 18) and show "N from <member> still coming" where the count is above 0.
