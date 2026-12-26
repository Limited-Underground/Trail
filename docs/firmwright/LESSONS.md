# Lessons

Every lesson learned on a device, in one place: the prevention another device
needs, found from a real problem. This file is the lessons' only home (owner
decision D-253, 2026-12-03). Until then they were lessons 1 to 26 of the device
playbook (Portfolio `playbooks/DEVICE.md`); L-01 to L-26 are those lessons,
moved here with their wording, strengthening notes and sources unchanged. New
lessons continue from L-27, added as soon as they are found (D-248), with
[the lesson template](templates/lesson.md).

Lessons L-01 to L-12 come from the earlier Heltec V4 work; their evidence is in
[firmware-porting-lessons.md](../firmware-porting-lessons.md), which also lists
the later lessons as a pre-hardware checklist. L-13 onward and the
strengthened notes come from the Problems table of the Heltec V4 device record
(Portfolio `devices/HELTEC-V4.md`). I-numbers are issues in Portfolio
`ISSUES.md`; OT- numbers are the earlier task records named in
firmware-porting-lessons.md; `#nnn` are pull requests in this repository.

Reference a lesson as `lesson: L-07`. A repeated problem strengthens the
existing lesson (a dated *Strengthened* note in its text) rather than adding a
new one.

## Index

| ID | Former playbook lesson | Short title | Problems behind it |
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
| L-14 | 14 | Background connection must be switchable at any time | I-208, I-223 |
| L-15 | 15 | A feature works only when its whole path is built | I-212 |
| L-16 | 16 | One clock per loop pass | I-020, I-212 |
| L-17 | 17 | Signal every GATT table change to bonded phones | I-021, I-084, I-086 |
| L-18 | 18 | Repeat a handshake offer for its whole window | I-057, I-140 |
| L-19 | 19 | A failed attempt must not block or use up storage | I-055, I-058, I-067 |
| L-20 | 20 | Host fakes must refuse like the real part | I-058, I-201 |
| L-21 | 21 | Time storage and long work on the device | I-066, I-068, I-069, I-255 |
| L-22 | 22 | Check radio readings against the raw chip reply | Heltec V4 RSSI 0, 2026-11-13 (no I-number) |
| L-23 | 23 | Show the live radio state, not the saved setting | I-044 |
| L-24 | 24 | A restore needs storage from the same moment as the image | I-165 |
| L-25 | 25 | Decide what survives a restart, and test it | I-045, I-210, I-211, I-213 |
| L-26 | 26 | A test build's own needs go in the bench prep | I-135 |
| L-27 | - | Put every step that needs a phone link right after a fresh board restart | 2026-12-03 bench P5-P11 (D-212) |
| L-28 | - | A bench tool that stops the app also stops its background work; restart it on purpose | 2026-12-03 bench P8-P11, I-223 |
| L-29 | - | On a battery-fitted board a USB replug is not a restart | heltec-v4.3/W-011 |
| L-30 | - | Check that a receiver's RSSI follows distance before using it as a meter | heltec-v4.3/W-011, I-243 |
| L-31 | - | Type a pairing code on a phone one digit at a time, and check it before Connect | 2026-12-09 bench 9-10 |
| L-32 | - | At a phone step, log the phone too, and log every answer the board gives it | 2026-12-09 bench S2, I-257 |
| L-33 | - | Save board storage right before the write, with no restart between | 2026-12-10 D-271 bench |
| L-34 | - | Check an installed image with verify-flash, not by reading it back | 2026-12-10 D-271 bench |
| L-35 | - | Bench every pairing route with each board starting it | 2026-12-10 D-271 bench, I-265 |
| L-36 | - | Read the flash layer under a file system before trusting its power-loss guarantee | wio-tracker-l1-pro/W-004, I-274 |
| L-37 | - | Confirm the capture is live in the session before the first line of device code | wio-tracker-l1-pro/W-005, I-283 |
| L-38 | - | After every USB swap, check each board's log is growing before going on | 2026-12-11 D-271 bench rerun |
| L-39 | - | When driving a phone over adb, hide the keyboard before tapping | 2026-12-11 D-271 bench rerun |
| L-40 | - | Put a board-restart step last in a sitting, or plan an erase after it | 2026-12-11 D-271 bench rerun, I-321 to I-323 |
| L-41 | - | After a board restart, read its first boot warnings and check it transmits before going on | 2026-12-11 D-271 bench rerun, I-321 (desk trace) |
| L-42 | - | Switch a board off and restart it from the PC without closing its log | 2026-12-11 D-271 afternoon rerun |
| L-43 | - | Log free internal and DMA memory in every heartbeat; soak a chat for 15 minutes before a feature bench | I-347 |
| L-44 | - | Save a board's whole app region with `--no-stub`; never assume which image a board holds | 2026-12-17 bench of main 22f89dec |
| L-45 | - | Never write an old storage copy back onto a board that still has its groups | D-366, I-316 |
| L-46 | - | Test storage code once per board, and each flow once without a display | I-547, I-552 |

## L-01: Freeze the board identity first

- device: Heltec V4
- source: OT-168 review
- playbook: lesson 1

Firmware and the Android app must agree on Bluetooth advertising and service identifiers; a mismatch once made a fresh device invisible to Add Device even though each side passed its own tests.

## L-02: Line endings change bytes

- device: Heltec V4
- source: OT-093 to OT-134
- playbook: lesson 2

Windows line-ending conversion changed a firmware artifact's size and hash. Pin `.gitattributes` for binary and hash-checked files before the first commit.

## L-03: Keep log output off the control channel

- device: Heltec V4
- source: OT-138
- playbook: lesson 3

ESP-IDF console logging on the same USB Serial/JTAG endpoint as the control protocol caused startup aborts. Separate them, or use a quiet build.

## L-04: Startup timing must match on both sides

- device: Heltec V4
- source: OT-126, I-137
- playbook: lesson 4

The host gave up after 2 seconds while the firmware waited 3 before its first message. Derive host timeouts from the firmware's real boot timing, and use a ready handshake instead of fixed sleeps. *Strengthened 2026-12-03 (Heltec V4, I-137):* the same kind of mismatch came back between two board timers: a 120 s arm (D-212, Trail PR #326) was passed into the 60 s F5 status session, and the next bench failed with `exchange unavailable phase=2` (fixed by PR #327). Missed because the change was tested against its own limit only. When a time limit changes, list every timer it feeds and test the shortest one.

## L-05: Read serial data as a stream

- device: Heltec V4
- source: OT-128
- playbook: lesson 5

Partial lines across reads were lost; accumulate bytes and handle split messages.

## L-06: A reset closes the serial port

- device: Heltec V4
- source: OT-155
- playbook: lesson 6

After `esp_restart()` Windows may re-enumerate the port; reopen it after a reset instead of reading the old handle. *Strengthened 2026-12-03 (Heltec V4):* the other direction matters too: on a native USB Serial/JTAG board, opening or closing the port restarts the board. On 2026-11-15 log captures that closed the port reset both boards mid-session and dropped the phone links three times, although the 2026-11-11 session had already recorded this. Log tools keep the port open for the whole test (streaming logs) and never open and close it during a step.

## L-07: Size task stacks for the real stack, in every build profile

- device: Heltec V4
- source: OT-224, I-051, I-149
- playbook: lesson 7

The Bluetooth host task overflowed 4096 bytes and rebooted the board. Measure stack high-water marks on the device. *Strengthened 2026-12-03 (Heltec V4, I-051 and I-149):* this lesson was missed twice. The main task's free stack fell to 3,280 B (2026-11-12) and 2,992 B (2026-11-13) and was only noted; it overflowed during pairing on 2026-11-15 (I-051). The fix raised the stack only for Link Test builds (Trail PR #264), so the ordinary groups build kept 8,192 B and overflowed at group Create on 2026-11-30 (I-149, PR #334). Why missed: a low-water mark had no limit that forced action, and the fix and its build guard covered one build profile. Now: (a) every build profile gets a stack floor that the build refuses to go below; (b) the firmware logs the low-water mark per command (`app_stack minimum_free_bytes`); (c) a free-stack figure that keeps falling is logged as a Problems row the same day, before it overflows; (d) a stack fix names every build profile it covers. *Strengthened 2026-12-04 (Heltec V4, I-159):* host-only code that starts running on the board is measured before it does: `-fstack-usage` with the board's own compile commands found `GroupState::record()` building a 3,088-byte temporary (harmless on a PC, a quarter of the remaining main-task margin on the board); it now builds in place, and the new handshake path logs `introduced ... app_stack minimum_free_bytes` after each step.

## L-08: One test of the whole chain

- device: Heltec V4
- source: OT-143
- playbook: lesson 8

Several layers each passed while together they named different firmware image sizes. Have one test that checks the image, its size and hash, and every tool that uses it.

## L-09: Record failures specifically

- device: Heltec V4
- source: OT-073, OT-155, OT-163
- playbook: lesson 9

Several board failures could never be explained because the logs only said "failed". Every failure point needs its own code.

## L-10: Check library error behaviour, not just the documentation

- device: Heltec V4
- source: OT-150
- playbook: lesson 10

A crypto library returned a full-length buffer on error, which a test wrongly assumed was empty.

## L-11: Clear secrets on every exit path

- device: Heltec V4
- source: OT-164
- playbook: lesson 11

A pairing PIN could stay on screen if a display update failed; timeout, reset, close and error paths must all clear it.

## L-12: Unknown Windows serial failures (2026-11-08/09)

- device: Heltec V4
- source: I-004, I-046
- playbook: lesson 12

Unknown Windows serial failures (2026-11-08/09) are still unexplained (ISSUES I-004); start each bench session with a read-only port check. *Strengthened 2026-12-03 (Heltec V4, I-004, I-046):* large flash reads failed again (2026-11-13, 2026-11-25) and board B's USB stopped answering on 2026-11-14, -15, -28 and twice on -30, also after its cable was swapped. Plan for it: back up the app region plus storage instead of a full read, keep a replug step (with its time) in every bench table, and confirm the board by MAC after every replug before writing. Since 2026-12-03 the boards go through a USB dock; record whether the failures stop. *Strengthened 2026-12-08 (Heltec V4.3 board C, heltec-v4.3/W-011):* the first V4.3 backup failed too, but not at random: whole, 4 MiB and 64 KiB reads stopped every time, and in 4 KiB pieces only the pieces at 0x0A7000 and 0x136000 failed ("Packet content transfer stopped"), while 1 KiB reads of them worked. On a native-USB ESP32-S3, read the whole flash in 4 KiB pieces over one connection with a 1 KiB fallback for a failing piece (the script is `D:\LimitedUnderground\Build\trl-v43-boardC\read-chunks.py`), read it twice, compare the two copies and finish with `verify-flash` on the chip. A full backup is then possible again; the app-plus-storage fallback is only for a board where this fails as well.

## L-13: Check the phone's own radio before blaming the device (I-207, 2026-12-03)

- device: Heltec V4
- source: I-207
- playbook: lesson 13

An app that cannot reach its saved device must first check that the phone's Bluetooth is on, say so plainly and offer to turn it on, and reconnect by itself when it comes on; otherwise a working, paired device looks unpaired.

## L-14: Background connection must be switchable at any time (I-208, 2026-12-03)

- device: Heltec V4
- source: I-208
- playbook: lesson 14

If the phone app only keeps the device link while it is on screen, notifications and lock-screen alerts cannot be tested or relied on. Give the app a visible on/off switch that works after an automatic reconnect, and start notification tests by turning it on. *Strengthened 2026-12-03 (Heltec V4, I-223):* the switch was off again after the app had been stopped and opened (fix recheck P8b), because the app does not save it; the setting must survive the app being stopped, updated or the phone restarting, and a test checks that.

## L-15: A feature works only when its whole path is built (I-212, 2026-12-03)

- device: Heltec V4
- source: I-212
- playbook: lesson 15

Location sharing passed its review and host tests in November with only the phone-to-board leg built; sending, receiving and showing the position were missing, and the gap lived only in a review report's bench notes. Before a bench step tests a feature, list every leg (phone, board, radio, other board, other phone) and the PR that built each; a step whose path has an unbuilt leg is marked not testable in the playbook and the status file names the missing leg.

## L-16: One clock per loop pass (I-212 review, 2026-12-03; repeats the 2026-11-11 `clock_rollback` Problems row)

- device: Heltec V4
- source: I-020, I-212
- playbook: lesson 16

The board's main loop reads its time once at the top of a pass, while work done later in the same pass (a Bluetooth command) stamps a later time; comparing the two looks like time went backwards and ends windows or leases. It was missed again because the 2026-11-11 prevention was only in that Problems row, not in this list. Any owner called from the loop must take the later of its own last time and the loop's time, with a host case where the loop's time trails by a few milliseconds.

## L-17: Signal every GATT table change to bonded phones (Heltec V4, I-021, I-084, I-086)

- device: Heltec V4
- source: I-021, I-084, I-086
- playbook: lesson 17

A board that answered Android's Service Changed indication with an error never reconnected after a restart (I-021, PR #241). Later a new descriptor moved every handle by one (D-111, PR #283) and bonded phones wrote to the wrong handle after the update (I-084, PR #287). Add new attributes only at the end of the table, check the handle map in a test, indicate Service Changed to bonded phones after a change, confirm every indication, and test the update with a phone that is already bonded.

## L-18: Repeat a handshake offer for its whole window (Heltec V4, I-057, I-140)

- device: Heltec V4
- source: I-057, I-140
- playbook: lesson 18

Pairing hellos (2026-11-15) and later the F5 START offers (2026-11-30) were sent only twice right after boot, so a board started second never heard the first and no session formed. The second time was missed because the I-057 fix changed only the pairing hello. Every offer that waits for a peer repeats (with jitter) until its window ends; host tests start the peer late in both orders.

## L-19: A failed attempt must not block or use up storage (Heltec V4, I-055, I-058, I-067)

- device: Heltec V4
- source: I-055, I-058, I-067
- playbook: lesson 19

Each failed pairing attempt used one of only 2 storage generations (I-055); the fix then overran the key table (I-058); a half-written journal blocked the next start until storage was erased (I-067, open). Test many failed and interrupted attempts in a row against the real storage layout, and a failed attempt cleans up only its own records.

## L-20: Host fakes must refuse like the real part (Heltec V4, I-058, I-201)

- device: Heltec V4
- source: I-058, I-201
- playbook: lesson 20

I-058's test used a memory fake that had no key table to overrun. I-201's host button port always accepted a new screen, while the board's input owner waits for a settled button release, so every group join was cancelled at COMPARE CODE on the boards. A fake models the real component's refusals, limits and timing, and one host case runs the real storage or input code. *Strengthened 2026-12-08 (Heltec V4.3, heltec-v4.3/W-010):* the V4.3 radio check passed its host tests with a fake SX1262 that took SPI transactions of any length, while the ESP32-S3 SPI master without DMA takes at most 64 bytes per transaction; the first long frame received on board C (163 bytes, bench step c4) faulted the radio. A fake of a bus or peripheral enforces the host side's limits too (transaction length, buffer size, BUSY timing), and the tests send the longest frame the code allows in both directions.

## L-21: Time storage and long work on the device (Heltec V4, I-066, I-068, I-069)

- device: Heltec V4
- source: I-066, I-068, I-069, I-255
- playbook: lesson 21

A pairing save made tens of thousands of repeated storage reads and blocked the main task for 15-26 s; the watchdog fired and both phones dropped. Count storage reads and time each step on the board in the first session; nothing on the main task blocks for seconds.

Strengthened 2026-12-10 (I-255): the direct-chat storage, added after the I-066 fix, had no read cache, and one pairing call ran three steps and a four-save commit (50 NVS writes, 4.5-6 s); the phone's request expired in the board's 5 s command lane and the phone dropped. It was missed because the fix lived in one storage class and the timing check was only a log warning, not a host bound. Now: every new storage owner gets the same read cache, a host test bounds the NVS writes, reads and partition scans of each service call on the real target storage (`native_scope_pairing_bounded`), and a call makes at most one record save (on this board each NVS write costs tens of ms).

## L-22: Check radio readings against the raw chip reply (Heltec V4, RSSI 0, 2026-11-13)

- device: Heltec V4
- source: Heltec V4 RSSI 0, 2026-11-13 (no I-number)
- playbook: lesson 22

RadioLib's RSSI read the wrong byte, and after that was fixed the chip's own status still read 0 until a reviewed driver; the final cause is UNKNOWN. In the first link test, log the raw packet-status bytes beside the decoded RSSI and SNR, and treat a constant value as a fault.

## L-23: Show the live radio state, not the saved setting (Heltec V4, I-044)

- device: Heltec V4
- source: I-044
- playbook: lesson 23

The board screen and the app said transmit was disabled while the boards transmitted. Screen and app read what the radio is doing now (TX, RX, idle) and the transmit gate sits at launch, not at queueing.

## L-24: A restore needs storage from the same moment as the image (Heltec V4, I-165, D-124, #346)

- device: Heltec V4
- source: I-165, D-124
- playbook: lesson 24

Restoring an older full flash image rolls back pair keys, send counters and replay floors together (I-165, no anti-rollback on the bench boards); older firmware refuses storage that newer firmware has marked (D-124, PR #346). Before each session save the app region and the storage partition (twice, compared), restore them together, and record which image a storage copy belongs to.

## L-25: Decide what survives a restart, and test it (Heltec V4, I-045, I-210, I-211, I-213)

- device: Heltec V4
- source: I-045, I-210, I-211, I-213
- playbook: lesson 25

A board restart lost a received text the phone had not collected (I-213), skipped 30 reserved message numbers that the app then reported as lost (I-211), answered without naming its new boot so the app kept asking for the old one (I-210), and served "unknown" status before its GNSS spoke (I-045). For each piece of state, write down whether it survives a restart; replies carry the boot identity; numbers are not reserved in blocks that a restart throws away; host and bench steps restart the board in the middle of each flow.

## L-26: A test build's own needs go in the bench prep (Heltec V4, I-135)

- device: Heltec V4
- source: I-135
- playbook: lesson 26

The F7 test image needed a per-phone record that the prep did not make, and the first phone failed to connect. Every extra record, key or setting a test build needs is a checked line in the prep, with the tool that makes it.

## L-27: Put every step that needs a phone link right after a fresh board restart (Heltec V4, D-212)

- device: Heltec V4
- date: 2026-12-03
- source: bench recheck 2026-12-03 (main `a2f3fb7f`) steps P5-P6; fix recheck 2026-12-03 (main `d4403476`) steps P6-P8b; D-212

The F7 test image takes a phone connection only during a message window of about two minutes after a joint board restart (D-212). In two bench runs in a row the step that turns on background connection came after a "wait for the window to end" step, so the phone could only report "couldn't connect" and the background check was lost (2026-12-03 recheck P5-P6; fix recheck P6, then P8b after a redo ran out of window). The prevention: in the step plan, mark every step that needs a live phone link, and check that each one follows a joint restart within the window, with the time each step takes; a step that changes a phone setting needing the link goes before the "wait" step, not after it.

## L-28: A bench tool that stops the app also stops its background work; restart it on purpose (Heltec V4, I-223)

- device: Heltec V4
- date: 2026-12-03
- source: fix recheck 2026-12-03 (main `d4403476`) steps P8-P11; bench recheck 2026-12-03 (main `a2f3fb7f`) steps P8-P11; I-223

The bench window places the F7 session record in each phone's app storage, and to do that it runs `am force-stop` on the app. That also ends the app's background connection service, and Android does not start a force-stopped app again by itself, so the "phone in the background" steps that followed tested nothing: the phone was never connected (fix recheck P8-P10, first try; the same happened unseen in the earlier recheck's P8-P11, where I-213 was found). The redo then showed that the app does not remember its Background connection setting after it is stopped (I-223). The prevention: any tool step that stops, reinstalls or updates the app is followed by a step that opens it again and puts it in the state the next step needs (setting on, then Home, then screen off), and the step's PC check confirms the state (service running, notification posted) before the person is asked to look.

## L-29: On a battery-fitted board a USB replug is not a restart (Heltec V4.3, heltec-v4.3/W-011)

- device: Heltec V4.3
- date: 2026-12-08
- source: heltec-v4.3/W-011 step b

Board C has a LiPo battery in its case. After the radio-off image was written it showed nothing: neither esptool's reset nor a USB replug restarted it, because the battery kept it powered and the ESP32-S3 latches the GPIO0 strap at reset, so it stayed in the download mode entered with PRG + RST (the strap register read 0x1, GPIO0 low). Holding PRG while plugging in does nothing for the same reason. The prevention: record at stage 1 whether a battery is fitted; on such a board every bench step that restarts the board uses RST (PRG + RST for download mode), and the step's check is a boot line, not the replug itself.

## L-30: Check that a receiver's RSSI follows distance before using it as a meter (Heltec V4.3, heltec-v4.3/W-011)

- device: Heltec V4.3
- date: 2026-12-08
- source: heltec-v4.3/W-011 steps c6 to c7, I-243

The board C power-step test (c8) depended on board A's RSSI of board C. Board A read −30 to −32 dBm at two positions while board C's reading of board A fell by about 10 dB between them; a radio path is the same both ways, so board A's reading was not following the real level and the step test could not have caught an overshoot. The prevention: before a reading guards a transmit-power change, move the receiver (or add attenuation) and check that its RSSI moves the way the path does, in both directions between the two boards; if it does not, use another receiver or an instrument. This adds to L-22 (check readings against the raw chip reply).

## L-31: Type a pairing code on a phone one digit at a time, and check it before Connect (Heltec V4, 2026-12-09 bench)

- device: Heltec V4
- date: 2026-12-09
- source: 2026-12-09 bench steps 9-10 (direct chat by code, F9)

The bench drove the second phone by `adb shell input text` to type the six-digit chat code. On one test phone the numeric code field garbled it: 416810 arrived as 416416, so the boards never found each other. An earlier attempt typed the same way ran over three minutes without the boards meeting, probably for the same reason (not verified). The prevention: a bench tool never types a code with `input text`; it sends each digit as its own key event (`input keyevent KEYCODE_<digit>`), then takes a screenshot of the field and compares it with the code before it taps Connect. The step's check is that screenshot, not the command's exit status.

## L-32: At a phone step, log the phone too, and log every answer the board gives it (Heltec V4, I-257)

- device: Heltec V4
- date: 2026-12-10
- source: 2026-12-09 bench sitting 1 step S2 (F6 quick statuses), I-257

The boards logged one status queued, sent and acknowledged, but the phone said "Your device refused to send it.". The board logged only accepted sends, and no phone log was taken, so the answer the phone actually got (a refusal of a second tap, the trial allowing one status per arm) could only be inferred from code a day later. The prevention: a bench step that judges what a phone shows runs a logcat on that phone for the whole step, and the board logs every answer it sends the phone, refusals included (`phone send answered … disposition=`), not only the successes.

## L-33: Save board storage right before the write, with no restart between (Heltec V4, 2026-12-10 bench)

- device: Heltec V4
- date: 2026-12-10
- source: 2026-12-10 D-271 checkpoint 1 bench, step 1 (save `ot_state`)

Two reads of board A's `ot_state` taken a few seconds apart differed in 8 sectors (11,496 bytes), because esptool restarted the board between them and the firmware writes to `ot_state` at every boot. A backup taken before such a restart is not the board's last state, and two reads across a restart can never be compared to check a backup. The prevention: read `ot_state` with `--after no-reset` as the last step before the flash and erase, keep the board in the bootloader (`--after no-reset` on each write) until the last command, and compare backup reads only when no boot happened between them.

## L-34: Check an installed image with verify-flash, not by reading it back (Heltec V4, 2026-12-10 bench)

- device: Heltec V4
- date: 2026-12-10
- source: 2026-12-10 D-271 checkpoint 1 bench, step 0

Reading board A's 1 MB app region back over USB failed twice with "Packet content transfer stopped" at about 0x3D000, while 1 MB reads of `ot_state` worked. `esptool verify-flash 0x10000 <image>` compares a digest computed on the board and moves almost nothing over USB; it confirmed the installed image at once. The prevention: confirm what a board runs, before and after a write, with `verify-flash` against the expected image file; keep full read-backs for storage backups only.

## L-35: Bench every pairing route with each board starting it (Heltec V4, I-265)

- device: Heltec V4
- date: 2026-12-10
- source: 2026-12-10 D-271 checkpoint 1 bench, Parts B and C; I-265, #406

Chats by code and "Pair two boards" failed on whichever board started the attempt (`failed reason=2 step=2`, the starting board's review step), while the group join passed. Board A started every attempt until a swap test showed the fault followed the starting role, not the board. Host tests had passed because none drove the starting script through the real approvers. The prevention: a bench step that tests a two-board route runs it once with each board starting (swap the phones' roles), and the host tests for a pairing route run both scripts, initiator and responder, through the board's real approvers.

## L-36: Read the flash layer under a file system before trusting its power-loss guarantee (Wio Tracker L1 Pro)

- device: Wio Tracker L1 Pro
- date: 2026-12-10
- source: wio-tracker-l1-pro/W-004, I-274

The nRF52 core offers `InternalFS`, LittleFS on the 7 internal-flash pages at 0xED000, and its Bluetooth library keeps bonds there. LittleFS survives a power cut only if each block erase touches that block alone. The core gives LittleFS 128-byte blocks and maps them onto 4 KB pages through one RAM page cache: every flush erases and rewrites the whole page, so a cut between the erase and the rewrite loses up to 32 blocks of unrelated files and directories. Found by reading `flash_cache.c` before using it (Trail PR #412), not on a board. The prevention: before a port stores keys or an owner record, read the storage code down to the erase and program calls and check that one erase never covers data the layer above did not ask to rewrite; then host-test a power cut at every flash operation against a fake that behaves like the real flash (word programming, bits only cleared, cut words half programmed, cut erases moving bits towards one).

## L-37: Confirm the capture is live in the session before the first line of device code (Wio Tracker L1 Pro)

- device: Wio Tracker L1 Pro
- date: 2026-12-10
- source: wio-tracker-l1-pro/W-005, I-283

The owner approved Firmwright phases 1 to 3 to be ready before the first Wio code (D-252), and they were. But the session that wrote the Wio storage layer (Trail PR #412) was started in the workspace folder, and the hooks live in the Trail repo's `.claude/settings.json`, so they never loaded: no build was captured, no transcript archived, nothing enforced. It was found only when the owner asked, and the records were backfilled from build logs and the transcript. The prevention: a tool being installed does not mean it is running. Before the first line of device code, the session checks that the capture is live: the hook's start message appears, or a harmless build command adds a record to `D:\LimitedUnderground\Build\firmwright\evidence`. If it is not live, stop and start the session in the Trail checkout.

## L-38: After every USB swap, check each board's log is growing before going on (Heltec V4, 2026-12-11 bench)

- device: Heltec V4
- date: 2026-12-11
- source: 2026-12-11 D-271 checkpoint 1 rerun bench

Board A's serial capture was restarted while board A was off USB for an erase swap. It only reconnected 14 minutes later, so board A's log has no lines for the chat setup and the first pairing attempt of Part C. Board B's log and the phones' logs covered the window, but board A's side of a failing pairing was lost. After any swap or restart of the capture, look at the last lines of each board's log and check they are new before the next step.

## L-39: When driving a phone over adb, hide the keyboard before tapping (Android, 2026-12-11 bench)

- device: Samsung S24 and Note20 test phones
- date: 2026-12-11
- source: 2026-12-11 D-271 checkpoint 1 rerun bench

The operator drove both phones over adb (`uiautomator dump`, `input tap`, `input text`). After typing a code, two taps on Connect did nothing: the on-screen keyboard covered the button, and the UI dump still listed the button, with coordinates under the keyboard. Pressing Back (`keyevent 4`) hid the keyboard and the next tap worked. Hide the keyboard after typing, then read the screen again before tapping. Also scroll to a card before deciding it is missing: the dump lists only what is on screen.

## L-40: Put a board-restart step last in a sitting, or plan an erase after it (Heltec V4, I-321 to I-323)

- device: Heltec V4
- date: 2026-12-11
- source: 2026-12-11 D-271 checkpoint 1 rerun bench; I-321, I-322, I-323

Switching board B off and on mid-chat (step A2) left the chat stuck on both boards: the restarted board never reopened it, the other board kept retrying, sends and End chat stopped working, and RST did not help. Only erasing `ot_state` on both boards cleared it, which cost a USB swap per board. Until restarts are known to be safe, put the restart step last in the sitting, or put an erase right after it in the step table, so the later steps start from clean boards.

## L-41: After a board restart, read its first boot warnings and check it transmits before going on (Heltec V4, I-321)

- device: Heltec V4
- date: 2026-12-11
- source: desk trace of the 2026-12-11 D-271 checkpoint 1 rerun bench; I-321, I-323; Trail PR #429

Every boot of a board with a chat saved printed `W (1284) f5_msg: exchange unavailable phase=2` about one second after start, and from then on that board sent nothing (`lora_link counters tx=0/0`) and never opened its chat: the board pair's owner had failed and kept the radio. The line was in the log at the bench but was only read at the desk afterwards. A failed owner can hold the radio without any other sign. After any restart at the bench, read the board's first `W (` lines and check its `tx=` counter grows (or a beacon goes out) before the next step.

## L-42: Switch a board off and restart it from the PC without closing its log (Heltec V4, 2026-12-11)

- device: Heltec V4 (ESP32-S3, USB-Serial-JTAG port)
- date: 2026-12-11
- source: 2026-12-11 D-271 afternoon rerun (pack `bc6179a9`), steps A2, A3 and 17, run with nobody at the bench

The board-off and restart steps used to need someone at the bench (power switch, RST), and every restart lost the first boot lines because the log capture had to let go of the port for esptool and reopen it afterwards (L-38, L-41). On the USB-Serial-JTAG port the log script itself can do both while it keeps the port open: esptool's download-mode sequence (`USBJTAGSerialReset`: DTR and RTS toggled, RTS set again after DTR for Windows) stops the firmware and leaves the chip in the ROM, which prints `waiting for download`, so Bluetooth and the radio are off like a switched-off board; esptool's hard reset (`HardReset`: RTS high for 0.2 s with DTR low) boots the firmware, and the log shows it from `rst:` on. The prevention: for an off/on or restart step, send these sequences from the program that holds the log port instead of switching the board or closing the log; check the ROM's `waiting for download` line for off and the `rst:` line for on. Writing images still goes through esptool with the log stopped, one board at a time, every step checked for the expected MAC.

## L-43: Log free internal and DMA memory in every heartbeat, and soak a chat for 15 minutes before a feature bench (Heltec V4, I-347)

- device: Heltec V4 (ESP32-S3, ESP-IDF 6.0.2)
- date: 2026-12-13
- source: I-347; 2026-12-13 bench of main `f964317c`; OT-0435

On 2026-12-13 both boards on main `f964317c` panicked 22 times (8 on board A, 14 on board B) and board B ended in a boot loop, each boot crashing 3 s after start. Every panic began with the SPI driver failing to get a DMA buffer for a radio transfer: RadioLib takes its SPI buffers from the general heap, internal RAM had run so short that they landed in RTC memory (which DMA cannot use), the driver needed a bounce buffer, could not get one, and ESP-IDF 6.0.2's clean-up then copied from a null pointer (`LoadProhibited`, EXCVADDR 0). Bluetooth also logged `Malloc failed`. The image started with 4,160 B less free internal RAM than `76f954d1` (static RAM grew, mostly the chat radio object, +3,560 B), which had run a full evening without a panic. No log line showed free memory, so the margin shrank unseen, and the bench went straight to the new features without first running a chat for long.

The prevention: every heartbeat logs free internal RAM, free DMA-capable RAM, the largest DMA block and the lowest free internal RAM since boot (counts only). Each image's desk build compares its static RAM with the last good image (`python -m esp_idf_size --diff <good.map> <new.map>`) and explains any growth. A feature bench starts with a 15-minute chat soak (texts both ways on both boards, both phones connected) and stops if the lowest free internal RAM keeps falling or a `Malloc failed` or SPI failure appears. No driver path allocates per transfer: the radio HAL copies through one DMA block made at start.

## L-44: Save a board's whole app region with `--no-stub`, and never assume which image a board holds (Heltec V4, 2026-12-17)

- device: Heltec V4 (ESP32-S3, USB-Serial-JTAG port)
- date: 2026-12-17
- source: 2026-12-17 bench of main `22f89dec`, steps 1 and 2

Before writing a bench image, the flash script checks that the board holds the image the last session left on it, so it can be put back. Neither board did: board A carried a Firmware Loader test release from another session the day before, and board B differed too. Saving the whole 3 MB app region with esptool's default stub then stopped at 0x30000 ("No more data to read") on both boards; reading with `--no-stub` worked (about 200 s each). The prevention: save the board's app region before every write unless its image is verified to match a kept file, read with `--no-stub`, check the saved size and verify it against the board before writing; and at the end of every session that writes a board (bench or Loader), record in the device log which image each board is left on.

## L-45: Never write an old storage copy back onto a board that still has its groups (Heltec V4, 2026-12-22)

- device: Heltec V4 (ESP32-S3, USB-Serial-JTAG port)
- date: 2026-12-22
- source: I-316, decision D-366

QR group pair keys are kept across restarts, together with their send-counter leases in `ot_state`. Writing an older `ot_state` copy back (esptool `write-flash 0xf00000` from a backup) brings back older send counters under the same keys, so the board reuses counters: nonce reuse. Board pairing, direct chats and introduced pairs rekey at every restart, so they are not affected.

The prevention: flash with state kept (app region only) as the bench script does. Restore a saved `ot_state` only after clearing the board's groups on both sides, or erase it instead. A restore marker that makes the board jump its counters forward is planned after V1 (D-366); production mode closes it for released boards (A11).

## L-46: Test storage code once per board, and each flow once without a display (ThinkNode G3, I-547, I-552)

- device: ELECROW ThinkNode G3 (ESP32-S3, 8 MB flash, no display)
- date: 2026-12-26
- source: I-547, I-552; OT-0695, OT-0699

The ThinkNode G3 reuses the Heltec V4 firmware with its own partition table and without a display. Its first start stopped because the factory-reset storage still had the Heltec address of `ot_state`; the host tests had run that storage as a Heltec build only. Once it started, the first group join stopped without an error, because a review page waited for a display the board does not have; the host tests of the join always had one.

The prevention, for a board that differs from the one the code was written for: run the storage code in the host tests once per board, against that board's own partition table. List what the new board lacks (display, button use, GNSS, battery input, a phone) and run each user flow once in the host tests without it, from start to end. Something that waits for a missing part must say so in the log.
