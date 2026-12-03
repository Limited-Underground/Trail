# Lesson register

Stable lesson IDs for Firmwright references (`lesson: L-07`). L-01 to L-26 are
lessons 1 to 26 of the device playbook, Portfolio
`playbooks/DEVICE.md`, section "Lessons from earlier devices", as of
2026-12-03. The full text and evidence of each stays there; this register holds
only the ID, a short title and the problems behind it, so the phase 3 checker
can resolve `L-nn` without the Portfolio. The same lessons, as a pre-hardware
checklist, are in [firmware-porting-lessons.md](../firmware-porting-lessons.md).

Open owner decision: move the lesson text here (Git, reviewed in PRs) and make
the playbook list a link, so the text has one home that the checker can read.
Until then, a new lesson is added to the playbook first, then registered here
with the next number, in the same session (D-248).

| ID | Playbook lesson | Short title | Problems behind it |
|---|---|---|---|
| L-01 | 1 | Freeze the board identity first (advertising and service identifiers agree between firmware and app) | OT-168 review |
| L-02 | 2 | Line endings change bytes: pin `.gitattributes` for binary and hash-checked files | OT-093 to OT-134 |
| L-03 | 3 | Keep log output off the control channel | OT-138 |
| L-04 | 4 | Startup timing must match on both sides; a changed time limit reaches other timers | OT-126, I-137 |
| L-05 | 5 | Read serial data as a stream | OT-128 |
| L-06 | 6 | A reset closes the serial port, and opening the port can reset the board | OT-155 |
| L-07 | 7 | Size task stacks for the real stack, in every build profile | OT-224, I-051, I-149 |
| L-08 | 8 | One test of the whole chain (image, size, hash, every tool that uses it) | OT-143 |
| L-09 | 9 | Record failures specifically: every failure point has its own code | OT-073, OT-155, OT-163 |
| L-10 | 10 | Check library error behaviour, not just the documentation | OT-150 |
| L-11 | 11 | Clear secrets on every exit path | OT-164 |
| L-12 | 12 | Unknown Windows serial failures: plan for USB dropouts | I-004, I-046 |
| L-13 | 13 | Check the phone's own radio before blaming the device | I-207 |
| L-14 | 14 | Background connection must be switchable at any time | I-208 |
| L-15 | 15 | A feature works only when its whole path is built | I-212 |
| L-16 | 16 | One clock per loop pass | I-020, I-212 |
| L-17 | 17 | Signal every GATT table change to bonded phones | I-021, I-084, I-086 |
| L-18 | 18 | Repeat a handshake offer for its whole window | I-057, I-140 |
| L-19 | 19 | A failed attempt must not block or use up storage | I-055, I-058, I-067 |
| L-20 | 20 | Host fakes must refuse like the real part | I-058, I-201 |
| L-21 | 21 | Time storage and long work on the device | I-066, I-068, I-069 |
| L-22 | 22 | Check radio readings against the raw chip reply | Heltec V4 RSSI 0, 2026-11-13 (no I-number) |
| L-23 | 23 | Show the live radio state, not the saved setting | I-044 |
| L-24 | 24 | A restore needs storage from the same moment as the image | I-165 |
| L-25 | 25 | Decide what survives a restart, and test it | I-045, I-210, I-211, I-213 |
| L-26 | 26 | A test build's own needs go in the bench prep | I-135 |

To add a lesson, copy [templates/lesson.md](templates/lesson.md).
