# Walk Logger (test tool)

A small Android app for MeshTrail range tests (D-401), first used for a walk that only measures distances and heights (D-403). It records where a walk went, how high, and when a MeshTrail text went out. It is for test use only. It is not part of the MeshTrail App, and there is no release build of it.

## What it records

- About every second: time, position, accuracy, GPS height and its accuracy, speed, and air pressure when the phone has a barometer.
- A steadier height, worked out from GPS height and air pressure. The raw values are kept beside it.
- A row at once when MeshTrail's debug build says a text was sent, accepted by the board, delivered or received: direct or group, a running number and the time. Never the text, names, IDs or keys.
- Marks: one tap on a place name, then stand still while the app counts 30 s down. A wrong tap is corrected by tapping the right name within those 30 s.
- Which way the walker went (Home, Back, Valley, Front). For radio tests, behind "Radio test buttons": trees (open, some, dense), at a stop or not, and marks with a typed note.

`alt_m` (raw GPS) and `elev_m` (steadier) are metres above the WGS84 ellipsoid, not above sea level; the two can differ by tens of metres. `msl_m` is above sea level, worked out on the phone by Android 14 and later, and empty before that. Heights in the GPX are `elev_m`.

Recording goes on with the screen off, with MeshTrail in front and after the app is swiped away. Rows reach the system at once and the storage about every 10 s. If the app was ended, Android or opening the app resumes the same file.

## Files

`walk-<date>-<time>.csv` during the walk, and a `.gpx` beside it after Stop. The columns are the first line of the file, `WalkLog.HEADER`.

They are in the app's private storage, are not backed up, and the app has no internet permission. Copy them over USB:

```powershell
adb shell run-as io.github.nbjelanovic.walklogger ls no_backup/walks
```

A track can show where someone lives. Keep it out of repositories, issues and posts.

## Text events

| | |
| --- | --- |
| Action | `io.github.nbjelanovic.walklogger.TEXT_EVENT` |
| Permission | `io.github.nbjelanovic.walklogger.permission.TEXT_EVENT`, signature. Both apps declare it, so install order does not matter |
| `v` Int | 1 |
| `event` String | `sent`, `accepted`, `delivered` or `received` |
| `chat` String | `direct` or `group` |
| `n` Int | Running number from 1; the same for sent, accepted and delivered of one text |
| `utc_ms` Long | The phone's clock when it happened |

Both apps must be signed with the same key. The app listens only while it records, and ignores anything else. Without events it still records the walk.

## Battery

Estimate, not measured: 3 to 6 % of a phone battery for a one-hour walk with the screen off, mostly GPS. MeshTrail and screen time come on top. For the walk, set the app's battery use to Unrestricted in Android settings, so that a phone maker's battery saver does not end it.

## Build and test

```powershell
.\android\gradlew.bat -p tools/walk-logger :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

`ANDROID_HOME` or `tools/walk-logger/local.properties` must name the Android SDK. Set `OT_ANDROID_BUILD_ROOT` to build outside the repository.
