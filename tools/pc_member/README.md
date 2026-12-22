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
| Direct chats and location sharing | after that (OT-0604) |

Not tried on a board yet: the first hardware run is the coordinator's, with the owner present.

## Setup

Windows 10/11 with Bluetooth LE, Python 3.12 or newer:

```powershell
python -m pip install bleak winrt-Windows.Devices.Bluetooth winrt-Windows.Devices.Enumeration
```

## Use

Run from the repository root.

```powershell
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

### Groups

| Command | What it does |
|---|---|
| `groups` | list the board's groups, their members and Device IDs |
| `group-create NAME [off\|preferred\|required] [share]` | create a group; `share` is the agreement to share location, needed for Required |
| `invite GROUP LABEL` | print an invite code (works once, for 3 minutes); the QR code carries the same text |
| `invite-check CODE` | show the group name and location rule of a code without joining |
| `join CODE [share] [SECONDS]` | join; for a Required group `share` is required, for Preferred it is optional. The join then needs the people at the boards to confirm; the tool shows each step |
| `join-progress [SECONDS]` | follow a join that is running |
| `group-send GROUP TEXT` | send a group text (up to 80 bytes) |
| `group-read` | show new group texts |
| `group-delivery` | delivery of the texts this tool sent: delivered, failed, not connected yet |
| `group-share GROUP on\|off` | location sharing with a group |
| `group-pairs GROUP`, `group-accept GROUP MEMBER` | board-to-board connections; the administrator's OK for a member |
| `group-leave`, `group-end`, `group-remove`, `group-forget` | leave (member), end (administrator), stop trusting, clear the place of a removed or ended group |

`GROUP` is the slot number, the group's name (or its start), or the last six characters of its ID.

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

## Logs and saved data

Everything goes to `D:\LimitedUnderground\Build\pc-member\` (set `MESHTRAIL_PC_MEMBER_LOG_DIR` to change it):

- `<label>-<time>.jsonl`: every command and event with a UTC timestamp;
- `boards.json`: board labels and BLE addresses.

Never written anywhere: keys, the bond (Windows keeps it), claim correlations, passkeys, invite and chat codes,
positions. Commands are logged by name only, since their arguments can be codes. Test message text is logged.
The keys stay on the board.

## Tests

`python -X utf8 -B tests/host/pc_member_tests.py` and `tests/host/pc_member_groups_tests.py`: the codecs against
the shared fixtures in `tests/fixtures/`, and the app's flows against a fake board. No Bluetooth needed.
