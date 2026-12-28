# MeshTrail PC member (test-only)

A bench tool that lets this Windows PC act as one more MeshTrail phone, so group checks can run with three
members and the I-333 check can give one board two direct chats. Owner decision D-370 (2026-12-22). It is never
released and never user-facing; the Windows App is post-V1.

It speaks the MeshTrail App's companion protocol to one board over BLE, in the same order as the app
(`BleCompanionRuntime.kt`): bond, read Protocol Info, claim, read the profile 5 configuration info, first
snapshot, version check, then one request at a time.

## What it can do

| Area | State |
|---|---|
| Scan, pair with passkey, claim, reconnect after a board restart | OT-0602 |
| Status: names, battery, GPS, firmware version, radio | OT-0602 |
| Groups: list, join by invite code, create and invite, texts, leave, delivery, location agreement | OT-0603 |
| Direct chats, location sharing, a fixed test position | OT-0604 |
| A test page in the browser (Messages, Group, Device) for testing without a terminal | OT-0612 |
| Radio region (US915), "Your name" and "Nearby name" for a new board | OT-0614 |
| Sends this PC's time of day to the board, as the app does; clean close and connect retries | OT-0615 |
| Warns before connecting when the device register (D-380) shows someone else holds the board | OT-0616 |
| Invite codes checked against the app's rules before they are shown; a cut-short code is named as such | OT-0625 |

| Brought up to the current app and firmware: joins and chats by code need no confirming, texts wait and go again | OT-0723 |

Used on board C on 2026-12-22 (pairing, a group, group texts). The OT-0723 changes have run only against the fake
board in the host tests.

## Setup

Windows 10/11 with Bluetooth LE, Python 3.12 or newer:

```powershell
python -m pip install bleak winrt-Windows.Devices.Bluetooth winrt-Windows.Devices.Enumeration segno
```

`segno` draws the invitation QR code on the test page; without it the page shows the invitation as text only.
The QR code is the dependable way to get an invitation from this PC to a phone. The app's invite screen blocks
screenshots, so a phone-made invitation cannot reach the PC either, unless a camera reads it. In the CLI,
`invite GROUP LABEL` prints the code on a line of its own and copies it to the clipboard. Copy from the terminal
only with care: a wrapped line can cut the code short, and the app then calls it not a MeshTrail invite code.
`invite-check CODE` reports a cut copy as "cut short: 127 of 173 bytes".

## Use

Run from the repository root.

```powershell
python tools/pc_member --version
python tools/pc_member scan
python tools/pc_member pair board-c --code K7M2QX
python tools/pc_member status board-c
python tools/pc_member shell board-c
python tools/pc_member run board-c steps.txt
```

- `pair`: restart the unowned board, which then accepts pairing for 60 seconds and shows a 6-character setup
  code. The tool finds it, Windows asks for the six-digit passkey on the board's screen, and the tool claims the
  board as this PC's. A board has one owner: after this, board C belongs to the PC, not to a phone.
  If the tool's pairing fails, pairing in Windows Settings (Bluetooth, Add device) works too; then run
  `pair board-c --address XX:XX:XX:XX:XX:XX` to save the label and claim.
- `shell`: stays connected and takes the commands `help` lists. If the board restarts, the tool reconnects by
  itself (after 1, 2 and 4 seconds, then every 15 seconds) and runs the claim again.
- `run`: the same commands from a file, one per line; `wait SECONDS` pauses.
- `listen on` shows new texts and delivery changes in the background; `watch SECONDS` does the same for a while.
- `-v` prints every log record as it is written.

### The device register (D-380)

Before any connect (`status`, `shell`, `run`, `pair`, and **Connect** on the test page) the tool runs
`Portfolio\tools\Device-Use.ps1 -Check <device>`. If someone else holds the board it prints one warning line
(on the test page, a red notice) and connects anyway: it is a warning, not a block. Claim the board yourself
first with `Device-Use.ps1 -Claim board-c -By <who> -For <what> -Hours <n>` and `-Release` it when done.

- The device name is the board label (`board-c`); `--device NAME` gives another one.
- `--as WHO` is your name in the register: your own claim gives no warning.
- `LU_DEVICE_USE` points to another copy of the script. Without the script (another clone) the check is skipped.

### When connecting fails

- After the claim the tool sends this PC's local time of day to the board (24-hour clock), as the app does on
  every connection, so the board's screen shows the time.
- The first connect is tried three times (again after 3 and 6 seconds). The error line says which step failed
  and whether the board dropped the link, for example
  `error: the board dropped the link during connect (TimeoutError)`.
- Before closing, the tool waits until the board has sent nothing for a second, so no reply is cut off.
- Prefer one `shell` (or the test page) to many separate `status` and `run` calls: each of those connects and
  disconnects once, and on 2026-12-22 board C stopped accepting connects after a few such cycles until its RST
  button was pressed (I-462).

### Setting up a new board

A new board holds its transmitter until a radio region is saved (its log says `lora_link transmit held
region=0`), which the phone app does at setup. V1 is US915 only (D-309).

| Command | What it does |
|---|---|
| `region` | show the saved radio region, or that none is saved |
| `region us915` | save US915, as the app does: read the revision, then select with it. The board may transmit at once |
| `name TEXT` | set "Your name", the board's own name (up to 32 characters) |
| `nearby-name TEXT` | set "Nearby name", the name people nearby see (`public-name` is the same, with an optional `hidden`) |

For example: `region us915`, `name Trail Bench 3`, `nearby-name Trail Bench 3`, then `status`.

### Groups

| Command | What it does |
|---|---|
| `groups` | list the board's groups, their members and Device IDs |
| `group-create NAME [off\|preferred\|required] [share]` | create a group; `share` is the agreement to share location, needed for Required |
| `invite GROUP LABEL` | print an invite code (works once, for 3 minutes); the QR code carries the same text |
| `invite-check CODE` | show the group name and location rule of a code without joining |
| `join CODE [share] [SECONDS]` | join; for a Required group `share` is required, for Preferred it is optional. Nobody confirms anything on the boards; the tool shows each step. The group is listed once the administrator's device has sent its list, a few seconds after "Joined" |
| `join-progress [SECONDS]` | follow a join that is running |
| `group-send GROUP TEXT` | send a group text (up to 80 bytes) |
| `group-read` | show new group texts |
| `group-delivery` | delivery of the texts this tool sent, in the app's words |
| `group-coming GROUP` | how many texts each member still has coming to this board |
| `group-share GROUP [on\|off]` | show location sharing with a group, or turn it on or off |
| `group-pairs GROUP` | whether this board is connected with each member |
| `group-leave`, `group-end`, `group-remove`, `group-forget` | leave (member), end (administrator), stop trusting, clear the place of a removed or ended group |

`GROUP` is the slot number, the group's name (or its start), or the last six characters of its ID.

### Direct chats and location

| Command | What it does |
|---|---|
| `chats` | list direct chats: slot, the other person's name and Device ID, state |
| `chat-start` | start a chat: prints a six-digit code to tell the other person |
| `chat-join CODE` | join with the other person's code (`123456` or `123 456`) |
| `chat-requests`, `chat-answer ID` | requests from people nearby, and accepting one |
| `chat-send CHAT TEXT`, `chat-read`, `chat-delivery` | texts (up to 86 bytes), new texts, delivery, in the app's words |
| `chat-end CHAT`, `chat-block CHAT` | end a chat; block the other person |
| `chat-share CHAT [on\|off]`, `chat-where CHAT` | show location sharing in a chat, or turn it on or off; the other person's shared position, on screen only |
| `position LAT LON`, `position off` | this PC's fixed test position in degrees, sent as the phone's fix every 5 s while `listen on` runs |

The two boards prove the code to each other, so nobody confirms anything after typing it. Both boards need firmware
with feature bit 20 (chat by code with code proof). A text waits until the one before it has arrived, and one that did
not arrive goes again by itself, as in the app, while the test page or `listen on` runs.

`CHAT` is the slot number, the other person's name (or its start), or the start of their Device ID. A board holds up to 8 chats, and the I-333 check needs two of them on one board.

Scriptable from Python:

```python
import asyncio, sys
sys.path.insert(0, 'tools')
from pc_member import open_board
from pc_member.groups import GroupClient

async def main():
    member = await open_board('board-c')
    print(await member.status())
    groups = GroupClient(member)
    for group in await groups.refresh():
        print(group, [m.alias for m in group.members])
    await member.close()

asyncio.run(main())
```

## How to test on your own

The test page does everything the commands do, with buttons. It is a test tool, not the MeshTrail App
(D-373): nobody else sees it, and it only works on this PC.

1. **Start it.** Double-click `tools\pc_member\MeshTrail PC member.cmd`. A black window opens and your browser shows
   the page. Keep the black window open; closing it stops the tool. If the browser does not open, copy the address the
   window shows (it starts with `http://127.0.0.1:`) into the browser.
2. **Connect.** Press **Connect board-c** at the top of the page. For a board this PC has not paired yet, open
   **Device** and restart the board: for 60 seconds it shows a 6-character setup code. Type that code and a name for
   the board, press **Pair**, then type the six-digit passkey the board shows when the page asks.
   A new board also needs **Set up this board**: press **Save US915** (until then it does not transmit),
   then save **Your name** and **Nearby name**.
3. **Join a group.** Press **Join a group**, copy the invite code from the server's admin page (or another member's
   invitation) and paste it. Agree to share if the group requires it, then press **Join**. It works once, for
   3 minutes. Nobody presses anything on the boards. The group's chat opens by itself when the group is there.
4. **Chat with one person.** On **Messages**, press **Start a chat** and tell the other person the code, or type
   their code and press **Join with a code**. The chat opens by itself. Under each of your messages you see how far it
   got, in the app's words. Someone nearby asking to chat shows under **Chat requests**.
5. **Share the test position.** In the group or chat, press **Share my location**, then **Use the test position**.
   It is a made-up place; **Device** can change it. Only the groups and chats where sharing is on get it. In a group
   that requires sharing you cannot stop; leave the group instead.
6. **Make a group** on the **Group** tab, and invite with the QR code or the copied text. The same tab leaves, ends
   and clears groups: a board holds 4.

The top line shows whether the board is connected or reconnecting; after a board restart it reconnects by
itself. Messages in grey at the top say what happened, in words. The log rules below apply to the page too.

The page listens on this PC only (127.0.0.1), and its address carries a key that is new each time, so other
programs cannot use it. Codes, invitations, passkeys and the test position stay in the tool's memory: they are
not written to the logs or to disk.

### When the board gets another firmware image

With the board's storage kept, the pairing with this PC and the board's groups, chats, names and region stay, because
the gateway and the client image use the same storage areas. Press **Connect** as before. This is read from the code and
not tried on a board.

- "Kept" means both storage areas, `nvs` and `ot_state`. With only one of them erased, the board refuses to start its
  secure functions.
- If the pairing is lost on one side, the page says so. Press **Forget this pairing** on **Device** and pair again. A
  board that still has an owner needs a factory reset first, which clears its groups and chats.
- Old groups stay on the board and take up its 4 places. Leave or end one, then clear it, to make room.

### When an update is needed

If the version check says that the board or this tool is too old, the page says which one to update. Groups, chats and
location are then off; status, names and the radio region still work.

## Logs and saved data

Everything goes to `D:\LimitedUnderground\Build\pc-member\` (set `MESHTRAIL_PC_MEMBER_LOG_DIR` to change it):

- `<label>-<time>.jsonl`: every command and event with a UTC timestamp;
- `boards.json`: board labels and BLE addresses.

Never written anywhere: keys, the bond (Windows keeps it), claim correlations, passkeys, invite and chat codes,
positions (this PC's and other people's). Commands are logged by name only, since their arguments can be codes. Test message text is logged.
The keys stay on the board.

## Tests

`python -X utf8 -B tests/host/pc_member_tests.py`, and the same for `pc_member_groups_tests.py`,
`pc_member_direct_tests.py` and `pc_member_gui_tests.py`: the codecs against the shared fixtures in `tests/fixtures/`,
the app's flows against a fake board, and the test page's server, actions and rules. No Bluetooth needed.
