# Direct messages between the server and one member

Status: design, 2026-12-27 (OT-0708, D-426). The storage areas are in every build (OT-0712). The kinds, the kept records (OT-0713), the messenger part (OT-0714) the phone commands (OT-0715) and the gateway commands (OT-0719) exist behind the [build switch](#build-switch). The [protected link](../firmware/GATEWAY_BUILD_PROFILE.md#step-3-the-secure-link-ot-0722-built-not-yet-on-a-board) is built on the board side (OT-0722). None of it ran on a board. It ships after bench testing and stays out of every normal build until then; the V1 scope does not change.

MeshTrail Server runs a group through its gateway board, which is the group's administrator. This adds private texts between that server and one member, both ways. The commands between the server and its board are in the [gateway contract](../firmware/GATEWAY_LINK_COMMANDS.md#direct-messages).

## What people see

- **On the server:** someone signed in to the admin page opens a member and writes. The page shows whether the text is waiting, delivered or failed.
- **On the phone:** a private chat marked as a chat with a server, called "<group name> · Server". The person can write back. Nobody accepts anything.
- **Who can read it:** the other members cannot. Everyone who can sign in to that server's admin page can. The app says so in the chat, always, not only the first time:

  > Private from the group. Anyone who can sign in to this server can read it and answer.

- **Out of range:** a text waits and goes when that board is heard again, for up to 24 hours, as group texts do.

## The choice: a private text over the pair that exists

When someone joins a group by QR, their board and the administrator's board agree on keys that only those two hold ([pairs](GROUP_PAIRWISE_V1.md)). Group texts to that member already travel under them. A private text uses the same pair with a new content kind. There is no new key, no new handshake and no request to accept.

It is **not** one of the 8 chats of [direct conversations](DIRECT_CONVERSATIONS_V1.md):

- Those need a phone on each side to pair. The gateway has none.
- Each one takes one of 8 places on both boards. A gateway can have up to 20 members in its 4 groups.
- They outlive a group. This one must end with it.

So it takes none of the 8 places and changes nothing about existing chats, their keys, contacts or blocks.

**Only the administrator's pair counts.** Both boards take a private text only on the QR pair between a member and the group's administrator. Two ordinary members have a different kind of pair (introduced through the roster), and a private text on it is refused.

### What it proves, compared with the code check

| | Chat after a code check | Chat with a group's server |
|---|---|---|
| For the member: which device is this | The one whose code was compared or typed in | The board that signed the invite they scanned. **Only as good as the way the invite reached them.** Someone who can change the page that shows it can put their own invite there, and the member then has a private chat with them |
| For the server: who is this | The person whose code was compared | **Someone who had the invite while it was live (3 minutes) and typed that name.** The gateway admits them with nothing to press. A photo of the code is enough |
| After the join, someone in between reading or changing texts | Ruled out | Ruled out: only the two boards that joined hold the keys |
| Who is behind it | The person met | **Not proven.** Whoever runs that server, and everyone who can sign in to it |
| That it is a server | Not applicable | The board's own claim. See below |
| Texts recorded today, board stolen later | Chat keys are renewed after a restart | **Weaker:** the pair's keys are in plain flash and are not renewed. Whoever reads them from either board can open recorded private texts of that membership. The gateway keeps a removed member's keys until the group is forgotten. Group texts from the administrator have the same limits today |

So the admin page should say "the device that joined as Ana", and must not suggest that Ana was checked. The chat is as trustworthy as the join, never more. Existing chats, and the rule that group trust does not replace the in-person check for a chat outside the group, stay as they are.

## How the boards know

New content kinds inside the pair's protected frames. The kind is the first byte, as for the existing ones. Integers are big-endian.

| Kind | Name | From | Content after the kind byte |
|---:|---|---|---|
| 11 | Server notice | administrator to member | version 1, flags (1), chat tag (4). Flags: bit 0 "this administrator is a server", bit 1 "private texts are on", bit 2 "no room now" |
| 12 | Member answer | member to administrator | version 1, state (1), flags (1), chat tag (4). State: 1 ready, 2 turned off by the person, 3 the phone's app cannot show them, 4 no room now. Flag bit 0: "my record is new"; bit 1: "a text did not fit" (both below) |
| 13 | Private text | both | version 1, chat tag (4), number (4), size (1), text (1 to 80 bytes, UTF-8) |
| 14 | Kept free for the request between two members ([below](#private-chat-between-two-members)) | | |

- **Server notice.** Only a gateway build sends it, and only for groups it administers. It is what the board claims. A board with changed firmware could claim it falsely or, worse, stay silent while many people read along. Nothing on the radio can prevent that: a person with a phone can also show their chats to others. Without a notice there is no private chat at all, so the app never shows one without the warning above.
- **"On" depends on the server.** Bit 1 is set only after a server on a protected link has said it takes direct messages. When a server connects without saying so, or over a plain link, every member who was told "on" is told "off". The last value is saved, and used after a restart until the next server connects; a short loss of the link changes nothing. While it is off, the gateway confirms no private text, and a member's waiting texts stay on their board, up to their 24 hours.
- **Member answer.** Sent after a notice, and again when it changes. "Ready" needs an app that advertises the feature. The board stores what the last connected app could do, so a restart does not change the answer.
- **No private text goes out before both:** the member's board has taken a notice with bits 0 and 1, and has answered "ready" for the present tag. A member that answered "no room" may still send its own: its answer is about texts to it.
- **"No room" goes only to a member whose text was refused for want of room,** and is taken back when there is room. The others hear nothing.
- **Nothing before a server.** A gateway makes a record of a member only once a server is on, so a group without one looks and sounds as before.
- **Saved before confirmed.** Notice and answer are stored before their confirmation goes, as texts are. An answer that is not confirmed stays due through a restart and is sent again, so "turned off" is not lost while the gateway is away.
- **The present value counts.** A resend carries the present state, never a queued old one. The pair's counters refuse repeated and older frames.
- **"Ready" can go stale,** for example when a board goes back to older firmware. If three rounds of a private text go unanswered while that board is heard, the gateway treats it as unknown, sends the notice again and waits for an answer.
- **Who takes what.** The gateway takes kinds 12 and 13 only in a gateway build, from a present member of a group it administers, to whom it has sent a notice. An ordinary phone administrator's board refuses them. A member takes 11 and 13 only from the administrator in the roster it holds.

The roster cannot carry the mark: today's boards refuse a roster with a flag they do not know, and the group would stop for them.

### Older firmware and apps

| | What happens |
|---|---|
| Member board without the feature | It refuses the notice and sends no confirmation. It never gets a private text. The server shows that this member's device may need an update. |
| How often it is asked | After a join, a gateway start or "check again": at once, then after 1, 2 and 5 minutes. If it was near and did not answer any of these, once per 24 hours after that. If it was away, as soon as it is heard again. |
| A board that has answered before | It gets a changed or unconfirmed notice like a private text, with the same [tries](#numbers-confirmation-and-order), and the present notice at least once per 24 hours, so that a lost record on either side is noticed. |
| What a refused notice costs | One round of four short frames over about 20 seconds, and the pair's link opens again for the next text (under a second). It touches neither the member's roster progress nor the waiting times of its group texts. |
| Many old boards at once | One notice round at a time on the whole gateway, at least 30 seconds apart. A roster or group text whose try is due now goes first. One that only waits for a silent member does not hold notices back. A gateway has three open links, and notices must never hold them all. |
| Member app without the feature | The board answers "the app cannot show them". It does not list private texts among group texts. |
| Older gateway or server | See [the contract](../firmware/GATEWAY_LINK_COMMANDS.md#direct-messages): neither sees anything new. |
| **Going back to older firmware** | **Needs care, see below.** |

**Going back to older firmware.** Today a board refuses its whole group and chat storage when it finds a record area it does not know. Without a precaution, a board that had used direct messages and then got older firmware would show no groups or chats until the newer firmware is back. So:

- Every build, with the feature or without, first learns the new areas in full: names, keys, their number, exact record sizes and the storage budget. It writes nothing there, but erases them with the group, as the build with the feature does, so no private text stays behind.
- That goes out before any build that writes them. If it is part of the first V1 release, every released version can be gone back to. Otherwise the release that brings it is the oldest one a board can go back to after using direct messages.
- From then on names, keys and sizes are fixed.
- The areas are created at the first real use, not at start.
- A test starts a build without the feature on storage written by one with it.
- The fixed names, keys, sizes and bytes are in `firmware/components/delivery/include/opentrail/server_direct_areas.hpp`.

No version number or protocol step is raised. The app and the board use a new feature bit (21, the next free one).

**A private text must never look like a group text.** A person who answers in the group chat would tell everyone. So private texts have their own kind, their own storage and their own phone commands. No existing command returns one.

## Numbers, confirmation and order

- **Own numbers.** Private texts are numbered in each direction, starting at 1 for each chat tag. Using the group's numbers would leave a gap that every other member's board sees and asks about, which gives away that a private text was sent.
- **The chat tag** is 4 random bytes, never 0, that the gateway makes for one membership (one QR join). Every kind carries it, so the two boards notice when they disagree. A new tag starts both directions again at 1 and ends the texts still waiting as `failed`; the app and the server draw a line in the chat. The gateway makes a new one when:
  - the member joined again;
  - its own record of the chat is missing or damaged;
  - the member answers "my record is new" for the present tag, although a text was confirmed or taken under it;
  - a text under the present tag does not fit (below).
- **Only the present tag can lead to a new one.** A text or answer under another tag is not confirmed and changes nothing, except that the present notice is due. Otherwise a member that has not heard of the new tag yet would cause the next one, without end.
- **"My record is new"** means the member's board made its record for this tag anew and has taken no text since. It is saved with the record until the answer that carries it is confirmed. A member's board that finds its record damaged answers with tag 0 and this flag, and the gateway replies with the notice. An answer with tag 0 is never confirmed; the notice ends it.
- **"A text did not fit":** a member's board that gets such a text takes nothing more under that tag, whatever the number, until a notice brings another tag. It saves that first and then answers with this flag. The gateway makes a new tag for it every time, also when its own record knows of no text under the present one. The link sends an unconfirmed frame again, byte for byte, and the answer can arrive between two copies: with a record started anew under the same tag, a text refused once would be taken the second time.
- **A record started anew forgets the numbers of old texts.** Received texts still waiting for the app stay readable, but only texts taken after the new start count for the last number.
- **A notice that a member's frame asked for** goes at most once a minute after the last confirmed one.
- **The person's "turned off"** is lost with a damaged record. The app keeps it too and sets it again.
- **One at a time, in order.** The next text goes when the one before is confirmed or given up. The receiver keeps the last number taken and a short digest of that text:

  | Number received, under the present tag | |
  |---|---|
  | Higher than the last | New. Skipped numbers are shown as texts that did not arrive |
  | The same, same text | Confirmed again, not shown again |
  | The same with other text, or lower | Does not fit. Never confirmed, because that would report a text as delivered that nobody saw |

- **Receiver, order of saving:** the text, then the number and digest, then the confirmation. At a start it takes the higher of the kept number and the newest text it kept since that record began. A collected text is erased only after its number is saved.
- **Sender, order of saving:** the text with its number, then the next number, then the first frame. The next number is one more than the highest of both records under the present tag, so a power cut between the two loses nothing and repeats nothing.
- **`delivered` means the other board has stored it.** It does not mean read. **`failed` means not confirmed:** when only the confirmation was lost, the text may have arrived.
- **A notice or answer that was not confirmed may have arrived too.** It stays due until one is confirmed, also when the value has changed back meanwhile, and once after a start. Otherwise the two boards could disagree until the next daily notice.
- **A lost record can show a text twice.** When the confirmation of a text is lost and the receiver's record is lost before the next try, the text is taken again under the same tag and number. The app and the server drop a text they already have with the same group, tag, number and words.
- **Size:** 1 to 80 bytes, as group texts.

**Turns.** For each member: the roster first, then group texts, then notice or answer, then private texts, then questions about missing texts, then positions.

**Tries.** Private texts have their own waiting times, separate from group texts: after 1, 2 and 5 minutes, then every 10, then every 30 when the member is silent. Hearing the member brings the next try forward at most once in 10 minutes. Without that limit, a board that is near but refuses would start a new round with every position it sends. A board without room says so (state 4 or bit 2), and the sender waits for the word that there is room again. After 30 minutes without it, it tries once as usual, because the word can be lost. A confirmed text ends the wait. On the whole board one such round runs at a time, and group texts go first. The member that has waited longest for that round gets it, and an answer does not shorten a wait more than any other word from that member: one that confirms nothing cannot keep the others waiting.

## When it ends

| What happens | Private chat |
|---|---|
| Member removed | The gateway stops at once. Texts waiting for them become `failed` and are deleted. The member's board stops when the new roster reaches it; until then its texts are refused and stay unconfirmed. The gateway keeps the pair's keys until the group is forgotten, as today. |
| Member leaves | Their board stops sending when they tap Leave and drops waiting texts. The gateway stops when it takes the leave. Until the leave reaches it, it still believes they are a member. |
| Group ended | Both stop. Keys go as they do today: on the member's board after the end is confirmed, on the gateway when the group is forgotten. |
| Group forgotten on the gateway | Refused while private texts are waiting to be taken by a server that can take them. Otherwise everything of that chat goes with the group. |
| Trust in the administrator stopped on the board | Nothing is sent or taken, because the board holds no roster for the group. The keys go too, except while a leave is still waiting to be delivered. |
| Same person joins again | A new, empty chat with a new tag. Nothing waiting is carried over. |
| Gateway board replaced or erased | It has a new identity. Its groups are new, with new invites, and so is the chat. The app must never join it to the old one because the name is the same. The old group stays on the phones, silent, until each person leaves it. |
| Server replaced, same board | The chat goes on. The new server has no older texts unless its data was moved. The phone cannot tell. |
| Server or its link away | Texts from members wait on the gateway, up to its limit. After that it says "no room" and they wait on the members' boards. |

Both sending and taking check the present roster every time. The keys being there is never enough.

"Deleted" means the record is gone for the board. The bytes can stay in flash until the space is used again.

On the phone the history stays, read-only, until the person deletes the chat. The server keeps its own copy by its own rules.

**In two groups of the same server** a person has two chats, one per group. Each ends with its group.

### Turning it off

The person can turn private texts from this server off, and on again. The server is told ("turned off"), waiting texts end as `failed`, and new ones are not accepted. The board keeps the setting for that membership. It is separate from the group: group texts and the roster still arrive. Leaving the group is how to stop those.

This differs from Block in a normal chat, which the other side never notices. Here silence would either report texts as delivered that nobody sees, or keep the gateway trying for a day. For a server that may be running an event, a clear "turned off" is better.

Blocking the gateway's key as a contact does not apply: it is never a contact.

## On the board

| | Size | NVS entries |
|---|---|---:|
| Received private texts not yet collected | 16 | 129 |
| Sent private texts | 16 | 129 |
| State per administrator pair (join, tag, numbers, digest, notice, answer, off) | 20 | 120 |
| What the last connected app could do and the last "on" or "off", at the same record size, and the namespace | 1 | 7 |
| **Total** | | **385** |

- The storage plan rises from 14,470 to about 14,855 of 16,128 entries. No existing record changes. The records must stay within 160, 160 and 96 bytes, and each area has one record size, because the storage check allows only one.
- **Limits:** at most 4 texts waiting per member and direction. A send beyond that, or with every place waiting, is refused with "full". A waiting text is never pushed out by a newer one; it can be cancelled. The oldest finished one makes room, once the server or the phone has its result, or after 24 hours on a member's board: a newly installed app does not know which numbers to ask for.
- Received texts also count at most 4 per member, so one member cannot fill the gateway for everyone alone. Four members together still can while the server is away.
- **Memory:** about 6 KB, in external RAM with the rest of the group messenger. A gateway build has about 16 KB more there for what waits for the server's answer; it is made again from the records after a restart. No new task and no new buffer in internal RAM.
- **At rest:** texts are in plain flash, like group texts and the pair keys: a received one until it is collected, however long that takes, because its sender was told it is delivered; a sent one until it is confirmed, cancelled or 24 hours old. Normal private chats keep no text in flash; waiting through a restart needs it.
- **Time** is the board's running time, as for group texts. A waiting text's age is saved every 4 hours, so a restart gives it back at most that much.

### Phone commands

Group operations 29 to 33 with feature bit 21, in the frames of the other group commands. The bytes are in `companion_server_direct_configuration.hpp`, with shared test vectors in `tests/fixtures/companion_server_direct_v1.tsv`.

| Operation | Does |
|---|---|
| 29 Server Chat State | For one group: is it run by a server, are private texts on, turned off here, can a text be sent now, the chat tag, how many wait, the last number sent |
| 30 Turn On or Off | For one group |
| 31 Send | Text to the group's server, under the chat tag the app shows. Answers with its number, or "stale" when the chat started anew |
| 32 Read | Oldest received private text after a serial. The board drops the texts up to that serial: the phone has them. A serial goes with the boot value it was read with; after a restart it drops nothing and starts again with the oldest, which the app may have already. "Stale" for a serial it never gave out |
| 33 Delivery | Waiting, delivered or failed with the reason, for one number. Also after the chat ended |

When the answer to a send is lost, the app reads the last number sent: if it went up, the text was accepted. The board tells the server whether the connected app has the feature bit.

A phone paired with a **gateway** board does not get these: 29 to 33 are refused there. The texts belong to the server, and the phone could otherwise collect one before the server has it.

### Build switch

`OPENTRAIL_SERVER_DIRECT`, off by default and refused in a V1 production build, as groups nearby is. Without it the kinds stay unknown, the operations are refused and the feature bit is not set. Only the storage areas themselves (above) are known to every build.

## The link to the server

The plain link used in development has no sign-in. Anyone on that network could read private texts and write as the server. So the gateway offers direct messages only on a link whose server certificate it has checked, the same rule as `join.approve`. It does not say it has the feature on a plain link, sends members no notice and answers the commands with `unsupported`. A bench image can lift this with its own switch, for tests with made-up texts only.

The admin page needs its own protected connection as well, for the texts and for the invite: a changed invite page decides whose board a person joins. The board cannot see that; it is a condition for the server's release.

## Security review

The attacker can hear everything, send anything, repeat old frames, run changed firmware on their own boards, and be a member of the group. They cannot break the primitives.

| # | Attack | Outcome |
|---|---|---|
| 1 | Another member reads a private text | They do not hold the pair's keys. |
| 2 | Another member writes as the server, or as Ana | Kind 13 is taken only on the QR pair with the administrator. The sender comes from the pair, not from the text. |
| 3 | The invite is swapped on the way to the person | They join the attacker's group and get a private chat with the attacker. **Not caught by anything on the boards.** The admin page must be protected; a printed invite can be covered over. |
| 4 | The invite is photographed and used by someone else | They are in the group under the name they typed, and private texts to that name go to them. The invite lives 3 minutes, and the server shows every join. |
| 5 | An ordinary administrator claims to be a server | The app shows a chat with a server that can write to its members. It could write to them in the group already. The warning makes people more careful, not less. |
| 6 | A server hides that many people read along | Possible with changed firmware. It then has no private chat, only the group. |
| 7 | Old frames played back | Refused by the pair's counters. Tag and number are a second check. |
| 8 | A private text shown in the group | Separate kind, storage and commands. Tests must fail when any of them is joined up. |
| 9 | A listener learns who is written to | **Partly possible.** Frame headers name both boards in short form, and lengths show. Notice and answer have lengths of their own, so a listener can tell that a group has a server and which members answered. A frame to one member with none to the others looks like a private text. Content stays hidden. |
| 10 | A member floods the gateway | At most 4 kept per member. Their airtime is the same as they can already use with group texts. |
| 11 | A board is stolen | Uncollected texts and the pair's keys can be read out. See the comparison above. |
| 12 | Someone on the server's network | Closed by the protected link, the only one that offers private texts. See above. |
| 13 | A phone paired with the gateway board | Cannot read or send private texts. It can still administer the board. |
| 14 | Names that imitate a server | The app draws the server mark from the notice, never from a name. |
| 15 | A removed member keeps writing | The gateway checks its own roster at every text. |

An independent review of the first version of this design on 2026-12-27 found no way for another member or a third party to read or write a private text, given a genuine invite. It did find wrong claims and gaps: going back to older firmware, false "delivered" after a lost record, what a join at a gateway proves, tries that refusals could multiply, and rules missing from the contract. They are corrected above.

A second look at the corrections found no way in either. It found that two boards could keep making new chat tags or wait for each other for a day. The rules on the tag, on when a notice goes and on "no room" are its result. They have to be proven by tests that lose every kind of confirmation and cut the power at every save.

A third review, of these rules as code (OT-0714), ran them with random losses, restarts and power cuts. With intact records it found no false "delivered", no text shown twice and none lost without a result. It found faults that are corrected, each with a test: a member away when first asked stayed without a chat for a day, a value that changed back after a lost confirmation left the boards disagreeing for as long, one member could take every round from the others, and clearing a group after a storage fault could use a number twice. What remains: when the gateway's storage is put back to before a text and the same words are sent again, they are reported as delivered and not shown a second time.

A fourth review repeated refused frames, as the link does. It found that a member's board took such a text the second time, and that one failed read of who administers the group ended the chats on the gateway. Both are corrected, each with a test. "Not the administrator" now counts only when the roster agrees.

**Needs attention in the build**

- Private texts, notices and answers need their own "in flight" kinds in the messenger. Sharing the group text's would mark the group text with the same number as delivered.
- The remembered result of a command holds 256 bytes, and a longer one is silently not remembered. A `direct.send` result comes close. It has to fit, checked when building.
- A finished text's event stays due in its record until the server has it. The link's queue has only 8 places for all events.

## Private chat between two members

D-376 lets a member open a private chat with another from the group's member list; the other accepts with one tap. **It shares less with the above than it may seem.**

- The pair between two members is set up from the administrator's roster. It proves "the board the administrator listed as Ana", not that anyone checked Ana's device. An administrator can list a board of their own under a name of their choosing.
- That chat must stay when someone leaves the group, so it cannot live on the group's pair. It has to become a normal chat, with its own keys and one of the 8 places.

Outline, for its own design and review:

1. Ana's board sends a request over the introduced pair (kind 14), with a fresh random half of a contact secret.
2. Bob's phone shows "Ana from Group X wants a private chat". Bob taps Accept, and his board returns its half.
3. Both now hold a contact secret for each other's exact key. The existing "start again" request (OTDC 28) opens the chat.

It must not weaken chats that exist:

- The contact is marked "met through Group X, not checked", in the board's own record and not only in the app. Only a code check removes the mark. Whether such a contact passes "Only my contacts can ask to chat" has to be decided.
- It never replaces or changes a contact, secret, request counter or block that is already there. With the contact list full it is refused; today a new contact pushes out the oldest one without a chat.
- Block stays silent: a blocked person's request is confirmed by the board like any other and then dropped, so it looks like one nobody has answered.
- "Only my contacts can ask to chat" applies to these requests too.
- Requests are limited, and only a present member can make one.

What the two features share is the pair, the way of adding kinds and answers, and app wording. Storage, commands and most tests are separate.

Relaying by members (kind 10, D-377 part 3) must never carry a private text.

## Build order

Each step is one or more small pull requests, with host tests, behind the switch.

1. The storage areas in every build (names, keys, sizes, budget, erasing), with the test for going back. This one is not behind the switch and writes nothing. Then kinds 11 to 13 and the kept records.
2. The messenger: notice, answer, tag, sending, receiving, ends. One test per row of [When it ends](#when-it-ends), a power cut at each save, a lost confirmation of each kind, and a run against the messenger without the feature. A mutation test removes each check in rows 2, 8 and 15 and each "does not fit" rule.
3. Phone commands, feature bit and shared test vectors for the app.
4. Gateway commands and messages. Needs the protected link for use beyond a bench.
5. Bench: gateway and two members, one of them on older firmware. Measure lowest free internal RAM with four groups and the protected link.

## Settled choices

Settled on 2026-12-27.

| Choice | |
|---|---|
| Turning private texts off | The server is told. The alternative, silence as with Block, reports texts as delivered that nobody sees. |
| Before the protected link exists | Bench only, with made-up texts. |
| Storage areas known to every build | In the first V1 release, so that a board can always go back. It writes nothing. |
| One chat per group, not per server | Yes, because it ends with the group. |
