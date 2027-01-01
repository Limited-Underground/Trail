# MeshTrail for Windows

A Windows application that connects this computer to a MeshTrail board over Bluetooth, to talk to other people's
boards. It sets up a device, keeps the connection, shows how the device is doing, and has private chats, contacts and
groups. There is no installer yet, and nothing here has run with a board.

It speaks the same protocol as the [Android app](../android/README.md). One board belongs to one phone or computer.

## What is where

| Folder | What it holds |
|---|---|
| `src/MeshTrail.Core` | The protocol, the board session and the rules of private chats and groups. No Windows or Bluetooth code, so all of it is tested with a fake board |
| `src/MeshTrail.Platform` | Windows parts: finding and pairing a board, the Bluetooth link, the encrypted files of saved boards and chats |
| `src/MeshTrail.App` | The window: setup, the pages, the shortcuts, and what connects them to the board session |
| `tests/MeshTrail.Core.Tests` | The shared vectors in `tests/fixtures`, and the session against a fake board |
| `tests/MeshTrail.App.Tests` | The real window with a fake board, used with keys and buttons. No window opens on the screen |
| `tests/MeshTrail.App.Pictures` | Draws the pages to PNG files: `MeshTrail.App.Pictures <folder>`, and `MeshTrail.App.Pictures <folder> bubbles` for the second look |

## The connection

The order is the Android app's: read Protocol Info, claim, read it again, first status, version check, clock. After that
one request at a time. A lost link is made again after 1, 2 and 4 seconds, then every 15 seconds. A board that belongs to
someone else, or a lost pairing, is not tried again.

The version check names only what this app can do now: group messages (bit 0), invites (2), leaving (3), ending and clearing
(4), private chats (5), names (7), radio region (8), the blocked list (13), who administers a group (17) and chats by code
(20). Location adds its bits together with its code ([compatibility](../docs/protocol/COMPATIBILITY.md)).

## The window

Every action has a button. `?` or F1 shows the shortcuts of the open page, and the terminal look also lists them in its bottom
line. Single letters and numbers do nothing while someone types in a box.

Settings at the top of every page has the look, the colours, dark or light, and how urgent messages are sent. The app keeps
the choices in `look.txt`. A new installation starts with the terminal look, dark.

| Look | What it is |
|---|---|
| Terminal | One lettering, tables, boxes with bars, and the line of shortcuts |
| Bubbles | Cards and chat bubbles: others left, yours right, with the time and status under the text |

Both do the same things with the same words. They share the models, the actions and the dialogs; only `TerminalShell` and
`BubblesShell` with their three pages, and the styles in `Look`, differ. A test compares the two on each page. In Bubbles the
facts of the boxes above a chat stand in Chat options and Group options, and the Device page has no history bars.

The window follows the text size of the Windows settings: everything grows with it, as far as the smallest layout (940 by 560)
still fits the window. A new size counts when the window comes to the front again.

- Setup goes on where it stopped: the device itself says whether its name or radio region is still missing.
- The app saves one name for the device and for other people. A new device stays not discoverable by people nearby,
  because this app has no people nearby yet; the Android app asks, with the switch on. A choice made earlier on the device
  is kept.
- The Device page reads the device every 3 seconds while it is open, else every 30, as the Android app does. The bars are
  the last 20 minutes; they start empty and are not saved.
- One window per person. A second start brings the first window forward, or waits for it when it is just closing.
- Forgetting a device removes it and the pairing from this computer. The device keeps its owner until it is reset.

## Private chats and contacts

The rules are the Android app's (`V1DirectConversations.kt`) and the PC test tool's (`tools/pc_member/direct.py`).

- A chat starts with a six-digit code. The two devices prove the code to each other, so nobody has to accept.
- "Need assistance", in just these words, goes before every other message of the chat, also when ten wait. The one that was on
  its way goes on after it with its number. While one is still to arrive, sending it again adds nothing, but one that
  failed or that the board did not take yet is tried at once. A board that can
  (feature bit 22) also sends it before the texts it holds.
- "Need assistance" is shown in the warning red, sent and received, in chats and groups. One that came in and was not seen
  stays in a strip across the top of every page until its chat is opened.
- The red "Need assistance" button goes when it is held for 1 second, or when it is pressed and then pressed again within 3
  seconds. Settings chooses which; holding is the default. A second press in the first half second doesn't count, so a double
  click sends nothing. Enter and Space work like the mouse, and a key that is kept down is one press. Another chat or page, a
  box, another window or the other setting ends a press that was begun, and nothing is sent. A screen reader can't hold a
  button, so its press always counts as one of two. Written in the message box, the words go as before.
- Quick messages above the message box go with one click, except the red one, with the Android app's words, also in groups. "Need assistance" comes
  first, in the warning red. Edit quick messages adds up to 12 of the person's own, none longer than a group message can be; they are kept in `chats.dat`.
- One message per chat is on its way; up to ten wait behind it. A message goes again with the same number until the other
  person's phone or computer has it. Only then it says Delivered.
- A waiting message can be changed or deleted. One that was already given to the device can only be deleted, and only
  while it says that it failed.
- A message that came in is saved before the other side is told that it arrived.
- A contact is the key of the other device, not its name. When a device sends another name, both names are shown until the
  person sets a nickname.
- The last 200 messages of each chat and 200 contacts are kept. Ending a chat removes its messages here.
- Not here yet: starting a chat again without a code, people nearby, chat requests, notifications and
  location.

## Groups

The protocol rules are the Android app's (`BleGroupRosterSession.kt`, `V1GroupChat.kt`) and the PC test tool's
(`tools/pc_member/groups.py`).

- Join with an invite code, pasted also when a mail broke it into lines. The two devices check each other and nobody presses
  anything. The join goes on when its box is closed, and the group opens by itself unless someone is writing then.
- Create a group, invite one person at a time with a code or its picture for a phone's camera, leave, end and clear.
- Up to 80 bytes a message. The board keeps it and sends it again to each member it hears, so the app gives it each message
  once.
- When the board says that it did not take a message ("stale"), the message stays queued and goes by itself: after 5 s, then
  each time twice as long, at most 5 minutes apart. After 25 hours of this it is not sent, and
  the person chooses Try again or Delete. The next messages wait for that choice.
- "Need assistance" waits for nothing but its own next try: not for the message before it, a full queue or a choice. The
  other messages of the group wait until it has gone out or was given up. While nobody has it, sending it again adds nothing.
  One that is still here is then tried at once, and its waits start from 5 s again. It is not given up later for it.
- When the board's answer is "uncertain" or lost, the message may be out. It says that the board didn't confirm it and never
  goes again by itself: the person chooses Send again, which warns that the group could get it twice, or Delete. The next
  messages go on, but from two such messages they wait for that choice.
- The words are the Android app's. They count the members the board sends to and
  name the others after it: Sent to all 2 · 1 member not connected yet. They never say Delivered, because a board doesn't
  report whether a member's phone or computer has it.
- The next message waits only while nobody has the one before. Up to ten wait, and can be changed or deleted here.
- The messages of a group stay readable after leaving it or after its end, until the person deletes them.
- This app can't share a location yet. It joins a group that prefers locations without sharing, and neither joins nor creates
  one that requires them.
- Not here yet: member locations, how many messages are still coming, and scanning an invite with a camera.

## Secrets

- Windows makes and keeps the pairing keys. The app never sees them.
- The six digits of a pairing go straight to Windows and are not kept.
- The list of saved boards is encrypted by Windows for the signed-in user (DPAPI), in
  `%LOCALAPPDATA%\Limited Underground\MeshTrail`.
- An invite code is shown and copied only when asked, and never saved or logged.
- Messages, groups, contacts and nicknames are encrypted the same way, in `chats.dat` in that folder. A file that can't be read is
  kept under another name and never overwritten.
- The session log, `log.txt` in the same folder, gets names of steps, kinds, counts and results only. When a
  Bluetooth step fails, it gets the step and the kind and number of Windows' error, not its text. It is at most
  about 1 MB, with one older file.

## Build and test

Windows 10 version 2004 or newer and the .NET SDK in `global.json`.

```powershell
dotnet test MeshTrail.Windows.slnx
```

Build output goes to `windows/artifacts`. Package versions are fixed in `Directory.Packages.props` and the lock files.
The app's number is `windows_app` in [`versions.json`](../versions.json); every build that is not a release adds a label,
such as `1.0.0-dev`.

| Package | Version | Licence | Used for |
|---|---|---|---|
| System.Security.Cryptography.ProtectedData | 10.0.14 | MIT | the encrypted files |
| Avalonia, Avalonia.Desktop, Avalonia.Themes.Fluent | 12.1.4 | MIT | the window |
| Net.Codecrete.QrCodeGenerator | 3.2.1 | MIT | the picture of an invite code |
| Avalonia.Headless | 12.1.4 | MIT | tests and pictures only |
| Microsoft.Windows.SDK.NET.Ref | 10.0.19041.57 | Microsoft Windows SDK licence | Windows' Bluetooth interface |
| Microsoft.NET.Test.Sdk, xunit, xunit.runner.visualstudio | 18.11.0, 2.9.3, 3.1.5 | MIT, Apache 2.0 | tests only |

All come from nuget.org. The letters are Atkinson Hyperlegible Mono (SIL Open Font License), cut from the Android app's
file; the licence is copied next to the app.
