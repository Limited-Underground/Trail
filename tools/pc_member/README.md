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
| Scan, pair with passkey, claim, reconnect after a board restart | this PR (OT-0602) |
| Status: names, battery, GPS, firmware version, radio | this PR (OT-0602) |
| Groups: list, join by invite code, create and invite, texts, leave, delivery | next PR (OT-0603) |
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
- `-v` prints every log record as it is written.

Scriptable from Python:

```python
import asyncio, sys
sys.path.insert(0, 'tools')
from pc_member import open_board

async def main():
    member = await open_board('board-c')
    print(await member.status())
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

`python -X utf8 -B tests/host/pc_member_tests.py`: the codecs against the shared fixtures in `tests/fixtures/`,
and the connection sequence against a fake board. No Bluetooth needed.
