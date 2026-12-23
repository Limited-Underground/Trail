# Group text delivery: keep, retry and gap check (D-377)

**Status:** design 2026-12-22. Part 1 is built (OT-0617, closes I-465). Parts 2 and 3 are designed here and come next. Owner decision D-377 (2026-12-22) replaces D-260 part 3 ("a text that failed is not sent again"). It belongs with [GROUP_PAIRWISE_V1.md](GROUP_PAIRWISE_V1.md), "Group messages".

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
- When a group already has 8, or the board 24, the oldest text whose recipients all answered goes first, otherwise the oldest; that eviction is counted (`texts_evicted`). A copy of the evicted text already in flight on a pair still finishes its own retries.

**Sending**
- A text is stored before its first copy goes. A text the board cannot store is not sent (the phone gets "uncertain" and may try again). A restart reads the kept texts back, and each waiting one goes once.
- A text round a member leaves unanswered (the pair channel's own retries ran out) no longer marks it failed. That member's texts wait until it is heard again: any authentic frame or ACK from it (`heard_at`). Then its waiting texts go again, oldest first, one in flight per pair, as before. A new text to that member is one more try at once.
- Each resend is a new Packet-v1 DATA over the pair. The group message number is unchanged, so the receiver's window de-duplicates it.
- A recipient stops counting (failed) when its pair ends or is replaced, or when the pair at its position names another peer after a restart. Clear and Stop Trust drop the group's kept texts (`forget_outbound`).
- A text waiting only for members not heard since their last unanswered round is not "work" (`has_work`).

**Delivery line:** "delivered n of m". A member that has not confirmed shows as waiting (not delivered, not failed) until 24 h of running time pass; then it shows as failed. An evicted text is no longer known to the board: the delivery answer for its number is "missing", which the app shows as not delivered.

## Part 3: gap check (next PR)

**Asking**
- New member-message content kind **7, "want"**: group header plus sender number. It is sent over the pair to the sender when the receiver's window shows a missing number.
- The receiver asks at most once per number per 10 minutes, and only from a member it can hear.
- The sender answers by queuing that text again if it is still kept. Otherwise it answers kind **8, "gone"** with the number, and the receiver stops counting it as coming.

**Telling the phone**
- The group read answer gains, per sender, the count of numbers still coming: missing, asked for, and not answered "gone".
- New companion protocol field; the app needs to show it.

## Relaying later

Two things keep relaying (and server catch-up) open without a format break:
- Message numbers are per sender per group, and every copy carries the sender's number.
- Content kinds 7 and 8 are taken now; kind **9** is reserved for a relayed text.

A relayed text needs to prove who wrote it, because the relay re-encrypts it for the next member. So kind 9 will carry the original author's Ed25519 signature over (group id, author key, number, text). That signature is 64 bytes and does not fit beside an 80-byte text in one 103-byte Packet-v1 plaintext. Kind 9 therefore travels as a two-frame pair (text, then signature) over the relay's pair. When relaying is built, senders also sign each text at send time and keep the signature with the kept copy (part 2).

## Security notes

- **No new trust.** Every kept or resent text came over an authenticated pair. The kept inbox stores only texts that passed admission (roster member, pair, roster version and digest), and nothing kept is used as authority.
- **Storage contents.**
  - Kept texts are plaintext in `ot_state`. On production boards, NVS encryption covers them (A11 step 2). On open bench boards they are readable by anyone with the board, as all of `ot_state` is today.
  - A collected text is erased; only its serial survives.
- **Flooding.**
  - A member can fill the 16 kept slots only with texts the owner has not collected; further texts are refused and retried, never dropped silently.
  - The sender bounds (24 texts, 8 per group, 24 h) cap what one board can make another hold.
  - "want" is rate-limited per number.
- **Replay.** Resends are new Packet-v1 frames with fresh counters. The group number de-duplicates them, and the conflict rule still flags reuse of a number with different content.
- **Removed members.** A removed member's texts are refused by the roster check. The sender stops keeping copies for them.

## What the app needs

- **Now (part 1):**
  - Drop an incoming group text that repeats a group, sender and number already shown.
  - Treat a text received again after a board restart as old news (it already does, "catching up").
- **Part 2 (built):** the delivery line counts waiting members as waiting (delivered and failed both short of the total) until the board says "failed" (24 h) or the number is "missing" (evicted).
- **Part 3:** show "N from <member> still coming" from the new group read field.
