# MeshTrail for Windows

A Windows application that connects this computer to a MeshTrail board over Bluetooth, to talk to other people's
boards. It is at the start: it sets up a device, keeps the connection and shows how the device is doing. Chats, groups
and contacts come next. There is no installer yet, and nothing here has run with a board.

It speaks the same protocol as the [Android app](../android/README.md). One board belongs to one phone or computer.

## What is where

| Folder | What it holds |
|---|---|
| `src/MeshTrail.Core` | The protocol and the board session. No Windows or Bluetooth code, so all of it is tested with a fake board |
| `src/MeshTrail.Platform` | Windows parts: finding and pairing a board, the Bluetooth link, the encrypted list of saved boards |
| `src/MeshTrail.App` | The window: setup, the pages, the shortcuts, and what connects them to the board session |
| `tests/MeshTrail.Core.Tests` | The shared vectors in `tests/fixtures`, and the session against a fake board |
| `tests/MeshTrail.App.Tests` | The real window with a fake board, used with keys and buttons. No window opens on the screen |
| `tests/MeshTrail.App.Pictures` | Draws the pages to PNG files: `MeshTrail.App.Pictures <folder>` |

## The connection

The order is the Android app's: read Protocol Info, claim, read it again, first status, version check, clock. After that
one request at a time. A lost link is made again after 1, 2 and 4 seconds, then every 15 seconds. A board that belongs to
someone else, or a lost pairing, is not tried again.

The version check names only what this app can do now: names (bit 7) and radio region (bit 8). Messages, chats, groups and
location add their bits together with their code ([compatibility](../docs/protocol/COMPATIBILITY.md)).

## The window

Every action has a button. The bottom line lists the shortcuts of the open page, and `?` or F1 shows them. Single letters
and numbers do nothing while someone types in a box.

- Setup goes on where it stopped: the device itself says whether its name or radio region is still missing.
- The app saves one name for the device and for other people. A new device stays not discoverable by people nearby; a
  choice made earlier on the device is kept.
- The Device page reads the device every 3 seconds while it is open, else every 30, as the Android app does. The bars are
  the last 20 minutes; they start empty and are not saved.
- One window per person. A second start brings the first window forward.
- Forgetting a device removes it and the pairing from this computer. The device keeps its owner until it is reset.

## Secrets

- Windows makes and keeps the pairing keys. The app never sees them.
- The six digits of a pairing go straight to Windows and are not kept.
- The list of saved boards is encrypted by Windows for the signed-in user (DPAPI), in
  `%LOCALAPPDATA%\Limited Underground\MeshTrail`.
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
| System.Security.Cryptography.ProtectedData | 10.0.14 | MIT | the encrypted list of saved boards |
| Avalonia, Avalonia.Desktop, Avalonia.Themes.Fluent | 12.1.4 | MIT | the window |
| Avalonia.Headless | 12.1.4 | MIT | tests and pictures only |
| Microsoft.Windows.SDK.NET.Ref | 10.0.19041.57 | Microsoft Windows SDK licence | Windows' Bluetooth interface |
| Microsoft.NET.Test.Sdk, xunit, xunit.runner.visualstudio | 18.11.0, 2.9.3, 3.1.5 | MIT, Apache 2.0 | tests only |

All come from nuget.org. The letters are Atkinson Hyperlegible Mono (SIL Open Font License), cut from the Android app's
file; the licence is copied next to the app.
