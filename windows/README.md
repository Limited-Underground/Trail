# MeshTrail for Windows

A Windows application that connects this computer to a MeshTrail board over Bluetooth, to talk to other people's
boards. It sets up a device, keeps the connection, shows how the device is doing, and has private chats and contacts.
Groups come next. There is no installer yet, and nothing here has run with a board.

It speaks the same protocol as the [Android app](../android/README.md). One board belongs to one phone or computer.

## What is where

| Folder | What it holds |
|---|---|
| `src/MeshTrail.Core` | The protocol, the board session and the rules of private chats. No Windows or Bluetooth code, so all of it is tested with a fake board |
| `src/MeshTrail.Platform` | Windows parts: finding and pairing a board, the Bluetooth link, the encrypted files of saved boards and chats |
| `src/MeshTrail.App` | The window: setup, the pages, the shortcuts, and what connects them to the board session |
| `tests/MeshTrail.Core.Tests` | The shared vectors in `tests/fixtures`, and the session against a fake board |
| `tests/MeshTrail.App.Tests` | The real window with a fake board, used with keys and buttons. No window opens on the screen |
| `tests/MeshTrail.App.Pictures` | Draws the pages to PNG files: `MeshTrail.App.Pictures <folder>` |

## The connection

The order is the Android app's: read Protocol Info, claim, read it again, first status, version check, clock. After that
one request at a time. A lost link is made again after 1, 2 and 4 seconds, then every 15 seconds. A board that belongs to
someone else, or a lost pairing, is not tried again.

The version check names only what this app can do now: private chats (bit 5), names (7), radio region (8), the blocked list
(13) and chats by code (20). Groups and location add their bits together with their code ([compatibility](../docs/protocol/COMPATIBILITY.md)).

## The window

Every action has a button. The bottom line lists the shortcuts of the open page, and `?` or F1 shows them. Single letters
and numbers do nothing while someone types in a box.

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
- One message per chat is on its way; up to ten wait behind it. A message goes again with the same number until the other
  person's phone or computer has it. Only then it says Delivered.
- A waiting message can be changed or deleted. One that was already given to the device can only be deleted, and only
  while it says that it failed.
- A message that came in is saved before the other side is told that it arrived.
- A contact is the key of the other device, not its name. When a device sends another name, both names are shown until the
  person sets a nickname.
- The last 200 messages of each chat and 200 contacts are kept. Ending a chat removes its messages here.
- Not here yet: urgent texts, starting a chat again without a code, people nearby, chat requests, notifications and
  location.

## Secrets

- Windows makes and keeps the pairing keys. The app never sees them.
- The six digits of a pairing go straight to Windows and are not kept.
- The list of saved boards is encrypted by Windows for the signed-in user (DPAPI), in
  `%LOCALAPPDATA%\Limited Underground\MeshTrail`.
- Messages, contacts and nicknames are encrypted the same way, in `chats.dat` in that folder. A file that can't be read is
  kept under another name and never overwritten.
- The session log, `log.txt` in the same folder, gets names of steps, kinds, counts and results only. It is at most about
  1 MB, with one older file.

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
| Avalonia.Headless | 12.1.4 | MIT | tests and pictures only |
| Microsoft.Windows.SDK.NET.Ref | 10.0.19041.57 | Microsoft Windows SDK licence | Windows' Bluetooth interface |
| Microsoft.NET.Test.Sdk, xunit, xunit.runner.visualstudio | 18.11.0, 2.9.3, 3.1.5 | MIT, Apache 2.0 | tests only |

All come from nuget.org. The letters are Atkinson Hyperlegible Mono (SIL Open Font License), cut from the Android app's
file; the licence is copied next to the app.
