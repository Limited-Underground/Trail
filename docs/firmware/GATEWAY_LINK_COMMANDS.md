# Gateway link commands (dev-1)

How MeshTrail Server runs a group through its gateway board: the commands the server sends, the board's answers, and the events the board sends when a group changes. It adds to the development link dev-0 (Trail-Server `docs/contracts/gateway-link-dev.md`), which still defines the connection, `hello`, `ping`, `position`, `position_gone`, `group_text`, `ack` and `error`. The board side is [the gateway build](GATEWAY_BUILD_PROFILE.md).

**Status:** contract 2026-12-23 (OT-0644); the board side is built in the gateway image only (OT-0645), host-tested, not yet on a board. To try the commands without MeshTrail Server, use the [bench client](GATEWAY_BUILD_PROFILE.md#trying-the-commands-without-the-server).

## What stays on the board

The gateway board is the group's administrator. Its identity key signs every roster and invite, and it holds the keys it shares with each member. None of these ever go over this link. The server sends an intent ("remove this member") and gets the outcome.

There is no single group key in MeshTrail: each two members share their own pair keys. So there is no key to hand to the server and none to change for everyone when a member goes (see `group.remove`).

Without a server certificate in its settings the link is as open as dev-0: plain, LAN only, no sign-in. Whoever controls the server end can then run the gateway's groups. A gateway with a certificate speaks only TLS to that server and takes no command over the plain link ([secure link](GATEWAY_BUILD_PROFILE.md#step-3-the-secure-link-ot-0722-built-not-yet-on-a-board), built, not yet on a board). It must be in use, and server ownership (G-1 in the build profile) settled, before this leaves development. Until then the server must not offer these commands to everyone who can open its public map.

## Versions

- The gateway's `hello` gains two fields. A dev-0 server ignores them.
  - `protocol`: `"dev-1"`.
  - `boot`: 8 lowercase hex characters, new each time the board starts.
- A server that knows this contract answers `welcome` with `protocol: "dev-1"`. It sends commands only to a gateway whose `hello` said `dev-1`.
- The gateway sends `event` messages only after a `welcome` that said `dev-1`. Until the present link has had that `welcome`, it ignores commands: it does not run them and sends no result.
- New commands and new optional fields can be added within dev-1. A gateway answers a command it does not have with `unsupported`; both sides ignore fields they do not know.

## Commands

```json
{"type":"command","id":"c-1041","command":"group.send","group":"8123456789012345678","text":"Meet at the gate"}
```

One flat JSON object: string values only, no nested objects or arrays, at most 1000 bytes. `\u` escapes are accepted. `id` is 1 to 64 printable ASCII characters without spaces, quotes or backslashes, chosen by the server and never used for another command.

`group` is the group id in decimal, always as a string: it is a 64-bit number and does not survive as a JSON number. `member` is the whole member key, 64 lowercase hex characters.

| `command` | Fields | Result fields when `ok` is true |
|---|---|---|
| `group.list` | none | `groups`: up to 4 of `{group, name, rule, state, admin, version, members}` |
| `group.create` | `name` (1 to 47 bytes), `rule` (`off`, `optional` or `required`) | `group`, `version` |
| `group.invite` | `group`, `label` (optional, 1 to 47 bytes: who is inviting, shown on the joining phone; the gateway's name if left out) | `group`, `code`, `expiresIn` |
| `group.roster` | `group` | `group`, `name`, `rule`, `state`, `version`, `members` (below) |
| `group.remove` | `group`, `member` | `group`, `version` |
| `group.send` | `group`, `text` (1 to 80 bytes UTF-8) | `group`, `number`, `sentTo`, `noPair` |
| `group.delivery` | `group`, `number` (decimal string, from `group.send`; `"0"` asks how far the group's end went) | `group`, `number`, `delivered`, `total`, `failed`, `noPair` |
| `group.end` | `group` | `group`, `version` |
| `group.forget` | `group` | `group` |

Notes for each:

- **`group.list`**: what the board holds now. `state` is `active`, `ended`, or `left` (the board was removed from a group someone else runs; only `group` and `state` are given then); `admin` is true when this board administers the group; `members` is a count that includes the board. Read it after every `welcome`.
- **`group.create`**: a new group with the gateway as its only member and its administrator. A board holds at most 4 groups.
  - `off`: no positions in this group.
  - `optional`: each person chooses whether to share.
  - `required`: sharing is a condition of being in the group.

  The rule and the name are signed into the group and cannot be changed afterwards.
- **`group.invite`**: `code` is exactly the text a phone administrator shows today, `MESHTRAIL-INVITE-1:` and up to 383 base64url characters. Draw it as a QR code, and offer the same text to copy and paste. There is no shorter code: MeshTrail has none today.
  - `expiresIn` is whole seconds from this answer. An invite lives 180 s. A phone that scanned it in time may finish joining after it ends.
  - One invite is live per group. Asking again returns the same code with the time left; its first `label` stays.
  - The joining phone's board must be in LoRa range of the gateway. The gateway admits it with nothing to press; the joining person confirms on their own phone.
  - Up to 6 members in a group, the gateway included.
- **`group.remove`**: the gateway signs a new roster without the member and sends it to every member's board. From that moment the gateway sends the removed member nothing. Each other member stops when the new roster reaches its board, so one that is out of range may still send to the removed member until then. Removing someone who is not on the roster is `ok`, so a repeat is harmless. The gateway cannot remove itself; use `group.end`.
- **`group.send`**: sent as the administrator. `number` names the text for `group.delivery`; `sentTo` members have a connection to the gateway and `noPair` do not have one yet. `ok` means the board has taken the text, not that anyone has it. The gateway's own texts do not come back as `group_text`.
- **`group.delivery`**: `delivered` counts boards that confirmed. It never means read.
- **`group.end`**: ends the group for everyone. The board keeps the group, `ended`, while it tells the members. Repeating it is `ok`.
- **`group.forget`**: clears an `ended` or `left` group from the board and frees its place. It also drops the keys used to tell the members, so do it once `group.delivery` with `"0"` shows them all told, or when no one is left to tell. An active group is `refused`; one the board does not hold is `not_found`.

### Members in `group.roster`

```json
{"member":"<64 hex>","name":"Ana","role":"member","connected":true,"heardAgo":42,"rssi":-97,"snr":-9.25,"signalAgo":42}
```

| Field | Meaning |
|---|---|
| `member` | The member key, as in `position` and `group_text`. |
| `name` | The name signed into the roster, 1 to 32 bytes. |
| `role` | `admin` or `member`. The gateway itself is the `admin` of a group it runs. |
| `connected` | The gateway and this member have keys for each other. Left out for the gateway itself. |
| `heardAgo` | Seconds since the gateway last heard this member. Left out when it has not since it started. |
| `rssi` | Received signal strength in dBm, a whole number from -200 to 0: how strongly the gateway received the last frame from this member's board. The signal itself, without the noise around it (the radio's signal RSSI). Closer to 0 is stronger. |
| `snr` | Signal-to-noise ratio of the same frame in dB, in steps of 0.25, from -40 to 40. Negative is normal: LoRa works below the noise. Left out if the radio gave none. |
| `signalAgo` | Seconds since that frame. Always there with `rssi`, and never without it. |
| `battery`, `kind` | Reserved, optional: battery percent and device type. Left out: members do not send them to a group. |

About the signal:
- It is one direction only, from the member to the gateway. How well the member hears the gateway is not known.
- It comes from a frame received directly from the member's board and proven by its keys. No board passes on another board's group frames, so it is never a relay's signal.
- It belongs to the board, not to the group: a member of two groups shows the same signal in both. `signalAgo` can therefore be less than `heardAgo`.
- `rssi`, `snr` and `signalAgo` are left out until such a frame has come since the gateway started. An old signal stays, with its age: show the age, or treat it as out of date, for example after 10 minutes.

Leave a field that is not there out of the screen, or show it as unknown. Do not show it as zero.

## Results

```json
{"type":"result","id":"c-1041","ok":true,"group":"8123456789012345678","number":"17","sentTo":3,"noPair":0}
{"type":"result","id":"c-1041","ok":false,"code":"not_admin"}
```

Every command gets one result with its `id`, at most 2 KB. The server does not acknowledge it. `group` and `number` are strings; `ok`, `admin` and `connected` are booleans; the rest are numbers or strings as shown.

| `code` | Meaning | What the server does |
|---|---|---|
| `unsupported` | This gateway does not have the command. | Hide the feature for this gateway. |
| `invalid` | A field is missing, malformed or out of range. | Fix it; do not resend. |
| `not_found` | The board does not hold this group, or no longer knows this `number`. | Read `group.list`. |
| `not_admin` | The board does not administer this group. For `invite`, `remove`, `send` and `end`. | Do not offer it. |
| `refused` | Not possible in the group's present state: an ended group, or removing the gateway. | Read `group.list` and show why. |
| `full` | No place: 4 groups on the board, 6 members in the group, or no message records left. | Say so. |
| `busy` | Someone is joining this group now, the last invite names an older roster and has not expired, the group was created a moment ago and is not ready to send, the board did not take the text of a `group.send` (it never goes later), or too many commands wait. | Try again with a new `id`, within 3 minutes. |
| `unavailable` | The board cannot do it now (starting, or its identity is in use for a pairing). Nothing changed. | Try again with a new `id`. |
| `uncertain` | The change may or may not have been saved. | Read `group.list` or `group.roster` before trying again. |

A message the gateway cannot read as a command with a valid `id` gets no result.

## Repeats and restarts

- The gateway remembers the results of the last 8 commands that change something (`create`, `remove`, `send`, `end`, `forget`, and those named under [Asking to join](#asking-to-join-built-not-yet-on-a-board)). The same `id` again gets the same result and is not run again.
- No result after 10 s, or the link dropped: send the same command with the same `id`.
- The memory ends when the board restarts, which the server sees as a new `boot`. A command without a result is then unknown. Read `group.list` (and `group.roster`) to see whether it took effect, and do not resend `group.create` or `group.send` blindly: after a restart the board runs them again, which makes a second group or sends the text twice. Neither command shows whether a text went out, so let the person decide whether to send it again.
- Commands run one at a time, in order. Up to 4 can wait; one more gets `busy`.

## Events

```json
{"type":"event","id":"e-1f2e3d4c-7","event":"member.joined","group":"8123456789012345678","version":3,"member":"<64 hex>","name":"Ana"}
```

| `event` | When | Fields besides `id` |
|---|---|---|
| `member.joined` | Someone was added to a group the gateway holds | `group`, `version`, `member`, `name` |
| `member.left` | Someone left or was removed | `group`, `version`, `member`, `name` |
| `group.ended` | The group ended | `group`, `version` |

The server answers `ack` with the same `id`, as for a `group_text`; the gateway resends until it does. Events cover changes while the board runs. After every `welcome`, `group.list` and `group.roster` are the truth.

## Asking to join (built, not yet on a board)

People nearby can find a group and ask to join it; its administrator compares a short code and approves or denies ([Groups nearby and request to join](../security/GROUPS_NEARBY_V1.md)). Only a gateway image built with `OPENTRAIL_GROUPS_NEARBY` has this (OT-0744), and the switch is off by default.

**Only over the secure link.** The gateway runs these four commands, sends these events and adds `discoverable` only on a link whose certificate it checked and whose server took its key ([secure link](GATEWAY_BUILD_PROFILE.md#step-3-the-secure-link-ot-0722-built-not-yet-on-a-board)). On any other link, and in an image without the switch, the commands get `unsupported`. The gateway decides this itself for each command as it arrives; no field in a message changes it.

**Sign-in first.** The server must not offer any of these commands on a page that is open to everyone. It must not offer Approve until both this link and the admin page have sign-in.

| `command` | Fields | Result fields when `ok` is true |
|---|---|---|
| `group.discoverable` | `group`, `on` (`"true"` or `"false"`) | `group`, `on` |
| `join.list` | none | `requests`: up to 3 of `{request, group, name, code, expiresIn, removedBefore}` |
| `join.approve` | `request`, `name` (optional, 1 to 32 bytes: the name the group will see) | `request`, `group` |
| `join.deny` | `request` | `request`, `group` |

| `event` | When | Fields besides `id` |
|---|---|---|
| `join.requested` | A request is ready to show, with its code | `group`, `request`, `name`, `code`, `expiresIn`, `removedBefore` |
| `join.ended` | A request is over | `group`, `request`, `reason`: `joined`, `denied`, `expired`, `replaced` or `failed` |
| `invite.ended` | An invite from `group.invite` stopped working before its time | `group` |

- **`reason`** in `join.ended`:
  - `joined`: the device is in the group.
  - `denied`: by the server, or by a phone connected to the gateway.
  - `expired`: nobody answered in 5 minutes, or it was approved and did not start to join within 3 minutes.
  - `replaced`: the group's name or location rule changed, and the request was for the old one.
  - `failed`: anything else. The join broke off, the group can no longer be found (switched off, full or ended), the device was blocked, or another owner's phone took over the gateway.
- **An approved request** is no longer in `join.list`. Its `join.ended` comes when the join is over. If a join that broke off still completes later, `member.joined` says so: that event and `group.roster` are the truth.
- **Each event comes once.** When the outbox is full it is offered again later. A `join.requested` still waiting when its request ends is not sent, so the server may get a `join.ended` for a request it never heard of; it ignores that. A request that ended before it could be told is not told at all.
- **`request`** is a random 64-bit number as a decimal string. All requests are gone after a restart (a new `boot`). An Approve that arrives late then gets `not_found` and cannot let in someone else.
- **`code`** is 4 characters (`K742`), shown as `K7-42`. The joining person's phone shows the same code, so the administrator can check who is asking. `removedBefore` is a boolean: this device was removed from the group earlier.
- **`join.approve`** answers when the invite is on its way. The device is in the group at `member.joined`.
  - `not_found`: the request has ended.
  - `busy`: another join is running or approved on this gateway, in any group. The request stays in the list.
  - `invalid`: the name is not usable or already taken. A device that is in the group already comes back only under its name there, so leave `name` out. The request stays in the list.
  - `full`: as in [Results](#results).
- **`group.discoverable`** answers `not_found`, `not_admin` and `refused` as in Results; also `refused` when this group's name cannot be shown nearby (some joined emoji). `uncertain`: off works at once but could not be saved, or on was not saved; send it again with a new `id`. A full group stays switched on and is found again when it has room.
- **Trying again.** The gateway remembers the results of `group.discoverable`, `join.approve` and `join.deny`, failures included. After `busy` or `invalid`, send a new command with a new `id`; a corrected name is fine. Do not reuse the old `id`: once a command has run, it gets the old answer. A command that could not be read, or found the queue full, was not run and is not remembered.
- **QR invites.** Approving takes back an unused QR invite for the same group. The server stops showing that code when its own `join.approve` is `ok`, and at `invite.ended`. That event comes for a code this server got with `group.invite`, when an Approve took it back (also one made on a phone), when someone used it, or when the group ended. After a new `group.invite` nothing more comes about the older code. If someone has already scanned the invite and is joining, `join.approve` answers `busy` and the invite stays.
- **Time left.** Events are resent unchanged until acknowledged, so `expiresIn` in a late event can be too high. Read `join.list` after every `welcome`, and whenever the exact time matters.
- `group.list` and `group.roster` gain `discoverable` (boolean) for an active group this gateway administers. When it is missing, the gateway cannot be asked: hide the switch.

## Direct messages

Private texts between the server and one member of a group its gateway administers, both ways ([design](../security/SERVER_DIRECT_MESSAGES_V1.md)). Other members cannot read them. Everyone who can sign in to the admin page can. The board side is built and host-tested, not yet on a board (OT-0719). It is behind the build switch `OPENTRAIL_SERVER_DIRECT`, off in every normal image, so today a gateway answers these commands with `unsupported`.

**When it is available.** Both sides say so, each time they connect:

- The gateway's `hello` carries `directMessages: true`. It does so only on a link where it has checked the server's certificate. On the plain development link it leaves the field out, answers `unsupported`, and offers nothing to the members (whoever was told "on" before is told "off"). Only a bench image (`OPENTRAIL_SERVER_DIRECT_BENCH_LINK`) lifts this, for tests with made-up texts.
- The server's `welcome` carries `directMessages: true`. Without it the gateway sends no `direct_text` and none of the events below, so an older server sees nothing new. It also tells the members that direct messages are off, so nobody writes to a server that cannot take it. The gateway then answers these commands with `unsupported`, also when they are repeats.

The server must offer this only to people who are signed in, never on a page open to everyone.

| `command` | Fields | Result fields when `ok` is true |
|---|---|---|
| `direct.send` | `group`, `member`, `chat`, `text` (1 to 80 bytes UTF-8) | `group`, `member`, `chat`, `number` |
| `direct.delivery` | `group`, `member`, `chat`, `number` | `group`, `member`, `chat`, `number`, `state`, `reason` (only when `failed`) |
| `direct.cancel` | `group`, `member`, `chat`, `number` | the same as `direct.delivery` |
| `direct.status` | `group`, `member` | `group`, `member`, `direct`, `chat`, `lastSent`, `waiting` |
| `direct.check` | `group`, `member` | `group`, `member`, `direct` |

- **`chat`** is 8 lowercase hex characters, chosen by the board for one membership. When the person joins again, or the two boards had to start over, it is another chat: draw a line. Texts of the old one are over. `direct.status` leaves it out while there is none (`direct` is then `unknown`). It can be a new one after a `direct.changed`, so read `direct.status` then. `direct.send` names it so that a text written for the old membership cannot go into the new one.
- **`number`** is a decimal string and counts from `"1"` in each chat, separately for each direction.
- **`lastSent`** is the number of the last text from the server to this member that the board has stored, `"0"` when none; `waiting` (a number) is how many of them wait.
- **`direct.send`**: `ok` means the board has stored the text and will try for up to 24 hours of its running time, through restarts. Texts go one at a time, in order. At most 4 can wait for one member and 16 for the board.
- **`direct.cancel`** gives up a waiting text and frees its place. A text already `delivered` or `failed` stays as it is; the result says which. A cancelled text may still have arrived.
- **`direct.delivery`** and **`direct.cancel`** go by the kept text: they also work for a member who is no longer in the group and after the group has ended.
- **`direct.check`** asks the member's board again whether it can do this. It is for `unknown`, after someone updated their device. `ok` means the question is queued; the answer comes as `direct.changed`, and none comes from older firmware. At most once per 10 minutes and member, otherwise `busy`.

### Can this member get them

`direct` in `direct.status`, `direct.changed` and, for each member except the gateway itself, in `group.roster`:

| `direct` | Meaning | Show |
|---|---|---|
| `ready` | The board and the phone's app can do it. Also while that board has no room for more just now: texts then wait | The message box |
| `off` | The person turned direct messages from this server off | "Turned off by this person" |
| `app` | The phone's app is too old | "Their app needs an update" |
| `unknown` | The board has not answered: older firmware, or not heard since it joined | "Not available yet. Their device may need an update" |

Left out of `group.roster` when direct messages are not available on this link.

### Delivery

| `state` | Meaning |
|---|---|
| `waiting` | Kept on the gateway. The member may be out of range |
| `delivered` | The member's board has stored it. It does not mean read |
| `failed` | Given up. `reason`: `expired` (24 hours), `off`, `removed` (no longer a member, or joined again) or `ended` (the group) |

Further reasons: `cancelled`, and `restarted` (the boards had to start a new `chat`).

`failed` means not confirmed. If only the confirmation was lost, the text may have arrived, so do not send it again without asking the person. More states may come (`read` is not planned): show an unknown one as `waiting`.

The gateway keeps a finished text until the server has acknowledged its event, and then until it needs the place. After that `direct.delivery` answers `not_found`. If the server still has it as `waiting`, show "not known", never "waiting".

### A text from a member

```json
{"type":"direct_text","id":"d-1a2b3c4d-5","group":"8123456789012345678","member":"<64 hex>","name":"Ana","chat":"1a2b3c4d","number":"5","missing":0,"text":"At the north gate"}
```

- The server stores it, then answers `ack` with the same `id`, as for a `group_text`. The gateway resends until then and keeps it through a restart. The `id` never changes. The server keeps it together with the text, durably, and drops a repeat: the same gateway, group, member and `id`.
- Only `ack` counts. After an `error` the gateway keeps the text and sends it again on the next connection, or after 10 minutes. A text the server will never take must be acknowledged all the same, because it blocks the member's later ones and `group.forget`.
- Texts of one chat come in order. `missing` counts texts just before this one that never arrived.
- Never show or keep it among the group's texts, and never put it on a page that is open without sign-in. It can hold personal matters, so keep it out of logs.
- After `off`, `removed` or `ended`, a text the board had already taken can still come. Store it. `group.forget` answers `busy` while such texts are on their way to this server, and Forget Group on the gateway's own phone is refused. When a server without direct messages connects, that ends: clearing the group then deletes them.

### Events for direct messages

| `event` | When | Fields besides `id` |
|---|---|---|
| `direct.delivery` | A text became `delivered` or `failed` | `group`, `member`, `chat`, `number`, `state`, `reason` |
| `direct.changed` | `direct` changed for a member | `group`, `member`, `direct` |

The board keeps a `direct.delivery` that is due through a restart, so it can come twice with different ids. For events an `error` ends the resending too. `direct.changed` can be lost. After every `welcome`, read `direct.status` for the members in use, and `direct.delivery` for each text the server still has as `waiting`.

### Results for direct messages

| `code` | For these commands |
|---|---|
| `unsupported` | This gateway does not have it, or the link is not protected |
| `not_found` | No such group, chat or number. For `direct.send`, `direct.status` and `direct.check` also: no such member |
| `not_admin` | The gateway does not run this group |
| `refused` | The group has ended (not for `direct.delivery` and `direct.cancel`), `direct` is not `ready` or `chat` is not the present one (both for `direct.send`), or the member is the gateway itself. Read `direct.status` |
| `full` | 4 texts already wait for this member, or 16 on the board. The person decides: wait, or cancel one |
| `unavailable` | As in [Results](#results). For `direct.check` also: the gateway and that member share no keys yet |
| `invalid`, `busy`, `uncertain` | As in [Results](#results) |

**Repeats.** `direct.send` and `direct.cancel` are remembered with the other changing commands, so the same `id` does not send twice.

- **Failures are remembered too.** After `full`, `busy` or `refused`, try again with a new `id`.
- **One changing command at a time per gateway:** send the next one only after the result of the one before, whatever kind it is. The gateway remembers only 8, so with more at once a late repeat could run twice.
- **After a restart of the board** (a new `boot`) without a result, read `direct.status`. If `chat` is the same and `lastSent` is higher than the last number the server knows, the board has the text, and `lastSent` is its number. If `lastSent` is not higher, the text was not stored. If `chat` differs, it is not known; let the person decide.

## The same code as a phone administrator

| Command | What a phone administrator uses today |
|---|---|
| `group.create` | Create (OTGC 2) |
| `group.invite` | Invite and Read Invite (OTGC 5 and 6); the text form is the app's |
| `group.list`, `group.roster` | Read Roster (OTGC 4) and Group Pairs (OTGC 15) |
| `group.send`, `group.delivery` | Send Group Text and Group Delivery (OTGC 10 and 12) |
| `group.end`, `group.forget` | End Group and Forget Group (OTGC 9 and 16) |
| `group.remove` | **No phone command yet.** The board already does it when a member asks to leave (D-337): the same signed roster without that member. |

The gateway calls the group owner that serves the phone, on the same task and storage. There is no second group implementation.
