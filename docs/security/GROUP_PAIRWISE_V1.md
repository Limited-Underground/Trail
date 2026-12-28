# Trail V1 group design: pairwise delivery

Status: design proposal, revision 2, 2026-11-12. The owner chose the direction
(workspace decisions D-057, D-058) and the answers to the independent security
review (D-059, D-060). This revision adds the ten changes that review required
and the fixes from its re-review (see
[Review record](#review-record)). Implementation order step 1 (the roster) is
implemented on the host; see
[`group_roster.hpp`](../../firmware/components/identity/include/opentrail/group_roster.hpp).
Step 2 (the group state as single authority, the signed binding, epochs and
interruption rules) is implemented on the host; see
[`group_pair.hpp`](../../firmware/components/identity/include/opentrail/group_pair.hpp).
I-159 runs it on the board with a key derivation and radio frames: see
[Introduced pairs on the board](#introduced-pairs-on-the-board-i-159).
Groups run on the boards since then: joining by QR code, member messages,
positions, leaving, removal and ending a group, with the
[protected companion commands](#protected-companion-commands) for the phone.
Where an early section differs from [Group messages](#group-messages) or the
board sections below, those are current. The Heltec radio budget is at most
236 bytes per payload (D-137).

## Purpose

V1 requirement 4 asks for groups that people create, join and talk in. The
accepted security designs only cover two boards:
[OTSL0/v0](SECURE_LORA_KEY_TRANSPORT_V0.md) allows exactly two members with
pairwise unicast and no broadcast, and the accepted
[enrollment design](PRODUCT_ENROLLMENT_REKEY_DRAFT_V1.md) requires an in-person
fingerprint check for every pair. This document describes how groups of up to
six boards work on top of those pairs, and which accepted rules it changes.

Owner choices this design follows:

1. A group message is sent once to each other member over that pair's own
   protected link. There is no group key in V1. Groups have at most 6 members.
2. A new member pairs in person with the group admin only. The admin's board
   then vouches for member identities, and the other pairs set up their own
   keys without a confirmation step. Only the two boards of a pair hold its keys.
3. Removing or losing a member deletes only that member's pairs.
4. Groups that share location use fast radio settings (around SF7 at 125 kHz).
   A position goes every 5 minutes (D-288; the first design said 60 seconds).
5. Group pairs and outside-group conversation pairs rekey automatically after
   a reboot or recovery, with no confirmation step (D-059).
6. A board stops sending positions to a member it has not heard from with the
   current roster for 10 minutes (D-059).
7. No member taps to accept another: the admin-signed roster is the consent,
   and each board pairs with every member on it by itself (D-375, 2026-12-22,
   "Inside a group, users should not have to accept another user in order to
   exchange messages within the chat. If admin device is lost, that is
   irrelevant."; replaces D-059 part 4).
8. A board holds at most 4 groups and 8 outside-group conversations (D-059).
9. Group texts are at most 80 bytes, in one radio frame (D-059).
10. Rosters are the only group data that may be split across radio frames
    (D-060).

## What stays the same

- Every protected packet still goes from one board to exactly one other board,
  under keys only that pair holds. Each pair is an OTSL0 pair: two members,
  pairwise unicast, no relay, no server.
- Packet-v1 authenticated data already binds sender, recipient, group,
  epoch, direction and purpose ([host profile](PACKET-V1-HOST-PROFILE.md)).
  Group frames use it with new type values (see [Group messages](#group-messages)).
- The first pairing between two people (in person, full fingerprints, matching
  transcript code, local confirmation on both boards) is unchanged. In a group
  it is used once, between the admin and each new member.
- Traffic keys are never kept across a restart (enrollment design, "Rekey,
  restart and reconciliation"). This design does not change that; it adds an
  automatic way to get new keys (see [Restart and rekey](#restart-and-rekey)).
- Phones never hold LoRa keys and cannot vouch for anyone.
- Factory reset erases all group, roster and pair records.

## What changes in the accepted documents

| Accepted rule | Change |
|---|---|
| Enrollment: verification "is scoped to one pair and attempt, not a general certificate authority". | A group admin's roster can vouch for identities inside that group only. That trust is used only for pairs inside the same group; it never shortens or replaces the in-person check for an outside-group conversation, and never carries to another group, even if the same key is in both rosters. |
| Enrollment: "Remote unattended first enrollment is excluded." | Introduced pairs (two non-admin members of one group) are set up remotely from the admin-signed roster, with no tap on either board (D-375; see [Joining](#joining)). This is the only exception. |
| Enrollment: a routine rekey needs a new invitation and a local transcript confirmation. | For every V1 pair (group pairs and outside-group conversation pairs) a rekey is automatic: no invitation, no confirmation. All other rekey rules stay. |
| [Group lifecycle v0](GROUP_LIFECYCLE_V0.md): shared "current group material", 16-member rosters, repeater role, administrator promotion, whole-group epoch advance on revocation. | Superseded for V1 groups, except the rules listed in [What remains from group lifecycle v0](#what-remains-from-group-lifecycle-v0). |

## Naming a group

A group is named everywhere (records, roster, key derivation, the app) by the
pair **(admin full fingerprint, group ID)**. The group ID is 64 random bits
chosen by the admin's board. Two admins choosing the same ID, by chance or on
purpose, still give two different groups, and one can never overwrite or match
the other's records or pairs. Where Packet-v1 carries only the 64-bit group
ID, the pair session is bound to the full group name by its handshake (see
[Introduced pairs](#introduced-pairs)).

## Roles and limits

- **Admin**: the group's creator (V1 requirement 6). The admin adds and
  removes members, sets the location rule, and signs the roster. V1 has one
  admin per group. The app labels every group **single-admin risk** and says
  what happens if the admin's board is lost (see
  [Lost, stolen or reset boards](#lost-stolen-or-reset-boards)).
- **Member**: sends and receives group messages.
- At most **6** current members including the admin, so at most 15 pairs per
  group. A seventh join is refused.
- Per board: at most **4 groups** and **8 outside-group conversations**, so at
  most 28 pairs. A new group or conversation at the limit is refused with an
  explanation.

## The roster

The roster is the admin board's signed list of who is in the group. Every
member keeps the newest roster it has accepted, stored durably.

Contents:

- version label and signature purpose (domain separation from every other
  signature);
- group name: admin full fingerprint and group ID;
- roster version (32-bit, starts at 1, exactly one higher than the previous
  roster);
- digest of the previous roster (all zero for version 1), so rosters form a
  chain;
- each member's identity public key, alias, role and the roster version in
  which the member was added (the fingerprint is recomputed from the key, not
  carried);
- the location rule (off / preferred / required, requirement 6);
- the group's display name (format 2, I-158; may be empty);
- signature by the admin's identity signing key.

The **roster digest** is a hash over the complete signed roster. It, not the
version number alone, identifies a roster.

### Display name and member names (I-158)

Format 2 of the signed roster (`group_roster.hpp`) adds what people see:

| Field | Rule |
|---|---|
| Display name | 0 to 47 bytes of UTF-8 display text (no control characters). 47 bytes is the Invite label limit, so the roster's name can always be the invitation's label. The person types it at Create. |
| Member alias | 1 to 32 bytes (was 16). The admin board uses its own public name (`ot_public_v1`), cut to a whole character; `Admin` when none is set. A joiner's alias is the public name its board signed into its QR admission frame; `Member N` when it sent none, the name is not usable, or another member already uses it. |
| Flags | One byte, reserved, must be 0 (kept for the group-ended mark). |

Body layout: magic, format `2`, group ID, roster version, previous digest,
location rule, flags, name length, name, member count, members. Format 1
rosters (no flags or name, aliases up to 16 bytes) still decode and keep their
exact bytes and digest; any successor is written in format 2 with the same
aliases. The largest roster is 584 bytes (was 439). Both the display name and
the aliases are presentation only: identity is always the key and fingerprint.
A changed name changes the signed bytes, so nobody but the admin can change it.
The durable record (`ot_group_rost`, now `OTR2`, 1,123 bytes) still reads a
record an older build wrote (`OTR1`, 978 bytes): the board's storage admits
that size in this namespace, and the next change writes the new record.

### Admin rules

- A member can be **added** only from a completed in-person enrollment on the
  admin board itself: a typed local receipt from the accepted first-pairing
  flow for this group. A phone request or a radio message can never add an
  identity. Each new roster adds at most one member.
- A member can be removed on the admin's request from the phone, confirmed on
  the admin board.
- The admin board signs a new roster once, stores the exact signed roster
  durably and reads it back, and only then sends it. After a power cut it
  resends those stored bytes; it never signs a different roster with the same
  version.

### Member acceptance rules

A board accepts a roster only if all of these hold:

- signed by the admin identity this board verified in person when it joined;
- same group name;
- version higher than the newest accepted. When it is exactly one higher, its
  previous-roster digest must continue the chain from the roster this board
  holds. A board that missed versions accepts a higher, admin-signed roster
  across the gap (no old rosters are stored or fetched); the admin signature is
  the authority, and forks are caught by the full-digest comparisons below;
- fingerprints are recomputed from the listed public keys, and each member's
  "added in" version is not higher than the roster's own version;
- at most 6 members, no duplicate identities or aliases;
- the board's own identity is listed, unless the roster removes it (then the
  board leaves the group).

**Roster conflict.** If a board sees the same version with a different digest,
or a roster that does not continue its chain, it shows "roster conflict" (or
"admin out of step"), keeps its current roster, and accepts no roster changes
for that group until its user acts (keep current, or leave the group). This
detects an admin board that signed two rosters or was restored from an old
image. Preventing such a restore is outside V1 (OTSL0 makes no rollback-proof
claim); detecting it is required. The full roster digest is compared in every
introduced-pair handshake, rekey and roster transfer; the 4-byte digest prefix
in group frames and acknowledgements is only an early warning, since a holder
of the admin key could make two rosters with the same prefix.

What a board can detect by itself: it remembers the versions and digests it has
seen (each roster it held and that roster's previous-roster digest, a bounded
recent window), and treats any admin-signed roster that contradicts them, older
or newer, as a roster conflict. A fork whose branch point lies only in versions
the board never saw (for example a policy change, or an addition removed again,
in rosters it missed) cannot be told apart from a legitimate history by the
offered roster alone; it is caught as soon as the board sees a roster or a peer's
full digest from the other branch for a version it knows. A conflict the user
dismissed with "keep current" is remembered, so an exact replay of that roster
does not block the group again; a different conflicting roster still does.
A board joining the group accepts no roster older than the one its confirmed
join produced.

Every roster change is shown on every member board as an event. A known
person's key changing is shown as "removed, and a different device added",
never as the same person. Names and aliases stay presentation only; the app
shows each member's fingerprint, and flags when a name matches a different
device in another group.

Because rosters are signed, any member may pass one on. Fetch requests are
limited to once per version per peer, and only roster members get an answer.

## Creating a group

The creator's board makes a group record: a new random group ID, roster
version 1 listing only the creator as admin, and the chosen location rule.
Nothing is sent over the radio.

## Joining

1. **In person with the admin.** The admin creates an invitation for this
   group, and the two boards run the accepted first pairing (fingerprints,
   possession proofs, invitation, transcript code, local confirmation on both
   boards). The invitation and the transcript summary both people confirm show
   the group name, the joining role and the group's location rule.
2. **New roster.** The admin board publishes roster N+1 with the joiner added
   (using the receipt from step 1) and sends it to every member, including the
   joiner, as described in [Roster delivery](#roster-delivery).
3. **No member accepts (D-375).** Each existing member's board takes the new
   member from the admin-signed roster by itself: it records the acceptance
   that the roster owner needs, with no tap and no "waiting for your OK".
   (D-059 part 4 had asked each member for one tap.)
4. **Introduced pairs.** The new member and each existing member run the
   introduced-pair handshake below.
5. **Fully joined.** The joiner is fully joined when it has an active pair
   with every other member. Until then the app shows, per member, whether the
   pair is ready, waiting for acceptance or failed, and messages reach only
   members with an active pair.

### Introduced pairs

An introduced pair is set up by a pairwise handshake that both long-term
identities sign, under its own signature domain ("introduced pair"). The
signed binding covers:

- the group name (admin fingerprint and group ID);
- the digest of the roster each side used (both must be the same roster);
- both full identity fingerprints and their ordered roles;
- both fresh session (ephemeral) public keys;
- fresh challenges from both sides and both boards' boot tokens;
- a lifetime of at most 60 seconds, enforced by each board on its own clock
  (D-073; see [Restart and rekey](#restart-and-rekey)).

This follows the accepted first pairing, where both identities sign an
invitation that pins both fresh session keys. Signatures over fresh values are
the possession proof; an old handshake cannot be replayed into a new one.

Only the roster verifier can produce the **typed introduced-pair authority**
that lets this handshake activate a pair: an object that names the exact
roster digest and both identities, and that stands in for the fingerprint
review and local confirmation of the first pairing. It is a separate path, not
a "skip confirmation" option on the first-pairing path.

**Who starts.** For the first introduced handshake, the more recently added
member (by its "added in" roster version) starts; each roster adds at most one
member, so there is never a tie. For rekeys and recovery, on every pair
including outside-group pairs, either side may start; if both start at once,
the order in [Restart and rekey](#restart-and-rekey) decides which attempt
continues (an expired start does not count, an introduced pair start beats a
rekey, then the higher epoch, then the lower fingerprint). A responder answers only an initiator listed in its own newest
roster; if the initiator's roster is newer, the responder fetches it first.

Activation uses the accepted durable steps (pending record, read back,
activation intent, peer activation). Handshake answers are rate-limited per
peer.

## Restart and rekey

Traffic keys exist only in memory and are never restored after a restart. After
every reboot, battery swap or recovery, each of the board's pairs needs a new
key before it can carry traffic.

For every V1 pair (introduced pairs, each member's in-person pair with the
admin, and outside-group conversation pairs) the rekey is **automatic**:

- same two identities (and, for group pairs, both still on the current roster);
- exactly epoch+1, as made precise below (D-072); zero, larger skips and wrap
  are refused;
- fresh possession proof and the binding above. It replaces the invitation the
  accepted rekey used and gives the same freshness: fresh session keys, fresh
  challenges from both sides, boot tokens and a deadline. Group pairs bind the
  group name and current roster digest; outside-group pairs bind their
  conversation name (below);
- the accepted durable states PREPARED, ACTIVATION_POSSIBLE and
  ACTIVE_COMMITTED.

**Replay protection.** A rekey start alone changes nothing. The board that did
not restart keeps its working pair until the new handshake has proved fresh
values from both sides (its own fresh challenge signed back by the peer); only
then does it retire the old keys. Rekey starts are rate-limited per peer. A
replayed old start therefore cannot freeze a working pair. The board that
restarted has no keys and sends nothing on that pair until the rekey
completes.

**Outside-group conversations** are named by both full fingerprints and a
conversation ID fixed at their in-person first pairing. That name is bound
into every rekey and into the pair's Packet-v1 context, so an outside-group
pair and a group pair between the same two people are never confused.

**One group state per group.** On each board a single group state holds the
roster and the record of every introduced pair together; it cannot be copied
or moved, and every setup, rekey, activation and commit goes through it. It
alone can issue a verified binding. Each pair record is bound to the group name, both
identities and both members' "added in" versions: applying a roster that removes
or re-adds a member ends that record, so a re-added member needs a new first
pairing and a new acceptance (made by the board itself since D-375). Applying any new roster drops attempts made
under the old one; a binding in ACTIVATION_POSSIBLE cannot commit under a
changed roster. The group state signs only with this board's own identity, takes
challenges only from the board's random source, answers only starts whose
signature it has verified (roster version hints included), keeps up to three
pending answers, budgets new answers and repeated replies, and activates and
commits only the exact binding it verified. A binding is named by an id that is
unique across every group on the board until it restarts, so a call kept from
an earlier membership or another group cannot select a different binding.

Pending answers: a start for the same epoch never displaces an answer that is
still within its time limit (all slots full means "try again later"). Accepting
a start for a higher epoch drops the answers for lower epochs, which can no
longer finish; with a D-074 catch-up this includes an answer whose confirm was
delayed, and that confirm then fails.

A pair step cannot be interrupted by its own callbacks: it refuses roster
changes and nested pair steps while it runs, the group state cannot be moved
away under it, and it copies the incoming message first, so a callback that
changes the caller's copy changes nothing that is verified, signed or issued.

Cancel retires the own start and the pending answers. A roster conflict drops
the own start, the pending answers and a binding not yet in
ACTIVATION_POSSIBLE; none of these resume after "keep current". A binding in
ACTIVATION_POSSIBLE is held through the conflict: it cannot commit while the
conflict lasts, and may commit once the board keeps the same roster it names.
Stopping trust ends every pair record.

**Activation intent.** ACTIVATION_POSSIBLE is never retired by a start alone,
however authentic: it stays until a new binding for the pair verifies, or until
restart, where it is retired and never resumed. A board holding it may start a
rekey itself, so two uncertain boards always reach a fresh epoch. Once a
D-074 catch-up shows that the peer used a later epoch, the older binding can
no longer commit; the intent stays only so the board knows to recover.

**Epoch numbers (owner decision D-072).** An epoch counts as used only when a
board has verified the complete binding signed by both boards. A start that is
lost uses up nothing; the retry reuses the number with fresh values. A board
proposes one above its highest used epoch and accepts that number, or one past it
to catch up with a peer that used one this board missed (the peer verified the
binding, this board never saw the confirm). A start signed by the peer at one
past the next number counts as proof that the peer used the number between
(owner decision D-074), so the answering board records that number as used at
once; the gap therefore never grows beyond one, however many confirms are lost.
Only that peer can make such a claim, so a dishonest member can only burn
numbers on its own pair with this board. At the last epoch the pair is exhausted and
must be set up again from a new roster entry. When two starts cross, an expired
own start does not count, an introduced pair start beats a rekey (its sender has
no history and would refuse the rekey), and otherwise the higher epoch wins, then
the lower fingerprint; the loser drops its own unanswered start, which used
nothing, and answers.

**Time limit (owner decision D-073).** Clocks of two boards are never compared.
The starting board allows 60 seconds from sending its start; the answering board
allows 60 seconds from receiving it. The worst-case total is 120 seconds.

**First pairing or rekey after an interruption.** A board starts an introduced
pair until it has history for this membership (it signed a binding over the
peer's verified part), then rekeys. A responder answers an introduced pair start
whenever the acceptance and role order hold, and a rekey only with that history.
Two boards left in different states by an interruption therefore always reach a
fresh epoch.

Triggers: boot and recovery (D-059). Any other trigger, such as a counter
domain running out, is a separate decision. Both boards must be in radio range
at the same time. After a reboot a board may need up to 28 rekeys (4 groups
and 8 conversations); they are staggered and rate-limited. The app shows each
pair as "reconnecting" until it is ready; messages to that member wait or
report undelivered.

For the outside-group conversation design (OT-0309 to OT-0311): add a local
"end conversation" that deletes the pair and refuses that identity's later
rekeys, and show "reconnected with X" after each automatic rekey, so a
conversation with a stolen board can be ended.

## Recovery of interrupted pairs

A pair whose setup or rekey was interrupted (left in PREPARED,
ACTIVATION_POSSIBLE or an uncertain state) is **never resumed**. On the next
contact, both boards retire that attempt and run a fresh handshake at the next
epoch. This is the comparison step from the
[recovery design](ENROLLMENT_CANDIDATE_RECOVERY_V1.md), started automatically
instead of by a local request on both boards. Old traffic keys are never
reused, and a pair is never assumed active because one side was.

## Group messages

Each group message is sent as one Packet-v1 frame per other member, over that
member's pair.

**Content kinds.** On the air a group frame is an ordinary Packet-v1 DATA frame
(type 1) or acknowledgement (type 2). The first byte inside the encrypted DATA
says what it carries. These are the kinds in the code
(`group_member_messenger.hpp`, `group_member_leave.hpp`):

| Kind | Purpose |
|---|---|
| 3 | group text (quick messages are texts too) |
| 4 | kept for a group quick status; not used |
| 5 | group position, or "stopped" |
| 6 | roster piece |
| 7 | leave (D-337) |
| 8 | "want": asks the sender for a missing text number (D-377) |
| 9 | "gone": the sender no longer keeps that text (D-377) |
| 10 | reserved for a [relayed text](GROUP_DELIVERY_V1.md#relaying-later); not built |
| 11 to 14 | reserved for [direct messages with a server](SERVER_DIRECT_MESSAGES_V1.md) (11 to 13) and the request between two members (14); not built |

The first design had 7 as roster fetch, 8 as leave and 9 as group closed. The
roster is sent without being fetched, and a group ends with a last roster
(kind 6), so those two were never built. A new kind takes the next free number.

**Group frame header** (14 bytes, replaces the 8-byte OTXT envelope for group
text):

| Bytes | Field |
|---|---|
| 1 | format version |
| 1 | body length |
| 4 | roster version the sender used |
| 4 | first 4 bytes of that roster's digest (detects disagreement; not used for authentication) |
| 4 | sender's group message number |

**Size.** A frame is at most 163 bytes; Packet-v1 uses 60, leaving 103 plaintext
bytes. A group text uses at most 95 of them: the kind byte, the 14-byte group
header and **80 bytes** of text (UTF-8, same text rules as OTXT v1). The first
design counted with a 154-byte frame, which is where the 80 comes from. Group texts are
limited to 80 bytes and are never split across frames. If the radio settings
change the MTU, this limit must be recomputed.

**Message numbers.** A sender's group message numbers never repeat, including
after a reboot: each is reserved durably before it is used, so a reboot
leaves no gap (I-211). A receiver that sees the same sender and number with different content
treats it as a conflict and shows it.

**Acknowledgements** on group pairs carry the receiver's roster version and
digest prefix, so a sender learns of a newer roster the first time any
up-to-date member acknowledges anything. Today the Packet-v1 profile fixes an
acknowledgement at exactly 8 plaintext bytes (the acknowledged counter), so
the first design proposed 16-byte acknowledgements for group pairs. That was not
built: group pairs use the same 8-byte acknowledgement, and the admin sends each
new roster to every member by itself.

Receivers:

- accept only from members on their newest roster with an active pair;
- hold back a frame that names a newer roster (fetch it first), and treat the
  same roster version with a different digest prefix as a disagreement (fetch
  and offer it); a frame naming an older roster is accepted and the sender is
  offered the newer one;
- show each message once (by sender and message number), with gaps visible: a
  late arrival fills its gap. Each sender's last 32 numbers are remembered;
  anything older is not shown;
- show the same sender and number with different content as a conflict (the
  comparison uses a non-cryptographic checksum; Packet-v1 already
  authenticates the frame);
- refuse group positions when the location rule is off.

Integers in the group header are big-endian. Group text bodies are strict
UTF-8, 1 to 80 bytes.

Senders keep delivery state per member ("delivered to 4 of 5") for up to 24
sent texts, 8 per group. When a new text needs room, the oldest one whose
recipients all answered is dropped first, otherwise the oldest. "Need assistance" goes before older texts and gives its place
only to another one ([GROUP_DELIVERY_V1.md](GROUP_DELIVERY_V1.md#need-assistance-goes-first-d-481-ot-0732)).
A member removed from the roster stops counting. There is
no relaying.

**Delivery (D-377, [GROUP_DELIVERY_V1.md](GROUP_DELIVERY_V1.md)).** A receiving
board keeps each group text in storage before it acknowledges it, until the
owner's phone collects it. A sender keeps unconfirmed copies for 24 hours and
sends them again, and a receiver asks for missing numbers. All of it is built and
replaces D-260 part 3 below.

## Roster delivery

**Fragmented transfer (D-060).** A 6-member roster is at most 584 bytes
(format 2: display name and 32-byte aliases; the per-member fingerprints are
recomputed on receipt), so it does not fit in one 94-byte frame. Roster
transfer (type 6) is the only group frame that may be split: it uses the
Packet-v1 fragment fields (index and count, authenticated, at most 16
fragments, every non-final fragment full), so a 6-member roster is at most 7
fragments at the 154-byte MTU (5 for a format-1 roster). Each fragment uses a fresh durable counter, as
the profile requires. The receiver reassembles with the bounded
[protected reassembler](../protocol/PROTECTED_REASSEMBLY_V0.md): one roster in
flight per direction per peer, a timeout that discards incomplete state, and
rejection of inconsistent counts, indices or message metadata. The roster is
checked (signature, chain, limits) only after it is complete; a partial roster
is never used. Group texts, statuses and positions stay one frame.

The admin board sends each new roster over every remaining pair and retries
until each member acknowledges it. The admin's app shows progress, for example
"removal reached 3 of 4". Members also receive rosters from each other (see
[The roster](#the-roster)).

## Leaving and removal

- **Removal.** The admin board publishes a roster without the member and
  delivers it as above. Every member that accepts it first stores the roster,
  then deletes its pair with the removed member and refuses later traffic from
  it. On boot, any pair whose peer is not on the stored roster is treated as
  retired. The admin also tells the removed member, then deletes that pair.
- **Leaving.** The member's board sends a leave request (kind 7) to the admin
  and to the members it can reach, and deletes all its pairs in that group.
  Others show "left (not yet confirmed by admin)" until the admin publishes a
  roster without it.
- **Stop trusting the group.** Any member can do this locally at any time: its
  board deletes all its pairs in that group and refuses all later rosters from
  that admin.
- **Admin leaving or deleting the group** sends a signed "group closed"
  statement to every member; members delete the group on receiving it.
  Built as the "group ended" roster (I-158, D-231): the admin signs one last
  roster version with the same members and flag bit 0 set, so it gets the same
  signature, chain and conflict checks as any roster and travels as a roster
  transfer (kind 6). Nothing can follow it. A board that
  accepts it holds the group as **ended**: no group traffic or positions, its
  pairs retired, later rosters refused. The admin board keeps it and resends it
  over each member's pair whenever it hears that member, until the member
  confirms; the app shows progress ("Ending, reached 3 of 5"), and Stop trust
  on the ended group stops the resending and wipes the pair keys. A member
  confirms first, then wipes its pair keys. Members do not pass it on to each
  other (they hold no pairs with each other yet). Built (OT-0474): F8's group
  pair channel delivers the ended roster like any roster and the member's ACK
  stops the resending; a member board keeps it for a group it holds (a repeat
  counts as a duplicate), sends and takes no text or position after it (a
  "stopped" still goes), and keeps its pair keys until Clear (Forget). Not yet
  built: the per-member progress on the admin's phone, and wiping a member's
  pair keys on receipt.
- **Silent members.** A board stops sending positions to a member it has not
  heard from with the current roster for **10 minutes** at the normal interval,
  sends one every 30 minutes instead (D-313), and returns to the normal interval
  when it hears from that member with the current roster.
- Other pairs are not touched: the removed member never held their keys.

The app says plainly that a removed board can keep receiving from boards that
have not yet updated, and that nothing already received can be taken back.

## Lost, stolen or reset boards

- A member's board that is factory reset has a new identity. To rejoin it
  pairs in person with the admin again; the admin removes the old identity.
- If the admin's board is lost or reset, nobody can change the roster. Members
  can keep messaging with the current roster. V1 recovery is to create a new
  group; there is no second admin.
- If the admin's board is **stolen**, whoever holds it holds the admin signing
  key. Protections: additions need the admin board's own in-person enrollment
  receipt (a thief must enroll a device in person on the stolen board); every
  roster change is shown on every board; and any member can stop trusting the
  group. Members should do that as soon as they learn the admin board is lost.
  Since D-375 members no longer tap to accept a new member, so a thief who
  enrolls a device in person on the stolen board reaches every member's chat
  without a further step; the owner accepted this ("If admin device is lost,
  that is irrelevant.").

## Storage

Estimated per pair, in the current two-slot stores: identity binding and
evidence about 380 bytes, membership 128, four counter and replay stores 128
each, plus activation and session generation: about 1.5 KB. At 28 pairs that is
about 40-45 KB, plus about 0.6 KB per group roster in two slots. This fits the
1 MB `ot_state` partition of the evaluation layout, not the 12 KB ordinary NVS.

Required before OT-0305:

- an indexed per-pair layout keyed by (group name, peer) in `ot_state`, keeping
  each store's write and read-back order (today each store holds one pair);
- roster first, then pair changes, so an interrupted removal is safe;
- durable group message number reservations;
- a flash-wear check: one group message uses 5 counter reservations, at one
  position per minute;
- factory reset covering every new namespace.

These figures are estimates from the evaluation stores, not measurements.

## Radio budget

From the I-005 airtime estimate (workspace review, 2026-11-12), one channel,
without acknowledgements or retries:

| Group | Settings | Positions every 60 s | Plus one text per member per minute |
|---|---|---|---|
| 6 members | SF7, 125 kHz | about 7% busy | about 20% busy |
| 6 members | SF9, 125 kHz | about 23% busy | about 64% busy |

So groups that share location need the faster settings and a position
interval of at least 60 seconds. Rekeys after a reboot add up to 28 handshakes
per board (staggered). The final radio settings, handshake and acknowledgement airtime,
and the US915 regulatory check remain open and belong to radio selection.

## What a misbehaving admin or member can do

- The admin can add an identity it enrolled in person on its own board, and
  members must accept it. Substituting a different key under a known name is
  shown as a removal plus a new device.
- The admin cannot read messages between two other members.
- A stolen admin board is covered in
  [Lost, stolen or reset boards](#lost-stolen-or-reset-boards).
- An admin board that signs two rosters with one version, or is restored from
  an old image, is detected as a roster conflict.
- An admin can sign version 2^32-1 and freeze the group; it could delete the
  group anyway.
- A member can read only messages sent to it, cannot change the roster, and
  can be removed.
- Replaying an old roster or an old handshake does nothing.

## What remains from group lifecycle v0

Still applies to V1 groups: the single-admin risk label; the list of visible
states (adapted: not a member, invitation states, join pending, waiting for
acceptance, active, reconnecting, roster conflict, left, removed); and the
reset wording (each destructive confirmation says what is erased). Everything
else in group lifecycle v0 is superseded for V1 groups.

## Review record

Security review inside the project, with AI assistance, 2026-11-12 (read-only,
separate from the writing of the design; no outside audit; workspace file `I-005-group-design-security-review.md`):
acceptable with listed changes. Its ten required changes and where this
revision addresses them:

| # | Required change | Section |
|---|---|---|
| 1 | Restart and automatic rekey | [Restart and rekey](#restart-and-rekey) |
| 2 | Recovery of interrupted group pairs | [Recovery of interrupted pairs](#recovery-of-interrupted-pairs) |
| 3 | Full introduced-pair binding, typed authority, who starts | [Introduced pairs](#introduced-pairs) |
| 4 | Tamper-evident rosters | [The roster](#the-roster), [Group messages](#group-messages) |
| 5 | Additions only from the admin board's in-person receipt; changes shown to all | [Admin rules](#admin-rules), [The roster](#the-roster) |
| 6 | Stolen-admin protection | [Leaving and removal](#leaving-and-removal), [Lost, stolen or reset boards](#lost-stolen-or-reset-boards) |
| 7 | Bounded removal spread | [Roster delivery](#roster-delivery), [Leaving and removal](#leaving-and-removal) |
| 8 | Storage limits and layout | [Roles and limits](#roles-and-limits), [Storage](#storage) |
| 9 | Explicit amendments to the accepted documents | [What changes in the accepted documents](#what-changes-in-the-accepted-documents) and the notes in those documents |
| 10 | Group text size and Packet-v1 type values | [Group messages](#group-messages) |

Its lower-rated findings are also covered: the location rule in the join
transcript, rate limits on fetches and handshakes, "left (not yet confirmed)",
and name reuse across groups.

Re-review of revision 2, same reviewer, 2026-11-12: still acceptable with
listed changes; 7 of the 10 met, 3 partly met. This revision adds its fixes:
"added in" roster version and the rekey start rule (N3), accepting a signed
roster across a gap (N4), replay protection for rekey starts (N2), naming of
outside-group conversations (N5), the "end conversation" note (N6), the digest
prefix as early warning only (N7), up to 28 rekeys after a reboot (N9) and
triggers limited to boot and recovery (N10). Roster transfer size (N1) is
settled by owner decision D-060: rosters only are fragmented (see
[Roster delivery](#roster-delivery)). Also noted while writing that fix:
group-pair acknowledgements need 16 bytes instead of the profile's fixed 8
(see [Group messages](#group-messages)). The reviewer stated that once N1 to
N4 are written in, no further security re-review is needed before host
implementation; host implementation and its tests still need review.

Still open, for implementation: the handshake suite, key derivation and
fingerprint encoding (not selected); the production storage layout; handshake
and acknowledgement airtime; physical reboot and range behaviour.

## Protected companion commands

The Heltec target adds group discovery, Create, Read Roster and Stop Trust to the existing
protected Configuration Command and Stream lane. It uses OTC0 minor 5 with
command kind `0x0b` and correlated result kind `0x8f`. It requires the normal
authorized phone session and the confirmed base Snapshot on that attachment.
Both directions use the existing nonce, exchange, 148-byte record limit and
5-second response window. Legacy and evaluation profiles reject the new kinds.
No public capability bit or GATT attribute changes.

`OTGC` payloads start with the four ASCII magic bytes, the version byte (1),
operation byte, status byte and one reserved zero byte. Commands use status
zero. The table lists the bytes after that header.

| Operation | Code | Command body | Successful result body |
|---|---:|---|---|
| Discover | 1 | Empty | Empty |
| Create | 2 | Location rule (0 off, 1 preferred, 2 required), then optionally the display name: size (1 to 47) and the name | Qualified group and initial roster digest |
| Stop Trust | 3 | Qualified group and current roster digest | Same qualified group and digest |
| Read Roster | 4 | Slot, state, offset and continuation scope | Slot, state, offset, total, scope and roster fragment |
| End Group | 9 | Qualified group and current roster digest (admin board only) | Same group and the ended roster's digest |
| Forget Group | 16 | Qualified group and roster digest of a group gone from this board (I-199) | Same qualified group and digest |

A qualified result body contains the full 32-byte admin fingerprint, the nonzero
8-byte little-endian group ID and the full 32-byte roster digest. Read Roster
states are 1 active, 2 distrusted and 3 ended (I-158). End Group refuses a group
this board does not administer or that is not active; repeating it with the
ended roster's scope, or with the scope it ended (a lost answer), returns the
ended roster's scope. Ops 10 to 13 are F8 member messages and locations, 14
and 15 introduced pairs (I-159; see
[Introduced pairs on the board](#introduced-pairs-on-the-board-i-159)). Nonzero
status values are 1 unavailable, 2 refused, 3 stale, 4 uncertain, 5 missing and
6 records full. They carry no body. Only Read Roster, the member message
operations and Accept Member can report missing; only Create and Join report
records full (I-199). Discover returns
success when the retained enrollment identity and both protected group stores
are available. Active board enrollment keeps its exclusive identity owner.

Create generates the group ID from board entropy. It signs a canonical
version-one roster for the local retained Ed25519 identity, commits the populated
record to `ot_state` and reads back the roster and catalog before reporting
success. The initial roster carries the display name from the command (none
for the 9-byte form) and the admin board's public name as its alias, or
`Admin` when none is set (I-158). A name that is not display text is refused
before anything is written. Roster digests use SHA-256
in the existing digest domain. The signer exposes only the public identity and
accepts only a canonical initial roster with that board as administrator.
The roster and catalog share the existing partition mount with F5. Factory reset
retires its handles before erasure.

Read Roster addresses slots 0 through 3. The first request sends the one-byte
slot, state zero and little-endian 16-bit offset zero. Continue at 42-byte
offsets with the same slot, one-byte state (1 active, 2 distrusted), offset
and full qualified scope. The result supplies the slot, state, little-endian
16-bit offset and total signed size, then the full scope and exactly the
remaining bytes up to 42. The total is bounded by the 439-byte signed roster
limit. Assemble only matching scope, state and total. If state or scope changed,
start again at offset zero.

Stop Trust is local to the board and covers the whole qualified group. It commits
distrust first and then retires that group's pair catalog entries. Reopen
reconciles an interrupted retirement before confirming success. The signed
distrust record and catalog watermark remain in one of the four group slots,
and other groups keep their pairs. The current attachment may recover its latest
exact cached result without repeating the mutation. After uncertainty or a
disconnect, read back before retrying. The app's protected lease and original
five-second admission window are checked before durable mutation.

**Forget Group (I-199, D-307).** A group gone from this board, distrusted here or
left (its admin removed this board), keeps one of the four slots until the person
clears it. Read Roster reports a left group as distrusted (2), so the phone shows
both as removed; it used to refuse a left roster, which failed the whole group
refresh. Forget Group takes that group's exact scope as Read Roster reported it
and refuses an active or ended group. The board then:

1. wipes the group's pair keys again (a left group still holds them);
2. erases that roster record (`ot_group_rost` key `g0` to `g3`), commits it and
   reads the key back absent. This is the only group key the Heltec store erases;
   every other group namespace still refuses erase, and factory reset remains the
   only full erase;
3. frees the group's pair index place (its pairs were retired at distrust or
   leave). `high_water` is kept, so an incarnation is never reused.

A cut between steps 2 and 3 leaves a place that no roster names. The next Create,
member roster or Forget frees it before taking a place. A repeat after a lost
answer finds no record and returns success. The group's sender numbers
(`ot_group_num`) and receive histories (`ot_group_rx`) are kept, so a rejoin of
the same group continues its numbers and never accepts an old number again. The
board therefore keeps 8 number records and 40 receive histories (twice the four
places). Records are claimed lazily (a group's first send, a member's pairing),
so Create and Join count the board's live groups together with the new one: the
free number records must cover every one of them still without a record, and the
free receive histories five per group less those it already holds. Otherwise they
return records full and write nothing ("This device has kept records of too many
groups. A device reset clears them."). Stores the board cannot read give
unavailable ("Your device couldn't check its group storage.").

### Invite and Join (F8, QR route)

Three more operations carry the signed QR invite from the D-163 host contract
(`group_qr_invite.hpp`) between the phone and its board. All little-endian
after the OTGC header; failures carry no body and never report missing.

| Operation | Code | Command body | Successful result body |
|---|---:|---|---|
| Invite | 5 | Qualified scope, label size (1 to 47), label | Same scope, 16-byte invite ID, invite size |
| Read Invite | 6 | Invite ID, offset | Invite ID, offset, size, page |
| Join | 7 | Offset, size, page | Offset and size; on the last page also the qualified scope and invite ID |
| Join Progress | 8 | None | Step (1), side (1), two zero bytes, group ID (8) |

**Join Progress (step 2e).** The app asks every 2 seconds while an invite is
live or a join is under way, and tells the person what to do next.
- **Steps:** none, waiting, MY ID and PEER ID on the screen, code on the
  screen, waiting for the other device, saving, joined, cancelled, failed.
- **Side:** joiner or admin.
- **What it shows:** never the IDs or the code. Those stay on the boards'
  screens, so the comparison is still between the two devices.
- **After the end:** a finished join is reported for one minute.
- **Changes nothing:** it writes nothing and grants nothing. In ordinary
  builds the step is always none.

Pages are 96 bytes except the last. A signed invite is 167 bytes plus a label
of up to 120 bytes (287 at most).

**Invite (admin board).** Only the group's own admin board issues invites,
for an active group whose current scope matches and which has fewer than six
members (a seventh is refused). The invite names the current roster version
and digest, the location rule and a fresh 128-bit ID from board entropy, and
is signed by the board identity through a signer bound to that exact
descriptor. Invites are boot-scoped: at most four live at once, one per group,
each for 180 seconds; a repeat Invite returns the same live invite, a roster
change refuses a second invite until the first expires, and a restart revokes
them all. Issuing writes nothing to storage.

**Join (joiner board).** The phone uploads the scanned invite in order from
offset zero; a different attachment, total or offset restarts the upload. On
the last page the board verifies the admin signature and refuses its own
invite, an invite for a group it already holds (stale), and a fifth group
(D-059). It then claims the invite ID durably in `ot_group_join` before
reporting success: the record keeps the newest eight claimed IDs, bound to
the board identity and checked by CRC. A claimed ID is refused as stale, also
after a restart. If the claim's commit is uncertain, the result is uncertain
and the invite is treated as spent once the record shows it. The accepted
invite is held as the board's pending join for 300 seconds, in memory only;
a restart drops it and the person needs a new invite.

The storage guard counts the claim record as 19 entries plus its namespace
(modeled total 12,788 of the 16,128 limit, with F8 member messages and the I-158 roster records). A write the guard refuses leaves
nothing claimed.

### QR handshake binding (D-170)

The two boards agree keys with the existing Noise XK suite
(`Noise_XK_25519_ChaChaPoly_SHA256`, the libsodium adapter the first pairing
uses), run directly between them and bound to the QR session
(`group_qr_noise_binding.hpp`):

- The joiner is the initiator. XK needs the responder's static key in
  advance, and the joiner has the admin's key from the signed invite.
- Statics are each board's Ed25519 identity converted to X25519 (libsodium).
  The admin board checks that the static authenticated in message 3 is
  exactly the joiner named in the signed Start.
- Noise must use exactly the ephemerals the joiner signed in the Start and the
  admin signed in the Reply. Otherwise the handshake produces no value.
- The prologue is `OpenTrail QR Group Join Noise XK v1` followed by the QR
  scope digest.
- The value given to the QR session is SHA-256 over
  `OpenTrail QR Noise XK Binding v1`, the admitted-origin digest and the Noise
  handshake hash. It enters the transcript both boards confirm.
- The Noise split keys become the pair keys, stored only after the receipts
  commit.

Messages are 48, 48 and 64 bytes, each in its own radio frame (Start plus
message 1 would exceed the 236-byte cap). Under D-170 (b), these frames run
only in the Link Test build until I-079 is settled.

The pending join is the only input to the next step: the authenticated QR
handshake over the radio and activation of the admin pair record from the
durable receipt. That step, introduced pairs, member messaging and board
receipt events follow. The broadcast and PIN route (D-169) is designed in
[GROUP_BROADCAST_PIN_JOIN_V1.md](GROUP_BROADCAST_PIN_JOIN_V1.md) to reach the
same pending join.

### QR join exchange over the radio (F8 step 2c)

One join is one ordered exchange between the joiner board and the admin board
(`group_qr_join_conversation.hpp`):

| Step | Joiner sends | Admin sends |
|---|---|---|
| 1 | Start (220 B), then Noise message 1 (88 B) | |
| 2 | | Reply (184 B), then Noise message 2 (88 B) |
| 3 | Noise message 3 (104 B) | |
| 4 | Admission (137 B), after its fingerprint review | Admission, after its fingerprint review |
| 5 | Confirmation (104 B), after its transcript review | Confirmation, after its transcript review |
| 6 | Prepared receipt (168 B), durable first | Prepared receipt, durable first |
| 7 | Committed receipt (168 B), durable first | Committed receipt, durable first |

- **Frames:** QR frames keep their signed layout (`OTGJ`). Each Noise message
  travels in its own envelope (`OTGN`, 40-byte header) that names the QR
  scope. A board ignores Noise messages for any other scope or from its own
  role. Every frame fits the 236-byte radio limit.
- **Names (I-158):** each admission frame carries its board's public name for
  the roster: one length byte (0 to 32) and the name, zero-padded to 32 bytes.
  It is signed with the frame (domain `Admission v3`) and both admission frames
  are hashed into the transcript the two people confirm. The admin board uses
  the joiner's name as its alias in roster N+1. After a restart, roster N+1
  rebuilt from the kept receipt (I-113) uses `Member N`, because the receipt
  does not keep the name.
- **Versions (D-353):** after the name, each admission frame carries its board's
  protocol step (u16), the oldest partner step it serves (u16) and its feature
  bits (u64), signed with the frame. A board refuses an admission from a board
  outside its window (the other board's step below its oldest), or when it is
  itself outside the other's (its step below the other's oldest). It keeps
  offering its own admission for 15 s so the other board learns it too, then
  ends the join. The phone shows `update_this_device` or `update_other_device`
  (join progress steps 9 and 10). V1 is step 1, oldest 1. The other board's
  step and features are kept in RAM for the join only (owner decision, option A).
- **Order:** the joiner reads Noise message 2 only after it has verified the
  Reply. The admin answers only a Start that matches one of its live invites
  and passes the session checks; any other Start leaves it free for the right
  one.
- **Retries:** each QR frame follows `qr::Copies` (Start up to 70 copies 5 s
  apart, the others 4 quick copies 2.3 s (joiner) or 3 s (admin) apart, then
  one every 8 s until the join's deadline). Every wait before a copy adds a
  random jitter below 1 s from the board's random source, so the two boards
  never keep repeating in step (I-392: on the 2026-12-16 bench the admin's
  confirmation went out three times while the joiner transmitted, and the
  joiner went quiet after its fourth copy). Each accepted copy of the Start,
  the Reply and the joiner's admission carries the board's Noise message after
  it. A frame made in the same poll as the next one still goes out first. When
  a peer repeats a frame from an earlier step, the board offers its own frame
  of that step again; a joiner that hears the Reply again before it has Noise
  message 2 sends Noise message 1 again (the admin lost it under its Reply).
  OT-0702: while the other board is heard, repeats come sooner, at most 8 of
  them per frame. A confirmation, prepared or committed frame that comes one
  step early is kept in RAM (the newest of each kind) and used only in its
  step, through the same checks; meanwhile the board repeats its own frame to
  ask for the missing one. The admin's first copy of a two-way frame waits up
  to 1.2 s for the joiner's, and two finished boards do not answer each
  other's repeats.
- **Endings:** a tampered Noise message for the live scope ends the join on
  that board, with nothing durable; a new invite starts again. The 3-minute
  invite deadline bounds only the start of a join: the admin accepts a Start
  only while the invite is live. A join that has started runs to its own
  limit, `kJoinMs` (3 minutes) after this board started it, never shorter than
  the invite's (owner rule, bench 2026-12-21); that limit ends it on both
  boards. A cancel before the commit sends an
  aborted receipt, and the peer records an aborted decision too. The pair keys
  are given out once, only after both receipts commit.
- **Trusted ports:** approvals, the durable receipts, the clock, the current
  roster and the issued invites stay with the board's `qr::Authority`. The
  conversation adds only the Noise result. The board's static is used only
  inside its identity port.

Host suite `qr-join` (pinned libsodium, `tests/host/f5_rekey_status_ci.py`)
covers a clean join, loss of the first copy of every frame, waiting for both
approvals, the envelope, strangers and other scopes, a substituted Reply,
tampered Noise, the deadline and cancel, and replay after use. The board
wiring (Link Test radio loop, identity sharing with pairing and messaging, the
board `qr::Authority` with `GroupQrReceipts`) is the next step.

### QR join on the board (F8 step 2c, Link Test)

Under D-170 (b) the join runs only in Link Test builds
(`board_group_join_runtime.cpp`). One app-task owner:

- **Starting:** the joiner board opens a join from the group owner's live
  pending join, once per invite ID. The admin board listens for a Start while
  it has a live issued invite. Nothing runs while first pairing holds the
  board identity.
- **Board authority** (`group_qr_join_board_authority.hpp`):
  - the admin answers only an invite it issued on this boot that is still
    live, for a joiner other than itself;
  - the joiner continues only its own live pending join, matched field by
    field;
  - both use pair epoch 1, because a QR join always makes a new group pair;
  - decisions go to the durable QR receipts, and a failed write reopens the
    record.
- **Identity:** the board signs only exact QR session frame inputs
  (`qr::frame_signing_input`), never a descriptor, a roster or anything else.
  Its X25519 static (D-172) is derived and used only inside the identity
  owner's call. The same two paths exist on the retained identity and on the
  messaging runtime's live copy, so a paired Link Test board can join. Invite
  signing gained the messaging path too (I-101).
- **Storage:** `ot_group_qrr` (1,404 B, 47 entries) is part of the board
  storage inventory in every build, so an ordinary build accepts what a Link
  Test build wrote. It sits inside the D-163 receipt reserve, so the modeled
  total stays at 12,441 of 16,128 (12,788 today, with F8 member messages and the I-158 roster records).
- **Radio:** join frames are routed to the join before pairing and messaging.
  A join frame is sent only into an empty queue, never during first pairing,
  and under the same US915 transmit grant. Beacons pause during a join. A
  finished join answers the peer's repeats for 10 seconds.
- **Board review (step 2d):** each board reviews the join on its own screen
  and button, with the same screens and gesture first pairing uses
  (`group_qr_join_review.hpp`). The admin board is the INVITER, the joiner
  board the MEMBER.
  1. Before signing its admission, the board shows its own ID ("MY ID"), then
     the other board's ID ("PEER ID"), each as the full 64-digit key.
  2. Before signing its confirmation, it shows an 8-character code (0-9, A-F) from the join
     transcript ("COMPARE CODE"). Both boards show the same code unless
     someone is in the middle.
  - The person holds the button 1 to 3 seconds on each page. A press that
    started before the page appeared does not count.
  - A hold over 3 seconds refuses the review and cancels the join (an aborted
    receipt is sent). So does a changed display or context.
  - The join's own deadline ends any open review.
  - Each page's review gets a fresh display and button port. A port the
    board's input owner is not ready to bind yet (it wants a settled button
    release after the previous page) is not a refusal: the board asks again
    on its next poll, so a button held across the page change neither
    confirms nor cancels (I-201).
  - Approval covers only the exact review, side, peer and value shown. The
    session's `approve()` only reads the shown review; the display is drawn
    between session operations.
- **Dropped copies (I-112):** a join copy counts as sent only once the radio
  launches it. A copy dropped before launch is reported back and offered
  again.
- **Roster N+1 (step 2d-2):** once both boards commit, the admin board adds the
  joiner to the group:
  1. It reads the group's current signed roster. It must still be the exact
     version and digest the invite named.
  2. The QR session shapes roster N+1 from it.
  3. The group owner builds the same N+1 itself and has it signed by a typed
     successor signer. That signer signs only the exact N+1 it was bound to,
     and only when it is the current roster with one member added by this
     board as admin.
  4. The owner commits N+1, reads it back, and gives the exact signed bytes
     to the session. The session confirms membership only if they match.
  - The new member's roster name defaults to "Member N", the lowest N from 2
    that no member uses.
  - When the finished join is retired, the invite is revoked, so the next
    Invite names N+1.
  - The joiner board receives N+1 later, through roster delivery.
  - **Recovery (I-113):** the durable committed admin receipt is the proof
    that the joiner belongs in N+1. Between joins, and once after every
    restart, the admin board walks its kept receipts and adds each named
    joiner who is not in the roster yet, as "Member N"
    (`group_qr_member_recovery.hpp`).
    - A roster already past the invite's version counts as done.
    - A missing signer or a storage failure is retried every 5 seconds.
  - Signing works through the retained identity or the messaging runtime's
    live copy; never during first pairing.
- **Pair keys of a QR-joined pair (step 2d-3, D-179):** unlike introduced
  pairs, a QR-joined pair keeps its keys on the board. These are the two Noise
  XK split keys of the admin and joiner pair.
  - Each board writes them only after its own committed QR receipt reads back
    for exactly this join: same invite, same peer, kind committed.
  - They go in one fixed record per group in `ot_group_pair`
    (`group_qr_pair_keys.hpp`; 717 B, up to five peers). The record is bound
    to this board's identity and protected by a CRC.
  - Writing the same keys again is a no-op. Any other keys for that pair are
    refused.
  - A removed member's keys keep their place, because the administrator's
    board sends the removal over them. When a new member joins and all five
    places are taken, one removed member's place is freed (I-562): first one
    whose board has taken its removal since this board started. A member of
    the present roster, or a device whose join is committed and not on the
    roster yet, never loses its place. A removed board that was away until
    then no longer hears of its removal from this board; the other members
    refuse it as before.
  - Stop Trust overwrites the group's record with an empty one, because group
    storage never erases. It reports uncertain if that cannot be confirmed.
  - Factory reset erases the whole partition.
  - The four records take 104 entries, inside the group pair reserve D-163
    already models, so the total stays at 12,441 of 16,128 (12,788 today, with F8 member messages and the I-158 roster records).
  - At-rest protection is the same as the F5 pairing keys: plain `ot_state`,
    no flash encryption.
  - Writing happens only in Link Test builds (D-170 b). Every build can wipe.
  - Member messages use these keys: see
    [Member messages on the board](#member-messages-on-the-board-f8-step-3b).

## Member messages on the board (F8 step 3b)

Group texts travel over the board's group pairs (`group_pair_channel.hpp`,
`group_member_messenger.hpp`). Like the QR join, they run only in Link Test
builds until the US radio question (I-079) is settled (D-170 b, D-163).

**Who can reach whom.** The admin board has a QR-joined pair (D-179) with each
member it let in, and each member has one with the admin. Since I-159, two
members also have an introduced pair once the older one accepted the newer
one (see [Introduced pairs on the board](#introduced-pairs-on-the-board-i-159)).
So:

- the admin's text goes to every joined member;
- a member's text goes to the admin and to every member it has a pair with;
- the sender is told how many members have no pair yet;
- the admin never passes a member's text on (no relaying, as designed).

Introduced pairs are links of the same messenger; the text format is
unchanged.

**The link.** Each pair is one protected Packet-v1 link, the F5 packet engine
unchanged, over the pair's kept keys:

- Each lane's key, nonce domain and prefix come from HKDF-SHA256 over the
  pair's Noise XK split key:
  - the salt is the committed QR join transaction;
  - the info binds both identities, the group ID, the epoch, the direction
    (0 from the admin, 1 from the member) and the purpose;
  - the label is the group pair's own (`OpenTrail Packet-v1 QR group pair
    binding HKDF-SHA256 v1`), so no F5 or direct binding can come out of it.
- Every frame's Packet-v1 context names both identities, the transaction,
  the group ID, the epoch and the direction.
- One DATA at a time per pair, acknowledged by the 8-byte Packet-v1 ACK
  (unchanged; the proposed 16-byte group ACK is not used).
- Retries: up to 4 sends, 5 seconds apart, within 40 seconds.

**Counters and replay (consistent with F5 and F7).** The keys stay on the
board across restarts (D-179), so the counters do too
(`group_qr_pair_lanes.hpp`, namespace `ot_group_lane`):

- each pair keeps its four lanes (data and ACK, each way), one record each,
  bound to this board, the group, the peer and the join transaction;
- transmit counters come from durable leases of 16, the F5 lease store. A
  restart skips the rest of a lease and never reuses a counter;
- each received counter must be above its lane's durable floor (the F5 replay
  store); an exact repeat gets the cached ACK while the link is open, and is
  refused after a restart;
- a lane record of an earlier pair at the same position (its keys wiped by
  Stop Trust) reads as blank, so a new join starts new lanes;
- a damaged or unreadable record is never reset: the link stays closed.
- a lane record lost while the keys are kept is refused too (F12). Once a
  pair's four lanes have started, its entry in the pair key record says so
  (entry flag 2; 1 = keys only), written before any frame is sent. The mark
  lives in the same NVS record as the keys, so the two are kept or lost
  together: a marked pair with any lane record missing, or all four, keeps
  the link closed instead of restarting a counter at 1 or a floor at 0.
  Before the mark (the first open), lanes start in a fixed order (data_tx,
  ack_tx, data_rx, ack_rx), so a blank lane before a started one is refused
  too. Firmware older than F12 reads a marked record as damaged (fails
  closed);
- a slot whose commit marker (last 4 bytes) was never written was cut between
  its two writes: nothing was issued or accepted from it, so it reads as
  erased. A cut first reservation therefore leaves its lane blank, and a cut
  later reservation leaves the previous lease current, instead of closing the
  link for good.

**Inside each DATA.** The first byte names the content (all kinds are listed
under [Group messages](#group-messages)). The two largest:

| First byte | Content | Size |
|---:|---|---|
| 3 | Group text: the 14-byte group header, then 1 to 80 bytes of UTF-8 | 16 to 95 |
| 6 | Roster piece: roster version (4), total size (2), offset (2), up to 94 bytes | up to 103 |

The plaintext limit is 103 bytes (the engine's 163-byte frame).

**Roster delivery to members.** A joiner has no roster after the join. The
admin board sends its current signed roster to each pair:

- in pieces, in order, one at a time, each acknowledged;
- again after each restart, and whenever the roster version changes;
- again when a text to that member fails (it may not hold the roster yet).

The member board:

- takes pieces only on its pair with the admin;
- puts them together in memory and never uses a partial roster;
- offers the complete roster to its roster owner
  (`ConfigurationGroupOwner::offer_member_roster`), which:
  - checks it in memory first: admin signature, this board listed, version 2
    or later;
  - only then makes a member slot for the group (the first time);
  - keeps it under the existing acceptance rules.

The phone on the joiner then reads the group with Read Roster. This makes
roster transfer pieces of protected DATA rather than Packet-v1 fragments
(D-060 allows splitting rosters; each piece is authenticated and acknowledged
on its own).

**Receiving a text.** A refused text gets no ACK, so its sender tries again.
The board refuses a text unless:

- the sender and this board are both on this board's current roster;
- it names no newer roster, and no other roster of the same version.

Then the receive history (`ot_group_rx`, step 3a) shows each sender's number
once, reports skipped numbers and flags a number reused with other content.
A receive history starts only with a new pair's keys, before their first
frame.

**Positions (I-212).** Type 5 in the pair's DATA plaintext, followed by the
location frame (`v1_location_frame`, `OTLP`: group scope with the roster
version and full digest, then the position and fix age, or "stopped"). The
board sends its position to each member it has a pair with while sharing is on:
the first at once, then one every 5 minutes, and one "stopped" when sharing ends
([location sharing](V1_LOCATION_SHARING.md)). Positions wait while a roster
piece or a text is waiting for that member. A position is sent only under the
current roster, and only while the rule is not off.
A member not heard from with the current roster for 10 minutes gets one
position per 30 minutes until it is heard again (rule 6; D-309, D-313, I-338). A receiver takes a position
only from a member of its current roster naming that roster (or an older
version), refuses it when the rule is off, and keeps the latest per member in
memory only. Members also have pairs with each other
([introduced pairs](#introduced-pairs-on-the-board-i-159)), so each member sees
every other member who shares.

**Sending a text.** The sender's numbers come from `ot_group_num`, one
committed number per text, so a restart continues right after the last text
and the receiver's "missing before" count means texts really sent (I-211; 32
at a time before, which made every restart look like up to 31 lost texts).
The board keeps sent texts with delivery per member, and up to 16 received
texts until the phone has them, in storage
([Group text delivery](GROUP_DELIVERY_V1.md)).

**Phone commands (OTGC, profile 5).** Integers little-endian after the header.
Operation 9 is kept for I-158.

| Operation | Code | Command body | Successful result body |
|---|---:|---|---|
| Send Group Text | 10 | Group ID (8), size (1, 1 to 80), text | Group ID (8), number (4), members sent to (1), members with no pair (1) |
| Read Group Messages | 11 | After serial (4) | Boot (4), serial (4), group ID (8), sender (first 8 bytes of its key), number (4), conflict (1), missing before (1), size (1), text |
| Group Delivery | 12 | Group ID (8), number (4) | Group ID (8), number (4), sent to (1), no pair (1), delivered (1), failed (1) |
| Read Group Locations | 13 | Group ID (8), index (1, 0 to 4) | Group ID (8), index (1), count (1), member (first 8 bytes of its key), stale (1), latitude (4, signed, 1e-4 degrees), longitude (4, same), age in seconds (4) |

- Read Group Messages returns the oldest kept text after the given serial, or
  `missing` when there is none. `boot` changes when the board restarts; serials
  keep growing across restarts, and texts not yet collected are still there.
  `missing` names no
  boot, so after each new connection the app first asks after serial 0 and
  trusts its kept serial only once the answer shows the same boot (I-210).
- Group Delivery returns `missing` for a number no longer kept.
- Read Group Locations (I-212) returns the index-th member position this
  board holds for the group, or `missing` past the last one. The age is the
  fix age when sent plus the time since this board received it; a position is
  stale from 12.5 minutes and dropped at 20 minutes (D-288).
- Send Group Text returns `missing` for a group this board holds no roster
  for (a joiner before the roster arrives), `refused` for bad UTF-8 or a
  board not on the roster.
- Send Group Text returns `stale` for a text the board surely did not take:
  the group's name cannot be read, no message number, or no place because all
  are held by urgent texts. It is not kept and never goes later, so it may be
  sent again. `uncertain` means only that storing it failed after a possible
  write: a restart may still send it, so do not resend it unasked (I-564).
- Ordinary builds answer `unavailable`.
- The sender is matched to a member by the first 8 bytes of its key, from the
  roster the phone reads with Read Roster.

**Board wiring** (`board_group_messages_runtime.cpp`, app task):

- received frames go to the QR join first, then the group pairs, then F5
  messaging and first pairing; only authentic frames are taken;
- a group frame goes out only into an empty radio queue, never during first
  pairing or a QR join, under the same transmit grant;
- beacons pause while group frames are waiting;
- at most 3 pair links are open at once; idle ones close and reopen from
  their kept lanes;
- the messenger (about 30 KB) is made once in PSRAM at first use, so internal
  RAM stays as before. The pair keys it holds are also kept in plain flash
  (D-179), so this weakens nothing.

**Storage (D-163).** The layout and the 16,128-entry limit do not change.

- `ot_group_lane` takes 80 records of 241 bytes at most (880 entries). These
  take the place of those pairs' lanes in the group pair reserve; only the
  namespace is new.
- `ot_group_num` (4 records, 24 entries) and `ot_group_rx` (20 records, 300
  entries) were designed in step 3a and are now counted, each with its
  namespace.
- The modeled total rises by 327 to 12,768 of 16,128 (12,788 with the I-158 roster records).
- I-199 (D-307): `ot_group_num` holds 8 records (48 entries) and `ot_group_rx`
  40 (600 entries), +324. The planning total is 14,098 of 16,128 (2,029 entries
  to spare at the planning limit).
- I-427 review (#546): `ot_group_pair` also holds the stage record `qks` of the QR join in progress (one 717-byte
  record, 26 entries). The planning total is 14,124 of 16,128 (2,003 to spare).
- Factory reset erases the whole partition, these namespaces included.

**Host tests.**

- `group_member_messages_tests`, 9 groups, real libsodium: roster then texts
  both ways, replay and tampering, restarts on either side, a roster update
  before the next text with three boards, a refused roster and failed
  deliveries, strangers, phone input checks, the lanes, and Stop Trust ending
  the pair.
- `companion_group_owner_tests`, 24 cases: the joiner's roster slot, the
  three commands and their codec.
- `f5_pairing_nvs_tests`: the three new stores' keys and sizes.

**Not yet:**

- the 16-byte group ACK;
- group positions and statuses;
- a removed member's notice;
- reclaiming `ot_group_num` and `ot_group_rx` records (both hold a fixed number
  of records and never free one; I-199 keeps them for cleared groups, so a rejoin
  stays safe, and refuses a new group once they are full);
- board acceptance.

## Introduced pairs on the board (I-159)

Two members who are not the admin set up their own pair over the radio
(`group_introduced_pairs.hpp`), Link Test builds only like all group radio
traffic (D-170 b). The handshake rules are GroupState's
([`group_pair.hpp`](../../firmware/components/identity/include/opentrail/group_pair.hpp)):
who starts, the acceptance tap, epochs (D-072, D-074), the 60-second limit
(D-073), crossing starts, roster checks. The durable history, activation intent
and the four lanes of each binding are `GroupPairRecords`'. The board adds:

**Acceptance (D-375, replaces the D-059 tap).** The older member's board
accepts the newer member by itself as soon as its roster lists it: it stores
the acceptance in the durable roster record (the roster owner still gives out
pair records only for an accepted member), then answers. No person taps. A
removed and re-added member is accepted again the same way. OTGC 14 (Accept)
is still taken and changes nothing.

**Who starts.** The newer member starts the first handshake (introduce); the
older member's board answers (no tap, D-375). After a restart each pair
rekeys with no tap: either side may start, the board with the higher
fingerprint waits 8 seconds first so two restarted boards rarely cross, and
the crossing rule decides when they do. A start is repeated every 6 seconds
for its 60-second lifetime. After an unanswered round the next start waits 20
seconds, and each further unanswered round doubles the wait (40, 80, 160, 320
seconds), up to 10 minutes. A roster change, a tap, or any frame heard from
that member brings the wait back to 20 seconds. The board reports radio work
only while a frame is queued, so the waits do not hold back other traffic.

**Radio frames** (raw, one per message, `OTGP`, at most 219 bytes, inside the
236-byte cap; integers big-endian):

| Frame | Bytes | Content after the 34-byte header |
|---|---:|---|
| Start | 219 | purpose, roster version, roster digest, lifetime, ephemeral, challenge, boot token, initiator signature over the start |
| Reply | 178 | ephemeral, challenge, boot token, responder signature over the binding |
| Confirm | 98 | initiator signature over the binding |
| Activated | 50 | 16-byte activation tag |

The header is `OTGP`, version 1, kind, group ID (8), sender and recipient
fingerprint prefixes (8 each) and the epoch (4). The receiver rebuilds the full
signed values from its own roster (admin fingerprint, both members' full
fingerprints); a prefix that names no member of its roster is refused and
answered with nothing.

**Keys.** The binding both identities signed pins both fresh X25519
ephemerals. Each board computes X25519(own ephemeral secret, peer's
ephemeral); the transcript is SHA-256 of the binding bytes; HKDF-SHA256
(salt = transcript) gives the initiator-to-responder key, the
responder-to-initiator key and an activation key, under the label
`OpenTrail introduced group pair keys v1`. The pair link derives its lanes from
these with its own label (`OpenTrail Packet-v1 introduced group pair binding
HKDF-SHA256 v1`), with the transcript in place of the QR join transaction and
direction 0 from the initiator. The keys live in memory only and are never
kept across a restart; the next boot rekeys.

**Activation.** The responder commits when the initiator's confirm verifies
(both identities have then signed the whole binding, its own fresh challenge
included), and answers with the activation tag (HKDF-SHA256 of the activation
key, label `OpenTrail introduced group pair activated v1`, 16 bytes). The
initiator commits when the tag matches, which proves the responder derived the
same keys. A lost confirm or tag is sent again when the peer repeats its
earlier message; an initiator with no tag within 60 seconds gives up (never
resumed) and starts a rekey at the next epoch. The board that did not restart
keeps its working pair until a new binding verifies: a new reply or confirm is
checked in a spare records owner, and only a verified one replaces the
committed owner and ends the old link. A forged or stale one leaves the link
as it was.

**Roster changes.** A roster the group owner stores (a join, a removal, a
group's end, Stop Trust, a roster from the admin) or a tap tells the board's
introduced pairs at once, so a removed member's pair ends without waiting for
the next 10-second check. If this board is itself removed and added again,
every peer is set up again, so the newer member, and so who starts, is decided
again.

**Signing.** The board identity signs only the exact start and binding inputs
(`roster::pair_signing_input`: the domain and the exact size), through the
same identity owners as the QR join frames.

**Messages.** A committed introduced pair is a link of the member messenger
(positions 20 to 35 after the 20 QR positions): texts and positions fan out
over it, rosters never travel on it (members take rosters only from the
admin). A member's receive history starts with the first pair and is kept
across rekeys.

**Stores.** Each pair index slot has one record (606 B, `ot_group_ipr`) and
four lanes (262 B each, `ot_group_ipl`), the group pair reserve the board's
storage model always planned for these (D-163). The QR pair keys and lanes,
which were modeled inside that reserve, are now counted on their own: the
modeled total rises by 986 to 13,774 of 16,128. Factory reset erases the
whole partition, both namespaces included.

**Phone commands.**

| Operation | Code | Command body | Successful result body |
|---|---:|---|---|
| Accept Member | 14 | Group ID (8), member (first 8 bytes of its key) | The same group ID and member |
| Group Pairs | 15 | Group ID (8) | Group ID (8), count (1, 0 to 5), then per other member: member (8), state (1) |
| Group Coming (D-377 part 3) | 18 | Group ID (8) | As Group Pairs, with per other member: member (8), texts still coming (1, 0 to 255) |
| Group Admin (I-501) | 19 | Group ID (8) | The same group ID (8), 1 when this board is the group's administrator, else 0 (1) |

- Accept Member is a roster change: it needs the current protected session
  and admission like Stop Trust. It returns `missing` for a group this board
  does not hold, `refused` on the admin board, for the admin, this board
  itself, an unknown or ambiguous member, or a member added before this
  board.
- Group Admin reads the held record in any roster state and changes nothing. It
  returns `missing` for a group this board does not hold. The app asks it only
  of a board with feature bit 17.
- Group Pairs states: 1 connected, 2 needs your OK (no longer reported,
  D-375; the value stays reserved), 3 waiting (for their board), 4 connecting, 5 failed (records refused or a storage
  failure; tried again). It lists every other member in roster order; a pair
  with or as the admin is connected when its QR pair link exists.
- Ordinary builds answer Group Pairs `unavailable`.

**App.** After each roster read the app asks Group Pairs for every group of
three or more members and shows each member's state on the Group tab. Since
D-375 there is no Accept button and no "New member · accept to connect your
devices" row: no member needs this person's OK (the D-260 part 4 Accept
follow-up goes with it). A text sent
before a pair existed, or one that failed during a rekey, is not sent again
(D-260 part 3; replaced by D-377, [GROUP_DELIVERY_V1.md](GROUP_DELIVERY_V1.md)). A text's delivery
line says how many members are "not connected yet"; it drops to none once the
pairs exist.

**Host tests** (`group_introduced_pairs_tests`, real libsodium, real roster
owner, pair index, records, handshake state, Packet-v1 engine and messenger,
three to four boards): the newer member accepted with no tap, durably, and
the pair made once the two are in range (D-375); the full handshake with
matching keys per direction; fan-out from each member to everyone; a board
not on the signed roster and a tampered start get no answer; rekey after one
or both boards restart (epoch 2, then 3, new keys, no tap); a lost confirm and
lost tags, including giving up after 60 seconds; removal ending the pair; a
later member pairing with each older member with no tap while the existing
pair stays; no handshake while the identity is held elsewhere; unanswered starts
backing off (20, 40, 80, 160, 320 seconds, then capped at 10 minutes) and
the gap returning to 20 seconds after a roster change or a frame from that
member;
every start, reply, confirm and tag replayed after the commit, at once and
after 60 seconds, changing nothing.

**Choices made here, accepted by the owner (D-260, 2026-12-04, "Yes, accept
all")** (the design left them open):
A short independent check of choice 1 (a new construction, D-058 part 1) is
still recommended later.

1. Handshake key agreement: plain X25519 over the two signed ephemerals with
   HKDF-SHA256 over the binding transcript (a signed Diffie-Hellman), rather
   than a Noise pattern; the signed binding already authenticates both
   ephemerals and both identities.
2. The responder commits on the verified confirm; the initiator commits on
   the activation tag (key confirmation). Texts flow only after commit.
3. The board identity's signing check now admits introduced-pair inputs next
   to QR join frames (both exact, domain-separated inputs).
4. Introduced pair lanes are kept in the records' durable lanes even though
   their keys are not kept; a restart retires them with the keys.
5. The storage model counts QR and introduced records for every pair slot
   (worst case of both kinds, though a pair is only one of them).
6. Group Pairs is asked only for groups of three or more members.
7. The newer member's tap is not needed: it accepted the group by joining in
   person with the admin; only the older member taps (design step 3).
   Replaced by D-375 (2026-12-22): neither member taps.

## Implementation order

1. Roster record, digest chain, signature domain and acceptance rules,
   including roster conflict (host tests).
2. Introduced-pair handshake and typed authority on top of the selected
   pairwise handshake; automatic rekey and recovery (host tests: substituted
   identity, look-alike group ID, same version with a different roster,
   replayed handshake, interrupted activation).
3. Indexed per-pair storage, durable message numbers, group header, delivery
   state and duplicate suppression.
4. Android group screens bound to the board's roster (OT-0305, OT-0306,
   OT-0307), including member acceptance and stop trusting.
5. Persistence and interruption tests (OT-0308), then a three-board bench
   test.
