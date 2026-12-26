# MeshTrail project status

Current handoff reviewed 2026-11-22. Dated checkpoints retain their own dates
and artifact limits. Dated history belongs in [PROGRESS_LOG.md](PROGRESS_LOG.md). The complete prior status,
including assumptions and older decision checkpoints, is preserved in the
[2026-09-08 archive](history/PROJECT_STATUS_BEFORE_CLEANUP_2026-09-08.md).
See [archive navigation](history/README.md) for moved headings, [Architecture](ARCHITECTURE.md)
for design and the [backlog](../tasks/BACKLOG.md) for every task identifier.

## Bench session 1 fixes

Bench session 1 (2026-11-28) found that Send text could never enable on the real
app path: the Activity controller dropped the message, quick-status and group state
from the screen state. That is fixed and tested. Opening the app now finds the saved
board with a 5 s scan instead of 30 s, and the F7 bench build gives the phone up to
90 s to send inside a 120 s board window (D-212); after a session commits the exchange runs at most 60 s, the F5 status session's own limit (#327, found in the 2026-11-30 rerun). Not yet rechecked on the boards and
phones ([progress entry](PROGRESS_LOG.md#ot-0312-bench-session-1-fixes-send-text-saved-board-reconnect-f7-bench-timing)). Part of #116.

The 2026-11-30 rerun found that a board starting first went quiet after two
rekey offers (I-140) and that a reopened app could not reattach in the same board
session (I-142). A START now repeats, bounded, while the attempt is open, and a
reopened app gets a fresh proof for its new link. Host-tested, not yet on the boards
([progress entry](PROGRESS_LOG.md#ot-0312-f5-start-repeats-and-app-reopen-in-the-f7-bench-build)). Part of #116.

Each phone's private F7 bench record is now built by `tools/f7_bench_record.py`
from the boards' saved dumps, with host tests on synthetic data
([progress entry](PROGRESS_LOG.md#ot-0312-f7-bench-record-tool)). Part of #116.

A message can now be saved as Waiting when the saved board is off from the moment
the app opens (I-141, found in the 2026-11-30 rerun); it is sent once at the next
authenticated session. Host-tested, not yet rechecked on devices
([progress entry](PROGRESS_LOG.md#ot-0343-save-a-message-while-the-saved-board-is-away)). Part of #116.

The app no longer needs a force-stop to reconnect (my report, 2026-11-30). After a
recoverable failure it retries the saved board by itself while it is on screen (5 s, 10 s,
20 s, then every 30 s) and tries at once when it comes back on screen or Bluetooth is turned
on; failures that need the person are still shown and not retried. Host-tested, not yet
checked on the phones
([progress entry](PROGRESS_LOG.md#ot-0344-reconnect-to-the-saved-board-without-a-force-stop)). Part of #116.

The groups test build no longer overflows the main-task stack on group Create (I-149, found
in the 2026-11-30 rerun): its main task gets 16,384 bytes instead of 8,192, two large storage
buffers leave the stack, and each phone command logs the remaining stack. Host-tested and
built, not yet checked on a board
([progress entry](PROGRESS_LOG.md#ot-0346-group-create-stack-overflow-on-the-groups-build-i-149)). Part of #116.

The first app layout change from the layout research (D-219, gaps G1-G3) makes Device
settings and the Erase confirmation scroll, so no button is cut off on a sideways phone or with
large text, and keeps the message being written, the Device settings view and pairing or invite
codes being typed when the phone rotates (the codes in memory only). Host-tested at 320, 360 and
sideways 640 dp with font up to 200%, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0345-screens-scroll-and-typed-text-survives-rotation-layout-g1-g3)). Part of #116.

Scanning a group invitation no longer drops the board link (I-200, found at the
2026-12-02 bench): the stop is held while MeshTrail's own scanner is open, and the scanned
code waits until the Join card can show it. Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0363-scanning-an-invitation-keeps-the-board-link-i-200)). Part of #99.

Turning the phone no longer drops the board link (I-150, found in bench run 3): the screen's
controller and its service binding are kept while Android rebuilds the screen, so the board
session and an open Device settings view stay as they were. Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0350-turning-the-phone-keeps-the-board-link-i-150)). Part of #116.

Task 1 of the approved V1 app description (D-219 to D-221) shows Android's status and
navigation bars again, picks the tab bar or side rail by window width with one centred
column, uses drawn tab icons, lets the screen time out except during pairing and group join
checks, says "device" instead of "board" and gives the app the Linked Route icon. Host-tested,
not yet on the phones ([progress entry](PROGRESS_LOG.md#ot-0347-app-frame-and-look-i-144-task-1)). Part of #95.

Task 2 makes the Device tab a short status page, puts every setting on one Settings page,
gives each setup step a number and one main button with one name for the person, offers all
twelve radio regions with plain names (only US915 has a radio profile yet), and turns Help &
support into short help plus one problem report emailed to the Limited Underground support address (D-220) with the
operation log. Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0349-device-tab-settings-setup-steps-regions-and-help--support-i-144-task-2)). Part of #95 and #103.
Task 3 turns Messages into a list of conversations (today the one with the paired device) and a
conversation screen: the whole history both ways with times and delivery states, the box and Send
above the keyboard with a length counter, one-tap quick-message chips, a red Need assistance banner
until seen, one notification per received message (text off the lock screen) and an unread dot.
Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0351-messages-conversations-history-composer-notifications-i-144-task-3)). Part of #118 and #117.
Task 5 adds the group chat: each group is a conversation in Messages, read from the board every few
seconds (F8 member messages), with sender names, times, delivery counts, quick messages, the Need
assistance banner and notifications, and Open group chat on the Group tab. Texts reach admin to member
and member to admin only until member pairs exist. Host-tested, not yet on the boards. Part of #99.
Task 4 makes the Group tab plain: a group name typed at Create (kept on the phone and carried by
the invitation, because the device keeps no name yet, D-229), members with the administrator
marked, joining that follows the group's location rule (Off, Preferred, Required with a phone GPS
fix), Leave group and Delete group instead of Stop trusting, an invitation countdown, and "Where
people are" as distance, direction and age from the phone. Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0352-group-names-joining-under-the-location-rule-leave-and-delete-where-people-are-i-144-task-4)). Part of #99 and #102.
A received text no longer vanishes when the link drops (I-148, found in bench rerun 2).
Messages keeps received and sent texts in one saved list, in order, after a disconnect and
after an app restart (newest 20 each way); a re-delivered text is shown once. Host-tested,
not yet checked on the phones
([progress entry](PROGRESS_LOG.md#ot-0348-keep-received-texts-after-the-link-drops)). Part of #116.
A Need assistance first read after a reconnect now raises the banner and the urgent notification
(I-209: one group conversation store for the app process, not one per connection owner;
[progress entry](PROGRESS_LOG.md#ot-0356-need-assistance-after-a-reconnect-raises-the-banner-i-209), #359).

The 2026-12-08 V1 bench sitting found message text on a locked phone (I-248), a
notification tapped over Settings leaving the app on Settings (I-247) and a problem
report without the board's firmware version, region or readings (I-250). Message text
is now only in a notification the lock screen never shows, the tap closes Settings and
Diagnostics, and the report takes the firmware version and readings from the board and
reads its region. Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0401-app-bench-fixes-lock-screen-text-notification-over-settings-problem-report)).
Part of #95 and #103.

The 2026-12-10 D-271 checkpoint 1 bench found the Group tab saying "not in a group yet" under
"Joined" after a QR join (I-264) and no Cancel on the Pair two devices waiting screen (I-267). A
finished join now reads the groups again until the joined group shows, and the waiting screen has
Cancel on both phones: the runtime keeps it and answers the device's approval request with Reject (the
only phone-to-device cancel for board pairing) until the device takes it or the window ends. Host-tested, not yet on the phones
([progress entry](PROGRESS_LOG.md#ot-0407-app-group-tab-shows-the-joined-group-cancel-while-pairing-two-devices-i-264-i-267)).
Part of #99 and #100.

The 2026-12-11 rerun found four screen gaps, fixed and host-tested in a topic, not yet on the phones: a
second chat with the same device now says "You already have a chat with this device." (I-325), a started
chat opens by itself (I-326), the Pair two devices card comes into view and its Approve card no longer
waits for a tab switch (I-327), and a chat's notice no longer shows on a new Start a chat (I-328)
([progress entry](PROGRESS_LOG.md#ot-0427-chat-start-and-pairing-screens-from-the-checkpoint-1-rerun-i-325-to-i-328)).
Part of #95.

The app now targets Android 16 (API 36), which Google Play requires for any upload (I-147,
D-219 O6): Android Gradle plugin 8.9.3, Compose 1.9 (BOM 2025.08.01) and Robolectric 4.16. The
Android 15 and 16 behaviour changes were checked one by one; Back already goes through the back
dispatcher (predictive back), no screen locks orientation or size (tablets), the bars and device
strip already use edge-to-edge insets, and the shell now picks the tab bar or side rail from the
window size. Host-tested, not yet on a phone
([progress entry](PROGRESS_LOG.md#ot-0416-app-targets-android-16-api-36-with-the-compose-update-i-147)). Part of #77.

D-271 checkpoint 2 on the phone: Messages has **Add a person**. The device searches while the screen is
open; the list marks people the phone knows (Known, from its contact memory by reply token; no Verified, D-289) and
warns when another device uses a contact's name (not yet for devices known only from chats by code, which
have no name: that comes with slices 5 and 6, I-284); tapping a person asks them, and the phone shows waiting,
no answer or accepted. The phone remembers every device it has a chat with, after the chat ends too.
Starting the chat from an accepted request is the next slice. Host-tested, not yet on a phone
([progress entry](PROGRESS_LOG.md#ot-0420-people-nearby-part-5-add-a-person-and-the-phones-contact-memory-d-271-checkpoint-2)).
Part of #100 and #99.

Each chat outside a group now has a Chat options page (D-285): the chat keeps its messages, quick
messages and box, with the name, a line while anyone shares location and a Chat options button in its
title bar. Chat options holds the device ID as the check, Known, the connection, Location (today's
controls; sharing now stays on while the chat or its options page is open), a nickname kept on the
phone (D-290), Mute notifications (Need assistance always comes through), Export (Later) and, set apart
in the warning colour, End chat and Block. Contacts, from the Messages title bar, lists the phone's
contact memory with blocked devices at the bottom; a contact with no chat can be removed. Names follow
one order: the nickname, the device's own name, then its Device ID. Host-tested in a topic, not yet on a phone
([progress entry](PROGRESS_LOG.md#ot-0431-chat-options-page-and-contacts-i-337-i-336)).
Part of #95.

## App languages

The app has a language framework (D-192): ten languages, a Language choice
in App settings, and checks for missing translations and clipped text. Only
the tab labels and App settings are translated so far, as unreviewed drafts.
The remaining screen text moves screen by screen ([LANGUAGES.md](../android/docs/LANGUAGES.md),
[progress entry](PROGRESS_LOG.md#ot-0342-app-languages-framework-d-192)). Part of #323.

## Android usability

Android distinguishes a saved region from unreported live radio status.
App settings scrolls at the end of Device content in first-use and connected
views. The local D-114 correction opens Messages from Set up later, offers
Bluetooth settings and an explicit retry, identifies the board before erasing,
hides unavailable Group setup, and retains a submitted starter code during
its live attempt through tab navigation and Activity recreation.
See the [D-114 host progress entry](PROGRESS_LOG.md#ot-0170a-correct-five-android-usability-blockers-d-114)
and the [radio presentation entry](PROGRESS_LOG.md#ot-0170a-clarify-android-radio-status-and-scroll-app-settings).
Phone verification remains pending.

The I-023 Android topic uses shorter tester wording and retains the support
codes. Find device explains Nearby Devices access before asking Android for it.
On a fresh launch, a returning device opens its unfinished setup after the app
reads the current setup state. The [I-023 progress entry](PROGRESS_LOG.md#ot-0170a-clarify-tester-wording-and-resume-setup-i-023)
describes the host regressions. Phone acceptance remains open.

The device screen reads its saved name, radio region and profile by itself also right after a reconnect,
when the app's lane to the device is busy: a read turned away is asked again a moment later, and Try again
shows only when the device really didn't answer (2026-12-13 bench, I-348; host-tested in a topic, phone
check pending; [progress entry](PROGRESS_LOG.md#ot-0441-the-device-screen-reads-its-saved-values-by-itself-after-a-reconnect-i-348)).
Debug and test builds no longer block screenshots or screen reading on secure screens, so the bench can capture the
invitation QR; release builds keep blocking them (D-308; host-tested in a topic,
[progress entry](PROGRESS_LOG.md#ot-0449-debug-builds-never-block-screenshots-or-screen-reading-d-308)).

## Android reconnect and status refresh

The 2026-12-03 bench recheck found that the app never said the phone's Bluetooth was off
(I-207) and that background connection could not be turned on once connected (I-208). The app
now names Bluetooth off on every tab, offers to turn it on and looks for the saved device by
itself when it is on; the first-connection card says Connect, and the Device tab has a
Background connection switch. Host-tested; bench step 4 (Bluetooth off), M4 and P5-P11 recheck it
([progress entry](PROGRESS_LOG.md#ot-0364-bluetooth-off-is-named-and-background-connection-can-be-turned-on-at-any-time-i-207-i-208)). #357, #358.

The local I-086 correction gives a returning device one additional fresh
connection after the first protected read fails with a native stack error
following Service Changed. The operation log records the typed read failure.
The [I-086 progress entry](PROGRESS_LOG.md#ot-0170a-recover-after-a-refreshed-bluetooth-connection-fails-i-086)
covers the Note20 trace and the host-tested recovery. Phone verification remains open.

The local I-083 correction rechecks Bluetooth when MeshTrail returns to the
foreground, after it reattaches to an existing service and when Android reports
that Bluetooth is on. Recovery uses the saved-board route or returns to Idle.
Manual retry rechecks permission and explains any refusal while preserving
the existing protected authorization and reset checks. See the
[I-083 host progress entry](PROGRESS_LOG.md#ot-0170a-recover-bluetooth-after-adapter-enable-i-083).
Phone acceptance remains open.

The local OT-0170a topic lets a visible app attach to an existing owner or
recover a bonded board through the same protected claim and initial snapshot.
The November 15 bench build requested Nearby Devices on the Find device tap
and refreshed the selected board profile while the app was visible, showing the
age of the last accepted read.
That session exposed I-050 and I-052. The local correction bounds a silent service
bind, retries the owned board after a link failure, and keeps the initiator's code
visible during the pairing window. See the [OT-0170a progress entry](PROGRESS_LOG.md#ot-0170a-recover-the-owned-board-session-and-retain-the-pairing-code).
The correction still needs phone verification.

I-053 restores V1-Test compilation by recording a denied Bluetooth state read
as its own trace reason. The host workflow checks V1-Test compilation and the
variant's JVM tests cover log write, reload, and export.

## Android text delivery

The A10 outbox holds short text while a previously verified paired board is
away. A current protected text session to that pairing sends the queue in
order. The app retries definite pre-send refusals within a fixed limit and
shows uncertain outcomes without repeating them. PR #294 supplies the live
protected provider in the opt-in Debug bench path. See
the [OT-0314 progress entry](PROGRESS_LOG.md#ot-0314-queue-meshtrail-text-while-the-board-is-away).
Phone and board acceptance remain open.

The app now stops adding traffic to a person or group whose messages aren't
acknowledged (D-276): after 2 unanswered messages in a row (in a group, none
acknowledged by any member) the chat pauses sending, says why and offers Try again;
any acknowledgement (also a late one) or any message heard lifts it, and quick
statuses, Need assistance included, are never paused. Host-tested in a topic, bench pending
([progress entry](PROGRESS_LOG.md#ot-0414-pause-sending-after-two-unanswered-messages-d-276)). Part of #118.
In chats outside a group a text the other device leaves a minute without an answer now counts too, also
when the device keeps it queued or refuses it as busy, and quick statuses wait their turn instead of
being refused while the device is busy (2026-12-11 bench, I-320 and I-322;
[progress entry](PROGRESS_LOG.md#ot-0426-send-pause-and-quick-statuses-with-a-busy-device-i-320-i-322)).
A text or quick status tapped while the app reads the board's status now waits its turn instead of being
dropped without a word, and any Send still turned away says why in its chat and is logged by check name
(2026-12-11 PM bench, I-330; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0428-a-chat-message-is-never-turned-away-without-a-word-i-330)).
Texts held while the other device is away now reach it in the order they were sent: newer ones wait behind
the oldest, which keeps its slow resend timer, and all follow at once when the other device is heard again
(2026-12-13 recheck, I-351; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0437-texts-held-for-an-unreachable-chat-arrive-in-the-order-they-were-sent-i-351-i-350-traced)).
Send stays on while the app is busy: a typed text tapped while an earlier request is out waits its turn, in tap
order, in chats outside a group and in group chats (2026-12-11 bench, I-334; host-tested in a topic, phone check pending;
[progress entry](PROGRESS_LOG.md#ot-0445-send-stays-on-while-the-app-is-busy-i-334)).
In a chat outside a group a waiting text whose chat paused meanwhile is now held back and named, not sent
(D-276; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0454-a-text-waiting-its-turn-in-a-chat-outside-a-group-is-held-if-the-chat-paused-meanwhile-d-276)).
End, Remove from contacts and Block follow D-295 and D-296 on the board: End keeps the other device trusted, so
either person can start the chat again from Contacts without a search, a code or an Accept, also while the other
device is not discoverable (a request only the two boards' contact secret can make); Remove makes the board forget
it; Block is silent: the board answers the blocked device nothing anywhere (requests, texts, its searches) and the
other side's chat stays as it was; a new "Only my contacts can ask to chat" setting; on the phone Start a chat from Contacts
starts it again by the contact's key, also with either device hidden, and Remove goes through the device
(host-tested in topics, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0438-end-remove-from-contacts-and-silent-block-on-the-board-i-352-d-295-d-296)).
A start-again request starts at most one pairing; one the other device never heard can still be played once later
(a pairing that cannot succeed), which the security note now states (I-372; host-tested in a topic;
[progress entry](PROGRESS_LOG.md#ot-0443-the-limit-of-d-304s-replay-protection-stated-and-tested-i-372)).
The 2026-12-14 bench on `4ed3c743` found the contact secret was never kept (the trust record needed room for two
copies in the small default NVS), so starting again and Unblock failed; fixed in a topic, with D-306 (after End
the other person's chat goes on by itself) (host-tested, bench pending;
[board entry](PROGRESS_LOG.md#ot-0446-the-contact-secrets-halves-are-kept-the-trust-record-no-longer-needs-room-for-two-copies-i-373),
[phone entry](PROGRESS_LOG.md#ot-0447-after-end-the-other-persons-chat-goes-on-by-itself-unblock-says-when-it-failed-d-306-i-373)).
On the 2026-12-15 bench starting again from Contacts worked; the restart after End did not, because a lost answer
was never sent again while the answering board's pairing waited; fixed in a topic (host-tested, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0448-a-start-again-answer-still-goes-while-the-answering-boards-pairing-waits-d-306-i-373)).
After that bench, a new chat by code with a device whose chat the other side ended replaces the old chat (no dead
end), and Unblock takes the device off the phone's contacts (host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0453-a-chat-by-code-replaces-the-old-chat-with-the-same-device-unblock-forgets-the-contact-i-373-d-296)).
Review follow-ups make a chat replacement and the trust carry-over safe across power cuts, log the default NVS
space for the trust list's cap, and guard the quiet restart (host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0450-follow-ups-from-the-d-295-to-d-306-reviews-power-cuts-trust-capacity-quiet-restarts-i-373)).
D-309 and D-313: a board sends a group member silent for 10 minutes one position per 30 minutes and the full rate
once it hears them, and a contact can be blocked from Contacts without an open chat (host-tested in a topic, bench
pending;
[positions](PROGRESS_LOG.md#ot-0456-a-group-member-silent-for-10-minutes-gets-one-position-per-30-minutes-d-309-d-313-i-338),
[block](PROGRESS_LOG.md#ot-0457-block-from-contacts-without-an-open-chat-d-309-i-340)).
The app now reads a leftover half-finished chat as "Not finished. End it or start again." (host-tested in a topic,
bench pending;
[progress entry](PROGRESS_LOG.md#ot-0458-the-app-says-a-leftover-half-finished-chat-is-not-finished-i-252)).
Two Android low findings of the 2026-12-10 audit are fixed: a second group Try again can no longer slip
out behind a quick status (A-5), and a look not saved on first open is said (A-21) (I-305; host-tested in a topic;
[progress entry](PROGRESS_LOG.md#ot-0469-android-low-audit-findings-a-5-and-a-21-i-305)).
End group now reaches the members, and the app names a group at Create, ends it for everyone and shows it ended
(I-158, I-381; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0474-end-group-reaches-the-members-the-app-names-ends-and-shows-ended-groups-i-158-i-381)).
The board now logs what became of each answer to its own start-again request (taken, read by the phone,
claimed, or ended unclaimed); the 12-16 R1 failure came from a begin that never reached the board (I-391;
host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0481-the-board-logs-what-became-of-a-start-again-answer-i-391)).
Those counters then showed the board holding the chat never received the answer: it sent at once, while that
board's radio was not yet listening again after its request. Answers now wait 400 ms (I-391; host-tested in a
topic, bench pending; [progress entry](PROGRESS_LOG.md#ot-0487-a-start-again-answer-waits-until-the-asker-listens-i-391)).
People nearby on 12-16 found no one because the other board was hidden; the board now logs its Discoverable
state at start and what became of each probe it hears (I-407; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0492-the-board-logs-what-became-of-others-probes-i-407)).
Clear now frees a group's message records, so a board is no longer limited to about four groups in its life
(I-160; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0473-clear-frees-a-groups-message-records-i-160)).
The boards' group store refused those erases, so on the 12-16 bench Clear freed nothing; it now erases them
(I-160; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0491-clear-frees-a-groups-message-records-on-the-board-i-160)).
Pairing no longer holds the board's main loop for over a second per step: the identity key is derived once
instead of on every read (I-418; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0501-the-boards-identity-key-is-derived-once-not-on-every-read-i-418)).
After a board restart the phone could start a chat again seconds after it had come back by itself, closing it for
a minute; a chat that works is no longer started again, and Request location with no fresh fix now gets "no
position right now" (I-411, I-412; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0494-a-working-chat-is-not-started-again-no-fix-answers-no-position-i-411-i-412)).
A text from someone the person removed from contacts now reaches them as a chat request with Accept / Not now
(D-328; I-415; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0502-a-removed-contacts-text-reaches-the-person-as-a-chat-request-i-415-d-328)).
Location sharing in a chat now stays on when the chat is started again with the same device (I-413; host-tested
in a topic, bench pending; [progress entry](PROGRESS_LOG.md#ot-0503-sharing-goes-on-when-a-chat-is-started-again-i-413)).
A Decline on a chat by code now reaches the asking board within seconds (a signed abort vote; I-414;
host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0504-a-decline-on-a-chat-by-code-reaches-the-asking-board-i-414)).
The phone now sees the radio's real state (ready, degraded, fault or unavailable) instead of "unavailable" always
(I-422; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0505-the-phone-sees-the-radios-real-state-i-422)).
After pairing, a board no longer waits a fixed 15 s before the chat can start: it stops once the other board
needs nothing more (I-419 board side; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0506-a-paired-board-stops-waiting-once-the-other-board-needs-nothing-i-419-board-side)).
Pairing no longer scans the flash for its storage budget about 200 times per attempt: the count is kept in RAM
and checked against a scan at each attempt's end (I-418 follow-up; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0509-the-pairing-namespaces-entry-count-is-kept-in-ram-i-418-follow-up)).
A board's request to start a chat again now stops once the chat has started, instead of repeating for 5 minutes
(I-419 board side; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0510-a-request-to-start-again-stops-once-its-chat-has-started-i-419-board-side)).
Opening a chat after pairing and its first key renewal no longer share one pass of the board's main loop
(I-418; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0513-a-chat-opened-in-a-pass-starts-its-keys-on-the-next-pass-i-418-chat-setup)).
The end of a pairing attempt and the opening of its chat no longer share one pass either (I-418; source-checked in
a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0516-the-pass-that-ends-a-pairing-attempt-opens-no-chat-i-418-end-of-pairing)).
The Link Test build now times each part of a long main-loop pass, to find the 1 s passes board A still has outside
the chat (I-418; source-checked in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0519-each-part-of-a-long-main-loop-pass-is-timed-i-418-board-a)).
A group pair now reserves its send counters 256 at a time, so a board sharing its position no longer stalls about
700 ms every 40 s renewing them (I-418; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0522-a-group-pair-reserves-its-send-counters-256-at-a-time-i-418-group-sending)).
The group messenger now asks whether it administers each group every 10 s instead of every 2 s, and a received
frame tries the open links before opening another (I-418; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0527-the-group-part-of-a-pass-asks-less-and-opens-fewer-links-i-418-group-refresh-and-receive)).
A member board can now leave its group: it sends a signed leave to the admin, which takes it off the roster
(I-425 board side, D-337; host-tested in a topic, app side and bench pending;
[progress entry](PROGRESS_LOG.md#ot-0530-a-member-can-leave-its-group-the-admin-takes-it-off-the-roster-i-425-board-side-d-337)).
A member whose board lost a group can join it again while the admin still lists it: the admin signs the same
members again and both boards take the new pair keys (I-427, D-338; host-tested in a topic, security review and
bench pending;
[progress entry](PROGRESS_LOG.md#ot-0529-a-member-whose-board-lost-the-group-can-join-again-i-427-d-338)).
End now ends only the chat: its location sharing choice is left as it is and lapses with the chat (I-431 board
side, D-335, D-346; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0536-end-leaves-the-chats-location-sharing-choice-as-it-is-i-431-board-side-d-335-d-346)).
Group rosters are now read again when they change (and every 60 s as a safety net), not every 10 s (I-418;
host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0528-group-rosters-are-read-when-they-change-not-every-10-s-i-418-group-re-reads)).
The safety-net readings now come every 10 minutes (I-418; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0535-group-roster-views-and-location-upkeep-read-every-10-minutes-as-a-safety-net-i-418)).
A request to start again, and the link beacons, now go while a chat waits for an unanswered key renewal, instead of
waiting about 2 minutes for it to end (I-419 board side; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0512-a-request-to-start-again-goes-while-the-chat-waits-for-an-unanswered-renewal-i-419-board-side)).
A chat code that finds no device now says so after a minute, instead of looking until the code runs out
(I-254; host-tested in a topic, phone check pending;
[progress entry](PROGRESS_LOG.md#ot-0468-a-chat-code-that-finds-no-device-says-so-after-a-minute-i-254)).
A host case now covers a chat whose verified record names another chat: the radio does not open it (I-191;
[progress entry](PROGRESS_LOG.md#ot-0475-a-host-case-for-a-chat-whose-verified-record-names-another-chat-i-191)).
Group join repeats now carry a random jitter and go on until the join's deadline, and a joiner resends Noise
message 1 when the admin's Reply comes again without Noise 2 (I-392; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0479-group-join-repeats-are-jittered-and-go-on-until-the-deadline-i-392)).
Group pair starts and bindings now have fixed signed-byte vectors (I-041; host-tested in a topic;
[progress entry](PROGRESS_LOG.md#ot-0476-fixed-signed-byte-vectors-for-group-pair-start-and-binding-i-041)).
Chat requests from others now wait on the board while the same owner's phone is away, up to 3, and are
forgotten for another owner (I-282; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0482-waiting-chat-requests-stay-while-the-same-owners-phone-is-away-i-282)).
The chat pass now logs where its time goes, step by step; the ~200 ms pass was already there at #444, not new in
#480 (I-396; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0480-the-chat-pass-logs-where-its-time-goes-i-396)).
The step logs named the cause: every readiness check re-read the chat's records; an idle pass now reads them
once, so it should take about 16 ms in place of about 200 (I-396; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0486-an-idle-chat-pass-checks-the-conversations-records-once-i-396)).
The protected link's context now carries the stored owner's generation, a fresh random value per owner (I-258;
host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0472-the-protected-links-context-carries-a-real-owner-generation-i-258)).
Old test notes and one backlog line no longer name an unrelated private project or a private folder path (wording only).
The location acceptance checklist now carries the D-286 to D-291 bench cases (I-345; documentation, every case
NOT RUN; [progress entry](PROGRESS_LOG.md#ot-0477-the-location-checklist-carries-the-d-286-to-d-291-bench-cases-i-345)).
Chats outside a group are now kept on the phone across an app restart: the history, and the sent texts the
other phone has not collected yet, which go again by themselves (I-236; one encrypted file; host-tested in a
topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0460-chats-outside-a-group-are-kept-on-the-phone-across-an-app-restart-i-236)).
Pair two devices (Debug) now says under its countdown that each phone has its own and that pairing has to
finish before the first runs out (I-056; host-tested in a topic, phone check pending;
[progress entry](PROGRESS_LOG.md#ot-0459-pair-two-devices-says-each-phone-has-its-own-countdown-i-056)).
A new worktree or clone is made buildable in one step: `tools/Initialize-Worktree.ps1` copies the two pinned
components Git does not carry, after checking them, and writes the Android SDK location (I-103;
[progress entry](PROGRESS_LOG.md#ot-0461-one-step-makes-a-new-worktree-buildable-i-103)).
The historical enrollment evaluation image links again (I-100; built, no device use;
[progress entry](PROGRESS_LOG.md#ot-0470-the-historical-enrollment-evaluation-image-links-again-i-100)).
A host test now keeps the two Serbian string files (Latin and Cyrillic) in step, string by string (I-123;
[progress entry](PROGRESS_LOG.md#ot-0462-the-two-serbian-string-files-are-checked-against-each-other-i-123)).
The Background connection switch now says when a start was refused after Android took it, and a device set
up anew has its kept group texts shown without notifications (I-214; host-tested in a topic, phone check pending;
[progress entry](PROGRESS_LOG.md#ot-0463-a-background-start-refused-later-is-said-a-device-set-up-anew-is-read-without-notifying-i-214)).
A text in a chat that never reconnects now reads "Not delivered" once its 24-hour resend window is over,
instead of "Trying again" for ever (I-238; host-tested in a topic;
[progress entry](PROGRESS_LOG.md#ot-0464-a-text-in-a-chat-that-never-reconnects-reads-not-delivered-after-24-hours-i-238)).
End chat, Block, Accept and the other chat actions now wait their turn while the app is busy, as Send does,
or say why (I-332; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0465-end-chat-block-accept-and-the-other-chat-actions-wait-their-turn-while-the-app-is-busy-i-332)).
Two wrong texts from the 2026-12-13 bench are corrected: the chat-by-code review card no longer says the
chat is named by the ID, and Add a person no longer says no name is set before the device was asked (I-349;
host-tested in a topic, phone check pending;
[progress entry](PROGRESS_LOG.md#ot-0466-two-wrong-texts-the-chat-by-code-review-card-and-the-add-a-person-footer-i-349)).
Sharing in a chat can now be read and stopped from the phone also while the chat is not Ready (reconnecting,
renewing its keys), by the chat's ID (I-380; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0467-sharing-in-a-chat-can-be-read-and-stopped-while-the-chat-is-not-ready-i-380)).
Settings now shows Discoverable as the device does it (off on an erased device with no name) and reads it again
on every connection (I-407 app side; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0493-settings-shows-discoverable-as-the-device-does-it-read-on-every-connection-i-407-app-side)).
A chat whose text went 2 minutes with nothing heard from the other board now says "Not answering since <time>"
and stays usable (D-324; I-394; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0489-a-chat-says-not-answering-after-two-minutes-with-nothing-heard-i-394-d-324)).
The "Your device isn't connected" note in a chat now goes once the device is back (I-406; host-tested in a
topic, phone check pending; [progress entry](PROGRESS_LOG.md#ot-0490-the-isnt-connected-note-goes-when-the-device-is-back-i-406)).
The logo screen shows again when Android reopens the app in a new process (I-433; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0540-the-logo-screen-shows-again-when-android-reopens-the-app-in-a-new-process-as-after-an-update-i-433)).
A QR join the devices stopped says it didn't happen and what to do (I-432; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0539-a-qr-join-the-devices-stopped-says-it-didnt-happen-and-what-to-do-i-432)).
End chat leaves this phone's location sharing as it was (I-431 app side, D-335; bench D9 recheck pending; [progress
entry](PROGRESS_LOG.md#ot-0538-end-chat-leaves-this-phones-location-sharing-as-it-was-and-a-new-chat-shares-again-i-431-app-side-d-335-d-346)).
The app opens on the logo with its launch checks; no look chooser (visual Batch 1 items 1.1-1.2, D-339; phone check
pending; [progress
entry](PROGRESS_LOG.md#ot-0533-the-app-opens-on-the-logo-with-its-launch-checks-no-look-chooser-visual-batch-1-items-11-12-d-339)).
Text with no colour of its own draws in the look's text colour, not black (I-429; phone look check pending;
[progress
entry](PROGRESS_LOG.md#ot-0531-text-with-no-colour-of-its-own-draws-in-the-looks-text-colour-not-black-i-429)).
Leave, End and Clear dialogs stay open through the Group tab's background reads (I-426; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0526-leave-end-and-clear-dialogs-stay-open-through-the-group-tabs-background-reads-i-426)).
A group's sharing stays reachable while the Group tab reads join progress or pair states, so the share chosen with
a join goes at once (I-424; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0525-a-groups-sharing-stays-reachable-while-the-group-tab-reads-join-progress-and-pair-states-i-424)).
The Required group join text says sharing stays on while MeshTrail is closed, in all ten languages (I-428; bench
pending; [progress
entry](PROGRESS_LOG.md#ot-0524-the-required-group-join-text-says-sharing-stays-on-while-meshtrail-is-closed-i-428)).
Text resends and the 24-hour resend window run on the elapsed clock, so a phone clock change neither stalls nor
rushes them (I-305 A-10; [progress
entry](PROGRESS_LOG.md#ot-0523-text-resends-and-the-24-hour-resend-window-run-on-the-elapsed-clock-i-305-audit-a-10)).
The production package inspector admits the two D-287 location permissions; a fresh release package passes it,
test-only diagnostics excluded (A8, OT-0321; [progress
entry](PROGRESS_LOG.md#ot-0521-the-production-package-inspector-admits-the-location-permissions-d-287-added-a8-ot-0321)).
A waiting Stop sharing is kept across an app or phone restart in one app-private file, and removed once the device
took it (I-380, D-333; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0520-a-waiting-stop-sharing-is-kept-across-an-app-or-phone-restart-i-380-d-333)).
A text sent before a chat came back Ready goes again as soon as it is Ready, oldest first (I-419; bench pending;
[progress
entry](PROGRESS_LOG.md#ot-0518-a-text-sent-before-a-chat-came-back-ready-goes-again-as-soon-as-it-is-ready-i-419)).
A code chat whose attempt ended before it was accepted says the code ran out of time or the other person stopped,
not "Pair two boards" (I-414; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0515-a-code-chat-whose-attempt-ended-says-so-not-pair-two-boards-i-414)).
A waiting Stop sharing goes to every chat the device lists with that device and is let go only once each took it
(I-380; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0517-a-waiting-stop-sharing-goes-to-every-chat-the-device-lists-with-that-device-i-380)).
A quiet restart that worked no longer holds back the next one for 10 minutes; only one that did not work does
(I-419; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0514-a-quiet-restart-that-worked-no-longer-holds-back-the-next-one-for-10-minutes-i-419)).
Stop sharing tapped while the chat is not connected now waits, says so, and the connected-device service sends it to the chat with that device as soon as the device lists one (also one started again), whatever screen is open, until the device takes it; a refusal such as "chat not Ready" sends it again (I-380; bench pending;
[progress entry](PROGRESS_LOG.md#ot-0507-stop-sharing-while-the-chat-is-not-connected-waits-and-says-so-i-380)).
A chat request the device holds now shows as a notification and a card on Messages; Accept starts the chat with no second tap (I-415
receiving side, D-271 request card; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0511-a-chat-request-the-device-holds-shows-as-a-card-on-messages-i-415-receiving-side)).
After a chat starts again, its waiting text goes as soon as the chat is Ready and Delivered follows within seconds
(I-419 app side; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0508-after-a-chat-starts-again-its-waiting-text-goes-at-once-and-delivered-follows-quickly-i-419-app-side)).
The asking phone now says "They declined" as soon as its device reports the other side's Decline (I-414 app side;
board side merged in #520; bench pending; [progress
entry](PROGRESS_LOG.md#ot-0498-the-asking-phone-says-they-declined-i-414-app-side)).
People nearby now reads its list while a chat is being started again, so a contact who answers is listed, marked
"In your contacts" (I-416; host-tested in a topic, bench pending; [progress
entry](PROGRESS_LOG.md#ot-0496-people-nearby-reads-its-list-while-a-chat-is-started-again-contacts-are-marked-i-416)).
End chat and Block with the phone's Bluetooth off now say "Your device isn't connected" in Chat options until the
device is back (I-406; host-tested in a topic, phone check pending; [progress
entry](PROGRESS_LOG.md#ot-0500-end-or-block-with-bluetooth-off-says-the-device-isnt-connected-i-406)).
Enter code now opens fresh instead of showing an earlier chat's result, and the keyboard's Done connects once the 6
digits are in (I-417; host-tested in a topic, phone check pending; [progress
entry](PROGRESS_LOG.md#ot-0497-enter-code-starts-fresh-and-done-connects-i-417)).
A text to someone who is away or removed this phone now says "Failed sending. Retrying." while the chat is asked to start
again (D-328; I-415 app side; firmware half and bench pending; [progress
entry](PROGRESS_LOG.md#ot-0502-a-text-waiting-for-a-removed-contact-says-waiting-for-them-to-answer-i-415-app-side-d-328)).
Request location now says "They have no location right now" when the other device answers without a fresh position
(I-412 app side; firmware half and bench pending; [progress
entry](PROGRESS_LOG.md#ot-0499-request-location-says-when-they-have-no-position-right-now-i-412-app-side)).
A chat the device is starting again (D-306) now stays open with its messages and says "Restarting the chat…"
instead of dropping to the Messages list (I-419; host-tested in a topic, bench pending; [progress
entry](PROGRESS_LOG.md#ot-0495-a-chat-being-started-again-stays-open-and-says-so-i-419)).
The message box now stops at the device's limit instead of taking more than one message holds, and a
"Joined" note goes once its group is left and cleared (I-395; host-tested in a topic, phone check pending;
[progress entry](PROGRESS_LOG.md#ot-0484-the-message-box-stops-at-the-limit-a-joined-note-goes-with-its-group-i-395)).
A D-306 chat restart cut short by a reconnect now goes again on the new connection instead of 10 minutes later,
and each restart step is kept in the app's operation log (I-373; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0485-a-chat-restart-cut-short-by-a-reconnect-goes-again-at-once-and-its-steps-are-logged-i-373)).
A chat started again shows its history straight after Accept, and a sent text shows Delivered within seconds
(I-395; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0488-a-restarted-chat-shows-its-history-at-once-a-sent-text-is-followed-every-second-i-395)).
The other person's shared position now reaches Chat options while the app's service runs; its turn was always
taken by another read (I-393; host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0483-the-other-persons-position-is-asked-for-while-the-service-runs-i-393)).
An End chat or Block that the link dropped before the device took it now says it was not sent, and the chat
stays as it was instead of being forgotten later (I-388; host-tested in a topic;
[progress entry](PROGRESS_LOG.md#ot-0478-an-end-chat-or-block-the-link-dropped-says-it-was-not-sent-and-leaves-the-chat-as-it-was-i-388)).
Group texts get the same: one tapped while the lane is held waits its turn, quick statuses always go,
and any group Send still turned away says why in the group chat and is logged by check name (I-331;
host-tested in a topic, bench pending;
[progress entry](PROGRESS_LOG.md#ot-0430-a-group-message-is-never-turned-away-without-a-word-i-331)).
On the board, a text the other board leaves unanswered no longer ends the chat's keys: the chat stays
Ready, so a second text (and with it the pause) and quick statuses can go, and the keys are renewed
beside the live ones. Host-tested in a topic, bench pending
([progress entry](PROGRESS_LOG.md#ot-0429-a-ready-chat-stays-ready-while-the-other-board-is-silent-i-320-i-322)).
On the 2026-12-13 recheck most "no answer" ends were ACKs that came back 4 to 8 s after the second copy,
and a key renewal that lost one handshake frame left a board without keys (the phone on "Setting up") for
about a minute. A DATA now goes three times and each renewal frame goes again until it is answered.
Host-tested and built in a topic, bench pending
([progress entry](PROGRESS_LOG.md#ot-0436-late-acks-and-lost-renewal-frames-no-longer-cost-a-chat-its-keys-i-335-i-350)).
A chat is named by the other device's own name (D-287): the two boards send their public names inside
the chat's authenticated session and the board reports it in the chat read; a device on older
firmware sends none and its chat keeps the Device ID. Host-tested and built in a topic, bench pending
([progress entry](PROGRESS_LOG.md#ot-0432-a-chat-shows-the-other-devices-own-name-d-287-i-336)).

## Heltec V4 radio memory (I-347)

On the 2026-12-13 bench both boards on main `f964317c` panicked 22 times in the radio's SPI path and
board B ended in a boot loop. Cause: internal RAM ran short (4,160 B less at start than `76f954d1`,
mostly the chat radio object), RadioLib's per-transfer SPI buffers fell into memory DMA cannot use, and
ESP-IDF 6.0.2 crashed cleaning up a failed bounce buffer. The bench target now has its own radio HAL that
copies every transfer through one DMA block made at start (a failed transfer becomes a radio error, not a
panic), the chat radio object lives in PSRAM (32 KB of internal RAM back), and every heartbeat logs free
internal and DMA memory. Host-tested and built in a topic; the bench recheck is pending
([progress entry](PROGRESS_LOG.md#ot-0435-radio-spi-no-longer-panics-when-internal-ram-runs-short-i-347)).

## Chat main-loop pass (I-353)

With a chat open each main-loop pass took about a second on the 2026-12-13 bench, which made ACKs late
(I-335). Measured on the host: the F5 check runs about 13 times per pass and reads the same 70 record
slots of the chat each time, but the chat storage kept RAM copies of only 48, so half of every check went
to NVS (about 1,570 lookups per pass). The chat storage now keeps 80 copies (+2,816 B internal RAM); no
check changed, and a Ready chat's passes read no NVS on the host. Host-tested in a topic; the bench reads
`loop_timing chat_max_ms` and the heap line
([progress entry](PROGRESS_LOG.md#ot-0442-a-chats-main-loop-pass-no-longer-waits-on-nvs-i-353)).

## Heltec V4 factory reset fixes

On 2026-11-11 the button factory reset on the Heltec V4 bench target was fixed
and bench-verified on one board: a reset right after pairing is no longer
refused, and the pairing window can no longer fail with `clock_rollback` after
a reset. Details and test results are in the
[progress log](PROGRESS_LOG.md). On 2026-11-12 the app-initiated reset and
the refusal of the old phone after a reset also passed on board A. No release,
signing or production acceptance is added.

On 2026-11-12 the bonded phone's reconnect after a board restart was fixed on
the same bench target: the board now confirms Android's Service Changed
indication instead of answering with an error that emptied the phone's service
discovery. Verified once on board A with one phone; details are in the
[progress log](PROGRESS_LOG.md).

Boards now give Android a recognizable Bluetooth name (the saved device name,
else `Trail-XXXXXX`) instead of "nimble". Checked on board A on 2026-11-12:
Android shows `Trail-XXXXXX` after pairing; a later rename in the app is not
picked up by Android until the board is paired again.

## Group messaging (V1)

The protected companion candidate binds Discover, Create, Read Roster and Stop
Trust to the retained board identity and protected group storage on Heltec V4.
It reads back signed rosters and retires the group's pair catalog entries after
durable distrust. Group-qualified enrollment and member traffic follow. Physical
acceptance remains open. See the [companion contract](security/GROUP_PAIRWISE_V1.md#protected-companion-commands).

V1 F5 uses the product SX1262 transport for first board pairing. The opt-in bench link test demonstrated unauthenticated beacons between two boards. Firmware R2a includes the reviewed pairing and storage changes (PRs #253-#255) and shows the pairing state on the board screen (PR #256). Android R2b starts or joins pairing on the protected BLE configuration lane and displays correlated firmware refusals; it passed full protocol and Android JVM validation. The startup screen shows the firmware version (D-081). The first two-board pairing session I attended (2026-11-15) reached the review pages, then board A overflowed its main-task stack; link-test builds now use a 24,576-byte main task stack. The November 20 bench session exchanged protected F5 status and F7 typed text between two boards and confirmed recovery after restarting each board separately. I-087 screen verification and the I-080 storage reuse candidate need separate physical evidence.

The interim MeshTrail bench uses [profile v2 at 925.100 MHz and 500 kHz](PROGRESS_LOG.md#ot-0005i-move-the-meshtrail-bench-to-9251-mhz) under D-135. Both Link Test boards need the new profile. The candidate awaits RF validation with me present. V1 frequency hopping is separate under D-133.

The second pairing session found that each board allowed only 2 pairing attempts in its lifetime; the capacity is now 32 and every refused start is logged with its reason (I-055). The third session found that the capacity change had broken the pairing storage index from the third attempt (I-058), and that the board started second never received the first board's hello (I-057); both are fixed. The fourth session got through the whole radio exchange, but ran out of the 2-minute window; the window is now 5 minutes (D-110) and storage reads are fast (I-066). The fifth session paired both boards; the remaining 26 s save and slow button polls came from repeated identity reads, now served from a verified RAM copy (I-068, I-069).

The product is renamed Limited Underground MeshTrail (decision D-089). The Android app shows the name with the Linked Route home-screen artwork (D-091, D-092). On the board, the startup screen shows the Linked Route symbol and MeshTrail, and the reset question reads "ERASE MESHTRAIL DATA?". The application ID, signing, Bluetooth setup label and storage keys are unchanged.

Step 1 of the [V1 group design](security/GROUP_PAIRWISE_V1.md#implementation-order), the signed roster with its acceptance and conflict rules, is implemented on the host and covered by `tests/host/group_roster_tests.cpp` (2026-11-13). Its independent review found seven issues, all fixed in the same change. Step 2 (one owner per pair, the binding both identities sign, epochs and interruption rules) followed on 2026-11-13; four versions were rejected in independent review, it was redesigned around a single group state (decisions D-072, D-073, D-074), and the fifth review accepted it (PR #249). Step 3a (group frame header, receiving rules and delivery state) followed on the host. Neither uses a selected signature algorithm or key derivation yet, and neither is wired to storage, radio or the app.

Step 3b reserves the sender's group message numbers durably against the full group and sender identities, and resumes above the last reserved range after a restart. See [OT-0305 Reserve durable group message numbers on the host](PROGRESS_LOG.md#ot-0305-reserve-durable-group-message-numbers-on-the-host). The [per-pair storage index](PROGRESS_LOG.md#ot-0305-index-durable-group-pair-storage-on-the-host) maps qualified peers to durable slots after the roster commits. The host candidate retains roster watermarks and issues a fresh incarnation when a pair slot is reused. The [durable receive window](PROGRESS_LOG.md#ot-0305-persist-the-group-receive-window-on-the-host) suppresses duplicates across host reopen and refuses delivery on uncertain storage. Step 3c adds the [durable roster owner](PROGRESS_LOG.md#ot-0305-persist-signed-group-rosters-and-apply-pair-changes-after-commit), [indexed pair records](PROGRESS_LOG.md#ot-0305-bind-group-pair-records-to-the-current-roster) and [D-120 board-receipt ACK](PROGRESS_LOG.md#ot-0305-acknowledge-durable-group-board-receipt) on the host. Authenticated Packet-v1 group routing, roster fragmentation and fetch, and target storage and wear verification remain open. Live lane rollback is now refused against the [retained verified image](PROGRESS_LOG.md#ot-0305-refuse-same-epoch-rollback-of-live-group-lanes). The [roster transaction workspace](PROGRESS_LOG.md#ot-0305-bound-the-group-roster-transaction-workspace) is bounded and guards callback reentry. The stock security gate now accepts a fully verified local dependency cache. The D-122 catalog is versioned and bounded to 1,413 serialized bytes. Durable D-074 replies and confirms now follow the [verified history transition](PROGRESS_LOG.md#ot-0305-persist-verified-group-catch-up-before-reply) and fresh owners hydrate validated roster consent and pair epochs before starting.

The MeshTrail App's A5 candidate uses the profile 5 protected group commands
from the Heltec roster lifecycle. The Group tab reads the signed roster,
creates a group with the selected location rule and stops trust for the
group selected from the current readback. See the [OT-0305 app entry](PROGRESS_LOG.md#ot-0305-show-protected-group-rosters-in-the-meshtrail-app).
Live Invite and Join replace the Debug practice: the admin board issues a
signed QR invite and the joiner board verifies and claims it once. See
[OT-0306 Add live Invite and Join on profile 5](PROGRESS_LOG.md#ot-0306-add-live-invite-and-join-on-profile-5).
QR join decisions are [retained durably on the host](PROGRESS_LOG.md#ot-0306-retain-qr-join-decisions-durably-on-the-host).
The boards bind their key agreement to the QR session with Noise XK on the
host ([OT-0306 Bind the QR group join to Noise XK on the host](PROGRESS_LOG.md#ot-0306-bind-the-qr-group-join-to-noise-xk-on-the-host)).
The [join exchange runs on the host](PROGRESS_LOG.md#ot-0306-run-the-qr-group-join-exchange-on-the-host)
and is [wired to the Link Test radio](PROGRESS_LOG.md#ot-0306-wire-the-qr-group-join-to-the-link-test-radio).
Both boards [review the join on their screen and button](PROGRESS_LOG.md#ot-0306-review-the-qr-group-join-on-the-board).
The admin board then [adds the joiner as roster N+1](PROGRESS_LOG.md#ot-0306-add-the-qr-joined-member-to-the-admin-boards-roster).
Both boards then [keep the pair's keys](PROGRESS_LOG.md#ot-0306-keep-the-keys-of-a-qr-joined-group-pair-on-the-board) (D-179).
The app [shows the join's progress](PROGRESS_LOG.md#ot-0306-show-qr-group-join-progress-in-the-meshtrail-app).
[Group texts now travel over the QR-joined pairs](PROGRESS_LOG.md#ot-0353-group-member-messages-on-the-board-f8)
(Link Test only): the admin reaches every joined member, a member reaches the admin, and the
admin's signed roster reaches each joiner. Members now [pair with each other](PROGRESS_LOG.md#ot-0383-introduced-pairs-between-group-members-i-159)
from the signed roster once the older member taps Accept, and rekey by themselves after a
restart (I-159, D-059), so a member's text reaches every member it has a pair with.
Host-tested; real phone and board acceptance remain open (three-board bench step M8).
Rosters now [keep the group's name and members' public names](PROGRESS_LOG.md#ot-0362-group-name-member-names-and-ending-a-group-for-everyone-i-158),
and the admin board can end a group with a signed last roster (OTGC op 9). Delivering it to
every member with resend (D-231) follows F8; host-tested, bench and app screens open.
The 2026-12-02 bench join stopped at COMPARE CODE; the board review now
[waits for the button owner between pages](PROGRESS_LOG.md#ot-0306-group-join-no-longer-cancels-at-compare-code-i-201)
(I-201, host-tested). Bench steps G4-G9 recheck it.
A Join, Create, Invite, Accept, Remove or Refresh tapped while the Group tab reads Join Progress or another
background read holds the lane now [waits its turn instead of "The group request could not start"](PROGRESS_LOG.md#ot-0444-a-group-action-tapped-during-a-background-read-waits-its-turn-i-202)
(I-202, host-tested in a topic, bench pending).
A group removed from the device (or that its administrator removed the device from) now [has Clear, which frees its place](PROGRESS_LOG.md#ot-0452-clear-a-removed-group-and-free-its-place-on-the-device-i-199-d-307)
for another group; the device keeps its message numbers, so rejoining it stays safe (I-199, D-307; host-tested in a topic, bench pending).
D-309 app choices are [in a topic](PROGRESS_LOG.md#ot-0455-app-choices-from-d-309-quiet-reconnect-disconnect-kept-try-again-oldest-first-86-byte-texts-i-270-i-249-i-354-i-030):
a connection the board refuses after dropping a slow request reconnects quietly once (I-270); Disconnect lasts until Connect,
also after reopening the app or a phone restart (I-249); Try again sends the oldest unanswered text (I-354); one-to-one
texts stop at 86 bytes (I-030). Host-tested, bench pending.
A paired-device text the other board acknowledged now reads ["Delivered to the device"](PROGRESS_LOG.md#ot-0357-paired-device-texts-say-delivered-to-the-device-i-213)
(D-247): the other phone may not have it (I-213, open for the direct-message delivery queue).
A member's group message numbers now [continue right after a restart](PROGRESS_LOG.md#ot-0353-no-false-lost-texts-after-a-member-restart-i-211)
(I-211, host-tested), so the app no longer reports skipped numbers as lost texts. Bench step M7b rechecks it.
After a board restart the app now [reads the new boot's group texts without reopening](PROGRESS_LOG.md#ot-0353-group-texts-show-after-a-board-restart-i-210)
(I-210, host-tested). Bench step M7b rechecks it.
Group members' positions now [go over the radio and show in Where people are](PROGRESS_LOG.md#ot-0366-group-positions-go-over-the-radio-and-reach-where-people-are-i-212)
(I-212, host-tested, Link Test). Bench step G17 rechecks it.
Opening a conversation now [clears its notifications](PROGRESS_LOG.md#ot-0377-opening-a-conversation-clears-its-notifications-i-221)
(I-221, host-tested). Bench steps C1-C6 recheck it.

A received Need assistance now [lights a locked phone with a full-screen alert and a readable lock-screen notification](PROGRESS_LOG.md#ot-0375-need-assistance-readable-on-a-locked-phone-i-222)
(I-222, host-tested). Bench steps N1-N10 recheck it.

The Background connection switch is now [remembered and turned back on when the app is opened again](PROGRESS_LOG.md#ot-0376-background-connection-switch-is-remembered-i-223)
(I-223, host-tested), and after a phone restart when the switch is On (D-257); Disconnect turns it off (D-258).
Bench steps B1-B12 recheck it.

## V1 tester build guards

A11 checks exist for both halves: the firmware refuses a production request on the
bench target or with bench switches on, and the Android Release APK now contains
only the real Bluetooth path and passes `-V1Production`. A product firmware
composition and release activation remain open. See the
[OT-0086a progress entry](PROGRESS_LOG.md#ot-0086a-guard-v1-tester-builds-a11).

## Android operation log and text export

PR #286 added the private, rotating 64 KiB operation log and the UTF-8 share
attachment. The F11 topic adds validated board readings to that log. In
Device → Help & support, Share sends the attachment to an app the tester
chooses. Save writes the same text through the Android file picker so the
tester can upload it and share a link. Phone acceptance covers both routes.
See the [logging progress entry](PROGRESS_LOG.md#ot-0341-connect-board-readings-to-the-meshtrail-operation-log).

## US frequency-hopping preparation

The D-140 work adds a host-only profile catalog and a simulated transmit
ledger for the 64-channel hybrid candidate. The two new host suites
exercise profile mismatch, the 236-byte admission cap, durable cursor
recovery and dwell at the final simulated send boundary. The board target
continues to select 925.100 MHz bench profile v2. Hopping transmit requires
a separately qualified timing/storage adapter, the permitted burst length
and the authorization basis for the exact configuration. See the
[OT-0005i host progress entry](PROGRESS_LOG.md#ot-0005i-prepare-us-hopping-profile-and-dwell-accounting).

OT-0361 adds the region plans for every region the app offers, as data and
validation only: only US915 transmits, on the bench profile; the other eleven stay
silent until the radio review (I-012). EU433 and CN470 are outside the Heltec V4
high-power model's band. See [radio regions](firmware/RADIO_REGIONS.md).

## Device parameters for logging

The Heltec V4 app task collects live readings with per-source age. A Ready
phone reads two pages of the same 212-byte snapshot through the protected
command lane. The app checks the complete record before displaying values or
adding them to the log. Firmware without the feature version still supplies
ordinary status. The opt-in F7 phone path can also read the F11 snapshot.
The NVS reading reports the last validated shared partition sample, with
pairing, roster, catalog and format seal in the same totals. BLE host stack
headroom is available in evaluation and connection diagnostics.
Bench verification covers age, update and reconnect on a
retained bond. See the [component guide](../firmware/components/device_parameters/README.md).

Debug and V1-Test builds have Settings → Diagnostics (OT-0397, I-242 step 1, built in a topic): the phone's Bluetooth signal for the link and these readings, including the board's last received LoRa packet RSSI, SNR, frequency and age, live on screen. While it is shown the app reads the snapshot every 3 s instead of 30 s and the link signal every 2 s. Host-tested; not yet seen on a phone ([progress entry](PROGRESS_LOG.md#ot-0397-app-diagnostics-screen-for-bench-signal-readings-test-builds)). Readings per other board (step 2) need firmware and protocol changes.

## MeshTrail Repeater pre-device work

The seven RadioLib command-header warning sites on the P1-Pro receive path have a source-bound bounds proof and host checks (I-011 closed for this exact candidate). The branch also documents keyless Repeater admission for current MeshTrail frames, a conditional US915 review profile (transmission still refused, I-012), the battery planning target and a receive-only power session kit. No device was touched; the bench power measurement needs a separate approved session. See the [bounds review entry](PROGRESS_LOG.md#ot-0266b-limited-underground-meshtrail-repeater-radiolib-bounds-review-i-011).

Relay over protected frames now has a host candidate (2026-12-01): the sender signs the exact Packet-v1 frame and the group with its identity key, and the Repeater checks it with public keys from the admin-signed roster before the existing forwarder queues it. Host tests cover admission, refusals and the forwarder releasing identical bytes; a relay power budget gives airtime and 72-hour cases from documented figures. No target compiles it, nothing transmits, and the Repeater's transmit stays refused. I chose the sender's signature as the relay authority on 2026-12-10 (D-277). See the [design](protocol/REPEATER_RELAY_ENVELOPE_V1.md) and [progress entry](PROGRESS_LOG.md#ot-0266b-meshtrail-repeater-relay-over-protected-frames-host-candidate). Part of #281.

## Wio Tracker L1 Pro radio-off build target

The Seeed Wio Tracker L1 Pro is an nRF52840 board, so the ESP-IDF Heltec application does not carry over. `firmware/targets/wio_tracker_l1_radio_off` is a build-only first step (D-045, D-234): the 41 shared component sources of the Heltec V4 default build compile unchanged for the nRF52840, with a board layer read from Seeed's Rev v1.3 schematic. The SX1262 is held in reset from `initVariant()` and Bluetooth is never started; nothing transmits. Step 2's storage part adds an internal-flash page journal behind the shared key/value interface the Heltec serves from NVS; the image only probes it read-only ([progress entry](PROGRESS_LOG.md#ot-0412-wio-tracker-l1-pro-internal-flash-storage-layer)). Bluetooth, display, buttons, GNSS, battery and radio are not ported. Never upload; the unit's SKU and PCB revision are unconfirmed. See the [target README](../firmware/targets/wio_tracker_l1_radio_off/README.md).

The Wio port is recorded in [Firmwright records](firmwright/README.md) (#370). Every pull request now runs the Firmwright checker (`tools/firmwright/fwr.py check`) in the Repository documentation check: typed references resolve, `caused-by` has its `causes` back-reference (D-248), required fields are filled, IDs are unique and never removed, and journal entries are append-only against the PR base ([progress entry](PROGRESS_LOG.md#ot-0372-firmwright-phase-3-linker-and-checker-on-every-pull-request)). On pull requests it also checks that commit hashes newly named in the records exist, that the trailers of new commits match the journal (`Wio-Stage:` on Wio commits from 2026-12-16), and that a risk marked `happened` names its problem ([progress entry](PROGRESS_LOG.md#ot-0471-firmwright-checker-checks-commit-hashes-commit-trailers-and-happened-risks-i-218)). From 2026-12-21 a pull request that changes a journaled device's files must add a journal entry for it, wherever the work was done ([progress entry](PROGRESS_LOG.md#ot-0541-firmwright-a-pull-request-that-changes-a-journaled-devices-files-adds-a-journal-entry-i-283-i-227)).

AI assistant sessions in this repository now capture and enforce the Wio records (Firmwright phase 2, #370): flash and bootloader commands are refused without my recorded go-ahead for the session, every build and flash is logged outside Git, and a session that touched the Wio cannot end without a new journal entry ([Capture and enforcement](firmwright/README.md#capture-and-enforcement), [progress entry](PROGRESS_LOG.md#ot-0373-firmwright-phase-2-agent-hooks-that-capture-and-enforce-the-records)).

## Heltec V4.3 build targets (board C)

The Heltec V4.3 (PCB print HTIT-WB32LAF V4.3) has a KCT8103L front end with different control pins from the V4.2 boards, so it gets its own build-only targets (I-085, #385). Board C is the assembled V4.3 (D-268). Records: [Firmwright V4.3 journal](firmwright/devices/heltec-v4.3/JOURNAL.md).

- `firmware/targets/heltec_v43_radio_off` (D-142, on main): the shared component sources of the Heltec V4 default build plus a V4.3 board layer that holds the front end unpowered and the SX1262 in reset from the second-stage bootloader on. No Bluetooth, Wi-Fi or radio. The KCT8103L mode table cites Heltec's LNA Guide (W-004).
- `firmware/targets/heltec_v43_radio_check` (OT-0396, D-266, D-267; on main since `507c459b`): the first image that turns the V4.3 radio on, a bench radio check. Own SX1262 command layer and the front-end sequence from the public research (W-008); radio held off until typed commands; the D-135 bench profile and Link Test beacons of boards A and B. Hard power cap per board and profile (SX1262 setting): −3 dBm on the bench profile (DTS grant 11.9 dBm, worst Heltec sample 10.63 dBm), −6 dBm on the US hopping profile, refused otherwise; first transmit −9 dBm. Host-tested and built (W-009). On board C (2026-12-08, with me present) the `507c459b` image faulted at bench step c4 when it received a 163-byte frame from board A: one SPI transaction over the ESP32-S3's 64-byte non-DMA limit. Nothing was transmitted. The buffer is now read and written in frames of at most 64 bytes (W-010). With the fixed image (`6f868752`) the same session made the first MeshTrail transmit on a V4.3: 11 of 11 beacons at SX1262 −9 dBm completed and were heard by board A, 249 frames received without error, LNA minus bypass 26.6 dB (W-011). Board C runs this image with the radio off; its Meshtastic flash is saved and verified. The 1 dB power steps were not run: board A's RSSI did not follow distance, so it cannot guard them (I-243).

Next: measure board C's output independently (board B as the receiver after an RSSI-versus-distance check, or an instrument), then the power steps up to the −3 dBm cap (W-009 c8, U-3). Needs a new go-ahead from me.

## MeshTrail Console pre-device work

The Windows simulator's Console link now carries the phone app's group member messages and direct conversation records (companion profile 5), checked against shared fixtures the firmware codec also checks, and the conversation screens show delivery from the Tracker's answers. The link's receive budget no longer drops ordinary chat traffic. No board or panel was used; I accepted the serial link design on 2026-12-10 (D-278): the first build trusts the wire inside the closed enclosure, and the screen may send messages and run one-to-one chats while group setup stays on the phone. The exact boards are still open. See the [Console entry](PROGRESS_LOG.md#ot-0262a-meshtrail-console-messages-over-the-local-link). Part of #345.

## Capture runner host verification

The I-027/I-048 change reduces path verification work by reading Windows file
attributes once per component. The security matrix gives each of two capture test
groups its own 300-second limit. Every request still rechecks its ancestors,
and a parent replaced by a junction is refused even when it leads to the same
file. See the [capture runner progress entry](PROGRESS_LOG.md#ot-0238c-speed-up-capture-runner-verification-i-027-i-048).
This change does not add device evidence.

## Host CI shards

CI runs the core host tests as five parallel shards that together run the
same tests as the local `Test-Host.ps1` default, in about 12 minutes instead
of 38. libsodium downloads use a cache only when the bytes equal the pins.
See the [CI shards progress entry](PROGRESS_LOG.md#ot-220-run-the-core-host-tests-as-parallel-ci-shards).

The Android V1-Test compilation job restores the Gradle wrapper and dependencies
from the Actions cache and retries rate-limited downloads, so Maven Central HTTP 429
no longer fails it on every fresh run (I-224, [progress entry](PROGRESS_LOG.md#ot-0382-android-ci-gradle-cache-and-retries-for-maven-central-rate-limits-i-224)).

The Android unit tests (`:protocol:test`, `:app:testDebugUnitTest`) and Debug lint now run in CI on
every change, in their own job beside the V1-Test compile, and the required host matrix gate needs
them (I-290, [progress entry](PROGRESS_LOG.md#ot-0423-android-unit-tests-and-debug-lint-run-in-ci-i-290)).
That job keeps its own download cache, with Robolectric's Android jars, so a run no longer fetches the
test libraries from Maven Central each time (I-329, [progress entry](PROGRESS_LOG.md#ot-0440-android-unit-test-ci-keeps-its-own-download-cache-i-329)).

## Development rules

On 2026-11-11 I ended the November 2 product freeze and its November 3
and November 4 exceptions. Development is active. Device sessions, signing, releases and merges
that publish or deploy each need my approval first. Two things need
no approval each time, by my standing decisions: pushing topic branches and
opening PRs for reviewed work (D-156), and merging a reviewed PR when every
check passes on its current head, it is up to date with its base with no
conflicts, and the merge publishes or deploys nothing (D-236). The
[working contract](../CONTRIBUTING.md#working-contract) has the current rules.

## Reproducible bench build

On 2026-11-13 the bench build was made independent of the checkout folder
(`-ffile-prefix-map`), and the clean-checkout steps were written down in the
[target README](../firmware/targets/heltec_v4_bench/README.md#building-from-a-clean-checkout).

## Firmware Loader release support

The bench target now reports a release generation (build option `OPENTRAIL_RELEASE_GENERATION`, 0 for development builds) and prints a `lu_ident` identity and health line after the boot self-check and with every heartbeat, for the Firmware Loader's first signed release (workspace decision D-063). See the [target README](../firmware/targets/heltec_v4_bench/README.md#release-generation-and-boot-identity-line). Built, not yet run on a board.

## Group design

Groups use pairwise delivery: each group message is sent once to each other
member over that pair's own protected link, with at most 6 members and no
group key. A new member pairs in person with the group admin only; the
admin-signed roster lets the other pairs set themselves up. The
[pairwise group design](security/GROUP_PAIRWISE_V1.md) passed an independent
security review with required changes, which revision 2 adds (automatic
rekey after reboot, tamper-evident rosters, member acceptance, stolen-admin
protection, storage limits, 80-byte group texts); nothing is implemented.

## Target qualification applicability

The approved D1 metadata correction records `HTIT-WB32LAF V4.2`, bounded
`US915` applicability and the existing `OTHP0/v1` layout in the
[bench target contract](../firmware/targets/heltec_v4_bench/target-contract.json),
consistent with the [target audit](testing/OT-0101c-TARGET-CONFIGURATION-AUDIT-2026-09-21.md)
and [partition CSV](../firmware/targets/heltec_v4_bench/partitions.csv).
This is qualification applicability only: `supported=false`, experimental status
and every capability, write and recovery boundary remain unchanged. It supplies
no operational support, certification, installation or RF authority.

The Firmware owner prepared only the contract's three values, their matching
host-test expectations and required continuity notes on
`fix/d1-target-contract-r6-2-20261110`. Nineteen target-admission groups pass.
Draft review/CI and a separate merge decision by me remain; the Loader inspection
pin is unchanged and any later repin is a separate Loader task. Full concrete
production-input acceptance remains open on
[LUF-0008b](https://github.com/Limited-Underground/Firmware-Loader/issues/37);
[OT-0101c](https://github.com/Limited-Underground/Trail/issues/191) retains its
original completed evidence scope. No physical or release acceptance is added.

## MeshTrail V1 design review

The [direct conversation proposal](security/DIRECT_CONVERSATIONS_V1.md)
covers F9/A6 through issue #100. The [location sharing proposal](security/V1_LOCATION_SHARING.md)
covers F10/A7 through issue #102. Since D-286 to D-288 location sharing stays
on until the person turns it off, from the device's own GPS when it has a fix,
otherwise the phone's: the board keeps each chat's and group's choice across
restarts and new keys, sends a position every 5 minutes and keeps pins current
for 12.5 minutes and shown for 20; Stop, End, Block, leaving a group and a rule
set to Off end it, including a position already queued
([progress entry](PROGRESS_LOG.md#ot-0433-location-stays-on-until-the-person-turns-it-off-d-286-to-d-288)).
In a chat, Request location asks the other device for a fresh position, only
when that person shares, once a minute
([progress entry](PROGRESS_LOG.md#ot-0434-request-location-in-a-chat-and-the-location-design-rewritten-d-288-i-339)).
Host-tested and built in a topic. The app part uses the version 2 commands: the
device's flags say whether sharing is on and where the position comes from, the
phone feeds its own fix in the background (with "Allow all the time") only
while the device shares and has no GPS fix, Request location shows while the
other person shares, and pins age by the device's word
([progress entry](PROGRESS_LOG.md#ot-0451-the-app-keeps-location-on-through-the-device-i-343)).
Host-tested in a topic; the bench remains. Profile qualification and device
acceptance remain open.
See [the protected phone link](PROGRESS_LOG.md#ot-0316-carry-meshtrail-location-over-the-protected-phone-link),
[location dispatch](PROGRESS_LOG.md#ot-0316-gate-meshtrail-position-and-stop-frames-on-the-current-lease)
and [location consent](PROGRESS_LOG.md#ot-0315-check-the-signed-group-rule-before-meshtrail-location-consent).

People nearby on the radio (I-287, D-282): a discovery frame already waiting in the
radio (a CAD back-off) now goes out only while the discovery owner still wants it, so
nothing is sent after Discoverable is turned off or the phone goes; one accepted chat
request at a time (audit A-9). Host-tested and built in a topic, bench pending
([progress entry](PROGRESS_LOG.md#ot-0421-people-nearby-a-discovery-frame-waiting-in-the-radio-goes-only-while-still-wanted-i-287)).

Direct conversations (F9). The first F9 host composition implements the direct consent
catalog, packet claim admission and retirement. It exercises the existing
protected request owner and the #302 allocator with a synthetic pairing
endpoint. A follow-up uses the signed F5 exchange to verify a direct peer and
transcript and wait for each board's consent before its Prepared receipt.
D-163 reserves eight direct scopes within the shared NVS budget. The host
composition binds stable catalog slots and the exact packet claim to a fresh
authenticated F5 session. Both boards must confirm before protected text is
eligible. End and Block fence that scope and release its storage after packet
borrowers drain. Block also covers an unwanted invitation before anyone
accepts it. The live route and device validation remain open. For A6, the
OTDC v1 command set gives the MeshTrail App invite, review, accept, decline,
finish, read, end, block, unblock and one-frame text, checked by the board
and the app against the same vectors. The app model opens the composer only
for a Ready conversation. The dispatcher carries it as profile 5 kinds
0x0c and 0x90. The board-side command owner (`ConfigurationDirectOwner`) now
answers every OTDC command from the consent owner: invite, review, accept and
finish only for the exact peer the attempt reviewed, read and read-blocked from
the catalog, end, block and unblock. Host-tested; Link Test boards use it since OT-0355. Still open: text and rekeys on
the Link Test radio, the received and delivery events to the phone, the screens
and device validation
([progress entry](PROGRESS_LOG.md#ot-0354-board-command-owner-for-direct-conversations-f9)). Link Test boards now run a conversation's pairing by code in the board pairing runtime, in that conversation's storage scope, only on a board without a board pair (D-232). Accepted conversations then renew their keys by themselves (D-059 part 2) and carry one-frame text with delivery state, one conversation on the radio at a time; the phone polls new texts and delivery (OTDC 12 and 13). The bench waits for app task 6 ([pairing](PROGRESS_LOG.md#ot-0355-direct-conversations-pairing-on-the-board-radio-f9), [text](PROGRESS_LOG.md#ot-0357-direct-conversations-text-on-the-board-radio-f9)). For requirement 7, the board side of location in a direct conversation is host-tested and built in a topic: the board sends its phone's leased position to the peer over the same lease and keeps the peer's latest position in memory, and the phone polls it with OTDC 14. The app side is built too (the share choice with the invitation, Share my location in the chat, the other person's distance, direction and age); the bench remains open ([progress entry](PROGRESS_LOG.md#ot-0388-location-sharing-in-a-direct-conversation-board-side-requirement-7)). App task 6 is built in topic: the Messages tab starts a chat with **Start a chat** / **Enter code** and shows each chat with history, delivery state, End chat, Block and Unblock ([progress entry](PROGRESS_LOG.md#ot-0386-meshtrail-app-chats-outside-a-group-app-task-6-a6-f9)); host-tested, bench pending (both boards without a board pair, D-232). For I-213 (D-264) the collected receipt is host- and app-tested in a topic: OTDC 12 names the sender's message ID, the receiving phone says OTDC 15 `collected`, the board sends an ACKed receipt to the other board (RAM only) and OTDC 13 reports phase 5 collected there; the sending app keeps the text in memory and sends it again until then, showing "Delivered to the device" and then "Delivered" ([progress entry](PROGRESS_LOG.md#ot-0395-collected-receipt-for-direct-texts-i-213)). The first chat bench (2026-12-08, sitting 1) stopped because the board's command gate refused every chat command, dropping both phones about 8 s after Ready (I-245); the gate now admits it after Ready, merged in #401 ([progress entry](PROGRESS_LOG.md#ot-0398-board-command-gate-admits-the-direct-chat-command-i-245)). The second chat bench (2026-12-09, sitting 2) started no chat. One cause, a half chat left by a dropped attempt that made every later accept with the same device answer stale (I-252), is fixed and host-tested in a topic, bench pending ([progress entry](PROGRESS_LOG.md#ot-0399-a-new-chat-code-replaces-a-leftover-half-chat-with-the-same-device-i-252)). D-271 checkpoint 1 removes every board button press between people: chats by code and the QR group join approve their own board pages, and Debug "Pair two boards" is approved on each phone (OTDC 16-18 approval slots, both Device IDs shown; board #403, app #404); host-tested and built in a topic, bench pending ([progress entry](PROGRESS_LOG.md#ot-0400-no-button-on-the-board-phones-approve-d-271-checkpoint-1)). Its first bench (2026-12-10) passed the QR group join with no press and stopped at the chat by code: the review refused a page its approver had approved as soon as it was shown, and the phone was not told; both are fixed and host-tested in a topic, bench pending ([progress entry](PROGRESS_LOG.md#ot-0400-bench-fix-code-chats-pass-the-review-and-a-failed-attempt-reaches-the-phone-d-271-checkpoint-1)). The sitting 2 attempt that got furthest dropped because the chat's final save blocked each board's main task for 4.5-6 s, so the phone's waiting request expired and the phone lost its link (I-255); pairing now makes at most one record save per service call (one step per call, the commit in four stages), and the direct storage caches its reads and scans the partition once per attempt, host-tested in a topic, bench pending ([progress entry](PROGRESS_LOG.md#ot-0403-pairing-saves-no-longer-block-the-board-for-seconds-chat-requests-wiped-i-255-i-246)). D-271 checkpoint 2 (people nearby, D-275) started: its first slice, the discovery frames, reply tokens and reply limits, is host-tested in a topic and not yet on the radio ([progress entry](PROGRESS_LOG.md#ot-0404-people-nearby-part-1-discovery-frames-reply-tokens-and-reply-limits-d-271-checkpoint-2)); its second, chat requests and answers between boards, likewise ([progress entry](PROGRESS_LOG.md#ot-0406-people-nearby-part-2-chat-requests-and-answers-between-boards-d-271-checkpoint-2)); its third, the phone commands (OTDC 19-25) and the board's discovery owner, host-tested in a topic ([progress entry](PROGRESS_LOG.md#ot-0417-people-nearby-part-3-phone-commands-and-the-boards-discovery-owner-d-271-checkpoint-2)); its fourth puts it on the Link Test board's radio with the pairing kept to the picked key, host-tested and built in a topic ([progress entry](PROGRESS_LOG.md#ot-0419-people-nearby-part-4-on-the-boards-radio-and-the-pairing-keeps-to-the-picked-key-d-271-checkpoint-2)). The app gets two looks, Dark (default) and Light, chosen on first open and in Settings (D-274), host-tested in a topic ([progress entry](PROGRESS_LOG.md#ot-0405-app-look-dark-or-light-chosen-on-first-open-and-in-settings-d-274)).

Pair two boards approval (I-324): on the 2026-12-11 bench the phones' approvals never reached the
board, so each attempt ended at the review on Cancel; the board path is host-tested with approvals
seconds and half a minute apart, and the board now logs its wait for the phone; the app side is open
([progress entry](PROGRESS_LOG.md#ot-0425-pair-two-boards-approvals-apart-and-the-board-logs-its-wait-for-the-phone-i-324)).

Chat renewal (I-288, D-282, the I-255 class): renewing a chat's keys now takes one flash step per
main-loop pass (retire, catalog save, each step of the packet claim) instead of up to about 20 writes
and erases in one call, and the board logs each pass's time. Host-tested and built in a topic, bench
pending ([progress entry](PROGRESS_LOG.md#ot-0422-chat-renewal-takes-one-flash-step-per-main-loop-pass-i-288)).

Restart with a chat open (I-321, I-323): a board that ever had a chat refused, at boot, to let chats
use the radio, because the board pair's boot check counted the chats' packet records as its own
history; End then could not finish. The board pair now asks only about its own history, and an
unfinished End stays ending and is finished by the board. Host-tested in a topic, bench pending
([progress entry](PROGRESS_LOG.md#ot-0424-a-restarted-board-opens-its-chats-again-end-always-finishes-i-321-i-323-i-322)).

## F12 host validation

The counter store now checks consistency across committed slots before
making a new reservation. The deterministic host regression covers refusal
and checks that the store stays intact. Current companion tests use the new
source and historical operator tests use their pinned original input.
My bench plan tracks open
target persistence and retirement evidence under issues #204 and #205.
Final admission remains open under issue #88.

The F8 group pair lanes now refuse a lost lane record under kept pair keys: once
a pair's four lanes have started, its key record carries a mark (same record,
same size), and a marked pair with any lane record missing stays closed instead
of restarting a counter at 1 or a replay floor at 0. A counter or replay slot cut
between its two writes reads as erased, so a cut write no longer closes a pair
for good. Host-tested, not yet on the boards
([progress entry](PROGRESS_LOG.md#ot-0237e-f12-security-checks-a-lost-group-lane-record-is-refused)). Part of #88.

For the power cut on the boards (bench row B12), a Link Test only switch,
`OPENTRAIL_F12_CUT_TEST`, builds a cut image that logs and holds for 8 seconds
after each send counter or receive floor write (body, then committed), so I
can cut power at that exact state. A production build refuses the switch,
and it needs the Link Test build. `tools/f12_cut_watch.py` beeps at the chosen
write and checks the log afterwards. Host-tested; not yet run on the boards
([progress entry](PROGRESS_LOG.md#ot-0237e-f12-b12-power-cut-hold-at-counter-and-receive-floor-writes)). Part of #88.

## Firmware host composition

[OT-0005i](https://github.com/Limited-Underground/Trail/issues/75) has a local,
uncommitted host candidate on isolated topic
`host/ot0005i-committed-authority-20261109`, based on
`1cc2c4f09428b120e504fc2ace665eda2ced2b88`. The existing Firmware owner owns
the implementation/test/runner scope; Foundation owns shared documents.
The selected [Packet-v1 host profile](security/PACKET-V1-HOST-PROFILE.md)
passed eligible OT-0237e host-candidate admission. Full target/security and
production acceptance remain open under their original requirements.

The [committed-enrollment producer](../firmware/components/companion/include/opentrail/committed_enrollment_authority.hpp)
checks the real committed owner, durable journal/membership, full Ed25519
identities, group64, exact epoch and current generation for every query/command
check. Its original signed deadline uses that owner's validated clock/context.
The [Packet service](../firmware/components/companion/include/opentrail/companion_packet_service.hpp)
now composes private selected session keys, durable counter/replay interfaces,
exact-byte retry/protected ACK handling and the actual Heltec driver lifecycle.
Four distinct fresh stores are required. Cleanup retains retirement uncertainty
and touches only resources actually acquired by this service. One undrained
plaintext slot backpressures further data admission; the caller must drain it.
An already-arrived authenticated ACK is resolved before a due retry.

The inactive [owner-channel export](../firmware/components/companion/include/opentrail/companion_packet_owner_channel.hpp)
implements the frozen OTY0 query/response using the same concrete GATT callback
and persistent authority, actual promoted controller/inner-session state, live
reauthorization, current committed enrollment and actual service/driver state.
It refuses malformed, stale, changed, reentered or uncertain state instead of
reviving cached authority. No target registers this handler or activates the
production profile; Android remains unchanged.

The [composed host suite](../tests/host/companion_packet_service_tests.cpp)
passes 68 scenarios, including cleanup failures, unacquired-resource preservation,
two-message receive-slot ownership and ACK-at-retry ordering. Thirty accepted
objects and source/dependency identities are checked before and after execution.
Independent behavioral review passed for this local host composition. The earlier
producer proof retains its own 14-family, eight-cancellation-boundary and 28-paired-
context scope. The tests use real state machines with isolated storage/hardware
I/O, fixture issuer/protected store and a fixture peer; they do not establish a
target issuer, physical driver behavior, BLE identity pin or Android acceptance.

The reviewed local candidate is ready for a separate publication/adoption decision.
Full OT-0005i, OT-0312 and c/d/e target/production requirements remain open; do not
release Android authenticated messaging from this host result. OT-0168c custom
diagnostics remain paused at my direction. Physical operations, production
activation, signing, source publication and merge require separate authority.

### Protected quick statuses (F6 and A3)

The OT-0313 Link Test candidate carries all four fixed statuses through
the protected F5 radio session and the Command and Stream from PR #294.
Developer Debug reads the independently provisioned bench record. Each
board arm allows one status to send and one to receive. A peer-board ACK
and the receiving phone's status display are separate observations.

See the [F6/A3 progress entry](PROGRESS_LOG.md#ot-0313-send-quick-statuses-between-phones-through-paired-boards)
and a local report (not in this repository) for the exact tests and artifacts.
The 2026-12-09 bench (S2) failed on the phones: F6 mode kept no conversation history, so a refused
second status hid the delivered one and a received status vanished when the arm ended (I-257).
[OT-0402](PROGRESS_LOG.md#ot-0402-f6-quick-statuses-stay-in-the-paired-conversation-i-257) keeps them in
the saved paired conversation. The two-board, two-phone check still needs me at the bench.

## Current recovery handoff

<!-- current-handoff:start -->
| Field | Current pickup state |
| --- | --- |
| Reviewed | 2026-11-22 |
| Task | OT-0005i — D-163 combined board storage, part of firmware issue #75. |
| Owner | MeshTrail Firmware owns the shared Heltec storage adapter, exact lane schema, restore refusal and host tests. |
| Scope | Keep the 1 MiB state partition. Narrow the exact packet lane keys, share the exclusive 16,128-entry guard and prove the format transition before live scope integration. |
| State | D-163 storage merged in PR #308. The November 20 F5/F7 board observation predates the new schema. Diagnostic attempt 981e43cff4914a948386933fb3edb7fb retains its bounded evidence and consumed grant. |
| Source | D-163 topic based on 2caff09b92e9f4028537c2d832bcc4ebf05d9c70. Historical diagnostic firmware SHA-256 553ece87073b81ee9045b9704e204a52dcf9d931e274e22952b0411735052283, APK 7b9b25e84a0b3ab07c48ef9f3995174f9f72245e35a3978452ed380e57795d7c, execution manifest b17ca4113cd116d99d716bbaa420ec61d96e9a4f319e88be0a7aa888a16471fc. |
| Verified | The host adapter checks a fresh store, full active layout, projected capacity and write-space refusal, interrupted schema and claim writes, and factory reset. The prior app adapter refuses sealed media without touching the retained records. Both Heltec Link Test builds passed. |
| Blocker | Native flash interruption, flash wear, reclaim timing and service-level restoration need bench evidence with me present. Live group pair and direct storage owners are future increments. |
| Next action | Use a separately approved bench session to qualify the new storage and its exact restore route. The F7 phone and I-087 display acceptance steps remain under their own gates. |
| Restrictions | D-156 covers review and publication of the local bundle. Physical operations and merges require my separate approval. |
| Latest record | [OT-0005i Refuse exhausted enrollment journal prepares](PROGRESS_LOG.md#ot-0005i-refuse-exhausted-enrollment-journal-prepares). See the [D-163 storage record](PROGRESS_LOG.md#ot-0005i-qualify-combined-board-storage-d-163), the [F7 phone record](PROGRESS_LOG.md#ot-0312-integrate-phone-text-with-the-outbox-and-group-command-lane) and the [I-087 record](PROGRESS_LOG.md#ot-0005i-keep-the-meshtrail-board-pairing-result-visible). |
| Evidence access | Candidate images, host receipts, restore-refusal evidence and source bundle are kept locally, not in this repository. Historical diagnostic primary root is Recovery-Records/Trail-G3-Console-Gate-20261102/physical-g3/981e43cff4914a948386933fb3edb7fb and its grant is consumed. |
<!-- current-handoff:end -->

The separate [QR Invite and Join host contract](PROGRESS_LOG.md#ot-0306-add-the-qr-invite-and-join-host-contract)
binds signed first contact, both local approvals and typed durable receipts.
Live Invite/Join and RF acceptance remain open.

### F11 logging handoff

| Field | Current pickup state |
| --- | --- |
| Reviewed | 2026-11-22 |
| Task | OT-0341 — F11 device parameters and A8/A9 logging and export (issues #125 and #103). |
| Owner | MeshTrail Firmware owns the Heltec acquisition and protected reply. MeshTrail App owns polling, display and text export on feat/v1-logging. |
| Scope | Collect board parameters with age, read one snapshot over the protected link, display board readings and export the redacted log by user-selected share or file save. |
| State | F11/A8/A9 host candidate. Historical diagnostic attempt 981e43cff4914a948386933fb3edb7fb retains its accepted exchange and consumed grant. |
| Source | Topic feat/v1-logging rebased onto main 1270b61faeb94586967e77bbfc8f255108c29e6e, including D-163 storage (#308) and the protected quick-status route (#305). Historical diagnostic firmware SHA-256 553ece87073b81ee9045b9704e204a52dcf9d931e274e22952b0411735052283, APK 7b9b25e84a0b3ab07c48ef9f3995174f9f72245e35a3978452ed380e57795d7c, execution manifest b17ca4113cd116d99d716bbaa420ec61d96e9a4f319e88be0a7aa888a16471fc. |
| Verified | The topic includes the firmware collector from PR #280 and the Android text export from PR #286. The focused regressions cover authorization, page ordering and deadlines, structured log export and the Android file-save path. |
| Blocker | Real board readings, retained-bond compatibility, email receipt and cloud link access require a test with me present. |
| Next action | Review the verified bundle under D-156. Arrange one authorized Heltec V4 and Android session. Check status age, reconnect, text attachment and cloud link access with the actual recipient. |
| Restrictions | Host validation and topic review. Board, signing, merge and release each require my approval. |
| Latest record | [OT-0341 Connect board readings to the MeshTrail operation log](PROGRESS_LOG.md#ot-0341-connect-board-readings-to-the-meshtrail-operation-log). Previous [I-087 record](PROGRESS_LOG.md#ot-0005i-keep-the-meshtrail-board-pairing-result-visible). |
| Evidence access | Source and host tests are in the topic. Exact command results and builds are kept locally, not in this repository. Historical diagnostic primary root is Recovery-Records/Trail-G3-Console-Gate-20261102/physical-g3/981e43cff4914a948386933fb3edb7fb and its grant is consumed. |

## F7 paired phone text

PR #294 adds the opt-in phone path to main. Developer Debug requires the
independently provisioned record and live OTY0 proof for the exact recipient.
The A10 outbox waits for that protected attachment. F7 admits one typed send
and receive per board RF arm under the existing F5 limits and ACK rules.
The F8 group lane still requires a confirmed Snapshot. I-080 keeps a 32-slot
pool with durable claims and fresh generations. I-087 keeps the local OLED
pairing result visible through the messaging handoff.

The November 20 board-only session passed on 3cd0e123 before storage reuse.
I-080 host checks covered 104 authenticated exchanges across 13 restarts and
248 simulated claim interruptions. Phone-to-phone acceptance requires both
provisioned Debug phones, compatible restoration and an approved
session. Power loss, wear, the I-087 panel and slow-save timing still need
their own checks. See the
[F7 record](PROGRESS_LOG.md#ot-0312-integrate-phone-text-with-the-outbox-and-group-command-lane),
[I-080 record](PROGRESS_LOG.md#ot-0005i-reuse-retired-f5-packet-storage-i-080)
and [I-087 record](PROGRESS_LOG.md#ot-0005i-keep-the-meshtrail-board-pairing-result-visible).

The current reading path is [architecture](architecture/README.md) and
[protocol selection](protocol/README.md). Source/history retrieval, exact binary
retrieval, source rebuild, rebuild equality and runtime/data restore are distinct
claims. No documentation build or review increases product acceptance.

### Historical recovery checkpoint — October 25, 2026

The checkpoint below is preserved as dated history. Its host-development
permission and next-action wording are superseded by the current working contract;
its recorded evidence and unresolved exceptions remain intact.

**Checked October 25, 2026.** Trail firmware and the Android app share this
repository. I accepted a bounded source-recovery baseline on October 23
and permitted ordinary **host-only** development. The five
[OT-0340 recovery exceptions](testing/OT-0340-TRAIL-SOURCE-RECOVERY-2026-10-23.md)
remain open. This does not accept device behavior, a release, or publication.

At this October 25 checkpoint, the approved working checkout and GitHub `main` matched
`510e48bd39e1ba699cc5d9b77e4285977a13732b` after
[PR #61](https://github.com/Limited-Underground/Trail/pull/61) through
[PR #65](https://github.com/Limited-Underground/Trail/pull/65) passed required
checks and merged. Local working changes may still exist; inspect Git status and
preserve task-specific work before editing overlapping files.

The [OT-0170a host matrix](testing/OT-0170A-HOST-MATRIX-2026-10-24.md) records
a completed bounded Android host child; its parent and physical device work are
open. The [OT-177 C01 host report](testing/OT-177-C01-HOST-SCHEMA-EVIDENCE.md)
records published synthetic schema tests. OT-0177a-1 remains Todo; full C01-C12
execution, privacy, Save/Share, device and parent acceptance remain open.

[MeshTrail V1 Project #1](https://github.com/orgs/Limited-Underground/projects/1)
owns current task scope, status, priority and dependencies. Its
[Firmware view](https://github.com/orgs/Limited-Underground/projects/1/views/2)
and [Android App view](https://github.com/orgs/Limited-Underground/projects/1/views/3)
route the components without duplicating items. Check the selected live item,
its parent and the [working contract](../CONTRIBUTING.md#working-contract).

**Next safe action:** choose one current Project item, inspect its affected
files and retained working changes, and follow its applicable host-only gate.
Resolve the remaining OT-0340 exceptions through their recorded evidence.
Firmware installation, physical Android pairing, coherent end-to-end messaging,
release and publication each require separate evidence and authority. Existing
host validation and source-recovery results are bounded by their stated setup;
they do not establish those product gates or change V1 progress credit.

## Current accepted capabilities

[OT-0300 Android retention/sharing reconciliation](testing/OT-0300-RETENTION-RECONCILIATION-2026-09-23.md) is accepted. Later accepted ownership, group/block, consent and support-export requirements now have explicit policy precedence; historical release-plan approval is not current-candidate admission. No new storage or sharing permission is introduced. [OT-0302 protected settings](testing/OT-0302-PUBLIC-PROFILE-SETTINGS-2026-10-01.md) and [OT-0301 ordered setup completion](testing/OT-0301-SETUP-COMPLETION-2026-10-01.md) are accepted for their validated host scopes. Current protected readbacks verify name, region and public profile before a single setup-to-Messages transition; live connection loss or uncertainty cancels that transition. Physical UI acceptance remains open. Saved region/visibility enable neither RF nor public discovery; no release distribution or V1 credit.


[OT-0303 reset recovery](testing/OT-0303-RESET-RECOVERY-2026-10-01.md) is accepted for its validated host scope. Verified app-reset cleanup has accurate manual Android pairing guidance and an explicit fresh-setup action guarded by the exact live completion state. Receipt/store/runtime fault and isolation models, the affected Android matrix and independent review pass. System-bond removal and real-phone reset/recovery remain physical gates. No firmware, release or V1-credit change.

OT-0247d corrected physical trial is accepted. [OT-0238b reconciliation](testing/OT-0238b-PRODUCT-ENROLLMENT-RECONCILIATION-2026-09-23.md) identifies unresolved product bootstrap and retained-identity/exact-epoch semantics before product integration. Durable fresh-session storage already exists and should be reused. I accepted the [product design](security/PRODUCT_ENROLLMENT_REKEY_DRAFT_V1.md) on 2026-09-23. [Host identity binding, local review and durable preparation](testing/OT-0238b-LOCAL-PREPARATION-2026-09-23.md) are candidate components. [First-enrollment host composition](testing/OT-0238b-FIRST-ENROLLMENT-2026-09-23.md) now connects provisioned identity, fresh possession, consumed local review, durable invitation/activation and membership gates. [Retained pairing and fresh rekey](testing/OT-0238b-RETAINED-REKEY-2026-09-23.md) now have host composition and interruption coverage. Matching committed peers can start a fresh exact-next-epoch session; uncertain-state repair and physical target adapters remain unfinished. [Trusted screen/button adapter and full display layout](testing/OT-0238b-REVIEW-DEVICE-PORT-2026-09-23.md) now have host coverage; product enrollment activation remains unwired. [Target-boundary reconciliation](testing/OT-0238b-TARGET-INTEGRATION-BOUNDARY-2026-09-23.md) preserves the accepted V1 physical-access limitation; hostile flash rollback protection is not a new V1 gate. [Dormant target identity storage/reset binding](testing/OT-0238b-IDENTITY-NVS-2026-09-23.md) adds exact NVS ownership, uncertain-write refusal and stale-instance invalidation during reset. That initial adapter was dormant. [Retained identity startup and retirement](testing/OT-0238b-RETAINED-IDENTITY-2026-09-24.md) now load an existing identity after reset restoration and before BLE callbacks, and retire loaded identity before containment/reset cleanup. Empty storage never provisions a new identity at boot; absent or corrupt identity leaves enrollment identity unavailable while existing BLE operation continues. No signing or request-activation surface is exposed by this increment. [Leased target display and complete OLED layout](testing/OT-0238b-DISPLAY-LEASE-2026-09-23.md) add serialized review ownership, reset preemption, full-frame rendering and failure concealment. [Target BOOT/reset arbitration](testing/OT-0238b-BOOT-ARBITRATION-2026-09-23.md) now owns checked button/time sampling, reset priority, post-render observations and a fresh-release barrier. Existing normal and contained reset paths use this owner; starting an enrollment review still has no production caller. Trusted request admission, remaining storage composition and product routing remain open. This is not product-ready enrollment. No new device work is required for this host increment.

The [selected phone request boundary](testing/OT-0238b-SELECTED-REQUEST-2026-09-24.md)
adds a pending-only protected configuration action after confirmed Ready, with
exact cancellation on disconnect, loss, expiry, delivery failure and reset.
The current Android app cannot send it. Local review, durable activation,
retained recovery and physical acceptance are still open. The
[approved sequencing correction and guarded handoff](testing/OT-0238b-CANDIDATE-HANDOFF-2026-09-30.md)
resolve the prior scope/order conflict: isolated candidate evidence precedes
OT-0237e selection, and OT-0005i retains final production enrollment binding.
The host handoff carries the exact live request and original deadline through
local review and preparation. Its public candidate and local authority seam are
evaluation-only; no target/Android producer or production trust root is enabled.
The [concrete first-enrollment session](testing/OT-0238b-CANDIDATE-SESSION-2026-09-30.md)
now owns actual identity/generation allocation, review, possession, invitation,
durable activation and status exchange in host tests. It preserves cancellation
through final commit and detaches the phone only after success. Interrupted
writes retain their actual durable state. The
[concrete retained-session rekey](testing/OT-0238b-CANDIDATE-REKEY-2026-09-30.md)
now loads matching committed records and runs fresh signed comparison, exact-next-
epoch activation and protected status exchange. It uses a dedicated durable boot
store, rejects old traffic and refuses uncertain records without repair.
[Session containment](testing/OT-0238b-CANDIDATE-CONTAINMENT-2026-09-30.md)
retires traffic and verifies revocation/reset tombstones. The
[integrated candidate reset](testing/OT-0238b-CANDIDATE-RESET-2026-09-30.md) now
composes the existing executor, fixed-capacity storage erasure and reconstructed
startup gate; stale session owners cannot act after reset. The
[reviewed candidate recovery](testing/OT-0238b-CANDIDATE-RECOVERY-2026-09-30.md)
now authenticates eligible interrupted commitments, completes their public records
and composes fresh exact-next-epoch activation and status exchange. Unverifiable proof,
torn records and unprovable mixed states remain refused. The
[full session display/input composition](testing/OT-0238b-CANDIDATE-DEVICE-SESSION-2026-09-30.md)
now uses the actual review, Heltec input, leased display and OLED owners through
first enrollment, rekey and supported recovery, with truthful exact cleanup.
The [fresh clock/input binding](testing/OT-0238b-CANDIDATE-CLOCK-2026-09-30.md)
now refreshes real input/time inside the authority bracket without consuming
queued reset events. All 63 current-source suites and both affected build pairs
pass; advancing-time setup/rekey/both recovery flows each exchange eight statuses.
SDK I/O and elapsed costs are simulated; production scheduling/latency remain
unmeasured. Required revision-2 host candidate scope is covered. Separate target lifecycle/security, production selection/binding and physical acceptance remain under their owning tasks.
OT-0238b revision 2 host candidate is accepted.
The [OT-0238c isolated target preparation](testing/OT-0238c-TARGET-PREPARATION-2026-09-30.md)
passes 108 focused groups, the complete 65-suite matrix, independent review
and two matching builds. Its actual target caller, sparse NVS and inert USB
client now keep test data separate from original settings. The named area
repurposes part of OTA0 and requires exact capture/provision/restore.
The [host controller/custody core](testing/OT-0238c-HOST-CONTROLLER-2026-09-30.md)
now passes both focused suites, independent review and the complete 67-suite
matrix. It relays device-generated records with fresh human checkpoints and
preserves six-span originals through sequential restoration/recovery.
Its I/O, flash and observations are injected and simulated. The [concrete ROM/passive USB/private prompts](testing/OT-0238c-USB-ADAPTER-2026-09-30.md)
are now composed by the [isolated runner and complete procedure](testing/OT-0238c-RUNNER-PROCEDURE-2026-09-30.md).
Computer preparation passes focused tests, independent review, the complete
73-suite matrix and actual isolated child admission. Synthetic native-window
smoke passed; real usability and device I/O remain unmeasured. Exact request,
private identity/profile inputs and a fresh one-case grant are still required
before separately authorized two-node acceptance. OT-0238c stays In Progress.
The [current first-case audit](testing/OT-0238c-FIRST-CASE-PREPARATION-2026-10-01.md)
refreshes the stale image with a matching current-source build pair and passes
assembly-only admission. The missing two-role six-span original acquisition
is now [implemented and host-validated](testing/OT-0238c-ORIGINAL-CAPTURE-2026-10-01.md):
live ROM-held freshness precedes candidate grant consumption, and per-role
custody/release handles early failures. All 76 final suites, independent
review and both actual isolated entrypoints pass with additive runtime v3.
Both exact-unit static profiles and the private capture request are now
[prepared and independently sourced](testing/OT-0238c-LIVE-TEST-PLAN-V3-2026-10-01.md).
One authorized [physical setup attempt](../tests/hardware/OT-0238c-FIRST-V3-2026-10-01.md)
captured both originals but stopped before enrollment. Its separately authorized
October 2 restoration-only continuation verified B's original restoration,
boot and my usual-screen acknowledgement, then closed both custody ledgers.
A was already restored and received no device operation in that continuation.
First enrollment and all remaining lifecycle/production gates remain open.
No trial replay, V1 credit or public website capability change.
The [host-only guarded-read and diagnostic correction](testing/OT-0238c-HOST-EFFICIENCY-2026-10-02.md)
passes independent review, the final 76-suite matrix and both actual
isolated v4 entrypoints. Original capture/freshness now use 26/12 worker
launches instead of 74/36 in the actual-worker/simulated-SDK fixture,
with full fresh guards and unchanged sweeps/deadlines. Physical speed
and the previous failure cause remain unproven. The [v4 first-case inputs and complete trial plan](testing/OT-0238c-LIVE-TEST-PLAN-V4-2026-10-02.md)
passed current-bound admission before one authorized
[v4 physical attempt](../tests/hardware/OT-0238c-FIRST-V4-2026-10-02.md).
Both candidate writes and guarded boot operations verified, but execution expired
before a retained first-enrollment checkpoint; authenticated statuses were 0/8.
Both six-span originals, original boots, handles, my usual-screen observations
and custody/lease release are verified within the common 60-minute ceiling.
The saved fault is `candidate_case / deadline_expired`; post-return clock checks
can mask an earlier controller failure, so the earliest failing step is unknown.
The [startup observation correction](testing/OT-0238c-STARTUP-DIAGNOSTICS-2026-10-02.md)
is host-validated: returned failures survive both later clock checks, nine fixed
startup boundaries are durable, and post-write expiry retains unique sequences.
Independent review, all 10 affected Python suites (231 tests), additive v5 admission
and both actual isolated inert entrypoints pass. Deadlines, wire commands and
firmware remain unchanged; the previous earliest physical cause is still unknown.
The [startup-only diagnostic](testing/OT-0238c-STARTUP-PROBE-2026-10-02.md)
now passes independent review, 10 affected suites / 260 tests and additive v6
inert admission. It installs/queries only A, retains exact HELLO/BOOTSTATUS
observations and restores both original custody roles; it never starts enrollment.
The [authorized startup_A observation](../tests/hardware/OT-0238c-STARTUP-A-2026-10-02.md)
failed at `hello_A / deadline_expired`, with eight progress markers and no
accepted HELLO/BOOTSTATUS result. Both originals, boots, my final ACK and
custody/lease closure are verified; a same-ceiling restoration-only continuation
finished B's unchanged-original sweep/boot without B writes. The physical cause
and B's earlier secondary cleanup category remain unknown. Current enumeration
timings do not explain a full five-second expiry. The [terminal timing and
separate cleanup-failure correction](testing/OT-0238c-TERMINAL-TELEMETRY-2026-10-02.md) now
passes independent review, 10 affected suites / 291 tests and additive v7 inert
admission. It distinguishes pre-write, I/O and post-parse boundaries without
changing guards or deadlines. Historical physical causes remain unknown.
The [authorized v7 startup observation](../tests/hardware/OT-0238c-STARTUP-V7-A-2026-10-02.md)
retained a full command write, 33 reads and 80 received bytes, but no parsed
HELLO reply before post-read deadline expiry. Both originals, original boots,
real screen ACK and custody/lease closure pass; no cleanup failure or recovery.
That attempt's received content and firmware boot stage remain unknown. The
[bounded startup observability correction](testing/OT-0238c-STARTUP-OBSERVABILITY-2026-10-02.md)
now passes actual firmware-entrypoint and producer/collector host checks,
10 combined suites / 330 tests and both isolated v8 entrypoints. It preserves
late-byte classifications, records internal startup boundaries, and corrects
reading from an absent USB driver after installation failure. That defect is
not established as the physical cause. Two fresh diagnostic firmware builds
match all nine artifacts and fit the existing recovery span. The subsequent
[authorized v8 startup test](../tests/hardware/OT-0238c-STARTUP-V8-A-2026-10-02.md)
passed fresh READY and BOOTSTATUS zero in about 121/119 ms. Both originals,
boots, real screen ACK and final custody/lease closure are verified; no cleanup
failure or recovery. Image-path admission was corrected before consumption with
byte-identical private copies and unchanged authority/deadlines. Prior physical
causation remains unproven. The [enrollment startup preparation](testing/OT-0238c-ENROLLMENT-STARTUP-2026-10-03.md)
now probes each role immediately after boot, then admits fresh operation leases.
First/retained/recovery host composition, 344 tests and additive v9 package
admission pass; unchanged firmware builds are reused. The
[authorized v9 first case](../tests/hardware/OT-0238c-FIRST-V9-2026-10-03.md)
passed A startup, then stopped at B's guarded boot transition before enrollment.
Both originals/readback/boots and closed resources are verified; my final
screen ACK is absent and its separate expiry is recorded. The precise B cause
remains unproven. [Bounded host ROM attribution](testing/OT-0238c-ROM-FAILURE-DIAGNOSTICS-2026-10-03.md)
now passes 352 tests with unchanged rejection/security/deadline behavior.
The [host preparation budget correction](testing/OT-0238c-BUDGET-FIT-2026-10-04.md)
now replaces duplicate candidate sweeps with once-only live custody proof and
atomic recovery ownership. Static review precedes authority; phase-specific
reserves include the actual worker's admission overhead. A pinned old/current
worker comparison demonstrates refusal before an under-budget SDK write.
Final affected validation and successor package evidence belong to that report.
The [v10 physical trial](../tests/hardware/OT-0238c-FIRST-V10-2026-10-04.md)
passed both installations, boots and startup checks, then stopped at A's FINISH
refusal after the computer checkpoint advanced before my physical
button gesture. Both originals and final usual screens are independently
verified and released. The [short-popup and retained-backup correction](testing/OT-0238c-RETAINED-RETRY-2026-10-04.md)
passes 389 affected tests with independent source review. It reuses the verified
backup with one fresh guarded equality sweep. The [v11 retry](../tests/hardware/OT-0238c-FIRST-V11-2026-10-04.md)
passed both startups but expired at the unacknowledged MY ID checkpoint;
original restoration and resource release are verified, final runtime visual
ACK absent. Computer-side correction requires independent review before further
device access. The [computer-side popup correction](testing/OT-0238c-POPUP-READINESS-2026-10-04.md)
adds early native-desktop refusal and a separate one-shot final observation.
The current wrong-desktop defect is reproduced natively; historical v11 cause
is not uniquely established. Consumed v9/v10/v11 plans remain historical. Physical
lifecycle/production gates stay open; no V1 credit.

The [visible-launch and neutral-readiness increment](testing/OT-0238c-VISIBLE-LAUNCH-2026-10-05.md)
adds a fixed owner-terminal entry point, TEST ONLY visibility probe and
human-only practice receipt. The 456-test, 14-suite matrix, 25-test postmatrix
preparation check and 24-test admission-helper correction check pass. The
initial offline binding and corrected replacement binding each passed two
independent reviews; actual original pins and physical equality remain unknown.
My first command returned `lock_policy_unavailable` before a popup. My
screenshot showed “Screen saver (None)”; a read-only query found a stale
activation flag but no configured screen-saver executable. The guard falsely
refused; its narrow correction passed independent source review. A fresh labeled neutral check matched the generated word and position, recorded
both clicks and clearing, and confirmed readability for me. The separate
four-checkpoint computer-only practice completed in 85.349 seconds, a lower
bound only. One separately authorized physical trial failed at
`finish_A / target_refused` after MY ID for A/B and PEER A; B PEER and
compare-code were not reached. Physical-button acceptance and exact target
cause are unknown. Both candidates and original six-span images were restored
and verified; original boots, handle/lease/journal closure passed independent
review, and I confirmed both usual screens. The shared 120-second
window is unchanged. Prior v12 evidence remains accepted (408 affected host
tests and a focused 72-test independent review). No enrollment acceptance or V1
credit was earned; website status is unchanged.

The [physical-button confirmation repair](testing/OT-0238c-BUTTON-CONFIRMATION-2026-10-05.md)
passes independent source review, 483 Python tests, 865 compiled groups,
two matching current-source firmware builds and 30 private preparation tests.
The new v14 package passes synthetic admission and static binding review.
Device comparisons require device-confirmed Button 1 gestures; one final
restoration chat reply replaces the extra computer acknowledgement.
The [current physical first-case attempt](../tests/hardware/OT-0238c-FIRST-2026-10-06.md)
passed both candidate boots and all six device-button confirmations, but failed
at `commit_B / deadline_expired` under the shared 120-second enrollment window.
Checkpoint time alone consumed 102.640 seconds; exact B commit delivery/apply
remains unknown. Both originals, boots, my final screen reply and custody
release passed independent closure review. OT-0238c stays In Progress; enrollment,
later lifecycle and production acceptance remain open, with no V1/public credit.
The [neutral setup readability correction](testing/OT-0238c-READABILITY-2026-10-06.md)
responds to my report of hard-to-read labels. Larger probe-only text and grouped
coordinates pass 53 focused tests. The neutral-only 300-second popup/720-second
launcher correction passes 59 focused tests, 37 preparation checks and independent
review; I completed its actual visible setup and reported easy labels.
Firmware, device/practice fonts, attestation and physical deadlines are unchanged.
The [computer-only timing isolation](testing/OT-0238c-TIMING-ISOLATION-2026-10-06.md)
passes 12 actual host-controller/USB-client cases and three actual target-code
checks with independent review. Expiry before or after a COMMIT write/reply can
produce the same saved failure; the historical B delivery/apply boundary remains
unknown. Separate host and target tests do not prove combined physical timing
fit. The [bounded COMMIT/READY timing diagnostics](testing/OT-0238c-COMMIT-TIMING-2026-10-07.md)
now pass 311 affected host tests, focused failure/equivalence checks and independent
source review. They distinguish guard, write, reply/parse and final decision
boundaries using existing query counters and clock samples. Deadlines, fresh
authorization and USB operations remain unchanged. No new physical result or
historical B delivery conclusion follows. The [bounded reply batching correction](testing/OT-0238c-REPLY-BATCHING-2026-10-08.md)
passes 247 affected host tests and independent review. Fully queued long replies
avoid artificial 64-byte splits while each actual read retains fresh checks;
startup reads, parser rules and deadlines remain unchanged. Physical latency and
timing fit remain unmeasured. The v16 capsule passes independent provenance/copy
review, isolated verification and deliberate inert refusal. Full trial admission
remains separate. The [reviewed successor launcher binding](testing/OT-0238c-LAUNCH-BINDING-2026-10-08.md)
passes 35 interactive and 16 template/preclock wrapper tests, source/static
admission and independent literal/repoint review. The familiar launcher path
now points to v16; my instructions and limits are unchanged. Historical
records and original launcher bytes are preserved. That preparation itself ran
no native readiness or device test. The subsequent October 8 visible word/position
check and human-only practice passed, but computer coordination stopped before
any grant or device action. The [pre-device resume correction](testing/OT-0238c-PREDEVICE-RESUME-2026-10-08.md)
passes 76 affected host tests and three real read-only Windows process checks.
It preserves historical checks and requires fresh approval before one current
readability/ready popup; physical clocks and v16/core inputs remain unchanged.
Final static, succession, binding, owner-plan and literal-launcher reviews pass,
with an isolated import-path regression and the familiar CMD repointed to the
reviewed resume bytes. The October 9 launch I authorized then stopped before
current readiness or any device action; its original terminal category is UNKNOWN.
The [historical-readiness correction](testing/OT-0238c-HISTORICAL-READINESS-2026-10-09.md)
separates pinned historical evidence from current native admission, retains fresh
authority checks and saves bounded terminal failure metadata. Its affected host,
pure/static, exact-bootstrap and read-only current-native gates pass independent
review. That host correction itself ran no new popup/device attempt.
The subsequent [October 9 physical FIRST case](../tests/hardware/OT-0238c-FIRST-2026-10-09.md)
passed on both exact V4.2 nodes: six device confirmations, successful COMMIT/READY
and eight authenticated USB-bridge status transfers. Final READY B retained
21.138 seconds of the original shared deadline. Both six-span originals, boots,
closed handles/custody and my actual screen confirmation pass independent
review. No RF claim follows. Retained/revoke/rekey/recovery and broader Android
protected-BLE/direct-LoRa acceptance remain separate; full OT-0238c stays In Progress.

The [retained-session preparation](testing/OT-0238c-RETAINED-PREPARATION-2026-10-09.md)
now binds the exact restart/rekey case through reviewed fixed inputs, my fresh
intent and derived authorization. All 91 affected external host tests and the
actual pure-template/isolated bootstrap checks pass. The familiar launcher is
repointed to independently reviewed inert bytes; firmware/core/originals and
passed practice remain reused. The [October 10 retained attempt](../tests/hardware/OT-0238c-RETAINED-2026-10-10.md)
passed the initial enrollment and eight statuses, then failed at automatic restart
before generation 2. Both originals, boots, my screen confirmation and closed
custody are independently verified. The [computer-only restart correction](testing/OT-0238c-RESTART-DIAGNOSTICS-2026-10-10.md)
preserves sanitized first-rejection details and passes the affected tests, including
the isolated permitted rerun of an environment-blocked case. The past physical
cause remains UNKNOWN. The [reviewed diagnostic successor](testing/OT-0238c-RESTART-PACKAGE-2026-10-10.md)
is assembled and connected to the familiar launcher without execution. Exact
runtime succession, 63 affected host cases, collector/static/bootstrap gates and
independent reviews pass. The [October 11 attempt](../tests/hardware/OT-0238c-CAPTURE-MISMATCH-2026-10-11.md)
stopped before candidate installation on a retained NVS mismatch. Automatic
release failed; sequential Button 2 restarts I authorized returned both
usual screens. Automated custody remains unresolved and failed journals are
preserved. The [computer-only mismatch/release correction](testing/OT-0238c-CAPTURE-MISMATCH-2026-10-11.md)
passes all 137 affected host tests and independent final-source review.
Candidate admission remains blocked on mismatch. The [reviewed recovery-gated
successor](testing/OT-0238c-LAUNCHER-RECOVERY-2026-10-11.md) is assembled and
connected to the familiar launcher without execution. All 124 launcher/policy
tests and 16 disposition tests pass. The old hold and all 39 historical files
remain intact; manual screen observations do not prove automated closure.
The dedicated diagnostic controller, launcher and receipt consumer pass 25
focused host cases and four maintained-session simulations; final independent
review approved their frozen sources. The [authorized recovery inspection](../tests/hardware/OT-0238c-RECOVERY-INSPECTION-2026-10-11.md)
now completed with reviewed evidence: both five-span original firmware checks
and single guarded restarts passed; I confirmed usual screens. Current
NVS differs on both nodes and is preserved separately; strict freshness stopped
at A NVS. New diagnostic custody is closed; historical hold/baseline remain
unchanged and candidate entry blocked. Actual-runtime admission exposed and
corrected a fourteen-source versus thirty-six-file inventory check before device
access; 26 affected tests and actual-capsule regression pass. The [current-settings
correction](testing/OT-0238c-CURRENT-SETTINGS-CHECK-2026-10-11.md) now reuses five
immutable firmware backups and captures/verifies/restores exact fresh settings
for each attempt. Only PHY calibration differs in the inspected live payloads;
the historical trigger remains unknown. The finite inspection evidence gate,
281 local host cases and exact v2 package passed independent review. The familiar
launcher preparation was followed by the [October 12 capture-only pass](../tests/hardware/OT-0238c-CAPTURE-RELEASE-2026-10-12.md)
and the separately authorized [retained-rekey USB pass](../tests/hardware/OT-0238c-RETAINED-REKEY-2026-10-12.md).
Initial enrollment, both guarded restarts, fresh-key activation, 8 + 8 authenticated
USB statuses, eight actual device confirmations and expected old-epoch refusal
passed. Both exact current-attempt original sets/settings, original boots,
handles/custody/leases and my fresh usual-screen confirmation passed independent
closure review with no first or cleanup failures. Historical failed journals and
holds remain preserved; the prior failure cause is not established by this pass.
Only this retained-rekey USB case is accepted. RF, Android protected BLE, revoke,
factory reset/recovery and full OT-0238c remain separate open gates; no V1 or
public website capability credit.

2026-10-20: OT-DEV-001 was reflashed with the known-good `heltec_v4_bench` application
image (SHA-256 `3705d4dc…`) and completed fresh companion enrollment and phone
connection ([my reported note](../tests/hardware/OT-DEV-001-CONNECTION-2026-10-20.md)).
The OT-0238c retained/rekey USB case passed 2026-10-12; revoke, factory reset/recovery
and RF acceptance remain open.



[OT-0237b startup/entropy host admission](testing/OT-0237b-ENTROPY-STARTUP-HOST-2026-10-01.md)
passes twenty actual-entrypoint cases and the complete 74-suite security matrix.
A fresh current-source candidate compile passes after the reuse gate detected
accepted settings inputs newer than the historical image. Host failure/refusal,
nonsecret partial intent and reconstructed-owner behavior are source-bound;
physical RNG quality, SDK behavior, target restart and power interruption remain
unobserved. Full OT-0237b/security acceptance remains open; no production selection,
V1 credit or public website capability change.

[OT-0168b reset composition](testing/OT-0168b-RESET-COMPOSITION-2026-09-30.md)
corrects seven retained confirmation-test namespaces omitted from ordinary
factory reset. Actual marker/user/bond ports and the shared executor pass 26
new composition groups; precommit preservation, interrupted cleanup and receipt
non-authority are covered. All three affected firmware configuration pairs
rebuild reproducibly. Computer implementation is accepted;
OT-0168c retains separate physical acceptance.
No production completion, V1 credit or public website status change is claimed.

[OT241 diagnostic trials](testing/OT-241-DIAGNOSTIC-TRIAL-PREPARATION-2026-09-16.md)
closed with both originals independently restored. The first reached comparison
while the user was away; the same-image retry measured a TX completion deadline
at handshake 3, A/RFPOLL (2060 ms, two attempts/one completion). The user saw a
brief code on retry, but no controller comparison prompt occurred. Normal screens
were confirmed after the first attempt; both normal screens were also confirmed after retry restoration.
[OT242 TX completion correction](testing/OT-242-TX-COMPLETION-CORRECTION-2026-09-16.md)
passes its host matrix and reproducible builds. Its single authorized physical
trial reached matching-code comparison and both user button confirmations, then
failed at activation step 1, B/RFPOLL. The earlier TX deadline did not recur;
A completed 3/3 transmissions and B 1/1. A reported authority/clock fault 3 and
B session fault 6; the exact cause remains unproven. Both originals and saved
states were independently restored, verified and reset, custody closed, and the
user confirmed normal screens. The subsequent host reproduction and diagnostic
provenance correction are accepted with a passing 43-suite matrix, all affected
target builds and reproducible enrolled artifacts. This identifies expiry at its
rejecting check without resampling afterward; it does not prove the physical
cause or fix activation.
[OT243 polling/NVS correction](testing/OT-243-NVS-POLLING-COST-2026-09-18.md)
now preserves fresh durable reads while eliminating repeated size queries for
previously validated slots. The full host exchange passes within its unchanged
window, with 33.2% fewer SDK gets; 43 suites and reproducible enrolled builds
pass. This is host/build evidence, not physical latency or activation acceptance.
The [OT244 controlled two-Heltec trial](testing/OT-244-CONTROLLED-RADIO-TRIAL-2026-09-18.md)
reached both local confirmations, then failed at activation1 B/RFPOLL with
authority/clock fault3 on both nodes. Original applications/state are verified
restored and custody closed; the user confirmed both normal screens. Exact clock guard
and timing remain unproven. The [OT245 independent-idle replay](testing/OT-245-INDEPENDENT-IDLE-REPLAY-2026-09-18.md)
shows only107-133ms additional elapsed time in the tested10s-delay cases; a47s
synthetic delay reproduces the failure with idle on/off. It does not establish
physical cause. The [OT246 failure capture](testing/OT-246-FAILURE-CAPTURE-2026-09-18.md)
is now implemented and validated: original rejecting samples, target button/phase
times and host command/transport costs. The 44-suite matrix, three affected target
builds, reproducible enrolled artifacts and final Python follow-up pass. One exact
instrumented trial is now closed: B rejected at the exact invitation-expiry check,
4ms past deadline, after accepting confirmation with31.984s remaining. A sent the
first activation control, but B returned28 WAIT polls before expiry. Source review
found the receiving radio is not rearmed after the final handshake before that
transmission. [OT247 complete-flow review](testing/OT-247-END-TO-END-RADIO-AUDIT-2026-09-20.md)
corrects guarded receive rearming and per-byte host reads;97 Python tests and
the updated composed flow pass. Its baseline sensitivity cases expire after5 or3
statuses. The [OT-0247c host correction](testing/OT-0247c-RADIO-WORK-CORRECTION-2026-09-21.md)
now passes all eight deliveries and cleanup in both modeled sensitivity profiles;
my acceptance is recorded. [OT-0247d host preparation](testing/OT-0247d-HOST-PREPARATION-2026-09-21.md)
bound the corrected candidate. The [single physical trial](testing/OT-0247d-PHYSICAL-2026-09-22.md)
completed activation and seven of eight statuses, then expired in B's sender-side
RFPOLL. Both original states are restored and normal screens confirmed. Actual
confirmation polling and delayed-completion rearm costs exceed the modeled command
path. The [OT-0247e actual-bridge replay](testing/OT-0247e-HOST-REPLAY-2026-09-22.md)
completes eight deliveries but does not reproduce physical expiry; its synchronous
serial adapter omits measured empty/partial-read guard work. Quantified residual
evidence is accepted. The [OT-0247f asynchronous model](testing/OT-0247f-ASYNC-SERIAL-MODEL-2026-09-22.md)
now closely matches aggregate reads/guards but still completes eight deliveries.
Matched activation/status phases remain slower physically; production correction
and physical acceptance remain open. OT-0247f evidence is accepted. The
[OT-0247g correction](testing/OT-0247g-GUARDED-COMPLETION-2026-09-22.md) is implemented
locally: nine nominal paired replays deliver eight statuses, with measured savings.
Its report corrects the earlier asynchronous immediate-button model and nominal
result claim. All 44 final host suites, both affected builds, enrolled reproducibility and
independent lifecycle review pass; OT-0247g is accepted;
the [approved corrected-candidate trial](testing/OT-0247d-G-PHYSICAL-2026-09-23.md)
now physically passes three handshakes, four activations and eight statuses with
zero faults/receive errors and stopped radios. Both original firmware/state spans
were independently restored/read back, both reset, custody closed without recovery
retry, and I confirmed normal screens. My task acceptance is recorded. Phone
integration, broader lifecycle and V1 completion remain open; the later
[retained-rekey USB case](../tests/hardware/OT-0238c-RETAINED-REKEY-2026-10-12.md)
is accepted separately. No public website
status or weighted V1 credit changes from this trial alone.

The [integrated enrollment candidate](testing/OT-240-INTEGRATED-ENROLLMENT-2026-09-16.md)
combines durable fresh-session allocation, retained signed enrollment, actual
NVS storage, independent activation and fixed-status exchange over USB or
explicitly armed evaluation radio. The combined host matrix, supplemental
operator tests and reproducible target builds pass. The original physical attempt
failed before comparison. The pacing correction then passed focused validation
and matching builds, but its physical trial refused at handshake stage 3 before
comparison. Exact operation and root cause remain unknown. Both originals were
restored/readback-verified/reset, custody is closed, and the user confirmed both
normal Trail screens. Integrated host reproduction now demonstrates the injected
storage-cost/driver timing mechanism; GPIO-edge plus command/idle ticking passes
18 cases, maintained input-loop regression and one clean affected build. Physical
cause remains unproven; no new physical proposal or RF fixed-status acceptance
is established.
The companion semantic bridge is implemented, but protected BLE action routing
and Android receive events/UI are not wired. Product trust/bootstrap, complete
reset/recovery, exact-target interruption/entropy evidence and final admission
remain open. Full V1 testing is not ready; no completion or website credit.

The [OT-236 scheduling trial](testing/OT-236-SCHEDULING-TRIAL-2026-09-15.md)
passed on both Heltecs: eight operations and1621 retained records each, with
independent strict capture/provenance audit. Both exact original applications
were restored and independently verified with protected/full-NVS checks before
release. The user confirmed both normal Trail screens on2026-09-16. The bounded capture gate
is passed; prior watchdog interference remains a hypothesis because its failed
line was not retained. Revised sampling timings remain separate from historical
measurements. The [current admission assessment](security/OT-237-CURRENT-ADMISSION-2026-09-16.md)
binds the completed corpus and identifies the remaining target/product lifecycle
gates. Libsodium remains the evaluation recommendation; Phase3 and production
crypto/wire selection remain withheld. No V1 credit.

The outbound counter allocator now prohibits copying and moving its live lease
cursor. The existing host lease suite enforces exclusive ownership at compile
time; counter reservation and storage formats are unchanged. Historical operator
fixtures use the exact original build input rather than current counter source;
their runtime integrity checks and evidence pins are unchanged. See the
[host correction record](PROGRESS_LOG.md#ot-0237c-preserve-exclusive-outbound-counter-lease-ownership).
Full OT-0237c target interruption, replay/retirement and production security
admission remain open.

The [OT-235 host candidate](testing/OT-235-PEER-TRAFFIC-INTEGRATION-2026-09-15.md)
composes independent local confirmation, authenticated peer activation, durable
activation readback and encrypted fixed-status exchange. Fresh-only receipt and
traffic guards reject replay, invalid records, expired or changed authority and
uncertain persistence without publishing output. Its exact validation is linked
in the scope document. Trusted product provisioning, retained membership/rekey,
production crypto/wire selection and the phone-to-phone path remain open; this
host candidate is not wired into deployable firmware and adds no V1 credit.

The [OT-234 isolated radio target](testing/OT-234-PAIR-RADIO-TARGET-2026-09-14.md) now has bounded physical acceptance: one two-Heltec attempt completed the three-message radio handshake, matched full transcripts and registered both independent physical-button confirmations. Final TX attempted/completed/RX/error counts were A2/2/1/0 and B1/1/2/0, with confirmed stop on both. Both originals/full NVS/protected spans passed restoration/readback/reset; the independent audit verified ten capture hashes and closed custody, one candidate and zero recoveries. The user confirmed both normal Trail screens after restoration. See the [physical proof](../tests/benchmarks/crypto/OT-234-PAIR-RADIO-PHYSICAL-2026-09-15.json). This single close-range bench result establishes evaluation handshake/local decisions, not product trust, membership, application traffic, phone integration, range or V1 acceptance. OT-235 below separates the new host activation/traffic composition from the remaining product provisioning gate. OT-229 through OT-234 were published through PR #38; no website or V1 credit changes.

The [OT-233 host transport increment](testing/OT-233-INDEPENDENT-TRANSPORT-2026-09-14.md) completes host integration of the independent-endpoint adapter over the maintained RadioTransport interface and experimental probe codec, with frames at most 154 bytes. Routing identifiers add no cryptographic authority; loss/expiry and invalid input fail closed without retries or membership/traffic APIs. 39 focused actual transport groups, independent review and the final 896-group matrix plus 26 controls, 47 Python tests and actual interoperability pass. All 954 source pins reverify; both fresh target regression builds match seven artifact pairs. The regression image is distinct from the accepted OT-232 physical image. Target wiring is now covered by OT-234 software evidence above; this earlier checkpoint adds no physical radio or V1 acceptance.

The [OT-232 physical USB attempt](testing/OT-232-PAIR-STARTUP-FRAMING-2026-09-14.md) returned healthy diagnostics on both roles, matching full transcripts and separate local confirmations (B then A), supported by user-confirmed matching OLED codes and physical BOOT hold/release on both devices. Both device session cleanups, passive-handle closure, original readback/restoration and resets completed; custody is closed with one candidate attempt and zero recoveries. Independent evidence audit passes all ten original capture hashes and authority/source pins; original-screen user confirmation remains pending. The earlier startup refusal did not recur in this single trial. This establishes the USB evaluation handshake/local decisions only, with no LoRa, phone, application-traffic, membership, V1 or website claim.

The [OT-231 physical diagnostics](testing/OT-231-PAIR-STARTUP-DIAGNOSTICS-2026-09-14.md) report stage 19/error 15/cleanup 1 on both roles, with matching user-observed OLED codes. The first board was observed before bridge open while the second was being written; the second board was later reported to match. This identifies invalid USB input rejected by the normal application loop before HELLO; the exact byte and emitter remain unknown. Independent restoration audit passes all ten span hashes; both original resets are verified and custody is closed, with one candidate attempt and zero recoveries. [OT-232](testing/OT-232-PAIR-STARTUP-FRAMING-2026-09-14.md) adds a bounded pre-HELLO byte quarantine and one guarded host LF. Final validation passes 857 C++ groups including 30 actual-startup cases, 26 controls, 47 Python tests and actual two-process interoperability with matching source pins. Both fresh builds and isolated preparation pass; independent source/runtime/dependency and scope audit passes. Independent raw-byte comparison confirms all seven artifact pairs match. This software preparation preceded the OT-232 physical confirmation observation above. No physical resolution or new authority is claimed.

The [two-device USB bench attempt](testing/OT-230-TWO-DEVICE-BENCH-2026-09-14.md) failed before comparison: both OLEDs showed `ROLE ? / REFUSED`, the bridge failed, and no human confirmation was requested or reached. One grant was consumed; no retry occurred. Both original applications/full NVS and protected spans are readback-verified, both original resets are verified, and custody is closed; phone Ready/running UI was not independently observed. Cause remains unknown. Passing software evidence remains: 48 new C++ groups, 9 bridge tests with separate-process real-crypto interoperability, 17 coordinator tests, matching seven-artifact firmware pairs, and the final 827-group matrix plus 26 scalar controls and 40 Python tests. Those host tests did not exercise actual target startup. The [OT-231 diagnostic increment](testing/OT-231-PAIR-STARTUP-DIAGNOSTICS-2026-09-14.md) adds fixed stage/error OLED and DIAG evidence, collection from both roles before provisioning, and actual `app_main.cpp` SDK-fault tests. The final 852-group compiled matrix plus 26 controls, 45 Python tests and actual two-process interoperability pass. Both fresh firmware builds match all seven artifact pairs, and isolated preparation passes without enumeration, hardware access or grant issuance. Those software results preceded the OT-231 physical diagnostic observation above. No radio/phone, product membership, V1 or website acceptance is added; OT-229 and OT-230 remain one publication-pending batch.

The [v2 endpoint integration](testing/OT-229-INDEPENDENT-ENDPOINT-INTEGRATION-2026-09-14.md) completes real handshake and separate local confirmations with independent boot histories and clocks. 50 new host groups pass, including late-expiry cleanup and direct session encrypted records. This closes the host endpoint binding gate; trusted target provisioning, radio/phone integration and physical acceptance remain open.


The [version-2 invitation contract](testing/OT-228-INDEPENDENT-INVITATIONS-2026-09-14.md) validates separate boot contexts and local clock windows while retaining one common signed Noise prologue and durable one-use admission. 93 new host groups pass. This removes shared boot/time requirements from the contract; the successor endpoint binding is now host-validated in OT-229; real-device provisioning and radio/phone integration remain open.


The [independent evaluation endpoints](testing/OT-227-INDEPENDENT-HANDSHAKE-ENDPOINTS-2026-09-14.md) now complete actual cryptographic handshake and separate local confirmation over bounded host transport. They own independent session/storage/Ready state and expose no membership or traffic authority.38 endpoint groups and the full affected security matrix pass. The frozen invitation still requires compatible local boot contexts and clock windows; different retained boot generations refuse. Real provisioning, radio/phone integration and complete lifecycle acceptance remain open.


- Two Heltec/Android pairs have protected BLE authorization, Snapshot/Ready,
  saved-owner reconnect, name and region readbacks, and automatic clock sync
  evidence. These are bench-development results, not field or release acceptance.
- The second Heltec/S24 pair has accepted fresh pairing, a recognizable setup label
  retained after timeout, an editable first-use name suggestion, durable Trail
  Bench 2 name and US915 restoration, and warm/app-only recovery. US915 selection
  does not enable radio transmission.
- The latest S24-only app update preserves data/base app and passed exact installed
  readback. It prioritizes authorization controls, removes a misleading mode switch,
  and persists fresh-setup navigation after exact reset verification. Pending reset
  verification wins; authenticated Ready clears the marker. It does not delete
  Android bonds or reconstruct resets performed by an older app.
- The bounded Noise XK radio trial and corrected five-operation mbedTLS comparison
  passed on both Heltecs, with independent restoration of both original images and
  protected regions. These are crypto benchmark results, not product messaging.
- Corrected mbedTLS matched resources, independent deterministic Noise proof and
  an additive entropy lifecycle guard are now host-validated. The Noise proof also
  produced a narrowly corrected adapter for a real-library nonnull contract issue.
  See the [consolidated admission evidence](security/CRYPTO_ADMISSION_BATCH_2026-09-10.md).

[OT-0320a verified support-region projection](testing/OT-0320a-VERIFIED-SUPPORT-REGION-2026-10-01.md)
is accepted for its validated host-only scope under approved revision 1. The preview uses only this protected Ready session's
positive US915 readback and removes it during uncertainty, reset or session loss.
Focused tests, the final affected Android matrix, three lint variants and exact
unsigned package inspection pass. Firmware/model remain unavailable; physical
Save/Share, recipient, URI cleanup and full OT-0320 dependencies remain open.
No V1 credit or public website capability change.

## Optional product planning

I accepted the Tracker, Console and Repeater product proposals
OT-0256b, OT-0260b and OT-0264b. Their approved follow-on planning now supplies
the [Tracker privacy/reporting policy](testing/OT-0257a-TRACKER-POLICY-2026-09-29.md),
[Console touch flow](testing/OT-0261a-CONSOLE-FLOW-2026-09-29.md) and
[Repeater security review](testing/OT-0265a-REPEATER-SECURITY-REVIEW-2026-09-29.md).
These are independently reviewed, accepted proposals, not
implemented products. Numeric Tracker limits require measurement and review;
Console hardware and request adapters remain unselected; current OTSL0/v0
remains direct-only pending a separate relay-capable contract. Base V1 scope,
completion credit and public website capability status are unchanged.

The next independently reviewed planning results define
[Tracker target/power criteria](testing/OT-0257b-TRACKER-TARGET-CRITERIA-2026-09-29.md),
[Console media/power failure policy](testing/OT-0261b-CONSOLE-STORAGE-POWER-2026-09-29.md)
and [Repeater scheduling/congestion cases](testing/OT-0265b-REPEATER-SCHEDULING-2026-09-29.md).
These proposals are now accepted. They provide selection and failure criteria, not
selected hardware, measured limits, a storage-content decision or a new radio
construction. Implementation successors must retain those explicit prerequisites.

The independently reviewed [Repeater deployment profile](testing/OT-0266a-REPEATER-DEPLOYMENT-PROFILE-2026-09-29.md)
defines required evidence for board/revision, radio/antenna, enclosure, power,
resources and independent recovery, separating specifications from received-unit
measurements. My review is pending; no candidate or operating limit is selected.

## Current GNSS and protected connection investigation

The OT-0101g host bridge now publishes the app-owned coarse GNSS observation
through the existing protected request-time snapshot. The unchanged Android
codec and status consumer accept UNKNOWN, UNAVAILABLE, SEARCHING, CURRENT,
STALE and FAULT using shared C++/Kotlin vectors. Expiry remains five seconds;
callbacks perform no sensor acquisition. OTN0/v0, authorization and reserved
bytes are unchanged; power remains unknown. This is a host candidate, not an
installed-device result, continuous telemetry or numeric sensor support.
See the [snapshot bridge](../firmware/targets/heltec_v4_bench/main/heltec_v4_gnss_snapshot.hpp)
and [shared vectors](../tests/fixtures/heltec_v4_gnss_snapshots.txt).
The original physical GNSS, reset and security acceptance requirements below
remain open.

OT-0101e remains in progress. The [one diagnostic A trial](../tests/hardware/OT-0101e-2026-09-25.md)
showed GPS:6 / GPS FIX, then detected an `ot_ble_host` stack overflow and panic
reboot during protected phone connection. The updated S24 app reached protected
Ready and synchronized the physical clock on the original-firmware control;
the candidate failed its exact protected read after 5099 ms. This confirms a
firmware stack fault in this attempt. Its exact overflowing function and any
causal role of GNSS/display work remain unknown; earlier failures are not
retrospectively proven to have the same cause.

Original firmware and saved settings were independently restored and verified,
the controller closed, and I confirmed the usual Trail screen. One
restored-original saved-device reconnect reached Ready and reported clock sync.
The diagnostic APK remains installed with app data and pairing preserved.
The [host stack correction](testing/OT-0101e-BLE-STACK-CORRECTION-2026-09-28.md)
applies the existing evaluation target's 8192-byte BLE allocation to the
ordinary/GNSS target. Two fresh diagnostic builds match across seven artifacts;
the ordinary build and seven configuration/negative-admission tests pass.
A production build guard rejects stale undersized configurations. The
[exact-image retest preparation](testing/OT-0101e-BLE-STACK-RETEST-PREPARATION-2026-09-28.md)
passes 46 focused cases, isolated input verification and independent review;
the [approved corrected-stack trial](testing/OT-0101e-BLE-STACK-RETEST-2026-09-28.md)
now reaches protected Ready and a synchronized, advancing physical clock across
184.7712608 seconds on the same connection. No overflow/restart was captured;
measured BLE minimum free stack was3996 bytes. Originals/settings and all protected
spans were independently verified restored, custody closed, and restored-original
phone Ready/clock sync recovered. GNSS fix loss/recovery and restart acceptance
remain open; my normal-screen closure is recorded in the hardware evidence.
The [remaining-case review](testing/OT-0101e-REMAINING-GNSS-CLOCK-REVIEW-2026-09-28.md)
finds no new GPS freshness defect. It identifies a checklist mismatch: accepted
clock state is volatile across device restart and must synchronize after fresh
Ready; saved region settings persist. Natural fix loss, stream staleness and
phone telemetry are distinct evidence boundaries. A revised expected restart
result is needed before new hardware. The
[lifecycle preparation](testing/OT-0101e-LIFECYCLE-PREPARATION-2026-09-28.md)
supplied a host-validated ordered controller with one guarded warm restart,
durable first-failure evidence and unchanged original restoration. The later
[2026-09-29 partial lifecycle result](testing/OT-0101e-LIFECYCLE-PROGRESS-2026-09-29.md)
records a separately authorized Heltec/Note20 trial: baseline, normal phone
disconnect and visible clock advancement after more than two minutes passed.
GPS loss was inconclusive; recovery and candidate restart/reconnect were not
reached. Original firmware/settings were independently verified restored and
I confirmed the usual screen and normal reconnect. The next plan must
separate clock/restart from environmental GPS loss/recovery, preserving this
passed retention evidence. A new physical trial requires separate authorization.
No V1 credit or public website status changed.

## Last verified bench configuration

| Pair | Firmware | Android app | Evidence boundary |
| --- | --- | --- | --- |
| Original Heltec / Note20 | `ot178-phone-v1`, 586,736 bytes, SHA prefix `43AC6DBC` | V1-Test SHA prefix `CCC4F1EB` | Retained paired control; still needs the newer clock correction. |
| Second Heltec / S24 Ultra | `ot171-label-v1`, 587,968 bytes, SHA prefix `984E241D` | Diagnostic V1-Test 11,974,618 bytes, SHA prefix `79603E1A` | Trail Bench 2 / US915; original restored/readback verified; saved-device session 22 reached protected Ready and reported clock sync. I confirmed the usual Trail screen. |

These are recorded observations, not a fresh live-device inventory. Full hashes,
setup, and results are in [pairing-flow evidence](testing/OT-171-PAIRING-FLOW-2026-09-08.md)
and [setup continuation](testing/OT-171-SETUP-CONTINUATION-2026-09-07.md).
The latest Android matrix passed 1,104 tests with no failures/errors/skips, all
variant lint/build tasks and unsigned-release audit. The release APK remains
unsigned. Physical fresh post-reset behavior of the latest navigation marker and
normal/large-font candidate visibility remain untested by that update.

## Next meaningful capability

The [OT-0175a acceptance checklist](testing/OT-175-MESSAGING-ACCEPTANCE-CHECKLIST.md) covers [Trail #158](https://github.com/Limited-Underground/Trail/issues/158). Defines typed and quick-status host and future device cases, evidence fields and refusal/recovery criteria. No case was run; parent and device acceptance remain open.

The durable invitation authority is now integrated with isolated target NVS and
trusted startup. The [actual target host proof](testing/OT-208-INVITATION-TARGET-HOST-2026-09-12.md)
passes 130 groups; two [final firmware builds](../tests/benchmarks/crypto/OT-208-INVITATION-TARGET-BUILD-2026-09-12.json)
match all 7 artifact pairs after the documented stack configuration rebuild.
The [SDK inventory](security/OT-209-SDK-LICENSE-INVENTORY-2026-09-12.md) binds allocated
composition and supplied notices to the exact candidate, with supplier/prebuilt
provenance and license limits retained. It does not provide legal clearance.

The [exact-image operator binding](testing/OT-210-INVITATION-OPERATOR-2026-09-12.md)
passes 300 affected tests across 17 suites, two isolated runtime probes
and synthetic package admission. It preserves one-use capture and independent
restoration, and rejects retained state in all eight physical namespaces.
The [audited OT-211 trial](testing/OT-211-INVITATION-TRIAL-2026-09-12.md)
has status `evaluation_failed`. A: evaluation `capture_failed`; strict receipt accepted `false`; BEGIN observed `true`; matching receipt observed `true`; host read bytes `65`; capture at deadline (reported elapsed ms `30000`, clamped); inner endpoint error `endpoint_read_late`; durable stage/error `send_return/none`. B remained untouched by the candidate.
Candidate-touched originals and protected regions were independently restored/verified
and restarted; untouched roles were guarded-released. Custody is closed and grants consumed.
This attempt does not confirm the invitation candidate on both boards. A durable stage or successful send alone cannot substitute for strict receipt acceptance.
The [corrected OT-212 operator](testing/OT-212-DEADLINE-OPERATOR-2026-09-13.md) passes 335 tests in 18 suites, two isolated runtime probes and synthetic package admission. Both deadline crossings now finish observation without another raw read; empty, malformed, late and trailing output remain refused. The [audited OT-213 trial](testing/OT-213-DEADLINE-TRIAL-2026-09-13.md)
has status `pass`. Both roles accepted matching BEGIN markers and strict pass receipts for the invitation candidate through the corrected OT-212 host operator.
Candidate-touched originals and protected regions were independently restored/verified
and restarted. Per-role restoration/release is audited; custody is closed and grants consumed.
This confirms the bounded normal-path invitation evaluation independently on both boards. Its accepted receipt depends on the target's durable boot/role consume, reconstruction refusal, authenticated exchange, duplicate refusal, cancellation and retirement checks.
The [phone confirmation plumbing](testing/OT-214-GROUP-CONFIRMATION-2026-09-13.md) now connects the existing Group screen to exact one-use service-owned offers. Its production adapter remains unsupported; no product join or device acceptance is added.
The [device confirmation owner](testing/OT-215-DEVICE-CONFIRMATION-2026-09-13.md) now replaces direct automatic confirmation in an additive evaluation target with exact pending offers and durable confirm/cancel effects. Owner/actual-target host tests and twin firmware builds pass; transport and human inputs remain synthetic.
The [protected BLE evaluation integration](testing/OT-216-BLE-CONFIRMATION-2026-09-13.md) now connects that owner to the Android coordinator through an opt-in profile. 1,213 Android tests, 120 new C++ groups, affected regressions, two matching evaluation builds and a default-control build pass. Known host-reset/exit faults revoke admission immediately. The counterpart remains locally synthesized; no physical BLE or two-node product acceptance is added.
The [physical trial preparation](testing/OT-217-BLE-TRIAL-PREPARATION-2026-09-13.md) verifies exact inputs and the required 733184-byte original-app recovery span. Both connected phones have different, signature-compatible V1-Test builds; SM-N986U/Android13 is selected for the first case. No installation or board operation occurred.
The [physical BLE attempt](testing/OT-219-BLE-PHYSICAL-TRIAL-2026-09-13.md) installed the exact OT-216 APK in place and exercised one candidate write/readback/boot command. Candidate Ready was not reached; confirmation remained unrequested. Originals were independently restored and the same updated app/bond reached protected Ready again. A pre-custody ADB stdin collision was corrected. The [OT-221 diagnostic operator](testing/OT-221-STARTUP-DIAGNOSTICS-2026-09-13.md) captured successful self-check/runtime startup and heartbeats followed by a restart sequence. Full originals were restored and custody closed; the same phone/app/bond reached protected Ready after restarting the app process and its Bluetooth service. [OT-222](testing/OT-222-RESET-REASON-2026-09-14.md) captured software CPU reset0x0C, but its caller remains unknown. Originals and phone Ready were recovered. [OT-223](testing/OT-223-CORRECTED-CAPTURE-2026-09-14.md) returned zero capture bytes with the proposed no-reset release. That release change was reverted and the redundant-reset claim withdrawn. Original-only verified hard reset recovered same-session phone Ready. [OT-224](testing/OT-224-CRASH-EVIDENCE-2026-09-14.md) now positively identifies an `ot_ble_host` stack overflow followed by software CPU reset. Matched-ELF decoding confirms the FreeRTOS overflow hook; the corrupted backtrace does not identify the full overflowing call chain. Originals were restored and the same phone/data/bond reached protected Ready. [OT-225](testing/OT-225-BLE-STACK-CORRECTION-2026-09-14.md) increases the evaluation host stack to 8192 bytes and adds owner-safe runtime headroom measurement. Affected software checks and two matching evaluation builds plus the ordinary control pass. The approved corrected-image trial reached protected Ready and displayed successful local confirmation. Startup samples retained 5916 bytes of BLE-task headroom. OT-225 retained a host reporting timeout; the fixed host reporting window was then tested without changing device offer expiry. [OT-226](testing/OT-226-POST-CONFIRMATION-STACK-2026-09-14.md) closes the missing measurement using the unchanged firmware: protected Ready, local confirmation and the complete combined recorder pass succeeded. The post-confirmation window retained 3980 bytes of minimum-free BLE-task stack. Full originals and same-session protected Ready were independently recovered; custody is closed. This accepts the bounded local evaluation correction, not remote membership or the two-node product lifecycle.
No V1 completion or public website status changed.

The additive security policy evaluation binds signed invitation and transcript
confirmation to real Noise, durable transmit counters and authenticated receive
replay admission. Actual-source host tests and two matching ESP32 builds pass;
retained or inconsistent state refuses fresh-only admission. This is a same-chip
evaluation, with synthetic trust and confirmation inputs, not product provisioning,
same-key resume, full rekey or phone-to-phone radio acceptance. See the
[consolidated evidence](testing/OT-187-SECURITY-POLICY-EVALUATION-2026-09-10.md).

The executable one-use capture/recovery composition now passes host tests for
source and payload binding, strict serial capture, durable interruption barriers
and exact original application/full-NVS restoration. See the
[capture and recovery evidence](testing/OT-188-SECURITY-CAPTURE-RECOVERY-2026-09-10.md).
That checkpoint established software preparation; the later bounded trial is recorded below.

An isolated private operator runtime now passes external startup-file checks,
parent/child import verification and poisoned-environment probes. Its ROM child
independently checks journal phase, storage spans and exact write payloads. See the
[runtime and physical scope](testing/OT-189-OPERATOR-RUNTIME-PREFLIGHT-2026-09-10.md).
The reviewed PowerShell verifier and host OS remain a trusted boundary.

The initial-backup controller now has host-tested capture, typed reset-only
release and one-use execution handoff. Private application/NVS custody binds the
expected originals and runtime; original reset invalidates executable NVS freshness.
Interrupted no-write trials can be reconciled without fabricated execution events.
See [backup custody evidence](testing/OT-190-BACKUP-CUSTODY-2026-09-10.md).

Live backups subsequently passed on both roles. In the bounded nonradio trial,
role A's candidate image verified and its reset completed, but no solicited
receipt was accepted.
Its original application/full NVS restored and readback-verified before reset;
role B was never flashed and passed guarded original readback/reset. No active
locks remain. The old snapshots are stale after reset; no security pass is claimed.
See [the trial outcome](testing/OT-191-BACKUP-LAUNCH-2026-09-10.md).

An additive receipt observer now has 32 passing differential tests and eight
passing execution/operator composition tests. It records bounded, allowlisted
stages and counts while preserving the frozen endpoint and restoration behavior.
A matching receipt observed is distinct from an accepted receipt; this software
work does not establish the historical failed capture's physical cause.
See [receipt diagnostics](testing/OT-192-RECEIPT-DIAGNOSTICS-2026-09-10.md).

The complete host matrix and successor isolated-runtime probes pass. A fresh
controlled diagnostic trial then received zero bytes across 94 reads/30 seconds
after the transport accepted 63 command bytes. This does not prove firmware
received or executed the command. A's original application/full NVS restored and
verified before reset; B was never flashed and passed guarded readback/reset.
Both active locks are absent and snapshots are stale after reset. The initial
prelaunch inventory refusal was reconciled before the sole actual trial.
See [diagnostic trial evidence](testing/OT-193-DIAGNOSTIC-TRIAL-2026-09-11.md).

Host lifecycle tests now compose the unchanged application, command control,
persistence and policy session with real scalar crypto and simulated device
services. Three cases also link the actual console. Controlled faults distinguish
silent input/startup exits, cleanup and receipt output failure, while strict
capture retains its rejection rules. The retained build/source audit found no
selected startup/configuration contradiction. See the
[lifecycle evidence](testing/OT-194-POLICY-LIFECYCLE-2026-09-11.md).

The additive durable-stage target, bounded NVS decoder and restoration observation
seam now pass composed tests and matching fresh builds. The stage record is
independent of the console and remains separate from a strict policy receipt.
See [stage diagnostic preparation](testing/OT-195-DURABLE-STAGE-DIAGNOSTICS-2026-09-11.md).
The executable successor now binds that image to fresh-backup custody, distinct
runtime-bound authority, one-use observation, ROM-child admission and verified
restoration. Composed tests, isolated runtime probes and the complete host matrix
pass. See [operator package evidence](testing/OT-196-STAGE-OPERATOR-2026-09-11.md).
The controlled trial now has a captured `input_result / input_refused` marker
from A, while its receipt capture received zero bytes. A restored exactly and B
remained unflashed and passed guarded original readback/reset. Both originals
returned; snapshots are stale and grants consumed. See
[stage trial evidence](testing/OT-197-STAGE-TRIAL-2026-09-11.md).
The additive input diagnostic target now distinguishes the actual refusal branch
in one U64 record and reports bounded host reset-return/open/RUN-intent timing.
Focused suites, two matching warning-free builds, composed operator/isolated
checks and ordinary/hostile runtime probes pass. The typed package is sealed;
actual-image composition used synthetic devices and retained originals were
checked offline. Required GitHub checks and publication passed. See
[input diagnostics](testing/OT-198-INPUT-DIAGNOSTICS-2026-09-11.md).
After explicit exact-image approval, the fresh input trial recorded
`input_result / invalid_length` on A. Its host accepted all 63 command bytes but
received no reply. Exact originals and protected regions restored/readback-verified;
A restarted. B was not flashed and passed guarded original readback/reset.
Host and firmware specify the same 63-byte frame. The wrong accumulated length's
cause remains unknown.
Host reset-return-to-RUN timing is not device boot timing. See
[trial and restoration evidence](testing/OT-199-INPUT-TRIAL-2026-09-11.md).
An additive input synchronization candidate now handles bounded discarded input
and retains exact first-frame and terminal reasons before stage advancement.
The image-selected decoder rejects inconsistent records and distinguishes an
interrupted durable prefix from a completed stage. The complete affected host
matrix and two identical firmware build tuples pass. This is a validated software
candidate. Its image-bound executable observation/restoration package now passes
the complete affected host matrix and actual isolated runtime probes. The approved
fresh physical trial on A accepted the command after discarding 26 startup bytes
and reached send-return without a recorded send error. Host capture instead refused
an oversized read (129 bytes across two reads); no strict receipt was accepted.
A restored exactly and restarted; unflashed B passed guarded release. The retained
USB-output mechanism now reproduces that rejection through the actual writer and
endpoint. A successor image adds a challenge-bound BEGIN marker; bounded host
preamble scanning preserves strict post-marker receipt and silence checks.
Two identical builds, the affected host matrix and the exact isolated package
pass. The approved OT-204 trial is now audited: pass.
Both nodes accepted matching BEGIN markers and strict pass receipts.
Original application/full NVS and protected regions were verified and originals
restarted; custody is closed and all grants consumed. Earlier raw byte contents
remain unknown. See the [physical confirmation](testing/OT-204-RECEIPT-TRIAL-2026-09-12.md),
[receipt-boundary correction](testing/OT-203-RECEIPT-BOUNDARY-2026-09-12.md),
[physical outcome](testing/OT-202-SYNC-TRIAL-2026-09-12.md),
[synchronization evidence](testing/OT-200-INPUT-SYNC-2026-09-12.md) and
[validated operator package](testing/OT-201-SYNC-OPERATOR-2026-09-12.md).
The historical byte contents remain unknown. A bounded policy receipt does not close all security gates. The [eight-gate plan](testing/OT-163-CRYPTO-INTEGRATION-GATES-2026-09-10.md) retains
physical entropy, interrupted persistence and remaining admission boundaries.

Historical raw-capture custody remains unestablished for the older libsodium and
Monocypher measurements. Preserve their receipts and seek exact original captures
or a separately authorized successor capture. Do not reconstruct raw transcripts
from aggregate results. Current mbedTLS canonical captures are retained.

Libsodium remains the eight-operation recommendation. Complete applicable Phase 3
admission and explicitly select the library/suite/handshake/KDF/wire before
connecting protected phone messages to authenticated direct LoRa. Current phone
Messages screens do not yet provide that product radio path. The original pair's
pending clock correction can follow its use as the retained control.

The [complete-flow read-cost audit](testing/OT-247-END-TO-END-RADIO-AUDIT-2026-09-20.md)
quantifies why receiver-only savings are insufficient. The approved
[complete correction](testing/OT-0247c-RADIO-WORK-CORRECTION-2026-09-21.md) removes
redundant receiver and already-ready sender polls while retaining final durable
checks and delayed-completion fallback. Host evidence is accepted;
physical activation/status acceptance remains open.

## Remaining acceptance and decisions

The [OT-0176a acceptance checklist](testing/OT-176-LOCATION-SHARING-ACCEPTANCE-CHECKLIST.md) covers [Trail #159](https://github.com/Limited-Underground/Trail/issues/159). Covers requirements 6 and 7 and records open design/code differences. No design change or device execution; parent and device acceptance remain open.

The [compact landscape status strip](testing/OT-0304-LANDSCAPE-STATUS-STRIP-2026-10-01.md)
now builds and passes the affected Android tests/lint. It removes the extra
landscape test-log row and preserves portrait sizing. This new APK has separate
Note20 layout validation; prior physical evidence remains artifact-bound.


The [new-artifact Note20 checkpoint](testing/OT-0304b-NOTE20-CONFIRMATION-2026-10-01.md)
passes explicit startup to fresh protected Ready, rotation/reopening, draft
retention and the bounded larger-text check. Test text was cleared and original
display settings verified; the updated app was retained. Earlier lifecycle/start
failures and the first display-restoration mismatch remain in linked evidence.
[OT-0304a](testing/OT-0304a-EXISTING-SERVICE-OBSERVATION-2026-10-01.md) and
[OT-0304b](testing/OT-0304b-PENDING-START-2026-10-01.md) are accepted for host
scope. The S24 is untested on this new artifact; public-profile readback was
unavailable during the Note20 checkpoint.

The [approved original-only physical check](testing/OT-0304-ORIGINAL-READER-PHYSICAL-2026-10-01.md)
passes table/erased OTA and two exact factory-prefix reads, guarded restart,
closed custody and my separate usual-screen confirmation. Factory bytes
identify the older ot178-phone-v1 image. Executing slot/profile and the earlier
USB refusal cause remain unknown; the earlier failure was not reproduced or
erased. [Reader diagnostics](testing/OT-0304-READER-DIAGNOSIS-2026-10-01.md) retain
the validated attribution correction.

The [complete saved-state reader](testing/OT-0304-COMPLETE-CUSTODY-PREPARATION-2026-10-01.md)
and [combined operator](testing/OT-0304-COMBINED-SETTINGS-TRIAL-PREPARATION-2026-10-01.md)
now have [one actual Trail Bench/Note20 trial](testing/OT-0304-STANDARD-SETTINGS-PHYSICAL-2026-10-01.md).
Fresh doubled seven-region custody, application-only candidate write/readback,
protected Ready and valid name/region READs passed. The public phase remained
incomplete when the computer-side observation budget expired; post-tap absent
UI evidence is narrower than a completed phase receipt. Phone Idle, exact original
restoration, the independent seven-region equality sweep, original restart and
closed custody are verified. Candidate-screen observation is separate from final
restoration confirmation by me. That trial changed no product source; its evidence is preserved.

The [automatic phone observation helper](testing/OT-0304-AUTOMATED-PHONE-OBSERVATION-2026-10-01.md)
now passes host validation against saved actual captures and the unchanged
receipt/ACK owner. It handles clean entry, a separately granted retained-Idle
process reopen, ordered current READs and bounded closure without extending
deadlines. Android I/O and elapsed time remain simulated; no device was accessed.
The accepted standard image and tested landscape Note20 APK are unchanged;
future session inputs must explicitly pin the new helper/current APK separately
from the preserved older operator manifest. Actual runtime profile/capability
metadata remains unknown. Absent public settings are not completed setup.
Fresh chosen settings, fresh phone state, warm-board and production acceptance
remain separate. Full OT-0304 remains incomplete; next is one separately
authorized Trail Bench/Note20 automatic observation session. No V1 credit or
public website capability change.

Post-release concepts remain separately scoped in the
[future-concepts register](FUTURE_CONCEPTS.md).
[Decision 0036](decisions/0036-post-v2-public-lane-and-assistance-direction.md)
records the post-V2 public-lane and assistance direction; it adds no current
release commitment or completion credit.

- Real protected message commands/events, peer/key provisioning, secure packet
  framing, persistent counters/replay protection, LoRa TX/RX and delivery ACKs.
- Complete reset-domain cleanup, cross-pair denial/isolation, physical rotation
  and large-font flows, automatic production launch and release packaging/signing.
- [Target configuration audit](testing/OT-0101c-TARGET-CONFIGURATION-AUDIT-2026-09-21.md): experimental identity/PHY baseline only; target-specific radio/regulatory, antenna, power/battery and GNSS evidence;
  calibrated battery behavior, sustained clock accuracy and field measurements.
- Protected storage/rollback and selected cryptography remain distinct from the
  already working local BLE ownership/name/region storage.
- Multi-region radio operation is not accepted merely because all twelve region
  choices are represented in settings. Emergency features remain safety aids,
  not guaranteed rescue. Map licensing/offline-provider and later platform work
  retain their architectural gates.

The [canonical V1 record](V1_PROGRESS.json) owns completion. This batch changes
accepted evidence and remaining gates, with no score credit or public website
capability change. Bulk website/IIS synchronization was completed earlier; further
editorial work follows the accepted cadence. Numeric-keypad work and cold-power
disassembly stay deferred.
