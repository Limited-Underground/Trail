# MeshTrail Progress Log

MeshTrail was called OpenTrail during early development. Older entries keep the names used at the time.

## 2026-12-11

### OT-0427 Chat start and pairing screens from the checkpoint 1 rerun (Portfolio I-325 to I-328)

Part of #95. From the 2026-12-11 D-271 checkpoint 1 rerun (bench app from `4d057c77`). Desk work only;
no phone or board was touched. Builds on OT-0426.

- I-325: a second chat with a device this device already chats with said "The other device changed.
  Start again with a new code." The device answers "stale" when it keeps the live chat it has with that
  device (`DirectConversationOwner::accept` never replaces one). The app knows the device it reviewed and
  its own chats, so no new device status is needed: the review already says "You already have a chat with
  this device.", the end says the same with Open chat, and other "stale" answers keep their meaning.
- I-326: after Accept both phones stopped on "Chat started / Done" with Go to Messages. The started chat
  now opens by itself as soon as the device lists it; while its secure connection is still being set up,
  the chat screen says so and typing opens when it is ready.
- I-327: on Device, Pair two devices, the card sat below the visible area (the starter's Cancel was there,
  out of view), and the Approve card could stay away until a tab switch. Cause of the second: the screen
  asks to watch for approvals the moment its request goes out, and the runtime turned that ask away while
  the request was pending, so the approval slot was never read until the screen was opened again. Watching
  is now this phone's own setting, taken at once by the runtime and the session, and asked again when the
  device answers. The attempt's card scrolls into view when the attempt starts and again when Approve
  appears, which is also announced (live region) and felt (a haptic tick).
- I-328: a chat's "still sending" notice showed on a new Start a chat screen after the devices were
  erased. A notice about a message now belongs to its chat: Start a chat and Blocked devices show only
  notices about the invitation or the device, and the notice goes when its chat goes.
- Tests: `V1DirectConversationsTest` (a second chat with the same device at Accept and at Finish; other
  "stale" answers unchanged), `BleDirectSessionTest` (a message notice stays in its chat and goes with
  it; watching for approvals while a request is out), `BleCompanionRuntimeTest` (watching taken while the
  pairing request is still out, then the approval slot is read), `V1DirectStartScreenTest` (Compose: the
  started chat opens itself once listed; the second-chat text and Open chat; the review says so before
  Accept; no message notice on a new attempt) and `V1BoardPairingInViewTest` (Compose: Cancel and then
  Approve come into view on a long screen).
- Bench checks left: a second chat by code between A and B (both phones say "You already have a chat with
  this device."); after Accept both phones open the chat; Pair two devices shows Cancel and the Approve
  card in view without a tab switch; after erasing the boards, Start a chat shows no old notice.

### OT-0426 Send pause and quick statuses with a busy device (Portfolio I-320, I-322)

Part of #95. From the 2026-12-11 D-271 checkpoint 1 rerun (bench app from `4d057c77`). Desk work only;
no phone or board was touched.

- I-320 cause: the bench device (firmware I-322) never ended a text the other device didn't answer, so it
  kept that text "queued" and answered every later send "busy". The app counted toward the D-276 pause only
  texts the device reported failed or unconfirmed, and a text refused as busy never counted (it never went
  on air). At most one text could count, and the pause needs two.
- Now a sent text also counts when the other device leaves it a minute without an answer
  (`DIRECT_NO_ANSWER_MILLIS`): the device took it and still calls it queued a minute later (its own tries end
  within 30 s), or the device has refused it as busy for a whole minute (it is still waiting for the other
  device's ACK to an earlier frame of the same chat). Any acknowledgement still lifts the pause and starts
  that minute again for texts still waiting.
- A busy refusal no longer counts as a copy: the D-264 resend wait stays at one minute after a long busy
  spell (it used to double with every five-second retry, up to 30 minutes), and any busy copy goes again
  after 5 s.
- I-322 app part: quick statuses are never held back. Their chips stay on while the person's earlier
  request is out; a status tapped then waits its turn (it used to be turned away with "Try again in a
  moment") and goes before anything else; while the device holds a quick status back, other texts wait, so
  Need assistance is the first thing the device takes once it is free. A status that never left the phone
  when the link closed goes with the next resend and says nothing about the other device.
- Tests: `V1SendPauseTest` replays the bench (first text unconfirmed, second refused busy, busy in between:
  no pause at 55 s, paused at 60 s), a device that keeps the first text queued, short busy spells that never
  count, and the held quick status going first; `BleDirectSessionTest` runs the session with the other
  device off (Need assistance tapped while a send is out is kept, the pause comes, and the device takes Need
  assistance first when it frees up); `V1DirectChatScreensTest` (Compose) shows the quick-status chips on
  while an earlier request is out.
- Bench check left: with board B off, send two texts on the Note20; within about a minute the pause shows,
  and Need assistance still sends. The board side (giving up an unreachable text) is the firmware part of
  I-322.

## 2026-12-10

### OT-0422 Chat renewal takes one flash step per main-loop pass (Portfolio I-288)

Part of #100. Owner decision D-282 (verified 2026-12-10 audit A-4, the I-255 class). No board or phone
was touched.

- Renewing a direct chat's keys (`ensure_text` then `activate`) ran in one main-loop call: retire the
  old packet claim, save the catalog, then `claim_packets` with a save, an erase and commit for each
  leftover lane key (up to 16) and another save. #408 split only the pairing commit.
- `PairingNvsStorage::claim_packets_step` takes the same claim with at most one durable write per call
  (save as preparing; erase one leftover lane key per call; save as ready), then answers done from a
  call that writes nothing. `claim_packets` is the loop over it, in the same order, with the storage
  lock held throughout.
- `DirectConversationOwner::activate` is resumable. The board sets it paced: one durable step per call
  (retire the old generation, save the catalog, each claim step), busy until done. The chat keeps the
  radio meanwhile and starts its text on the pass after. Unpaced (tests, other callers) it is one call.
- Stop between steps: the RAM progress goes at a restart, when another claim starts or when the owner
  retires. A half-made claim stays preparing, gives no lanes and is never continued after a restart
  (the generation check refuses it); the owner's next activation (a newer session) retires it, then
  claims a newer generation whose steps erase whatever lane keys are left. Anything that changes under
  an activation (record, binding, session) starts it again from the durable state.
- Bench log: `chat renewal step=N took=M ms` per pass (main loop) and `chat lanes claim step= took=`
  per storage step, so the next bench can measure each stall.
- Tests: `f5_pairing_nvs_tests` 45 groups (new: one write per call, the same end state as the one-call
  claim, restart or another owner's claim after every step and then recovery with blank lanes);
  `direct_conversation_owner_tests` 16 groups (new: one durable step per call, no grant until done, a
  restart or a newer session after each of the 5 renewal steps, another chat activating in between);
  `direct_protected_text_tests`: board A paced over the real storage, first activation 4 passes, a
  renewal 13 passes (retire, catalog, preparing, 8 lane erases, ready, text start), at most 12 writes
  in one pass (the text session's start, now on a pass of its own). Bench target admission tests 30
  groups. Link Test image built twice (see the PR).
- Coordinator review: the composed test now counts step passes and the final pass apart: every step
  pass makes at most 1 flash write or erase. New `radio_renewal_cut_at_each_pass` stops board A's
  renewal after each of its passes (1 to 12), then restarts board A (radio, owner and both storages
  rebuilt from the same flash) or lets the chat leave the radio, as two cases of the suite (`cut-restart`,
  `cut-leave`, each under the 60 s case limit): 24 renewals, each back on a strictly
  newer F5 session and a newer generation, texts delivered both ways. A dropped activation cannot rest
  for good on its old session: opening a chat makes a fresh F5 session object whose leases are RAM,
  so it is ready only after a new exchange, and each exchange first reserves a higher allocation
  durably. What is left: the final pass still makes the text start's 12 writes (Portfolio I-319).
### OT-0423 Android unit tests and Debug lint run in CI (Portfolio I-290)

Part of #77. Owner decision D-282 (verified 2026-12-10 audit A-17).

- The required Android CI job compiled only the V1-Test variant (`:app:compileV1TestKotlin`); no
  workflow or `Test-Host.ps1` ran the app's unit tests, so the 1,100+ tests ran only on developers' PCs.
- New job `android-unit` ("Android unit tests and lint", ubuntu-24.04, Java 17) runs
  `:protocol:test :app:testDebugUnitTest :app:lintDebug` with the same SHA-pinned
  `gradle/actions/setup-gradle` v6.4.1 basic download cache as the V1-Test job (I-224, #382) and
  `--no-build-cache`, so tests and lint always run. It runs beside the V1-Test job, and the required
  "Windows host matrix" gate now needs it.
- Local check of the same Gradle command on `origin/main` `ee649c65` (Windows, Java 17, warm download
  cache, cold project cache, the PC also running two firmware builds): 1,318 unit tests, 0 failures,
  Debug lint clean, 28 min 7 s. The CI time is on the PR's first run.

### OT-0421 People nearby: a discovery frame waiting in the radio goes only while still wanted (Portfolio I-287)

Part of #100. Owner decision D-282 (verified 2026-12-10 audit A-2, low A-9). No board or phone was touched.

- #417/#419 emptied only the discovery outbox when Discoverable turned off. A frame already handed to
  the radio and waiting out a CAD back-off still went out: `lora_transmit_permitted` passed discovery
  frames with no discovery or phone check.
- `BoardDiscovery` now remembers the frame it last handed to the radio. Whatever drops outbox frames
  (Discoverable off, the phone gone, a new or stopped search for a probe, a reset) withdraws that frame
  too. The radio's transmit check asks `direct_discovery_launch_allowed` for a queued discovery frame:
  the profile is read again if it changed, the phone is checked, then the owner answers.
- A-9: accepting a request is refused while an earlier accepted start, already moved to the board's
  list, still waits for the phone's begin (one accepted pairing at a time, as the request owner meant).
- Tests: `heltec_v4_pairing_launch_tests` (real driver, the callback copied from `app_main.cpp`) with a
  reply waiting in a CAD back-off, hidden during the back-off or during the CAD scan: not sent; the
  old callback sent it in both cases. `discovery_board_tests` 16 groups (new: a frame in the radio goes
  only while wanted, through the phone gate too; a second accept waits for the first start).
  Bench target admission tests 30 groups. Link Test image built twice (see the PR).

### OT-0420 People nearby, part 5: Add a person and the phone's contact memory (D-271 checkpoint 2)

Part of #100 and #99. App only; no board or phone was touched.

- **Add a person** (Messages): the device searches only while the screen is open (OTDC search; stop when
  it closes) and the phone reads the people it heard. Each row shows the claimed name and a mark from the
  phone's contact memory: **Verified**, **Known** (the reply token matches a remembered key, all 80 bits),
  **Not the device you know as {name}** (the name compares the same as a contact's, the key differs), or
  "Two devices use this name" for unknown entries that compare the same. Tapping a person opens "Ask
  {name} to chat?" with the location choice; a lookalike needs "Ask anyway". Then "Waiting for an answer",
  "No answer" (never "Declined", SR-6) or "accepted" (the chat start itself is slice 5, S5). Search again,
  the device's search limit, refusals and a reconnect (the device forgot the request) are said plainly.
  Other ways: Start a chat by code. Footer: "People nearby can find you as {name}" from the device's
  public profile. Settings: the switch is now "Discoverable" ("Let people nearby find this device by its
  name.").
- **Contact memory** (`V1ContactMemory`): every board this phone has a Ready chat with (key, name,
  first seen, Verified, how added), kept on the phone in `noBackupFilesDir` after the chat ends; at most
  200, the oldest gives way. Names come with slice 5 (S5, people nearby) and slice 6 (S6, QR).
- **Protocol module**: `MeshTrailReplyToken` (shared vectors `discovery_v1.tsv`), `MeshTrailPublicName`
  (the board's name rules, shared `name` vectors), `MeshTrailNameSkeleton` (NFKC, case folding and the
  UTS #39 skeleton from Unicode 18.0.0 `confusables.txt`, downloaded from unicode.org per D-235, reduced
  by `tools/generate_meshtrail_confusables.py`; compared both folded and unfolded so "PauI" and "ALI"
  are caught) and `MeshTrailPeopleNearby` (the marks).
- Review fixes (coordinator, #421): names are compared without invisible characters and with spaces
  collapsed and trimmed (NBSP, U+3000, double spaces, zero-width, bidi); a known device that uses
  another contact's name gets the lookalike warning, and one under a new name of its own shows "Known ·
  you know this device as …"; the phone checks heard names again with the board's rules. Contact
  memory: a bad line is skipped on its own, the file is kept aside before it is written over, a file
  that cannot be read whole (another version) is never written over; the oldest unverified contact
  gives way, a Verified one never; a stored name is never replaced except by the person's own edit.
  The Ask buttons and the Messages chat buttons wrap (screen-size matrix, 320 dp at 200 %). Second
  review: a known device using its own name is never warned about, even with two contacts of that name;
  each different damaged file gets its own kept copy (up to four, never written over); the size is
  checked before reading, names are capped at the device's 96 bytes, and nothing over 64 KiB is written. Contacts from chats by code have no
  name, so the lookalike warning starts with slices 5 and 6 (S5, S6; Portfolio I-284).
- Tests: `MeshTrailPeopleTest` (7), `V1PeopleNearbyTest` (9, through `BleDirectSession`),
  `V1AddPersonUiTest` (3), `V1ScreenSizeMatrixTest` (Add a person, 7 sizes).

### OT-0419 People nearby, part 4: on the board's radio, and the pairing keeps to the picked key (D-271 checkpoint 2)

Part of #100. Closes Portfolio I-280. No board or phone was touched.

- Link Test boards now carry people nearby: the board's owner is made once its identity key can be
  read, reads the public profile (name, visible) at start and after each profile write, takes 'O' 'D'
  frames before every other radio owner, and sends one discovery frame at a time into an empty queue,
  never during a pairing, a QR join or a board pair and never ahead of another owner's waiting frame
  or work. OTDC 19-25 reach it.
- Every way in goes through `PhoneBoundDiscovery`, which checks the phone first (and once per main-loop
  tick): when the phone disconnects, or another owner, owner generation, connection or session takes
  its place, the owner forgets what that phone saw or set up (`phone_gone`), so a new phone never reads
  or uses it, even inside one tick; waiting requests go too for now (Portfolio I-282).
- OTDC begin roles 3 and 4 (start, join) are a begin for a people-nearby start. The board refuses one
  unless that start is waiting and claimed; it never falls back to a plain code pairing. A plain begin
  (roles 1, 2) never claims a start. Vectors `begin-people-start`, `begin-people-join`, `begin-role-5`;
  the Android and simulator codecs read them.
- The direct pairing keeps to the start's key commitment (`DiscoveryPairingGuard`): a candidate with
  any other key is dropped at the first frame and the attempt goes on; a reviewed peer with another key
  is never shown to the phone, never committed, and ends the attempt; the request is settled
  (`confirm_paired`) once, only when both boards committed with the picked key, never after the
  attempt ended.
- Tests: `test_people_nearby_starts_keep_to_the_picked_key` (pairing adapter, real sessions, through
  the guard): the right key pairs and settles once; five other keys (not one flipped bit) drop the real
  candidates; a forger's copy carrying the picked key (I-281) passes the first frame but its possession
  proof fails, so nothing pairs or settles. `the_gate_checks_the_phone_on_every_use` (board discovery):
  reconnect, new owner, disconnect and a changed connection inside one tick, and a start claimed before
  the change. `a_people_nearby_begin_needs_its_start` (direct owner).
- Not yet (Portfolio I-281): the copied candidate still holds the attempt until its proof fails (design
  3.3 asks to hold the lock until the proof verifies); a nuisance, never access.
### OT-0418 Wio capture backfilled for the storage session (I-283)

Issue #344. PR #418. Firmwright journal wio-tracker-l1-pro/W-005. Records only.

- The Firmwright phase 2 hooks did not run in the session that wrote the Wio storage layer (PR #412):
  it was started in the workspace folder, and the hooks load only in a session opened in the Trail checkout.
- Backfilled 24 evidence records (8 builds, 10 logged test runs, 6 summaries of unlogged runs) into the
  Firmwright evidence store, marked backfilled, and archived the session transcript.
- Started `devices/wio-tracker-l1-pro/PROBLEMS.md` (I-273, I-274, I-275, I-283); pre-mortem R-22; lesson
  L-37 (confirm the capture is live before device code). How to prevent a repeat is the owner's decision.

### OT-0417 People nearby, part 3: phone commands and the board's discovery owner (D-271 checkpoint 2)

Part of #100. Design steps B5 and B6 meet here (DESIGN.md 4.1-4.3). Host only: the board's main loop is
wired in the next slice, so the board image does not change yet. No board or phone was touched.

- OTDC 19-25 for people nearby: `search` (start or stop), `heard` (index: name, flags and the reply's
  probe ID, salt and token, so the phone can recognise contacts), `ask` (the commitment from the card
  tapped), `outgoing` (waiting, answered, no answer), `requests` (index: id, remaining time, claimed
  name), `answer` (accept, not now, mute) and `start` (role, code, remaining time, claimed name).
  Board codec, Android codec and Windows simulator codec, with 73 new shared vectors (generated with
  Python; the unknown-operation vector moved to 26).
- `discovery_board` (companion): the board's people-nearby owner joins the responder, prober and request
  owner to the radio and the phone. Discoverable is the stored public profile's visible flag with a
  valid name (on by default, no new storage). A search probes 2 s apart within the prober's limits;
  replies go out in their slot (40 ms); a waiting request is repeated every 3 s (30 s apart once an
  answer arrived); a stored answer goes out again at most once a second, so replaying a request cannot
  make the board transmit more. A start is claimed once by the phone's begin with its role and code.
- `ConfigurationDirectOwner` routes OTDC 19-25 to a `DirectDiscoveryPort` (unavailable without one).
- Review fixes: turning Discoverable off drops every queued frame, the waiting and outgoing requests
  and every start; `phone_gone()` (called by the board when its phone disconnects or the owner
  changes, next slice) stops the search and forgets the list, requests and starts; a new or stopped
  search drops its queued probes; a full outbox lets its oldest frame go.
- `discovery_board_tests` (12 groups): two and four simulated boards on one channel driven by OTDC
  commands through the codec: ask, accept, start, claim and confirm; hidden and nameless boards; the
  probe limit; not now and mute reaching the asker only as no answer; foreign, malformed and future
  frames; the clock stepping back; replayed requests; three people listed.
### OT-0412 Wio Tracker L1 Pro internal-flash storage layer

Issue #344 step 2, storage part (build only, D-234; not V1, D-123). PR #412. Firmwright journal
wio-tracker-l1-pro/W-004.

- The nRF52840 has no ESP-IDF NVS. The target gets its own page journal in the 7 internal-flash pages
  0xED000-0xF4000 (outside the linked image, below Seeed's bootloader), served through the shared
  `persistence::PersistentKvBackend` the Heltec serves from NVS, with the same names and 15-character limits.
- Not the core's `InternalFS`: it emulates 128-byte LittleFS blocks on 4 KB pages through one RAM page
  cache, so each flush erases and rewrites a whole page and a power cut can lose unrelated files. The core's
  Bluetooth library formats that region from `InternalFS.begin()`, so the Bluetooth step drives the
  SoftDevice directly.
- Journal: one sealed page in use; entries with CRC-32 and a commit word; compaction copies the live entries
  to the next page of the ring, seals it, then erases the old page; every word programmed once between
  erases; a region holding other data is never formatted automatically. Limits: values up to 512 B, 2,048 B
  of live entries. The NVMC port refuses while the SoftDevice runs. The image only probes storage read-only
  and never writes flash.
- Secrets: the journal buffer, the staged key and value and the temporaries are wiped from RAM on every
  exit; in the key, secret, owner and pairing namespaces a replaced or erased value is scrubbed from flash
  (the commit compacts at once); other values stay until compaction, as with NVS.
- Host: `wio_l1_storage_tests.cpp` against a fake that behaves like the NVMC: a power cut at every flash
  operation of a plain write (21), a compacting write (111), a compaction wrapping from page 6 to 0 (111),
  an erase (5), a compacting erase (95), a scrubbed write (60) and a scrubbed erase (23), each followed by a
  cut at every operation of the repair at the next start; cuts across the first format and its leftover;
  scrub, RAM-wipe and foreign-guard tests; 4,000 random steps with 93 cuts; 20,000 writes cost 76 to 77
  erases per page.
  `wio_tracker_l1_target_tests.py` extended (no core file system, read-only image, region, SoftDevice gate).
- Build: 57,320 B flash, 10,428 B static RAM (step 1: 48,828 B and 7,604 B); two builds from empty
  folders gave identical ELF `6411cff7…83f3` and HEX `fb4bb998…1c1e`; only the 7 newlib stub warnings.
- Independent review found two defects, fixed with tests that fail on the first commit: a power cut during
  the first format left a header that read as foreign data (region closed until an explicit erase), and a
  failed flash read during a lookup was taken as a missing key. The coordinator's review added the RAM
  wipes, the scrub, a tighter foreign-data guard (only page 0 at generation 1 can be an unfinished page of
  ours) and the wider cut sweeps.
- Limits: host and build evidence only; nothing flashed. Bluetooth (SoftDevice S140) is the next PR of
  step 2.

### OT-0407 App: Group tab shows the joined group; Cancel while pairing two devices (I-264, I-267)

Part of #99 and #100. Portfolio I-264 and I-267, found at the 2026-12-10 D-271 checkpoint 1 bench
(app `aa5dc85d`). No phone or board was touched.

- I-264: after a QR join the Group tab showed "Joined. Your device is now in the group." under "You're
  not in a group yet" until Refresh groups was tapped. The tab read the groups once when the join
  reached Joined, giving up after five tries in about 5 s while another request held the device's
  lane, and stopping after one read even if that read came back before the device listed the group.
  Now a finished join reads the groups again until the joined group shows (at most 30 tries, 3 s apart
  after each read), and while it reads the tab says "Reading the new group from your device." instead
  of "not in a group yet".
- I-267: the Pair two devices waiting screen ("Keep the devices close …") now has Cancel on both
  phones. The device has no command to stop a board pairing attempt before it finds the other device,
  and it never pairs without this phone's approval; the only phone-to-device cancel is Reject of its
  approval request (the approval card's Cancel, D-271), which ends the device's review at once. Cancel
  is kept by the runtime in the process-wide chat store, named by the pairing request (exchange id,
  session) and its window, so leaving the screen or a new Activity never forgets it. The chat poll
  then reads the device's approval requests with no screen open, never shows that attempt's request
  as an Approve card, and answers it with Reject, again after each read that still shows it, until the
  device takes it or the window ends; a new pairing request clears the cancel. The screen says
  "Pairing cancelled on this phone. This phone won't approve the other device, so the devices can't
  pair." Only that attempt's own end, after the device took the Reject, is shown as "Pairing was
  cancelled."; any other result keeps its reason. The approval card's Cancel uses the same path. If
  the devices never find each other the device keeps its attempt until the window ends, so Start
  pairing answers busy until then (new I-272). Coordinator review changes: cancel moved from the
  screen into the runtime, retries until the deadline, wording, relabel limited to the cancelled
  attempt.
- Run: `:protocol:test` 166 tests, `:app:testDebugUnitTest` 1,110 tests, 0 failures (after the review changes); `:app:lintDebug` only `OldTargetApi` on `targetSdk = 35`, which appeared once Android platform 36 was installed in the shared SDK on 2026-12-10 (not from this change; I-147); `:app:assembleDebug` built; repository documentation checks pass. The new I-264 UI test fails with the old refresh logic (it shows "not in a group yet"
  under "Joined"). Not checked on a phone: next checkpoint 1 bench (QR join; Pair two devices, Cancel
  on each side).

### OT-0405 App look: Dark or Light, chosen on first open and in Settings (D-274)

Part of #100. Owner decision D-274 (two looks, Dark the default), spec
`D:\LimitedUnderground\Build\trail-app-design\CHOSEN.md`; D-271 checkpoint 2 slice 2, the theme layer
the checkpoint 2 screens are built on. No phone was touched.

- `MeshTrailLook.kt`: `TrailTheme(look)` sets the colour scheme, type and shapes of the chosen look,
  and `LocalMeshTrailLook` carries the rest (outline width, device strip and logo colours, the mono
  face for codes and IDs). Dark keeps the app's colours, type and shapes exactly as before; Light
  uses the CHOSEN.md colour table, Atkinson Hyperlegible (bundled, SIL OFL) and squarer shapes.
- First open of a new install: "Choose how MeshTrail looks" before anything else, Dark selected, two
  previews each drawn in its own look, Continue; closing the app before Continue keeps Dark and asks
  again. An app updated over an older install (or one that ran before) is not asked and keeps Dark;
  a tapped conversation notification is never hidden behind the chooser; a failed save still applies
  the look for the session and asks again next launch.
  Settings › This app › Look: Dark or Light radio rows with a small preview, applied at once.
  Stored phone-local (`v1-app-settings`: `look`, `look-chosen`); never sent to the device. Status and
  navigation bar icons follow the look, also on the Need assistance alert screen.
- Strings in all ten language files (first-pass drafts, like the rest of each file's status).
- Fonts downloaded under D-235 from the official `google/fonts` repository (pinned commits, Git blob
  IDs checked); recorded in `android/docs/IP_THIRD_PARTY.md` and the Portfolio log.
- Tests: `MeshTrailLookTest` (every text pair of both looks at 4.5:1 or better; Light body text about
  16:1; stored values; Dark unchanged), `MeshTrailLookUiTest` (a new install asked with Dark
  selected; Light chosen and saved; Continue keeps Dark; an upgraded install not asked; asked again
  after closing; the choice survives recreation and restart; a failed save; a tapped conversation
  first; switching keeps typed text and scroll place and applies at once; the Need assistance alert
  follows the look). Not yet: the screen-by-screen components of CHOSEN.md (device strip, chat bubbles, edges),
  built with the checkpoint 2 screens; Light screenshots.

### OT-0406 People nearby, part 2: chat requests and answers between boards (D-271 checkpoint 2)

Part of #100. Design step B5, first part (DESIGN.md 4.3, 3.3, 8.6); stacked on OT-0404. Host only; the
radio wiring and the phone commands come next. No board or phone was touched.

- `discovery_requests` (companion, RAM only): the asker's board makes its own one-time token for the
  request (same probe ID, fresh salt) and a nonce and names the picked token; the target board holds a
  request only while discoverable and only for a token it sent in the last 5 minutes, at most 3
  waiting (a new one replaces the oldest), at most 6 new ones per 10 minutes whatever the sender.
  Accept sends an answer; Not now sends nothing (the asker sees "No answer" after 5 minutes); Mute
  hides the same request for an hour in RAM, never the durable block list; repeats get the same
  answer again.
- Once answered, both boards get one pairing start: the same code 1 + (H(both tokens, both nonces)
  mod 999999), asker as initiator, a 2-minute machine window, and the other side's token, probe ID
  and salt for the candidate filter: `candidate_matches` accepts only the key behind the picked or
  accepted token.
- Consent is the phone's own protected command (Ask, Accept), as for the code route of checkpoint 1;
  the request owner holds the exact binding they name, so no approval slot is opened for it.
- Review fixes: an answer only opens a pairing start (up to 4 distinct answers, oldest first) and the
  request stays open until the pairing from one of them reaches the picked key (`confirm_paired`), so
  a forged answer costs one failed attempt, never the real exchange; a new Ask or a cancel drops
  starts not yet taken, and Accept waits while an accepted start is not taken; answered and dismissed
  requests are remembered to their own deadline, so copies get the stored answer or stay quiet
  without a new prompt or credit; time 0 uses the latest time seen.
- Recheck fix: each role has its own starts (the asker's 4 never block an Accept), and when the
  asker's 4 are full a new answer replaces the oldest not taken, so forged answers cannot keep the
  real one out; `confirm_paired` trusts its caller to have checked the key (slice 3b, I-280).
- `discovery_requests_tests` (15 groups, real encoded frames between real owners): ask, accept and both
  starts; not now; forged answers; mute; who takes requests; a flood of fresh requests; no entropy and
  reset; the clock stepping back (latest time seen kept, as in OT-0404) and names refused whole; a
  forged answer first; stale starts; dismissed copies; the 6-per-10-minutes accepted limit; time 0;
  request-code vector from Python hashlib.
### OT-0414 Pause sending after two unanswered messages (D-276)

Part of #118 (A10). Owner decision D-276: a phone whose messages aren't being acknowledged should
stop adding traffic. Research (pros and cons, FCC 15.247, ETSI EN 300 220-2, LoRaWAN retransmission
back-off, RFC 7252, RFC 8085, RFC 8724) is in the workspace record
`Portfolio/requirements/MESHTRAIL-SEND-PAUSE.md`; no official rule covers a phone pausing chat in a
mesh, so the numbers are judgement. Nothing was taken from other mesh firmware or apps. No board or
phone was touched.

- Rule (`V1SendPause.kt`): a chat pauses when its last 2 finished sent messages were unanswered and
  nothing was heard from the other side since; messages still on their way count neither way. Any
  acknowledgement lifts it, also a late one for an older message (the messages already unanswered
  then stop counting). The chat says "Messages aren't getting through. Sending is paused." and "Need
  assistance and the other quick statuses still send.", greys out Send and other quick messages (the
  draft stays), and offers Try again, which sends the newest unanswered message once ("Trying again…"
  meanwhile). The four quick statuses are never paused, and their acknowledgement lifts the pause.
- Paired device (`V1TextOutbox.kt`): only "Delivery unconfirmed" counts (a failed or refused send
  never went on air); saved texts wait while paused; the pause is read from the saved history after
  a stored start (file version 4), so it lasts across an app restart. The start moves when a different
  device is bound (it starts unpaused) and when a quick status, which keeps its own lane, is
  acknowledged by the other device.
- Group (`V1GroupChat.kt`): a message counts only when no member acknowledged it (one member away
  does not pause the group); one that reached nobody connected doesn't count; any message from anyone
  in the group lifts it, and a member's first acknowledgement of any text clears the texts already
  unanswered. History lives in memory, so a restart clears it.
- Chat outside a group (`V1DirectConversations.kt`): a message counts once the device reported a copy
  failed or unconfirmed (or new keys made it unconfirmed) and nothing since says Delivered or
  Collected; an acknowledgement of any message clears the unanswered mark on the others. Try again
  resends that same message with its id (D-264), so the other phone shows it once, also after the
  24 h resend window, and never while a copy of it waits for the device's answer. The D-264 resends
  continue and lift the pause on an acknowledgement.
- Not done: a device-side backstop (D-276, later); the device's own key-renewal traffic in a chat
  outside a group is not paused by the app (Portfolio I-276).
- Tests (2026-12-10, Windows, from main `7952cb33`): `:protocol:test` 166 and
  `:app:testDebugUnitTest` 1,117 tests, 0 failures (new `V1SendPauseTest` 18,
  `V1SendPauseNoticeTest` 1; codec test for file version 4), after the review fixes; `:app:assembleDebug` built; `:app:lintDebug` reports only
  `OldTargetApi` on `targetSdk = 35`, which appeared on this PC with the Android 36 platform install
  and shows on main too (Portfolio I-277).
- Bench: paired chat with the other device off (2 texts, pause, Need assistance still sends, Try
  again after it is back on); a group of 3 with one device off (no pause); a chat outside a group
  with the other device off (pause, lifted by a message from the other phone).

### OT-0416 App targets Android 16 (API 36) with the Compose update (I-147)

Part of #77 (V1 release). Portfolio I-147, layout research G4 and G12, owner decision D-219 O6;
started under D-275. Google Play requires target API 36 for any upload. No board or phone was
touched.

- Build: compileSdk and targetSdk 36; Android Gradle plugin 8.7.3 to 8.9.3 (the lowest line with
  API 36); Compose BOM 2024.12.01 to 2025.08.01 (Compose 1.9.0, Material 3 1.3.2); activity-compose
  1.10.1; lifecycle-runtime-compose 2.9.2; Robolectric 4.14.1 to 4.16. Gradle 8.11.1, Kotlin 2.0.21,
  build tools 35.0.0, JVM 17 and minSdk 26 are unchanged. SDK platform 36 (`platform-36_r02`) came
  from Google with its command-line tools; libraries from Google Maven and Maven Central (D-235).
- Behaviour changes: every Android 15 and 16 change on Google's four behaviour-change pages is
  listed in the PR as "affects us" or not. Code changes: the shell picks the tab bar or side rail
  from the window size (`LocalWindowInfo`) instead of `Configuration.screenWidthDp`, whose meaning
  changes with the target SDK (new lint check); `currentCompositeKeyHash` replaced by
  `currentCompositeKeyHashCode`; one lint false positive suppressed at `stopService`; the new lint
  style rule `UseKtx` disabled. Back already uses Compose `BackHandler` (predictive back), no screen
  locks orientation or size, and every screen already pads for the system bars (D-219 O5).
- Release admission, `Test-AndroidFoundation.ps1` and `Test-AndroidUnsignedReleaseArtifact.ps1`
  now expect target SDK 36; build-pin docs updated. The one native library (Compose's
  `libandroidx.graphics.path.so`) is 16 KB aligned in all four ABIs.
- Tests: new `Api36BehaviourTest` (Back from Settings through the back dispatcher, no orientation,
  size or aspect-ratio limits, no `enableOnBackInvokedCallback`, no edge-to-edge opt-out, tablet
  upright 800x1280 dp and sideways 1280x800 dp). It runs on the Android 15 runtime: Robolectric's
  Android 16 runtime needs Java 21. A test shadow needed `override` for Robolectric 4.16.
- Results (offline on the PC, JDK 17.0.20.1): protocol 166 tests, Debug 1,102, Release 913, V1-Test
  970, all passing; Debug and Release lint "No issues found"; `assembleDebug` and
  `compileV1TestKotlin` pass; release admission 23 groups pass.
- Open: phone check of the bars, Back (gesture and 3-button), the Need assistance alert and
  background connection after a restart, ideally on an Android 16 phone. Follow-up: Android 16
  keeps the phone's bond when a board is erased and asks the user to re-pair; the app could listen
  for `ACTION_KEY_MISSING` to say so itself.

### OT-0404 People nearby, part 1: discovery frames, reply tokens and reply limits (D-271 checkpoint 2)

Part of #100. Owner go-ahead D-275 (start checkpoint 2) on the accepted design (D-272, design revision 2,
sections 4.2, 8.1, 8.2). Step B4, first of six slices; nothing is wired to the radio yet, so the board
image does not change. No board or phone was touched.

- `discovery_frame.hpp` (protocol): the 'O' 'D' family, version 1: probe (28 B), person reply
  (up to 47 B), request (up to 54 B) and answer (40 B); strict decoding (exact sizes, known values);
  group reply and the PIN frames stay unknown until checkpoint 3. Names: well-formed UTF-8, no
  controls, no format or default-ignorable characters, no leading or trailing space; a stored name is
  cut at a character boundary to fit.
- `discovery_tokens` (companion): reply token SHA-256("MeshTrail reply v1" || key || probe ID ||
  salt)[0:10] with a constant-time match, and the 128-bit heard filter (4 bits per reply from
  SHA-256("MeshTrail heard v1" || probe ID || token)).
- `discovery_owner` (companion, RAM only): the responder answers a probe once, after one of 24 random
  slots, with a fresh salt; probes 2 and 3 of the same search get the same reply again only if their
  filter did not hear it; first replies at least 15 s apart; 40 replies an hour, of which 10 only for
  answering a search again; Discoverable off answers nothing and forgets sent tokens; the last 32 sent
  tokens are kept 5 minutes for requests. The prober uses one probe ID per search, 3 probes per
  search and 6 per board per 10 minutes.
- Interpretation recorded in the header: probes 2 and 3 of a search share its probe ID (that is what
  lets a board find itself in the filter), and the 10 reserved replies are for answering a search
  again, the only kind of probe a board can tell has not heard it.
- Review fixes: a clock stepping back keeps every window and limit (the owners use the latest time
  seen); a stored name is refused unless all of it is valid. Recorded as accepted limits (design 8.4,
  slower to find, never access): copied probe IDs spend a board's repeats for that search, an all-ones
  filter quiets boards that answered it, and junk replies can fill a search's list of 16.
- `discovery_tests` (11 groups): shared vectors `tests/fixtures/discovery_v1.tsv` generated with Python
  hashlib (21 tokens, filter bits, 5 frames, 23 names); strict decoding; name fitting; responder rules;
  budget and reserve; prober limits; whole-name validation; clock stepping back; spoofed probes;
  ring wrap, token eviction at 32 and the list cap of 16; 12-responder simulation (24 slots, collisions lost, 300 trials):
  99.5 % listed after 3 probes (design target 90 %).

### OT-0403 Pairing saves no longer block the board for seconds; chat requests wiped (I-255, I-246)

Part of #100 (F9). Portfolio I-255 and I-246. Found at the V1 bench sitting 2 (2026-12-09, steps
9-10, firmware and app `6712b1d9`). No board or phone was touched for this work.

- What happened (board logs and code): one pairing service call ran on the board's main task for
  6,074 ms on board A (step 20: take the peer's Prepared receipt, commit, make the Committed
  receipt) and 4,547 ms on board B (step 21: the commit). The phone's pending chat request (OTDC
  kind 0x0c, polled about once a second) waits in the board's command lane for at most 5 s; it
  expired, so the board invalidated the phone's configuration session: it blocked that connection
  and cancelled the phone's pairing request (`phone request ended`). The phone's next access got
  "insufficient authorization", which the app reports as `AUTHORIZATION_UNAVAILABLE` and does not
  retry by itself (Portfolio I-270).
- Where the time goes (host counts on the real target storage, fitted to that attempt's
  `service took` lines; `ot_state` had been erased just before): about 50 ms per NVS blob write and
  more per erase, about 0.13 ms per NVS read, about 25 ms per signature check. The commit is four
  record saves of about 12 NVS writes each (38 in all), and old pacing ran up to three steps in one
  call (50 writes). The direct storage also read about 2,100 NVS items per commit (no RAM copy, unlike
  the board-pair storage since I-066) and scanned the whole partition twice per write for its budget
  check (`nvs_get_used_entry_count` reads every item header; cheap on an empty partition, slower as
  it fills).
- Fix: at most one durable record save per service call. The coordinator runs one script step per
  call (`Limits::one_step_per_service`), and `PairingSessionAdapter::stage_saves` runs the commit's
  four stages one per call (pending in between) and the confirmed code's record save on the call
  after the approval; both set by the board for board and direct pairing. Preconditions, order,
  frames and results are unchanged, and a stop between stages leaves the records as a power cut there
  would. `DirectNvsStorage` keeps a verified RAM copy of read tuples (as I-066) and scans the
  partition once per attempt, then tracks the direct namespace's entries by the exact change of the
  partition's used entries around each write (RAM counters, under the storage lock). The board logs
  each direct attempt's storage costs (`direct storage this attempt:`).
- I-246: chat requests (0x0c) are now wiped from the callback copy, the lane record and the app task's
  copy like location requests (0x0a), through one predicate `configuration_request_wiped`. Group
  commands (0x0b) also carry text and are still not wiped (Portfolio I-269).
- Tests: `native_scope_pairing_bounded` in `direct_protected_text_tests` (board A pairs over a
  native conversation scope on the real target storage with simulated NVS): the largest call fell
  from 50 writes and about 2,800 NVS reads to 18 writes and at most 150 reads, at most one partition
  scan per attempt, and the tracked entry count equals the namespace's real count.
  `pairing_session_adapter_tests` (81 groups): staged pairing matches one-call pairing, the 12
  recoverable tail faults with staged saves, a request cancelled or past its deadline after commit
  stage 1, 2 or 3 on either board fails the attempt and the existing recovery finishes both boards,
  and the D-271 real-approver test also runs with one step per call. `native_scope_interrupted_commit`
  (F9, native scope): the same stops leave no chat on either board, End chat clears every record of
  the scope and the scope then pairs a full chat. A deadline after stage 3 still lets the last stage
  mark the completion committed (the public journal is already committed); the Committed receipt is
  then never sent, as after a lost final frame.
  `test_one_step_per_service_call` in `pairing_coordinator_tests` (33 groups);
  `chat_and_location_requests_are_wiped` in the configuration dispatcher tests; the target source
  check covers the four wipe sites.
- Results (rebased on main `3c18da60`): `security_current_source_ci.py` all parts offline (`--cached-component`, 733 files verified): result passed, 104 suites; `tools/Test-Host.ps1 -Shard Native`: passed (before the rebase); Heltec V4 Link Test (ESP-IDF v6.0.2, bench-pack options, F7/F6/F12 off) built twice from `02cc8641`: 1,080,592 B each, identical (SHA-256 `646DD762...`), 0 warnings; docs checks passed.
- Limits: board timing is not measured yet. By the fitted costs the largest call (18 writes) should
  take about 1 s and a 12-write save 0.5-1.3 s, well under the 5 s lane but above a few hundred ms.
  The bench's `service took` and `direct storage this attempt` lines give the real figures; if a
  call still exceeds about 1.5 s, the next step is the cost of a single NVS write and erase on this
  board (FreeRTOS runs at 100 Hz; flash write settings).

### OT-0402 F6 quick statuses stay in the paired conversation (I-257)

Part of #117 (F6/A3). Portfolio I-257. Found at the V1 bench sitting 1 rerun (2026-12-09, step S2,
F6 image and app from `6712b1d9`): board A queued I'm OK once, sent it and got the authenticated ACK, and
board B received it, yet the Note20 showed "Your device refused to send it.", the S24 listed no Paired
device, and both phones reconnected again and again. No board or phone was touched for this work.

- Refused: in F6 mode a quick status is a text-carrier send. The trial in
  `companion_phone_text_trial.hpp` admits one send per board arm ("one status each way per arm",
  `QUICK_STATUS_PAYLOAD_V0.md`); any later send in that arm is answered disposition 2, reason 12, which
  the app shows as "Your device refused to send it.". The board log shows one queued status, so the
  refusal answered a second send from the Note20 in the same arm (inferred: no phone log was taken).
  F6 mode kept no conversation history, so the refusal replaced "The other device received it.".
- No Paired device: F6 mode never attached the saved conversation (`attachTextOutbox` returned early),
  so a received status lived only in memory while the link had authority. When the 60 s arm ended the
  link dropped and the entry went with it. F7 keeps its history (I-148), which is why it worked there.
- Reconnects: after `RF arm ended` the proof expires, the app drops the link and retries with backoff;
  the board refuses a new proof because its arm is over. The same pattern is in the 2026-12-03 F7 log
  (D-212 bench-image window), so it is expected on these images and not changed here.
- App fix (`BleCompanionRuntime.kt`, `V1TextOutbox.kt`): F6 mode attaches the saved conversation. A sent
  status is reserved there before the write and finished with the board's answer (Delivered, Failed or
  Delivery unconfirmed); one that never reached the board leaves no entry; a refused one is never queued
  or resent; queued texts are never sent over the F6 link. A received status is kept as that status (its
  label, its Need assistance alert), once per board message id and counter. Typed text stays unavailable.
- Board: `board_phone_text_backend.hpp` logs `phone send answered exchange= disposition= reason=` for
  each phone send result (F6 and F7 trial), read by the pure `phone_text_gatt::send_outcome`.
- Tests: `f6BenchKeepsStatusesAfterTheLinkDropsAndARefusalDoesNotHideADeliveredOne` (delivered, then
  refused in the same arm, link drop, app reopened), `f6BenchUnsentStatusLeavesNoEntryAndAFailedWriteIsUnconfirmed`, the
  updated `f6BenchProjectsAllProtectedStatusesAndCorrelatesBoardAck`, two `V1TextOutboxTest` cases, and
  `send_outcomes` in `companion_phone_text_gatt_tests.cpp`.
- Run: `:app:testDebugUnitTest` for `BleCompanionRuntimeTest` (168) and `V1TextOutboxTest` (15), 0 failures;
  `companion_phone_text_gatt_tests` (g++ 15, `-Wall -Wextra -Werror`, 4 groups pass);
  `tests/host/heltec_v4_bench_target_tests.py` (30 groups pass); one offline F6 Link Test build of
  `heltec_v4_bench` (ESP-IDF 6.0.2, ccache off, F6 on, F7/F12 off), exit 0, 0 compiler warnings,
  1,088,192 B, the new log text present in the image. A compile check, not a bench image.
- Porting preflight (rule 11): 1 no board, partition or build-input change; 2 skipped, no
  hash-authoritative input changed and the build is a check; 3 and 5 not applicable (no boot, serial or
  storage change on the board); 4 one log line in the GATT command path, no new blocking work; 6 host
  test of the pure reader, static target test and a target build; 7 no hardware in this task.

### OT-0400 Bench fix: code chats pass the review, and a failed attempt reaches the phone (D-271 checkpoint 1)

Part of #100. The checkpoint 1 bench (2026-12-10, both Heltec V4 on the checkpoint 1 Link Test
image) passed the QR group join with no press, then stopped at the chat by code: board A failed at
its first review step (`FailReason::local_failed`, step 2), board B kept sending its candidate, and
board A's phone kept showing the code and "Keep the devices close".

- Cause: `EnrollmentCandidateSession::review_start` refused a page already approved at its first
  observation, a rule from the button era. Under D-271 the automatic approver (code chats) and the
  phone approver's MY ID page approve a page as soon as it is visible, so every such page was
  refused: both roles, in code chats and in "Pair two boards". The QR join uses another path. The
  host tests missed it because their fake device approved a page only a tick after showing it.
- Fix: `review_start` records that first approval instead of refusing it; the approval is still
  bound to the exact visible page. The pairing adapter tests now run both real coordinator scripts
  through the board's real approvers: `AutomaticReviewApprover` for a code chat, and
  `PhoneReviewApprover` with each phone approving its PEER ID slot for board pairing. Against the
  previous code the code-chat case fails with reason 2 at step 2 on both boards, as on the bench.
- The phone: `DirectPairingPort::failed` reports that the board's attempt for exactly this request
  ended without pairing. OTDC 2 `review` then answers refused (and OTDC 5 `finish` too, after this
  phone's Accept); the request ends and the app says "The devices couldn't connect. Keep them close
  and start again with a new code."
- Not yet run on a board; the bench repeats Part B with images built from this change.

### OT-0401 App bench fixes: lock-screen text, notification over Settings, problem report

Part of #95 and #103. Portfolio I-248, I-247 and I-250, found at the 2026-12-08 V1 bench sitting on
app `6712b1d9` (steps N10, N7, A8). No phone or board was touched.

- I-248 (D-221 Q-8): an ordinary message's text is only ever in a `VISIBILITY_SECRET` notification.
  Received while the lock screen shows, the notification says the conversation name and "New
  message"; after unlock it is posted again with the text (no second sound) and at screen-off it
  goes back to "New message". Need assistance is unchanged (I-222, D-256).
- I-247: a conversation-open request from a notification closes Settings and Diagnostics, so the
  conversation opens.
- I-250: the problem report takes the firmware version token and release generation from the
  device's parameter readings, adds those readings to [Current health], fills Power from the power
  reading when the status says UNKNOWN, and Help & support reads the device name and radio region
  once per connection so [Configuration] names the region. The board reports no model, so Device
  says "Not reported by the device"; Radio keeps the device's status value (compare I-044).
- Run: `:protocol:test` 166 tests, `:app:testDebugUnitTest` 1,092 tests, 0 failures; `:app:assembleDebug`
  built; `:app:lintDebug` no issues; repository documentation checks pass. The new I-247 UI test fails
  with the fix taken out. Not checked on a phone: bench steps N10, N7 and A8.

## 2026-12-09

### OT-0400 No button on the board: phones approve (D-271 checkpoint 1)

Part of #100 (F9) and #99 (F8). Owner decisions D-271 (no device-button confirmations; phone and
device pairing unchanged) and D-272 ("Accept all" on the design's OD-1 to OD-10, then "Start
checkpoint 1"). Design: `D:\LimitedUnderground\Build\trl-d271-design\DESIGN.md` revision 2 with its
checkpoint 1 notes. No board or phone was touched for this work.

- Review owners (`EnrollmentFingerprintReview`, `ProductEnrollmentActivation`, `GroupQrJoinReview`)
  confirm a page when the review port reports it approved; the 1-3 s button hold is gone. The
  approval comes from an `EnrollmentReviewApprover` bound together with the review context in the
  Heltec input owner (`ApprovingReviewInput`), so one runtime's approver can never answer another's
  pages. The physical button now only serves factory reset.
- Code chats (F9) and the QR group join (F8) approve their own pages: each phone's Accept of the
  exact authenticated binding, or the scanned signed invitation, is the consent.
- Debug "Pair two boards" (F5): the PEER ID page opens an approval slot (`PhoneApprovalAuthority`,
  RAM, at most 4, 5-minute cap) naming the full peer key; only the board's own phone can approve it
  over OTDC 16 `approval`, 17 `approve` and 18 `reject`, by naming it exactly. A wrong field closes
  it; a reject or a closed slot ends the review at once; factory reset closes every slot. The
  COMPARE CODE page is then approved by the board, because the handshake reached the approved key.
- App: an approval card with both 80-bit Device IDs on each phone; the Device ID
  (SHA-256("MeshTrail device ID v1" || key), 10 bytes, Crockford base32) replaces the 12-hex check
  code; no screen asks for a button press; the group invitation QR screen is secure (no screenshots).
- Limit found: the board's protected-link context uses fixed owner values (1, 1), so the slot's
  owner binding rests on the protected link and on factory reset closing slots (Portfolio I-258).
- Pull requests: board side #403, app side #404 (stacked on #403).
- Validation and the bench step table: see the PR and
  `D:\LimitedUnderground\Build\trl-d271-cp1-pack\BENCH-CP1.md`.

### OT-0399 A new chat code replaces a leftover half chat with the same device (I-252)

Part of #100 (F9). Portfolio I-252 (fixed here); I-255 and I-256 investigated, nothing changed. Found
at the V1 bench sitting 2 (2026-12-09, steps 9-10, firmware and app from `6712b1d9`). No board or
phone was touched for this work.

- Cause: an attempt that dropped after both boards had saved their own vote left a
  `local_accepted` record for the peer on each board. Nothing can finish such a record once its
  request is gone, and `DirectConversationOwner::accept()` answered every later attempt with the same
  peer `stale` (the phones said "The other device changed"), because the new attempt has a new
  scope. Ending the leftover chat from both phones cleared it.
- Fix: `accept()` now retires that leftover (catalog row marked ending and saved, its scope cleared,
  the row emptied and saved) before it records the new attempt, which is authenticated and reached
  through both boards' physical review and this phone's Accept. The catalog never holds two rows for
  one peer. Each board replaces its own leftover on its own accept. A live (accepted) chat with the
  peer is still never replaced (the person ends it first), and a blocked peer stays blocked. If the
  leftover cannot be cleared, nothing is voted and the next start finishes the retirement.
- Tests: `leftover_half_chat_is_replaced_by_a_new_attempt` in `direct_conversation_owner_tests`
  (replacement with persistence across a restart, a leftover from before a restart, live chat not
  replaced, blocked peer, failed scope clearing, both boards replacing their own leftover); it fails
  against the previous owner.
- Lesson L-31: type a code on a bench phone one digit at a time and check it before Connect.
- I-256 (report only): the 120 s review window is not used by board pairing; the review runs to the
  request's own deadline (D-110). The board logs of the last attempt show the boards met within
  seconds of the second board starting and then spent about 210 s on the ID pages. No time limit was
  changed.
- I-255 (report only): the 4.5 to 6 s service steps are the durable commit on the app task (peer
  receipt check, membership, journal and completion writes with read-back, repeated retained
  checks). Splitting it into resumable steps is a separate task.
- Results: full host matrix `tools/Test-Host.ps1` passed (60 min, all shards, RESULT passed), including `direct_conversation_owner_tests` 14 groups; Link Test build (ESP-IDF v6.0.2, bench-pack options) 1,074,896 B (main `6712b1d9` 1,074,752 B), 0 warnings.
- Limits: host and build evidence only; the bench rerun of steps 9-10 is next.

## 2026-12-08

### OT-0398 Board command gate admits the direct-chat command (I-245)

Part of #100 (F9). Portfolio I-245. Found at the V1 bench sitting 1 (2026-12-08, step I3, firmware and
app from `1ddcb8ca`): both phones connected, reached Ready and about 8 s later dropped with
`AUTHORIZATION_UNAVAILABLE` / `GATT_AUTHORIZATION_REJECTED`. No board or phone was touched for this fix.

- Cause: `command_access` in `firmware/targets/heltec_v4_bench/main/companion_nimble_gatt.cpp`
  admitted the selected kinds 1, 2, 4 to 8 (7 only in the confirmation evaluation build), parameters 0x09, location 0x0a and group 0x0b, but not
  the direct-chat command 0x0c. The dispatcher and the board direct backend (PR #342) serve 0x0c, so
  host tests passed while the GATT gate answered ATT 0x08 with no log line. Since PR #389 the app
  sends chat reads on every connection, last in its automatic configuration, hence the 8 s.
- Fix: the kind decision moved unchanged into the pure `selected_command_kind_admissible` in
  `companion_configuration_lane.hpp`, which `command_access` calls; 0x0c is admitted under the
  location rule: profile 5 on the wire, a direct backend wired (Link Test builds), and the phone
  status Ready for this link. D-232 (no board pair) stays with the board direct runtime when a chat
  begins. Every other check is unchanged.
- A refusal after selection now logs `selected command refused kind=0x.. reason=N` (kind byte and
  reason code only, no payload), at most once a second with a count of suppressed lines.
- Tests: `selected_command_gate_admits_direct_chats` in the configuration dispatcher tests sends
  real encoded 0x0c frames (read, read blocked) through the predicate: admitted when Ready, refused
  when not Ready, with no direct backend, or on another wire minor; location keeps its own backend
  condition; the admitted frame is accepted by the dispatcher; an unknown kind stays refused. Before
  the 0x0c case it failed 3 checks. The Heltec V4 bench static target test now requires the gate to
  use the predicate and the wired direct backend.
- Run: the dispatcher tests built alone before and after the 0x0c case (3 failures, then PASS);
  `tests/host/heltec_v4_bench_target_tests.py` (30 groups pass); `Test-Host.ps1 -Shard Native`
  exit 0 (236 passing native groups); one offline Link Test build of `heltec_v4_bench` (ESP-IDF 6.0.2, ccache off,
  F7/F6/F12 off), exit 0, 0 compiler warnings, 1,074,752 B.
- Porting preflight (rule 11): 1 no board, partition or build-input change; 2 skipped, no
  hash-authoritative input changed and the build is a check, not a bench image; 3 and 5 not
  applicable (no boot, serial or storage change); 4 the gate stays in the NimBLE GATT callback and
  adds no blocking work, only a rate-limited log; 6 host test of the predicate the target calls,
  static target test and a target build; 7 no hardware in this task. The lesson "a feature works
  only when its whole path is built" applies: the GATT gate was the unbuilt leg.
- Noticed, not changed: chat text in a 0x0c request is not wiped from the request copy and lane
  record the way location (0x0a) is.

### OT-0397 App Diagnostics screen for bench signal readings (test builds)

Part of #399 (Portfolio I-242, step 1). Owner request during the board C bench: show signal strength
on a phone next to a board instead of reading serial logs over a long USB cable. App only; no board
or phone was touched.

- Found: the app read the board's F11 device parameters only every 30 s (after a status snapshot on
  profile 5, or on each status refresh with packet profile 6), while an app screen observes, and
  only logged them. The board collects them every second. `readRemoteRssi` was not used.
- Settings → Diagnostics, in the Debug and V1-Test builds only (`BuildConfig.DEBUG`; Release has no
  entry). Shows, live: the phone's Bluetooth signal for the link (dBm, age), the board's last
  received LoRa packet (RSSI, SNR, frequency, age), the eight radio counters and clear-channel
  waits, battery, power source, GPS, memory, stack headroom, storage, firmware version, last
  restart, uptime and connection state. Missing values say "Not available".
- While the screen is shown, board readings are asked for every 3 s and the phone's link signal is
  read every 2 s; leaving the screen, the app going to the background or the last screen detaching
  from the service returns to the normal 30 s pace. The reads use the existing status lane, which
  already waits for texts, configuration and packet work; the signal read is a link-layer read
  started only while no Bluetooth write is outstanding.
- Board-to-board readings per sender (step 2) need firmware and protocol changes; not started.
- Tests: 11 new (formatting and rows, polling start/stop at 3 s and back to 30 s, the lane waits for a configuration read, link signal reads start and stop with the screen and with the app leaving the foreground, the session owner turns it off when the last screen leaves, the Activity re-sends it after re-attaching to the service, Settings opens the screen). Android protocol 160, Debug 1,074, Release 897, V1-Test 954 tests, 0 failures; Debug and Release lint no findings; V1-Test compiles; Debug APK built.

### OT-0396 Heltec V4.3 board C bench session: first transmit and receive at −9 dBm

Part of #385. Owner present, go-ahead recorded by the owner at 08:56 (D-255). Recorded in Firmwright
W-011; this entry adds no code.

- Board C (battery fitted; MAC in the private Portfolio device record): Meshtastic flash saved twice in 4 KiB pieces
  (full reads failed at two fixed pieces), identical, `verify-flash` passed. Radio-off image run
  clean for 5 minutes. Radio check image from `6f868752` (after the W-010 SPI fix): probe identified
  the V4.3, 11 of 11 transmits at SX1262 −9 dBm completed and were heard by board A, 249 frames
  received with no error, LNA minus bypass 26.6 dB (U-2). Board C is left on that image, radio off.
- Not done: the 1 dB power steps (c8, U-3). Board A's RSSI of board C stayed at −30 to −32 dBm at
  two positions while the path changed by about 10 dB, so it cannot guard the steps (I-243). U-4 and
  U-11 not read (case shut).
- Lessons: L-12 strengthened (read native-USB flash in 4 KiB pieces with a 1 KiB fallback, then
  `verify-flash`), new L-29 (a battery board is not restarted by a USB replug) and L-30 (check RSSI
  against distance before using it as a meter). Pre-mortem R-22 and R-23 added, statuses updated;
  PINMAP notes record what board C exercised.

### OT-0396 Heltec V4.3 radio check: SPI frames of at most 64 bytes (found on board C)

Part of #385. The first board C session (coordinator session, owner present) stopped at bench step
c4: receiving a 163-byte group message from board A gave `txdata transfer > host maximum` and
`RADIO FAULT error=spi-failure`; the fault path turned the front end off and nothing was sent.
Without DMA the ESP32-S3 SPI master takes at most 64 bytes per transaction, and the driver read and
wrote the SX1262 buffer in one transaction.

- `hv43_radio.hpp` reads and writes the buffer in frames of at most 64 bytes at increasing offsets,
  waiting for BUSY before each, and refuses any longer frame (`spi-too-long`). The ESP port refuses
  more than 64 bytes before the SPI driver and checks the limit against the SoC at build time. DMA
  stays off.
- The fake SX1262 now refuses transactions over 64 bytes; new tests receive 163 and 255 bytes and
  send 63, 200 and 255 bytes intact. The new test fails 25 checks on the previous driver; 6 of 6
  mutations of the split are caught.
- Firmwright W-010; lesson L-20 strengthened (fakes must refuse like the real part). Desk work; no board was touched in this change.

### OT-0396 Heltec V4.3 radio check: radio on for board C with a hard power cap

Part of #385 (D-266, D-267, D-268). Desk work only; no board was touched.

- New build-only target `firmware/targets/heltec_v43_radio_check`: an SX1262 command layer written
  from the Semtech datasheet and reference driver, and the KCT8103L sequence from the public V4.3
  research (Firmwright W-008): DIO2 set as the front-end switch before Vfem; Vfem, then CSD; CTX=1
  for 2 ms before every transmit; CTX=0 only after the SX1262 confirms standby; fault path CSD,
  reset, CTX, Vfem.
- Power cap per board and profile, as SX1262 settings: −3 dBm on the D-135 bench profile (DTS
  grant 11.9 dBm; Heltec's worst sample at −3 is 10.63 dBm), −6 dBm on the US hopping profile
  (DSS grant 8 dBm), refused for any other board or profile. First transmit −9 dBm, then 1 dB steps
  after a completed transmit. The governor and the driver both enforce it.
- The board is identified by its CSD resistor (pulled up to the front-end rail on V4.3, down on
  V4.2) before any radio use. The radio stays held off until typed USB commands. It uses the bench
  profile and Link Test beacons of boards A and B, so they hear each other.
- Tests: `heltec_v43_radio_tests` (fake SX1262 that checks the front-end rules at every step; 14
  of 15 code mutations caught) and `heltec_v43_radio_check_target_tests`, both in
  `tools/Test-Host.ps1`. Two offline ESP-IDF 6.0.2 builds of each V4.3 target, identical, 0
  warnings; hashes in W-009. No V4.2 file changed.
- Firmwright: W-008 (research), W-009 (code, results, board C bench plan), PINMAP, PREMORTEM
  R-16 to R-21.

## 2026-12-07

### OT-0395 Collected receipt for direct texts (I-213)

Part of #366 (I-213, D-264). Board firmware, the three OTDC codecs and the MeshTrail App. Desk work only; no board was touched. Nothing new is stored in flash (D-247).

- OTDC 12 `received` now names the sender's message ID: slot, 3 zero, u64 generation, u32 receive
  serial, u32 sender ID (1 to 0x7fffffff), then the text (28 + n bytes). The board keeps a resent
  copy once while the first is still waiting for the phone.
- New OTDC 15 `collected` (poll layout, the sender ID the phone stored; bare status answer: ok held,
  busy no room, stale, unavailable; ID 0 and board ID spaces refused). OTDC 13 gains phase 5
  collected. Kotlin: `COLLECTED(15)`, `Collected(slot, generation, messageId)`,
  `Received(text, senderId)`, `CompanionDirectDelivery.COLLECTED(5)`; the Console codec likewise.
- Receipt on the radio: a 20-byte `OTCR` payload (version 1, kind 1, conversation scope ID,
  collected ID) on the conversation's Packet-v1 lease, admitted only for this conversation's scope
  ID, ACKed like a text, never shown as a text. Message IDs: text 1 to 0x7fffffff, location
  0x80000001 to 0xbfffffff, receipts 0xc0000001 and up. Order: text, receipts, location.
- Up to 8 waiting receipts in RAM; one stays until ACKed, End, Block, another conversation in the
  slot, or 4 unanswered sends. A new generation keeps them (every rekey makes one, including the
  rekey an unanswered receipt causes). Logs `receipt sent/received/dropped total=n`.
- Sending board: a receipt marks the send collected, or makes a collected record after a
  restart; an ACK never turns collected back into delivered; a resend reuses its record; a send
  whose ID is already collected answers ok and does not go on air.
- Design text: `docs/security/DIRECT_CONVERSATIONS_V1.md` (Collected receipts) and
  `V1_LOCATION_SHARING.md`. 30 new or changed shared vectors (118 rows).

Tests: `tools/Test-Host.ps1` full matrix (see BACKLOG row), including direct protected text
(receipt frame and scope, ID spaces, duplicate inbox copy, collected to receipt to collected,
unACKed receipt kept across new keys, End clears), command owner, dispatcher and 116 codec
vectors; Kotlin `:protocol:test` 160 tests, 0 failures; Console core 59 groups. Heltec V4 Link
Test images (ESP-IDF 6.0.2, 0 warnings): F7 phone ON 1,083,216 B `41D97A46…`, OFF 1,074,512 B
`74ECC858…`; Heltec V4.3 radio-off 182,688 B `07488DCC…` (shared codec; heltec-v4.3 W-007).

MeshTrail App (chats outside a group only; "Pair two boards" keeps the D-247 wording):

- The receiving phone sends `collected` for each stored text, sends it again for a resent copy, and
  shows that copy once (dropped by sender ID). A busy board is asked again after 5 s; other polls
  run meanwhile.
- The sending phone keeps each text in memory and sends it again with the same ID under the
  current keys until it is collected: 1, 2, 4, 8, 16 minutes apart, then every 30 minutes, for
  24 hours. A busy board is tried again after 5 s. A text that reached the other device keeps
  being asked about after new keys. Message IDs start at a random place so a restarted app does
  not reuse IDs.
- Wording: "Delivered to the device" (the other board has it), "Delivered" (the other phone has
  it), "Not delivered yet. Trying again." / "Not confirmed yet. Trying again." while copies still go.
- Limits: resends live in app memory only (Portfolio I-236); the Console never sends `collected`
  and the wire version is unchanged, so both boards and both phones need this build (I-237).

Tests: Android `:protocol:test` 160, `:app:testDebugUnitTest` 1063, `:app:testReleaseUnitTest`
887, `:app:testV1TestUnitTest` 944, 0 failures; `lintDebug` and `lintRelease` no issues. New
`V1DirectReceiptTest` (8 cases) and two `BleDirectSessionTest` cases. Bench pending: F9 playbook
steps 12, 13, 17, 18 and R1-R8.

### OT-0392 D-262 cleanup reverted

Part of #392. The owner corrected the scope of D-262 on 2026-12-07: it covers only the Firmware
Loader's board-identification research, not existing records. This reverts PR #393 in full:
prose, identifiers, contract keys, the clean-room rule wording, the bench tools and the Windows
simulator's USB-companion path are back as they were before #393. Firmwright journal entries
heltec-v4.3 W-005 and wio-tracker-l1-pro W-002 stay (append-only) and are superseded by W-006
and W-003.

## 2026-12-05

### OT-0386 MeshTrail App: chats outside a group (app task 6; A6, F9)

Part of #100 and #102. Requirement 5 and D-230: a chat starts with an in-person code. The
Messages tab now has **Start a chat** (this phone shows a 6-digit code) and **Enter code** (the
other phone types it). Both devices then show each other's ID; each person holds the device
button, then both phones show the other device's short code with **Accept**, **Decline** or
**Block this device**. Accepted chats appear in the Messages list, named by that short code,
with a chat screen (history both ways with time and delivery state, composer and quick
messages once the chat is Ready, **End chat**, **Block**), a list of blocked devices with
**Unblock**, and one notification per received text.

The app side was the missing piece: `BleDirectSession` carries the OTDC v1 commands (kinds 0x0c
and 0x90 on profile 5, PRs #304, #313, #341, #342, #352) on the shared configuration lane, one
request at a time: it reads the 8 chats and 16 blocked devices after each connection, asks for
the review every second during an invitation, and asks each Ready chat for new texts and
delivery every 3 seconds. A send is never repeated by itself; one without an answer stays
"Delivery not confirmed", as do texts sent under keys that were renewed since. A board without
the direct backend (not a Link Test image) answers unavailable and the buttons stay hidden.
**Pair two boards** is now shown only in Debug builds (D-221 Q-6; D-232). Chats are kept in
memory while the app runs, like group chats.

Host: `BleDirectSessionTest` (12), `V1DirectConversationsTest` (10), two runtime cases in
`BleCompanionRuntimeTest`; full Android matrix in the PR. Bench: F9 session, after the board
pair is removed (D-232).

### OT-0388 Location sharing in a direct conversation, board side (requirement 7)

Part of #102 (V1 requirement 7; F10, A7; D-155). Board, protocol codec and MeshTrail App.
Desk work only; no board was touched.

- Direct scope for location: ID = first 8 bytes of the conversation's scope, little-endian;
  generation = the conversation's current traffic generation, so a rekey needs fresh consent.
  The Link Test audience source verifies a direct scope only when exactly one accepted
  conversation has that ID at its current generation (`direct_location_audience`).
- `ConfigurationLocationOwner::direct_position` gives the board's own position for that exact
  scope and generation while the phone's lease is current.
- `DirectTextSession` carries a direct `OTLP` frame as a second payload kind on the same
  Packet-v1 lease. Location frames use message IDs with the top bit set (phone text IDs with it
  are refused), never enter the delivery records or inbox, and are best effort: one attempt,
  short expiry, and a loss ends only that frame (new `best_effort` send in the Packet-v1 node).
  Receive admits only a direct frame naming this conversation's scope ID.
- `DirectConversationRadio` sends the position at once when the lease starts, then at most
  every 60 s, one stop after it ends; text goes first. It keeps the peer's latest position in
  RAM (current until 150 s, stale until 240 s, then gone; cleared by stop, End, Block, closing
  the chat on the radio and a new generation). Logs `location sent total=n` and
  `location received total=n`, no coordinates. No NVS entries.
- OTDC operation 14 `location` (phone poll, 24-byte request, 32-byte answer) in the board codec,
  command owner, dispatcher, the Android protocol codec (`PollLocation`, `Location` with a
  redacted `toString`) and the Console codec; 23 new shared vectors. Design text in
  `docs/security/V1_LOCATION_SHARING.md`.
- MeshTrail App: **Share my location when they accept** (Start a chat), **Share my location
  back** (Enter code) and the same choice on the review, off by default and bound to that
  invitation; it starts sharing once the chat is Ready and open. In a Ready chat, a Location card
  shows the other person's distance, direction and age from this phone's GPS (no coordinates;
  "(old)" from 150 s, gone at 240 s) and **Share my location** / **Stop sharing** with the same
  permission, phone-location and Resume states as groups. Sharing runs only while the chat is open
  on screen; leaving it withdraws consent. The phone's 15 s lease uses the location commands with
  the direct kind (slot 255, scope ID and generation as above); OTDC 14 is asked about every 9 s
  for a Ready chat, and a board that does not answer three times in a row is not asked again on
  that link. Text message IDs stay below the location ID space.

### OT-0237e F12 B12 power-cut hold at counter and receive-floor writes

Part of #88. A power cut at a random moment almost never hits a counter or
receive-floor write (one lease write per 16 counters, writes take milliseconds).
The new Link Test only switch `OPENTRAIL_F12_CUT_TEST` reports each slot just
written by the QR group pair lanes, introduced pair lanes, packet lanes and
direct chat scopes, and the Heltec V4 cut image logs `F12CUT HOLD` and holds
8 seconds there. A production build refuses the switch; with it off, the hook is
an empty inline function. `tools/f12_cut_watch.py` watches one board's serial
log, beeps at the chosen write, and its `check` mode applies the pass rule:
power-on boot after the cut, lanes resumed, committed send counters only go up
and receive floors never go down (packet lanes may start a new series only after
a rekey). Tests: new native suite `f12_cut_point_tests` (cuts at every hook point
on the real QR lanes, lease and replay stores), `f12_cut_watch_tests.py`
(9 groups), target admission (30 groups); native matrix exit 0; cut image
1,071,136 bytes, 0 warnings; with the switch off the Link Test image has the
same size as main's. Not yet run on the boards.

### OT-0387 MeshTrail orientation skill and the push/merge rule (D-156, D-236)

Part of #387. Added `.claude/skills/meshtrail-orientation/SKILL.md`, an owner-approved routing
aid that points sessions to the right records, the claim rules and the close-out. It grants no
authority: the workspace rules and the owner's decisions come first, then this repository's
`AGENTS.md`, `CONTRIBUTING.md` and `docs/PROJECT_STATUS.md`. `AGENTS.md` (completion gate) and
the Development rules in `docs/PROJECT_STATUS.md` now state the owner's standing decisions:
topic-branch pushes and PRs (D-156) and merges of reviewed, green, conflict-free PRs that publish
or deploy nothing (D-236) need no per-change approval; device sessions, signing, releases and
publishing merges still do.

### OT-0385 Heltec V4.3 mode table from Heltec, not Meshtastic (W-004)

Part of #385. The KCT8103L mode table in the V4.3 pin map and board header came from Meshtastic
source, which the clean-room rule (AGENTS.md item 15) excludes. It now cites Heltec's LNA Guide
(wiki.heltec.org, read 2026-12-05), which differs in one row: receive with the LNA is CSD=1,
CTX=0 with CPS at either level. The RTC pad-hold reason (R-15) now rests on ESP-IDF behaviour.
No code behaviour changed; the radio-off hold (all low) is shutdown in both tables. Journal W-004.

## 2026-12-04

### OT-0385 Heltec V4.3 radio-off build target (I-085, D-142)

Part of #385. The owner's second Heltec V4.3 board becomes board C for three-board group
tests. Its LoRa front end is a KCT8103L with different control pins from the V4.2 boards
(CTX on GPIO5, CPS on SX1262 DIO2, GPIO46 unused; CSD pulled up to the front-end rail instead
of down), so the V4.2 image must not run on it.

- New build-only target `firmware/targets/heltec_v43_radio_off`: the 41 shared component
  sources of the Heltec V4 default build plus a V4.3 board layer read from Heltec's
  exact-print V4.3 schematic. A second-stage bootloader hook and then `app_main` drive
  PA_CTX (GPIO5), PA_CSD (GPIO2), VFEM_Ctrl (GPIO7) and LoRa_RST (GPIO12) low, latch before
  output; the self-check and every heartbeat read the hold back. No Bluetooth, Wi-Fi or radio
  driver. OLED and USB serial show a boot line, a self-check and a heartbeat. Every flash and
  erase target is refused.
- First device port recorded with Firmwright from the first line: journal, pre-mortem and pin
  map in `docs/firmwright/devices/heltec-v4.3/`; the device is registered in the hook config
  ahead of `heltec-v4`.
- Host tests `heltec_v43_board_tests.cpp` and `heltec_v43_radio_off_target_tests.py`. Review
  fixes (W-003): the hold first releases any RTC pad hold left by earlier firmware (Meshtastic
  holds GPIO2, 5, 7 and 12 before sleep); CTX described as receive LNA/bypass (KCT8103L table,
  not verified); bench plan enters download mode on first power-up and writes the OTA data.
  Two offline builds of `8484fa51` (ESP-IDF 6.0.2): app 182,688 B, 0 warnings, identical;
  hashes in the journal. No hardware; the stage-1 bench plan for board C is in the journal W-003.

### OT-0383 Introduced pairs between group members (I-159)

Part of #99 (V1 requirement 4; F8, A5; Portfolio I-159; D-057 to D-060, D-072 to D-074).
Desk work only; no board was touched.

- Board: `GroupIntroducedPairs` (Link Test only, D-170 b) runs the host-tested `GroupState`
  handshake and `GroupPairRecords` over the radio. The newer member starts; the older member's
  board answers only after its person accepted the newer member (OTGC 14, kept in the roster
  record). Four frames (`OTGP` start 219 B, reply 178 B, confirm 98 B, activation tag 50 B);
  keys from X25519 over the two signed ephemerals and HKDF-SHA256 over the binding transcript,
  in memory only. Responder commits on the verified confirm, initiator on the tag. After every
  restart the pair rekeys at the next epoch with no tap (D-059).
- Committed pairs are links of the member messenger (pair positions 20 to 35), so group texts
  and positions reach every member; the `no pair` count drops as pairs form. OTGC 15 reports
  each member's pair state; the app shows it on the Group tab with an Accept button, and the
  chat line reads "n members not connected yet".
- Board identity signs introduced-pair starts and bindings only as their exact inputs
  (`roster::pair_signing_input`), through the existing identity owners.
- Storage: the introduced records take the group pair reserve they were planned for, in
  `ot_group_ipr` and `ot_group_ipl`; the QR keys and lanes are now counted on their own:
  modeled total 13,774 of 16,128 (was 12,788).
- Stack (L-07): `GroupState::record()` built a 3,088-byte temporary on the stack; it now
  builds in place. The board logs `introduced ... app_stack minimum_free_bytes` after each
  handshake step and group load. Frame sizes and image sizes: Portfolio `devices/HELTEC-V4.md`.
- Tests: `group_introduced_pairs_tests` (10 groups, real libsodium, three and four boards),
  `companion_group_owner_tests` 29 cases, `board_storage_budget_tests`,
  `group_pair_records_tests`, Android protocol and app unit tests.
- The design's open choices, listed in `docs/security/GROUP_PAIRWISE_V1.md` ("Introduced pairs
  on the board (I-159)"), were accepted by the owner (D-260).
- Review fixes (D-260): an unanswered start backs off 20, 40, 80 ... seconds up to 10 minutes,
  back to 20 seconds on a roster change, a tap or any frame from that member; `has_work()` is
  true only while a frame is queued, so the Link Test beacon is not held back. A stored roster,
  a group's end or Stop Trust reaches the introduced pairs at once (`roster_stored`). A new reply
  or confirm is checked in a spare records owner before it replaces the committed one. A board
  added again sets its peers up again. The messenger closes before the introducer. The Group
  tab reads pair states again by itself after Accept (every 3 seconds, up to 30 seconds). New
  host tests: the backoff and its reset, and every handshake frame replayed after the commit.

### OT-0382 Android CI: Gradle cache and retries for Maven Central rate limits (I-224)

Closes #381 (Portfolio I-224; earlier I-094).

- The "Android V1-Test compilation" job failed four times on Maven Central HTTP 429 while
  resolving the Gradle classpath (PR #372, #373, twice on #374). It now restores the Gradle wrapper
  and dependencies with `gradle/actions/setup-gradle` v6.4.1, pinned by SHA, `cache-provider: basic`
  (the open-source provider over `actions/cache`), which also validates the wrapper jar.
  `--no-build-cache` keeps compilation itself uncached; the job stays required by "Windows host matrix".
- `android/gradle.properties`: dependency downloads are retried 6 times from a 2 s backoff
  (`org.gradle.internal.repository.max.tentatives`, `org.gradle.internal.repository.initial.backoff`,
  checked in the Gradle 8.11.1 source; 429, 408 and 5xx are retried). Repository order was already
  `google()` before `mavenCentral()`.
- Result: run 1 saved the cache (build 2 min 17 s); an empty commit restored it by exact match
  (build 56 s, job 1 min 13 s).

### OT-0377 Opening a conversation clears its notifications (I-221)

V1 requirement 3; checklist A3; issue #377. Found at the 2026-12-03 fix recheck (main
`d4403476`, M5b-a/M5b-b): the Need assistance notification stayed after its chat was opened
from the red strip, so the lock screen later listed two identical entries.

- Each message notification records its conversation in the notification itself; when a
  conversation is on screen (strip, Messages, Group tab or a notification), its notifications
  are cleared. Other conversations' notifications stay; older paired-device notifications are
  matched by their tag.
- Tests: `V1MessagesUiTest` and `V1GroupChatUiTest` new cases; 1,010 Debug app tests and 158
  protocol tests pass, Debug and Release lint clean, V1-Test compiles. Bench C1-C6 (PR #378).

### OT-0375 Need assistance readable on a locked phone (I-222)

V1 requirement 3 (quick statuses, Need assistance); checklist A3; issue #375. Found at the
2026-12-03 fix recheck (main `d4403476`, step M5b-b): on the locked Note20 a received Need
assistance showed only as a small MeshTrail icon until tapped.

- A received Need assistance raises a full-screen alert (`V1NeedAssistanceAlertActivity`) that
  lights a locked phone and shows over the lock screen: "Need assistance", who sent it, the group,
  the time, Open chat (asks to unlock, then opens the conversation) and Dismiss. Only where
  Android allows full-screen alerts (`canUseFullScreenIntent()` on Android 14+); otherwise the
  notification alone.
- New channel `meshtrail-need-assistance-2` (high, shown on the lock screen, vibration); the old
  channel is deleted. Category alarm, visibility public; lock-screen line "Member 2: Need
  assistance". Free text stays off the lock screen for ordinary messages (D-221 Q-8).
- `USE_FULL_SCREEN_INTENT` added to the manifest, the release admission plan and the unsigned
  release allowlist; a Play release needs the full-screen intent declaration.
- Review fixes: kept #378's conversation marker in `post()`; the alert's request code comes from the
  tag and id; the conversation screens clear again when the newest message changes; the full-screen
  check is injectable, and a test covers Android 14+ refusing it. The new channel resets any custom
  sound or Do Not Disturb exception set on the old one.
- Tests: `V1NeedAssistanceAlertTest` 11, updated wording tests; 1,021 Debug app tests and 158
  protocol tests pass, Debug and Release lint clean, V1-Test compiles. Bench N1-N10 (PR #379).

### OT-0376 Background connection switch is remembered (I-223)

V1 requirement 8 (reliable delivery); checklist A10; issue #376. Found at the 2026-12-03 fix
recheck (main `d4403476`, P6-P8b): the switch turned on at P6 was off after the app was stopped
and opened again.

- The choice is saved in the app's private storage (`v1-background-connection`, one boolean),
  on the switch and when Connect starts the connection.
- When MeshTrail is opened again and finds its saved device only bound, a saved On promotes the
  connection to the background again, once per visit, so a later Off is never undone. This
  covers a force-stop, Android stopping the app, an update and a phone restart, once the app is
  opened.
- After a phone restart (D-257, I-225): `V1BackgroundConnectionBootReceiver` starts the service
  on `BOOT_COMPLETED` only when the saved switch is On and Nearby devices is allowed; the service
  checks the switch again. Android allows a connectedDevice service from this broadcast (Android
  12+ exemption; not in Android 15's banned types; Android 14+ needs the granted Bluetooth
  permission, checked). With Bluetooth off it starts, shows Bluetooth off and finds the device
  once Bluetooth is on (I-207). An app update is not covered: opening MeshTrail restores it.
  `ARCHITECTURE.md` section 6 and `ConnectedDeviceManifestPolicyTest` state this one exception.
- D-258: Disconnect and leaving Bluetooth mode turn the saved switch Off, so a restart after
  either does not reconnect.
- Review fixes: `RECEIVE_BOOT_COMPLETED` left the forbidden permission lists, and the admission
  test now asserts authored and forbidden permissions never overlap; the restore start promotes to
  the foreground before checking the switch, then stops cleanly; three older architecture and
  platform docs state the D-257 exception. Release note: existing users find Background connection
  off after updating until they turn it on once.
- Tests: `ActivityServiceAttachmentTest` 6 new, `V1BackgroundConnectionRestoreTest` 6,
  `ConnectedDeviceManifestPolicyTest` updated; Debug app tests and 158 protocol tests pass, Debug
  and Release lint clean, V1-Test compiles. `RECEIVE_BOOT_COMPLETED` admitted (ten authored
  permissions with I-222's). Bench B1-B12 (PR #380).

## 2026-12-03

### OT-0373 Firmwright phase 2: Claude Code hooks that capture and enforce the records

Issue #370 (Firmwright, Portfolio D-252); before the first new Wio code (#344).

- `.claude/settings.json` and `.claude/hooks/firmwright/fwr_hook.py` (standard-library Python): a
  flash gate refuses flash and bootloader commands without the owner's go-ahead for the session
  (fails closed); every build, flash or bootloader command, failures included, is appended to an
  evidence log outside Git (`D:\LimitedUnderground\Build\firmwright\evidence\<device>.jsonl`, with
  the SHA-256 of its output); a session that built, flashed or changed Wio files cannot stop until
  the Wio `JOURNAL.md` has a new W-nnn entry (respects `stop_hook_active`); notes and a transcript copy
  are saved before compaction; the transcript is archived at session end.
- The owner records a go-ahead with `.claude/hooks/firmwright/New-GoAhead.ps1` in their own terminal;
  Claude can neither write the go-ahead folder nor run the helper.
- Review fixes: any copy or move of a `.uf2` and more launch forms count as flashes, with a backstop
  on flash verbs; Claude cannot edit the hooks, the settings or the go-ahead folder (guard and
  `permissions.deny`); worktrees are tracked per checkout; only this session's commits count;
  commit messages, PR bodies and heredocs are not commands; more secret forms are redacted.
- Tests: `tests/host/firmwright_hooks_tests.py`, 39 tests with fake hook inputs (pass and block for
  every hook), also in `tools/Test-Host.ps1`; median about 0.12 s per ordinary hook call. The
  hooks allow the Firmwright checker's own commands without logging them. Claude Code
  2.1.334 loaded the settings and ran the session hooks in a headless run.
  Dry run on Heltec work: `tools/Build-HeltecV4BenchTarget.ps1` built offline (exit 0, 308 s, no
  device) and its real command and 226 KB output went through the hooks: logged to `heltec-v4.jsonl`
  with the output hash, not gated at Stop; `idf.py … -p COM5 flash` refused without a go-ahead.
- Documented in `docs/firmwright/README.md`, "Capture and enforcement". No hardware.

### OT-0372 Firmwright phase 3: linker and checker on every pull request

Issue #370 (Firmwright, Portfolio D-251 and D-252); before the first new Wio code (#344).

- New `tools/firmwright/fwr.py` (standard library only). `graph` links the records in
  `docs/firmwright/` (entries, table rows, typed references, bare mentions; code ignored) into a
  JSON graph with file and line for every node and edge, for the phase 4 viewer. `check` enforces
  the README rules: typed references resolve and are of the right kind (I-/D- in full with
  `--portfolio`, form only in CI); every `caused-by` has its `causes` back-reference (D-248);
  required fields present and filled; IDs unique and never removed; journals append-only against
  the PR base (only new dated `Later findings` lines); per-device IDs prefixed outside their device.
- CI: the Repository documentation check runs the tests and `check --base <PR base>`.
- Tests: `tests/host/firmwright_tests.py`, 51 cases with a good and a bad fixture per rule, also
  registered in `tools/Test-Host.ps1`.
- Real records: the checker found two pre-mortem cells (R-06, R-09) holding the template
  placeholder `M-nn`; reworded to "a new M- row". Otherwise the 83 records and 118 typed
  references from #371 pass, with the Portfolio IDs checked in full.


### OT-0370 Firmwright phase 1: record templates and the Wio journal

Issue #370 (Firmwright, Portfolio D-251 and D-252); part of the Wio port #344.

- New `docs/firmwright/`: the record set, stable IDs (W-nnn journal entries, I-nnn problems, L-nn
  lessons, R-nn pre-mortem risks, M-nn measurements, T-nn test steps, D-nnn decisions, ADR-nnnn) and
  one reference form, `relation: ID` (for example `caused-by: W-003`), for the phase 3 linker. Records
  are headings with `- key: value` field lines or tables with a fixed header, not YAML front matter.
- Templates: journal entry, problem row, lesson, pin-map row, measurement, pre-mortem row, stage test
  plan with the fixed smoke test T-01 to T-06, stage-exit review, release record, commit trailers
  (`Refs:`, `Wio-Stage:`). `LESSONS.md` holds lessons L-01 to L-26, moved
  with their wording from the Portfolio device playbook (D-253); new lessons continue from L-27.
- Wio Tracker L1 Pro: `JOURNAL.md` with W-001, a baseline of the radio-off build-only target (PR #349)
  and its history from Git and the Portfolio records; the merged image's full hashes were not kept
  and are marked unknown. `PREMORTEM.md` with 19 risks, each linked to its source lesson or problem.
  `PINMAP.md`: 37 signals, all From schematic (Rev v1.3) or Unknown; none Verified on hardware.
- Checks: every link in the new files resolves (repository link checker, strict mode). No firmware,
  build or test change; no hardware.

### OT-0368 Heltec V4 bench lessons in the porting checklist (I-215)

Issue #368. `docs/firmware-porting-lessons.md` had not changed since 2026-09-14, so the
lessons from the Heltec V4 bench work since 2026-11-11 were only in the device playbook.

- New section "Heltec V4 bench lessons (2026-11-11 to 2026-12-03)": 18 lessons, each with
  what happened (issue and PR numbers) and the prevention to apply before hardware, and a
  pointer to the full evidence in `Portfolio/playbooks/DEVICE.md` (lessons 4, 6, 7, 12
  strengthened; 13 to 26) and `Portfolio/devices/HELTEC-V4.md`.
- Documentation only; no firmware or app change.

### OT-0366 Group positions go over the radio and reach "Where people are" (I-212)

V1 requirement 6 (location in a group); checklist F10 and A7; issue #102. Found at the
2026-12-03 bench recheck (main `a2f3fb7f`, Link Test image, step G17): after a join with
location sharing Required and Share my location, neither board sent a location frame and
"Where people are" stayed empty on both phones.

- Cause: the chain stopped at the board. The app sent the phone's position and the board
  kept it under the sharing lease (PR #307), but nothing sent it over the radio, nothing
  stored a received one, and no command passed one to the app, whose list was always
  built empty.
- Board (Link Test only, like the rest of the group radio traffic, D-170 b): the group
  messenger sends this board's position as group content type 5 (the `OTLP` location
  frame) over each member's protected pair link: at once when sharing starts, then every
  60 s while the lease is current, and "stopped" when it ends. Only under the exact
  roster the phone consented under, only while the rule is not off, after any waiting
  roster piece or text; a member silent for 10 minutes gets one per 10 minutes. The
  receiver checks the roster and rule, keeps the latest position per member in memory,
  shows it as stale from 150 s and drops it at 240 s. New log lines: `location sent` and
  `location received` (counts only, never coordinates).
- Phone command OTGC 13 Read Group Locations: the index-th member position the board
  holds for a group. The app reads them every 10 s while a group shares location and
  lists them in "Where people are" by the member's roster name. Boards without the
  command don't answer; the app then stops asking on that connection.
- V1 pairs are admin-to-member only, so a member sees the admin's position and the admin
  sees every member's. Conversation (direct) location is not built at either end yet (F9).
- Position source stays the phone's GPS (D-155; D-246: board GPS after V1).
- Host: `group_member_messages_tests` 16 groups (4 new), `companion_location_owner_tests`
  7 (1 new), dispatcher codec and correlation for OTGC 13, protocol and app JVM tests.
### OT-0357 Paired-device texts say Delivered to the device (I-213)

Bench recheck 2026-12-03 (main `a2f3fb7f`, steps P8-C2): the S24 showed "Ping 6" as
Delivered, but the Note20 never had it. Board A received and acknowledged it while the
Note20 was not connected; the bench build keeps a received paired-device text only in memory
during the board's message window, so it was gone after that.

- Owner decision D-247: wording only for now, no message text stored in board flash. A
  paired-device text acknowledged by the other board now reads "Delivered to the device"
  instead of "Delivered".
- The real fix (keep the text until the phone collects it) belongs to the direct-message
  path and its delivery queue; I-213 stays open for it.
- Tests: the runtime tests that check the sent-text status now expect the new words.

### OT-0353 No false lost texts after a member restart (I-211)

Issue #361. Bench recheck 2026-12-03 (main `a2f3fb7f`, step M7b): after member board B
restarted, the Note20 showed "30 earlier messages from this person didn't arrive", though
every earlier text had arrived. Board B's log numbered its texts 1, 2, then 33.

- Cause: `GroupMessageNumbers` reserved numbers 32 at a time; a restart skipped the rest of
  the reservation and the receiver counted the skipped numbers as lost.
- Fix: one number per reservation, committed and read back before use, so a restart
  continues right after the last text. One NVS blob write per text; same record, no storage
  budget change. A power cut between commit and send still skips one number; boards
  updated from the old build skip once more on their first text.
- Tests: `group_message_number_tests` 5 scenario groups (new: two texts, three restarts,
  numbers 3 to 5); `group_member_messages_tests` restart case now expects number 2 with
  nothing missing (it asserted the old jump to 33). Heltec Link Test and ordinary images
  built with ESP-IDF 6.0.2.
- Open: bench M7b.

### OT-0353 Group texts show after a board restart (I-210)

Issue #360. Bench recheck 2026-12-03 (main `a2f3fb7f`, steps M6-M7b): after member board B
restarted, the S24 reconnected but showed "after restart", which board B had received and
acknowledged, only after the app was reopened.

- Cause: the app kept asking Read Group Messages after the old boot's last serial. A
  restarted board holding fewer texts answers `missing`, which names no boot, so the app
  never learned of the restart. Reopening the app forgot the boot, which is why the text
  then appeared.
- Fix (app only, no protocol change): each connection asks after serial 0 until the board
  names its boot; a new boot is read from the start, the same boot shows nothing twice and
  the next question goes on after the kept serial.
- Tests: `V1GroupChatTest` 2 new (restart, reconnect, empty board, new text shown and
  notified; reconnect to the same boot). Debug unit tests 994, 0 failures.
- Also checked: M6 "Not delivered" was right. Board B never received "while B is off"; the
  frames it received after starting again were roster pieces, which its log also counts as
  `received=1`.
- Open: bench M7b.

### OT-0364 Bluetooth off is named, and background connection can be turned on at any time (I-207, I-208)

Issues #357 and #358. Bench recheck 2026-12-03 (app `a2f3fb7f`): with the S24's Bluetooth
off the app opened on device setup as if never paired and then offered "Turn on background
connection", never saying Bluetooth was off (step 4). Once connected there was no way to turn
background connection on, so Home dropped the link and notifications could not be tested (M4).

- Cause (I-207): the saved-device owner cannot start with Bluetooth off, so the screen
  fell back to setup. The app now follows Android's Bluetooth on/off broadcast: while it is
  off every tab shows "Bluetooth is off" with Turn on Bluetooth (Android's prompt, or
  Bluetooth settings without Nearby devices access), and the Device tab shows that instead
  of setup or the connect card. When Bluetooth comes on, the screen looks for the saved
  device again by itself (Set up later, Disconnect and the app being in the background still
  win). Same code path on every phone.
- I-208: the first-connection card is now "Connect to your device" with a Connect button
  that says it starts the connection and keeps it on in the background. The Device tab has a
  Background connection switch whenever an owner is bound: on promotes the same owner to the
  foreground service (a visible user action), off leaves the foreground and stops the
  service's started state, so the link stays only while MeshTrail is on screen.
- New text in all ten app languages (unreviewed drafts, D-192).
- Host: `ActivityServiceAttachmentTest` 3 new, `V1BluetoothPowerUiTest` 5 new.
- Follows: the bench checks step 4 with Bluetooth off on both phones, then M4, M5b,
  P5-P6 and P10-P11 with background connection on.

### OT-0356 Need assistance after a reconnect raises the banner (I-209)

Issue #359. Bench recheck 2026-12-03 (step M5b): a group Need assistance read after the
Note20 reconnected showed in red in the conversation but raised no banner and no urgent
notification.

- Cause: the group conversation store lived in each connection owner. With background
  connection off the owner closes when MeshTrail leaves the screen; the new owner's store
  numbered texts from 1 again (below the read marks, which last for the app process) and
  treated its first texts as ones the board kept before the app started (shown, not
  notified).
- The connected-device service now gives every owner one store for the app process, so
  numbering and the board read position carry over; an app restart still starts afresh.
- Host: `V1GroupChatOwnerRestartTest` 3 new.
- Follows: the bench rechecks M5b.

## 2026-12-02

### OT-0363 Scanning an invitation keeps the board link (I-200)

V1 requirement 6 (groups); checklist A5; issue #99. Found at the 2026-12-02 bench (step G5):
with background connection off, Scan invitation opened the camera screen, MeshTrail's own
screen stopped, its service binding was released and the board link dropped; the code was
read but the Join card had left the screen, so the invitation was lost.

- The app's screen binding holds the stop while MeshTrail's own invitation scanner is open.
  If the scanner itself goes to the background (Home pressed on it), the held stop runs
  then, so leaving the app still drops the link with background connection off. Turning
  the phone keeps the link as before (I-150).
- A scanned code waits in memory (the screen's ViewModel, at most three minutes, the
  invitation's life) until the Join card takes it, so it reaches the review after a
  reconnect or a rebuilt screen.
- Host: `TrailAppLifecycleBindingTest` (4), `ZxingInviteQrTest` (2 new); Debug app tests
  992 passed, Debug lint clean.
- Follows: the bench reruns G5 by QR with background connection off
  (`Portfolio/playbooks/V1-BENCH-SESSION-1.md`).

### OT-0306 Group join no longer cancels at COMPARE CODE (I-201)

Issue #354. Bench 2026-12-02 (main `a84e2a8a`, Link Test image): both boards showed
MY ID and PEER ID, then cancelled the join as the COMPARE CODE step began ("review
refused or ended; cancelling the join"), on the joiner first, about 0.2 s after it entered
the confirmation step.

- Cause: each review gets a fresh display and button port. When the PEER ID review gives
  the port back, the board's input owner wants a fresh, settled button release (40 ms of
  samples) before it binds another review. The review desk let go of PEER ID and bound the
  COMPARE CODE review in the same poll, so the bind was always refused and the desk
  treated that as the person refusing. It did not depend on the button: the code page
  could never appear on a board. Host fakes always accepted a bind, so tests missed it.
- Fix (`group_qr_join_review.hpp`): a refused bind (nothing bound or drawn) is "not
  ready", not a refusal. The desk closes that port and asks again on its next poll; the
  join's own deadline still ends a review that never appears. Invalid requests and every
  failure after the bind still refuse at once.
- A button held across the page change neither confirms nor cancels: the code page waits
  until it is released and settled, and a press must start after the page appears. A
  press held longer than 3 s on the code page still refuses it, as designed.
- Host: `qr-join` 17 groups (was 15). New: the code page waits for the input owner (with
  and without a held button), and an end-to-end join with input owners that need a settled
  release: it commits; a refusal at the code page aborts both boards; a new join on the
  same desks and ports then commits. Without the fix the new group fails at the same point
  as the bench.
- The second bench attempt ("The group request could not start") never reached the board:
  no Join command arrived. The app refused the tap locally (I-202).

## 2026-12-01

### OT-0362 Group name, member names and ending a group for everyone (I-158)

V1 requirement 6 (groups); issue #99; owner decisions D-229 and D-231. Checked first: the
board kept no group name, listed members as "Admin" / "Member n", and had no command that
ends a group for everyone (I-158).

- Roster format 2 (`group_roster`): flags, a name length and the group's name (0 to 47
  bytes) after the location rule; aliases up to 32 bytes. The largest roster grows from
  439 to 584 bytes. Format 1 rosters still decode with exact bytes and digest; every
  successor is written in format 2.
- Create (OTGC op 1) takes an optional group name. The admin's alias is its board's public
  name (`ot_public_v1`), or "Admin" if none is set.
- QR admission frames carry the joiner's public name (104 to 137 bytes, domain
  "Admission v2"); the admin board uses it as the new member's alias, or "Member N" when it
  is missing, unusable or already taken.
- End Group (OTGC op 9, admin board only) signs and keeps a last roster version with the
  "ended" flag. A board that accepts it holds the group as ended: later rosters are
  refused, Read Roster reports state 3. Stop trust on an ended group wipes the pair keys.
- Stored roster record `OTR2` (1,123 bytes); an `OTR1` record from an older image is
  expanded on read; the board's storage admits the old size (`f5_pairing_nvs_tests`, 44
  groups). D-163 planning total 12,788 of 16,128 entries.
- Shared Android protocol module reads format 2 and encodes Create with a name and End
  Group. The Group tab screens are unchanged.
- Host: `group_roster_tests` (27 groups), `durable_group_roster_tests` (15),
  `companion_group_owner_tests` (27 cases), `group_qr_invite_tests` (10), storage budget and
  dispatcher tests; Android protocol tests; three Heltec builds with 0 warnings.
- Follows: delivering the ended roster to members with resend and "Ending, reached 3 of 5"
  (D-231, an F8 follow-up on the group pair channel), the app screens, and the bench
  (`Portfolio/playbooks/F8-GROUP-JOIN-SESSION.md` steps N1 to N7).
### OT-0357 Direct conversations: text on the board radio (F9)

V1 requirement 5; checklist F9, A6; issue #100. D-059 part 2 (direct pairs renew their keys by
themselves after a restart), D-230, D-232 (Link Test boards without a "Pair two boards" pair).

- New `DirectConversationRadio` (companion component, host-tested): one accepted conversation on
  the radio at a time. It opens that conversation's F5 rekey over the conversation's own D-163
  scope, renews the keys by itself after Finish and after every restart, activates the traffic
  generation in the consent owner and runs one `DirectTextSession` on the fresh lease. Trust stays
  where it was: the rekey verifies the scope's D-112 record and every frame, the consent owner
  alone grants traffic, the text session checks both again for every frame.
- Pacing as the retained-pair messaging owner: a START twice 1 s apart, then every 4-5 s while the
  attempt lasts; a new attempt every 65 s; after two unanswered attempts another accepted
  conversation gets the radio. A peer's START for another conversation switches over only while
  the current one is idle, at most every 5 s, and only to the conversation whose own verified
  rekey scope matches the frame.
- Packet lanes: in the shared pairing storage, owned by the conversation scope, claimed and
  retired through the consent owner (activate, end, block). A new read-only check,
  `packet_owner_absent`, lets a conversation seed its first key only when no packet record names
  it (the whole-board check would refuse the second conversation).
- Phone (OTDC): Send now queues one text on the live conversation (busy while one is in flight;
  stale for an old generation). Ops 12 and 13 become the phone's polls, as F8's group chat: Received
  returns the first text after the phone's cursor (the board's receive serial; busy when nothing is
  new), Delivery returns the phase of one sent message (queued, delivered, failed). The board keeps
  up to 8 texts until the phone has them; when full, further DATA is refused and the sender's
  delivery fails. Codec, shared vectors and the app model (`V1DirectConversations`) updated.
- Radio loop (Link Test only): receive order join, group messages, direct chats, then F5 or
  pairing; direct frames one at a time into an empty queue, never during first pairing or a QR
  join, after group messages, and only while the exact queued copy is still current at launch.
- Board identity: a live chat's rekey holds it; group signing goes through that live copy (as it
  does through the retained-pair messaging owner), and any pairing attempt first stops the chat.
- Host: a new group pairs board A over a real direct scope and native packet storage with board B,
  then without any further step: keys renewed by themselves, text both ways with delivery,
  cursor polls, B restarts and both renew again into a new generation, the peer goes away and the
  send ends failed, End stops the chat and frees the identity and the lanes.
- Bench still needs app task 6 ("Start a chat" / "Enter code" and the chat screen).

### OT-0266b MeshTrail Repeater: relay over protected frames (host candidate)

Issue #281. No hardware, nothing transmits; the P1-Pro image is unchanged and still refuses.

- Relay envelope v1 (`relay_envelope.hpp/.cpp`): the unchanged Packet-v1 frame plus the sender's
  64-byte identity signature over the exact bytes and the group. A full F8 DATA frame becomes
  232 bytes, an ACK 137; every envelope fits 255 bytes and stays under a 400 ms dwell at SF7/BW125.
- `ProtectedRelayAdapter`: keyless header parse, epoch, roster membership, relay permission, then
  the signature, into `VerifiedForwardingMetadata` for the existing forwarder. The Repeater holds
  only public roster keys. Fragments of one message stay distinct; an exact retry is relayed again
  after the duplicate window.
- Host: `protected_relay_adapter_tests` (13 groups, header cross-checked with the Packet-v1 codec;
  two mutations caught). `repeater_power_session.py relay-budget`: airtime from the datasheet formula
  (matches the US915 review's figures) and 12 planning cases; the power tests now run in CI.
- Owner decision pending: which relay authority (recommended: sender signature).
  [Design](protocol/REPEATER_RELAY_ENVELOPE_V1.md)

### OT-0360 Wio Tracker L1 Pro radio-off build target

Issue #344 (Wio port, D-045; not V1, D-123; no-hardware work, D-234).

- The Wio Tracker L1 Pro is a Nordic nRF52840 board (Seeed wiki, schematic Rev v1.3), so the ESP-IDF Heltec
  application does not carry over. New build-only target `firmware/targets/wio_tracker_l1_radio_off` on the
  same pinned PlatformIO/Seeed nRF52 platform as the SenseCAP P1-Pro target.
- It compiles, unchanged, the 41 shared component sources of the Heltec V4 default build (a host test keeps
  the lists equal), with its own board definition and Arduino variant: an identity pin map, and a pin map
  traced from Seeed's schematic. The Seeed XIAO variant was not reused: its start-up drives pins that are
  the GNSS line, OLED SDA and LoRa SCK on the Wio.
- Radio off: `initVariant()` holds the SX1262 reset line low before `setup()`; the SoftDevice is never
  enabled, so Bluetooth is off. USB serial prints a boot line, a shared-code self-check (device-name codec
  round trip) and a heartbeat. Upload is refused.
- Build: 48,828 bytes flash, 7,604 bytes static RAM; two builds from empty build folders gave
  identical ELF and HEX; only the 7 newlib stub link warnings the P1-Pro target also has.
- Host: `wio_l1_board_tests.cpp` and `wio_tracker_l1_target_tests.py` pass and are registered in
  `tools/Test-Host.ps1`. Review fixes: neutral technical identifiers (no product name in board, variant,
  namespace or function names), and the heartbeat also checks the reset pin is still an output.
  Not flashed; the unit's SKU and PCB revision are unconfirmed.

### OT-0356 Group chat in Messages (I-144 task 5, F8 member messages)

Task 5 of the approved MeshTrail V1 app description (`Portfolio/requirements/MESHTRAIL-V1-APP.md`,
Appendix D; D-221 Q-1, Q-3, Q-8), on the F8 board commands from PR #340 (OTGC 10 Send Group Text,
11 Read Group Messages, 12 Group Delivery). Also I-151.

- The phone asks, the board doesn't push: once the device reports a group, the app asks every
  5 seconds for the next received text (Read Group Messages after the last serial it has) and, while
  a sent text is under 90 seconds old and not settled, for its delivery counts. A changed boot token
  means the board restarted: the app reads its kept texts from the start of that boot. The app reads
  the device's groups once after each connection so the conversation can show.
- Messages lists one conversation per group the device holds (when its software has group
  messages; an ordinary build answers "unavailable" and nothing shows), with the last message, time
  and unread count. The conversation shows each text with the sender as the Group tab names
  members ("Administrator", "Member 2"), the time, and for sent texts the delivery the board reports
  ("Delivered to all 2", "Delivered to 1 of 2, still sending", "Not delivered", "1 member has no pair
  yet"). A line at the top says who texts reach today: the administrator reaches each joined member,
  a member reaches the administrator only (member-to-member pairs don't exist yet).
- Sending: the box (80 bytes, counter "n/80") and Send, and the quick-message chips, which go to the
  group as text. A send is never repeated by itself; if the board doesn't answer, the conversation
  says so. "Not sent" notices for a board without the member list yet (a joiner before the roster
  arrives) or a refused text.
- A received "Need assistance" in a group shows the red banner on every tab and opens that group's
  conversation; group texts count for the unread dot; each new group text posts one notification
  titled with the group name ("Member 2: …", text off the lock screen), tapping it opens that group.
- The Group tab has **Open group chat** on each group card when the device has group messages.
- Group texts are kept in the phone's memory while the app runs (across reconnects), not in a
  file: an app restart starts the conversation again with what the board still keeps (its last 16
  received texts). Those kept texts are shown without notifications; texts after a board restart
  are new and notified.
- I-151: the three "Location sharing" lines are labelled apart: "Group rule: location sharing
  preferred" on a group card, "New group's location rule" above the Create choices, and "This
  device: not sharing its location" in the Device status.

### OT-0262a MeshTrail Console: messages over the local link

Not V1; issue #345. Windows simulator only, no board or panel used.

- The five Console host commits move onto main unchanged in content.
- The Console's serial link model now carries companion profile 5 group member
  messages (OTGC 10 to 12) and direct conversations (OTDC v1), behind two
  negotiated feature bits: messages (8) and conversation consent (16). Records
  carry the link session; Tracker events use exchange numbers from 0x80000000.
  Group setup stays on the phone.
- New shared fixture `tests/fixtures/companion_group_messages_v1.tsv` (39 rows),
  written by `tools/companion_group_message_vectors.py` and checked by the
  firmware codec (`companion_group_messages_vectors_tests`) and the Console codec.
  Direct records use the existing OTDC fixture.
- Receive budget: noise at most 1,024 bytes a second, all input at most 16,384.
  The earlier 1,024-byte cap on all input dropped the link during ordinary chat
  reading at 115,200 baud; with it restored three new host groups fail.
- A conversation client matches results to requests, follows group delivery
  counts, restarts reading after a board restart, applies direct events by
  generation, never resends and shows lost requests as unknown. The screens show
  one delivery line from the Tracker's answer.
- Host: Core 59 groups, WPF 25 of 25, Windows bridge 23, IPC 11, shell passed.
- Open: owner approval of the link and trust policy, board revisions, the
  Tracker-side serial link in firmware, and a board push path for direct events.

### OT-0237e F12 security checks: a lost group lane record is refused

V1 checklist F12 (counters, key retirement, admission); issue #88. Host and target-build work only;
the board checks stay on the bench list.

- **Gap found.** The F8 group pair lanes (`ot_group_lane`, PR #340) read a missing record as a
  first use. With the pair keys kept (D-179), a lost send record would restart its counter at 1
  under the same key (a nonce used twice), and a lost receive record would restart its replay
  floor at 0. F5 board pairs and F9 direct chats start new keys only on blank lanes; the F8
  lanes, kept across restarts, had no check for a lost record.
- **Fix.** Once a pair's four lanes have started, the board marks that pair in its key record
  (`ot_group_pair`, entry flag 2; 1 means keys only), before any frame is sent. The mark is in the
  same NVS record as the keys, so they are kept or lost together. A marked pair whose lane
  records are missing, one or all four, is refused: the link stays closed and counts a storage
  error; Stop Trust and a new join recover it. Before the mark (the first open), lanes start in a
  fixed order, so a blank lane before a started one is refused too. Pairs kept before this change
  are marked at their next open. Same record sizes, no new keys, no D-163 change. Firmware older
  than this reads a marked record as damaged (fails closed).
- **Cut writes.** Each counter or replay slot is written in two steps, the commit marker last. A
  slot whose marker was never written now reads as erased: nothing was issued or accepted from it.
  A cut first start resumes, and a cut later reservation keeps the previous lease, instead of
  closing the link for good.
- Not covered: restoring an older complete flash image (no anti-rollback; flash encryption is off,
  D-179).
- Host: `group_member_messages_tests` 12 groups (was 9): a new pair opens; first starts cut at each
  lane, after the erase or between the two writes, resume; any one or all four records lost after
  the mark are refused; a later reservation cut between its writes keeps counting from the
  committed lease; a lost lane (one or all four) stops the admin's pair with no frame sent;
  nothing is sent while the mark cannot be written; a pre-F12 pair is marked at its next open.
  `group_qr_pair_keys_tests` 5 groups (was 4): the mark, its restart, a cut write, an unknown flag
  value, and Stop Trust taking the mark with the keys.

### OT-0361 Radio region plans for every region the app offers (I-155)

Issue #343. D-220 (the app offers all twelve regions), D-135 (silent outside the US bench profile),
D-079 (US915 grant), I-012 (technical review before any transmission).

- New header-only table `region_radio_plan.hpp`: one row per region of the shared catalog with the
  regulatory band, the LoRa Alliance RP002-1.0.5 default channels, and the power, duty-cycle, dwell
  and LBT limits read in each regulator's own document. Rows whose limits could not be confirmed are
  marked unverified (RU864) or per country (AS923-1 to -4); CN470 is marked metering only.
- Board coverage is a separate record. The Heltec V4 high-power model (863-928 MHz) does not cover
  EU433 or CN470, and those two are marked as outside the board's band.
- A compile-time check refuses any row other than US915 that transmits, and a US915 row that does not
  match the unchanged 925.1 MHz bench profile. Nothing selects a profile from the table; no
  transmission setting changed.
- Host: 6 groups, including equality with the region catalog and with the bench target's D-079 grant
  for every region id. Sources and the open review and bench points: [radio regions](firmware/RADIO_REGIONS.md).

### OT-0355 Direct conversations: pairing on the board radio (F9)

V1 requirement 5; checklist F9, A6; issue #100. D-230 (a chat starts with a code one phone shows and
the other enters) and D-232 (direct chats only on a board without a "Pair two boards" pair).

- The board now answers the app's direct-chat commands in Link Test builds: the dispatcher gets
  the direct command owner from OT-0354.
- Entering the code reserves the conversation's storage slot at once; accept uses exactly that slot.
  A board with eight conversations refuses at the code step, before any radio work.
- The pairing runs in the existing board pairing runtime, in a direct mode: the same radio exchange,
  board review on the screen and button press, in the conversation's own storage scope, with the
  direct frame version. It ends idle, publishes no board-pair result and never starts the
  retained-pair messaging. The verified result is kept for the phone's Finish after the session
  closes; until the phone cancels, the board keeps answering the other board's repeats.
- D-232: a new chat is refused while the board has a retained board pair (its messaging owns the
  radio and identity), and once a board pair finished pairing in this boot.
- Storage: the direct scope now has the live completion record of its pairing (generation 0,
  store 11), inside the fixed 47-record cap per conversation that D-163 models; it was missing,
  so no direct pairing could have run on the board's storage.
- Host: a new group pairs board A over a real direct scope (fake NVS) with board B, checks the
  live completion record is peer-confirmed in that scope and that End clears it; the owner groups
  cover the reserved slot. Text and rekeys of a ready conversation are the next step: until then a
  conversation reaches Accepted, not Ready, and Send answers unavailable.
- Bench needs app task 6 ("Start a chat" / "Enter code"): no app screen sends these commands yet.

### OT-0354 Board command owner for direct conversations (F9)

V1 requirement 5 (conversations outside a group); checklist F9, A6; issue #100. A chat starts
with a short code one phone shows and the other enters (D-230, which replaces the Nearby people
request of D-221 Q-6 for V1; design in `docs/security/DIRECT_CONVERSATIONS_V1.md`).

- Check first: the consent owner, D-163 storage, direct pairing, scoped text and the OTDC
  codec and dispatcher route are on main (#304, #313), but the board passes no direct
  backend to the dispatcher, so every OTDC command answers unavailable.
- New `ConfigurationDirectOwner` (`firmware/components/companion`): the board side of the
  OTDC commands. Each command must come from the live protected attachment within the
  admission lifetime. Begin opens one invitation request with the phone's role and code on
  the live Bluetooth link. Review reports the peer the authenticated attempt reached (busy
  until then; a blocked peer ends the attempt without a prompt). Accept and finish act only
  for exactly that reviewed peer and scope. Read reports empty, waiting for the other person,
  accepted, ready (only with a live traffic grant) or ending; read-blocked lists the block
  list. End, block (also an unwanted invitation, I-105) and unblock go to the consent owner.
  Send answers unavailable until the board radio route exists.
- `DirectConversationOwner` gains a review step and read-only views of its slots and block list.
- Host: `companion_direct_owner_tests` (9 groups) in the native security part; every result
  it returns is checked against the OTDC encoder. Three deliberate breaks (accepting a
  different peer, reporting ready without a grant, skipping the attachment check) each fail a
  group.
- Not on the board yet: the board composition (direct pairing and text over the Link Test
  radio, received and delivery events to the phone) follows once the multi-peer messaging
  path is settled with F8.
### OT-0353 Group member messages on the board (F8)

Group texts now go from board to board over the group's pairs (Link Test builds only, D-170 b).
The only pairs so far are the QR-joined ones (D-179). So the admin's text reaches every joined
member, a member's text reaches the admin, and the sender is told how many members have no pair
yet. Member-to-member texts wait for introduced pairs. There is no relaying.

- **Link.** Each pair is the F5 Packet-v1 engine, unchanged, over the pair's kept Noise XK keys.
  Lane keys come from HKDF with the join transaction as salt and the group, both identities, the
  epoch and the direction in the info.
- **Counters and replay.** Kept in `ot_group_lane`: durable leases of 16 for sending, and durable
  floors for receiving. A restart never reuses a counter and refuses an old frame.
- **Roster to the joiner.** The joiner held no roster after the join. The admin now sends its
  signed roster in acknowledged pieces, and the joiner's roster owner checks it before keeping it.
  The joiner's phone then reads the group with Read Roster.
- **Phone.** OTGC 10 Send Group Text, 11 Read Group Messages, 12 Group Delivery.
- **Storage.** The D-163 model rises by 327 entries to 12,768 of 16,128 (`ot_group_num` and
  `ot_group_rx` now counted); layout and limit unchanged.
- **Tests.** Host: `group_member_messages_tests` (9 groups, real libsodium),
  `companion_group_owner_tests` (24 cases), the storage inventory and target admission. Bench steps
  M1 to M9 are in the owner's F8 playbook; texts need the app's group chat (task 5).

## 2026-11-30

### OT-0352 Group: names, joining under the location rule, leave and delete, where people are (I-144 task 4)

Task 4 of the approved MeshTrail V1 app description (`Portfolio/requirements/MESHTRAIL-V1-APP.md`,
Appendix D; requirement 6; D-221 Q-4, Q-5, Q-6b, Q-7; D-229).

- Check first (Q-4): the device keeps no group name. Create carries only the location rule, the
  signed roster has no name field, and a joining device does not keep the invitation's label. Its
  members are listed as "Admin", "Member 2" and so on, not by public name, and there is no command
  that ends a group for everyone. The owner chose to build now with an interim (D-229); the three
  device changes are listed as firmware work.
- Group names: **Create group** asks for a group name (up to 40 characters, and no more than the
  47 bytes an invitation label carries). The phone keeps it with the group and sends it as the
  invitation label; a joining phone keeps the label of the invitation it accepted. Groups show it
  instead of "Group 3fa2…"; a group with no name on this phone shows "MeshTrail group". Stored in
  `v1-group-names` (app-private, outside backups): the name and whether this phone's device
  created the group.
- Members: "Members (n of 6)", the administrator as "Administrator" ("You · Administrator" on the
  phone that created the group) and the others as the device lists them. Only the administrator's
  phone shows **Invite someone**.
- Joining follows the location rule (requirement 6), as designed in `V1GroupScreens`: Off →
  **Join group**; Preferred → **Share and join** or **Join without sharing**; Required → **Agree to
  share**, then the phone must find its GPS position before **Join group** is enabled. Cancel never
  joins. After a join with sharing chosen, sharing starts by itself once the group shows on the
  device.
- Leave and delete (Q-7): **Leave group** for a member and **Delete group** for the administrator
  replace **Stop trusting**. Both remove the group from this device; the delete dialog says the
  other members keep it until they leave (D-229). A removed group shows "Removed from this device."
- Where people are (Q-6b): a list per member with distance and direction from the phone ("1.1 km
  north · 2 min ago"), worked out on the phone from its own GPS, which is read only while the list
  is shown and never sent to the device. No coordinates and no map. Without phone location the
  list shows how old each location is and offers **Allow phone location**.
- The invitation shows a countdown ("2:41 left") and says when it has expired. The tab reads the
  device's groups by itself when it opens, when the device connects and when a join finishes. The
  invite code box is one line, so a pasted code no longer grows taller than a small screen.

### OT-0351 Messages: conversations, history, composer, notifications (I-144 task 3)

Task 3 of the approved MeshTrail V1 app description (`Portfolio/requirements/MESHTRAIL-V1-APP.md`,
Appendix D; D-219 rule 8, D-221 Q-1, Q-2, Q-3, Q-8).

- Conversations (Q-1): Messages is a list of conversations. V1 has one today, with the paired
  device ("Paired device"): its last message, time and an unread count. Tapping it opens the
  conversation. Group (task 5) and direct chats (task 6) join the same list later. **Nearby
  people** stays on the list; its screen no longer says "needs a device update".
- History: the whole conversation both ways, oldest first, with each message's time and, for sent
  messages, its delivery state (Waiting, Sent, Delivered, Failed in the warning colour, Delivery
  unconfirmed). Received quick statuses are now kept in the history too, so they survive a
  disconnect and an app restart. The saved file (`v1-text-outbox.bin`, encrypted, outside
  backups) moves to version 3, which adds the phone time of each message and the status of a
  received quick status; versions 1 and 2 are still read, and their messages show no time.
- Composer (D-219 rule 8): the box and **Send** stay at the bottom, above the keyboard; the tab
  bar steps aside while the keyboard is open. A counter shows the space used as the device counts
  it ("42/90"). The draft is kept per conversation, when going back to the list and across a
  rotation, using the existing draft store.
- Quick messages (Q-2): one-tap chips above the box (the built-in ones and the person's own, no
  duplicates); **Customize** opens the editor for up to 12 own messages.
- Need assistance (Q-3): a received "Need assistance" shows a red banner across the top of every
  tab, with **Open**, until the conversation is opened; in the history and in the list it uses the
  new warning colour (the theme now has one).
- Notifications (Q-8): one per newly received message or quick status, posted by the
  connected-device service: the sender ("Paired device") and the text in the notification shade;
  the lock screen shows only "New message" or "Urgent message". "Need assistance" uses its own
  high-importance channel. Tapping one opens the conversation. None is posted while the
  conversation is open on screen, or without notification permission. A dot on the Messages tab
  marks unread messages; the app remembers only the number of the last message seen
  (`v1-conversation-read`, admitted in the release check).
- English text stays in the code like the rest of these screens: string resources need all nine
  translations (lint MissingTranslation) and D-211 keeps the app English-only before V1.

Checks (offline, Windows): `:app:testDebugUnitTest` 937 tests, 0 failures (913 before). New
`V1MessagesUiTest`: list with unread count and the read mark, Need assistance banner on every tab
and the unread dot until the conversation is opened, composer counter and Send, one-tap chips,
draft kept per conversation, no-conversation text, tab bar hidden with the keyboard open, box and
Send and the newest message visible in a window shortened by the keyboard (360 x 330 dp), a tapped
notification opening the conversation, notifications posted (text private, lock-screen wording,
high-importance channel for Need assistance) and not posted while the conversation is open or
without permission. New `V1ConversationRulesTest` (unread, banner, times, counter, notification
wording); `V1TextOutboxTest` (times, statuses, heard once) and `V1TextOutboxSnapshotCodecTest`
(versions 1 and 2 still read, version 3 round trip, bad status entries refused);
`BleCompanionRuntimeTest` keeps a received Need assistance in the history across a restart.
`V1ScreenSizeMatrixTest` now also walks the conversation and the quick-message editor on all
seven sizes. Tests that pinned the old one-page Messages were updated. `:app:lintDebug` and
`:app:lintRelease`: no findings; `:app:compileV1TestKotlin` built;
`tests/host/android_release_admission_tests.py` passed (23 groups, the read mark admitted).
Not yet checked on the phones or an emulator.

### OT-0350 Turning the phone keeps the board link (I-150)

Bench run 3 (2026-11-30, steps L4-L7, Note20, app `6e1b6222`, I-150): every time the phone
turned between upright and sideways, the app closed its own Bluetooth link to the board
(`BluetoothGatt cancelOpen()`, then `clientDisconnect` by the app, no crash) and reconnected
6-7 s later. The new connection had a new session number, so Device settings closed and the
Device tab showed.

Cause: when the app reconnects to the saved board by itself (OT-0344), the connected-device
service runs only while the screen is bound to it; it is not a started foreground service.
Turning the phone makes Android rebuild the Activity. The old Activity's stop unbound the
service and its close released the controller, so Android destroyed the service and with it
the Bluetooth session, and the rebuilt Activity started a new one.

The screen's controller (`TrailActivityController`) is now kept for the rebuilt Activity in a
`ViewModel` (`RetainedTrailController`), and `TrailAppLifecycleBinding` neither stops nor closes
it while Android is rebuilding the Activity for a configuration change. The binding, the
service and the board session therefore stay as they are, and Settings stays open by
itself (same session number). Going to the background or closing the app still lets go of the
binding exactly as before; a service the person started still keeps running.

Checks: `V1RotationKeepsBoardLinkTest` rebuilds the real `MainActivity` twice by a configuration
change in front of a stand-in service: one binding, never released, no service stop, no
disconnect, no new session, Settings still open. Two more cases check that leaving the
app (before and after a turn) still releases the binding once. On the old code both rotation
cases fail (`expected:<1> but was:<3>` bindings after two turns: a new session each turn); with
the change all three pass. Offline: `:protocol:test` (149 tests) and `:app:testDebugUnitTest`
(910 tests) passed with 0 failures, `:app:compileV1TestKotlin` built, and
`tools/check_repository_docs.py` passed. No new dependency (`ViewModel` was already used).
After merging main (`faa1e3be`, OT-0349 Settings page and OT-0351 Messages) the test opens
Settings; `:app:testDebugUnitTest` (940 tests) and `:protocol:test` (149) passed with 0 failures and
`:app:lintDebug` and `:app:lintRelease` found no issues.
No device or phone check yet: bench steps L4 and L7. Part of #116.

### OT-0349 Device tab, Settings, setup steps, regions and Help & support (I-144 task 2)

Task 2 of the approved MeshTrail V1 app description (`Portfolio/requirements/MESHTRAIL-V1-APP.md`,
Appendix D; decisions D-220 and D-221).

- Device tab (Q-11): the connected device, a short status (radio, GPS when the device has one,
  battery, last heard), **Settings**, **Help & support** and **Disconnect**. Removed from it: the
  quick-status buttons (Messages has them), the board's Share/Stop location buttons (V1 uses the
  phone's GPS, D-155), "Last device result", "Edit saved name or region" and "Prepare setup
  choices". Group locations move to the Group tab until task 4 redesigns them. Pair two devices stays
  until direct chats work (Q-6).
- Settings (Q-11): one page with *This device* (your name, name people nearby see and visibility,
  radio region, device clock, erase) and *This app* (language, build label). It opens from the
  Device tab and from the first-run page, works without a device for the app part, and stays open
  across rotation. The old session-bound Device settings view is gone.
- Setup (Q-5): every step shows "Step n of 5" and one main button. The app reads the device's
  saved name, region and profile by itself ("Try again" only if the device did not answer); no
  "Check saved" buttons in setup. Step 3 asks for one name; step 5 reuses it for people nearby and
  asks only about visibility.
- Regions (D-220): all twelve catalog regions with plain names (for example "Europe · 868 MHz
  (EU868)") in setup and Settings, and in the support report. A region without a radio profile in
  this firmware (all but US915, D-135) says the device stays silent until an update adds it.
- Help & support (Q-9, requirement 9): short help (pairing, the top strip, lost or replaced
  phone), app and device versions, the last connection support code, and one **Send a problem
  report** that opens an email to the Limited Underground support address (D-220) with the support report and the
  operation log as .txt files; **Save to file** writes both into one .txt for cloud upload. The
  support cache now counts both files against its eight-file limit.
- Removed the phone-local `v1-pending-setup` draft store with "Prepare setup choices"; the release
  admission check now admits one store fewer, and the private-pilot policy records it. Erase
  wording no longer mentions offline maps.

Checks (offline, Windows): `:app:testDebugUnitTest` 908 tests, 0 failures (902 before; the
removed setup-draft tests went with the feature). New `V1DeviceTabAndSettingsUiTest`: the Device
tab shows status only, group locations on the Group tab, Settings with both parts (also without a
device and from the first-run page), erase reviewed from Settings, setup steps 3 to 5 (automatic
read, one button, all twelve regions, one name reused), Help & support content and the report
flow. `V1SupportShareFailureTest` checks the problem report intent (to the support address, two
files, read-only grant) and `V1SupportShareRetentionTest` the two-file cache limit. Tests that
pinned the old Device settings route, "App settings" on the Device tab and the old region copy were
updated. `:app:lintDebug` and `:app:lintRelease`: no findings; `:app:compileV1TestKotlin` built;
`tests/host/android_release_admission_tests.py` passed (23 groups). Local pictures drawn with
Robolectric for the owner, not committed. Not yet checked on the phones or an emulator.

### OT-0348 Keep received texts after the link drops

Bench rerun 2 (2026-11-30, step 3d, I-148): "Late 8" reached board B and the S24 while
they were connected (B sent the ACK and the Note20 showed Delivered), but the S24 showed
nothing because Messages was opened 11 s after the link dropped. Cause: the screen showed a
received text only while a live recipient was connected (`BleCompanionRuntime.textState()`),
and a dropped link cleared it (`V1TextConversation.retire()`).

The app now saves each received text in the same private, encrypted outbox file as the
waiting messages (`v1-text-outbox.bin`, app storage outside Android backups, never sent
anywhere). Messages shows one list in order, both ways: received texts marked Received and
sent texts with their last state, after the link drops and after an app restart. A text the
board delivers again (same message id and counter) is shown once. The app keeps the newest
20 received texts and the newest 20 sent texts. The file format moves to version 2; a
version 1 file from the previous app is still read. Time stamps and the conversation list
(MESHTRAIL-V1-APP gap 1) are not part of this change.

Checks: `BleCompanionRuntimeTest.receivedTextStaysInTheConversationAfterDisconnectAndRestart`
(failed before the fix: `expected:<Late 8> but was:<null>` after the disconnect);
`V1TextOutboxTest` gains 2 tests (restart, shown once, 20-text bound, recipient change,
storage failure); `V1TextOutboxSnapshotCodecTest` gains a version 1 read and the received
list limits; `V1QuickStatusUiTest` gains the saved list shown with no device connected.
`:protocol:test :app:testDebugUnitTest :app:compileV1TestKotlin` passed offline. Not yet
checked on the phones. Part of #116.

### OT-0347 App frame and look (I-144 task 1)

The owner approved the MeshTrail V1 app description (`Portfolio/requirements/MESHTRAIL-V1-APP.md`,
decisions D-219 to D-221) and asked for its task 1 once the layout fixes (OT-0345) landed.

- Bars (D-219 O5, G8): the app no longer hides Android's status and navigation bars. It draws
  edge to edge and the whole app keeps clear of the bars, a camera cut-out and the keyboard
  (`WindowInsets.safeDrawing`). Back and Home are always reachable with 3-button navigation.
  The MeshTrail strip drops its own clock, which Android's bar now shows.
- Navigation and width (G6): bottom bar under 600 dp wide, side rail from 600 dp, by window
  width rather than orientation, so the keyboard never switches it. Content is one centred
  column of at most 600 dp (also Device settings and the Erase confirmation). The unused
  width-over-height rule (`V1AppLayoutPolicy`) is removed.
- Tab icons (G10): drawn speech-bubble, two-people and device icons replace the letters
  M, G, D; the label names each tab for screen readers. The three `nav_*_short` strings are
  removed from all eleven language files.
- Status strip (G11, Q-9, Q-12): icons that are off use 70% of the muted colour (about 6:1
  against the background instead of about 3:1). The "Board snapshot collected" line is gone;
  "Device status updated ... ago" shows only after two 30 s refreshes were missed. A device
  that reports no GPS (`UNAVAILABLE`) shows no GPS icon.
- Screen on (Q-13): the activity no longer sets `FLAG_KEEP_SCREEN_ON`. The screen stays on only
  while the phone is being approved, while two devices pair and during a group invite or join
  check (`V1KeepScreenOnWhile`, the view's `keepScreenOn`, counted per view, no wake lock).
- Wording (Q-9): "device" instead of "board" in pairing, group and erase texts; no roster
  version on group cards; no support codes on the connection cards (the operation log still
  records each diagnostic); the device status run-on line is one item per line.
- Icon (Q-10): an adaptive launcher icon with the Linked Route symbol (D-092 artwork colours
  `#071711`, `#F2F2EE`, `#46EDAE`) inside the safe zone, a one-colour layer for Android 13 themed
  icons, and a white status-bar icon for the background-connection notification. It replaces
  the old "U" square (D-182). The owner sees the icon before merge.

Checks (offline, Windows): `:app:testDebugUnitTest` 902 tests, 0 failures (898 before; new
`V1AppFrameUiTest` checks tab names without letter icons, the bar on an upright phone, the rail
from 600 dp, one 600 dp centred column at 1000 dp and the screen kept on only while the phone is
approved; the shell, strip-age, wording, roster, support-code, settings-scroll and screen-on
policy tests were updated to the new behaviour). `:app:lintDebug` and `:app:lintRelease` passed
with no findings and `:app:compileV1TestKotlin` built (its connection-log screen also shows the
bars now). Protocol code is unchanged. Local pictures of the icon and frame were drawn with
Robolectric for the owner and not committed. Not yet checked on the phones or an emulator.

### OT-0346 Group Create stack overflow on the groups build (I-149)

Bench rerun 2 (2026-11-30, main `de24856b`): on the groups test image (profile 5, Link Test
off) board A stopped with "A stack overflow in task main" when the Note20 created a group with
Location sharing Preferred, and restarted. The main-task free stack had fallen 4,360 to 2,280
to 1,656 bytes during connect and Refresh groups. That build gave the main task 8,192 bytes;
the Link Test and evaluation builds already give it 24,576.

Cause, from a build of the same image with GCC's per-function stack report
(`-fstack-usage -fcallgraph-info=su`, local only): every phone command runs on the main task,
and Create needs about 4.4 KB just to reach the group code (`app_main` 1,088, configuration
service 608, dispatcher 1,504, group owner 384, create 576 bytes) and then either signs the new
roster (board signer 752, identity wrapper 944, Ed25519 about 2 KB: about 4.2 KB more) or writes
it (roster open 1,648, storage commit 1,504, NVS about 0.8 KB: about 4 KB more). Both branches
pass 8 KB.

Fix: the storage commit readback (1.4 KB) moves to one buffer used only under the storage
lock, and the roster owner resets its working roster and roster state in place instead of through a temporary; the
ordinary build's main task gets 16,384 bytes, and the target's CMake refuses any build below
16,384 (as it already refuses Link Test below 24,576). After the fix the report gives roster open 208 bytes
(was 1,648), roster decode 256 (was 704) and storage commit 64 (was 1,504), so the write side of
Create needs about 1.1 KB instead of about 4 KB. The deepest Create path is now the signing
side, about 8.7 KB, leaving about 7.5 KB of the 16,384. Each phone command now logs `command kind=<n> app_stack minimum_free_bytes=<n>` so a
bench log shows which command used the headroom.

Location rule: it is part of the signed roster, which is written in one storage step, so a
crash leaves either no group or the group with the rule that was asked for. The board's storage
is encrypted, so the rule kept on board A could not be read from the saved copy. The phone's
"Create a group" choice starts at Off each time the screen opens, which may be what was seen
after the restart; the next bench run checks the group card itself.

Checks: `companion_group_owner_tests` gains a case that stops Create at every catalog and roster
write (before and after commit) and after the roster is kept, and checks after a restart that
the group is either absent or has Preferred (21 cases pass; the case also passes on the old
code, since Create was already all-or-nothing). `heltec_v4_ble_stack_config_tests` pins 16,384
and the new guard (fails on the old 8,192). Also run: `security_current_source_ci.py --part native` (75 suites, 695
commands, 1,367 source pins, passed), `heltec_v4_bench_target_tests.py` (29 groups),
`durable_group_roster_tests` (12 groups), `f5_pairing_nvs_tests.py` (40 groups) and
`ble_startup_diagnostics_tests.py`. The groups image (Link Test off, ESP-IDF 6.0.2, offline,
Build-Bench1 recipe) built from `15581c62` with 0 warnings: 722,288 bytes, app offset
0x10000, main task 16,384 bytes. Not yet checked on a board.

### OT-0345 Screens scroll and typed text survives rotation (layout G1-G3)

On 2026-11-30 the owner accepted the app layout research
(`Portfolio/requirements/MESHTRAIL-APP-LAYOUT.md`, decision D-219): phones designed at
360 dp and still working at 320 dp, both orientations, 200% font usable and 100-130% looking
right. Its recommendation O7 asked for gaps G1, G2 and G3 as one app task (I-145, I-146).

- G1: Device settings and the Erase confirmation now scroll, with their buttons at the bottom
  when there is room. Before, at 320 dp, at 130% or 200% font and on every sideways phone,
  "Back to device" or "Cancel" had no room at all and could not be reached. The group
  confirmation dialogs (stop trusting, join, remove a member, leave or delete, change the
  location rule) now scroll their text. The new size test also found that "Save profile" on the Device tab was squeezed
  to 7 dp wide at 200% font; its two buttons now wrap onto two lines. Other screens (Messages,
  Group, Device, Help & support, setup, pairing, Nearby people, language list) already scrolled.
- G2: rotating the phone keeps the Messages "Write a message" text and keeps Device settings
  open (Android saved state; the Device settings view only reopens for the same live
  connection). The pairing step and its 6-digit code and a group invite code being typed are
  one-time codes, so they are kept in memory only, across a rotation (`RotationOnlyState.kt`),
  and never put in Android's saved-state bundle, which can outlive the app process. Leaving the
  screen, or the app process ending, still forgets them, as before. The per-conversation draft
  store in `V1AppNavigation.kt` stays unused: the Messages screen has one composer, not
  conversations; it fits the later conversation screens (I-144).
- G3: `V1ScreenSizeMatrixTest` opens Messages, Group, Device, Help & support, Device settings,
  the Erase confirmation and setup start at 320x568 dp (font 1.0 and 2.0), 360x640 dp (1.0, 1.3,
  2.0) and 640x360 dp (1.0, 2.0). Every button and control must scroll into view, sit inside the
  window, not be clipped by its container and show its label whole. `V1RotationRetentionTest`
  checks each text box above: saved-state values with Google's `StateRestorationTester`, the
  one-time codes with a real Activity rebuild in landscape, plus checks that the codes are not in
  the saved-state bundle and are still forgotten when the person leaves the Device tab.

Checks: on the original code 11 of the 21 new tests fail (all five rotation checks; Device
settings and Erase buttons unreachable at 320 dp, 130% and 200% font and in every landscape case;
"Save profile" squeezed at 200%); with the change all 21 pass. `AndroidPairingPresentationTest`, which pinned the old
non-scrolling Device settings layout, now checks the scrolling full-screen route. Offline:
`:protocol:test` (149 tests) and `:app:testDebugUnitTest` (898 tests) passed with 0 failures,
`:app:compileV1TestKotlin` built, and `tools/check_repository_docs.py` passed. No new
dependency; Robolectric and Compose UI test were already in the project. Host geometry only:
no screenshots, emulator or phone check yet.

### OT-0344 Reconnect to the saved board without a force-stop

Owner report (2026-11-30): on both phones the app often stayed "not connected" or on
"Couldn't connect to the device", and only a force-stop and reopen brought the board back.
The owner asked that the app reconnect by itself in every case. Causes found in the code:

- The connection runtime (`BleCompanionRuntime`) treated most saved-board failures as
  final. A step timeout while the board was still starting, a failed protected check on the
  reconnect after a board restart, a connection Android could not set up
  (`GATT_PLATFORM_FAILURE`) or a failed scan ended in `Failed` with nothing scheduled
  (`failAndRelease`, `finishAuthorizationTransportFailure`, `handleConnectionFailure`). A board
  not found when the app opened ended in `Idle` (`onReturningOwnerScanEvent`, the I-141 limit).
- A running background connection service kept that final state. Coming back to the app only
  showed it again; only a new app process made a fresh connection owner and a fresh search.
- "Scan again" after most of these failures switched to Add Device, which never shows a board
  that is already paired.

The runtime now retries the saved (paired) board by itself while the app is on screen: after
5 s, 10 s, 20 s, then every 30 s, each time with the same short saved-board search and the same
protected board check as opening the app. It tries at once when the app comes back on screen or
Bluetooth is turned on, and does no new scans while no screen is open (the existing reconnect
after a dropped link is unchanged). On a saved-board failure the button reads "Try again now"
and searches the saved board. These are not retried and stay on screen as before: the pairing
was removed or rejected, Nearby devices permission was lost, the board refused this phone, two
saved boards answered, the board firmware is too old, or the person tapped Stop reconnecting.
First use (no saved recipient and no saved board found in this run) stays the explicit Add
Device. No security check changed: a retry never pairs, never asks for a PIN and never connects
to a board that is not already paired with the phone.

Checks: `BleCompanionRuntimeTest` gains 11 tests (retry after a negotiation timeout, link drop
then failed reconnect, background stop and immediate retry on return, bounded backoff, the
not-retried cases, first use and Add Device, board away at app open with a saved recipient,
Bluetooth on, Try again keeps the saved-board route, off unless enabled);
`ActivityServiceAttachmentTest` gains 2 (open app keeps retrying, running service retries when
the app returns). With the retry turned off in the runtime, 10 of the new tests fail.
Offline: `:protocol:test` (149 tests) and `:app:testDebugUnitTest` (877 tests) passed with 0
failures, `:app:compileV1TestKotlin` built, and `tools/check_repository_docs.py` passed. Not yet
checked on the phones and boards.

### OT-0343 Save a message while the saved board is away

In the 2026-11-30 bench rerun (step 10) board A was off from the moment the Note20
app opened. The Messages screen said "This connection can't send text messages yet"
and Send text stayed grey, so no message could wait for the board (I-141; requirement
A10). The saved recipient was not lost: the outbox keeps it on the phone after the
first authenticated session. The cause was in `TrailActivityController.onPortState`:
when the short saved-board search ended without finding the board, the screen let go
of the MeshTrail service, so it showed empty message state and had nowhere to save
a message. It now stays attached when the outbox holds a recipient learned in an
earlier authenticated session, so the message is saved as Waiting. Phones without
that recipient still return to first use as before. Saving sends nothing: a message
still goes out only through a live, authenticated session with the same board, and
a different board marks waiting messages Failed.

Checks: `ActivityServiceAttachmentTest` gains a cold-start, board-away test that fails
without the fix and a test that first use is unchanged; `BleCompanionRuntimeTest`
gains a test that a message saved before any session in a new app run is sent exactly
once at the next session. `:protocol:test` (149 tests) and `:app:testDebugUnitTest`
(865 tests) passed offline with 0 failures; `tools/check_repository_docs.py` passed.
Not yet rechecked on the boards and phones.

### OT-0312 F5 START repeats and app reopen in the F7 bench build

Two findings from the 2026-11-30 bench rerun. I-140: each board sent its rekey START
only twice right after boot. When board B started first and A 30 s later, B had
already gone quiet, and B ignores A's equal-epoch START because B wins the tie, so
no session formed. A START now repeats every 4-5 s (random spread from the board's
secure random source, so two boards that collide drift apart), at most 12 sends,
only while the rekey attempt keeps it eligible. Later handshake frames keep two
sends. The rekey owner already answers an identical repeated START once.

I-142: the phone-text trial gave one OTY0 proof per radio lease, so an app that was
swiped away and reopened in the same board session timed out at the safety check.
The limit is now one proof per protected link and lease: a reopened app (a new link
of the same current owner) gets a fresh proof, the old link gets nothing, and peer
text already shown is not shown again. One outbound text per board arm still holds.

Checks: `f5_rekey_status_tests.cpp` gains "late peer and resent START, either order"
(real retained F5 pair; exactly one order needs the resend);
`companion_phone_text_trial_tests.cpp` gains the reopen cases;
`heltec_v4_bench_target_tests.py` gains a check of the repeat limits (29 groups).
Not yet checked on the boards.

### OT-0312 F7 bench exchange fits the F5 status session limit

The 2026-11-30 bench rerun showed both boards committing the new session and then
failing the exchange (`exchange unavailable phase=2`): the 120 s boot arm from D-212 was
passed to `F5StatusSession::start`, which accepts at most 60 s. The arm still covers the
rekey; after a commit the exchange and the phone clearance run for at most 60 s
(`kExchangeMaxMs`). `heltec_v4_bench_target_tests.py` gains a check that fails without
the clamp; all 28 target groups pass. Bench-checked with a build of this branch: one
text each way, each shown once, Delivered (#327).

### OT-0312 F7 bench record tool

The F7 phone Link Test build talks to the Debug app only when each phone holds a
private 227-byte record of the board pair's public values (`F7BenchPins.kt`).
Bench session 1 built them with a scratch script (I-135). That script is now
`tools/f7_bench_record.py`: it reads each board's saved `ot_state` and default NVS
dumps, decodes the retained pairing, identity, membership and F5 journal, checks the
two boards agree, predicts the next lease epoch (max(used A, used B) + 1, or
`--epoch`), and writes both records to a private folder outside the repository. It
prints no identity, group or seed value. Usage is in the
[bench target README](../firmware/targets/heltec_v4_bench/README.md#f7-phone-bench-records).

Checks: `tests/host/f7_bench_record_tests.py` (20 tests on synthetic NVS images in the
firmware's formats: record bytes, epoch prediction, each refusal, no values printed)
passed and runs in the `Test-Host.ps1` Python shard. On the same synthetic images the
tool and the bench-session script wrote identical records. No board or phone was used.

## 2026-11-28

### OT-0312 Bench session 1 fixes: Send text, saved-board reconnect, F7 bench timing

Bench session 1 (two Heltec V4 boards, Note20 and S24) showed three problems with the
F7 phone text build. The boards cleared both phones to send, but **Send text** never
enabled: `TrailActivityController.publishBluetooth()` rebuilt the screen state without
`textMessages`, `quickStatus` and `groupRoster`, so the screen always saw empty defaults
(this also blanked quick statuses and the group list). It now passes them through
unchanged; `ActivityServiceAttachmentTest` checks it and fails without the fix.
Opening the app waited the full 30 s scan before connecting to the saved board; the
saved-board scan now uses 5 s, the window periodic reconnect already used, with the
same single-candidate and fail-closed rules (Add Device keeps 30 s). For the bench
build the board arms 120 s per boot (was 60) and clears the phone for up to 90 s (was
30), on both the board and the app (owner decision D-212).

Checks: `:protocol:test` and `:app:testDebugUnitTest` (862 tests, 0 failures);
`tools/Test-Host.ps1 -SkipSecurityOperators -Shard SecurityNative` passed;
`tools/check_repository_docs.py` passed. Not yet rechecked on the boards and phones.

## 2026-11-26

### OT-0342 App languages framework (D-192)

The MeshTrail App can now be translated. English stays the base language;
Spanish, Italian, French, German, Croatian, Serbian (Latin and Cyrillic), Russian
and Ukrainian have their own string files. App settings on the Device tab has
a Language choice: System default or one of the ten languages, each shown in
its own name. Android 13 and later keep the choice as the phone's per-app
language; Android 12 and older follow the phone's language, so the app keeps
no language store of its own. The tab labels and App settings
text now come from string resources. All translations are unreviewed drafts
and say so at the top of each file. Lint fails on a missing translation, a
host test keeps the language list, files and review markers in step, and a
second host test fails if translated text is clipped or a tab label wraps on
a 360 dp phone. Play bundles no longer split by language, so the picker always
has every language. The rest of the screen text moves screen by screen; see
[LANGUAGES.md](../android/docs/LANGUAGES.md). Part of #323.

## 2026-11-25

### OT-0306 Show QR group join progress in the MeshTrail App

The Group tab now follows a QR group join while it runs. A new read-only
group command, Join Progress, reports the board's current step. The app turns
it into plain instructions: look at the device's screen and compare the IDs,
compare the 8-character code, wait for the other device, saving, joined,
cancelled, or failed. The app never shows the IDs or the code, which stay on
the boards. It asks every 2 seconds only while an invite is live or a join is
under way. A failed or lost read changes nothing on screen. Firmware and app
codec tests share the same byte vectors. All three Heltec builds passed. An
owner bench playbook for the full QR join follows. Part of #148.

## 2026-11-24

### OT-220 Run the core host tests as parallel CI shards

The Windows core host tests job ran every suite one after another and took
about 38 minutes. CI now runs it as five parallel jobs: Native, Python,
SecurityNative, SecurityPythonA and SecurityPythonB. `Test-Host.ps1 -Shard`
and `security_current_source_ci.py --part` select a shard; with no argument
both still run everything locally in the original order. A coverage check
fails if the parts' Python suites differ from the full list, and every part
keeps the compiler and source-closure pins. libsodium downloads can come from
a pinned cache, used only when a file's size and SHA-256 equal the existing
pins; CI restores it with `actions/cache`. A branch run finished in about
12 minutes, and its combined logs had the same 555 PASS and 1,038 passed/ok
lines as the single-job run. The Windows host matrix gate is unchanged.
Closes #320.

### OT-0306 Keep the keys of a QR-joined group pair on the board

Owner decision D-179 keeps the two Noise keys of a QR-joined pair on the
board. Each board writes them only after its committed QR receipt reads back
for that exact join, in one fixed record per group in the group pair
namespace. The record is bound to the board's identity and fits the existing
storage reserve. Stop Trust overwrites the group's keys, and factory reset
erases them with the rest of the partition. The keys have the same at-rest
protection as the F5 pairing keys. If writing roster N+1 failed, the admin
board now adds the joiner later from its durable committed receipt, retrying
after storage or signer failures and once after each restart (I-113). Host
suites cover storing, limits, refusals, wiping, interrupted writes and that
recovery; all three Heltec builds passed.
Member messaging over these keys follows. Part of #148.

### OT-0306 Add the QR-joined member to the admin board's roster

Once both boards commit a QR group join, the admin board now writes roster
N+1 with the joiner as a new member. The QR session and the group owner each
shape it from the current roster the invite named. A typed signer signs only
that exact successor, and the board stores and reads it back before the
session confirms membership. The new member is named "Member N" for now.
Host suites cover the owner's successor path, refusals and interrupted
writes, and the session's membership check; all three Heltec builds passed.
Pair activation follows. Part of #148.

### OT-0306 Review the QR group join on the board

Each board now reviews a QR group join on its own screen and button, with
the screens and hold gesture first pairing uses. The board shows its own ID,
then the other board's ID, before it admits the other board. It then shows an
8-digit code from the join transcript, the same on both boards, before it
confirms. Holding too long refuses and cancels the join. A join copy the
radio drops before launch is now offered again (I-112). Host suites cover the
screens, gestures, refusals and a full join where both people confirm, and
all three Heltec builds passed. Roster N+1 and pair activation follow. Part
of #148.

### OT-0306 Wire the QR group join to the Link Test radio

In Link Test builds the joiner board now opens the QR join from its live
pending join, and the admin board answers Starts for its live invites. The
board signs only QR session frames and uses its derived Noise static only
inside the identity owner, through the retained identity or the messaging
runtime. A paired Link Test board can also issue invites now. The durable QR
receipts have their own storage scope in every build, inside the D-163
receipt reserve. Join frames go out only into an empty radio queue, never
during first pairing. The board review comes next, so for now a join stops
after the Noise handshake with nothing kept. Host suites, target admission
and all three Heltec builds passed. Part of #148.

## 2026-11-23

### OT-0306 Run the QR group join exchange on the host

One QR group join is now one ordered exchange of radio frames between the
joiner and admin boards. It carries the signed QR session and the three Noise
XK messages, each Noise message in a small envelope that names the QR scope.
Every frame fits the 236-byte radio limit. Frames retry within the existing
copy limits, and a repeated peer frame brings back the board's own frame of
that step, so a lost frame does not stall the join. Approvals and durable
receipts stay with the board. Nine pinned-libsodium host groups cover a clean
join with mirrored pair keys, lost frames, waiting for approvals, strangers and
other scopes, a substituted Reply, tampered Noise, the deadline, cancel and
replay. The Link Test board wiring follows. Part of #148.

### OT-0306 Bind the QR group join to Noise XK on the host

Owner decision D-170 binds the QR join to the existing Noise XK suite. The
joiner board is the initiator, and each static key is the board's Ed25519
identity converted to X25519. Noise must use exactly the ephemerals signed
in the QR Start and Reply, and the prologue binds the QR scope. The result
feeds the QR transcript both boards confirm and gives the pair keys. Six
pinned-libsodium host groups cover the matching transcript, substituted
boards and ephemerals, another scope, tampering and replay. The radio route
follows, in the Link Test build only. Part of #148.

### OT-0306 Retain QR join decisions durably on the host

Both boards keep their QR join decisions in one fixed record of four
slots, one per invite ID. The first decision consumes the invite, whatever
scope or peer a later attempt names. A later decision must be the same exact
transaction and original deadline, and may only advance a prepared decision
to committed or aborted. Positive decisions are refused at the deadline. A
full record gives up only its oldest finished decision. After any failed
write the owner must reopen and read what was kept. The record fits inside
the D-163 receipt reserve. Six host groups cover these rules and interrupted
writes. Part of #148.

### OT-0306 Add live Invite and Join on profile 5

Three protected group operations carry the signed QR invite between the
phone and its board. Invite runs on the group's own admin board for an
active group with fewer than six members. It issues a boot-scoped invite for
180 seconds, one per group, through a signer bound to that exact descriptor.
Read Invite pages it out. Join pages a scanned invite into the joiner board,
which verifies the admin signature. It refuses its own invite, a group it
already holds and a fifth group. It claims the invite ID durably before
reporting success, so a replay is refused after a restart. The claim record
adds 19 entries to the D-163 model (12,441 of 16,128).

The MeshTrail App's Group tab uses these commands in place of the Debug
practice. The QR codec sits behind one interface. Under owner decision
D-170 it uses open-source ZXing to show the code (core 3.5.3) and scan it
(zxing-android-embedded 4.3.0), with no Google Play services. The camera
permission is requested only when Scan invitation is tapped. The invite code
text stays available as a fallback. Host owner, codec, dispatcher and budget
tests, Android tests and lint, and both Heltec builds passed. The
board-to-board handshake and pair activation follow. Part of #148.

### OT-0174a Direct conversation commands for the app (A6)

OTDC v1 is the protected app command set for conversations outside a
group: start or join an invite, review the peer the boards reached, accept,
decline, finish, read each of the eight conversations, end, block, unblock
and one-frame text with delivery results. The board and the app decode the
same 54 independently generated vectors. The app keeps drafts on the phone
and opens the composer only when the board reports the exact conversation
Ready with a live traffic generation. A changed peer drops its drafts.

The companion dispatcher route, the frame kind and the screens follow. The
local host runner also gets more time for two slow enrollment suites; they
were slow, not hung. Advances #100 and #114.

## 2026-11-22

### OT-0005i Refuse exhausted enrollment journal prepares

Preparing a new attempt now refuses an aborted public journal at its maximum
generation before erasing or writing. The host regression checks that the
retained record and its bytes survive refusal. Part of #232 (I-078).

### OT-0316 Carry MeshTrail location over the protected phone link

The new location operations use the existing authenticated Command and Stream
and share the Ready snapshot and one-command lane. A protected consent precedes
the GPS request. The board checks current signed group, exact attachment,
sequence, age and lease before accepting a position. Stop and withdrawal clear
the fix. A repeat can never extend its age. The Android adapter pauses when the
link or visible activity is gone and correlates replies to the exact command.

The location owner adds zero NVS entries under D-163. The Link Test uses the
profile 5 group owner. A direct scope needs its live authority owner before
it can participate. Over-the-air routing, radio qualification and device
acceptance remain open. Part of #102 and #120.

### OT-0310 Connect direct storage and protected text on the host

The direct catalog assigns eight stable slots within the D-163 reservation.
It keeps block records separate. Each scope uses its own F5 journals, and
the 32 enrollment attempts share one bounded pool. End and Block revoke
traffic before draining the packet borrowers and releasing the exact slot.

The host composition checks bilateral consent and a fresh authenticated F5
session, then uses the existing Packet-v1 text, ACK and replay paths. Its
scope and packet claim are checked again at launch. The live radio and app
routes remain open. Advances #100, #114 and #115.

### OT-0005i Qualify combined board storage (D-163)

The Heltec adapter inventories the whole shared partition before granting
access. F5 lanes admit only the two banks used by the counter and replay
stores. An existing compatible volume keeps its claims, lane bytes and F5
journal. Its first authorized write first commits and reads back a schema
seal. Unknown or excess records block the transition. Earlier firmware
refuses the seal. Factory reset closes every owner before erasing the same
partition.

The shared exclusive 16,128-entry guard checks native occupancy and
available write space. The 12,421-entry model reserves capacity for planned
group pair and direct records. Current owners admit only the implemented
formats. Focused host tests cover exact capacity, interrupted seal writes
and reclaims, shared owners and reset. Physical power-cut, endurance and
service restoration checks remain open. Part of firmware issue #75.

### OT-0306 Add the QR Invite and Join host contract

The signed QR descriptor binds the admin identity, roster generation and
digest, proposed permissions, display label and one-use invite ID. The raw
first-contact records have fixed lengths of 220, 184, 104 and 168 bytes.
Role-separated signatures and canonical transcript checks bind both board
approvals and the typed durable receipts to the same attempt. Membership
continues to depend on an admitted next roster.

Seven focused groups passed with both deterministic and pinned Ed25519/SHA-256 crypto. The contract is host-only. Live board and app integration,
RF authorization and the PIN and open-window flows remain open. Part of #148.

## 2026-11-21

### OT-0313 Send quick statuses between phones through paired boards

The Link Test candidate sends the four fixed quick statuses from the MeshTrail
composer through the protected Command and Stream used by the phone-text trial.
The sending board puts the selected status in an OTQ0 packet on the retained
F5 session. The peer board projects one authenticated receive event. The app
tracks local queueing, radio transmission, peer-board ACK and phone receipt
independently. See the [quick-status wire contract](protocol/QUICK_STATUS_PAYLOAD_V0.md#link-test-phone-path).

Each board arm admits one send and one receive. The F6 proof is scoped to the
current phone owner, paired boards, membership, epoch and remaining time. The
bench mode must be explicitly selected on both boards and phones. The
maintainer-local report records host and build results. Two boards and two
phones still need an owner-present check. This advances #75 and #117.

The follow-up carries this work forward with PR #294's developer Debug
record reader. Its maintainer-local REPORT-2.md records the exact source,
host checks and new artifact identities.

On main after PR #294, quick statuses use the new F5 packet-store claims
and retain their own per-arm allowance. The Debug quick-status mode keeps
the durable text outbox detached. Maintainer-local REPORT-3.md records
the post-merge validation and artifact identities.

### OT-0316 Gate MeshTrail position and stop frames on the current lease

The firmware host owner clears its latest phone fix on stop, expiry, detachment
or authority change. A position requires current consent, a fresh fix, the
matching audience and recipient epoch, and radio budget at launch. An eligible
stop takes priority over another sample. The receiver needs durable replay
admission and freshness proof. It keeps only the latest pin in memory.

The largest candidate payload including Packet-v1 overhead is 124 bytes. Focused
host tests passed for both location suites and the Heltec target contract.
The phone-enabled Heltec V4 Link Test build compiled the location sources.
The Android host controller asks for precise location after consent and starts
with a fresh phone fix. It renews a confirmed lease every five seconds while
visible and stops on pause or authority loss. Protected Bluetooth, the live
scoped packet owner, and radio qualification remain open. Part of #102 and #120.

### OT-0315 Check the signed group rule before MeshTrail location consent

The firmware host tests cover Off and both Preferred choices, and Required
acceptance with a fresh phone fix. A changed audience or roster requires new
consent. Stopping under Required pauses participation without removing the
member. The Android host screens present all three rules, keep each direct
choice off by default and bind it to the exact live invitation. Old stored
group rules are readable and their sharing flags require fresh consent.
Binding the verified invitation and roster to the protected board owner
remains open. Part of #119.

### OT-0310 Gate authenticated MeshTrail direct pairing on consent

Direct pairing uses a separate frame version and a signed purpose. The
routing code selects an attempt. The F5 session verifies the peer and
transcript before exposing the review and gates Prepared on consent for
that exact transaction on each board. The live board connection is pending
a D-155 storage budget for eight retained scopes alongside the group stores.

### OT-0310 Add MeshTrail direct conversation consent owner

The host composition reuses protected F5 request admission and requires
verified peer review, local durable consent, peer commitment and a fresh F5
session before traffic becomes eligible. A checked catalog keeps eight
conversations and separate persistent blocks. End and Block fence launch and
retire the exact F5 packet claim. The host tests exercise actual slot reuse
through the Heltec NVS adapter with simulated NVS and pairing evidence.
The live scoped F5 endpoint and app invite/composer remain open. Advances
[#114](https://github.com/Limited-Underground/Trail/issues/114) and
[#115](https://github.com/Limited-Underground/Trail/issues/115).

### OT-0086a Guard V1 tester builds (A11)

The firmware refuses `OPENTRAIL_V1_PRODUCTION=ON` while any bench switch is on,
and refuses the Heltec V4 bench target, which has no product radio or messaging
runtime. The Android release check `-V1Production` rejects development
components. The fake transport, fake panels and deterministic group-location
fixtures moved to the debug and V1-Test source sets, so the plain Release APK
carries only the real Bluetooth path and passes the check. Production activation
still waits for firmware security admission.

### OT-0005i Reuse retired F5 packet storage (I-080)

Each signed rekey reserves a higher logical generation before a frame can
leave the board. The Heltec bench drains the old packet borrower, commits a
claim for the new generation, erases and verifies only its retired lane
records, and then enables the four new lanes. Interrupted claims stay disabled.
A newer reservation by the same owner can finish cleanup. At capacity, the
pool preserves live claims and refuses the request. Legacy lane keys remain
readable for migration, and older firmware refuses the reclaimed format.

Host coverage exercises repeat rekeys, restarts, stale handles, exhausted
storage and interrupted writes. The pool supports distinct group and direct
owners in host tests. The bench still composes the existing single F5 session.
Hardware power-loss and the F9 integration remain open. Supports firmware
issue #75 and the direct-conversation milestone #100.

### OT-0174a Propose MeshTrail direct conversations

The proposal covers verified invitation and acceptance, conversation recovery,
blocking and the direct-pair storage budget. The design links requirement 5
to the location choices in requirements 6 and 7 and applies D-133 to D-138.
See [the direct conversation design](security/DIRECT_CONVERSATIONS_V1.md)
and issue [#100](https://github.com/Limited-Underground/Trail/issues/100).

### OT-0176a Propose MeshTrail location sharing

The proposal covers group policy, independent direct sharing choices, stop
behavior and the airtime budget. D-155 accepts all ten design decisions
with phone GPS for V1. The revised design defines the foreground phone lease,
permission states and location privacy. See [the location design](security/V1_LOCATION_SHARING.md)
and issue [#102](https://github.com/Limited-Underground/Trail/issues/102).

### OT-0314 Queue MeshTrail text while the board is away

The Android service saves accepted text in an encrypted outbox. A fresh
protected session for the same pairing drains it in order. A durable
reservation precedes each Bluetooth write. Definite pre-send refusals have up
to three attempts. An uncertain outcome stays visible and is never replayed
automatically. The app shows Sent after correlated radio transmission and
Delivered after a protected peer ACK.

Host coverage exercises reconnect, cold reopen, Busy retries, interruption
after a write, destination changes and storage failure. Live delivery needs
a protected text-capable Android and firmware pair. I-023 cold recovery and
setup are already on main through PRs #260 and #290. Phone confirmation
remains open. Part of #118.

### OT-0305 Show protected group rosters in the MeshTrail App

The Group tab uses the board's protected Discover, Create, Read Roster
and Stop Trust commands. Read Roster assembles the same scope and trust
state through all chunks before showing the board-verified signed roster.
Create and Stop Trust require readback before success appears. A changed
attachment clears the display and an uncertain mutation is never replayed.
Invite and Join practice is isolated to Debug and uses local fake data.

Part of #109 and #111. Group-qualified invitations and live group traffic
remain open, along with the owner phone and board checks.

### OT-0305 Bind the protected Heltec group lifecycle

Connected first-roster signing to the retained enrollment identity and grouped
storage to the shared protected partition mount. Added signed roster readback
and catalog retirement after durable Stop Trust. The shared storage budget
also covers all 32 I-080 packet claims. See the
[companion contract](security/GROUP_PAIRWISE_V1.md#protected-companion-commands).

### OT-0341 Connect board readings to the MeshTrail operation log

The Heltec V4 app task samples live parameters using the collector from
PR #280. The protected profile advertises support through the existing
feature descriptor. Two reads return one versioned record and keep the
session and exchange checks in the existing command lane. Android accepts
and displays readings after it validates both pages. The operation log
retains approved numeric readings and fixed labels with their ages.

Device → Help & support can share the UTF-8 log through the chooser from
PR #286 or save it as a file for the tester's own cloud upload. The focused
host checks cover protected request and session lifetime, complete-record
log output and file save. A retained-bond upgrade, live readings, email
receipt and cloud link access still require the owner phone test. This
increment is part of issues #125 and #103.

The PR #300 follow-up restores the BLE host stack observer's evaluation and
connection-diagnostics guards. The topic rebases onto PR #298 and retains
separate admission and response handling for group commands and F11 reads.

The next rebase keeps the A10 outbox, F7 phone transport and I-080 storage
claims from main. The protected profile 0.6 phone trial distinguishes F11
pages from F7 authority records by kind and payload. Group commands retain
profile 0.5 admission. The BLE host observer remains diagnostic-only.

### OT-0305 Add protected group command framing

Added versioned group discovery, Create and Stop Trust request and result
framing on the existing protected companion lane. Firmware without a durable
group backend returns unavailable. See the
[companion contract](security/GROUP_PAIRWISE_V1.md#protected-companion-commands).

### OT-0237e Check counter-store consistency for F12

The outbound lease store now verifies that two committed slots agree before
issuing another lease. The host regression checks refusal without allocation
or storage mutation in both slot orders. The current companion recipe pins
the new source. Historical operator tests reconstruct their original
counter source using the exact retained hash and size. Exact-target interruption, retirement
and final independent admission still need evidence under
[#204](https://github.com/Limited-Underground/Trail/issues/204),
[#205](https://github.com/Limited-Underground/Trail/issues/205) and
[#88](https://github.com/Limited-Underground/Trail/issues/88).

### OT-0312 Integrate phone text with the outbox and group command lane

The F7 bench path now coexists with the A10 protected text outbox from
PR #299. The app attaches durable outbox storage and uses the existing live
OTY0 proof before a queued bench message can go to its paired recipient.
The private bench file reader remains in developer Debug.

The Heltec dispatcher preserves the F8 group command admission from PR #298,
including the public 0.5 profile and acknowledged Snapshot. The F7 bench
text and authority frames use the protected 0.6 path. Both paths use the
existing Command and Stream attributes. The local rebase report records the
host and build evidence for review. The current base includes the I-080 storage reuse from PR #302. Phone-to-phone acceptance stays open.

### OT-0312 Keep bench text provisioning in Debug

PR #294 separates the F7 record reader from the shared Android pin parser.
The developer Debug build reads the independently provisioned record. Release
and V1-Test supply no bench record. The strict parser and live OTY0 checks
still govern the Debug trial. The Windows core privacy gate runs against the
same production source policy.

The topic is rebased onto main through PR #297. The I-087 paired-screen
and I-086 reconnect records below still apply to their own device checks.
Phone-to-phone acceptance for F7 remains an owner-present bench check.

## 2026-11-20

### OT-0170a Recover after a refreshed Bluetooth connection fails (I-086)

The Note20 refreshed its GATT services after the device update. The next
connection reached the protected read, then Android reported that it could not
send the ATT command over L2CAP. The S24 reached Ready on its second connection.
The Note20 capture did not contain the read callback status.

The refresh allows its immediate successor for the same bonded device one
more retry if the first protected read fails with a native GATT stack error.
The app closes that lease and uses its existing scheduler to start fresh.
The new lease
still needs its own protected read, indications and exact owner claim. The
operation log records a fixed failure reason without device identity or read
content. This local topic advances issue #97. Phone verification remains open.

### OT-0005i Keep the MeshTrail board pairing result visible

I-087 keeps `PAIRED - THIS BOARD` on the normal OLED screen for 60 seconds
from the local result. The F5 handoff can close its pairing owner and arm
messaging without clearing the line. A new pairing attempt replaces the old
result, and reset, failure and region screens keep their existing priority.
An OLED port regression checks the handoff and exact expiry. Pairing frames,
durable state, protected phone status and Bluetooth layout are unchanged.

The prior board session recorded multi-step save delays without a watchdog
warning or reboot. Keep the save and watchdog behavior unchanged until a
separate trace isolates the delay. The display correction awaits an
owner-present board check under firmware issue #232.

### OT-0005i Prepare US hopping profile and dwell accounting

- **Scope.** Host-only D-140 work based on the PR #289 merge. The fixed
  bench, pairing and messaging paths still use the existing target files.
- **Outcome.** Profile fingerprints make mixed versions explicit and the
  host admission refuses a payload over 236 bytes. The rolling ledger
  charges each channel, and the cursor journal preserves a possibly used
  hop after interruption. A fake radio exercises the final send ordering.
- **Verification.** Both new suites failed to compile on the baseline
  before their interfaces existed. Four profile and seven hopping TX
  groups pass with the new code. An independent SHA-256 check reproduces
  the canonical digests and the 64-channel order.
- **Next.** Build rendezvous in a later increment. Heltec's burst limit
  and the qualification basis govern burst-dependent framing and reserves.
  Hopping TX remains disabled in the board target.

### OT-0312 Send typed text between phones through paired boards

D-143 selects the existing reciprocal 60-second Link Test arms for the
phone-text trial. The development app uses an independently provisioned
public pairing record and the live protected OTY0 exchange before enabling
the D-035 text carrier. The target reuses the protected Command and Stream
attributes and the existing I-084 handle layout.

The phone submits up to 90 UTF-8 bytes. The board validates the exact owner
attachment and retained session, then queues one OTXT frame through F5.
The other board emits one scoped receive event, with duplicate RF frames
handled by the existing cached ACK. Queued, local TxDone, authenticated
peer-board acknowledgement and failure remain separate evidence. Message
contents are session-bound and excluded from diagnostic and operation logs.
The standard profile and production radio policy keep their ordinary paths.

The maintainer-local TASK-6 report records validation, exact artifacts and
the two-board, two-phone acceptance procedure. Board-to-board F7 is covered
by the November 20 session. The phone-to-phone trial awaits physical
acceptance. This topic advances #116 and #75.

### OT-0170a Clarify tester wording and resume setup (I-023)

The Android topic applies D-139 to connection, setup, reset and message status
copy and keeps the existing support codes. Find device explains Nearby Devices
access before the request. Reopening the device page during an outstanding
request keeps that request in flight. Open app settings goes to MeshTrail's
permission settings after phone approval.

The initial device screen waits for a current setup read before showing step
numbers. A returning connection opens Device when the current read shows
supported, unfinished setup. An explicit tab choice still wins. Regressions
cover the early prompt, duplicate request, wrong settings destination and three
cold-launch cases. The maintainer's local report contains exact validation and
the phone checks still required. This topic advances issue #97.

## 2026-11-19

### OT-0177a Record pairing outcomes and Bluetooth recovery

The A8/A9 topic merges main through PR #285 and retains both dated histories.
Format 2 adds fixed pairing result labels, previous outcomes, and typed reasons
without the board identity used on screen. The active runtime records the
adapter-on signal and foreground recheck at their own entry points. The
Activity records typed retry refusals. The existing store can read older rows.
Successful retry and retired callbacks do not create refusal rows.

The UTF-8 share attachment still uses the existing private cache and chooser.
Host decoding and privacy projection cover the F11 fixture. Live board delivery,
actual email receipt and storage-link sharing remain open. The local report
records the fail-before and final tests, both lint variants and the comparison
against unchanged main's Compose fixture failures.

### OT-0005i Move the MeshTrail bench to 925.1 MHz

D-135 moves the opt-in Heltec Link Test candidate to bench profile v2 at
925.100 MHz, nominal 500 kHz and SF7. Both boards need the same version.
Pairing and F5 keep their US915 and exact-copy launch gates around CAD.
The old 915.000 MHz image cannot exchange packets with this profile.
The maintainer-local Task 8 report records host and build evidence.
An owner-present session remains pending. D-133 covers V1 frequency hopping.

### OT-0005i Refresh bonded MeshTrail phones after a GATT layout update

I-084 preserves the Companion table shipped in `0615e22` and signals
Service Changed for an authenticated returning owner with the older stored
Stream subscription. A saved current subscription keeps the normal path.
The host regression reproduces the missing migration on the original source
and pins the UUIDs, properties, registration order and registered handles.
Android keeps the early discovery retry and handles the pre-claim late signal
without promoting a cached profile to a protected session. Encryption,
authentication, the owner claim and second-bond refusal remain in force.

The 2026-11-19 F5 board session was stopped before the owner claim and both
boards were restored. The isolated I-084 development branch is for local
review. Exact host and Link Test receipts are in the maintainer's I-084 report.
A separately authorized with-bonds upgrade check is required before the F5
status trial. This change is part of firmware issue #75.

### OT-0170a Recover Bluetooth after adapter enable (I-083)

An attached connected-device service could retain its Bluetooth-off state after
the Activity reopened. The Activity now asks the admitted owner to recheck
preflight on both resume and attachment. The active runtime owns an Android
adapter-on receiver lease and treats broadcasts as hints for a fresh read.

Automatic recovery checks for a saved board or leaves the runtime idle.
Manual retry keeps the explicit discovery route, reads current permissions and
explains failures that previously returned silently. Pending authorization and
board reset stay protected, and the Bluetooth-off handlers still release scans
and sessions through the existing callbacks. The baseline and final commands
are retained in the local task report. The incident build and phone outcome
remain to be verified.

### OT-0312 Send one typed message between paired MeshTrail boards

The board Link Test can opt into OTXT v1 over the authenticated F5 link.
The bounded codec shares the Android vectors, and the complete frame is at
most 158 bytes on this target. Packet admission checks the actual transport
budget before counter allocation. Authenticated receive validates the text
before replay persistence and ACK allocation. An exact duplicate can receive
its cached ACK without another delivery.

The text trial has one send and one inbound delivery per local RF arm, even
when a successor Packet lease is established. It reuses the existing DATA and
ACK lanes and the 7,564-entry combined storage budget. The ordinary Link Test
continues to send OTQ0. F7 uses the fixed MeshTrail fixture and distinguishes
queue, TxDone, accepted peer text and authenticated ACK in the USB log.

The maintainer-local REPORT-5 records the regression, offline host matrix,
matching image evidence and the later owner-present pass checks. The F5 phone
reconnect gate I-084 still applies when pairing recovery needs the phones.

## 2026-11-18

### OT-0005i Recover a fresh MeshTrail session after one board restarts

TASK-4 and its review addendum integrate the F5 candidate on the main that
contains pairing PR #283. D-112 keeps its generation-zero completion and
per-generation archives at tuple name 11. F5 uses names 12–17 and a separate
key spelling within the existing partition. The combined allocation budget
is 7,564 entries at capacity 32. D-124 makes incompatible inventories refuse
while preserving their bytes.

F5 saves public epoch and allocation history and verifies the saved evidence
on restart. A fresh attempt uses new traffic keys. It records the verified
D-074 catch-up before releasing a reply, checks the exact queued control and
its deadline before and after CAD, and rejects unsupported status content
before replay or ACK storage changes. First pairing remains governed by the
D-112 completion owner. This remains a link-test development candidate and
requires an owner-present board session to measure timing and verify delivery.
The maintainer-local TASK-4 report records the source, regressions, target
build results and remaining limits.

### OT-0005i Integrate pairing review fixes with current main

TASK-5 authorizes the incoming merge of current main 67607f9 after review-fix
commit 6bcec78a. Product source merges cleanly. Both conflicting documentation
histories are retained: the F11 collector/codec and D-114 Android entries from
main, plus the D-112/D-111/I-073 and review-fix entries on this branch. The current
handoff covers the integrated candidate and preserves F11's unwired boundary.

The first integrated actual-session gate found that positive completion and
negative tombstone cleanup shared one initializer. The new positive guard
correctly rejects aborted public state, but also blocked a legitimate fresh
action after authenticated abort. Separate private admission intents preserve
both-bank classification; positive completion still refuses Abort, while exact
negative cleanup is idempotent at Abort and requires one advance otherwise.
The one negative caller is updated. Eight additional primitive cases cover
intent/counter and mixed-bank limits; all 4,455 primitive groups pass. The first
failed integrated run and interrupted build lanes remain as evidence.

Main's starter-code retention production and observer wiring are preserved.
New regression coverage checks local/bilateral completion, refusal, failure,
cancellation and incomplete states; each clears a retained starter code. The
merged security, coordinator, actual-session, composed-launch, bench, Android,
documentation and two-fresh-build gates are bound to the final source and image
in D:/LimitedUnderground/Build/codex-pairing-design/out/REPORT-5.md.

The merge remains local; no push, PR, device action, release or additional V1
acceptance is added. Future publication is Part of #232 and separately approved.

### OT-0005i Contain recovery banks and fence new pairing outcomes

Review findings M1-M3 are corrected locally. Public recovery classifies both
banks against the signed binding and exact interrupted write order before any
membership change. Nonterminal counters require enough remaining advances;
aborted public state cannot enter positive completion. The completion journal
accepts only canonical unvoted first-write/retirement prefixes and bound history;
installed marker bytes require the complete canonical payload. A new phone
action installs its result-origin fence before handoff for every outcome, so
an old success cannot replace a new refusal.

Tests first reproduced both mixed public-bank admissions and actual membership
mutation, 12 hostile completion layouts, nine additional marker-order cases,
counter/aborted-state admission failures, and both old-local/old-bilateral phone
success overwrites. Corrected public primitives pass 4,447 groups with 86 genuine
interruption cases; completion primitives pass 16 groups and 1,288 canonical
prefix cases; both Android refusal regressions pass with actual old OTN1 delivery.
Current actual-session negative probes leave journal/membership unchanged.
Earlier 47-group adapter evidence is intermediate; the final merged suite has
48 groups and will run with both final headers. Both changed composition pins
are updated and all 91 ROOT pins match. Final integrated gates belong in
D:/LimitedUnderground/Build/codex-pairing-design/out/REPORT-5.md.

This fix increment follows 1ef64090 on the local pairing branch. TASK-5 explicitly
authorizes fetching and merging current main next; no push, PR, signing, device
work or physical/V1 acceptance is added. The future PR remains Part of #232.

### OT-0177a Add the Android operation log and text export

The local A8/A9 topic records typed app and Bluetooth owner transitions,
including pairing and refusal reasons, outside the existing support report.
Two app-private 32 KiB segments rotate oldest first and stay outside the
share provider and backups. A readback check skips corrupt records.
The Help & support action offers a UTF-8 .txt through Android's chooser,
using the existing eight-file, 24-hour share cache.

Android decodes a strict F11 record and retains approved typed measurements,
availability and age. Free text, device and peer identifiers, names, codes,
keys, precise location, raw frames, and the firmware version token stay out.
The byte-exact C++ fixture and Android tests provide host evidence. Live F11
producer and protected delivery, Android phone checks, and full OT-0320
physical support-export acceptance remain open.

### OT-0341 Device parameters collector and codec for logging (F11)

The new MeshTrail component collects typed, timestamped observations and encodes a strict 212-byte version-1 record. Twelve independent availability groups distinguish missing data from valid zero and retain source age. Collection and serving refuse clock rollback, source timestamps from the future and sequence exhaustion. The record contains no device/peer identifiers, coordinates or private payloads.

The host candidate passes seven codec groups (including all 1,696 single-bit mutations) and ten collector groups. The 20-group bench admission check and documentation checks pass. The full offline security matrix passed all 83 suites and 613 commands; all 1,241 source pins and the new suite pins match the final sources. Both new sources compile separately with strict Xtensa warning flags. The unchanged link-test target builds without warnings (814,192 bytes); it does not include this component. The local task report retains commands, hashes and the cached-dependency admission limit. The collector is deliberately unwired because TASK-6 reserves the existing bench and status files for other work. The [component design](../firmware/components/device_parameters/README.md) gives the source-owner, coherent publication, protected two-fragment response and separate Android logging/export hooks. I-045 remains open until firmware acquisition and Android age display are integrated. No board, app, release or physical acceptance is added.

### OT-0170a Correct five Android usability blockers (D-114)

Set up later now opens Messages without completing setup. Bluetooth-off
recovery offers Open Bluetooth settings and an explicit retry through the
existing discovery-route owner. Erase confirmation names the current board,
uses Erase this board, and explains the board data removed and the phone and
firmware data retained. The live Group route hides unimplemented create, join
and QR forms while preserving supported device confirmation.

The starter's submitted pairing code uses an Activity ViewModel bound to the
current board endpoint and session nonce. Its monotonic deadline is bounded
by the original five-minute submission window and any earlier board deadline.
Tab navigation and Activity recreation keep the same attempt. Refusal, bound
disconnect, changed session, expiry and clock rollback clear it. Unbound
Activity observation gaps keep the attempt until its deadline. The code does
not enter saved-instance state or persistent storage.

Implemented November 17 and validated November 18: all 673 Debug unit/UI
tests and 114 protocol tests passed with no failures or skips. Debug tests
use one JVM per class to isolate Robolectric Activity/Compose state; no tests
or assertions were removed. The complete offline run took 5 minutes 30 seconds.
Documentation checks passed, including 48 documentation tests and 23 Android
source-admission scenario groups. The local task report records commands,
results and the test-fixture corrections.

The D-111 pairing-result topic shares the pairing panel and status presentation;
its acceptance remains separate. Phone verification remains pending.

### OT-0005i Recheck queued pairing copies at transmit (I-073)

A pairing frame accepted at its floor could age in the queue or CAD and launch
below that floor. The coordinator now retains the exact accepted copy's original
budget and pre-increment first/resend floor. The existing pre/post-CAD region
grant also checks pairing eligibility with a fresh monotonic sample. The runtime
revalidates the original phone authority and samples again after its lookup.
A provably unlaunched drop returns one send reservation; uncertain TX-start
failure never does. D-106, D-107 and the 15/10 s creation reserves are unchanged.

Tests-first evidence records all 32 named coordinator delay cases failing, then
passing. The actual baseline app callback launches below the floor in all 64
negative composed cases; its 64 equality cases pass. The corrected composed
bench path passes 132 cases, and genuine-session validation passes 45 groups
with every accepted copy checked before delivery. Bench admission passes 22.
The requested full offline matrix, two fresh warning-free matching builds and
documentation gate details are recorded in
D:/LimitedUnderground/Build/codex-pairing-design/out/REPORT-4.md.

The only other product queue producer is the diagnostic beacon; it has no
per-copy expiry/floor. D-111 status is BLE-only and Packet-v1/D-113 traffic is not
wired to this queue. The bounded offline matrix route from main b0d0f49 is
backported without changing this branch's suite registrations; its 18 dependency
admission tests pass. All 91 composition pins are unchanged, so the verified
68-scenario companion result is reused. Tuple namespace 11 remains current
completion at generation 0 and negative history at 1..32; its charged budget is
2,364 NVS entries. I-074 assigns the D-113 renumbering to Messaging.

This is the third local increment after D-112 2cb16e7 and D-111 96c333fb on the
4b7e5d5 task base. One independent review of all three commits precedes any
separately owner-approved publication or board session. No devices, downloads,
GitHub writes, signing, public website status or V1 score change.

### OT-0005i Show protected MeshTrail pairing results (D-111)

The protected opt-in status now reports the exact admitted pairing attempt.
Local durable save shows Paired with board XXXX and Saved on this board; Both
boards paired requires D-112 peer completion proof. Failed startup cannot
project an old cached success. The result owner retains one terminal outcome
for ten minutes during this boot, bounded by owner/reset/new-admission rules,
and labels same-owner reconnect history. V0 Ready and ordinary reads remain
compatible. No reply suggests checking the code without claiming a mismatch.

The Android flow polls every five seconds through local save and offers an
explicit Resume for incomplete work with the original Start/Join roles and a
new matching code. It does not replay enrollment automatically. All 658 debug
app tests and 119 protocol tests pass; two final Resume-copy interaction tests
also pass. Firmware result/owner and dispatcher groups pass 22 and 14; the real
session suite passes 44, including the genuine cached-success/failed-identity
regression. Bench admission passes 21 and the actual offline companion recipe
passes 68 scenarios. Two fresh link-test builds have zero warnings and identical
841,840-byte images. Required matrix/docs results, exact source binding, command
ledgers and artifact SHA-256 values are in
D:/LimitedUnderground/Build/codex-pairing-design/out/REPORT-3.md.

This local increment follows D-112 commit 2cb16e7 on the same 4b7e5d5-based task
branch. Independent source review of the final startup guard is clear. External
review/publication and owner-present hardware acceptance remain separate. No
push, PR, device changes, signing or V1 score change. I-073 and D-113 storage
namespace reconciliation remain board-session/integration prerequisites.

### OT-0005i Recover interrupted MeshTrail board pairing (D-112)

The product pairing path now records the exact confirmed transaction and durable
Prepared votes before public commit. Signed Committed receipts distinguish a
local save from verified peer completion. A fresh, owner-admitted request recovers
an interrupted decision in its original generation with fresh nonce-bound peer
proof. It restores public records without restoring old traffic keys. Verified
terminal negative history survives later attempts. Cleanup releases only the
exact ended phone admission after the session and final-response linger finish.

Real-session regressions pass 43 groups, including save failure, request
withdrawal, all Prepared or Committed copies lost, late confirmation, restart,
initial descriptor and cleanup interruptions, and torn membership installation.
The exact membership suite passes 278 groups; completion journal and archive
fault suites each pass 10. Independent source review found no unresolved findings
after the recovery fixes. Existing deadlines, creation reserves, send floors,
hello retries and other send limits remain in force. The final combined security,
composition, target-build and documentation gates are recorded in the local task
report at D:/LimitedUnderground/Build/codex-pairing-design/out/REPORT-3.md.
Two fresh combined link-test builds each pass with zero warnings and produce
the same 841,840-byte image. Both D-112-only target translation units also
compile against the base companion semantics with zero warnings. The offline
CMake target dependency correction makes a fresh RadioLib/SPI build work without
component acquisition.

This is a local host/build candidate on feat/d112-d111-pairing-completion from
4b7e5d5. No devices, signing, publication, release or V1 score change. D-111 is the
next local increment. Before a combined D-113 trial, reconcile its tuple names
11..15 with completion namespace 11; older-image storage compatibility and the
inherited I-073 launch-floor defect remain board-session prerequisites.

## 2026-11-17

### OT-0005i Wire the retained status candidate into Heltec

The link-test target now probes the retained pair before first-pairing acquires
storage, uses the new rekey and protected-status owners on the actual Heltec
radio interface, and attributes transmitted only to the exact owned DATA TxDone.
Receive processing precedes service and queued launch. Failure/expiry retires
keys and queued traffic; no beacon fallback occurs. The existing reset-covered
ot_state namespace holds bounded new F5 journal and per-generation packet views.
Its 64-slot cache covers the expanded verification working set. The previous
firmware rejects new tuple names, so rollback compatibility needs review with
the D-112 pairing change. No forbidden pairing file or phone code changed.
Bench admission passes 21 groups, storage-key admission passes 3, and the final
ESP-IDF v6.0.2 link-test image is 835,392 bytes with no warnings; SHA-256
84f992067af72e828588a4a1d59e0960b007c72273e98fe66bd70cf5607f8ea4.
The image was built from the source overlay at base 4b7e5d5 (dirty build label).
The full offline security matrix passed all 83 suite results and 613 commands
without timeouts. All 733 expanded dependency files matched both admission
inventories; official ZIP admission was not repeated. Documentation comparison
and 48 repository-doc tests passed. Both peers must start together; one-peer
restart and interrupted rekey recovery remain open. No hardware session or V1 score change. See the [lifecycle notes](testing/OT-0005i-F5-STATUS-STEP1.md)
and maintainer-local codex-messaging-plan/out/REPORT-2.md for review and board steps.


### OT-0005i Retained-pair fresh session and protected status candidate

D-113 adds a local link-test-only F5 owner that verifies actual committed R2
records, binds the retained ID to both complete identities in an outside-group
domain, performs fresh signed rekey and exchanges one protected OTQ0 status each
way. DATA and ACK use isolated durable counter/replay stores. Queued, hardware
DATA TxDone and authenticated ACK remain separate states. The focused 17-group
host suite and existing 68-scenario companion suite pass. Bench source admission
passes 21 groups; the offline link-test build has no warnings. Full matrix and
final documentation results are recorded in the local task report at closeout.
The original pairing coordinator/runtime/adapter and Android were not edited.
This is a development carrier needing review, with one exchange per boot and
both boards started together. Single-peer restart/catch-up, uncertain-state
reconciliation, phone messaging and hardware acceptance remain open. No V1 score
or public website status changes. See [candidate lifecycle and validation](testing/OT-0005i-F5-STATUS-STEP1.md).


### OT-0305 Persist verified group catch-up before reply

Durable GroupState instances require exact-scope history hydration before issuing starts. The durable roster owner imports its verified retained member consent, and the pair owner checks the signed start or both binding signatures before importing public epoch facts. Restart never imports a volatile binding or revives traffic. The pair record is now format 2; its 606-byte size and the 262-byte lanes are unchanged.

The responder uses a private, owner-bound verified-start transition. A D-074 catch-up commits and reads back before its reply is published. The initiator likewise persists the verified binding before releasing a confirm. Raw output APIs refuse durable mode, and failed persistence invalidates that peer until hydration. The existing volatile protocol remains available for host composition.

The [pair record suite](../tests/host/group_pair_records_tests.cpp) passed 13 groups including 52 write interruptions, all four live lane rollback refusals, a lost confirm followed by catch-up, genuinely new GroupState owners, borrowed-lane retirement, malformed signed evidence, and maximum-epoch exhaustion. The existing pair suite passed 22 groups and the durable roster suite passed eight. Target restart composition and stack high-water remain integration gates.

### OT-0305 Keep the qualified group catalog within 2 KiB

Owner decision D-122 selects a maximum serialized size of 2,048 bytes. Catalog version 2 stores each mapping's group as a one-byte reference to one of the four full qualified-group records. Full fingerprints and group identities retain their original sizes. The exact catalog size is 1,413 bytes, guarded by a compile-time maximum, and the previous version is refused.

The [index suite](../tests/host/group_pair_index_tests.cpp) passed seven groups, including all 20 mappings in four groups, reopening the maximum catalog, invalid or unused group references, canonical empty mappings and old-version refusal. The size regression failed against the former 2,193-byte format. The roster suite passed eight groups. A removal still makes two commits, now replacing 978 + 1,413 bytes. The single-chunk NVS projection for the catalog falls from 71 entries to 47, before page splits or garbage collection.

### OT-0305 Admit the pinned local dependency through the stock security runner

The stock current-source security runner accepts an explicit `--cached-component` directory. It verifies the exact 733-file manifest, lengths, hashes, checksums metadata and component marker before creating the fresh admitted output. Missing, changed, extra or indirect files are refused. The default archive admission continues to check the pinned archive bytes.

Eighteen [dependency tests](../tests/host/security_policy_lifecycle/dependency_tests.py) passed, including six cache tests, and a real local-cache admission and readback matched every pin. The cache route records its source mode and archive-verification limit in the result. This supports the authorized no-download host gate through the stock entry point.

### OT-0305 Bound the group roster transaction workspace

The roster and pair-index owners now retain one bounded transaction workspace each. Staged state, decoded catalog and serialization/readback buffers stay with the serialized owner, and nested backend callbacks are refused before those buffers can be reused. The catalog format is unchanged in this increment.

The same native GCC `-O2 -fstack-usage` path measured 10,976 bytes before and 896 bytes after across offer, roster save, reconciliation, prune and catalog save. The nested encode frame adds 96 bytes, for a 992-byte measured subtotal. Backend and caller frames are additional. Long-lived owner sizes are 5,592 and 6,688 bytes, so target placement and measured high-water remain board-integration checks. The [roster suite](../tests/host/durable_group_roster_tests.cpp) passed eight groups including malformed and callback-reentry cases, and the [index suite](../tests/host/group_pair_index_tests.cpp) passed six.

### OT-0305 Refuse same-epoch rollback of live group lanes

The live pair storage owner retains the last verified image of each DATA and ACK transmit and receive lane. Every subsequent lane read must match that image. An external older image faults the binding, and the owner advances the image only after a successful write, commit and exact readback.

The four-lane regression reproduced the review finding with zero refusals before the change and four afterward. The [pair suite](../tests/host/group_pair_records_tests.cpp) passed six groups, including 48 write interruption cases. The additional sixteen faults interrupt active counter or replay updates in all four lanes, and leave both existing and newly requested lane access unavailable. This guard has the live binding's lifetime. Whole-flash rollback protection remains outside the design.

### OT-0305 Acknowledge durable group board receipt

The [group ACK](../firmware/components/delivery/include/opentrail/group_ack.hpp) uses the reviewed 16-byte payload and D-120 board-receipt contract. An authenticated, current group route can produce a reply only after the group receive window accepts the message durably, or when a duplicate is verified against that retained admission. The sender matches the reverse route, session, message ID and original DATA counter. Phone presentation has its own event.

Four [host scenario groups](../tests/host/group_ack_tests.cpp) passed, including a cut before commit, uncertain applied writes, durable duplicate replies, and mismatched operation and identity fields. Packet-v1 group routing and ACK transmission still need target composition.

### OT-0305 Bind group pair records to the current roster

The [indexed pair owner](../firmware/components/persistence/include/opentrail/group_pair_records.hpp) persists the verified binding, used and committed epochs, and activation stage for the exact durable roster location and membership incarnation. Per-epoch DATA and ACK counter/replay stores are disjoint. A new binding must commit and read back its prepared state, lanes and activation before any live scope can open traffic storage. Reopen returns public recovery history only. Restart retires the volatile group binding while preserving its epoch history.

Four [host scenario groups](../tests/host/group_pair_records_tests.cpp) passed, including 32 injected interruptions across provisioning, binding, lane setup, activation and commit. They also cover preserved surviving pairs, removal/re-add, missing lane or metadata, and refusal of prior epochs and stale lane handles. The roster owner and index now verify the same local identity before use. Production restart must still consume the durable history through the group session owner, including the accepted authenticated catch-up rule.

### OT-0305 Persist signed group rosters and apply pair changes after commit

The [durable roster owner](../firmware/components/identity/include/opentrail/durable_group_roster.hpp) keeps the signed roster, bounded conflict history, dismissed forks and local member acceptances. Opening rechecks the signed roster and replays the index transition. New roster bytes commit and read back before the index advances its watermark and prunes obsolete mappings in one catalog update. A missing or interrupted record blocks the live owner until successful reopen. Removed peers lose their mapping, and fresh mappings require current membership and its own incarnation.

Six [host scenario groups](../tests/host/durable_group_roster_tests.cpp) passed. They cover cuts at write, commit and readback in both namespaces, reopened conflict state, removal and re-add, and refusal when a required record is missing. A normal removal uses two KV commits and replaces 978 bytes of roster state and 2,193 bytes of catalog state in the host model. The shared reset inventory now names the group namespaces used by these host components.

### OT-0238c Speed up capture runner verification (I-027, I-048)

The MeshTrail host capture runner now checks each Windows path component with
one file attribute lookup. It refuses every reparse tag, checks ancestors again
on each request, and retains the file type, containment, size and hash checks.
The regression accepts a request, replaces its parent with a junction to the same
bytes, and then verifies refusal. On other hosts it tests a directory symlink.
The full suite still exceeds 300 seconds under profiling on the local PC, so
the security matrix runs all capture tests in two separately timed groups.
That complete run exposed the later pre-device resume suite at its existing
90-second limit; its 58 tests passed standalone in 109 seconds. The same
discovery splits that suite into two groups, preserving 90 seconds for each.
The full offline security matrix passed 83 suite results with no timeouts.
Capture groups passed 15/14 tests in 98.766/111.362 seconds; pre-device
resume groups passed 29/29 in 48.081/48.885 seconds. The operator tests
(17), runtime capsule tests (16), and documentation tests (48) also passed.
The standalone capture profiles passed all 29 tests before (267.936 seconds)
and after (312.405 seconds); full-suite wall time did not improve in those
two samples. Alternating path-only runs measured a 27 percent helper saving.
The matrix used all 733 files verified from the prescribed existing managed
component tree; official ZIP admission was not repeated under the no-download
rule. The local task report contains timings, CI evidence and the input limit.
This is host tooling evidence only.

### OT-0005i Listen before talk updated to current main (I-061, I-063, I-064)

- Merged current main (PR #274) into the listen-before-talk branch for PR #275. Only the documentation conflicted; the handoff keeps this task.
- No code change. Retry of dropped copies is described in the 2026-11-16 entry below.

### OT-0005i Board screen shows the real radio state (I-044)

The owner's photos from the sixth board session showed the Heltec home screen saying "REGION US915 TX OFF" and "RADIO --" while the link-test boards were transmitting on US915 (D-079).
- **Link-test builds:** with US915 saved and the radio running, the screen now shows `REGION US915 TX ON`, and `RADIO TX`, `RADIO RX` or `RADIO IDLE` for recent activity.
- **Normal builds:** these do not transmit, and show `TX OFF` and `RADIO OFF`.

Tests: the OLED port and presentation host tests and bench admission (20 groups) pass; the link-test build is 812,496 bytes, with no warnings (Codex).

### OT-0266b Limited Underground MeshTrail Repeater RadioLib bounds review (I-011)

- Traced all seven RadioLib command-header warning sites against the pinned
  SX1262 receive call graph. The private driver keeps CMD8/ADDR16/STATUS8:
  three header bytes fit cmd[6], and one opcode fits cmdBuf[2].
- Added source-bound host checks for that invariant and exercised the seven
  actual unmodified Module methods through their used payload bounds.
  The possible nine-byte GFSK packet-setting response path is included.
- The fresh offline P1-Pro build reproduced the archived ELF and HEX,
  103,764 flash bytes, 14,892 static RAM bytes and the same 91 diagnostics.
  The 20-suite Repeater baseline passed 163 groups. Independent bounds review
  found no blocker. Recommend closing I-011 for this exact candidate.
  Future backend, vendor or allocation-mode changes require a renewed review.
- Focused check uses tests/host/p1pro_radiolib_buffer_tests.py with explicit
  --radiolib-root, --compiler and fresh --output-dir paths. Current physical
  submission stays refused. TASK-3 evidence is retained on D:.

## 2026-11-16

### OT-0005i Retry pairing copies dropped before radio launch (I-061)

The MeshTrail bench radio reports confirmed pre-launch discards to the pairing coordinator. A discarded pairing copy returns its send slot and is eligible for re-offer under the current request window, reserves and send floors. The app resolves the drop before accepting a new offer and discards pending pairing bytes when their runtime ends. It preserves receive-before-launch ordering and the three-backoff CAD limit.

The queued-radio regression replayed the responder handshake and final-control drops across eight seeds each. Both boards paired in every replay with feedback. Before feedback, the handshake case paired neither board and the final-control case paired only the responder, with the same three-backoff limit. Validation and exact image provenance belong to the local task report. Board validation remains pending, and I-059 and I-062 still track completion under RF loss and asymmetric commitment.

### OT-0305 Persist the group receive window on the host

The [durable receive state](../firmware/components/delivery/include/opentrail/group_receive_state.hpp) validates the existing frame and admission rules, then stores the bounded number window and content checksums before returning a new message for display. The state is scoped to the full group, receiving identity and sender, and survives rekey and pair-slot reuse. It stores no message body. Conflicting, duplicate, too-old and refused frames do not advance it.

Five new [host scenario groups](../tests/host/group_receive_state_tests.cpp) passed, as did the ten existing group frame and delivery groups. The tests include restart, scope separation, failure before and after commit, readback faults, receive admission and retained capacity. A crash after committing the window can suppress a retry before the message reaches the user. The target ACK and presentation path still needs that ordering bound and tested.

### OT-0305 Index durable group pair storage on the host

The [group pair index](../firmware/components/persistence/include/opentrail/group_pair_index.hpp) maps the full group name and peer fingerprint to a bounded slot under `ot_state`. It checks the local fingerprint, both membership versions and the roster watermark. New mappings are published only after their catalog update commits and reads back exactly. A later roster removes obsolete mappings before those slots can be reused under fresh incarnations. Older or conflicting views cannot recover a retired mapping.

The caller must supply the current accepted roster and complete its durable update first. Pair data, counters and keys have separate owners. The [host suite](../tests/host/group_pair_index_tests.cpp) passed five scenario groups, including scope separation, removal and re-addition, stale and conflicting rosters, capacity, restart and uncertain storage writes. The KV catalog and capacity are host-tested candidates for target review.

### OT-0005i Fast identity reads during board pairing (I-068, I-069)

The fifth owner-present board session (main `b72f372`) paired both boards for the first time. The final save still blocked each board's main task for 26 s, which fired the task watchdog and dropped both phones (BLE-GATT-AUTHORIZATION-REJECTED) until the boards were restarted (I-068). Each confirm poll took about 1.1 s (I-069). Storage reads were already fast (0.4 s per attempt, I-066).

- **Cause.** A host probe with real sessions timed every pairing service call and counted the expensive operations:
  - the final save takes about 6 ms on the PC, with only 9 signature checks on the initiator and 18 on the responder (about 0.2-0.5 s on the ESP32-S3, at 22-27 ms per check from the recorded benchmarks);
  - the board identity record, however, is read about 11,300 times per pairing per board, about 6,500 of them during the final exchange and save.

  On the board, every `EnrollmentIdentityNvsStorage::read_slot` opens NVS, walks the namespace and runs the reset-marker check twice (`nvs_get_used_entry_count`, a partition scan). At about 4 ms per read, that matches the 26 s, and the hundreds of reads per confirm poll match the 1.1 s.
- **Fix.** `EnrollmentIdentityNvsStorage` keeps the bytes it last verified in NVS under its guard.
  - **When the copy is used:** only while no write is pending and the reset generation is unchanged.
  - **When it changes:** a write drops it, a verified sync refreshes it, and any fault wipes it.
  - **Reset safety:** the factory-reset marker write (`HeltecV4FactoryResetMarkerStorage::commit_intent_and_readback`) now bumps the reset generation before it touches NVS, so a reset in progress always forces the next read back to NVS and the marker check.
  - **Logging:** the board logs each attempt's identity reads (cache and NVS).
- **Tests.** `enrollment_identity_nvs_tests` grows to 18 groups:
  - repeated reads are served without NVS while a fresh owner still sees NVS errors;
  - a write drops the copy;
  - the marker write and a factory reset each end it.

  Two existing groups now check NVS read errors on a fresh owner, which is what every pairing attempt creates. Codex review: the record holds the private seed, so retiring the identity owner (pairing handoff, reset containment) now wipes and permanently disables the storage copy (`retire_cache`); the owner test checks that no seed copy remains after retire and after a verified reset erase, and identity NVS grows to 19 groups. `OT-0238b-IDENTITY-NVS` describes the cached read. The target reset composition (27 groups), public profile settings (37) and bench admission (20) suites pass.

### OT-0005i Five-minute pairing window and a faster pairing save (D-110, I-066)

The fourth owner-present board session (main `b0fd006`) got through the whole radio exchange for the first time, but both attempts ran out of the 2-minute window. The people steps took most of it, and the final save took 15+ s, with board B's watchdog firing twice (I-066). Owner decision D-110: a 5-minute window.

- **Window.** The phone request for board pairing, the board attempt (`Limits::attempt_limit_ms`) and the app countdown (`BOARD_PAIRING_WINDOW_MILLIS`) are now 300 s. `SelectedEnrollmentRequestOwner` takes its limit as a setting: the bench target's GATT admission and the board's mirror use `kBoardPairingLimitMs` (300 s), and every other user keeps `kPreparationLimitMs` (120 s). The fingerprint review keeps its 120 s default, and accepts a request deadline up to 300 s (`maximum_review_window_ms`). The hello repeats up to 70 times, so it still covers the window (D-106). After a board's clock mark, the signed invitation is valid for up to 180 s, because it must cover the code check, the final messages and the save. Only board pairing issues and expects it (`kBoardPairingInvitationWindowMs`, set with `EnrollmentCandidateSession::set_invitation_window` before start); every other session, including enrollment evaluation and rekey, keeps the 60 s default (`kIndependentInvitationDefaultWindowMs`). The decoding ceiling `kIndependentInvitationMaximumWindowMs` is 180 s so that retained board-paired records still re-verify later (Codex review). New session groups: board pairing with 180 s on both sides, and a 60 s board refusing a 180 s invitation in either direction. The two evaluation commands that take an externally signed invitation directly (Pair Bench `OTPAIR1 INV`, Enrolled Bench `OTENROLL1 BEGIN`) refuse a window over 60 s before anything claims the invitation (`independent_invitation_within_default_window`); a new group in each bench test checks the refusal.
- **Save (I-066).** A host count with real sessions found 66,608 storage reads in one pairing, against 52 writes. 47,148 of the final-phase reads were the same session-generation ledger slot, which the session re-checks before every storage operation. On the board each read is an NVS lookup in the 1 MB `ot_state` partition. `PairingNvsStorage` now keeps a 16-slot RAM copy of recently read slots (`pairing_slot_cache.hpp`). It is the only writer of the partition: it drops a slot when a write or erase of it starts, stores the verified bytes after sync, and clears the cache on any fault or retire. The checks are unchanged. At the end of each attempt the board logs that attempt's storage cost: cache hits, NVS reads and their time, and the budget checks (`nvs_get_stats` plus `nvs_get_used_entry_count`, which scan the partition) and their time, and `service took … ms at step …` when one pairing service call blocks 200 ms or more, so the next session can confirm the gain.
- **Tests.** New `pairing_slot_cache_tests` (4 groups). The coordinator scenario groups keep an explicit 120 s profile, since every rule is relative to the window, and a new group covers the 300 s defaults: joins at 0, 120 and 240 s, slow confirmations up to about 4 minutes (both boards or neither), and a silent peer. `pairing_coordinator_tests` grows to 16 groups. The invitation tests use the shared maximum, and the request-owner tests cover the 300 s board limit. The session, device-session and fingerprint-review tests use the shared invitation window and the 300 s review maximum, and the OT-0005i composition pins for `independent_invitation.hpp` and `enrollment_fingerprint_review.hpp` are updated (68 scenarios pass). Link-test build 811,632 bytes, no warnings. The app's countdown text and test now say 5:00, and the expired message no longer names a length.

### OT-0170a Clarify Android radio status and scroll App settings

I-044 and the owner's Device layout report. The Limited Underground MeshTrail Android app reports saved region results without inferring radio activity. A board that sends unavailable radio telemetry now appears as “radio status not reported.” App settings is at the end of the Device scroll in both connected and first-use views. The first-use heading uses MeshTrail (D-100). Pairing and Bluetooth connection code retain their existing behavior.

Host validation and the read-only usability review are in the local task report. Phone acceptance remains pending.

### OT-0170a Restore V1-Test compilation (I-053)

V1-Test failed to compile on `b0fd0063` because the connection trace did not
classify `BLUETOOTH_STATE_READ_DENIED`. It now records the exact reason using
the existing log record format. The variant's checked-in JVM tests are wired
into Gradle and exercise every runtime block through log write, reload, and
export. The host workflow requires the Android V1-Test compilation job.

### OT-0305 Reserve durable group message numbers on the host

First storage increment of [step 3b](security/GROUP_PAIRWISE_V1.md#implementation-order). [Group message numbers](../firmware/components/delivery/include/opentrail/group_message_numbers.hpp) binds a sender's sequence to the full group name (admin fingerprint and group ID) and the full local sender fingerprint. The host candidate commits and reads back the high-water mark in batches of 32 before issuing a number. Reopening skips unused numbers, and the last batch ends at the 32-bit limit. A missing or invalid record refuses allocation. The [host test](../tests/host/group_message_number_tests.cpp) passed four C++17 scenario groups under warnings-as-errors, including failures before and after commit, failed read-back, reboot, group identity isolation and exhaustion.

The KV layout is a candidate. It requires a serialized owner and atomic replacement of one committed record. Next: select the production per-pair index and group record lifecycle, link roster and pair updates in durable order, and persist the receive window. Group acknowledgements, reset coverage and the wear check remain open.

### OT-0266b Limited Underground MeshTrail Repeater US915 follow-up (I-012)

- Updated the US915 proposal to retain the 915.000 MHz / 125 kHz receive
  reference and record 907.800 MHz DTS for joint review. Physical transmit and
  relay admission remain disabled. The settings checklist records what to
  verify, measure or decide before transmit.
- Added the receive-only power-session kit for D-028 and D-098. The offline
  logger analyzer and synthetic fixture cover timestamp, gap, state and
  energy handling. The 30/120 forwards-per-hour model gives 9,000/9,200 mAh
  nominal planning estimates for three sunless days with GNSS on.
- Rebuilt and ran the affected Repeater baseline. All 20 executables passed,
  covering 163 scenario groups. The offline parser and battery model passed
  all 10 host tests. Receive characterization needs the approved observable
  receive path and an owner-present session.
  [Session kit](testing/REPEATER-RECEIVE-ONLY-POWER-SESSION.md) ·
  [US915 proposal](testing/REPEATER-US915-SETTINGS-PROPOSAL.md)

## 2026-11-15

### OT-0005i Fix pairing retries and late joining found on the boards (I-057, I-058)

The third owner-present board session (2026-11-15, main `ab3642b`, pairing records cleared) found two faults. Both are fixed here.

- **I-058, a regression from PR #268.** `PairingNvsStorage` tracked its keys in a table sized for generations 0-2 and indexed it with only the last generation digit. Raising the capacity to 32 meant the third attempt read past the table; the storage then faulted and the start was refused with reason 9. Board A was refused after 2 accepted starts, which matches this defect; board B was refused after 1, and its log cannot show which allocator check refused, so the board result stays open until the next session. The key mapping now lives in `pairing_storage_key.hpp`: all 8 generation digits, a table sized from `kCapacity`, and any malformed or out-of-range key maps to a guard slot and faults. New `pairing_storage_key_tests` (3 groups) covers every key for generations 0-32 and shows the old index overflowing at generation 3 and aliasing generation 16 to 0.
- **I-057.** Each board sent its first frame (the candidate hello) at most twice, about 2 s apart, and could not answer the peer's repeats after that. The board started second (its person still typing the code) never received the first board's hello. The hello now repeats for the whole 120 s window, up to 30 sends (owner decision D-106); every other frame keeps the D-087 limit of 2. New coordinator group: a joiner 30 s and 100 s late still pairs, and one after the window cannot; it fails 7 checks on the previous coordinator.
- **First independent review (Codex): request changes.** Both boards repeated the hello on the same 5 s schedule; the radios are half-duplex, so in a host model where frames sent in the same instant both get lost, the boards collided on every repeat. The same happened right after the hello: both boards send their next frame together after the shared review step, and with 2 sends each, a collision left one board waiting forever. The roles are now kept out of step: the starter repeats the hello every 5 s and the joiner every 4.3 s; the joiner holds each new frame 0.6 s (more than one frame's airtime at SF7, under 0.3 s) and resends other frames every 2.3 s instead of 3 s; a hello answered because the peer repeated waits at least 1 s after the previous send. New half-duplex group: both start orders, simultaneous start, every start offset 0-20 s in 0.1 s steps, and joins 30-95 s late all pair; joins in the last 10 s of the window are never paired on one side only; with the role offsets turned off the boards never pair (the control). `pairing_coordinator_tests` grows to 14 groups. Also from the review: the key formatter is shared by the storage and its test (`pairing_storage_key::format`), keys are passed as 16-byte arrays, and a reason-9 refusal now logs which allocator check refused (`allocator=`, 1-9; 4 is capacity).
- **Second independent review (Codex): request changes.** Two more faults, found with a model of real airtime:
  - A board stopped resending a frame once it heard the peer's copy of the same exchange. If its own copy had collided, the peer waited forever. A board now resends each frame until a later frame from the peer proves it arrived.
  - A confirmation in the last seconds let the responder commit after the initiator had expired. A board now starts the final exchange only with 15 s of its window left.
  Tracing the new airtime model (frames on air for their SF7 airtime, a busy radio refuses new frames, overlapping frames both lost) found two more causes:
  - boards answered into the rest of the peer's burst; neither board now transmits until 0.5 s after it last heard the peer;
  - the two boards echoed hello answers back and forth; hellos are no longer answered, and nor is any frame already proven received.
  Even so, with 2 sends per frame, 2.1% of 10,000 simulated pairings with random start offsets, review and confirmation times failed from collisions alone; with 4 sends none did, and with 5% random loss 0.4% failed and none was one-sided. Owner decision D-107 raises the limit to 4 sends. A new coordinator group covers different review times on each board, any single lost frame with the joiner 4.4 s late, and late joins (0-119 s in 0.5 s steps) with slow confirmations, which must pair both boards or neither. With the final reserve turned off, 21 of 7,648 of those runs paired one side only (the control). The previous coordinator fails 62 of the new checks. `pairing_coordinator_tests` grows to 15 groups. Also from the review: the key decoder applies the same generation-0-only rule for namespaces 7-10 as the writer, the capacity constant is shared by the storage and its test, and the allocator always reports a failure code when it refuses; the generation storage tests now check the codes.
  Known limit, recorded as I-059: if every copy of the responder's last control frame is lost, the responder is paired and the initiator is not.
- **Third independent review (Codex): request changes.** The 15 s reserve checked only the board's own window, and only for its first control. With A confirming early and B (started 61 s later) confirming at 118 s, B passed its own check, A sent its second control at 119.6 s and expired at 120 s, and B committed at 120.6 s. Every control now needs time left (15 s for the first, 10 s for each later one), measured to the earlier of the board's window and its session's deadlines: the phone request, and the signed invitation's 60 s. `EnrollmentCandidateSession::completion_remaining_ms()` reports them through the adapter. In the new sweep (B confirming from 1 s to 110 s, four join offsets, either role first, and an earlier session deadline on either board), 5 of 2,640 runs were one-sided with only the first-control check and none with the new rule. Also:
  - the board loop now hands received frames to pairing before asking it for a frame to send, so the 0.5 s quiet rule sees them on the same tick (the review showed a queued hello launched 100 ms after a receive);
  - a queued answer is dropped once the frame is proven received;
  - the test radio refuses offers while on air, as the board does, instead of skipping the coordinator.
  With 5% random loss, 2 of 10,000 simulated pairings were one-sided (I-059) and 39 failed on both boards; with no loss, all paired.
- **Fourth independent review (Codex): request changes.** Two more one-sided cases:
  - The board can start after the phone request was admitted (the radio hold), so the deadline the final exchange used could end after the original phone request, which the board enforces every tick. Fixed: the adapter now takes the original request's deadline (`PairingSessionAdapter(session, outer_deadline_ms)`, from `BoardPairingRuntime::start`), and `completion_remaining_ms()` uses the earliest of the three. Also, a control frame, first copy or resend, is offered to the radio only with 3 s left (`final_send_floor_ms`). New tests: an adapter group checks the bound, and the coordinator sweeps every B confirmation time with A's phone request admitted 20 s before A's board started, either role first.
  - The responder sends its last control and then saves; if the save fails or its request is withdrawn after that frame reached the radio, the initiator pairs alone (I-062). Also, a frame already in the radio queue can launch in the same poll that picks up a received frame (I-063). Owner decision D-108: both are tracked for a proper design and do not block the fourth board session.
- **Fifth independent review (Codex, narrow): request changes.** The original-deadline fix passed. The single 3 s floor could block the one resend that repairs a lost final reply: with A's radio holding its transmits until 5.8 s before A's deadline and B's final control lost, A's resend at 2.8 s left was suppressed and only B was paired. The first copy of a control now needs 6.5 s (that copy and one resend), a resend 2 s. New coordinator case: an 8.5 s transmit hold on A starting anywhere from 95 s to 119 s, with B's final control lost once; both boards or neither in every run (8 one-sided runs under the previous single 3 s floor).
- **Sixth independent review (Codex, narrow): request changes.** The 2 s resend floor let A's last resend collide with B's final reply when B's radio had been holding its transmits; the resend floor is back to 3 s (Codex's recommendation, with the 6.5 s first-copy floor). A wider host sweep (an 8.5 s hold on either board at any time in the last 25 s, with and without B's final reply lost) then found one-sided runs with every floor setting tried (11 to 27 of 1,928 runs), so the floors only move the boundary. On the board a hold during a running attempt can only come from the saved region no longer allowing transmit, so `BoardPairingRuntime` now ends the attempt at once in that case. The coordinator test keeps holds on A without loss, and B's final reply lost (checked by content, not a resend of its first control) at join offsets of 0-48 s without a hold: both boards or neither in every run.

Bench admission passes; link-test build 810,784 bytes, no warnings.

### OT-0005i Allow pairing retries and log why a start is refused (I-055)

The second owner-present board session (2026-11-15, main `e6670f5`) stopped at the review step: both boards logged `pairing: start refused`. Every pairing attempt, even a failed or interrupted one, permanently consumes one session generation, and the bench pairing storage allowed only 2. Both boards had used theirs in earlier attempts that day.

- `PairingNvsStorage::kCapacity` is now 32. The worst-case pairing budget is 1,044 NVS entries, about 3% of `ot_state`; the formula is in the code and checked at compile time. A factory reset restores the capacity.
- `EnrollmentCandidateSession::start_refusal()` names the exact check that refused a start: repeated, no request, invalid setup, retained preflight, journal not empty, retained records, stale request, identity, generations, or other. The board logs each refusal with its reason, so a refusal is never a bare "start refused" again.
- A new session test group starts interrupted attempts until the capacity is used, then checks the `generations` reason; 168 session groups pass.

Freeing the records of failed attempts, so retries can never run out, stays open under I-055; it needs its own design and review (R2A-5).

### OT-0005i Fix the board pairing stack overflow; longer startup logo (V1 F5, D-088)

First owner-present two-board pairing session (2026-11-15, main `7b66fcc` on boards A and B): both boards started pairing from the phones, exchanged pairing frames over LoRa in both directions and showed the review pages. Board A then stopped with `A stack overflow in task main has been detected` and rebooted; board B's main task fell to 1,520 free bytes. Board pairing runs the Noise session on the 8,192-byte main task; the confirmation evaluation, which runs the same session crypto, already used 24,576.

- Link-test builds (the only builds with board pairing) now add `sdkconfig.lora-link-test.defaults`: main task stack 24,576 bytes. CMake refuses a link-test build whose resolved stack is smaller, because an existing `sdkconfig` overrides the defaults; build with `-DSDKCONFIG=<build dir>/sdkconfig`. Normal builds keep 8,192.
- The startup logo, with the firmware version (D-081), now stays at least 5 s instead of 1.2 s (owner decision D-088), counted from when the logo is on screen rather than from app entry (independent audit finding). Urgent screens (phone PIN, reset, faults) still replace it at once.

Tests: BLE stack configuration (7, 3 skipped as before) and bench target admission (20 groups) pass. Fresh builds: link test 808,672 bytes (stack 24,576), default 606,464 bytes (stack 8,192), no warnings. The pairing pass waits for a second board session.

### OT-0170a Apply the MeshTrail Android display name

Owner decision D-089 and [Trail #97](https://github.com/Limited-Underground/Trail/issues/97). The Android app uses Limited Underground MeshTrail for the launcher, home-screen accessibility label and notification title. Reset and recovery copy, support-share subjects, and the MeshTrail V1-Test label and log heading use the new name. The existing wordmark image stays for the separate artwork change. Application IDs, signing configuration, version code, Bluetooth UUIDs, the Trail-XXXXXX setup label and saved-state and support formats retain their prior values. The rename follows the local board-session fixes. Phone update verification remains pending.

### OT-0170a Recover the owned board session and retain the pairing code

Part of [Trail #97](https://github.com/Limited-Underground/Trail/issues/97). The 2026-11-15 Note20 session exposed two returning-owner defects and a pairing display defect:

- I-050: When Android accepts the noncreating service bind but supplies no callback, the Activity releases that binding after one second and tries the existing foreground-only owned-board route. A current service callback cancels the deadline.
- I-050: After a returning-owner link failure, Scan again uses the bonded owned-board scan and a fresh protected claim. Logcat showed advertisements from the same board during both failed retries and the later successful connection after restart. The old retry was looking for an unowned setup advertisement.
- I-052: The initiator's six-digit code remains visible while the Device panel waits for the board and during the admitted window. It is held in memory and is cleared on refusal, expiry or panel dismissal. The board still owns the confirmation and result.

The four focused regressions failed on the unchanged base. Post-fix validation is recorded in the task report. The candidate has not been tested on phones.

### OT-0178a Show the MeshTrail name on the board (D-089)

Owner decision D-089 renames the product to Limited Underground MeshTrail. On the Heltec V4:
- The startup logo keeps the LIMITED UNDERGROUND top line and replaces the retired LT/TRAIL art with the new Linked Route symbol (owner decision D-091) and the MeshTrail wordmark. In one colour the three nodes have a thin gap so they read as dots on the route. The bottom row stays blank for the firmware version (D-081). Bitmap SHA-256 `e6a3e6ff...6227`.
- The reset question reads "ERASE MESHTRAIL DATA?" (21 characters, one row) on both display paths.

The Bluetooth setup label `Trail-XXXXXX`, identifiers, storage and protocol are unchanged. Host tests pass (startup display 19 groups, Heltec OLED presentation 8, OLED presentation 9, bench target 20). Default build 606,464 bytes, no warnings. Not flashed: renamed firmware goes on the boards only after the F5 R2 pairing passes.

### OT-0175a Messaging checklist for Trail issue 158

Closes checklist scope only: [Trail #158](https://github.com/Limited-Underground/Trail/issues/158). See the [acceptance checklist](testing/OT-175-MESSAGING-ACCEPTANCE-CHECKLIST.md). Defines typed and quick-status host and future device cases, evidence fields and refusal/recovery criteria. No case was run; parent and device acceptance remain open.

### OT-0005i Start first board pairing from the app (V1 F5 R2b)

Part of [Trail #232](https://github.com/Limited-Underground/Trail/issues/232). The Device tab lets an authorized owner start or join first board pairing. Start generates a six-digit code and Join accepts the same code, including leading zeros. Android sends action 6 with the selected role and code over the existing protected BLE configuration lane, clears the input on send, and shows the two-minute window after admission. A correlated firmware reply distinguishes Busy, Policy Denied and Unavailable. Silence uses the existing timeout with no automatic resend. The owner still compares fingerprints and confirms the pairing on each board.

Validated offline against main at 3999660 (PR #255): 114 protocol tests, 622 Android debug unit tests including the pairing UI, and 23 Android operational-release admission groups passed. The owner-present two-board session and the later authenticated message exchange remain pending.

### OT-0178a Show the firmware version on the startup screen

Owner decision D-081. The Heltec V4 startup screen now shows the firmware version on the bottom row of the Trail logo, which the artwork leaves blank. The text is "FW <version>", with "FW R<n> <version>" for a Firmware Loader release. It is the same version the boot log reports (`esp_app_get_description()`), for example "FW C486A42A-DIRTY" for a development build from uncommitted changes.

New `draw_text_row` in the OLED presentation component draws one sanitized row, clipping long text with "~". `oled_presentation_tests` grows to 9 groups. The bench target admission now pins the logo-copy drawing and checks that the logo's bottom row stays blank. Builds: default 606,464 bytes, link test 808,672 bytes, no warnings. Showing the version in the app may wait until after V1 (D-081).

### OT-0005i Show board pairing on the screen (V1 F5, step R2a)

The board's normal screen now shows the pairing state in place of the group/location row:
- "PAIRING..." while an attempt runs;
- then "PAIRED - THIS BOARD" or "PAIRING FAILED" for 60 seconds.

The wording does not claim the other board committed; that point came from the R2a review. The new `BoardPairing` field in the OLED presentation snapshot defaults to `none`, so every other frame is unchanged. Exclusive surfaces (factory reset, failure, region required) keep priority. `oled_presentation_tests` grows to 8 groups. The heltec presentation tests and the bench target admission (20 groups) pass. Builds: link test 808,000 bytes, default 605,792 bytes, no warnings.

### OT-0176a Location sharing checklist for Trail issue 159

Closes checklist scope only: [Trail #159](https://github.com/Limited-Underground/Trail/issues/159). See the [acceptance checklist](testing/OT-176-LOCATION-SHARING-ACCEPTANCE-CHECKLIST.md). Covers requirements 6 and 7 and records open design/code differences. No design change or device execution; parent and device acceptance remain open.

### OT-0170a Reconnect to the owned board and refresh device status

- I-023: On a cold launch with Nearby Devices already granted, the visible app can recover the user's board using Android's bond inventory and the bounded owned Trail service scan. A unique candidate still has to pass the existing protected claim and snapshot. The temporary binding ends when the app leaves the foreground. No board identity is saved by Trail, and no background service is started on launch.
- I-023: The first Find device tap requests Nearby Devices. A denial explains how to continue through app settings, and offers another request when Android permits it. The broader wording work remains separate.
- I-045: The selected board configuration profile reuses its protected status request about every 30 seconds and on foreground return. A single shared command lane guards each request. Stale, contradictory and expired replies leave the displayed status age unchanged.

Offline host validation passed with 111 protocol tests, 631 app tests and 23 Android admission scenario groups. Both unit suites had zero failures, errors or skips. The two-phone and two-board checks remain pending. Scope tracked under [issue #97](https://github.com/Limited-Underground/Trail/issues/97).

## 2026-11-14

### OT-0005i Fix the R2a review findings before the board session (V1 F5)

An independent review of PRs #253 and #254 asked for changes. The fixes are listed in [F5-R2-BOARD-PAIRING-PLAN.md](security/F5-R2-BOARD-PAIRING-PLAN.md#independent-review-and-fixes-2026-11-14):
- **Lost final control:** commit now waits for radio acceptance, and the runtime keeps answering the peer for 15 s after a local commit.
- **Send accounting:** sends count only when the radio accepts them, and an attempt starts only when transmit is permitted (owner decision D-087: 120 s window, 2 sends).
- **Cancellation:** every tick re-reads the exact phone request, and a stopped radio ends the attempt.
- **Reset fence:** a storage lock for factory reset from the BLE side.
- **Storage:** mounted once per boot.
- **Rejection reply:** a correlated rejected result for a refused pairing request, with a new `busy` reason (7), so the app can tell busy from silence.

Tests:
- `pairing_coordinator_tests` grows to 12 groups (final-control loss with and without linger, refused offers not counted, commit waits for acceptance, held transmit spends nothing).
- `companion_semantics_tests` grows to 17 groups (busy and rejection bytes). Its summary line had printed 15 since PR #253; now corrected.
- `pairing_session_adapter_tests` reports radio acceptance.
- Bench target admission pins the reply mapping. The OT-0005i composition pins are updated for the codec change.

Builds: link test 807,712 bytes, default 605,648 bytes, no warnings.

### OT-0005i Compose first board pairing in the product firmware (V1 F5, step R2a, slices 4 and 5a-5c)

Plan: [F5-R2-BOARD-PAIRING-PLAN.md](security/F5-R2-BOARD-PAIRING-PLAN.md). Follows the request role and code, LoRa frames and coordinator from PR #253.
- [`pairing_session_adapter.hpp`](../firmware/components/security_evaluation/include/opentrail/pairing_session_adapter.hpp) connects the coordinator to the enrollment session:
  - converts each session value to and from its exact frame payload, with explicit little-endian fields;
  - drives the local steps through the session's review observer: own key, peer key and transcript, each confirmed by a press on the board;
  - adds no trust decision.
- [`pairing_nvs_storage.cpp`](../firmware/targets/heltec_v4_bench/main/pairing_nvs_storage.cpp): owner decision D-086. The pairing records need about 204 NVS entries and do not fit the default NVS. They go in a standard NVS instance inside the existing 1 MB `ot_state` partition (`nvs_flash_init_partition_ptr`), opened only when pairing starts and modelled on the board-tested evaluation storage. Factory reset unmounts it before erasing `ot_state`. No partition table change.
- [`board_pairing_runtime.cpp`](../firmware/targets/heltec_v4_bench/main/board_pairing_runtime.cpp) starts one enrollment session per admitted product pairing request:
  - It mirrors the phone request into an app-task owner. The phone request keeps governing, through a locked GATT snapshot (`companion_pairing_request_snapshot`) that reports the authority unavailable once that request ends.
  - It hands the board identity from the load-only boot owner to the session.
  - The review uses the existing BOOT/OLED arbiter.
- `app_main`, in link-test blocks only:
  - services the runtime and sends its frames when transmit is permitted (D-079);
  - passes non-beacon frames to it;
  - pauses beacons while pairing;
  - closes pairing before factory reset.
  The radio build adds the confirmation evaluation's supporting sources and refuses to be combined with it.

Tests and builds:
- New `pairing_session_adapter_tests` (security matrix): two real sessions pair over a simulated link with three presses per board; pairing survives a lost frame early and late; a different code never pairs; a mutant corrupting one offer field fails.
- Bench target admission: 20 groups. Factory-reset storage admission passes.
- Builds: link test 807,008 bytes, default 605,616 bytes, no warnings.

Not yet run on a board. The phone side (R2b) and an OLED status line are still to come.

### OT-0005i Start first board pairing: request role and code, LoRa pairing frames and coordinator (V1 F5, step R2a)

Plan: [F5-R2-BOARD-PAIRING-PLAN.md](security/F5-R2-BOARD-PAIRING-PLAN.md). Pairing starts from the phone (D-082) and runs over LoRa (D-076). Owner decision D-085: the phone that taps Start pairing shows a 6-digit code, and the other phone types it on Join pairing. Each phone sends its role and the code, which becomes the pair's group number. A peer board never selects either. Existing enrollment owners are reused; this change adds three slices:
- Action 6 (`start_enrollment`) now carries the role at byte 16 and the code little-endian at bytes 17-19, validated in the codec ([`companion_enrollment_role.hpp`](../firmware/components/companion/include/opentrail/companion_enrollment_role.hpp)). `SelectedEnrollmentRequestOwner` keeps them; evaluation requests carry neither.
- [`pairing_frame.hpp`](../firmware/components/protocol/include/opentrail/pairing_frame.hpp): a 6-byte header (`OP`, version and type, code) and an exact payload size per session message. The invitation travels as payload and signature, so the largest frame is 194 bytes, under the 255-byte radio MTU. Frames with another code are ignored.
- [`pairing_coordinator.hpp`](../firmware/components/protocol/include/opentrail/pairing_coordinator.hpp): each board's fixed script, in the order of the two-endpoint session tests. It buffers early frames, repeats while waiting (at most 2 sends per frame, D-078), and answers a repeated peer frame with exactly the frame that peer still needs. It never decides trust: the enrollment session authenticates every payload.

Tests: `companion_semantics_tests` (15 groups, one new), `selected_enrollment_request_owner_tests` (one new group), new `pairing_frame_tests` (4 groups) and `pairing_coordinator_tests` (8 groups, including recovery from any single lost frame; a mutant without repeat answers fails 11 checks). The bench target source checks (20 groups) pin the role and code admission. The security matrix's enrollment candidate preparation group (45) passes. The product firmware builds with no warnings. Not yet done: the session adapter, the target composition and the two-board session.

### OT-0318a Show the Android app build beside Bluetooth

Owner decision D-080 adds the exact app build to the status strip, on by default. Gradle generates a version and source-commit label, marks an uncommitted tree with `-dirty`, includes non-release build types, and reports `unknown` when Git cannot establish the source. The owner approved a small App settings section on the existing Device tab because there was no app-settings screen; its show/hide switch uses phone-local SharedPreferences and needs no device connection. After the first install the owner reported that the front camera covered part of the label, so it now sits on its own line under the status icons, and the layout test checks that it is below every icon. D-081's firmware version is not added to the app. With the missing test libraries downloaded (owner approved), `:app:testDebugUnitTest` passes 617 tests with 0 failures, including the 11 new formatting, persistence and 360 dp and 1440 px layout tests. The debug-key-signed build of `330810f` is installed on the Note20 and the S24 (same SHA-256 on both), and both show `1.0.0-dev · 330810f · debug` clear of the camera. No device, protocol or Bluetooth behavior is changed.

### OT-0005i Fix the product LoRa driver findings from the R1 review (V1 F5)

An independent Codex review of the R1 driver asked for changes before it carries pairing or Packet-v1 traffic. All six confirmed findings are fixed:
- F1 (High), TX launch could block forever on the radio's BUSY line. With the radio enabled, the product build now replaces RadioLib's two affected translation units with the same pinned, SHA-256-checked bounded copies the evaluation targets use (`tools/pair_radio_driver_source.py`).
- F2, a queued transmission discarded a frame that had already arrived. The driver now stops reception and collects any completed frame before TX staging clears the flags and the FIFO.
- F3, a stale header error dropped a valid frame. It now uses RadioLib's rule: a header error counts only without a valid header.
- F4, the region was checked at enqueue. The driver now asks a transmit grant at every launch (D-079: region US915 saved) and drops and counts a frame that is no longer permitted; without a grant it never transmits.
- F5, a completed transmission serviced late became a permanent fault. Completion is now inspected before the time limit is applied.
- F6, the bench target test's LoRa filter accepted `#else` and extended conditions. It now accepts only exact opt-in blocks and has regression cases for both bypasses.

New `tests/host/heltec_v4_lora_driver_tests.cpp` (6 scenario groups) runs the real driver against stubs that model the chip's flag behavior (`tests/host/heltec_v4_lora_stubs`). A mutation check re-creating each finding was caught 9 of 9 times. The bench target test has 20 groups, including the filter and bounded-RadioLib checks. A bench diagnostic in the link-test build logs the raw packet-status bytes and the status replies served to a phone: on the boards the chip reports packet RSSI 0 (raw `00 3x 00`), and a phone that connected seconds after a board restart got GNSS "unknown" for the whole session because the app reads status once per connection.

## 2026-11-13

### OT-0005i Put the LoRa radio in the product firmware, with a bench link test (V1 F5, step R1)

Owner decision D-075 (hardware first) moves Trail to V1 item F5, authenticated one-to-one messages between two boards. The product target `heltec_v4_bench` had no LoRa code. [`heltec_v4_lora.hpp`](../firmware/targets/heltec_v4_bench/main/heltec_v4_lora.hpp) adds a continuous SX1262 transport (the `RadioTransport` interface), adapted from the OT-234 evaluation driver that passed a two-board handshake on 2026-09-15, with the same close-bench profile (915 MHz, 125 kHz, SF7, CR 4/5, sync word 0x12, 2 dBm). RadioLib 7.7.1 is pinned as in `heltec_v4_radio_diag`. The opt-in build `-DOPENTRAIL_LORA_LINK_TEST=ON` (development builds only) starts the radio and sends an unauthenticated 21-byte beacon about every 5 s ([`lora_link_test.hpp`](../firmware/targets/heltec_v4_bench/main/lora_link_test.hpp)); each board logs the beacons it hears with RSSI and SNR, and the screen footer shows the LoRa TX/RX arrow. Normal builds do not start the radio. `tests/host/lora_link_test_tests.cpp`: 3 scenario groups. The bench target admission test now admits the new files and allows LoRa code in the application only inside `OPENTRAIL_LORA_LINK_TEST` blocks. Not authenticated messaging. On 2026-11-13 it passed on boards A and B (owner present). Only the app region was written, after `verify-flash` matched the installed apps to their restore files. Beacons went both ways with no receive errors and no resets: A sent 173 and heard all 88 of B's, B heard 87 of A's, SNR about +12.5 dB. The phone stayed connected to A over Bluetooth. Found: the RSSI field always reads 0, and the test transmits although the board shows "region required". Both are now fixed. The packet status is decoded from the chip's reply in [`lora_packet_status.hpp`](../firmware/targets/heltec_v4_bench/main/lora_packet_status.hpp), because RadioLib 7.7.1 `getRSSI()` returns the third status byte instead of the packet RSSI. The link test transmits only when region US915 (catalog id 1) is saved: owner decision D-079 makes that the transmit grant. It follows [decision 0104](decisions/0104-freeze-ot169-v1-user-experience-profile.md) and, for US915, replaces [decision 0110](decisions/0110-protected-region-selection-without-transmit-authority.md)'s rule that a saved region is not a transmit grant. Host tests: 5 scenario groups.

### OT-0305 Implement group frames, receiving and delivery state on the host (group design step 3a)

First part of step 3 of the [V1 group design](security/GROUP_PAIRWISE_V1.md#implementation-order), in the delivery component (host-only): [`group_frame.hpp`](../firmware/components/delivery/include/opentrail/group_frame.hpp) encodes and strictly decodes the 14-byte group header (version, body length, roster version, digest prefix, message number; big-endian) with a body of 1 to 80 bytes (94-byte plaintext at the Heltec V4 MTU) and strict UTF-8 for texts. [`group_inbox.hpp`](../firmware/components/delivery/include/opentrail/group_inbox.hpp) holds the receiving rules (members on the newest roster with an active pair only; newer roster held back; same version with another digest refused; positions refused when the location rule is off; each message shown once per sender and number, with gaps counted and filled by late arrivals; a reused number with different content shown as a conflict) and the sender's delivery state per member for up to 16 sent messages (the oldest complete one is dropped first, otherwise the oldest). `tests/host/group_frame_tests.cpp`: 10 scenario groups; a mutation check of 35 rule removals was caught. A Codex review accepted it with two low findings (delivery retention wording; a test fixture that kept a pointer into a copied buffer), both fixed, plus window-boundary and number-limit regressions. Not yet: durable message numbers, durable receive state, the indexed per-pair storage and factory-reset coverage (step 3b), and the group acknowledgement format. No device was touched.

### OT-0305 Implement group pair setup on the host (group design step 2)

Step 2 of the [V1 group design](security/GROUP_PAIRWISE_V1.md#implementation-order), without the handshake suite or key derivation (not selected), in [`group_pair.hpp`](../firmware/components/identity/include/opentrail/group_pair.hpp): one `PairOwner` per pair of non-admin members runs the start / reply / confirm exchange in which both identities sign one binding (group name, roster version and digest, epoch, both fingerprints in role order, both fresh session keys, both challenges, both boot tokens, lifetime), so each side holds its own challenge signed back by the peer. The owner needs the older member's acceptance and the newer member as starter for a first pairing, history for this membership for a rekey, settles crossing starts atomically, answers a budget of distinct verified starts per window, and keeps the durable steps (verified binding, ACTIVATION_POSSIBLE, commit) private; an interrupted attempt is retired and never resumed. The roster's member acceptance tap and fingerprint lookup support it. A first version (`9176227`) was reviewed before merge; see below.

Independent review of that version (read-only, by a reviewer who did not write the code) rejected it with ten confirmed findings: loose objects the caller wired together let a cached authority, a retained ledger or a retired attempt still produce a verified binding after removal, re-addition or restart; numeric ledger steps committed without evidence; the confirm signer was not pinned; an unheard old start could reserve an epoch and use the answer budget; the responder restarted the lifetime; crossing starts could reuse a number; unverified roster hints were acted on. The step was redesigned as one pair owner per pair, with owner decisions D-072 (epoch used only on a verified binding; catch-up of one) and D-073 (60 s per side). A second review of that redesign (`485b81a`) rejected it again: two lost confirms in a row left the boards two epochs apart, a bound attempt could still activate and commit after removal, a substitute roster object or a duplicated or moved owner could complete a second binding, replayed starts could displace the live answer, cached replies escaped the budget and a roster change, an expired or ineligible own start still won a crossing, and caller-supplied challenges could be reused. The final design makes `GroupState` the single authority (roster and pair records together; it is neither copied nor moved); applying a roster ends records of removed or re-added members and drops affected attempts; activation and commit take the exact epoch and recheck the roster; a start at used + 2 proves the peer's progress so the gap stays at most one; crossing ignores expired starts and lets an introduced pair start beat a rekey; up to three pending answers are kept; repeated replies are budgeted and checked against the roster; challenges come from the board's random source. `tests/host/group_pair_tests.cpp`: 20 scenario groups, with the probes of both reviews as regressions. A third review (`29162d6`) rejected that design for a signed catch-up claim alone moving the responder's floor (settled by owner decision D-074: a start signed by the peer counts as proof of the peer's progress; only that peer can claim it, so a dishonest member only harms its own pair), a delayed start retiring activation intent, old starts evicting a live answer after the budget window reset, cancel leaving pending answers live, epoch-only activation selecting a later membership's binding, a reentrant signer changing the roster mid-step, and distrust keeping pair records. Fixed: activation intent stays until a new binding verifies or restart, and a board holding it may start a rekey; live pending answers are never displaced; cancel retires pending answers; activation and commit name the binding by id; pair steps refuse nested roster changes; a conflict drops unfinished work and stopping trust ends the pair records. A fourth review (`d72c56c`) confirmed D-074 is implemented as decided and rejected the step for: move assignment letting a kept binding id select another group's binding, a signer callback moving the group state or changing the caller's message so that an issued binding did not match its signatures, and an older activation intent still committing after a catch-up proved a later epoch. Fixed: the group state can no longer be moved, binding ids are unique across all groups, every pair step copies its incoming message before any callback, and commit (like activation) is refused once a later epoch is used; the design now states the pending-answer and roster-conflict exceptions exactly. A fifth review (`82aae0d`) accepted the step for the host scope with no new confirmed defect; its one low note (an input stored inside the output result) is handled by copying inputs before clearing the output. `tests/host/group_pair_tests.cpp`: 22 scenario groups including the probes of all five reviews. Mutation check: all deliberate rule removals are caught except second checks that applying the roster already guarantees. No device was touched.

### OT-0305 Implement the signed group roster on the host (group design step 1)

Step 1 of the [V1 group design](security/GROUP_PAIRWISE_V1.md#implementation-order): the roster record, digest chain, signature domain and member acceptance rules, including roster conflict, in [`group_roster.hpp`](../firmware/components/identity/include/opentrail/group_roster.hpp) (identity component, host-only). The signature, digest and fingerprint primitives stay behind an interface because the design selects none; the version-1 byte layout is a candidate (a 6-member roster with 16-byte aliases is at most 439 bytes, within 5 frames of 94 bytes). Acceptance pins the admin identity and group ID; checks the signature before anything else, so unsigned look-alikes change nothing; refuses stale rosters; treats the same version with a different digest, a broken chain, or a member history that disagrees across a gap as a roster conflict that blocks changes until the user keeps the current roster or stops trusting the group; and stores a roster that removes this board before it leaves. The first 14 scenario groups in `tests/host/group_roster_tests.cpp` use a labelled test-only crypto stand-in, and a mutation check of 18 rule removals was caught by the tests. Not yet: binding additions to the admin board's in-person enrollment receipt, durable storage, and the selected primitives. No device was touched.

Independent review of PR #248 (read-only, by a reviewer who did not write the code; workspace file `REVIEW-PR248.md`) rejected the first version with seven confirmed findings, all fixed in the same PR: a board now remembers the versions and digests it has seen and flags a later contradicting roster (a fork across a gap was otherwise missed when its branch point was in versions it never saw; the remaining limit is now stated in the design's "Roster conflict"); an exact replay of a conflict the user dismissed is ignored instead of blocking the group again; member fingerprints are recomputed on acceptance and two keys with one fingerprint are refused; group ID 0 is reserved; successor builders compute the predecessor digest from the signed current roster; C1 control characters are refused in aliases; and a failed encode writes nothing. Also from the review: a join can set a minimum roster version, the header states the requirements on the primitives (strict, non-malleable signatures; enrollment's fingerprint derivation), and the design states sign, store, read back, then send. 23 scenario groups pass; a mutation check of 26 rule removals is caught.

### OT-0251 Replace the November 2 freeze wording with the current development rules

The owner ended the November 2 product freeze and its November 3 and November 4 exceptions on 2026-11-11 and approved this documentation update on 2026-11-13. The [working contract](../CONTRIBUTING.md#working-contract), `AGENTS.md`, the README files and the current reading guides now state the current rules: development is active; priority is Trail Firmware, then Firmware Loader, then Trail Android; device sessions, pushing, merging, signing keys or credentials, and releases each need the owner's approval first; Wio Tracker work may start under the device playbook. `tools/check_repository_docs.py` no longer requires the word "frozen" in the entry documents. Dated history keeps its original wording. No device was touched.

### OT-0251 Make the bench build independent of the checkout folder

A clean checkout reproduces the bench configuration: `idf.py set-target esp32s3` generates an `sdkconfig` identical (apart from comments) to the ignored local one. The same commit (`8f3c18a`, generation 2) built from two folders gave images that differed only in the recorded ELF SHA-256 and the image checksum, because debug information held the checkout path for the shared components outside the project folder. The bench target now maps the Trail root to `/opentrail` (`-ffile-prefix-map`); the [target README](../firmware/targets/heltec_v4_bench/README.md#building-from-a-clean-checkout) describes the clean build. No device was touched.

## 2026-11-12

### OT-0251 Add a release generation and boot identity line for the Firmware Loader

The Firmware Loader's first signed release (workspace decision D-063) needs the board to say which release it runs and that it started correctly. The bench target now has a build option `OPENTRAIL_RELEASE_GENERATION`, which defaults to 0, meaning a development build. After the boot self-check passes, it prints `lu_ident generation=<n> version=<app version> partition=0x<offset> self_check=PASS` and repeats it with every heartbeat, because the USB port reconnects after a reset and the Loader may reopen it late. Described in the [target README](../firmware/targets/heltec_v4_bench/README.md#release-generation-and-boot-identity-line). The bench target built with ESP-IDF v6.0.2 with no warnings. Its bootloader and partition table are byte-identical to the `ce6048c` build now on board A, and the app grew by 304 bytes. No device was touched.

### OT-0306 Revise the pairwise group design after security review

An independent, read-only security review of [GROUP_PAIRWISE_V1.md](security/GROUP_PAIRWISE_V1.md) found the design acceptable with ten required changes. The largest: traffic keys are never kept across a restart (accepted enrollment rule; keys live only in memory), so every reboot needs a rekey, which the first version did not handle. Following owner decision D-059 (workspace records), revision 2 adds automatic rekey for all V1 pairs after a reboot or recovery, retire-and-redo recovery of interrupted pairs, a fully specified introduced-pair binding with a typed authority, rosters identified by digest and chained to the previous roster with a visible roster-conflict state, additions only from the admin board's own in-person enrollment receipt, a one-tap acceptance of each new member by every member, local "stop trusting the group", a signed group-closed statement, roster delivery with progress, a 10-minute stop on positions to silent members, per-board limits of 4 groups and 8 conversations, a storage plan, proposed Packet-v1 type values and a 14-byte group header that leaves 80 bytes for a group text at the 154-byte Heltec MTU.

The enrollment design's top note now lists its three V1 amendments explicitly, and group lifecycle v0 is marked superseded for V1 groups apart from the rules the new design keeps. Documentation only: no code, build, device or crypto selection.

The same reviewer re-checked revision 2: still acceptable with listed changes, 7 of 10 met. This commit adds its follow-up fixes: an "added in" roster version and a rekey start rule for every pair, acceptance of a signed roster across a version gap, replay protection so an old rekey start cannot freeze a working pair, naming of outside-group conversations, the digest prefix as an early warning only, and rekey triggers limited to boot and recovery. A roster (about 390 bytes) does not fit one 94-byte frame; owner decision D-060 allows splitting roster transfer only (5 fragments, reassembled with the bounded protected reassembler), while texts stay one frame. Group-pair acknowledgements are proposed at 16 bytes instead of the profile's fixed 8, to carry the roster version and digest prefix.

### OT-0306 Propose the pairwise group design

The accepted security designs cover two boards only: OTSL0 allows exactly two members with pairwise unicast, and the accepted enrollment design requires an in-person fingerprint check for every pair. Following owner decisions D-057 and D-058 (workspace records), [GROUP_PAIRWISE_V1.md](security/GROUP_PAIRWISE_V1.md) proposes V1 groups of up to 6 members built from pairs: a group message is sent once to each other member over that pair's link, with no group key. A new member pairs in person with the group admin only; the admin's board signs a complete, versioned roster, and the other pairs are set up from the identities in it without a human step. Removal publishes a new roster and deletes only the removed member's pairs. Groups that share location need fast radio settings and a position interval of at least 60 seconds (estimated channel use for 6 members at SF7/125 kHz about 20% with busy text, about 64% at SF9).

The proposal amends two accepted rules (per-pair in-person verification; whole-group epoch advance on revocation), so the group lifecycle and enrollment documents now point to it. It lists seven review questions and needs an independent security review before implementation. Documentation only: no code, build, device or crypto selection.

### OT-171 Name the Heltec V4 in Android's Bluetooth list

Android listed every Trail board as "nimble": the firmware started the NimBLE GAP service but never set a device name, so the stack default was used, and testers could not tell which pairing to forget after a reset. Following owner decision D-056 (workspace records), the Bluetooth device name is now the device name saved from the app; until one is saved it is `Trail-XXXXXX`, the label this boot already shows during setup; an owned boot without a saved name uses `Trail`. Owned advertising is unchanged and still carries no name; only a connected client can read the Device Name characteristic. The main loop requests the name and the NimBLE host task applies it, so the characteristic is never changed under a read. `CONFIG_BT_NIMBLE_GAP_DEVICE_NAME_MAX_LEN` is raised to 96 to match the saved-name limit, and the default name is `Trail` instead of `nimble`. A factory reset already erases the saved name, so a reset board is named by its new setup label.

Results: Heltec V4 bench build passes (ESP-IDF 6.0.2, 604,944-byte app). Startup display host tests 19/19, including the new naming group; bench target checks 19/19; reset composition 27/27; raw-byte checkout 291/291 with the sdkconfig register updated; BLE stack configuration checks pass. Not yet tested on a board, including whether Android refreshes a paired board's name after a rename.

### OT-0170a Confirm phone indications so a restarted Heltec V4 reconnects

After a Heltec V4 board restart, the bonded Android phone reconnected about one second later and then dropped the link with `BLE-GATT-PLATFORM-FAILURE`. Phone and board logs captured together on board A (Samsung Note20) show the cause. On a bonded reconnect Android sends the board a Service Changed indication (ATT 0x1D). The bench target was built without the NimBLE GATT client, so NimBLE had no handler for it and answered with an ATT Error Response. Android matched that error to its own pending service discovery request, ended discovery with an empty database, and the app's profile check failed. The same happens after any disconnect while the phone's own GATT database has changed, not only after a restart.

The fix enables `CONFIG_BT_NIMBLE_GATT_CLIENT` so NimBLE confirms the indication. ESP-IDF 6.0.2 only offers the client with `CONFIG_BT_NIMBLE_ROLE_CENTRAL`, so that is enabled too. Target sources still never scan, connect out or start a client procedure, which the existing source check enforces; the received value is ignored. The build script and target checks now require both selections, and the raw-byte register is updated for the two changed files.

Results: Heltec V4 bench build passes (ESP-IDF 6.0.2, 604,128-byte app, about 12 KB larger). Bench target checks 19/19, reset composition 27/27, raw-byte checkout 291/291, BLE stack configuration, radio diagnostic and dependency boundary checks pass. On board A with the fix: pair, then RST; the phone reconnected four seconds after boot, the session was authorized and the link stayed up. The lowest free main-task stack seen fell from 4,544 to 3,280 bytes and should be watched. A separate test build of the app failed right after pairing by reading the service list before Android's post-bonding discovery finished; that is an app issue and is not changed here.

## 2026-11-11

### OT-0168c Fix Heltec V4 reset refusal and pairing clock rollback

Bench sessions on board A (Heltec V4, app-only image over `main` 5758ee0) found two defects in the button factory reset. First, a reset right after pairing in the same power-on was refused: the reset executor kept the "unowned" view it read at boot. `DeviceFactoryResetExecutor::refresh_idle_ownership()` now re-reads the marker and the user and bond domains before a reset is prepared, from both the button path and the app reset authority. It is read-only, only valid in the idle phases, and leaves the phase unchanged on any read failure, a present marker or a mixed state. Second, the failure screen after some resets was `clock_rollback` in the pairing window: timestamps were taken outside the pairing lock on the main loop and NimBLE tasks, so an older one could arrive after a newer one. The runtime now passes every pairing-window time through one monotonic view under the lock. Failure stops now log their site and error code, and the bench target logs the reset commit result; the NimBLE runtime stays log-free.

Results: Heltec V4 bench build passes (ESP-IDF 6.0.2). Host: reset executor 21/21 with two new tests, app reset authority 7/7, reset gesture 10/10, reset storage, bench target source checks 19/19, reset composition 27/27. The full local host matrix passed except `enrollment_candidate_capture_runner_tests`, which exceeded its 300 s limit under load and passes alone. Bench: four button resets with the fix (three right after pairing), all clean into a fresh PIN. `DEVICE_FACTORY_RESET_V1.md` now states that the control is ignored while the pairing PIN is shown. Phone reconnect after a board restart and the app-initiated reset retest remain open.

## 2026-11-10

### OT-0312 Integrate the accepted typed-text carrier on the host

T-0072 implements D-035 TEXT-CARRIER-V1 without changing OTXT, OTY0 or crypto. The four records retain kinds0a/8c/8d/8e, exact single-fragment sizes and the148-byte record /151 ATT MTU ceiling. Exact shared vectors include13 goldens and23 faults; nine fault records are structurally valid and require live context refusal rather than decoder authority. The accepted OTXT fixture remains unchanged and byte-exact. Invalid Unicode, empty/oversize text and over-limit templates have visible refusal; no truncation or fragmentation occurs.

Messages forwards typed drafts or selected free-text templates through the existing Activity/binder/session owner/controller/runtime. Only a current provider proof from the completed OTY0 adapter supplies the immutable sender/recipient/group/epoch/membership binding. A Boolean-only provider, UI selection, received event or cached observation cannot admit text. The existing command allocator stays above the accepted OTY0 exchange, and OTE0/text events share one cursor. Receive is current-session and counter-bound. Matching delivery evidence alone supplies protected-peer ACK; write, queue, TX, timeout and unknown never do. Fixed quick statuses and template persistence/order policy are preserved.

Focused tests exercise the actual OTY0 wire adapter, opaque handles, all seven lifecycle invalidations, shared cursor/replay/gap, result/event races, terminal outcomes, fixed expiry, counter exhaustion, owner forwarding and the composed UI. First-run failures exposed incomplete containment and a host fixture callback-generation assumption; corrected with evidence retained. Android callback generation is independently bound and is not equated with device/session generation. The maintained full protocol/debug/release JVM, lint and documentation matrix qualifies this exact host draft; owning issues record source/head and CI.

PR #224 was normally adopted at8aee75e17b43d67f0e221cc4aa488dcd8c679559 after all seven checks passed at its exact approved8552b4da692ccd5bd3a042d78f1b00c883de8d7c. This twenty-file topic begins there. Firmware does not implement the carrier yet: interoperability is proven only against shared host vectors, production stays disabled/default-null provider, and real issuer/pins/target/security/physical acceptance remains separate. Full OT-0312, OT-0313 and OT-0314 stay open. No device, BLE/RF, signing/release, firmware change or Ready/merge is included.

### OT-0312 Add the OTXT v1 payload codec

T-0066 implements only the protocol payload accepted under D-024: OTXT version1, reserved flags0, exact unsigned big-endian length and 1–90 strict UTF-8 bytes. Encoding refuses unpaired UTF-16 surrogates, empty/oversize input and smaller admitted whole-frame budgets. Decoding refuses malformed/overlong UTF-8, wrong domain/version/flags and missing/trailing bytes. No normalization, replacement, truncation or fragmentation occurs.

The portable fixture copies every golden/fault ID and exact payload/frame bytes from T-0042's frozen JSON (SHA-256 b88a38379c914c38319e19a324633e3086d5b43d42e3024ca8ef43939998b77d). Three goldens round-trip byte-exact; fourteen malformed payload cases refuse; the lower-link-budget vector refuses in both directions. Six outer Packet faults are tested only as non-payload domains, with an independent valid-payload control: this codec performs no Packet authentication, replay, recipient or fragment admission. Additional tests cover 89/90/91-byte ASCII/multibyte/supplementary boundaries, strict scalars, unsigned lengths and extreme budgets. Protocol, lint and documentation results are bound to the exact draft on #116.

The isolated topic begins at main 6d72cfd8ec74729a0c7e0c1a1b6ef8c3c5fe9f30 after normal adoption of PR #223. App-module source and its fixed-status behavior are unchanged. T-0065's protected BLE text carrier is still a proposal; no composer, send/receive, template or firmware binding is added. Production profile6/default-null authority and free-text sending remain disabled. Full OT-0312 stays open; this draft supplies no device, BLE/RF, signing/release, Ready or merge acceptance.

### OT-0313 Bind fixed quick statuses to the inactive authenticated path

T-0040 narrows the text-blocked continuation to the existing four firmware meanings. Messages maps only exact known status labels, including matching saved templates; other built-ins and free text remain editable/local but their Send controls are visibly disabled. Template storage, limits, order and save-failure behavior are unchanged. The ordinary text format remains F-005, not an invented encoding.

The dedicated runtime lane requires its current opaque attachment handle and rechecks the accepted OTY0 provider proof before using the existing OTA0 action path. It cannot fall back to legacy/local transport. Received OTE0 records retain strict format, nonce/generation and live-proof checks. Existing request-correlated queue, TX and protected-peer-ACK observations remain distinct; neither a template nor a successful platform write means delivered. Attachment retirement hides old received/progress state and makes old UI handles unusable.

Focused host tests use the actual B1 codec and completed adapter exchange with the frozen producer-wire fixture, existing OTA0/OTE0 byte layouts, malformed/boundary cases, expired/revoked/foreign-handle refusals, owner forwarding and composed UI. Initial compilation caught a missing import, corrected within scope; that failure is preserved. The maintained full Android JVM/lint/documentation matrix qualifies the publication candidate. Host fixture pins are supplied inputs, not physical authentication or target acceptance.

PR #221 was normally adopted at a9802721249d378fcb4ec52e27f7a82738fe4536 after all seven checks passed at its exact owner-approved head. T-0040 begins from that main in a clean topic and is draft-only; the existing issues record publication/CI separately. Production remains disabled/default-null provider. No hardware, BLE/RF, install/signing/release, new authentication framework, full OT-0312/OT-0313 completion or owner merge is included.

### OT-0101c Record owner-approved D1 qualification metadata

Recorded the evidenced HTIT-WB32LAF V4.2 received revision, bounded US915
applicability label and OTHP0 layout version 1 in the bench target contract.
The exact UTF-8/LF postimage is 6861 bytes, SHA-256
`bf40d99aa261a616060672238eb0c301e462e164c5fa2ae3ccdabb7e78ebbbba`.
Only the corresponding old-value expectations in the target-admission test
changed; all 19 target-admission groups pass. The separate standalone contract
schema version, experimental status, supported=false and every capability,
write and recovery refusal are preserved.

The Firmware owner prepares this bounded correction on
`fix/d1-target-contract-r6-2-20261110` for a draft PR; merge is not authorized.
D1 records qualification applicability only, not operational support,
certification, installation or RF authority. The Loader pin remains unchanged;
its eventual repin and all remaining LUF-0008b production-input criteria stay
separate. No device, security activation, signing, release or V1 completion
credit follows from these metadata and host-check results.

### OT-0312 Bind the inactive host session-authority adapter

R6-3 resumes the preserved R5 topic on B1 af07c204d9ff771104897bd2d492e2d9bf2f3cc7. Only the missing MainActivity denied-state branch is added, using the verified sealed-patch wording; no other part of that file is imported. The service owns an unarmed OTY0 consumer; production runtime provider remains default-null and profile6 remains disabled. One completed protected-owner exchange is correlated to exact supplied pins, membership revision, lease/callback, nonce/exchange and fixed request-start deadline. Refusal, malformed/duplicate/late responses and lifecycle changes cannot create or renew proof. No caller Boolean supplies authority.

Maintained validation passes test: 91, testDebugUnitTest: 569, testReleaseUnitTest: 553 JVM cases, zero failures/errors/skips, plus debug/release lint. Fifteen adapter tests exercise the consumer side of frozen state cases2–6. Actual producer journal transitions, command-time races and target/physical behavior remain Not Tested here. The original fixture no-op mutation failure and interrupted runs are retained. Source review corrected reentrant clock-callback retirement, with a focused regression. This is host lifecycle evidence only; supplied identity pins still require the real protected owner and are not authenticated by metadata.

The exact adopted runtime/test and three verified dependency versions remain preserved. The existing [OT-0312](https://github.com/Limited-Underground/Trail/issues/116) records the draft stacked on #220 and current CI separately from main adoption. No target registration, device/BLE/RF, signing/release, Ready/merge or product completion is included.

### OT-0312 Stop B2 at the adopted-runtime rendering dependency

R5-2 admits the exact eleven-file B2 scope and a new isolated topic stacked on B1 af07c204d9ff771104897bd2d492e2d9bf2f3cc7. The adopted runtime/test were copied at their exact approved successor hashes. CompanionRadioEvents.kt, CompanionConfiguration.kt and BleConfigurationSession.kt used preserved, verified versions: original baseline/absence plus sealed consolidation patch reconstructs each pinned successor; recorded historical tests bind those versions. No other overlay source was imported.

The actual protocol suite passes, but app debug compilation fails at MainActivity.kt:1069 because its exhaustive when lacks BLUETOOTH_STATE_READ_DENIED from the exact adopted runtime. MainActivity.kt is outside the eleven-file allowlist. Stop before adapter implementation, service wiring or publication; do not remove the adopted enum, add a stub or edit the twelfth file. App and adapter tests are Not Run; state cases 2–6 remain Not Tested, not passing fixtures. An additional rendering-path admission is needed before continuing this same B2 topic. No B2 PR, production activation, device, signing, Ready or merge occurred. Canonical dirty source and original evidence remain preserved.

### OT-0312 Validate the standalone session-authority wire codec

Added a standalone, unwired OTY0 codec in the protocol module: exact 76-byte request and 136-byte response records, schema/domain/header/reserved validation, flags 3 success / 0 refusal with zero authority metadata, full unsigned generation fields, supplied-pin/request comparison and fixed request-start monotonic expiry. Decoded metadata cannot authenticate itself or create Packet authority. Profile 6 remains disabled and the production provider unavailable; no Android app file changes.

Owner R4-2 accepts B1 for codec-local evidence only. The exact unchanged protocol suite passes 91 tests with zero failures/errors/skips, including 32 new tests: 29 frozen codec-local cases plus 3 additional tests. Frozen positive controls retain their specified valid outcomes. State cases 2–6 remain **Not Tested** and move to B2/producer integration: journal/precommit/readback, lease/callback/duplicate lifecycle, revoke/rekey/membership races, lost invalidation/command-time refusal and restart without traffic resumption. No simulated or Boolean authority is counted as acceptance.

Static comparison with the adopted firmware CompanionPacketOwnerChannel::query at f3ef095ceef0e54f05cf3e35dc9a0e181512e241 found no byte-layout disagreement; independent LE reconstruction matches all three full records. This is source/serialization evidence, not execution of a target issuer or protected channel. The R3-3 protocol files and their test results are unchanged; only the two repository-required continuity documents are added under R4-2. Documentation checks are run on the resulting four-file publication candidate. The existing [OT-0312 issue](https://github.com/Limited-Underground/Trail/issues/116) records draft publication/CI and the separately gated B2 scope.

The owner selects the preserved runtime/test successors only, using the verified October 30 S24 reconnect baseline-to-successor chain. That decision neither adopts the remaining dirty overlay nor supplies an authenticated production provider. Full OT-0312, target/security and physical acceptance remain open. Canonical dirty source, original evidence and earlier diagnostic/editor/phone results remain preserved. No Ready/merge, device, BLE/RF, installation, signing, release or activation is included.

### OT-0320 Clean unoffered reports after failed share preparation

Corrected the existing Share / Email path so a preparation failure cleans up only its newly created, never-offered cached report. Reports offered previously, or possibly offered once chooser dispatch is attempted, remain available. Report bytes, read-only grant flags and the existing eight-file/24-hour retention policy are unchanged. The before-fix provider-failure regression left an extra report; the same case now passes, along with repeated failures, successful/uncertain handoff and capacity preservation. All 19 focused/affected debug JVM tests pass.

Host contexts intercept every Activity launch. The Windows positive-handoff fixture adapts only AndroidX path separators after real provider initialization; it does not prove device provider or cross-app permissions. Original red/failing/stopped evidence and the original isolated candidate remain preserved. The publication topic is based on merged PR #218, with an unchanged Android base tree. Only the two scoped source/test paths and required current-status/progress records change.

The topic was published as [draft PR #219](https://github.com/Limited-Underground/Trail/pull/219) from implementation revision 9209b3e7f0626dc46a69337a798bc25b1457da6d; all four remote blobs matched the reviewed payload. Required hosted CI and the owner merge decision remain tracked on the existing task. This dated publication entry follows the local validation checkpoint and changes no implementation bytes.

Owner Task 5 authorizes a topic PR only; no merge. Full [OT-0320](https://github.com/Limited-Underground/Trail/issues/124) physical export/recipient/grant acceptance remains open. The producer-interface report on [OT-0312](https://github.com/Limited-Underground/Trail/issues/116) is read-only: no authority adapter, OT-0305 work, device, signing or release operation occurs. Earlier Note20/editor/TalkBack evidence is retained rather than repeated.

## 2026-11-09

### OT-0005i Bind committed enrollment to live authority queries

Implemented the internal Companion producer from the real committed enrollment
owner and durable stores, with per-request and command-current checks. It retains
Ed25519 identity direction, full group64, exact epoch and original deadline;
revoke/reset/close, generation changes, reentry and storage uncertainty refuse.
Independent review reproduced authenticated-context substitution and lifetime
inflation from producer-only clock samples. The corrected private observation
path consumes the same owner's last validated time/context after its original
live checks. The failed reproductions remain preserved.

The initial producer validation passed 14 scenario families, eight actual
clock-cancellation boundaries and 28 paired context substitutions. The runner
pins the 27 reused accepted objects and their dependencies; unchanged versus
altered/missing reuse controls pass. An actual post-run tamper refuses with exit 2
and cannot leave a PASS result. Accepted cryptographic admission evidence was
reused. Independent behavioral review passed for that initial producer increment.

A subsequent direct owner grant released the existing inactive Packet/driver and
protected owner-channel host increment. Its fourteen-file implementation now
composes the real committed enrollment owner, private Packet session keys,
four distinct fresh counter/replay stores and actual Heltec driver code with
host I/O stubs. OTY0 export uses the same concrete controller/persistent GATT
authority and live inner-session/owner checks. No target registration or Android
runtime is changed. Review found and corrected context-domain mismatch,
misreported retirement uncertainty, cleanup of borrowed unacquired resources,
unconsumed plaintext overwrite and ACK/retry ordering. Original failures and
intermediate passing candidates remain preserved.

The final affected native suite passes 68 composed host scenarios, including
retirement write/partial/sync failure, inert/duplicate facade preservation,
rekey/retained-store/tampered-frame refusal, two messages before draining the
single receive slot, and an ACK already present at the retry boundary. Thirty
accepted objects are reused with before/after compiler, cache, object and
dependency checks. New filesystem controls refuse changed/missing inputs and
post-run tampering; unsupported inherited runner selectors now refuse before
creating output. Independent behavioral review passed for this bounded host composition. The fixture
issuer, protected store, peer and hardware I/O are not target acceptance.

The local candidate is uncommitted and unpublished. Full OT-0005i, OT-0312,
target/security and production acceptance remain open; OT-0168c stays paused.
The next boundary is separate source publication/adoption or additional execution authority. [Current pickup state](PROJECT_STATUS.md#firmware-host-composition) and
[focused cases](../tests/host/companion_committed_authority_tests.cpp) identify the
source and limits. Canonical dirty work, original selected source, failed runs and
all admission evidence are retained. No website or V1 completion credit changes.

### OT-0237c Preserve exclusive outbound counter lease ownership

Prohibited copy and move operations on the live outbound counter allocator,
preventing a cloned lease cursor from returning a previously allocated counter.
The existing host lease suite now enforces all four ownership traits at compile
time. Historical operator test fixtures reconstruct the exact earlier
header bytes required by their frozen build reports; current allocator changes
are not substituted into historical candidates. The admission checks and original
source/evidence pins remain unchanged. Existing lease, key-value composition and direct-consumer validation passed;
independent source review found no actionable findings. Counter reservation,
persistence formats and wire behavior are unchanged. This host correction does
not accept target interruption, replay/retirement, production security or device
operation. Full [OT-0237c](https://github.com/Limited-Underground/Trail/issues/204)
remains open; no public website or V1 acceptance credit changes.

### OT-0313 Cover composed local-editor storage failures

Added four composed editor host cases using actual framework preference files:
failed add, edit, reorder/removal and unreadable stored data. Failed writes retain
the draft and visible entries, show uncertainty and preserve durable XML; only
an explicit successful retry publishes durable changes. An unreadable stored
type disables editing without rewriting the record. All four cases and the
48 documentation fixtures pass; independent review found no actionable findings.
Initial test-coordinate and disabled-input assumptions were corrected and retained.
Production source is unchanged; this is host simulation, not physical disk-full,
power-loss or device acceptance. Full OT-0313 and OT-0312 remain open pending
real authority/transport integration. No V1 or website credit changes.

## 2026-11-08

### OT-0101g Request-time coarse GNSS firmware bridge

Connected the existing app-task GNSS observer to synchronized protected BLE
snapshots, replacing the constant unknown placeholder. Six shared C++/Kotlin
vectors, no-fix/fix, five-second expiry, malformed-NMEA retention, monotonic
rollback and revision checks pass. Existing Android snapshot lifecycle and
status projection tests pass without production Android changes. Unchanged
authorization, 32-byte OTN0 and reserved-zero behavior are retained. Independent
source/consumer review found no actionable findings. Target build and final
task closeout are recorded on [OT-0101g](https://github.com/Limited-Underground/Trail/issues/214).
Host implementation does not establish installed-device, continuous/numeric
telemetry, reset/security or full-product acceptance. No public website
capability claim or V1 completion credit changes.

## 2026-11-07

### OT-0313 Correct local editor focus and keyboard-visible actions

The owner authorized a bounded local production correction and Note20 validation, with publication excluded. On accepted main `4c7579f59507c09292135f8787bd8f3ac6864018`, the isolated local-validation candidate keeps Save/Cancel outside the scrolling content, adds policy-bound Tab/Shift-Tab and IME Next form navigation, and gives repeated reorder/remove controls contextual descriptions. Multiline Tab insertion is a documented Compose default; the application-specific navigation change follows the existing control-free template policy. No storage/schema, authenticated composer, transport, firmware or backend change. The earlier seven-pass/two-blocked physical record is preserved.

Final focused host validation passed six debug UI tests, 13 template tests in each variant and five affected release preferences tests, plus debug/release lint and 23 unchanged privacy/admission groups. A reviewed test source-set finding was corrected by placing the new suite only in testDebug; the release class output excludes it. Initial fixture/resource-path/assertion failures remain in private task evidence. The existing non-fatal preferences-fixture nullability warning remains disclosed.

Standard debug APK SHA-256 `fa8b7e70d21b75dcb4979e4bb4fb0c100eb506fd3e772b1bc7dbc81799fb5713` was installed in place on the authorized Note20 after signer/data checks. Existing template and receipt bytes survived the update; automated physical tests observed reachable field/Save/Cancel with the Samsung keyboard visible, forward/reverse keyboard focus and Next, create/edit/cancel/save and force-stop/relaunch retention. With Samsung TalkBack actually enabled and the keyboard hidden, the owner reported correct names and matching blue outlines in both directions for the requested field, Save/Cancel and navigation controls. Automated tests separately covered keyboard-visible controls. Earlier unclear field-start instructions were not counted; an assisted starting selection at Save was used. This is bounded owner-reported screen-reader evidence, not tree-only or universal conformance. CLI navigation bounds alone did not establish an app defect, and shared navigation layout is unchanged.

[Existing editor note](../android/docs/OT-0313-LOCAL-TEMPLATE-EDITOR.md) retains scope and evidence limits. Source, APK, command/XML/screenshot and review receipts remain in the existing owner-held OT-0313 packet. Canonical dirty work and earlier evidence are preserved. The validation phase made no commit/push/PR/merge, new task, OT-0312 change or full OT-0313 Done claim. After the owner-confirmed TalkBack result, TalkBack was restored Off. The owner then authorized normal publication/merge of the independently reviewed correction, subject to required checks and reviews; [OT-0313](https://github.com/Limited-Underground/Trail/issues/117) and repository history record the actual publication outcome.


### OT-0313 Prepare reviewed SharedPreferences host tests for adoption

Five focused Android-35 SharedPreferences host tests passed, native exit 0,
and independent review found no actionable defects. Actual XML save/reload and
real failed commits preserve prior durable data, while failed commits can change
in-memory values. The test-only payload was reconciled against published main
`06da083ca1652a7ccd7362e1f9f52dac268558f1`; its complete Android base tree equals
the tested base. Existing editor and production source remain unchanged.

This local candidate is uncommitted and unpublished. The five-test proof is
reused, not a new main or hosted run; its non-fatal fixture nullability warning
remains. The [Android task note](../android/docs/OT-0313-LOCAL-TEMPLATE-EDITOR.md#host-android-preferences-checkpoint--november-7-2026) records
coverage and limits. Actual Android process death needs an authorized Android
runtime and app kill/relaunch path; a host JVM proxy does not accept that gate.
OT-0313 and OT-0312 remain open. No production, device/ADB, authentication or
recovery work occurred.

## 2026-11-06

### OT-0340 Correct current guidance and guard backlog history

The Foundation coordinator prepared the correction under the existing OT-0340
continuity scope in an isolated topic based on published main
`46cbbc67f21e674184649ff276cb97dac8c04d49`. The backlog now routes current work
through its owning Project and labels the retained physical sequence as history.
The historical sequence body was preserved byte-for-byte in the repository diff.

The OT-0340a row records the later adoption evidence: PRs #71, #68 and #210
merged, and PR #69 closed as superseded. The November 5 progress entry below
still records its original checkpoint. OT-0340 stays open for its remaining
source and recovery exceptions.

The checker now rejects the stale PR71 next action without treating separate
task rows as one instruction. Headings in HTML comment blocks and fenced
examples cannot hide the current backlog. Independent review identified both
regressions. The new tests reproduced them on the supplied checker, and all 48
documentation tests passed with the correction. The base-aware check uses this
dated record and the current project handoff.

This is an uncommitted local candidate. Publication and hosted checks are
separate. The existing diagnostic artifact identities and physical acceptance
limits remain authoritative. Canonical overlays are outside the isolated topic.

## 2026-11-05

### OT-0340a Reconcile runbook and continuity on adopted main

The owner authorized isolated reconciliation of the previously reviewed nine-file
documentation candidate with main
`546b13d2725d3da9dd50f071d62cc01b153071f6`. The runbook/reference policy,
portable continuity rules, current-V1 checks and base-aware documentation workflow
are retained together. The public runbook remains registered for link checking;
the private extended runbook and unrelated dirty overlays are excluded.

The November 2 bidirectional unauthenticated diagnostic history and its full
artifact attribution remain unchanged. Main already adopted the durable Android
host slice through PR #72 and the bounded local editor through PR #209. The latter
normal merge is `546b13d2725d3da9dd50f071d62cc01b153071f6`, with reviewed tree
`5b66d9005230dcd71b44e5f9872ae9969d335354`; its main documentation and host CI
passed. The November 4 draft/publication and earlier local-candidate entries below
retain their original checkpoint facts, rather than implying earlier adoption.
Full OT-0313, OT-0312, actual Android preferences/rendered/IME/accessibility/
process-death behavior and firmware security/source admission remain open.

Only the two current history/handoff overlaps, the later runbook-link registration
and its focused regression differ from the frozen reviewed candidate. Source-bound
prior reviews and unchanged workflow evidence are reused; current focused checks,
exact source/history preservation and independent delta review are retained in the
maintainer-held reconciliation-20261105 handoff under the existing OT-0340a
pr-closeout evidence route. The resulting candidate is local and uncommitted;
publication and adoption require exact owner approval and applicable required CI.
No product code, canonical checkout synchronization, device operation, protected
store, production activation, V1 score or public website status changed.

## 2026-11-04

### OT-0313 Draft publication and handoff correction

Publication occurred on November 4, 2026: [draft PR #209](https://github.com/Limited-Underground/Trail/pull/209)
was opened at 20:45:36 UTC with source revision
[05120f37f2a48f2fc134cf70a4000ed105717a0c](https://github.com/Limited-Underground/Trail/commit/05120f37f2a48f2fc134cf70a4000ed105717a0c),
parent main 7e1c394987eed9384681c16b35eaf0df5cf06474 and exact tree
6dfe6161db1377bf9e22d9cae4dcba4c85c895b4. Remote identities matched
the original approved seven-file payload:

- Four reviewed files: V1HomeScreen.kt, V1QuickMessages.kt,
  V1QuickMessagesTest.kt and android/docs/OT-0313-LOCAL-TEMPLATE-EDITOR.md.
- Three continuity documents: android/README.md, docs/PROJECT_STATUS.md
  and docs/PROGRESS_LOG.md.

At that exact published editor head, the required
[Repository documentation](https://github.com/Limited-Underground/Trail/actions/runs/41909653842)
and [Windows host matrix](https://github.com/Limited-Underground/Trail/actions/runs/41909653518)
checks passed; all seven checks succeeded. The actual synthetic-merge CI
checkout had the approved tree. Independent publication review found no
implementation defect and one documentation finding, DOC-PUBLICATION-1.

This subsequent correction updates only the current handoff and adds this dated
publication record. The earlier integration-candidate entry below records the
prepublication checkpoint and is preserved unchanged. Frozen manifests, source,
original tests/reviews and publication receipts retain their original identities.
The four reviewed files and canonical dirty checkout are untouched.

PR #209 remains a draft and is not merged. Full OT-0313, OT-0312 and actual
Android preferences/rendered/IME/accessibility/process-death acceptance remain
open. Existing 13 JVM cases, 23 privacy scenarios and editor review are reused
at their unchanged source scope; no JVM, privacy or physical testing is repeated
for this documentation correction. Each newer head requires its applicable
publication authority, remote identity checks and required CI. Ready/merge needs
explicit owner approval; issue #117 body changes remain excluded. No V1 score,
public website capability or device state changed.

### OT-0313 Local template editor integration candidate

The owner-approved local-only editor was reconciled with main
7e1c394987eed9384681c16b35eaf0df5cf06474 in an independent topic. The four
reviewed files were carried forward exactly; canonical dirty overlays and the
original editor topic were untouched. The only difference between the reviewed
base d54d64e and current main is an unrelated C++ protocol test addition.

The [editor behavior and acceptance note](../android/docs/OT-0313-LOCAL-TEMPLATE-EDITOR.md)
covers in-place edit/save/cancel, separate add draft, order/original-value fencing,
12-by-160 bounds and honest preference-write uncertainty. The exact source-bound
13 JVM cases and independent coordinator review are reused because Android
source/build/test inputs are unchanged. Current integration privacy, documentation
and continuity checks, exact patch replay and preservation checks passed. No
repeated Gradle build, new editor functionality or synthetic acceptance was added.

The candidate remains uncommitted and unpublished pending exact adoption
approval. Full OT-0313, OT-0312, actual Android preferences, rendered/IME/
accessibility/process-death behavior remain open. No composer, sending, queue,
delivery, authenticated transport, signing or device operation occurred.
No V1 score or public website status changed. Maintainer-held evidence is under
Android-Packet-v1-Consolidation-20261028/ot-0313-local-editor-20261104,
with the current integration manifest, patch, validation and approval scope in
integration-20261104. Previous evidence and recovery obligations remain preserved.

### OT-0340 Reconcile adopted documentation and portable continuity

The owner approved adoption of the exact Android group-state host slice in
[PR #72](https://github.com/Limited-Underground/Trail/pull/72). Main reached
`59447d1d0bb206f32feb2464e1f01109ccf7c282`, retaining the successful November 2
unauthenticated diagnostic evidence and the default-unavailable production source.
This adoption is not authenticated transport, protected-store, physical, release
or parent-task acceptance. The separate local-template-editor host exception
remains local-only while its production state dependency stays open.

The coordinator prepared a local, uncommitted nine-path reconciliation of the
public runbook/reference rules and portable continuity checker from PRs #68/#69
against that adopted main. The current reading/anchor/diagnostic-identity guards
and seven distinct continuity cases are combined; the private extended runbook
and unrelated dirty overlays are excluded. The combined documentation checker and 39 focused tests passed locally.
Independent review and exact candidate evidence remain separate from publication
and product acceptance. This candidate is uncommitted and unpublished. Historical
source and evidence remain preserved.

## 2026-11-03

### OT-0305 Durable group-state host slice

The existing child OT-0305-1, under the November 3 narrow host exception, added
a dormant Android-local
versioned snapshot codec/coordinator and ordinary-file fixture adapter. Device
state remains authoritative: a fresh admitted source and exact session reference
are required; retained bytes/checksums or diagnostic confirmation cannot mint
membership. Unsupported/corrupt records, rollback, version conflicts, stale
contexts, uncertain storage and reentrancy refuse without automatic repair.
Independent pre-build review found unenforced thread confinement; the correction
checks construction-thread ownership before every public operation/state read.

One offline JVM gate compiled the current main/test Kotlin and passed 37 tests:
17 snapshot, 5 actual temporary-file and 15 unchanged group-model tests, with
zero failures/errors/skips. The real-thread overlap/close case passed. The
[source/transition and reproduction note](../android/docs/OT-0305-1-DURABLE-GROUP-SNAPSHOT.md)
describes the exact boundary; the selected base is
a44630abc028a778b2aee5e8b02e04bd3efa9f0a. Canonical dirty overlays and
accepted diagnostic artifacts were preserved. No production adapter/issuer,
transport, UI/service integration, protected-store or physical proof is added.
Host child/parent completion, production admission, publication and release
remain separate; no V1 progress credit or device operation follows.

The first public host slice d4e652a subsequently failed the existing OT-088
source-privacy gate: its ordinary-file fixture was in production main source.
The unchanged fixture is now isolated to JVM-test source. The original failure
was reproduced, then the unchanged 23-scenario admission suite and affected
37-test JVM gate passed. Main/test Kotlin recompiled; the fixture is absent
from main output and both production class jars and present only in test output.
No privacy/check policy or production storage permission changed. Full CI on
the corrected public head remains required; local success does not replace the
retained failure or grant release/device/production acceptance.

Corrected public head 1974863 passed all 23 admission scenarios in CI, then
the unchanged publication-safety scan refused an email-like qualified receiver
expression in a JVM test. A private fixture helper preserves the same lambda
read without that syntax. Production source, the file fixture and both guards
are unchanged. The full local publication scan and its scanner scenarios pass;
a new four-class JVM run passes all 37 tests with zero failures/errors/skips.
The production jar exclusion remains verified. The follow-up was local at its
source-review checkpoint; narrow independent review then passed with no findings.
Exact publication authority and full CI on any resulting public head remain
separate: local checks do not turn the retained failed full CI into a pass.
No main merge or product acceptance follows.

### OT-0340a Attribute the reconstructed image differences without substitution

Integrated the November 3 focused recovery review at its accepted exact-image
scope. It accounts for every differing byte in the two retained application
images: the embedded source filename, 2,200 corresponding data pointers,
segment packaging and derived integrity metadata. Independent systematic
transformation reproduces the retained rebuilt image in memory with zero
unattributed output bytes. The 4,503 nonzero loaded ELF function symbol ranges
retain identical names, addresses, sizes and range bytes. Disassembly, maps,
39 original SDK relocation records and the final relaxed initializer support
the executable-section literal/data classification.

Raw image equality remains false. Nonloaded/debug ELF attribution is incomplete;
the symbol-range result does not establish every executable instruction,
reachable behavior or runtime equivalence. No replacement image, new product
build or device result is accepted, and the original diagnostic reference remains
authoritative. Android host/unsigned-payload proof and signed-container/signer/
runtime restoration remain separate. See the [central recovery explanation](firmware/BUILD_AND_RECOVERY.md#reviewed-attribution-of-the-image-differences).

This minimal documentation delta follows published topic27713db, which already
contains PR70's original history. It awaits delta-only fresh-reader review and
scoped publication to existing draft PR71; that base's green checks do not
validate this unpublished delta. Main/Ready transitions, product resumption,
hardware and release retain separate owner authority. The earlier reconstruction
and November 2 diagnostic/preparation records below are unchanged; no V1 credit,
product behavior, protocol, checker, model or workflow changes.

### OT-0340a Finalize V1 documentation and preserve diagnostic evidence

Reconciled the shared firmware/Android V1 reading route with the separate
[diagnostic PR70](https://github.com/Limited-Underground/Trail/pull/70). The
original November 2 OT-0005j success, exact firmware/APK/execution hashes and
preparation history are retained below without broadening their unauthenticated
diagnostic scope. The original PR70 and PR71 heads both insert November 2
entries at the same point and conflict; the reviewed topic must incorporate
PR70 through normal history reconciliation before an eventual separately
authorized PR70-then-PR71 main adoption. No main merge occurs in this task.

The [firmware V1 guide](firmware/README.md), [build/recovery comparison](firmware/BUILD_AND_RECOVERY.md),
[existing acceptance map](firmware/V1_ACCEPTANCE.md), shared arc42/C4 and
[protocol selector](protocol/README.md) distinguish accepted prerequisites,
qualified declared-host reconstruction, failed raw firmware equality and
remaining protected-product/runtime/release acceptance. Android documentation
has a separate author and stopped-input handoff. Final integrated fresh review,
exact-delta topic publication and prospective-main reading-path checks remain
separate from merge approval; no V1 score, product behavior or physical grant changes.

Current V1 entrypoint reconciliation replaces temporary publication-next-step
instructions with stable Project/working-contract gates, clarifies the recorded
in-tree Loader toolchain, and keeps Android's physical bidirectional diagnostic
result prominent while excluding protected production/release acceptance.
The existing documentation checker now verifies current Markdown anchors and
filename case, derives exact accepted artifact identities and the single primary
success route from the handoff-selected progress record, and rejects known
stale permissions/claims. Targeted negative fixtures cover those regressions;
dates alone do not establish freshness. Historical contracts/evidence and the
original diagnostic-success block remain preserved. No product behavior, V1
score, hardware, workflow protection or merge authority changes.

## 2026-11-02

### OT-0005j two-phone diagnostic LoRa exchange delivered both ways

Owner-approved G3 981e43cff4914a948386933fb3edb7fb ran with both boards on
553ece87 and both phones on APK 7b9b25e8. Exact SHA-256 identities:

- Firmware (both): `553ece87073b81ee9045b9704e204a52dcf9d931e274e22952b0411735052283`
- APK (both): `7b9b25e84a0b3ab07c48ef9f3995174f9f72245e35a3978452ed380e57795d7c`
- Execution bundle: `b17ca4113cd116d99d716bbaa420ec61d96e9a4f319e88be0a7aa888a16471fc`

Preflight, fresh protected Ready and diagnostic opt-in all passed, and the board
now records the opt-in. Both boards
answered the idle gate and accepted session-start.

- Forward: "Test: OK" went Note20 → A → LoRa 915 MHz → B → S24. The S24
  displayed "Received: peer diagnostic DATA - OK", and the Note20 displayed the
  matching diagnostic peer ACK.
- Reverse: "Test: Available to help" went S24 → B → LoRa → A → Note20. The
  Note20 displayed the received DATA, and the S24 displayed its ACK.
- Result verified with exact counters: each board tx 2/2, rx_data 1, rx_ack 1,
  rejected 0, BLE 3/3. RF 4/4 with no retry, 57.2 s from opt-in to close.
- Both boards verified_stopped, phones closed, exit 0. No reset, flash or panic
  markers. The owner reported the boards normal and the app closed on both
  phones, which is the designed, verified force-stop closure. The final UI
  captures show the delivered messages.

This is diagnostic, unauthenticated RF only. Protected delivery and production
acceptance remain open, and the V1 milestone requiring authenticated messaging
is unchanged. Evidence:
Recovery-Records/Trail-G3-Console-Gate-20261102/physical-g3/981e43cff4914a948386933fb3edb7fb/PHYSICAL_RESULT.json.
Recorded on GitHub OT-0005j: appended and read back, with status unchanged
(In Progress).

### OT-0005j console reader fixed; diagnostic opt-in defect found and corrected

Owner-approved status-only probes confirmed the A console failures. The frozen
reader reassigned the serial timeout before every byte (Windows SetCommState
plus CDC requests), and that alone stopped both boards' USB receive path until
re-enumeration. Fixed-timeout reads answered. The host successor configures the
opened port once (console-gate manifest ef460c25…), and V1–V4 passed with and
without Note20 capture load.

G3 b7bbfaf5fd40422f9ce56fa4200a11aa then passed the console gate: both boards
were idle on the first status. A refused session-start before its one-use latch,
and the cleanup session-end was refused too. RF0, B untouched, phones closed.

Source analysis found a firmware defect on every bonded reconnect.
NVS-persisted CCCDs are restored at encryption before Ready, so the diagnostic
lane is retired. The phone's later opt-in leaves the flags unchanged, so NimBLE
raises no subscribe event, and the board lease never becomes valid. This
affects A and B equally; G0's fake lease hid it.

Firmware successor Trail-Diagnostic-Opt-In-Fix-20261102 changes only
companion_nimble_gatt.cpp in the diagnostic build. An authorized Ready write
to an already indicate-only restored CCCD now records the opt-in. Padded image
553ece87…, span [0x10000,0xB2000), two byte-identical builds. A composed replay
of the actual target and pinned NimBLE code passes 8/8 and reproduces the field
refusal on 0bbf0482. At that preparation checkpoint the image was not installed;
deployment needed a one-board-at-a-time install successor and fresh approvals.

The install successor Trail-Diagnostic-Opt-In-Install-20261102 derives A and B
from their last successful official-SDK routes. Image pins move to 553ece87…,
and each board's pre-write reference is now its own verified 0bbf0482 full
readback rather than a host composition. Original-recovery provenance is
unchanged. The post-install idle health gets the confirmed stable console
reader, and B's prerequisite is A's verified install of the new image.

Validation: real admission checks pass for both boards, A caller 19/19 plus
adapter 22/22, and B caller 20/20. Three inherited B tests had asserted that
B.install is refused; they were corrected to B's scope. Activation tools pass
11/11, and the real launcher-to-runtime child reaches ready and closes for both
boards on SYNTHETIC copies. Stray bytecode written into the admitted runtime by
a helper check was removed; the runtime matches its manifest again. Physical
requests (A first, then B, then one G3) were prepared in PHYSICAL_AUTHORIZATION.md
before the separate approvals recorded below.

Owner-approved A install 7d6107a6314a490ca5eb5fc5ec8d7895 sequence:

- The identity check matched COM10.
- After one owner PRG/RST entry, the live full read equalled 0bbf0482.
- One write, then verify. The full readback was 553ece87…, byte-equal to the image.
- After one owner RST, the normal display returned.
- Idle health through the stable reader gave CONTROL plus an all-zero STATUS, with
  rejected=0.

The operator closed and the grant was consumed; launcher and child exited 0.
RF0, and no B, phone, retry or restore. At this checkpoint B remained on
0bbf0482 pending its own approval.

Owner-approved B install 00e8f45cb83c41dea7ffe32d407d0c8a: its A prerequisite was
attempt 7d6107a6. The identity check matched COM3, the live full read equalled
0bbf0482, and the readback was 553ece87…, byte-equal to the image. The owner's
normal return and an idle all-zero STATUS followed, with closure exit 0 and RF0.
Both boards now run 553ece87. The G3 route's retained-install prerequisites
(message_session IMAGES/ATTEMPTS and templates) now name the two attempts.
Console gate 15/15, rehearsal 13/13, probe 10/10 and clock 4/4 pass; the timing
suite showed the same 7 inherited failures by name. At this checkpoint G3
awaited owner approval; its later successful result is recorded above.

### OT-0340a Reconcile frozen architecture and diagnostic recovery lineage

Registered the [foundation documentation child](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=291531176)
under open OT-0340 and reconciled the portable indefinite product-development
freeze, [architecture reading path](architecture/README.md), C4 source model and
[protocol-selection index](protocol/README.md). The source-owner review confirms
the distinction between canonical/dirty source, exact successful diagnostic
overlays and the conditionally approved isolated Packet-v1 host slice. The
November 2 fixed-status exchange remains unauthenticated diagnostic evidence;
the separate OT-0005j record and PR #70 retain its original detailed result.

Protected source/history preservation, independent file restoration and exact
accepted-binary hashes are verified within their recorded limits. Clean source
rebuild, independent byte equality and device/runtime restoration are not
claimed. The current handoff preserves the older October 25 checkpoint as
history and selects one primary diagnostic evidence route. Final integrated
documentation and fresh-reader/PR gates remain separate. Parent recovery
exceptions, protected/production acceptance, consumed physical grants and V1
credit are unchanged; no product behavior or hardware operation occurred.

November 2 V1 documentation continuation: added the [firmware V1 guide](firmware/README.md),
[build/recovery comparison](firmware/BUILD_AND_RECOVERY.md) and [existing acceptance map](firmware/V1_ACCEPTANCE.md);
reconciled shared reading routes, full product names and portable instructions without
changing technical identifiers, versioned contracts, historical evidence or V1 scores.
The frozen independent reconstruction receipt b0575b69d795513aed746243aee67578d50087f6aedc72b10686cb02a5ad3055
qualifies declared-host firmware configure/build, four native suites/110 groups,
eight SDK fact tests and eight composed scenarios. Rebuilt padded firmware
fbc5b44ed3abd3823ca66f5b870d1bfc8c4d06523f8f37a5eba91256d66c56ce
differs from accepted 553ece87073b81ee9045b9704e204a52dcf9d931e274e22952b0411735052283
in 164913 bytes; a source-path dependency is confirmed, full attribution remains open.
The accepted image remains preserved. Android's 43 tests and unsigned non-signing
payload equality do not prove signed APK equality, signer execution or runtime.
No product build/test was repeated for documentation. Fresh integrated reading-path
review and the exact new PR71 delta remain pending; no merge, device operation,
product acceptance or score increase is claimed.

## 2026-11-01

### OT-0340 Reconcile portable continuity publication candidate

Prepared a seven-file governance/documentation/checker/CI candidate from the
published repository, without copying dirty local document postimages. The existing
working contract now contains the portable owner/scope, interruption and closeout
obligations; workspace policy files remain local. PR #68 retains runbook and index
ownership. Exact changed-file scope, validation and publication sequencing remain
in the existing task evidence. Fresh clean-checkout validation passed all 25
documentation tests, the documentation check against the published Git base and
whitespace checks. The exact patch also applies over PR #68 with its documentation
check passing; PR-owned runbook/index and policies remain unchanged. No hosted
Actions or application matrix is claimed. No commit, push, PR or merge occurred. No product,
physical, release or whole-recovery acceptance follows.

### OT-0005j Reconcile failed trial and diagnostic successor

Physical attempt `6cf06a0183c44b5396d181ca53d8f544` failed at A connect_sync
before flash reads/programming. B remained untouched; neither RF direction ran.
Native/terminal/parent records report closed resources and consumed authority. A
separate approved single RST returned the usual advancing Trail screen by owner
observation; no fresh firmware readback or formal restoration receipt was created.
The failed attempt and its zero normal-return count remain historical evidence.

Diagnostic predecessor `3c99c3bd900ee055854f72f88527cac89186d6c8804f4ddd81dc6eb95ce06653`
had 88 passing host tests but was independently rejected for missing first-refusal
classification at SYNC-stub and USB-OTG guards. Isolated P2 transport
`234d598312f412eebd999b64d9aa6725c95ff7585c09eae48f724aca5b104129` records
92 passing host tests (22 focused plus 70 regressions) and 18 trace comparisons;
its focused independent acceptance remains outstanding in this reconciled record.
This documents verified local artifacts, not integrated or released functionality.
The physical SYNC cause remains unknown. No physical retry or live grant is
authorized; consumed authority is never reusable. Original protected phone-to-phone
acceptance and security dependencies remain open. See the [current handoff](PROJECT_STATUS.md#current-recovery-handoff)
for owner, review scope and maintainer-held evidence access.

## 2026-10-31

### OT-0266b P5 checked P1-Pro backend and target execution

- Fixed actual backend IRQ transport-error loss; valid zero and failure differ,
  failed observation retires RX readiness. Nine real ARDUINO backend/setup/loop
  controlled groups and ten adapter regressions PASS. Eight portable sources
  unchanged; prior63 affected regressions reused after input hash verification.
- Two clean-output ARM builds match ELF/HEX/BIN:103764flash/14892staticRAM;
  seven existing stub warnings. Image checks pass. Independent production review
  CLEAR. Existing OT-0266b packet records actual path, power/recovery/dependencies.
- Evidence: `build/repeater-baseline/p5-target-bound-20261031/`. No physical
  connection/RF/reset/flash/debug/publication. Next is dedicated-unit identity/
  recovery then separately authorized RX interface validation; P4/P5 stay open.

## 2026-10-30

### OT-0266b P1-Pro SX1262 adapter implementation

- Owner-approved nine-file slice adds existing-P5 radio port and explicit
  RadioLib receive-only hardware interface, physically disabled TX and admission.
  Actual eight portable sources remain unchanged; source/artifact custody held.
- Controlled host tests exercise actual P1-P3 ownership and event faults;
  initial tests caught post-submit invalidation compatibility defect corrected
  only in adapter. Evidence, final tests/build/map/size/warnings and one
  independent review: `build/repeater-baseline/p5-sx1262-adapter-20261030/`.
- Next milestone is authorized connection/receive-only interface validation
  on actual P1-Pro; no flash, RF, endpoint/Live/core edits or publication here.
  P4, real radio timing, power and broader P5 physical acceptance remain open.

## 2026-10-29

### OT-0237b Close exact-lineage entropy/startup acceptance

The [later source-bound acceptance](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=270978173) reuses October 5's actual twenty-case entropy run, 485 matching firmware pins and retained build/image/package receipts to bind October 12's guarded restart/rekey evidence. This resolves the earlier b image-lineage gate without rerunning accepted tests or claiming October 1/12 images identical. Cold-power/brownout remains expressly deferred; c/d target persistence/retirement and e production admission stay open. One bounded physical proposal identifies missing cut/oracle tooling and fresh custody/operation grants before any future execution; no hardware, reset, flash, secret or production action occurred.

### OT-0237e Existing security-gate evidence reconciliation

Reconciled live OT-0237b/c/d/e against the [updated recommendation](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=270978428), existing startup/persistence/retirement host proof, later physical restart/revoke evidence and immutable admission records. Completed host slices are no longer a proposed next step. The one owner packet separates b's source-binding/acceptance question from c/d's missing exact-target interruption/cleanup proof, historical raw-custody disposition and final production selection. No validated behavioral test was repeated, no physical operation occurred, and no production/physical or V1 acceptance was inferred.

### OT-0086a Pilot signing and packaging checklist

Prepared the [OT-0086a-1 host checklist](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286126230) with ten cases, immutable artifact/public-signer/custody fields, the exact permission union and separate signing, device, removal and release gates. Existing unsigned/debug evidence remains bounded; the current OTAR successor/evaluator under OT-0327, signer/custody decisions, accepted signed audit procedure and two-phone freeze remain unresolved. No build, signing, installation, firmware trust or release authority is created.

### OT-0089a Coherent two-pair acceptance checklist

Prepared the [OT-0089a-1 host checklist](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286126665) with fourteen numbered physical cases, exact candidate/evidence freeze fields, separate device/owner gates and original-custody recovery requirements. Every physical result remains NOT RUN; candidate, current phone matrix, production admission and required bounds remain unknown until separately frozen. Historical OTAR0 validation and Trail Dev presentation evidence cannot admit a production run. No hardware, release, V1 milestone or public website acceptance changes.

### OT-0266b Record optional P1-Pro build-only smoke evidence

The existing [OT-0266b-5](https://github.com/orgs/Limited-Underground/projects/9?pane=issue&itemId=286304806) records the isolated SenseCAP P1-Pro build-only smoke milestone: eight unchanged P1-P3 sources compiled/linked under GNU C++17, with 68,304 of 811,008 flash bytes and 13,348 of 237,568 static-RAM bytes. These are linker sizes, not runtime measurements. Seven newlib POSIX-stub warnings were retained. Authority denies all operations, storage/ledger inputs remain unavailable, the radio does not transmit and the upload action refuses execution. Independent reviews were clear and documentation checks/18 tests passed; accepted host suites were reused, not rerun. Five retained artifact hashes were independently matched during this audit; smoke-target patch SHA-256 is `195b9532df7c85f3b5106bc35839a719f3f351bb2c883070efec5c49347cbf21`. The candidate remains unpublished and separate from Live. Actual SX1262, protected state, power/recovery and physical acceptance remain open; no hardware, RF, signing or release occurred. The subsequent October 30 adapter implementation was still active without completed test/build results at this audit cutoff.


### OT-0266b P1-Pro build-only target

- Owner-approved five-file target adds inert Arduino entry point and pinned
  Seeed XIAO nRF52840 Plus build; actual eight P1-P3 sources reused unchanged.
  No production admission, RF, keys, hardware, Live or publication changes.
- Build logs, dependency/source hashes and actual ARM result retained in
  `build/repeater-baseline/p5-p1pro-build-20261029/verification.json`.
  Broader P5/P4 and physical acceptance remain open; host suites unchanged.

### OT-0266b Owner-selected P1-Pro target reconciliation

- Recorded owner-selected SenseCAP Solar Node P1-Pro in existing hardware
  decision and [P5 packet](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#owner-selected-sensecap-solar-node-p1-pro---2026-10-29).
  Verified official MCU/radio/memory/SDK/recovery references; physical unit
  revision, bootloader, region, power and wake timing remain unverified.
- P1-P3 C++17 reuse is plausible; nRF crossbuild/real driver requires new exact
  build scope under OT-0266b-5. No source/target/adapter created or changed.
  Existing P5 source/artifact hashes verified; unchanged host results reused.
  Preserve18 dirty paths, prior evidence and new task receipts in
  `build/repeater-baseline/p5-p1pro-target-20261029`. No device access, RF, Live,
  commit/publication, cleanup or public V1 capability change.

## 2026-10-28

### OT-0005j Validate isolated Android runtime and session binding

Completed the four-file opt-in Packet-v1 runtime/session host slice, with 77 protocol, 499 Debug and 498 Release tests passing and independent security/test review. Trusted host-injected authority, current attachment/generation/nonce binding and truthful unknown outcomes were exercised; the production provider remained unavailable and profile 6 default-off. This was an isolated unpublished candidate, not production BLE or physical interoperability. The existing [OT-0005j](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=270977413) retains the evidence and remaining production gates.

### OT-0314 Complete bounded host delivery and Messages evidence

Completed [OT-0314-1](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286304474) request-correlated projection (127 focused, 77 protocol, 511 Debug and 510 Release tests) and [OT-0314-2](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286342279) Recent Device Status presentation (70 focused, 77 protocol, 523 Debug and 522 Release tests), with independent review. Queue acceptance, transmission, protected peer ACK, received status, rejection and unknown outcomes remain distinct; presentation adds no sending or durable delivery history. [OT-0314-4](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286342712) preserved the accepted candidate in an isolated worktree with patch round-trip and exact-source verification; [OT-0314-3](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286342508) produced two byte-identical Debug APKs, SHA-256 `d5fb0185a39862ba0a0a9498342395f6e28dfd3397125bdb2674f41fe4074ada`, plus 70 focused tests and clean Debug lint. All work remained unpublished and unintegrated; host child completion did not close the parent or production/physical/release gates.

### OT-0255 Validate isolated Trail Dev packaging and partial physical UI

Built the separate Trail Dev Debug package without Bluetooth permissions and with the owning service disabled; Release and V1-Test boundaries stayed unchanged. An exact owner-approved APK was subsequently installed alongside the existing base application on the Note20 Ultra. The bounded physical walkthrough verified navigation and Activity recreation, found a nonfunctional Set up later action and recorded contrast concerns. It did not exercise nonempty delivery states, TalkBack, protected communication or two-pair operation. Emulator attempts also failed stable framework/Bluetooth-isolation readiness before application installation; boot diagnostics were not rendered application acceptance.

A separately approved seven-file host correction fixed the local navigation callback, permission-presentation restoration and unavailable-icon palette. Final validation passed 55 focused, 77 protocol, 529 Debug and 528 Release tests with clean lint and independent review. Corrected Trail Dev APK SHA-256 is `75b82e934caebd831c2b9f0a9f98bcc7f0fe92f2122757bf0631f136ed32a46c`; it was not installed in that correction or the subsequent October 29 integrity checkpoint. The earlier installed build therefore retained the observed defects. Existing [OT-0255](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286121766) records the reviewed evidence; full rendered/accessibility, production security, physical interoperability and release acceptance remain open. No Live integration, commit, merge, public V1 or website change was claimed.


### OT-0266b Host driver-contract fixture exception

- Owner-approved four-file host-only exception adds six deterministic D1-D6
  driver-event sequences using existing synthetic ports and actual P1-P3 owners.
  See [fixture contract](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p5-host-driver-contract-fixture).
- New fixture6 and affected regressions57 pass:63 groups across five executables;
  remaining80 consolidated groups reused unchanged. Both independent reviews CLEAR.
- Preserve seventeen existing dirty paths,260 runtime input hashes and prior
  evidence. Task evidence/reproduction belongs in
  `build/repeater-baseline/p5-driver-contract-20261028`. Broader P5 and P4 gates
  remain open; no hardware, production admission, target or public V1 change.

### OT-0266b P4 shared security and storage decision preparation

- Verified consolidated patch/manifest/receipt, seventeen candidate hashes,
  52 consolidation artifacts, earlier8 receipts/196 artifacts and260 inputs;
  reused corrected17-executable/137-group host evidence without new runtime work.
- Prepared [P4 decisions](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p4-security-and-storage-decision-packet)
  for trusted identity/membership/role producers, endpoint-secret exclusion,
  protected role/replay/ledger ownership, explicit rollback/time threat and
  retained radio reconciliation. Existing direct-only sessions are not relay
  credentials; namespaces/CRC and companion OAP0 stores are not generic protected
  Repeater backends. Decision0033 supersession is preserved.
- Proposed the smallest conditional seven-file single-ledger binding only after
  a named shared protected-store API and threat/boot contract are accepted.
  BLOCKED for implementation; new paths uncreated, fixtures NOT RUN. No Packet-v1,
  security framework, keys, hardware, production budgets or other-worktree change.
- Updated only existing four P4 planning files. Evidence/reviews/checks retained
  in `build/repeater-baseline/p4-preparation-20261028`; all prior source/evidence
  and dirty paths preserved. No cleanup, GitHub status, commit/publication or
  V1/website capability change. Stop for named owner decisions and separate scope.

### OT-0266b P1-P3 consolidated host integration

- Preserved existing detached Repeater candidate and all seventeen dirty paths;
  only this log and the decision report changed. Verified eight prior receipts,
  196 artifact hashes and all260 current matrix inputs together.
- Fresh affected matrix passed17executables/**137 reported scenarios/groups**.
  Independent integration review caught an inherited ten-group arithmetic error:
  old totals104/106/118/128/147 are superseded by94/96/108/118/137. No tests failed
  or were removed; old receipts remain immutable. Per-suite/count lineage audit
  accompanies the [consolidated handoff](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p1-p3-consolidated-integration-candidate).
- Runtime sources/tests unchanged: sole forwarder FIFO, P2 pending/finalclaim,
  B irreversible ledger/attempts, retained replay/radio uncertainty, expiry and
  terminal closure reviewed together. No new fixture required by review.
- Retain full seventeen-path patch, exact source/evidence manifest, raw alternate-
  index patch recovery check, fresh matrix and standalone reproduction recipe in
  `build/repeater-baseline/p1-p3-integration-20261028`. No Live/index modification,
  commit/publication/GitHub change, hardware or P4/P5/P6 implementation.
- Next candidate is existing P4 decision-only scope after separate approval.
  No cleanup or V1/public status change; all prior source/recovery evidence held.

### OT-0266b P3-B bounded host dispatch and resource accounting

- Implemented only the owner-approved seven-file host slice: private actual P2
  composition, one-source/two-global credits, irreversible full399616-us debit,
  one attempt, exact terminal/rearm and retained-port uncertainty invalidation.
  Existing forwarder remains sole FIFO; P2 owns pending bytes/final claim.
- Final strict matrix passed 17 executables / 147 reported scenarios or groups
  (128 prior + four existing airtime + fifteen B); no compiler/runtime stderr.
  Actual ledger/replay/port reconstruction, both transaction fault phases,
  persisted backpressure/rate denials, proof races, stale events, no-allocation
  hot path, unavailable-port expiry and terminal cleanup passed.
- Independent reviews and exact source/input/patch/evidence hashes retained in
  `build/repeater-baseline/p3b-implementation-20261028`; see
  [P3-B results](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p3-b-host-dispatch-implementation)
  and [host contract](protocol/REPEATER_HOST_DISPATCH_V0.md).
- No P4/P5/P6, production values, hardware, protected storage/endpoint keys,
  Packet-v1, other worktree, publication or GitHub status change. Private board
  read remains unavailable; current explicit human grant governs this slice.
  All prior dirty source/evidence retained; no cleanup, V1 score or website
  status change. Stop after host B; later work requires separate authorization.

### OT-0266b P3-B dispatch and budget decision preparation

- Verified P3-A patch/receipt, nine file hashes, 43 artifacts and 255 inputs;
  reused its 128-case host baseline. Existing airtime suite passed four groups;
  unchanged helper gives C=399616 us for proposed 255-byte/125 kHz SF7 fixture.
- P3-B remains BLOCKED: seven-file implementation authority and finite synthetic
  ledger/attempt/rearm/budget choices were still proposed. Prepared the exact
  [P3-B approval decision](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p3-b-implementation-decision-candidate),
  including no refill/refund/retry, retained radio uncertainty and conservative
  whole-queue retirement. No B code/contract/runner registration created.
- Current portfolio map moved Repeater authority to private Project #9, mapped
  item 286137273; direct read was unavailable. Old Project #1 snapshots remain
  history. No GitHub write/status change or authority inferred from old board.
- Evidence retained in `build/repeater-baseline/p3b-preparation-20261028`;
  only report/progress changed, all prior dirty source/evidence preserved.
  No cleanup or V1/public status change; stop for exact contract/profile/scope
  approval and reconciliation of any newer Project #9 decision.

### OT-0266b P3-A bounded host dispatch bridge

- Implemented only the approved nine-file P3-A scope in the existing isolated
  Repeater candidate; P3-B is not started. The forwarder remains the sole FIFO,
  preserving verified metadata, exact bytes and original enqueue/age.
- Added bounded post-auth/new-key admission gate, persisted pressure/uncertainty
  handling, expiry-only pruning and fixed-mode P2 metadata tickets with one-use
  claims. P2 owns pending bytes and final authority; legacy extraction refuses
  in bridge mode. Restart loses unsent work while durable replay remains spent.
- Final strict host matrix passed 15 executables / 128 reported scenarios or
  groups (118 prior + ten new). Original nine forwarder/twelve P2 test bodies
  and eleven-group P1 coordinator suite remain intact. No hardware, radio,
  protected-storage, protocol, endpoint-key or production acceptance.
- Independent security/test review and documentation checks are retained with
  exact patch/source/input hashes in
  `build/repeater-baseline/p3a-implementation-20261028`; see the
  [P3-A result](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p3-a-host-bridge-implementation).
  No cleanup, commits, publication or GitHub status change; next gate is separate
  P3-B contract/scope authorization. No V1 score or website status change.

### OT-0266b P3 dispatch and budget preparation

P1/P2 source and evidence were hash-reverified, including 35 P2 artifacts and
255 matrix inputs. The original seven-file P3 scope cannot connect actual P2:
current candidate output lacks original age/source provenance and a one-use
dispatch claim; queued radio acceptance also supplies no terminal/rearm proof.

The [P3 preparation packet](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p3-dispatch-and-resource-budget-preparation)
proposes a nine-existing-file P3-A bridge, then the original seven-file P3-B host
dispatcher, fourteen files in union. It freezes queue/pending/in-flight capacity,
post-authentication consumed-opportunity gates, irreversible finite quota/airtime
debit, serialized final claim, one attempt, explicit terminal/rearm and bounded
private diagnostics. F1-F12 remain NOT RUN acceptance cases. Implementation is
blocked under the old scope; the concrete expanded contracts/scopes await owner
approval. Only the existing report/log change; all source/tests/runner/contracts
and prior evidence remain preserved. No P3 code, radio, Packet-v1, endpoint-key,
GitHub, publication, cleanup, product-version, V1 or public-website credit.

### OT-0266b P2 host lifecycle supervision

The owner explicitly accepted the P2 lifecycle contract and its seven-file scope.
Host supervision now composes existing replay/forwarding owners with disabled
startup, bound one-use consent/Active lease, exact private-frame binding,
generation-first whole-queue retirement, deliberate recovery and terminal
shutdown. Real enrollment/storage, Packet-v1, target linkage and P3 radio/
airtime work remain excluded. Injected uncertain submission/rearm outcomes
contain; no transmission/rearm implementation was added.

All L1-L12 groups passed strict focused validation. The final affected matrix
passed 15 executables: all 106 prior scenarios/groups plus 12 lifecycle groups.
P1's 11 coordinator groups and source are unchanged. Separate security and
test/source review findings are corrected and independently cleared; see the
[P2 implementation closeout](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p2-host-lifecycle-implementation-closeout)
and [host API contract](protocol/REPEATER_HOST_LIFECYCLE_V0.md). Original/P1/
preparation evidence, failed author attempts, final source hashes, patch and
receipts remain retained in the task-owned implementation child. Existing dirty
task-plan/backlog/P1 test bytes are preserved. This is synthetic host evidence,
not physical or production acceptance; parent/P3-P6 gates remain open. No GitHub
write, commit/push/merge, cleanup, product version, V1 or public-site credit.

### OT-0266b P2 lifecycle contract preparation

P1's source, preserved planning files, 28 artifacts and 252 matrix-input hashes
were reverified, along with 22 original baseline artifacts. The existing packet
still requires acceptance of a concrete host lifecycle contract and separate P2
implementation authority. The owner's conditional instruction therefore takes
the preparation-only path; no lifecycle C++, test or runner file was created.

The [P2 contract candidate](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p2-lifecycle-supervision-contract-candidate)
defines startup, provider-bound synthetic admission/consent, suspension,
reconstruction, expiry, injected radio faults, shutdown and whole-queue
retirement while preserving P1 replay guarantees. Its exact seven-file proposed
scope and L1-L12 pass/fail cases are ready for owner review. P1's 106 host
scenarios remain existing evidence; no P2 runtime result is claimed. Only the
existing report and this log change; task-owned preparation evidence preserves
prior bytes. No P3, hardware, target, Packet-v1, GitHub write, publication,
cleanup, product version or V1/public-website credit is added.

## 2026-10-27

### OT-0237e Production security decision preparation

Prepared the [conditional production recommendation](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=270978428): pinned libsodium, separate signing/agreement keys, Noise XK, purpose-separated pairwise AEAD and compact Packet-v1 framing. Existing lifecycle, persistence, retirement, custody and independent-admission gates remain open. The owner decision and a bounded host-only codec slice are specified; no production selection, implementation, hardware execution or acceptance is claimed.

Later on October 27, the isolated host candidate completed compact Packet-v1 codec/security proof and authenticated-session/driver facade work. Recorded gates included 46 codec checks, 140 crypto groups and the later 863-assertion armed-facade run, with synthetic transport regressions and independent security/test review. Actual driver code used host SDK/RadioLib stubs and synthetic authority; no target build, RF, hardware execution, production selection or Live integration was accepted. The existing [OT-0237e](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=270978428) owns this host evidence and its still-open production admission; this later implementation checkpoint supersedes the earlier same-day proposal-only next-step wording without erasing it.

### OT-0005j Validate isolated Android Packet-v1 protocol foundations

Completed the six-file protocol-only candidate: 77 tests across ten suites, 119 golden rows and exhaustive semantic combinations, with independent security/test review and documentation checks. Runtime/session and physical interoperability were separate later gates; no production authority, device operation or release resulted. Evidence is retained on the existing [OT-0005j](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=270977413).

### OT-0266b P1 host replay recovery coverage

The owner conditionally approved the recorded D1-D7 direction and explicitly
authorized the existing P1 test-only slice without GitHub registration or status
changes. Two coordinator scenarios now cover rate-limited replay persistence
with spare queue capacity and saved-but-unsent loss across fresh host owners.
Write/generation counts, retained duplicate refusal, zero extra save/release and
pre-expiry empty-queue assertions pass. The focused coordinator has 11 passing
groups; the affected 14-executable matrix passes all 104 prior scenarios/groups
plus two new groups, 106 total. Production source and Packet-v1 remain unchanged.

Separate independent security and test reviews found no blocking issue. See the
[P1 closeout and local evidence inventory](testing/OT-0266b-REPEATER-PROVISIONING-RECOVERY-2026-10-01.md#p1-host-recovery-test-closeout).
The original baseline is preserved; P1 output, preimages, patch and hashes stay
in its task-owned ignored child directory. Earlier task-plan/backlog dirty bytes
remain unchanged. This is synthetic host reconstruction evidence, not physical
power-loss, protected storage/authentication, durable frame or airtime recovery
acceptance. OT-0266b and P2-P6 gates remain open; no hardware, target, public
website change, V1 credit, publication, cleanup or automatic P2 continuation.

## 2026-10-26

### OT-0170a S24 saved-device BLE and Activity resume

The updated V1-Test APK was installed on the S24 with app installation history and Nearby Devices grants retained. One bounded scan registered, received saved-peer advertisements, stopped normally, and completed GATT connection/service discovery. Two Activity reattachments and one same-instance resume preserved the connected UI without a second scan or observed disconnect. The [physical record](https://github.com/orgs/Limited-Underground/projects/8?pane=issue&itemId=286127059) identifies the exact APK, private diagnostic capture hashes, timestamps, and limitations. Automatic stale-`Blocked` recovery passed the Android host matrix but did not occur physically in this trial. OT-0170a-2 and its parent remain open; no release, V1-progress, or website credit is claimed.

### OT-0304 Production-launch host prerequisite reconciliation

OT-0304-1 remains open. The earlier Note20 explicit-Start stall was reproduced and corrected by [OT-0304b](testing/OT-0304b-PENDING-START-2026-10-01.md); its bounded [Note20 checkpoint](testing/OT-0304b-NOTE20-CONFIRMATION-2026-10-01.md) reached protected Ready and retained the draft through rotation, reopening and larger text. The subsequent BLE lifecycle changes touched the same owner/controller path, but the post-change Android test reports from this morning pass 477 debug, 476 release and 532 V1-Test cases with zero failures, errors or skips. This reuses current-candidate results rather than repeating accepted matrices.

Host/physical matrix review: OT-0301/0302/0303 have accepted host scope for ordered setup, protected settings and saved-device recovery. Production entry/explicit Start and bounded Note20 rotation, larger text and draft retention have the evidence above. The October 26 S24 result adds saved-device discovery, GATT and connection-preserving resume, not fresh first-use or automatic Blocked recovery. The earlier original-device application read/USB restart failure was not reproduced by later guarded custody/restoration, but its hidden cause and executing original profile remain unknown. The [standard settings trial](testing/OT-0304-STANDARD-SETTINGS-PHYSICAL-2026-10-01.md) passed protected Ready and fresh name/region READ, then timed out before a durable public READ ACK. Its [automatic observation helper](testing/OT-0304-AUTOMATED-PHONE-OBSERVATION-2026-10-01.md) is host-tested against retained captures; no new physical session used it. The original control still needs the accepted second-device clock correction after control duty. Fresh first-use, full saved-state continuity, exact resident/candidate profile, public-settings ACK, warm restart and production-launch acceptance remain unverified. No new code, device operation, V1 credit or release claim resulted from this review.

The same-day READ/ACK preflight located the missing protected closeout in a completed, verified restore set; its frozen manifest, observation owner, landscape Note20 APK and standard candidate match restored bytes. The currently installed Note20 V1-Test APK also matches the frozen landscape APK (12,007,386 bytes; SHA-256 F992DA1F187A533C9CAE3C1E5C368FDA9FB4B140861B3186449164288AFB80F5). The current phone helper matches its frozen SHA-256 CB60EE2D9B1052D095DBA34BF55F79F66F833BEA1DD988F02AC0CF43F920B219. USB enumeration matches the registered Trail Bench identity, but fresh isolated ROM identity verification has not occurred. Historical receipt custody is not a current one-use grant, fresh caller configuration or complete recovery readiness. The validated operator requires a temporary candidate application write and original restoration; this task's explicit no-flashing restriction excludes that operation. No capture, public READ/ACK request, device state change or substitute firmware path occurred. The public READ/ACK remains unobserved; a later trial needs exact fresh inputs, operation-bound authority and the existing recovery procedure, or a separately validated READ-only method against a proven capable resident profile.

The owner subsequently authorized one temporary candidate install and original restoration, conditional on full preflight. This authorization removed the no-flashing restriction for that single session but did not establish operational readiness. Read-only preflight found the exact candidate and four historical original reference files hash-matched in protected restore custody; their historical source paths are absent from Live. Current NVS and both state halves have not been freshly captured twice, so present-state restoration and independent recovery are unproved. USB metadata matches the registered Trail Bench, but another unregistered serial device is present and the required isolated ROM identity read has not occurred. The old caller pins a different APK and historical paths; the newer tested phone helper has no execution-ready caller or fresh one-use grant. Rebinding it requires a reviewed, device-free validated integration. No flash, capture, test request, restoration or board operation was attempted. The physical attempt belongs to separate board child OT-0304-2; OT-0304-1 host tracking remains in progress. Do not use historical grants or files as current recovery authority.

After the owner isolated Trail Bench and placed it in ROM mode, the approved read-only identity verifier returned `OTDEV-ID/v1 MATCHED OT-DEV-001` on the single registered USB instance; the extra unregistered serial port was absent. The same USB instance remained present after verification. No MAC or protected identity was displayed in public evidence. This match is valid only for the current uninterrupted ROM/port session; it does not carry forward through disconnect or re-enumeration. The historical operator hardcodes the older APK, registry and original-source pins, while the tested newer phone helper has no operational caller or self-grant. Repointing those constants would bypass validated checks, so no successor caller, grant, capture, custody read or firmware write was created. Current-state NVS/state capture and independent restore-only recovery remain open; the public READ/ACK was not attempted. After this read-only check, the owner tapped RESET and reported the usual Trail Bench screen returned. This is an owner-observed display result, not a fresh firmware-byte, protected-state, connection or READ/ACK verification; the ROM identity must be repeated in any later operational session.

The separate current-root READ/ACK caller and independent restore-only controller are now executable software, with no hardware execution in this work. A fresh runtime capsule passed its inert probe; the origin context binds reviewed caller code, candidate, Note20 APK, registry and historical originals without a circular restore dependency. The caller and restore controller verify the same origin SHA-256 CEFA8EB45C76E7D6D40487F345088603D2AF88C8BC65C2DFC6AA21A3F20B6881. Caller SHA-256 is 9201DDBAAF2AADEEFFA9DDD1CBA9A8026B19B66A02A6CF35C38C71D14948F8FA; independent restore CLI SHA-256 is 40D92F8DDFB3421EC1ACCB180FD4EF40D28EEC411407C951D471589E9816B72F. Both pinned-runtime inert checks pass without serial or phone access. Focused synthetic suites pass 19 caller/preflight, 16 restore/authority compatibility, eight custody-validator, 42 unchanged trial-engine and 46 unchanged phone-observer tests. The original four retained images match their hashes in new private task custody; this does not prove present board equality. No fresh one-use engine or challenge-bound phone grant, current-state NVS/state capture, physical recovery proof, firmware write, public READ/ACK or device acceptance was produced. The previous ROM identity match ended with RESET; OT-0304-1 remains In Progress, and OT-0304-2/parent physical gates remain open.

## 2026-10-25

### OT-0170a Publish bounded setup and saved-device host evidence

[PR #64](https://github.com/Limited-Underground/Trail/pull/64) published the reviewed host matrix and progress entry. Its 129-test host child remains separate from first-use, saved-state and physical parent acceptance.

### OT-0177a Publish C01 synthetic host-schema evidence

[PR #65](https://github.com/Limited-Underground/Trail/pull/65) published the bounded C01 schema tests/report after required checks. Synthetic schema success does not accept full checklist review, export/privacy behavior, Save/Share or physical support-export acceptance.

### OT-0340 Publish portable firmware and Android pickup

[PR #66](https://github.com/Limited-Underground/Trail/pull/66) published only the portable handoff documents after required checks; approved main reached `c96d93ea459a7c41cf453e27edea082985650fa6`. Unrelated local work was retained. This documentation publication did not close the recovery exceptions or add device, security, release or V1 acceptance.

## 2026-10-24

### OT-0170a Focused setup and saved-device host matrix

For Trail V1 child OT-0170a-1, a focused Android host matrix passed: 129 tests across ten JUnit suites with zero failures, errors, or skips. Independent review matched selected source and test hashes; see [focused evidence](testing/OT-0170A-HOST-MATRIX-2026-10-24.md). This closes only the host child; device and parent acceptance remain open, with no V1 or website credit.

### OT-0340 bounded local baseline accepted

On October 23 in America/New_York, the owner accepted the bounded local Trail
source-recovery baseline and authorized ordinary host-only development from the
approved C: checkout with five retained exceptions. OT-0340 remains In Progress;
E: delta bytes, cloud/off-device recovery, the stale saved-project path and
historical/ignored holdings remain open, while device, release, security-operator
and publication gates remain separate. This decision adds no V1 or website credit.

### OT-0340 Restored-source host validation and scoped maintenance

The owner-selected C: source received an independently reviewed three-file repair
to Trail's frozen historical host harness. A fresh, SHA-matched D: copy then
passed the complete `Test-Host.ps1 -SkipSecurityOperators` wrapper with child
exit 0, stopped processes and postflight checks. Android's 184-task host matrix
and a targeted 604-command firmware matrix passed separately. These are host
results, not device, product, release or owner acceptance. The D: full-host copy
remains a one-run diagnostic and is not an accepted reusable source restoration.
After synthetic and real dry-run checks, only duplicate SDK/cache children in two
failed Android D: test copies were retired, freeing 2,477,122,452 logical bytes;
their unique logs and recovery evidence were retained and hash-verified. The
encrypted protected archive passed local integrity checks; its OneDrive upload
was still in progress at the last dated owner report; current cloud progress is
unverified. Cloud retrieval and an off-device restore remain open, but the owner
clarified that OneDrive never blocks local work. The eleven-file source/documentation delta
postdates the initial preservation package; a fresh D: reconstruction matched all
3,076 ordinary files. Its exact current capture receipt is linked from the parent
recovery coordinator. E: delta bytes remain unverified under the storage-only rule.
See [OT-0340 evidence](testing/OT-0340-TRAIL-SOURCE-RECOVERY-2026-10-23.md).

The owner set a project-specific reversible retirement holding area, with
deeper keep/return, archive or delete decisions deferred. Two previously held
Trail build batches were moved into it with an origin index. A
quick name-level scan found source, private, recovery and acceptance material
alongside build output, so the held folder remains pending audit. The final
eleven-file source freeze supersedes the older nine-file account; the current
status and handoff were corrected accordingly. No live checkout or historical
Trail source tree was moved, and no V1 or website credit changed.

## 2026-10-23

### OT-0340 Reconcile Trail source recovery baseline

The [source-recovery evidence](testing/OT-0340-TRAIL-SOURCE-RECOVERY-2026-10-23.md)
records the owner-selected C: checkout, two additional dirty worktrees and a
distinct historical E: checkout. Three ordinary source packages and one opaque
historical-artifact package passed E: capture and D: hash-verified restore.
Local OneDrive folder copies passed byte comparison; cloud retrieval and
off-device restoration remain unverified. Originals and all worktree Git state
were retained. The historical policy commit was dispositioned and two
safeguards carried forward. Metadata-only inventory counted protected holdings;
the isolated host suite stopped on two historical local-path findings. Protected
payload custody, cloud retrieval, full recovery and owner acceptance remain open. No device,
feature, release, publication or V1 credit was claimed.

## 2026-10-22

- Owner-authorized recovery established the portable working contract and resume
  route while ordinary feature work remains paused. The
  [recovery baseline](testing/RECOVERY-BASELINE-2026-10-22.md) records the initial
  source revision, 19 preserved dirty entries, changed governance documents,
  validation scope and unresolved recovery task identity. Earlier documentation
  checks and final provenance checks passed, including all 18 documentation tests.
  No device, product acceptance, publication or V1 credit is claimed.

## 2026-10-21

### OT-0238c Implement reset_preparation predevice selection gate

Micro-task OT-0238c-27 (host-only): selection gate now admits explicit
`reset_preparation` with strict integer `group == 1`, mirroring revoke. Focused
predevice-resume suite: 62 tests OK in 99.850s. Report:
[OT-0238c-RESET-PREPARATION-SELECTION](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=278911816).
Evidence under protected owner-held receipts. No
package, USB, launcher, or physical acceptance. Next child OT-0238c-28 inert
successor package admission remains separately accepted.

### OT-0238c Admit inert reset_preparation successor package

Micro-task OT-0238c-28 (host-only): KIND/STAGE/profile
`ot0238f-reviewed-reset-preparation-successor` with inert package receipt
(`launcher_created=false`). Portable successor tests: 5 OK; predevice suite
still 62 OK. Report:
[OT-0238f-RESET-PREPARATION-ADMISSION](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=278911862).
Evidence under protected owner-held receipts. No
USB, launcher activation, or physical acceptance. Next child OT-0238c-29
remains separately accepted.

### OT-0238c Stage reset_preparation launcher for physical attempt

Micro-task OT-0238c-29 (host-only): empty session/readiness nonce dirs, staged
owner-workflow plan, refusing session template, and staged launcher CMD
(exit 2). Receipt keeps `usb_authorized=false` and
`physical_authorization_required=true`. Report:
[OT-0238f-RESET-PREPARATION-LAUNCHER-STAGING](https://github.com/orgs/Limited-Underground/projects/1?pane=issue&itemId=278911884).
No USB, grants, workflow execution, or physical acceptance. Owner action
remaining: Physical Authorization Required before any USB attempt.

## 2026-10-20

- OT-DEV-001 connected to the Trail Android app after re-flashing the known-good `heltec_v4_bench` application image (owner-reported; no OT-0238c or RF acceptance): [hardware note](../tests/hardware/OT-DEV-001-CONNECTION-2026-10-20.md).

## 2026-10-19

### OT-0251b Clarify bench factory-reset operator instructions

Closed locally for the owner-approved documentation-only correction in the
[bench guide](../firmware/targets/heltec_v4_bench/README.md). The exact interaction
wording identifies the implemented BOOT/GPIO0 input, requires an initial release,
and makes the confirmation press and release explicit within the following
10-second window. Physical Button 1/Button 2 numbering remains UNKNOWN;
ordinary-build/display conditions and the existing physical-acceptance warning
and durable-cleanup boundary are retained.

Source comparison used the [input definition](../firmware/targets/heltec_v4_bench/main/heltec_v4_factory_reset_input.hpp),
[gesture recognizer](../firmware/components/companion/src/companion_factory_reset_gesture.cpp),
[application wiring](../firmware/targets/heltec_v4_bench/main/app_main.cpp) and
[display guard](../firmware/targets/heltec_v4_bench/main/heltec_startup_display.cpp).
Validation is limited to exact diff/source comparison, read-only independent
review and existing-work/schedule preservation checks. Tests and builds were
not run, as explicitly instructed. No source/header/build changes, device/E:
access, commit or push. This local completion does not create or close a GitHub
Project card or grant physical, release or V1 acceptance. Existing work and the
scheduled batch are preserved; public website status is unchanged.

## 2026-10-18

### OT-0248 Reconcile firmware scope, targets and protocol fixtures

[Bounded reconciliation](testing/OT-0248-FIRMWARE-SCOPE-RECONCILIATION-2026-10-18.md)
maps accepted V1 scope to bench/evaluation source, protocol fixtures and dated
evidence. Historical failures and host/USB/RF/phone boundaries remain distinct;
unsupported coverage and physical acceptance remain UNKNOWN. Existing name and
configuration consumers are identified. One proposed source-only follow-up would
trace the two protocol-v0 vectors to exact C++/Kotlin expectations; not started.
Documentation only: no firmware tests/builds, device/E: access, implementation,
commit or push. No V1 or public website capability change. Owner acceptance and
publication remain separate gates.

### OT-0238c Publish GNSS lifecycle and recovery host work

[PR #53](https://github.com/Limited-Underground/Trail/pull/53) merged reviewed
GNSS lifecycle tools/tests and OT-0101e documents, selected recovery helpers/tests,
and one Android fullscreen call at [7721067](https://github.com/Limited-Underground/Trail/commit/7721067f308f925ef7d96d520bf76ea3cf588c69).
Original local work was preserved before reconciliation; older gallery and
E-only build-helper variants were not replayed over newer public safeguards.

Initial CI exposed tests depending on ignored local evidence.
[f54cf1f](https://github.com/Limited-Underground/Trail/commit/f54cf1f1d603dceeb3f6acaddaefafec515e7df2)
added three tracked historical policy fixtures, preserving size/hash checks and
exact bytes. All 40 interactive-launch tests passed with private reads blocked.
[75aace9](https://github.com/Limited-Underground/Trail/commit/75aace9601c3b3d23fb6d1cd73d0e34698d5ab75)
made cancel/recovery-A fixtures portable; all 58 predevice-resume tests passed
under the same restriction. All seven final PR checks passed, including Windows
core host tests and host matrix. This is source publication and host validation,
not new device, RF, Android BLE, full OT-0238c, V1, package or release acceptance.
Existing historical evidence remains dated; no public website capability changed.

## 2026-10-17

### OT-175 Publish host inbox and phone foundations

[PR #50](https://github.com/Limited-Underground/Trail/pull/50) published the
five-file host-only device inbox model; [PR #52](https://github.com/Limited-Underground/Trail/pull/52)
published reviewed phone consent/inbox/snapshot foundations and tracking plans.
Both publication gates passed all seven configured checks. The main checkpoints
were [71dcc9a](https://github.com/Limited-Underground/Trail/commit/71dcc9a4226f6e5d539fbea92edfc184c614f09e)
and [5b2dc92](https://github.com/Limited-Underground/Trail/commit/5b2dc925e14feeaa675561f8c9d167c999a9f68d).
Source publication does not establish protected storage, authenticated transport
or ACK composition, live app wiring, physical acceptance or additional V1 credit.
The phone validation record and remaining gates are documented below.

### OT-175 Validate existing phone inbox foundations for publication

Extracted existing host-only consent, synchronized inbox and snapshot storage
foundations while preserving newer public reset, notification and gallery guards.
The 25 focused tests and complete 1,510-test Android matrix passed, with all three
variant lints, four APK assemblies, unsigned-package inspection and independent
source review. The plaintext storage adapter remains unwired; protected storage,
transport/controller composition and physical acceptance remain open. No V1 or
public website capability change. [Validation and limits](testing/OT-175-PHONE-INBOX-PUBLICATION-2026-10-17.md).

## 2026-10-13

### OT-0238d Allow the remove-access test choice

The exact `revoke`/integer group-1 selection now passes fresh intent/readiness
and derived-authorization host checks while wrong, changed and consumed inputs
remain refused. The declared 120 host tests, documentation checker and
independent review passed; the owner accepted this host scope. Package admission
and device execution were separate gates. No physical or V1 claim.
[Owning evidence](testing/OT-0238c-REVOKE-SELECTION-2026-10-12.md).

### OT-0238e Admit a separate remove-access successor package

The explicit new route binds reviewed profile/core/source/capture provenance
and the actual selected inputs. Both review-core records now reject changes
before package verification or owner markers. All 167 local tests plus the
repository documentation checker and independent review passed; the owner
accepted this host scope. Actual private evidence stays local, while public
synthetic selectors are validated separately for publication. No runnable
package, grant, device work, full OT-0238c acceptance or V1 credit.
[Owning evidence](testing/OT-0238e-REVOKE-ADMISSION-2026-10-13.md).

## 2026-10-12

### OT-0238c Record capture/release and one retained-rekey USB pass

One authorized capture-only run passed and released both nodes with original
firmware preserved. Its guarded-read equality/lease closure relies on pinned
source and successful receipts; separate per-read telemetry/live lock probing
was absent. A later separately authorized retained-rekey/group-1 USB case passed
initial enrollment, both guarded restarts, fresh activation, 8 + 8 authenticated
statuses, eight actual device confirmations and expected old-epoch refusal.
Exact current-attempt originals/settings were restored and verified; clean
boots, handles/custody/leases and fresh owner usual screens passed independent
closure review. Historical failures/holds remain preserved. RF, Android BLE,
revoke/reset/recovery, full OT-0238c and V1 acceptance remain open. No V1 score
or public website capability change.
[Capture-only evidence](../tests/hardware/OT-0238c-CAPTURE-RELEASE-2026-10-12.md);
[retained-rekey evidence](../tests/hardware/OT-0238c-RETAINED-REKEY-2026-10-12.md).

## 2026-10-11

### OT-0238c Preserve settings mismatch and manual recovery observations

The authorized attempt stopped before candidate installation at retained A NVS
freshness comparison. Automatic release failed and both screens were blank.
The owner separately authorized one brief Button 2 restart each, sequentially,
and confirmed both usual screens. Those observations do not establish byte
restoration or automated custody closure; failed journals remain preserved.
The mismatching bytes were discarded by the old adapter, so the exact changed
settings remain UNKNOWN. Computer-only mismatch/release correction and
independent review precede another device attempt. No enrollment acceptance,
V1 credit, firmware build, Git publication or website capability change.
[Owning evidence](../tests/hardware/OT-0238c-CAPTURE-MISMATCH-2026-10-11.md).

### OT-0238c Correct terminal mismatch cleanup without changing originals

Added cleanup-only current-NVS evidence with continuous custody, five immutable
span checks, safe-marker/stability checks and durable readback before a single
reset. Candidate freshness remains strict; old backups and held journals are
not replaced or reconciled. Reporting distinguishes drift release from verified
originals. Independent review identified phase/envelope/reporting guards and a
lock-order defect; these are corrected. The final four isolated host suites pass
all 137 cases. A failed aggregate run and interrupted validation are preserved
and excluded from acceptance. The source correction is independently approved;
runtime packaging, historical custody reconciliation, exact settings cause and
physical acceptance remain open. Changes are local/uncommitted; no device
operation, firmware build, Git publication, V1 credit or website capability change.
[Owning evidence](testing/OT-0238c-CAPTURE-MISMATCH-2026-10-11.md).

### OT-0238c Review successor launcher and preserve unresolved recovery hold

Assembled v18 with the exact reviewed cleanup delta and unchanged firmware.
Independent structural and literal review approved the recovery-blocking launcher;
the familiar CMD now matches it and was not executed. Direct entry and schema
bypass regressions pass in 124 isolated policy tests. An immutable manual-recovery
disposition passes 16 tests, preserves all 39 old session files and leaves old
custody and byte equality unresolved. The dedicated diagnostic controller,
launcher and receipt consumer pass 25 focused tests and four maintained-session
simulations, with final independent review approved. Fresh exact authority and
current device bindings precede physical inspection. No devices, native popup, new grant,
Git publication, V1 credit or website capability change.
[Owning evidence](testing/OT-0238c-LAUNCHER-RECOVERY-2026-10-11.md).

### OT-0238c Inspect both originals and preserve current settings divergence

The first host package refused on a fourteen-source versus thirty-six-file
policy inventory mistake before device access; its unused grant is preserved
and abandoned. Fixed-manifest recursive inventory/hash checks, 26 affected
tests and actual-v18 regression pass. Independent review approved corrected
source/builder and exact fresh capture-only authority before device execution.
Retained capture completed; strict freshness stopped on A NVS. Cleanup separately
preserved divergent current NVS on both nodes and independently verified each
node's five immutable original spans before one guarded original restart.
Controller exit 0, null cleanup failure, closed handles/lease, released new
journal and absent new active marker are verified. Owner confirmed both usual
screens. Final independent review and offline linkage passed. All 39 old files,
historical hold and baseline remain unchanged; no candidate eligibility, V1
credit, firmware installation, Git publication or website capability change.
[Owning evidence](../tests/hardware/OT-0238c-RECOVERY-INSPECTION-2026-10-11.md).

### OT-0238c Correct fresh settings capture and review the exact successor

Offline live-record comparison found only PHY calibration payload changes;
Trail settings payloads match, while the historical trigger remains unknown.
The explicit new mode retains five immutable firmware backups and freshly saves
safe stable current NVS, with exact six-span freshness, handoff and restoration.
The historical mode and all held evidence remain unchanged. Independent review
rejected an overbroad v1 history walk; preserved v1 records are superseded by
the finite maintained diagnostic boundary and fixed v2 metadata. All 281 local
host cases, actual artifact admission, eight adverse refusals, isolated runtime
and inert default bootstrap passed. Exact source/package/literal reviews approved
the successor; the familiar CMD is repointed and not executed. No device/native
operation, live authority, firmware build, V1 credit, Git publication or public
website capability change. Full OT-0238c remains In Progress.
[Owning evidence and next physical gate](testing/OT-0238c-CURRENT-SETTINGS-CHECK-2026-10-11.md).

## 2026-10-10

### OT-0238c Record retained restart failure and complete restoration

The authorized retained-rekey attempt reused the familiar launcher, completed
practice, accepted firmware and saved originals. Six physical confirmations and
eight first-generation USB statuses passed. Automatic restart returned the generic
restart_failed with about 890 seconds left at the first failure observation; no
generation-2 startup or new-key acceptance was earned. Frozen ROM/runner failures
are null, so the inner cause remains UNKNOWN. Both originals passed six-span
restore/readback, original boot, handle/custody release and actual owner screen
confirmation; independent closure found no cleanup failure. Computer-only
reproduction of the actual restart adapter is next. Full OT-0238c stays In Progress;
no V1 credit, firmware rebuild, Git publication or public website capability change.
[Owning evidence](../tests/hardware/OT-0238c-RETAINED-2026-10-10.md).

### OT-0238c Preserve the first restart rejection

Computer-only partial composition exercised the actual restart methods and worker
logic with synthetic SDK/transport. The old-code probe did not reproduce the
physical cause; missing reset namespace and deadline-extension theories were not
established. The local correction preserves a frozen, sanitized restart diagnostic
and gives exact-original NVS mismatch its existing original_changed category.
All guards and restoration obligations remain unchanged. Independent source
review found no issue. Adapter 39 tests passed; runner 74 of 75 passed in its first
complete run, and its sandbox-permission-blocked capture-handoff case passed a
single permitted rerun. Both exact-prior sources reproduced that environment
failure. Full OT-0238c and physical root cause remain unresolved; sealed runtime
and launcher unchanged, no new hardware test, firmware rebuild or Git publication.
The exact owner-approved physical result was posted to the live checklist and
remains In Progress. [Owning evidence](testing/OT-0238c-RESTART-DIAGNOSTICS-2026-10-10.md).

### OT-0238c Assemble and review the diagnostic successor

Prepared v17 with exactly the two reviewed diagnostic policy changes; retained
firmware, remaining runtime files and saved originals. Added strictly pinned
runtime succession and the exact preparation parent, preserving old-schema
rejection, fresh authority and all device/recovery limits. The status collector
now retains the optional restart diagnostic. All 63 affected host cases and three
collector cases pass; isolated runtime, pure-template and non-main bootstrap
gates pass. Independent source/artifact/literal reviews found no unresolved
findings. The familiar CMD is repointed but not executed. Physical cause remains
UNKNOWN; no device test, V1 credit, Git publication or public capability change.
[Owning evidence](testing/OT-0238c-RESTART-PACKAGE-2026-10-10.md).

## 2026-10-09

### OT-0238c Separate historical readiness from today's Windows session

The owner-authorized resumed launch stopped before current readiness and device
setup. Its original terminal category remains UNKNOWN; current Windows session
evidence and an actual read-only regression reproduce the historical/current
scope mismatch. The bounded correction preserves pinned practice and timestamps,
retains fresh current-scope/clock checks, and records sanitized terminal failures.
The final affected local matrix passes 87 cases, with the original fixture
sentinel collision retained and unchanged passing gates reused. Independent
source, succession and literal review, pure template inputs, isolated non-main
bootstrap and actual read-only current-native/history checks pass. The familiar
CMD is repointed to reviewed bytes; consumed sessions remain immutable and new
destinations empty. No popup/device retry, build, grant, publication, V1 credit
or public website capability change. Full OT-0238c remains In Progress.
[Owning evidence](testing/OT-0238c-HISTORICAL-READINESS-2026-10-09.md).

### OT-0238c Pass first physical enrollment and restore both originals

The fresh one-trial confirmation preceded the same launcher and its sole current
Ready popup; completed practice was not repeated. Retained originals passed one
live equality sweep per role without reacquisition. Independent current handoff
review released with 1649.988 seconds of unchanged execution reserve. Both exact
V4.2 candidate installs/boots, six device confirmations, COMMIT/READY and eight
authenticated USB status transfers passed; final READY B retained21.138 seconds.
Both originals passed six-span restoration/sweep and boot verification; handles
and custody closed and actual normal-screen reply matched its fresh request.
Independent closure accepted all67 bound events and settled ownership. Source,
firmware, toolchain and accepted tests were reused. Full OT-0238c remains In
Progress: retained/revoke/rekey/recovery, Android end-to-end and RF are separate.
No V1 credit, Git/public website publication or new firmware build.
[Owning physical evidence](../tests/hardware/OT-0238c-FIRST-2026-10-09.md).

### OT-0238c Prepare the retained-session restart and new-key case

Two external helpers now bind the exact reviewed FIRST or retained-rekey selection
and admit only the new successor parent. Case/group substitution and popup-time
fixed-input changes refuse before authority is saved. The final affected matrix
passes 91 synthetic cases; the actual wrapper and pure template pass. Independent
source, manifest, binding, plan and literal reviews precede the exact non-main
bootstrap and familiar CMD repoint. Firmware, core14, originals and completed
practice are reused; fresh destinations are empty. Pair warm-ROM cost remains
unmeasured under unchanged limits. No device/native operation, grant, rebuild,
publication, V1 credit or public website capability change. Full OT-0238c stays
In Progress; next is one freshly authorized retained-rekey device case.
[Owning preparation](testing/OT-0238c-RETAINED-PREPARATION-2026-10-09.md).

## 2026-10-08

### OT-0238c Batch queued replies without weakening fresh checks

The response reader now uses the existing line bound for fully queued replies,
preserving fresh checks around every actual SDK operation and leaving startup
reads and deadlines unchanged. Five focused tests, an old-cap failure control,
four independent adversarial/bounds checks and 247 affected tests pass. The
accepted matrix retains one obsolete read-count assertion failure and reuses
four unchanged passing suites after a USB-only test correction. Physical timing
and historical B delivery remain unknown; no owner/device step was repeated.
The v16 capsule passes independent provenance/copy review, isolated verification
and deliberate inert refusal, reusing accepted firmware. Full trial admission
and physical timing remain separate; no V1 credit or website capability change.
[Owning evidence](testing/OT-0238c-REPLY-BATCHING-2026-10-08.md).

### OT-0238c Connect the reviewed runtime to the existing launcher

An exact successor template-parent allowlist addition and private binding now
connect v16 to the familiar launcher path. Source, preclock, binding, plan,
literal and repoint reviews pass; 35 interactive and 16 wrapper tests pass with
the original environment/helper failures retained. Instructions, limits and
all 14 core/capsule sources are unchanged. Original launcher bytes are archived,
old session/approval records remain untouched and fresh folders stay empty.
Only synthetic/static admission and inert refusal ran; no native/device/grant,
new firmware build, V1 credit or website capability change.
[Owning evidence](testing/OT-0238c-LAUNCH-BINDING-2026-10-08.md).

### OT-0238c Preserve passed setup checks after pre-device coordination stopped

The owner completed the visible word/position check and human-only practice,
but root's approval handoff arrived after the pre-device wait. No capture grant,
launch intent or device journal was created; the old terminal category is UNKNOWN
because it was not persisted. The bounded resume source passes 76 affected host
tests and three real read-only Windows process-API cases, preserving original
failed fixture logs. Prior proof timestamps remain historical; fresh approval
precedes one current readability/ready popup. V16/core, firmware and physical
ceilings remain unchanged. Final static, succession, binding, plan and literal
reviews pass; the actual inert template-input gate and old-fails/new-passes
bootstrap regression pass. The familiar CMD contains the reviewed resume bytes;
old bytes and failed-stage observations remain preserved. The owner has deferred
device execution. No V1 credit, publication or website capability
change. [Owning evidence](testing/OT-0238c-PREDEVICE-RESUME-2026-10-08.md).

## 2026-10-07

### OT-0238c Add bounded COMMIT and READY timing diagnostics

Controller, wrapper, and USB-client COMMIT/READY boundaries now emit fixed privacy-safe
timing rows after closure, with fresh guards, authority checks, and deadlines
unchanged. Focused validation passed 10 tests/37 subtests; the accepted affected
composite is 311 tests across seven suites (301 from six passing suites plus
10 standalone runtime tests). The original combined run's two runtime reload
errors, initial `runpy` import errors, and sandbox `os.link` denial remain
recorded. Independent review accepted this bounded host increment; historical
COMMIT B delivery/apply remains unknown and full OT-0238c remains In Progress.
Next: computer-only assessment of measured final-command guard cost against the
remaining deadline, preserving all fresh checks. No physical device, grant, USB,
firmware build, V1 credit, or website capability changed. [Timing evidence]
(testing/OT-0238c-COMMIT-TIMING-2026-10-07.md).

## 2026-10-06

### OT-0238c Correct hard-to-read neutral setup labels

The owner-visible setup check did not earn readiness; the owner reported hard-to-read
coordinates. No device access or live grant occurred. The neutral-only larger
bold layout passes 53 focused tests and independent source review, while device
fonts, clocks and attestation stay unchanged. Firmware and unaffected validation
are reused with exact pins. Additive successor package and single-launcher reviews pass, with 37 private
preparation tests. Actual owner readability remains pending. [Owning evidence and limits]
(testing/OT-0238c-READABILITY-2026-10-06.md).

### OT-0238c Validate physical-button confirmation repair

The computer-tested repair replaces device-comparison clicks with six scoped
physical confirmations and one final restoration chat reply. Independent source
review, 483 Python tests, 865 compiled groups, two matching firmware builds and
30 private preparation tests pass. The failed sandbox configure and two original
fixture failures remain recorded separately. Synthetic/static package admission and exact single-launcher review pass.
No new device trial, physical acceptance, publication,
website capability or V1 credit. [Owning evidence and next gate]
(testing/OT-0238c-BUTTON-CONFIRMATION-2026-10-05.md).

### OT-0238c Extend neutral popup reading time

The owner reported the latest neutral setup popup timed out before a click; no
proof, readiness, grant or device operation resulted. Staged v15 gives each
neutral prompt 300 seconds under a 720-second probe watchdog. Practice retains
its 600-second outer watchdog, shared 120-second window and CODE60 limit;
finish-anchored freshness900 and physical2100/3600 limits remain unchanged.
Focused checks pass 35 interactive-launch and 24 owner-workflow tests using
accelerated clocks; there was no long wall-clock run, native UI acceptance,
device, grant, rebuild or full matrix. The 37 private preparation checks and
independent source/package/final-launcher reviews passed. Fresh owner readiness
remains unperformed. [Readability and timing evidence](testing/OT-0238c-READABILITY-2026-10-06.md).

### OT-0238c Run first authorized enrollment trial with neutral timing correction

Both Heltec V4.2 ESP32-S3 nodes passed candidate write/readback/boot and all six physical confirmations. Enrollment failed at COMMIT B under the shared 120-second deadline after at least 102.6397 seconds of sequential checkpoints; COMMIT B delivery/apply state remains unknown. Independent closeout verified both six-span restorations and boots, closed handles/bridge, released leases/custody, absent active markers and the consumed durable owner reply. No RF or phone validation, V1 credit, Git publication or website capability change. [Physical result and limits](../tests/hardware/OT-0238c-FIRST-2026-10-06.md); [neutral timing context](testing/OT-0238c-READABILITY-2026-10-06.md). Next: computer-only timing review, preserving the exclusion on extended invitations.
### OT-0238c Isolate COMMIT B deadline boundaries by computer-only probes

Twelve actual-controller/USB-client focused cases distinguish five possible COMMIT B expiry boundaries; a separate actual-target supplement checks 119/121-second expiry and synthetic COMMIT/READY behavior. The recorded 102.6397-second checkpoints leave at most 17.3603 seconds under the unchanged shared window, before separately charged scope tails. Historical delivery remains unknown; no integrated schedule replay, production fix, physical timing fit, V1 credit or deadline change is established. [Timing isolation evidence](testing/OT-0238c-TIMING-ISOLATION-2026-10-06.md). Next: source-bound COMMIT decision-point telemetry using existing private query counters.
## 2026-10-05

### OT-0238c Prepare fixed visible launch and neutral owner check

Computer-only work adds a fixed owner-terminal entry point, visible-readiness
admission and a neutral popup/practice flow. The final affected matrix passes
456 tests in 14 suites; postmatrix preparation checks pass 25 tests and the
narrow false-refusal guard correction passes 24 focused tests. The corrected
helper passed independent source review and its replacement binding passed two
independent reviews. The first owner run falsely refused because a stale screen-
saver activation flag remained with no screen-saver executable configured; the
owner screenshot and read-only correction receipt supersede the initial
interpretation. No Windows settings changed. The corrected neutral launcher is
prepared but not executed; owner visibility and human-only lower-bound timing
remain pending. The shared 120-second window is unchanged and full-workload
timing remains unknown. Details and current gates: [visible-launch report]
(testing/OT-0238c-VISIBLE-LAUNCH-2026-10-05.md). No devices, live grants, Git
network operation, V1 credit or website change.
### OT-0238c Close the authorized visible-launch enrollment attempt

A fresh labeled neutral check matched the word and position, recorded clicks and
clearing, and confirmed owner readability. The separate computer-only synthetic
practice completed all four checkpoint acknowledgements in 85.349 seconds; this
lower bound excludes device exchanges and does not establish full-workload timing. The physical trial verified both
candidate applications, partitions, OTA metadata and boots, then stopped at
`finish_A / target_refused` after MY ID for A/B and PEER A. B PEER and
compare-code were not reached. The generic target response does not identify
whether the physical gesture or a target-side check caused refusal. Independent
saved-artifact review verified both original six-span restorations and boots,
closed handles, released leases/custody, no active markers or pending journals,
and owner confirmation of both usual screens. The trial failed; no enrollment
acceptance or V1 credit. [Visible-launch closeout](testing/OT-0238c-VISIBLE-LAUNCH-2026-10-05.md).

### OT-0238c Stage the button-confirmation flow

The staged host flow uses one fixed owner launcher and physical top Button 1
holds for two seconds followed by release at LOCAL, PEER, and CODE checkpoints
for roles A/B. Device comparisons have no computer Continue action; a computer
acknowledgement cannot advance the target-controlled confirmation transition.
Final restoration uses one fresh chat response. Focused checks pass 526 cases
across session, target, fingerprint, USB, controller, operator, private-view,
and interactive suites. Independent source review, the final affected matrix,
matching builds, and package admission remain pending. The historical
`finish_A / target_refused` cause is unknown; no new device attempt, grant, Git
publication, or V1 credit is claimed. [Bounded flow report](testing/OT-0238c-BUTTON-CONFIRMATION-2026-10-05.md).

## 2026-10-04

### OT-0238c Reuse verified originals and clarify checkpoint actions

The owner-requested retry path reuses the closed v10 baseline through strict
closure evidence and exclusive hardlinks. One actual guarded equality sweep per
device replaces repeated backup acquisitions while fresh acquisition keeps its
existing requirements. Producer-bound once-only proof, recovery ownership,
write/readback, restoration and deadlines remain enforced. Popups now put short
numbered gesture-before-click steps above references and name Button 1.
All 389 tests in eleven affected suites pass with unchanged source pins;
independent review found no unresolved core/UI findings. Detailed package and
physical gates belong to the [owning report](testing/OT-0238c-RETAINED-RETRY-2026-10-04.md).
No new physical result, V1 credit, publication or public website capability is
established by these host checks. Whole OT-0238c remains In Progress.

### OT-0238c Run first enrollment v10 and confirm restoration

Both candidates passed boot, Ready and startup-status checks. The first local
identity checkpoint was acknowledged; A's peer checkpoint was acknowledged on
the computer before the owner could complete its Button 1 gesture. A then
refused FINISH with more than six minutes left in host execution authority.
The generic refusal does not identify a unique device-side cause. Both original
sets, full restoration sweeps, boots, releases and final owner screen confirmation
passed independent closure review. [Physical result and limits](../tests/hardware/OT-0238c-FIRST-V10-2026-10-04.md).
The owner requested retained backups with one current matching check, and short
numbered popup instructions before retry. No V1 or public website credit changed.

### OT-0238c Correct enrollment preparation workload and backup handoff

The owner approved the computer-only safety-policy correction after review of
the retained trial timeline. Candidate custody now adopts actual live-held,
repeat-checked and freshly verified originals through once-only proof and
atomic, root-bound recovery ownership. Standalone capture remains unchanged.
Static preparation/review precedes authority; 1400/1100/700-second phase reserves
include worker admission overhead, with unchanged 2100/3600-second ceilings.
The old/current worker experiment reproduces an under-budget write and shows
the corrected pre-write refusal. Source review found and corrected interrupted
transfer, explicit restoration-mode and worker-boundary hazards before packaging.
[Owning validation, package and remaining gate](testing/OT-0238c-BUDGET-FIT-2026-10-04.md).
No new devices, live grants, publication, V1 credit or website capability change.
Full OT-0238c remains In Progress.

### OT-0238c Close failed v11 checkpoint and hold device work

Both candidate startups and retained-original comparisons passed. The local
MY ID checkpoint expired without an ACK; global execution authority remained.
Both originals, boots, handles and custody release passed independent review.
The final owner-confirmation operation failed separately; no runtime visual ACK
was recorded. [Physical result and limits](../tests/hardware/OT-0238c-FIRST-V11-2026-10-04.md).
The owner requested computer-only diagnosis/preparation and Claude review before
any more device access. No V1 credit or public website capability changed.

### OT-0238c Prepare desktop and final-checkpoint correction for Claude

Computer-only native tests reproduced a visible-style window on a non-input
desktop. The same old backend and the corrected backend both opened on the
input desktop under a fixed synthetic launcher. The correction refuses new
real capture/execute before acquisition when the local-console/input-desktop
gate fails, and rechecks desktop, visible and minimized state while polling.
A separate one-shot final UI preserves failed enrollment state, clear proof,
idle resources, original restoration deadline, fresh token and explicit ACK.
Owned operator diagnostics are narrowly typed and allowlisted. [Owning evidence
and remaining gates](testing/OT-0238c-POPUP-READINESS-2026-10-04.md).
Claude review remains required before device access. Historical v11 visibility
cause remains unproven; no V1 credit or public website capability changed.

## 2026-10-03

### OT-0238c Carry verified startup into enrollment with fresh leases

Per-role boot probes now run immediately after initial/warm boot and close before
the next device operation. First/retained/recovery enrollment uses fresh queries
and separate monotonically ordered leases; no probe readiness or deadline is
reused. Exact first failure, bounded per-role/generation summaries and final owner
confirmation survive a failure before enrollment starts. The final 10-suite /
344-test matrix, independent review, additive v9 isolated entrypoints and full
nonconsuming synthetic package admission pass. Existing firmware inputs/artifacts
match and are reused without rebuilding. [Owning evidence](testing/OT-0238c-ENROLLMENT-STARTUP-2026-10-03.md).

One first-enrollment plan and inert session are prepared with verified private
image paths. No live grants, devices, Git publication or V1/public credit.
Full OT-0238c stays In Progress; next is fresh owner readiness and exact one-trial
authorization. Historical physical causation remains unproven.

### OT-0238c Prepare cumulative GitHub delivery; postpone device trial

The owner deferred the prepared first-enrollment test before route enumeration,
grant issuance or device access and requested immediate GitHub publication.
The current delivery includes the reviewed enrollment/entropy changes, Android
service-attachment/start/layout/support fixes, settings/recovery tools and their
sanitized evidence. Partial OT-0266b requirements remain explicitly In Progress.
Private captures, identities, grants and build artifacts are excluded.

All 52 changed source/test/configuration files matched saved validation pins.
The three synthetic transport-test address literals are now constructed with
identical values; all 85 transport tests and the unchanged publication-safety
scanner pass. Existing source-bound 344 enrollment tests, 1,435 Android/protocol
results and firmware build evidence remain distinct from physical acceptance.
Byte-preserving attributes protect reviewed source/evidence during publication.
Required GitHub documentation/host checks and independent review gate the merge.
No hardware result, V1 credit or public website capability change is claimed.

### OT-0238c Record v9 setup failure and verified pair restoration

One fresh first/group-1 USB trial passed A READY/BOOTSTATUS zero and both candidate
span write/readbacks. B stopped during its unlogged guarded boot transition with
install_B / rom_operation_failed, before enrollment or comparison/button steps.
Both original sets, full six-span sweeps, original boots and handle/custody/lease
release pass independent review. The final usual-screen checkpoint has no owner
ACK; its separate owner_confirmation / deadline_expired and launcher exit1 are
preserved. Deadline expiry is plausible but unproven as the primary cause.
[Actual physical evidence and limits](../tests/hardware/OT-0238c-FIRST-V9-2026-10-03.md).

### OT-0238c Preserve typed ROM first failures without changing authority

After actual controller closure and independent source/input preservation review,
the adapter retains a bounded immutable first failure and the candidate receipt
accepts only its exact sanitized schema. Timeout, runner exception, worker rejection,
invalid response and host guard remain distinguishable while existing rejection
categories, authority clocks, deadlines and recovery behavior are unchanged.
The final ten-suite / 352-test matrix passes; documentation/publication checks
and independent review precede the authorized GitHub delivery. No firmware rebuild,
device retry, runtime repack, V1 credit or public website change.
[Host evidence and successor-runtime gate](testing/OT-0238c-ROM-FAILURE-DIAGNOSTICS-2026-10-03.md).

## 2026-10-02

### OT-0238c Close restoration-only recovery after the held first-case setup

One fresh authorized candidate recovery restored B's six original spans,
verified guarded original boot and handle closure, and recorded the owner's
usual-screen acknowledgement. A was already restored and received no device
operation. Outer original-capture release used the same absolute 30-minute
ceiling; durable receipts and independent audit confirm both custody ledgers
settled, ACTIVE markers absent, no pending journal and lease release.
[Recovery evidence and preserved failure history](../tests/hardware/OT-0238c-FIRST-V3-2026-10-01.md).

The October 1 installation failure and unknown underlying cause remain recorded.
Enrollment and every later lifecycle case remain untested in this attempt.
OT-0238c stays In Progress; the next bounded work is host-only worker overhead
and failure-category correction. No trial replay, V1 credit, Git publication,
remote verification or public website capability change.


### OT-0238c Reduce guarded-read worker overhead and preserve fixed failures

Opt-in same-handle reads retain full fresh admission before/after, uncached
flash/security checks, exact bytes, closure, both acquisition passes, freshness,
mutation/reset guards and unchanged ceilings. Unknown SDK errors stay unknown;
actual clock and owned fixed categories survive without diagnostic resampling.
Independent review caught and corrected the SDK flash-ID cache before validation.
Actual-worker/simulated-SDK launch counts improve 74 to 26 for acquisition and
36 to 12 for freshness; physical speed and prior rejection cause remain unknown.
The final 76-suite affected matrix passes once, using the byte-verified accepted
dependency closure offline. Additive fourteen-policy/3,574-file v4 assembly and
both real isolated inert entrypoints pass. Frozen v3/history remain intact.
[Owning host evidence](testing/OT-0238c-HOST-EFFICIENCY-2026-10-02.md).

OT-0238c remains In Progress. Next: review v4-bound first-case inputs before
fresh separately authorized device execution. No device operation, firmware
build/change, V1 credit, publication or public website capability change.

### OT-0238c Prepare current-bound v4 first enrollment and recovery plan

Reused the fourteen-policy/3,574-file v4 controller after maintained full assembly
verification, reviewed source pins and existing 76-suite/isolated-entrypoint
evidence. All 375 current firmware repository dependencies, nine reproducible
artifact pairs, exact raw/padded images and static unit/profile associations
match. Fresh private local bindings and capture request reference v4; previous
trial/plan/recovery files and closed custody remain preserved.
[Owning plan](testing/OT-0238c-LIVE-TEST-PLAN-V4-2026-10-02.md).

Independent review corrected old trial/recovery timing attribution and retained
the 900-second remaining-execution handoff gate plus separate usual-screen
observation after early setup failure. New proposal allocates 35 minutes for
execution and 25 for cleanup within one 60-minute ceiling; cleanup sufficiency
is unmeasured. Previous failure cause remains unknown. No hardware, grants,
executable package, repeated matrix/build, Git publication or V1/public credit.
Next: fresh owner readiness and one exact first-case authority, then new live
original acquisition/package admission. Full OT-0238c remains In Progress.

### OT-0238c V4 first trial times out; originals restored

One freshly authorized first/group-1 USB attempt passed current live original
capture, independent handoff admission and both sequential candidate write/boot
guards. The common 35-minute execution ceiling expired before a retained first
enrollment checkpoint; authenticated statuses were 0/8. Both six-span originals,
original boots, closed handles and fresh owner usual-screen acknowledgements
are verified. Candidate and capture receipts close both ledgers and leases within
the common 60-minute ceiling. [Owning physical evidence](../tests/hardware/OT-0238c-FIRST-V4-2026-10-02.md).

The owner observed both startup logos. That observation and guarded boot do not
establish application health or a specific failure. Read-only source review finds
post-return clock checks can replace an earlier controller result with the saved
`candidate_case / deadline_expired`; the earliest physical cause remains unknown.
Next: host-only returned-first-failure preservation and bounded startup-stage
diagnostics before another separately authorized trial. No product change,
repeated build/matrix, RF/phone operation, Git publication, V1 credit or public
website capability change. OT-0238c remains In Progress.

### OT-0238c Preserve returned failures and record fixed startup boundaries

Both result collectors now validate and retain the returned first failure before
unchanged post-return checks. Nine privacy-safe pre-operation phases reach the
actual durable runner; successful append owns its sequence even if the post-write
clock expires. Before/after regressions distinguish old masking and sequence reuse;
actual simulated HELLO timeout retains its original transport failure through both
receipts with full original restoration and release. Independent review has no
unresolved findings. All 10 affected Python suites / 231 tests pass once; unchanged
native/security and 375 firmware dependencies reuse existing verified evidence.
Additive fourteen-policy/3,574-file v5 and both actual isolated inert entrypoints
pass; frozen v4/history remain preserved. [Owning host evidence](testing/OT-0238c-STARTUP-DIAGNOSTICS-2026-10-02.md).

The previous physical cause remains unknown. Next: review a bounded discriminating
startup plan before fresh separately authorized device work. No new wire command,
deadline change, firmware build, device/grant operation, Git publication or V1/public
credit. Full OT-0238c remains In Progress; local implementation ready for review.

### OT-0238c Prepare one-device startup-only diagnosis

Added distinct startup_A to the maintained controller/custody/runner: only A gets
candidate writes/passive HELLO and BOOTSTATUS, while pair originals remain under
the existing recovery lease. B native closure is verified without boot before
the probe; original sweep/boot occurs at restoration without B writes. Exact
case/result/actions and ordered bounded diagnostic records prevent enrollment
credit or broad first-case authority. Fixed refusal remains primary through
secondary query/record/cleanup failures. New command caps do not extend original
authority. Meaningful frozen-v5 controls, independent review, one final affected
10-suite/260-test matrix, additive v6 and both actual isolated inert entrypoints
pass. Firmware inputs/native evidence reuse is verified; no device operation,
operational grant, Git publication or V1/public credit. [Owning evidence and next
one-case plan](testing/OT-0238c-STARTUP-PROBE-2026-10-02.md). Physical cause and
full enrollment/lifecycle acceptance remain open; next gate is fresh exact-device
permission/readiness.

### OT-0238c Startup-only attempt times out; originals returned within the same ceiling

One authorized startup_A/group-1 attempt saved both current originals, admitted
the exact live handoff and installed/booted the unchanged candidate only A.
Eight fixed markers end at HELLO; `hello_A / deadline_expired` remains primary,
with no accepted HELLO/BOOTSTATUS, enrollment checkpoint or authenticated status.
A restored during the initial run; B stopped before its final original sweep.
Maintained restoration-only recovery skipped settled A, verified/booted unchanged
B without writes and collected the real owner usual-screen ACK. Outer release
settled both custody ledgers and leases inside the original UTC/monotonic cleanup
ceiling. Historical held/cleanup failures remain preserved. Independent file-only
audit verifies 24 original copies, 14 policy pins and all baseline dirty/held facts.
Three exact frozen enumeration-only samples take 9.4-12.35 ms; they do not explain
a full five-second expiry or reconstruct the failed query. The physical cause and
B's unretained secondary category remain unknown. Next: host-only low-overhead
budget/I/O timing and separate cleanup failure, preserving existing guards/caps.
[Owning physical evidence](../tests/hardware/OT-0238c-STARTUP-A-2026-10-02.md).
No further trial, V1/public credit, Git publication or deployment. Full OT-0238c
remains In Progress.

### OT-0238c Retain query timing and first separate cleanup failure

Host-only fixed in-memory observations now distinguish pre-write expiry,
guard/I/O cost, parsed rejection and accepted return, including clipped startup
budget and pre-Endpoint progress work. One terminal summary follows passive
closure under unchanged execution authority. Primary and first cleanup failures
remain separate through journal/runner/recovery; actual restoration exception
method/domain/boundary is retained without later-clock guessing.

Independent review/15 edge checks, all 10 affected suites/291 tests and additive
v7 isolated inert entrypoints pass. Review corrections and rejected preliminary
input-change matrix remain recorded. All 375 firmware pins and frozen v6/history
are preserved; no device, firmware rebuild, grant, Git or deployment operation.
[Owning evidence](testing/OT-0238c-TERMINAL-TELEMETRY-2026-10-02.md).
OT-0238c remains In Progress; physical cause/lifecycle/V1 acceptance unchanged.
Next: review one v7-bound startup-only procedure/inputs before fresh device
readiness and authorization. No public website capability change.


### OT-0238c Prepare the v7 startup diagnostic and recovery review

Prepared one startup_A/group-1 trial against the validated v7 runtime and
unchanged firmware. Fresh static private bindings carry no device authority.
The procedure maps query counters/timing to supported conclusions and keeps
primary, cleanup and restoration failures separate. It excludes old recovery
assumptions that would mistake a retained historical error for failed recovery.
[Current procedure and exact preparation evidence](testing/OT-0238c-STARTUP-V7-PLAN-2026-10-02.md).

Next: fresh readiness/permission, then exact live device/original/package
admission. No device enumeration/access, operational grant/package, V1 credit,
Git publication or public website capability change. The full task remains
In Progress; preparation reuses validated host evidence on matching inputs.

### OT-0238c Capture the v7 terminal boundary and restore both originals

One expressly authorized A-only startup test completed the full HELLO write;
33 reads returned 80 bytes, but no reply was parsed before the final post-read
deadline check. HELLO had its full five seconds; the received contents and
firmware boot stage remain unknown. Independent source review found no framing
or USB-route mismatch; a conditional driver-install failure-path defect is
recorded without attributing this attempt to it.

Both original six-span sets, original boots and closed handles are verified.
The actual pair usual-screen ACK, settled custody and released leases pass the
independent final audit. No cleanup failure, recovery or repeated trial.
[Owning result, timing and source evidence](../tests/hardware/OT-0238c-STARTUP-V7-A-2026-10-02.md).
All policy/firmware pins stayed exact; reused host evidence, no rebuild. Next:
host-only reply-framing/expiry reproduction and the conditional failure-path
review. OT-0238c remains In Progress; no V1/public credit or Git publication.

### OT-0238c Record startup internals and retain late diagnostic bytes

Added bounded candidate startup stages, internal initialization outcomes,
first-input/dispatch/reply markers and the direct ROM reset code. Corrected
the source path that read an absent USB driver after installation failure;
its relevance to the prior physical attempt remains unproven. The collector
now preserves fixed classifications from late-returned bytes while retaining
strict fresh replies, original deadlines, primary failures and restoration.

Actual target checks pass OFF 20 / ON 54 groups and 108 existing target groups.
Actual producer/collector composition and the final 10-suite / 330-test matrix
pass. Additive v8 and both actual isolated entrypoints pass independent review;
v7 is preserved. Two fresh diagnostic builds match all nine artifacts, retain
the current configuration/layout and fit the existing restoration span.
Final one-test binding/review and fresh physical admission remain separate.
[Owning result and exact evidence](testing/OT-0238c-STARTUP-OBSERVABILITY-2026-10-02.md).
No device action, V1 credit, Git publication or public website capability change.
Full OT-0238c remains In Progress.

### OT-0238c Pass diagnostic startup and return both originals

One authorized A-only v8 trial passed fresh READY and BOOTSTATUS zero in about
121/119 ms. Fixed records show loop return, first command byte, line dispatch
and reply attempt. The earlier failure's cause remains unproven; several coupled
diagnostic/observation changes differ. Both originals, boots, real usual-screen
ACK and final custody/lease closure pass with no cleanup failure or recovery.
Controller exit 0 at October 3 02:04:15 UTC. A path-only image-package correction
before authority consumption kept exact bytes/request/grant/deadlines. The first
audit's nominal-versus-effective deadline comparison is preserved and corrected
against the actual original controller receipt. No runtime receipt changed.
[Owning physical evidence](../tests/hardware/OT-0238c-STARTUP-V8-A-2026-10-02.md).
Next: actual isolated enrollment-case preparation using the passed startup
combination; no repeat startup-only test proposed. OT-0238c remains In Progress.
No V1 credit, Git publication, public website capability change or deployment.

## 2026-10-01

### OT-0302 Complete protected public-profile settings host support

Added atomic public name/visibility settings with fresh protected authority,
exact durable readback and uncertain-write reconciliation; reset verifies the
new namespace is erased. Existing private name and twelve-region behavior remain.
The affected 15 native/6 Python jobs, six fresh firmware builds and nine raw
artifact pairs per profile pass. [Evidence and limits](testing/OT-0302-PUBLIC-PROFILE-SETTINGS-2026-10-01.md).
Host validated; owner review pending. No physical, discovery, RF or V1 credit.

### OT-0301 Complete ordered resumable setup-to-Messages host flow

Completed current-session setup and one-shot Messages handoff with live-state
revalidation, interrupted-step recovery and explicit navigation/rotation state.
Final combined Android results: 1,303 passing tests, all three lint variants,
four APK builds and unsigned-release audit. Independent review has no blockers.
[Evidence and artifact pins](testing/OT-0301-SETUP-COMPLETION-2026-10-01.md).
Host validated; owner review pending. Debug/V1Test are locally debug-signed;
Release is unsigned. No installation, physical UI acceptance or V1 credit.

### OT-0302 Owner acceptance of protected settings host support

The owner accepted revision 2 on the [OT-0302 task](https://limitedunderground.com/lab/tasks/2dd60842-d2ad-4186-a831-b5d00dbceaca).
Saved checklist version 472 (`.private/next-approved-20261001-after-pr44/state-v472.json`)
records Completed. The [validated host evidence](testing/OT-0302-PUBLIC-PROFILE-SETTINGS-2026-10-01.md)
is published through merged PR #44; physical UI/device and release acceptance remain
separate. No hardware execution or V1 credit is added by owner acceptance.

### OT-0301 Owner acceptance of resumable onboarding host flow

The owner accepted revision 1 on the [OT-0301 task](https://limitedunderground.com/lab/tasks/35733e49-c1cf-4bfc-8bbd-61705398cbff).
The same checklist version 472 records Completed; [validated host evidence](testing/OT-0301-SETUP-COMPLETION-2026-10-01.md)
is published through merged PR #44. Physical first-use, display/rotation and
production-launch acceptance remain separately open. No installation or V1 credit.

### OT-0303 Record reset-recovery dependency correction

The [accepted host reset composition](testing/OT-0168b-RESET-COMPOSITION-2026-09-30.md)
supports the unchanged computer-only recovery scope; physical reset acceptance stays
separate. The dependency-only metadata edit was refused by the maintained checklist
client, and readback confirmed the original task unchanged at version 472/revision 1.
Normal block and attention updates then succeeded; saved `OT-0303-final-order-check.json`
records version 474, Approved revision 1, Blocked and waiting. No implementation started.

Owner step: open [OT-0303](https://limitedunderground.com/lab/tasks/98893ef6-147e-440d-9079-93921404be76),
choose **Edit scope**, replace dependency **OT-0168a** with **OT-0168b**, keep
**OT-0302**, save and approve the new revision. Purpose, safety rules and acceptance
remain unchanged. No hardware or V1 credit is implied by this task-order correction.

### OT-0303 Complete computer-only reset-aware recovery

The owner approved dependency-corrected revision 2; fresh version 476 verified
accepted OT-0302/OT-0168b before start. Added outcome-aware manual pairing guidance
and live completion-instance fencing for explicit fresh setup. Existing protected
returning-owner and reset receipt/persistence contracts remain unchanged.
Focused 101 tests pass after one missing test-import correction; the final affected
Android matrix reports 1,318 passing recorded executions, three lint variants, four APKs
and unsigned-release audit. A three-byte line-ending correction then passed a
second cached matrix with identical APK pins and independent byte proof.
Independent frozen review has no findings.
[Evidence, pins and model limits](testing/OT-0303-RESET-RECOVERY-2026-10-01.md).
Host validated; owner review pending. No physical test, install, Git publication,
firmware change, public website capability change or V1 credit.

### OT-0303 Owner acceptance of reset-recovery host scope

The owner accepted revision 2 on the [OT-0303 task](https://limitedunderground.com/lab/tasks/98893ef6-147e-440d-9079-93921404be76).
Fresh maintained check version 480 (`.private/after-ot0303-acceptance-20261001/OT-0303-check.json`)
records Approved and Completed. The [validated host evidence](testing/OT-0303-RESET-RECOVERY-2026-10-01.md)
remains local/uncommitted; Git publication requires a separate scoped PR operation.
Physical Android/reset/pairing and release acceptance remain open. No hardware,
installation, public website capability change or V1 credit is added.

### OT-0304 Reproduce replacement-screen connection observation loss

Owner-authorized V1-Test replacement and saved-pair checks on Note20/Trail Bench
and S24/Trail Bench 2 preserved drafts through rotation and enlarged text/reopening,
but both replacement screens showed disconnected while their started foreground
services remained present. Explicit existing-service reattachment recovered both.
Both clock displays are owner-confirmed; original phone display settings restored
and exact unsaved test drafts removed. [Physical checkpoint and limits](testing/OT-0304-ACTIVITY-RECREATION-2026-10-01.md).
OT-0304a is proposed for host-only observation recovery; full first-use remains
open. No firmware/reset/re-pairing, RF, V1 credit, website or Git publication.

### OT-0304a Restore existing connection observation after Activity recreation

Approved revision 1 host correction is implementation-complete, pending owner
acceptance. Replacement/reopened screens attach only to the live existing binder;
permission/generation/callback fences and detach-only failure preserve ownership.
Both replacement and delayed-reopen discriminators fail before and pass after.
Final focused 51 pass; one final Android matrix reports 1,317 executions
and 58 reused results, three lint reports and four audited APKs.
Independent source review passes. [Evidence and boundaries](testing/OT-0304a-EXISTING-SERVICE-OBSERVATION-2026-10-01.md).
Actual phone confirmation, OT-0304 first-use and publication remain separate;
no hardware operation, firmware change, V1 credit or public capability change.


### OT-0304a Owner accepts screen-observation host correction

The owner accepted revision 1 on the [OT-0304a task](https://limitedunderground.com/lab/tasks/7d1bf0b5-40b5-40c3-93af-c0c19d11a28a).
Fresh maintained checklist version 492 records Approved and Completed; the
acceptance receipt is retained in `.private/ot0304a-activity-observation-20261001/owner-acceptance-check.json`.
[Validated host evidence](testing/OT-0304a-EXISTING-SERVICE-OBSERVATION-2026-10-01.md)
is owner-accepted. Actual phone rotation/reopening and OT-0304 full first-use
remain separate physical gates. This acceptance reconciliation performs no
device operation, firmware change, Git publication, V1-credit or public
website capability change.


### OT-0304 Observe Note20 startup failure and restore previous app

One owner-authorized Note20/Trail Bench-only app update independently verified
the exact OT-0304a candidate, but the explicit Start button left the app at
Start required; no foreground/start-requested owner or current connection trace
appeared. Rotation/reopening/larger-font steps were not reached. Source review
found a pending passive-binding suppression path and missing accepted-lease/no-
callback host case; unique physical attribution remains uninstrumented.
The prior APK was restored and independently read back; its same saved-device
route reached fresh protected Ready. Display/stay-awake values stayed unchanged;
no draft, Heltec/S24/Bench2 action or radio transmission. [Evidence](testing/OT-0304-NOTE20-STARTUP-2026-10-01.md).
OT-0304b is registered as a proposed bounded host correction. OT-0304 remains
blocked and OT-0304a retains its accepted host scope; no V1/public capability
credit, new product build or Git publication.


### OT-0304b Allow explicit Start through a pending attachment

Approved host-only revision 1 reproduces the ignored Start with the actual
Activity/runtime/service-owner composition. Pending local attachment now retires
before explicit startup, with ownership, cleanup reentrancy, current permissions
and callback fences retained. Before discriminator fails; 62 focused checks and
one independently reviewed frozen Android matrix pass.
[Source-bound evidence and remaining gates](testing/OT-0304b-PENDING-START-2026-10-01.md).
Host complete; owner review pending. No devices, installation, Git/publication,
V1 credit or public website capability change. OT-0304 physical gates remain open.

### OT-0304b Owner accepts pending-Start host correction

The owner accepted revision 1 on the [OT-0304b task](https://limitedunderground.com/lab/tasks/48dc646c-3f2d-4989-b82c-0a702d435723).
Fresh maintained checklist version 501 records Approved and Completed.
[Validated host evidence](testing/OT-0304b-PENDING-START-2026-10-01.md) is
owner-accepted. The acceptance receipt and documentation reconciliation are
retained separately under `.private/ot0304b-acceptance-20261001/`; original
closed host evidence and prior physical results are preserved.
Actual Android startup/rotation and full OT-0304 first-use/profile/custody/
warm-board/production acceptance remain separate. This documentation
reconciliation performs no device operation, firmware change, Git publication,
V1-credit or public website capability change.


### OT-0304 Confirm Note20 startup and Activity recreation on the corrected app

One separately authorized app-only checkpoint independently verifies the exact
OT-0304b candidate on Note20/Trail Bench. One explicit Start reaches fresh
protected Ready; the tested setup destination, exact unsaved draft and connected
presentation survive rotation, ordinary Home/reopening and larger text.
Clock acknowledgement is independently confirmed on the Heltec by the owner.
Candidate remains installed; only the exact test draft was cleared and original
display/stay-awake values are independently verified restored. First immediate
display-restoration mismatch and one successful idempotent continuation are
retained with cause unknown. [Physical evidence and limits](testing/OT-0304b-NOTE20-CONFIRMATION-2026-10-01.md).
No Heltec/other-pair operation, app-data clear, pairing change or radio-send action.
Host evidence reused; no new Android build/test. Full first-use/profile/custody,
warm-board and production acceptance remain open, with OT-0304 still blocked.
No uninterrupted BLE or unique prior physical-cause claim, V1 credit, website
capability change, Git publication or deployment.



### OT-0304 Standard firmware and recovery preparation

Prepared the [standard firmware/setup recovery boundary](testing/OT-0304-FIRMWARE-RECOVERY-PREPARATION-2026-10-01.md) without another device attempt. The accepted profile5 standard image already supports device-backed public settings; 390 actual firmware repository dependencies,18 retained A/B artifacts,181 Android inputs,12 tool pins and the tested APK match. Reused prior builds/tests; no product correction, hardware or publication. Reviewed staged existing-pair settings/warm restart before fresh reset: old five-span custody omits ot_state, and an APK is not phone-private/OS-bond rollback. Exact resident image/layout/originals and a fresh-state retention decision remain gates. No V1/public capability change; prior evidence and unrelated owner work preserved.

### OT-0304 Read current Trail Bench layout; stop on incomplete application read

One owner-authorized original-only check verified exact board identity and matching partition/erased OTA metadata. Application read and guarded restart failed; a fresh-route restart-only cleanup also failed. No firmware/settings writes or phone/other-pair operation occurred. Owner reported "screen is back on" after the requested manual RESET/RST; a separate manual closeout released custody without changing failed USB receipts. Both failures are preserved; current firmware/profile remains unknown and no regression cause is inferred. Independent reviews and 14 reader/four cleanup fake tests pass. [Evidence and continuation](testing/OT-0304-READONLY-FIRMWARE-CHECK-2026-10-01.md). No V1/public capability credit or publication.

### OT-0304 Preserve the USB reader's first failing boundary

Corrected loss of command/check failure detail in the maintained ROM transport,
without changing device commands, guards or acceptance. The actual pinned vendor
CLI can replace a primary exception during teardown; a narrow observer now saves
its fixed category/stage first and restores every alias. Strict parent validation
and bounded copied history keep private data out and preserve failure through
cleanup. Five affected host suites pass 124/124, actual-vendor inert cases 16/16,
and the isolated device-free runtime probe passes. Independent review corrected
standalone probe initialization and impossible metadata attribution. Intermediate
fixture assumptions/errors are retained. [Owning result and continuation](testing/OT-0304-READER-DIAGNOSIS-2026-10-01.md).
The previous physical cause/current firmware remain unknown. No device access,
firmware/app build, V1/public capability credit or publication. OT-0304 remains
incomplete; any further original-only measurement requires a fresh pinned runner
and a new bounded grant, without replaying closed receipts.

### OT-0304 Prepare durable first-failure capture for one fresh original-only check

Prepared a fresh private reader that pins itself and exactly six maintained tools,
guards the accepted table/erased OTA before reading the fixed factory prefix twice,
and saves primary and cleanup outcomes separately. Interruption or evidence failure
cannot skip attempted-claim restart or authorize closing incomplete custody.
Independent review corrected transient journal/capture failure closure. Inert tests
and the real isolated capsule's device-free check pass; prior maintained diagnostics
validation is reused unchanged. [Reviewed flow, evidence and limits](testing/OT-0304-READONLY-READER-PREPARATION-2026-10-01.md).
Old device receipts/owner work are preserved. No device, phone, product rebuild,
Git publication or website operation occurred. Full OT-0304 remains incomplete;
fresh readiness/grant and external frozen-hash comparison precede one device check.
No V1 credit or public capability change.
### OT-0304 Confirm repeatable original reads and automatic restart on Trail Bench

One fresh owner-authorized original-only check passes matching table/erased OTA,
two exact 733184-byte factory-prefix reads and guarded original restart. All reads
match retained originals; no writes, phone or other-pair operations. Primary and
cleanup results are separately durable, independently audited, with empty failure
histories and closed custody. Owner confirms the usual Trail screen. The measured
factory image is the older ot178-phone-v1 retained image; executing slot/profile,
complete current saved-state custody and earlier USB refusal cause remain unknown.
[Physical evidence and continuation](testing/OT-0304-ORIGINAL-READER-PHYSICAL-2026-10-01.md).
Prior reader validation is reused; no product rebuild or publication. Grant is
consumed. Finish the current original/settings custody plan before a separately
approved standard firmware/settings trial. Full first-use remains incomplete;
no V1 credit or public website capability change.
### OT-0304 Prepare complete original and saved-state custody reader

Added an original-only read capability for two fixed 512 KiB ot_state chunks;
both parent and worker enforce exact spans and legacy write authority is unchanged.
The fresh private runner captures/rereads all seven required regions, preserves
current opaque NVS/state, pins one-use custody and saves primary/cleanup separately.
Partial reads, interruption, evidence/release failures and the 900-second
start-next-operation acquisition bound are tested; cleanup retains its own reserve.
Final affected five-suite matrix passes 137 methods, runner inert suite 34;
actual isolated device-free check and independent source/flow review pass.
[Owning preparation and limits](testing/OT-0304-COMPLETE-CUSTODY-PREPARATION-2026-10-01.md).
Documentation checker, 18 regressions and diff check pass. Earlier physical
receipts/grants and unrelated owner files remain unchanged. No device access,
grant, product rebuild, Git network/publication, V1 credit or website change.
Next finish the host-only standard candidate/restoration adapter so custody,
trial and restoration can share one separately authorized physical session.
Full first-use/production acceptance and prior physical cause remain unresolved.

### OT-0304 Combine complete custody, standard settings observation and restoration

Added a typed seven-region transport and bounded one-device standard trial
engine; legacy five-span authority stays unchanged. Fresh doubled reads can
reuse hash-equal retained originals; current NVS/state have private custody.
The engine grants restoration only for bound original bytes, closes phone GATT
and reconnect activity before ROM, and checks all seven regions once before
the durable original-boot intent. Uncertain original boot requires reconciliation
instead of replaying stale settings. Grant/replay, interruption, disk/ACK failure,
readback and recovery fences pass focused and final affected host validation;
the frozen device-free check and independent source/flow review pass.
[Evidence, commands and limits](testing/OT-0304-COMBINED-SETTINGS-TRIAL-PREPARATION-2026-10-01.md).
The exact standard image and tested APK are reused; no product rebuild or
device/phone/port operation, grant, Git network/publication or website deployment.
Full first-use/settings/warm-board/production acceptance and actual profile/caps
remain open; no V1/public capability credit. One combined physical session is
the next gate after exact authorization and current readiness.

### OT-0304 Run the combined standard settings trial on Trail Bench/Note20

One authorized physical session verified doubled seven-region original custody,
application-only candidate write/readback/restart, fresh protected Ready and
current valid name/region READs through the preserved pairing. The public phase
was incomplete when computer-side observation time expired; post-tap absent UI
is supplemental, not a complete receipt. Explicit phone disconnect/Idle and
exact original restoration with final seven-region equality, restart and custody
closure passed. No extra trial, settings write, app clear, other-pair operation,
V1/public credit or publication. Product source remains unchanged. Earlier host
helper failures are preserved. [Owning physical result and continuation](testing/OT-0304-STANDARD-SETTINGS-PHYSICAL-2026-10-01.md).

### OT-0304 Compact the landscape status strip

Owner-requested correction uses a 28dp minimum/2dp vertical padding in landscape
with one-line status text, unchanged fonts/icons and natural enlarged-text growth.
The test-only log action shares the existing Device heading row; portrait remains
unchanged. Three source files only; independent review and the final offline
three-variant build/test/lint gate pass (432/431/487 tests, zero lint issues).
New outputs preserve the previous APK. Separate Note20 layout observation is
recorded in the linked evidence; full first-use remains incomplete. No firmware,
Git network/publication, V1 credit or public website change.
[Evidence and exact candidate](testing/OT-0304-LANDSCAPE-STATUS-STRIP-2026-10-01.md).

### OT-0304 Automate current phone settings observation

Prepared an inert, scoped Note20 helper for saved-pair startup, ordered current
name/region/public READs, immediate durable owner ACK verification and explicit
disconnect. Clean chooser and separately granted retained-Idle process reopen
require fresh trace sessions; stale values, background/reconnect, uncertain
dispatch, persistence failure and expiry cannot advance acceptance. Original
600/300-second budgets and seven-region restoration ownership remain unchanged.
The new helper's 46 checks, five saved-capture checks and four exact immutable-
owner composition checks pass. Retained custody/observer/operator suites pass
42/20/15 tests respectively.
Independent review, documentation checker/18 regressions, runner syntax and
diff check pass. Initial format/clean-entry discriminator failures and a
missing-isolation invocation remain preserved.
[Owning result and exact boundaries](testing/OT-0304-AUTOMATED-PHONE-OBSERVATION-2026-10-01.md).
No device, grant, product rebuild, Git network/publication or website deployment.
Full OT-0304 remains incomplete; next is a separately authorized Trail Bench/
Note20 session with new exact input pins. No V1/public capability credit.

### OT-0237b Validate candidate startup and unavailable-entropy refusal

Approved revision 2 host work passes twenty fresh-process actual-entrypoint cases
and one complete 74-suite current-source security matrix. Existing secret-creation
refusals need no product correction; seed-fill failure may retain only nonsecret
intent, and public READY/export after qualification loss is explicitly bounded.
The old build reuse gate refused two accepted settings inputs newer than its
pins. One fresh candidate compile and actual-dependency audit pass; the initial
sandbox dispatcher/configure failure is preserved as an environment failure.
[Owning evidence and exact artifact](testing/OT-0237b-ENTROPY-STARTUP-HOST-2026-10-01.md).
Physical RNG quality, restart and power interruption remain open. No device,
production crypto selection, Git publication, V1 credit or public capability change.

### OT-0320a Bind support report region to current protected readback

Approved host child adds one pure current-state projector and a support-snapshot
binding. Actual codec/runtime/current-callback and session-owner tests remove
stale region proof through pending/uncertain work, disconnect/reconnect, stop,
close and reset. All other catalog choices remain unavailable; firmware/model
and existing sharing/retention boundaries are unchanged. Ninety-five focused
cases and one affected Android matrix pass (1,377 fresh app tests plus 58 cached
protocol results); three lint variants and exact unsigned package audit pass.
Four APKs were assembled, no instrumentation executed on a phone. Independent
review, source freeze and prior dirty/EOL preservation checks pass; initial cache
access and test-only enum/owner-fixture failures are retained.
[Owning result and remaining gates](testing/OT-0320a-VERIFIED-SUPPORT-REGION-2026-10-01.md).
Implementation complete; owner review pending. No device, production release,
Git publication, V1 credit or public website capability change.

### OT-0320a Record owner acceptance of verified support-region host work

The owner accepted revision 1 of the [validated support-region host child](testing/OT-0320a-VERIFIED-SUPPORT-REGION-2026-10-01.md).
Live checklist version 556 records Completed. Full OT-0320 phone export,
production usability and release gates remain open. No new execution,
hardware, publication or weighted V1 progress change accompanies acceptance.

### OT-0238c Refresh first-case inputs and identify the original-acquisition boundary

Reused the independently audited current-source A image and made one fresh B
build; nine raw pairs, actual dependencies and 23 source-bound resource reports
match. Preserved the first comparison refusal caused by CMake output paths;
independent exact-byte review passes. The unchanged capsule also passes
assembly-only isolated admission, without a package or device access.
The next physical case is not ready: existing read-only custody omits OTA0
prefix, while the candidate backend requires already-known original hashes.
A reviewed two-role acquisition/freshness handoff is required before consuming
candidate authority. No device attempt, grant, product source change, Git
publication, V1 credit or public website capability change.
[Owning first-case audit and precise next correction](testing/OT-0238c-FIRST-CASE-PREPARATION-2026-10-01.md).

### OT-0238c Complete six-span original acquisition and live custody handoff

Three parallel implementation lanes completed the read-only ROM seam,
actual acquisition/release coordinator and isolated capture-to-candidate
runner. Fresh double-captured originals remain ROM-held; a fresh complete
sweep precedes candidate grant consumption. Custody transfers per role,
with independent cleanup, durable first-failure receipts and no ambiguous
reset replay. Interrupted settled marker closure has a record-only recovery;
pending/torn journals remain an explicit reconciliation boundary.

The final 76-suite affected matrix, independent frozen-source review and
both actual isolated assembly-only entrypoints pass. New additive runtime
v3 pins fourteen policy files and 3,574 inventory files; old v2 is preserved
as historical host evidence. All 375 current firmware repository inputs
still match the prior validated A/B build pair; no rebuild was required.
[Owning flow, exact artifacts, commands and limitations](testing/OT-0238c-ORIGINAL-CAPTURE-2026-10-01.md).

OT-0238c remains In Progress. No actual device/profile/original acquisition,
grant, hardware or Git publication occurred. V1/public credit and concurrent
HomeAssistant focus remain unchanged. The next gate is separately authorized
current-profile capture and one exact physical first-case handoff.

### OT-0238c exact-unit profiles and first device-test plan

Parallel source reviews establish independent accepted static evidence for
both numbered Heltec V4.2 units and reconcile their private identity registry
with the accepted GNSS snapshot. Materialized private A/B identities, one
opaque binding key, profiles and the maintained acquisition request; no grant
or execution package. Fresh actual-board guards remain mandatory.

Current v3/image files and normalized write spans match their frozen pins.
One inert assembly/runtime verification sample measured file-check cost;
physical timing and human feasibility remain unknown. Reused the unchanged
76-suite evidence; no rebuild or repeat full matrix.
[Plain-language owner instructions and exact plan](testing/OT-0238c-LIVE-TEST-PLAN-V3-2026-10-01.md).

One root preparation literal mismatch failed before creating input outputs,
then was corrected against the maintained registry writer and preserved in
private evidence. No device/product failure is inferred. OT-0238c remains
In Progress; no hardware, grant, Git publication or V1/public credit.
Next: fresh readiness and authorization for one exact acquisition/first case.

### OT-0238c First physical setup stops; original recovery remains held

One expressly authorized USB acquisition/first-case attempt saved and audited
both six-span originals and passed live handoff freshness. Sequential candidate
writes/readbacks passed, but B boot verification stopped with a generic
`install_B / custody_operation_failed` before enrollment or human checkpoints.
Original restoration fully settled A. The launcher then stopped at the
one-hour ceiling with B application restoration unresolved, both ACTIVE
records and a valid pending closure-only update retained; no final receipts.

All original files, baseline dirty work, frozen policy/firmware inputs and
V1/focus records are preserved. Independent file/source reviews establish
an exact restoration-only continuation under fresh authority, pending owner
approval. No extra trial, source change, repeated build/matrix, Git publication
or V1/public capability credit. Deadline proximity does not uniquely prove
the initial cause. After recovery, correct repeated worker launches and
retain fixed categories at the actual rejecting boundary.
[Owning physical evidence and immediate recovery gate](../tests/hardware/OT-0238c-FIRST-V3-2026-10-01.md).

## 2026-09-30

### OT-0238b Correct candidate sequencing and preserve the request through review

Applied the owner-authorized candidate-first task sequence, retaining explicit
production selection and final enrollment binding. Six corrected checklist
revisions are approved; OT-0238b remains In Progress. Implemented the evaluation
request-to-review handoff with actual public identity export, exact request and
local-intent checks, shared monotonic-clock domain and inherited deadline.
The opaque receipt retains its guarded port through preparation. Independent
review reproduced and corrected raw-port substitution and late identity-retirement
output leaks before the final 59-suite affected matrix passed. Documentation
checker, 18 regressions and diff checks pass. No firmware target includes the
changed headers; no device, firmware-build, publication, V1-credit or public
capability change is claimed. Full candidate lifecycle and production integration
remain required. [Result and next boundary](testing/OT-0238b-CANDIDATE-HANDOFF-2026-09-30.md).

### OT-0238b Compose first enrollment through durable activation and traffic

Added the concrete evaluation session owner connecting the selected request to
actual identity/generation allocation, local fingerprint review, dual possession,
invitation, handshake, local transcript confirmation and durable activation.
The two-node host flow delivers eight authenticated statuses with independent
clock offsets; phone disconnect after successful commit leaves membership intact.
Independent review reproduced and corrected late cancellation before the final
journal marker. Failed/interrupted writes preserve their actual durable state
and refuse old-key reuse. All 60 current-source suites pass, including 61 new
session groups. Earlier interrupted runs and test-reporting failure are preserved.
The measured 78,418 host read callbacks are not physical timing acceptance.
All 18 targets remain outside the changed include closure. No devices, Git
publication, V1 credit or public capability change. Retained lifecycle orchestration,
real adapters and exact target timing remain open; OT-0238b stays In Progress.
[Full result and next boundary](testing/OT-0238b-CANDIDATE-SESSION-2026-09-30.md).

### OT-0238b Connect retained membership to fresh session rekey

Extended the concrete session through load-existing identity, committed-state
preflight, real retained comparison, fresh possession and exact-next-epoch
activation. Added dedicated durable boot ownership and corrected rejection of
legitimately equal independent boot counters; stale/reflected proofs still fail.
Explicit shutdown ordering resolves the comparison/activation lifetime cycle.
Two successive host renewals deliver eight protected statuses each; old traffic,
invalid retained records, cancellation and interrupted commit are refused.
All 60 current-source suites pass, including 98 session groups; independent
review and a discriminating mutant cover the boot correction. No devices, V1
credit, public capability change or publication. OT-0238b remains In Progress;
reset/revocation orchestration and uncertain-state recovery remain unfinished.
[Full result and next boundary](testing/OT-0238b-CANDIDATE-REKEY-2026-09-30.md).

### OT-0238b Connect session revocation and reset containment

Added trusted local revocation and post-committed-reset-intent containment to the
concrete candidate session. Live traffic closes before independently verified
membership/evidence/binding tombstones; stale allocations and changed reset
markers refuse mutation. Results separate volatile clearance, resource release,
interruption and each durable outcome. Pre-intent write failure can preserve old
committed records and is never reported as revocation. No all-domain reset or
automatic repair is claimed. All 60 current-source suites pass, including 148
session groups; independent adversarial and lifecycle review passed. No hardware,
V1 credit, public capability change or publication. OT-0238b stays In Progress.
[Result and next executor-integration boundary](testing/OT-0238b-CANDIDATE-CONTAINMENT-2026-09-30.md).

### OT-0238b Integrate the complete candidate reset sequence

Composed the existing factory-reset executor with concrete candidate storage
deletion, fixed-capacity inventory and a reset-aware session-construction gate.
Identity is verified absent before counters are recycled; stale session owners
remain invalid after fresh setup. Marker, interruption/reconstruction, absence
and lifetime checks prevent early completion. The final 61-suite matrix,
focused reset-executor regression and independent review pass. Other user domains,
bonds and physical drivers remain simulated. No hardware, publication, V1 credit
or public capability change. OT-0238b remains In Progress; uncertain enrollment
recovery and real adapters/acceptance remain.
[Full evidence and limits](testing/OT-0238b-CANDIDATE-RESET-2026-09-30.md).

### OT-0238b Recover interrupted enrollment through a fresh connection

Independently reviewed and implemented the candidate recovery protocol and
composed eligible interrupted public commitments through fresh epoch+1
handshake, local confirmation, activation and bidirectional status delivery.
Archived proof is anchored to the current local identity; CRC journal facts
cannot establish a peer root. Unverifiable proof, torn or inconsistent records,
revocation/reset and stale exchange authority remain refusals. Final 62-suite
matrix, focused checks, independent review and documentation checks pass.
Actual device adapters and timing remain unvalidated. No devices, publication,
V1 credit or public capability change. OT-0238b remains In Progress.
[Evidence and limits](testing/OT-0238b-CANDIDATE-RECOVERY-2026-09-30.md).

### OT-0238b Connect complete sessions to actual display and button owners

Composed the actual review port, Heltec input arbiter, leased display and OLED
renderer through first enrollment, fresh rekey and supported interrupted recovery
to durable activation and eight statuses. Added exact context cleanup for display
acquisition refusal; failed release/reset preemption/reentry cannot grant traffic.
The final 63-suite matrix, independent review, both standard/confirmation
reproducible build pairs and documentation checks pass. SDK I/O and clock timing
remain simulated; cached-sample rollover refusal is explicit. No devices,
publication, V1 credit or public capability change. OT-0238b remains In Progress.
[Evidence and remaining clock/scheduling gate](testing/OT-0238b-CANDIDATE-DEVICE-SESSION-2026-09-30.md).

### OT-0238b Fix stale clock/input sampling in complete candidate flows

Reproduced the old one-millisecond cached-sample refusal, then bound a fresh
non-consuming real arbiter tick inside session sampling and before drawing.
Advancing-time first setup, rekey and both supported recovery flows each deliver
eight statuses; reset preemption preserves one-shot event delivery. All 33 focused
groups, the final 63-suite matrix, independent review, both affected reproducible
build pairs and documentation checks pass. Timing costs remain virtual; a slower
storage pressure profile safely refuses and its precise internal cause remains
unobserved. Revision-2 required host scope is reconciled and ready for owner
review; target/production/physical acceptance stays in its owning tasks.
No devices, publication, V1 credit or public capability change.
[Evidence and remaining host/target gates](testing/OT-0238b-CANDIDATE-CLOCK-2026-09-30.md).

### OT-0238c Prepare the isolated two-node lifecycle target

Verified owner acceptance of OT-0238b revision 2 and started approved OT-0238c
revision 1. Added the actual candidate session/reset/display/input caller,
conservative sparse NVS ownership and inert typed USB client. Reset preparation
stops after durable intent; existing original-state recovery remains mandatory.
All 108 focused groups, 23 client groups, the final 65-suite matrix, independent
review and two matching fresh target builds pass. Source-bound storage limits
and virtual timings do not establish physical admission. The full physical
controller must additionally preserve/provision/restore the named storage span
in original OTA0. Exact separately authorized two-node validation remains pending;
OT-0238c stays In Progress. No hardware, Git mutation, publication, V1 credit
or public website capability change.
[Detailed preparation and remaining gate](testing/OT-0238c-TARGET-PREPARATION-2026-09-30.md).

### OT-0238c Validate host orchestration and six-span custody

Added a two-node public-record relay and six-span original-state custody core.
Fresh typed checkpoints, fixed deadlines, restart/recovery and isolated
cancel/revoke/reset cases are tested through the unchanged Endpoint parser.
Independent review corrected stale samplers, failed-close retry, interrupted
table restoration, durable journal states and concurrent recovery ownership.
Both focused suites, the final 67-suite matrix and independent review pass.
Existing firmware and both eight-artifact build sets are unchanged and reused.
All device I/O/flash/observations here are injected; the concrete ROM/passive
adapter and usable comparison UI remain before separately authorized devices.
OT-0238c stays In Progress. No hardware, Git mutation, publication, V1 credit
or public website capability change.
[Detailed host result and next gate](testing/OT-0238c-HOST-CONTROLLER-2026-09-30.md).

### OT-0238c Prepare the ROM/passive USB adapter and private checkpoints

Added two inert host adapter/operator modules and two focused suites. Actual
worker/admission and prompt code passed 32 focused tests,
independent source review and the complete 69-suite matrix with synthetic
SDK/USB inputs. Frozen core, target dependencies and both prior build sets are
unchanged. Runtime assembly is an explicit remaining gate: the old capsule
cannot directly import the new worktree modules. No hardware, Git mutation,
SDK changes, publication, V1 credit or public website status change.
Approved OT-0238c revision 1 remains In Progress.
[Evidence and exact remaining gate](testing/OT-0238c-USB-ADAPTER-2026-09-30.md).

### OT-0168b Complete actual reset-domain and receipt composition

Fixed a reproduced reset inventory gap: seven optional confirmation namespaces
could survive ordinary factory reset. The exact namespace cleanup now preserves
marker/calibration state and skips absent namespaces without allocation. Actual
marker/user/bond ports and executor/authority pass 26 new composition groups;
precommit preservation, partial cleanup/reboot and receipt residue are covered.
Independent review and the complete 73-suite matrix pass. Fresh A/B builds of
standard bench, confirmation bench and enrollment candidate each match nine raw
artifact pairs. Computer implementation is submitted for owner review. Physical
acceptance remains OT-0168c; no hardware, publication or V1 credit.
[Detailed evidence](testing/OT-0168b-RESET-COMPOSITION-2026-09-30.md).

### OT-0238c Complete isolated runner, private view and lifecycle procedure

Composed real source-pinned runtime admission, shared hardware lease, sequential
ROM/passive ownership, controller/custody and transient Windows checkpoints.
Execute and restore-only recovery remain separate; recovery visual observation
never rewrites core owner confirmation. Source/input drift, original deadlines,
settled-untouched recovery, private output and cleanup failures are covered.
Focused tests, independent review, actual isolated child preflight and synthetic
native-window smoke pass. The same final 73-suite matrix validates this batch.
OT-0238c remains In Progress pending separately authorized exact two-node cases.
No devices, grants, Git mutation, V1 credit or public website change.
[Complete procedure and boundaries](testing/OT-0238c-RUNNER-PROCEDURE-2026-09-30.md).

### OT-0168b Owner accepts computer reset implementation

Current hosted approval records revision 1 Completed. The accepted reset-domain
computer implementation retains its source-bound 26-group composition tests,
73-suite matrix and three reproducible affected-target build pairs. OT-0168c
retains physical reset and interruption acceptance. No physical or V1 release
credit is added by this computer acceptance.

## 2026-09-29

### OT-0238b Reconcile production selection and candidate validation order

Source and live prerequisite review confirmed that the task's production
enrollment requirement precedes the security selection it must consume, while
the selection's evidence depends on enrollment acceptance. Recorded the task
Blocked, preserving approval and existing partial implementation. The candidate-
first sequencing proposal preserves all eight admission gates, explicit final
selection and later production binding. Independent review confirmed the current
dependencies and corrected the status/eight-gate wording. No code, hardware,
cryptography selection, V1 credit or publication changed.
[Review and proposed correction](testing/OT-0238b-EXECUTION-GATE-2026-09-29.md).

### OT-0256b Prepare the tracking-only product decision

Prepared a concrete owner-equipment, one-receiver proposal with deliberate
start/stop and stopped-on-restart recommendations. Operator, subject, setup,
recipient and restart choices are explicit for owner review. Lifecycle failures
and versioned receiver compatibility remain separate implementation gates.
Independent review and documentation checks pass; no device behavior or V1
completion is claimed. [Proposal](testing/OT-0256b-TRACKER-PROPOSAL-2026-09-29.md).

### OT-0260b Prepare Console interfaces and assembly criteria

Prepared one-screen ESP32/LoRa/microSD/battery assembly requirements, concrete
resource/recovery interfaces and explicit unresolved choices. Proposed GNSS
omission is owner-selectable and requires reviewing the older GPS-required
composition before implementation. Independent review and documentation checks
pass. No board, purchase or compatibility claim is authorized by the proposal.
[Proposal](testing/OT-0260b-CONSOLE-PROPOSAL-2026-09-29.md).

### OT-0264b Prepare dedicated versus combined repeater role decision

Proposed a dedicated-first sender/repeater/receiver topology while retaining the
combined-role direction. Owner choice remains explicit. Secure forwarding,
unchanged direct operation, bounded queues and recovery are defined as proposed
requirements; actual cryptographic/wire compatibility remains a later gate.
Independent review and documentation checks pass. No device, RF, V1 progress or
publication claim. [Proposal](testing/OT-0264b-REPEATER-ROLE-PROPOSAL-2026-09-29.md).

### OT-0257a Prepare Tracker privacy and reporting policy

Prepared explicit consent, recipient binding, no-history, cadence and stop/reset
recommendations. Disabled sharing cannot be revived by a fix, reconnect or
restart; an enabled waiting session remains visibly distinct. Numeric limits
require measured evidence and owner review. Independent source/lifecycle review
found no blocking issue. [Policy proposal](testing/OT-0257a-TRACKER-POLICY-2026-09-29.md).

### OT-0261a Define Console touch and result flow

Prepared a concrete template-message sequence and startup, current-revision
confirmation, pending, failed, uncertain and recovery states. Optional storage
and GPS failures remain separate; bridge acknowledgement cannot stand for
endpoint delivery. Independent source/lifecycle review found no blocking issue.
[Touch-flow proposal](testing/OT-0261a-CONSOLE-FLOW-2026-09-29.md).

### OT-0265a Review secure repeater forwarding precedence

Resolved the historical single-repeater analysis against the later direct-only
V1 and OTSL0/v0 decisions. Proposed future authenticated membership/permission,
immutable bytes, durable replay and bounded transmission requirements without
choosing cryptography or changing normative contracts. Independent review found
no blocking issue. [Review](testing/OT-0265a-REPEATER-SECURITY-REVIEW-2026-09-29.md).
The three planning artifacts retain separate implementation/physical gates;
no hardware, behavior change, V1 credit or public capability change occurred.

### OT-0257b Define Tracker target and power selection criteria

Prepared source-backed location, clock, radio, local control, power, security
storage and independent recovery criteria for exact received hardware. Whole-unit
power measurements and explicit responsiveness/runtime goals precede support
claims. No target, purchase or numeric default is selected. Independent review
passed. [Criteria](testing/OT-0257b-TRACKER-TARGET-CRITERIA-2026-09-29.md).

### OT-0261b Define Console microSD and power failure policy

Prepared absent/full/corrupt/read-only/removable media, interrupted commit,
low/unknown power, sleep/wake and restart behavior. Optional card content cannot
grant authority or fabricate delivery. First content, retention and workflow
remain specific owner choices; numeric power limits await measurement. Independent
review passed. [Policy](testing/OT-0261b-CONSOLE-STORAGE-POWER-2026-09-29.md).

### OT-0265b Define Repeater scheduling and congestion review

Proposed bounded FIFO/newest-refusal, per-source/global admission, original
expiry, save-before-release, dispatch airtime accounting and one-submission
behavior, with explicit combined-mode fairness and failure cases. No relay format,
hardware or numeric budget selected. Independent review passed.
[Proposal](testing/OT-0265b-REPEATER-SCHEDULING-2026-09-29.md).
The three planning artifacts passed the repository checker and 18 documentation
regressions on final shared records. No behavioral test, device, V1 credit or
public capability claim was added; implementation remains separately gated.

### OT-0266a Prepare Repeater deployment evidence profile

Prepared a source-backed profile for exact received hardware, region/antenna,
enclosure, supply/energy, bounded security resources and independent recovery.
The complete evaluation-to-operation/restoration sequence distinguishes candidate
specifications from measurements and retains dedicated-first versus future
combined-role evidence. Independent review, 11 local report links, repository
checker and 18 documentation regressions pass. No candidate, purchase, numeric
limit, device result or V1/public status change. [Profile](testing/OT-0266a-REPEATER-DEPLOYMENT-PROFILE-2026-09-29.md).

### OT-0101e Record partial lifecycle result and verified restoration

One separately authorized Heltec/Note20 trial passed baseline connection/fix,
normal phone disconnect and owner-observed clock advancement after more than
two minutes disconnected. GPS loss was inconclusive; GPS recovery and candidate
restart/reconnect were not reached. Original application/settings were verified
restored, the owner confirmed the usual screen, and the original reconnected
normally. Preserve the passed retention result and revise the next environmental
test plan before further physical work. The
[sanitized checkpoint](testing/OT-0101e-LIFECYCLE-PROGRESS-2026-09-29.md)
retains exact artifact and evidence limits; unpublished GNSS helper changes are
outside this publication packet. No V1 credit or new field-readiness claim.

## 2026-09-28

### OT-0101e Correct temporary-root admission in CI fixtures

The shared binding fixture now resolves its temporary root, matching the
production command-line tools. A deterministic path-alias regression reproduced
the same containment refusal before the correction. All 75 affected checks pass
in separate interpreters; independent review found no blocking issue. Production
path, symlink, junction and hash guards are unchanged. Historical private bindings
remain frozen and require refreshed test pins before another physical attempt.
GitHub passed those affected tests and exposed the next stale live-config pin.
The checkout-byte registry now binds the previously reviewed 8192-byte BLE stack
configuration; its CRLF/BOM policy and all historical pins remain unchanged.
The 291-input checkout audit passes. The next full run passed functional tests
up to the final publication scan, which flagged a synthetic colon-form identity
literal in a test. Constructing that same runtime fixture as the scanner's own
tests do preserves normalization coverage; an added assertion rejects its
appearance in reports. All 31 capture tests and the unchanged publication scan
pass. Full GitHub validation is pending these corrections. No device access, V1 progress
credit or public website status change occurred.

### OT-0101e Prepare protected-read diagnostics and display comparison

Added bounded V1-Test callback status/timing observations, firmware event/stack
and display counters, a privacy-safe passive serial collector, and two opt-in
firmware profiles that differ only in showing the copied battery/GPS display
fields. The actual display composition and affected security/runtime checks
pass; this is host/build preparation, not a physical connection correction.
The earlier 5.1-second failure still has no proven physical cause. Hardware,
app installation, Git publication and deployment were not performed; V1 credit
and public website status are unchanged. Exact final checks, artifact hashes,
preflight, limitations and the controlled next step are in the
[diagnostic preparation](testing/OT-0101e-CONNECTION-DIAGNOSTICS-2026-09-28.md).

Prepared the exact diagnostic V1-Test APK using the unchanged existing test
certificate and verified its package, permissions, diagnostic classes and DEX
checksums. Added a bounded capture/operator composition using the maintained
original-state restoration engine, exact A/B pins and separate one-use grant
schemas. 104 affected host checks passed, including three real Windows
process-lifetime probes without serial/device access. The reviewed sequence and
exact artifacts are in the [bounded trial plan](testing/OT-0101e-CONNECTION-TRIAL-PLAN-2026-09-28.md).
The original-firmware control and candidate connection remain untested with this
APK. No app was installed or device changed; physical cause and V1 credit remain
unchanged.

### OT-0101e Capture Bluetooth stack fault and restore original

One authorized Bench 2/S24 diagnostic A trial captured `ot_ble_host`
stack-overflow detection and panic reboot during protected connection.
The candidate showed GPS:6 / GPS FIX, but its exact protected read failed after
5099 ms. The original-firmware control and restored original both reached
protected Ready with the updated diagnostic app and preserved app data/bond.
Original application/NVS and protected spans were independently verified,
controller exited 0 with custody closed, and owner confirmed the usual screen.
No case opening, battery disconnection, Bench1 change or radio transmission.

Source/configuration review found the ordinary target retained a 4096-byte BLE
allocation while the accepted evaluation correction uses 8192. The narrow shared
allocation correction passed independent source review, all seven configuration
checks and the 17 existing target groups. Two fresh diagnostic builds match all
seven artifacts, and an ordinary build passes. A production build guard rejects
stale undersized configurations. Exact report:
[host correction](testing/OT-0101e-BLE-STACK-CORRECTION-2026-09-28.md).
The exact overflowing call
and any GNSS/display causal role remain unknown. No additional device attempt,
V1 credit, Git publication or public website status change. Physical evidence:
[bounded diagnostic trial](../tests/hardware/OT-0101e-2026-09-25.md).

### OT-0101e Prepare exact corrected-stack device retest

Added one exact corrected-image profile to the maintained custody engine while
preserving historical source and old A/B image descriptors. The new immutable
binding passes 46 focused host cases, isolated input verification without device
access, and independent lifecycle review. S24 inspection confirms the unchanged
installed diagnostic app and restored-original protected Ready. Fresh exact
physical approval/readiness and visible clock confirmation are still required;
no corrected grant or candidate write occurred. No V1 or public status change.
[Preparation evidence](testing/OT-0101e-BLE-STACK-RETEST-PREPARATION-2026-09-28.md).

### OT-0101e Validate corrected BLE stack and advancing clock

One separately approved Bench2/S24 trial reached protected Ready with the exact
8192-byte BLE-stack candidate. Both protected reads passed; the owner confirmed
GPS10/FIX then9 satellites and clock advancement across184.7712608 seconds on the
same connection. Independent capture review found no overflow/restart and3996
bytes measured minimum free BLE stack. Original firmware/NVS and protected spans
were independently verified restored, custody closed, and restored-original app
Ready/clock sync recovered. Loss/recovery and restart gates remain; no V1 credit,
Git publication or public website change. See the
[physical result](testing/OT-0101e-BLE-STACK-RETEST-2026-09-28.md).

### OT-0101e Review remaining GPS and restart cases

Host-only source and saved-evidence review, independently checked, found no new
GPS-to-OLED freshness defect. Accepted time is volatile across device reboot,
contrary to the checklist's combined clock/region retention wording. Prepared
the concrete expectation correction without changing its approved revision.
Distinguished natural no-fix, silent-stream stale, missing phone GNSS telemetry,
same-boot disconnect and warm restart; defined the remaining operator boundaries
before further physical work. Existing behavioral tests/builds were reused;
documentation checks and18 documentation tests passed. No devices were touched,
V1 credit or public status changed. See the
[review](testing/OT-0101e-REMAINING-GNSS-CLOCK-REVIEW-2026-09-28.md).

### OT-0101e Prepare the remaining GPS and clock test session

Added a dedicated host-validated lifecycle controller and distinct exact-input
authority schemas. Phone-stopped acknowledgement precedes the120-second retention
timer; the phone stays off through natural GPS loss/recovery and one guarded warm
restart, then unknown clock precedes fresh protected reconnect/region readback.
Every phase is durably journaled, first failure is retained and the existing
original-span restoration/recovery is reused. Independent review's missing helper
pin was fixed with a regression. All73 affected host checks and the real inert
runtime input check pass; unchanged firmware/APK builds were reused. No device,
grant issuance, publication, V1 credit or public website status change. Corrected
owner approval and fresh exact hardware permission are the next gate. See the
[preparation](testing/OT-0101e-LIFECYCLE-PREPARATION-2026-09-28.md).

Saved a sanitized preparation summary to the private checklist, proposed the
bounded restart-expectation correction as revision2 (Pending/Proposed), and
aligned its simple device/participation descriptions. Owner approval is still
required; no one-use hardware grant was issued. A detailed upload containing
internal paths was rejected by automatic approval review and did not execute;
the approved replacement contained only a short task summary and test counts.

## 2026-09-27

### OT-0101e Gate clock observation on a real saved-device connection

The GNSS trial operator now waits for the S24 saved-owner protected connection
and a visibly synchronized Heltec clock before starting its two timed readings.
Focused custody/operator tests passed 11/11 and the exact-hash host binding
check passed. One separately authorized Bench 2 run stopped at that gate
because V1-Test was in Add Device. The operator restored and independently
verified the original application and saved settings, reset the device and
closed custody. Direct S24 ADB inspection then showed that a clean app restart,
`Find device` and `Start Bluetooth device service` reconnected to restored
Bench 2 and synchronized its clock without clearing app data or pairing.
The candidate clock and GNSS loss/recovery remain untested; no V1 credit or
public status changed. See the [hardware record](../tests/hardware/OT-0101e-2026-09-25.md).
After the owner's normal-screen confirmation, the operator was corrected so a
not-ready phone report keeps the candidate running while ADB recovery is tried
within a ten-minute bound. The S24's saved-owner path was directly rechecked on
the restored original; focused tests and the new exact-hash operator check pass.
In a third owner-authorized Bench 2 trial, the candidate displayed `GPS:11` /
`GPS FIX` but the clock stayed `--:--`. The S24 discovered the candidate and
opened GATT; its protected ProtocolInfo read failed after about 5.1 seconds
with `BLE-GATT-PLATFORM-FAILURE`, including after a clean app restart. The
ten-minute phone gate timed out. The controller restored and verified the
original application and NVS, read back all five captured spans, reset Bench 2,
and closed custody; the owner confirmed its normal screen. The GNSS candidate
has a current-fix observation, while its sustained clock and loss/recovery
acceptance remain open. Host-side BLE path diagnosis precedes another flash.

## 2026-09-25

### OT-0101e Bind Bench 2 and capture its original state

The owner selected Trail Bench 2 for the GNSS trial and authorized one
read-only USB service-mode preparation. Its distinct electronic identity was
enrolled and verified; original application, NVS, bootloader, partition and OTA
spans were captured privately. Independent application/NVS repeat reads matched,
and the owner confirmed the normal Trail screen after reset. The GNSS trial
operator's focused host tests and isolated runtime probe passed. The owner's
open-sky no-count report exposed a normal-screen data-path defect: the installed
image leaves both GPS lines at defaults. A corrected ESP-IDF 6.0.2 candidate
now forwards typed GNSS and battery observations, preserves stale/invalid
fail-closed status, and logs only aggregate receiver counters. The affected
OLED/target and custody tests pass. One authorized, restored Bench 2 trial then
showed current `GPS FIX` at six and later ten satellites, backed by bounded
receiver counters. Its clock remained unset because S24 V1-Test did not reach
the clock-sync path. The original application and saved NVS were restored and
independently verified; the owner confirmed the normal Trail screen. The S24's
subsequent no-device message came from the Add Device search. On 2026-09-27,
the S24's preserved V1-Test installation, log and Android bond were verified;
one clean saved-owner route reached protected Ready and reported display-clock
synchronization on the restored original. Sustained clock, loss/recovery and
restart cases remain open. No V1 credit or public website status changed. See
the [bounded preflight](testing/OT-0101e-TRIAL-PREFLIGHT-2026-09-25.md) and
[physical result](../tests/hardware/OT-0101e-2026-09-25.md).

## 2026-09-24

### OT-0238b Admit one bounded request on the selected protected phone path

Added the pending-only request owner and the selected protected configuration
route after a confirmed Ready snapshot. Exact disconnect, authority loss,
delivery failure or expiry, and containment cancel or retire the request.
The existing Android app cannot send this action yet; local review, activation
and physical validation remain open. [Lifecycle and validation boundary](testing/OT-0238b-SELECTED-REQUEST-2026-09-24.md).
No device operation, V1 credit or website change.

### OT-0238b Bind retained identity to runtime startup and retirement

Connected the actual identity storage owner after reset restoration and before
BLE callbacks. It loads only existing identity, refuses corrupt/uncertain state,
and clears live identity before reset or containment, including containment
before lazy construction. No identity is provisioned at boot and no signing or
enrollment request interface is exposed. [Validation and limits](testing/OT-0238b-RETAINED-IDENTITY-2026-09-24.md).
Full enrollment remains in progress; no devices, V1 credit or website change.

## 2026-09-23

### OT-0238b Serialize BOOT observations and reset priority

Bound the actual GPIO, monotonic clock and leased display to one input owner.
Normal and contained reset routes retain their existing executors; review draws
sample again after the complete frame is visible. Reset invalidates review immediately; cleanup acknowledges only verified
display preemption. A fresh stable release prevents gesture reuse.
The enrollment review entry remains dormant pending trusted product routing.
[Implementation, validation and limits](testing/OT-0238b-BOOT-ARBITRATION-2026-09-23.md).
No device operation, physical acceptance or V1 credit.

### OT-0238b Bind leased enrollment display to the actual OLED driver

Added exclusive revisioned review display ownership, complete eight-row OLED
rendering and the missing group-separator glyph. Reset invalidates the lease
before drawing; stale callbacks cannot restore over reset, and failures conceal
and disable the display owner. This is dormant target code; BOOT/input arbitration
and product enrollment routing remain open. [Focused validation, affected builds
and limits](testing/OT-0238b-DISPLAY-LEASE-2026-09-23.md).
No hardware operation, physical visibility acceptance or V1 credit.

### OT-0301 Bind ordered Android setup to actual device readbacks

Connected name/region UI actions to the live exact-session configuration owner.
Pending operations invalidate stale revisions; reconnect resumes from new device
readbacks. Public-profile completion remains blocked rather than inferred from
local drafts. [Implementation, tests and remaining dependency](testing/OT-0301-ONBOARDING-2026-09-23.md).
No hardware, installed APK, physical UI acceptance or V1 credit.


### OT-0300 Reconcile current Android data policy

Resolved the historical transient-only policy conflict using accepted Decisions
0009/0103/0104. Saved ownership, block/consent, device versus app cleanup and
reviewed exports now have explicit boundaries. Frozen historical plan remains
unchanged; a current successor is still required for release. [Evidence](testing/OT-0300-RETENTION-RECONCILIATION-2026-09-23.md).
Owner acceptance pending; no hardware, V1 credit or public website change.

### OT-0238b Bind dormant identity storage and exact reset cleanup

Added the target NVS adapter for the existing enrollment identity namespace and
its exact factory-reset cleanup. Staged old identity bytes cannot be committed
by a stale adapter after reset; uncertain writes fail closed. Startup does not
activate enrollment or provision identity. [Implementation, lifecycle review and
validation](testing/OT-0238b-IDENTITY-NVS-2026-09-23.md) distinguish SDK-seam tests,
firmware builds and remaining live-runtime/physical gates. No hardware, V1 credit
or public website change.

### OT-0238b Reconcile the actual target integration boundary

Confirmed the accepted V1 scope excludes hostile physical flash rollback; no new
secure-element/eFuse/secure-boot requirement. Corrected identity-store comments
without changing behavior. [Actual remaining ownership and reset gates](testing/OT-0238b-TARGET-INTEGRATION-BOUNDARY-2026-09-23.md).


### OT-0238b Bound local display and button ownership

Added a trusted-IO host adapter with exclusive display revision readback, fresh
button release per page, reset preemption and safe input handoff. Complete bounded
layout includes identity/code, role, group and purpose. [Validation and target
preflight](testing/OT-0238b-REVIEW-DEVICE-PORT-2026-09-23.md). Actual target IO remains
unwired; no hardware, V1 credit or public website status change.


### OT-0238b Retain committed pairing and require fresh rekey

Retained evidence now includes both identity signatures, and the journal records
completed membership only after exact readback. Matching actual owners sign fresh
state comparisons before a new exact-next-epoch handshake. Old keys never resume;
revoke/reset preparation contains traffic. Independent review added live commit
guards and exact store ownership checks. [Host validation and remaining target
gates](testing/OT-0238b-RETAINED-REKEY-2026-09-23.md). No hardware, V1 credit or
public website status change; task remains in progress.


### OT-0238b Compose trusted first enrollment

Persistent identity provisioning, fresh dual possession, consumed physical-review
receipts and durable session allocation now feed the actual handshake/activation
components. Trusted transcript gestures gate preparation; durable intent precedes
control output and committed membership gates status traffic. Independent review
closed receipt reuse and continued-generation gaps.
[Validation and remaining lifecycle gates](testing/OT-0238b-FIRST-ENROLLMENT-2026-09-23.md).
Task remains in progress; no device work, V1 credit or website status change.

### OT-0238b Add local review and durable preparation components

Candidate local review now binds complete display, fresh button gesture and exact
context to one consumed signature-binding attempt. Durable journal records prepared
and activation-intent uncertainty with exact readback; restart never grants traffic.
Independent review corrected final-sample reentry; focused tests pass33/991 groups.
[Evidence and remaining integration](testing/OT-0238b-LOCAL-PREPARATION-2026-09-23.md).
Task remains in progress. No device work, V1 credit or website status change.

### OT-0238b Accept design and implement retained identity binding

Owner accepted the product design. Real signature binding now ties both retained
identities to a canonical fresh invitation and exact next epoch. Independent
review corrected third-party issuer acceptance, with a discriminating regression.
[Candidate evidence and remaining gates](testing/OT-0238b-IDENTITY-BINDING-2026-09-23.md)
separate host proof from trusted local input, durable activation and recovery.
Task remains in progress; no devices, publication or V1 credit.

### OT-0238b Prepare the product enrollment/rekey design

Owner-authorized design preparation produced a [concrete draft](security/PRODUCT_ENROLLMENT_REKEY_DRAFT_V1.md), independently reviewed against the accepted contract. First-peer full fingerprint verification, fresh possession proof, persistent identity/fresh-session separation and exact epoch+1 are explicit. Post-expiry cleanup remains mandatory. Owner acceptance and full recovery-protocol review remain gates; no implementation, device operation or V1 credit.

### OT-0238b Reconcile evaluation and product enrollment authority

Read-only source review confirms fresh generation storage already exists; USB
evaluation trust and fresh-identity/greater-epoch rekey do not implement accepted
product bootstrap and retained-identity/exact-epoch semantics. No unsafe promotion
or redundant storage implementation. [Reconciliation and proposed contract work](testing/OT-0238b-PRODUCT-ENROLLMENT-RECONCILIATION-2026-09-23.md) identify the prerequisite. Implementation incomplete; no hardware or publication.

### OT-0247d Validate guarded completion on both physical nodes

The single approved revision2 trial passed three handshake, four activation and
eight status transfers; exact terminal counters, zero faults/receive errors and
clean radio/protocol closure passed. Both full originals and NVS independently
restored/read back, reset, custody closed without recovery retries. Owner confirmed
both normal screens. Cases/batteries untouched; no phones, source edits or publication.
See [physical evidence](testing/OT-0247d-G-PHYSICAL-2026-09-23.md). Owner acceptance
pending; weighted V1/public website status unchanged.

## 2026-09-22

### OT-0247d Run the corrected two-node trial and restore originals

One authorized trial reached both confirmations, activation and seven of eight
statuses, then invitation expiry during B's final sender poll. Both rejection
traces captured; protocol cleanup unverified, separate from independently verified
original application/NVS restoration, resets and closed custody. Owner confirmed
both normal screens. Actual confirmation polling and14 sender rearms are missing
from the accepted model's success path; user confirmation time fits its allowance.
See [physical evidence and next boundary](testing/OT-0247d-PHYSICAL-2026-09-22.md).
No retry, firmware correction, publication or V1 progress credit.

### OT-0247e Compare actual bridge schedules and quantify residual transport work

Four host scenarios complete eight deliveries; four rejection controls pass.
Physical expiry is not reproduced. The combined model has781 guards/159 reads
versus physical1482/541, with synchronous-response and event-quantization limits
explicitly measured. No production correction or physical retry.
See [replay evidence and bounded proposal](testing/OT-0247e-HOST-REPLAY-2026-09-22.md).
Owner review pending; no V1 credit, publication or public status change.

### OT-0247f Correct asynchronous host serial modeling

Early writes and bounded response availability now permit real guarded empty/partial
reads while target work overlaps. Nominal combined case has1545 guards/538 reads
and eight deliveries; physical1482/541 and seven-delivery expiry remain distinct.
Phase costs and stress limits quantified;10 scenarios,7 negative controls,8 transport/
process controls and40 bridge tests pass, with independent scheduling review.
See [async model and measured recommendation](testing/OT-0247f-ASYNC-SERIAL-MODEL-2026-09-22.md).
No production correction, hardware, publication or V1 credit. Owner review pending.

### OT-0247g Combine guarded completion and receive rearm

Implemented additive RFFINISH while preserving initial queued-TX polling, existing
diagnostics and fresh durable checks. Corrected paired replay delivers eight statuses
in all nine nominal scenarios and saves 2.862193 to2.866955 seconds; the read-bound
stress still fails. Seven negatives and nine transport/process/hold controls pass.
An explicit erratum corrects OT-0247f's nominal success claim: two asynchronous
immediate-button failures came from the host clock schedule, not a stress input.
See [correction and retained evidence](testing/OT-0247g-GUARDED-COMPLETION-2026-09-22.md).
Both affected firmware targets pass, with seven enrolled raw artifact pairs equal.
All 44 final host suites and independent lifecycle review pass. The first matrix
passed its suites but its source-consistency gate was invalidated by the authorized
adapter edit; the final rerun passes source consistency. Owner review remains pending. No hardware, publication, V1 credit or website
status change. Historical evidence remains unchanged.

### OT-0247d Prepare the accepted OT-0247g candidate

OT-0247g owner acceptance verified live. Prepared a fresh host-only trial bundle
with RFFINISH-compatible diagnostics and unchanged execution/restoration body.
Prior failed trial and consumed authorization preserved; no devices or grants.
See [candidate preparation](testing/OT-0247d-G-CANDIDATE-PREPARATION-2026-09-22.md).
Exact physical revision awaits owner approval; no V1 or publication change.

## 2026-09-21

### OT-0247d Prepare the accepted corrected trial bundle

OT-0247c is now owner-accepted. Verified all 1016 retained matrix source pins,
bound the accepted candidate and updated controller RFREADY diagnostics without
changing its execution/restoration body. Host-only preparation passed; no device
enumeration, grant or physical execution. See [preparation and remaining gates](testing/OT-0247d-HOST-PREPARATION-2026-09-21.md).
Physical acceptance, V1 progress and public website status remain unchanged.

### OT-0247c Correct redundant radio work across the complete exchange

Implemented approved revision 2 after live acceptance of OT-0247a. Admitted RX
rearms inside the existing durable operation; RFREADY avoids sender rearm only
when the actual driver is receiving. Final fresh checks, delayed-completion
fallback, rejection and cleanup remain. All three final host profiles deliver
eight statuses and clean up; the slowest modeled flow is 58.509924 seconds.
See [correction, validation and limits](testing/OT-0247c-RADIO-WORK-CORRECTION-2026-09-21.md).
Owner review remains required. No hardware operation, Git publication, V1 credit
or public capability change. Earlier pending-review entries retain their dated
submission state; OT-0247a and OT-0101c are now owner-accepted.

### OT-0247a Profile complete exchange durable-read costs

Added host-only per-role/phase/command and pre-tick read accounting. Default
remains eight deliveries/cleanup; both sensitivity profiles retain exact prior
five/three-status refusals. Fifteen receive-rearm polls account for 40430 reads,
but even optimistic removal leaves both sensitivity projections over deadline.
See the [read-cost audit and correction boundary](testing/OT-247-END-TO-END-RADIO-AUDIT-2026-09-20.md).
No firmware/hardware/Git mutation, new skill or progress credit; owner review pending.


### OT-0101c Reconcile target and regional RF evidence

Completed the approved host-only [configuration audit](testing/OT-0101c-TARGET-CONFIGURATION-AUDIT-2026-09-21.md).
Both exact received identities and bounded evaluation PHY are documented;
production support, antenna/electrical/regulatory and field gates remain open.
Corrected the older regulatory inventory's unit-2 identity statement by dated
addendum. No firmware/hardware operation, V1 score or public capability change.
Owner review pending. Repository document checks and 18 regression tests pass;
corrected checker support for four-digit IDs with lowercase child suffixes.

## 2026-09-20

### OT-246 Capture actual expiry and activation receive gap

One authorized instrumented trial accepted both physical confirmations, then
refused activation1 B/RFPOLL. B's original failing sample69671ms exceeds its
69667ms invitation deadline by4ms; confirmation was accepted with31984ms left.
The saved77-event timeline shows A's control transmission followed by28 B WAIT
polls. Source review identifies RX disabled after final handshake consumption
until a later full poll; the host sends activation before that poll. A receiver
lifecycle regression is required before treating this as a validated correction.
Per-byte host guard overhead is also measured and is not conflated with packet
reception. See [physical findings and limits](testing/OT-246-FAILURE-CAPTURE-2026-09-18.md).

Both original applications/state and protected regions were independently
verified, restored and reset; controller/child exited0, custody closed, no retry.
The user confirmed both normal screens. Current1016 host source pins matched
the accepted44-suite matrix with its3 documented follow-up overrides; both
firmware manifests'465 repository pins matched. No full matrix/build rerun,
phone action, V1 score or website change. Git update requested by owner; exact
publication preparation follows diagnostic closure.

### OT-247 Correct host receive lifecycle and audit the entire exchange

The old radio test double delivered packets even when the real receiver would
be in standby. A lifecycle regression reproduces lost activation1; guarded
post-receive rearming fixes the ordering. Bounded64-byte reads eliminate repeated
USB enumeration for each byte while preserving guards around every actual read,
including failures.97 Python tests and real C++ interoperability pass. The
composed production session/NVS flow covers all15 receive rearms and final
counters;13 default groups pass. Its measured-input timing sensitivity still
expires after5 statuses (209us SDK/100ms host) or3 (209us/200ms). Physical
readiness is therefore not claimed. See [complete audit and remaining gate](testing/OT-247-END-TO-END-RADIO-AUDIT-2026-09-20.md).

No firmware or hardware change, V1 credit or website update. Existing firmware
source closures remain unchanged. Next: profile repeated command admission and
durable reads before a narrowly validated transaction-level rearm correction.

## 2026-09-18

### OT-242 Close corrected radio trial at activation refusal

One authorized trial reached matching codes and the user confirmed both physical
button holds/releases. Activation step 1 then refused at B/RFPOLL. A completed
3/3 TX and B 1/1; the earlier TX deadline did not recur. A reported authority/clock
fault 3 and B session fault 6, without proving the exact cause. Four-status
exchange was not reached. Both original applications/full NVS/protected regions
were independently verified and both boards restored/reset; controller and child
exited 0, custody closed, no recovery retry. The user confirmed normal screens.
See [physical result and next gate](testing/OT-242-TX-COMPLETION-CORRECTION-2026-09-16.md).
No source correction, Git publication, phone action, V1 score or website change.
Next: offline confirmation-to-activation reproduction before another device trial.

### OT-242 Accept host fault-provenance correction and build closure

The nested invitation-window checks now preserve their own rejection result for
accurate fault attribution. Independent review and the original counterexample
pass; expiry remains a modeled possible cause, not a uniquely established
physical cause. Final 43-suite matrix and all 1014 source pins verified; USB/radio
pair builds pass and two enrolled builds match all seven artifact pairs. The
introduced line-ending conversion is corrected without changing the reviewed
code. See [accepted diagnostic proof and limits](testing/OT-242-TX-COMPLETION-CORRECTION-2026-09-16.md).
No hardware or publication action, V1 score or website change. Activation remains
unaccepted. OT-243 is planned for host-only polling/NVS-cost measurement; it has
not started.


### OT-243 Reduce repeated NVS lookup cost and validate full host exchange

Profiled the real session/crypto/generation/NVS composition with target pre-command
ticks. The backend now records only successfully validated fixed-size tuples;
all subsequent reads still fetch fresh bytes, while repeated size lookups are
omitted. Unknown records retain the original two-stage corruption boundary;
known-record disappearance fails closed. No authority check or deadline changed.
The unsafe unconditional single-read alternative was rejected by a CRC-like
NOT_FOUND regression before acceptance.

Full-profile SDK gets fall from 291910 to 195018 (33.2%). Under the explicit
synthetic timing budget, the original expires during status 4 and the correction
completes activation, all eight status deliveries and cleanup at 44.544952s.
All 43 final suites and 1014 live source pins pass; two clean enrolled builds
match across seven artifacts. Firmware build configuration initially hit a
sandbox compiler-launcher restriction; unchanged builds succeeded outside it.
See [scope, preflight and sanitized proof](testing/OT-243-NVS-POLLING-COST-2026-09-18.md).
No hardware, phone or Git publication action occurred; changes are local and
uncommitted. Physical cause/activation, V1 and website status remain unchanged.



### OT-244 Prepare exact controlled radio trial

Bound the accepted OT243 image to a fresh isolated controller/request package.
All 1014 current-source pins, both candidate hashes and 12 unchanged maintained
operator files verify. Preparation succeeds; wrong binding, stale candidate and
altered source pin are rejected before hardware. Independent review found no
preparation blocker. The existing sequential capture/restoration and custody
procedure is retained, with one candidate attempt and no automatic retry.
See [scope and sanitized receipt](testing/OT-244-CONTROLLED-RADIO-TRIAL-2026-09-18.md).
No grant, serial enumeration, device/phone action or Git publication occurred.
Physical authorization/readiness remains pending; V1 and website status unchanged.


### OT-244 Execute one trial and restore originals after activation refusal

Both local confirmations were observed by the bridge; activation1 B/RFPOLL then
refused. Both fault3 authority/clock snapshots were preserved, without uniquely
attributing expiry. A3/3 and B1/1 TX completed; statuses were not reached.
Original application/state/protected readbacks passed and both originals reset;
controller and child exited0, custody closed with no recovery retries. The user
confirmed both normal Trail screens. No source change, repeated build/matrix,
phone action, Git publication, V1 or website change. See
[physical proof and next host case](testing/OT-244-CONTROLLED-RADIO-TRIAL-2026-09-18.md).

### OT-245 Complete independent-node idle timing replay

Reused actual sessions/crypto/NVS and bridge with independent node scheduling.
Sixteen cases satisfy scheduling checks; ten-second confirmation-delay controls
pass full exchange with idle off/on, differing by only107-133ms. A selected47s
synthetic delay reproduces activation1 B/RFPOLL in both modes; physical cause
remains unproven. Four instrumented/uninstrumented controls match and1014 prior
matrix pins are unchanged. No production/hardware/publication, V1 or website
change. Host worker builds passed; firmware builds/matrix reused. Next: bounded
operator command timestamps and REVIEW remaining-window budget with privacy tests.
See [proof and limitations](testing/OT-245-INDEPENDENT-IDLE-REPLAY-2026-09-18.md).

### OT-246 Prepare discriminating failure and timing capture

Implemented immutable first-rejection layer/reason and original clock/deadline
samples, plus target button/phase timestamps. Host command timing separates guard,
serial read and write costs and records REVIEW remaining budget at the prompt.
Long confirmation polling cannot consume the activation evidence budget; partial
TRACE records survive as explicitly unconfirmed evidence. Protocol acceptance,
deadlines, fresh durable reads and radio profile are unchanged.

The full 44-suite matrix passed. A final three-file Python capture-budget change
then passed all four affected suites (86 tests plus actual C++ interop); the other
1,013 source pins remain identical. All three affected targets build; two enrolled
builds match all seven artifacts. Exact controller preparation passes without a
grant or enumeration. See [validation and scope](testing/OT-246-FAILURE-CAPTURE-2026-09-18.md).
No hardware, phone or Git publication action occurred. Physical cause, V1 and
website status remain unchanged. Next: one freshly authorized instrumented trial,
followed by verified original/state restoration and normal-screen confirmation.

## 2026-09-17

### OT-242 Validate TX completion correction without expanding authority

Final validation on2026-09-17 passed 43 suites: 4035 native groups, 26 scalar controls and 132 Python tests, including the maintained old-versus-corrected composition. Two initially absent ESP-IDF6.0.2 candidate builds match all seven artifact pairs; app527984bytes SHA256 8d3032493b30eff5e5a387404d61d275dd65d886dafe149bbfd820d517034793. The affected older radio target also builds successfully. Frozen source checks and exact isolated controller preparation pass without device access or grant issuance.

Completion-only service preserves the two-second deadline and pre-pump button timestamp; explicit fully guarded polling precedes peer advancement. See [scope and proof](testing/OT-242-TX-COMPLETION-CORRECTION-2026-09-16.md). Corrected physical acceptance remains untested; V1 and website status unchanged.

## 2026-09-16

### OT-236 Close normal-screen confirmation

The user confirmed both restored Heltecs show normal Trail screens. This completes
the visual closure of the successful scheduling-v3 trial. Updated its public proof
and current status; no new hardware action or V1/website credit. Historical trial
records retain their original timestamps; the confirmation is dated separately.

### OT-237 Reconcile current crypto admission without repeating accepted tests

Bound14 historical/current evidence records and verified20 current source pins,
plus a fresh offline reparse of both actual OT236 capture streams and restoration
journal. Reconciled the eight existing gates; libsodium remains the evaluation
recommendation, with Phase3/product selection withheld. Corrected stale current
backlog capture status and removed completed controls/vector/handshake work from
active sequencing. The next coherent host evaluation increment owns enrollment
trust and durable membership/rekey/reset transitions. See [assessment and limits](security/OT-237-CURRENT-ADMISSION-2026-09-16.md).
No new behavioral builds/tests, device, network, publication or website action;
V1 completion unchanged. Source/evidence remain local/uncommitted.

### OT-238 Own enrollment and durable public membership on the host

Composed OT235 with locally configured evaluation trust and durable public
membership. Restart requires exact signed evidence and a fresh confirmed session;
rekey retires prior identities, while revoke/reset preparation persist terminal
states. Fault and review regressions withhold staged output on changed durable
authority, expiry, context replacement or entropy loss. Final fresh matrix passed
1421 C++ groups, 26 scalar controls and 60 Python tests, including actual
two-process interoperability. See [scope and proof](testing/OT-238-ENROLLMENT-MEMBERSHIP-2026-09-16.md).
Product bootstrap, retained full-invitation storage and physical target lifecycle
acceptance remain open. No hardware, V1/website credit or Git publication.

### OT-239 Persist signed enrollment and bind storage namespaces

Added full signed public-evidence storage and fixed named backend views to the
host enrollment owner. Actual identity/boot/time checks precede evidence writes;
restart requires evidence/membership agreement, and reset attempts both durable
containment records. Interrupted replacement, corruption and late authority
changes refuse output. Final fresh matrix passed 3320 C++ groups, 26 scalar
controls and 60 Python tests, with actual two-process interoperability.
Same-bank restart refuses retained counter authority; durable fresh-session
allocation remains the next gate. See [scope and proof](testing/OT-239-PERSISTED-ENROLLMENT-2026-09-16.md).
No hardware, V1/website credit or Git publication.

### OT-240 Integrate durable sessions, target storage and authenticated status transport

Completed one combined software batch: fresh durable session generations,
retained enrollment/NVS composition, enrolled target, explicit USB/RF transport,
four-status semantic bridge and guarded execution/restoration preparation.
The fresh matrix passed 4006 C++ groups, 26 scalar controls and 67 Python tests;
40 supplemental operator tests also passed. Two target builds match all seven
artifact pairs; exact closure and generated-path difference are recorded in the
[scope and bound proof](testing/OT-240-INTEGRATED-ENROLLMENT-2026-09-16.md).
Physical execution approval remains pending. Protected BLE/Android status wiring,
complete product reset/recovery and the remaining existing admission gates are
not completed by this software evidence. No hardware, V1/website credit or Git
publication occurred; changes remain local/uncommitted.

### OT-240 Record failed physical attempt and verified restoration

One authorized candidate attempt failed before the comparison/button prompt;
its exact failed command was not recorded. Both original applications/full NVS
were restored, readback-verified and reset; controller exit 0, closed custody and
independent ten-capture verification are recorded in the [physical proof](../tests/benchmarks/crypto/OT-240-PHYSICAL-2026-09-16.json).
Zero recovery attempts; normal Trail screen user confirmation remains pending.
Source review confirms per-byte scheduler pacing incompatible with the host
BEGIN deadline, but physical incident attribution is unproven. A bounded input
correction and stage diagnostics are underway, not yet accepted here. No RF
status delivery, phone-path acceptance, V1 or website credit was established.
The earlier host/build proof remains a separate software baseline.

### OT-240 Correct serial pacing and preserve stage-specific failures

Applied bounded command/idle yielding in place of the target's per-byte delay.
The actual-source regression passes; original-source negative control reproduces
5200 ms BEGIN and 7000 ms maximum-line scheduler costs and fails the corrected
assertion. Command/crypto latency is not modeled. Stage/cleanup diagnostics pass
57 focused tests and actual two-process interoperability. Two clean corrected
builds match all seven artifact pairs; exact successor preparation passed without
hardware access, serial enumeration or grant issuance. See [correction proof](../tests/benchmarks/crypto/OT-240-PACING-CORRECTION-2026-09-16.json).
The previous trial's exact failed command remains unknown and normal-screen
confirmation remains pending. No retry, physical resolution, phone acceptance,
V1/website credit or publication is claimed.

### OT-240 Close corrected trial refusal and require integrated host reproduction

The corrected physical attempt retained third-handshake-stage `target_refused`
and protocol-cleanup-unverified/handles-closed diagnostics. No comparison,
activation or RF fixed-status acceptance was established. Both originals/full
NVS were restored/readback-verified/reset; ten capture descriptors and both event
chains reverify. Controller/child exit 0, absent active lock and closed custody
record one candidate attempt, zero recoveries. The user confirmed both normal
Trail screens. See [corrected physical proof](../tests/benchmarks/crypto/OT-240-PACING-PHYSICAL-2026-09-16.json).
Separate host probes (24 interleaved, 11 NVS, 47 driver groups) expose read-cost
amplification and timing interactions without proving physical cause. Integrated
host reproduction is underway; no new physical proposal before it establishes
and validates the next correction. No phone acceptance or V1/website credit.

### OT-240 Reproduce review-read timing and correct polling without weakening button checks

Eighteen integrated host cases compare the old loop, rejected command/idle-only
intermediate and final GPIO-edge/command/idle loop. With synthetic 200us SDK-read
cost, the actual review/NVS/driver composition changes from 2.6928s/17 ticks and
TX refusal to 0.7136s/4 ticks and completion. A driver-service command seam and
injected latency limit this to mechanism evidence, not proven physical cause.
The intermediate falsely accepted a 50ms drip-input button press; final edge
sampling rejects it and accepts a 600ms hold with zero injected storage cost.
Maintained actual-loop regression and one clean affected build pass, with 41
source pins unchanged. See [review-tick proof](../tests/benchmarks/crypto/OT-240-REVIEW-TICK-CORRECTION-2026-09-16.json).
No hardware action, new physical proposal, successful radio/phone acceptance or
V1/website credit. Both failed physical proofs remain unchanged; restored normal
screens were already user-confirmed.

### OT-241 Prepare bounded target and exact-operation diagnostics

Added one immutable target fault/timing snapshot captured before relevant
containment and emitted after cleanup, plus the exact failed host role/subcommand.
Originating NVS/driver faults remain distinct from generic session-boundary
category 6. Strict parser and fixed structured persistence reject unsafe data;
diagnostic failures do not block child reaping or restoration. The fresh affected
matrix passed 4018 native C++ groups, 26 scalar controls and 130 Python tests across
42 suites, with actual serializer/parser and two-process crypto interoperability.
Two clean target builds match all seven artifact pairs. Independent controller
review and exact preparation pass; no enumeration, hardware access or grant was
issued. See [scope and proof](testing/OT-241-DIAGNOSTIC-TRIAL-PREPARATION-2026-09-16.md).
Physical execution approval remains pending. OT240's failed physical trials and
accepted host corrections remain separate; no root-cause resolution, phone-path
acceptance, V1/website credit or publication is claimed.

## 2026-09-15

### OT-234 Complete the bounded physical radio handshake

One freshly authorized two-Heltec attempt completed the three-message radio handshake, full transcript comparison and separate physical-button confirmation on both devices. Both diagnostics were healthy. A reported TX attempted/completed/RX/errors2/2/1/0 and local elapsed778ms; B reported1/1/2/0 and1143ms; both confirmed radio stop. These are local handshake durations, not packet latency. The bench separation was unmeasured; no range or reliability claim follows.

Both originals, full NVS and protected spans passed restoration/readback/reset. Controller exit0 and independent ten-capture audit establish closed custody, one candidate attempt and zero recoveries. The user confirmed both normal Trail screens after closure. This accepts the bounded evaluation radio handshake/local decisions only. Product trust provisioning, authenticated application traffic and the protected BLE phone path remain open; the next coherent increment integrates product trust/traffic rather than repeating this proof. Grant consumed; no new physical authority, V1/website credit or source publication. See [physical evidence](../tests/benchmarks/crypto/OT-234-PAIR-RADIO-PHYSICAL-2026-09-15.json) and [scope](testing/OT-234-PAIR-RADIO-TARGET-2026-09-14.md).

### OT-235 Compose durable peer activation and authenticated status traffic

Added a fresh-session host owner that reuses the independent handshake and real
crypto/session storage. It admits fixed status traffic only after exact local
confirmation, authenticated peer confirmation, durable activation commit/readback
and authenticated peer activation. The private record bridge and outer owner
stage output until final authority, signed local expiry and reentry checks pass.
Retained or uncertain activation records refuse reconstruction; explicit close
attempts both retirement and secret cleanup without hiding failures.

The fresh affected matrix passes 1,112 C++ groups (125 new), 26 scalar controls
and 60 Python tests including actual two-process interoperability; all 975 source
pins match. Independent source review found no actionable issue. Existing pair
target regression builds and their reproducibility result are recorded in the
[sanitized proof](../tests/benchmarks/crypto/OT-235-PEER-TRAFFIC-HOST-2026-09-15.json).
See [contract, tests and limitations](testing/OT-235-PEER-TRAFFIC-INTEGRATION-2026-09-15.md).
This is a target-neutral candidate: trusted product provisioning, retained
membership/rekey, selected production crypto/wire and protected phone/radio
messages remain open. No hardware action, V1 credit or public website change.
Changes remain local pending separately authorized publication.

### OT-236 Prepare retained libsodium captures and independent audit

Prepared the complete no-RF capture workflow using the admitted reproducible
OT-163 libsodium benchmark. Both retained candidate binaries, ELF/map/config
artifacts and all ten recorded source/configuration inputs match their evidence;
the historical OT-122 physical image remains distinct. No firmware edits or
unnecessary rebuild were made.

The additive autorun protocol preserves fragmented/packed canonical frames,
bounded boot chatter and deadlines. Capture files are exclusively created,
flushed, read back and independently reparsed. The unchanged pinned comparison
coordinator supplies sequential distinct-role restoration; the hardware wrapper
also verifies all 12288 NVS bytes. Actual new Session/Backend composition is
tested with mocked ROM/USB for success and capture failure. All 63 new tests,
29 comparison regression tests and nine strict-parser groups pass. Independent
review prompted stronger receipt metadata/approval-digest validation.

The [scope and exact image proposal](testing/OT-236-LIBSODIUM-CAPTURE-PREPARATION-2026-09-15.md)
links the [host proof](../tests/benchmarks/crypto/OT-236-LIBSODIUM-CAPTURE-HOST-2026-09-15.json).
No hardware, fresh grant or remote operation occurred. Physical reset-to-open
timing, retained captures and restoration/screens remain unexecuted. Host
preparation is complete; source changes remain local pending separate
publication. No V1 milestone or public website status changes.

### OT-236 Stop physical preflight and isolate the stale NVS baseline

The approved no-RF attempt stopped before a candidate write or grant issuance.
Both originals were independently verified/reset. A bounded follow-up read
isolated A's full-NVS disagreement with the historical snapshot; its static
regions and original application matched. The reason for the changed NVS bytes
is unknown. The user confirmed both normal Trail screens after cleanup.

Independent review identified original-runtime resets between baseline checks,
so merely accepting a fresh hash would leave the preservation boundary unsound.
The required per-role ROM-held interval and meaningful host tests are specified
in the [result](testing/OT-236-PREFLIGHT-RESULT-2026-09-15.md), with a
[sanitized record](../tests/benchmarks/crypto/OT-236-PREFLIGHT-2026-09-15.json).
Correction remains unimplemented; the failed namespace is not reusable.
No candidate capture, NVS write, RF/phone action, publication or V1/website change.

### OT-236 Correct the saved-settings preservation interval

Revision2 admits a fresh double-read full-NVS baseline while holding originals
in ROM. The baseline binds identity, package and role and remains fixed through
candidate execution and independent restored-original/protected checks before
release. Durable candidate-start, closure, release-intent and released markers
prevent candidate reuse and distinguish interrupted release from later original
runtime. Recovery requires the journal's exact baseline digests. Untouched nodes
are released without application writes; release failure cannot publish a
misleading restored receipt. The failed live-1 namespace remains unchanged.

All83 current capture/backend/protocol tests,29 predecessor regressions and nine
strict-parser groups pass. Actual mocked Session/IntervalBackend tests include
original startup changing NVS and forbid further reads after release. All27
source pins remained stable during the matrix; exact candidate/recovery artifacts
were reverified without rebuilding. Independent review identified and resolved
closed-before-release recovery and cleanup-before-journal-validation cases.
See [correction and limits](testing/OT-236-NVS-INTERVAL-CORRECTION-2026-09-15.md)
and [host proof](../tests/benchmarks/crypto/OT-236-NVS-INTERVAL-HOST-2026-09-15.json).
A replacement physical caller remains to be integrated/reviewed; no device,
phone, RF or remote action occurred. Local/uncommitted; no V1/website change.

### OT-236 Integrate and freeze the corrected physical caller

The new private caller integrates the actual revision2 Session/IntervalBackend,
static-only admission, fresh baseline binding and pre-admission original release.
A caller-owned authority wrapper verifies baseline files at every authority
check without modifying the tested gate. Recovery validates the journal against
proof-bound baseline digests before device selection; post-release checks read
state records without reopening originals. A terminal failure marker prevents a
partially saved complete preflight from authorizing a released interval.

All14 caller tests and offline no-argument validation pass, including actual
mocked capture/audit/recovery and failed B admission cleanup. All27 host-source
pins are unchanged; exact caller/manifest/package hashes are frozen. No physical
preflight, grant, baseline, candidate journal or device access occurred. The
failed live1 files remain untouched. See [scope and approval boundary](testing/OT-236-INTERVAL-CALLER-2026-09-15.md)
and [host proof](../tests/benchmarks/crypto/OT-236-INTERVAL-CALLER-HOST-2026-09-15.json).
One freshly authorized no-RF trial is the next gate. Local/uncommitted; no V1 or
public website change. No core/firmware edits, rebuild or remote operation.

### OT-236 Execute the corrected interval trial and isolate capture failure

Fresh physical preflight passed on both Heltecs. A candidate write/readback
passed; strict capture stopped with frame_malformed after1417 buffered records.
A original restoration and independent pre-release checks passed. B received no
candidate write and was independently released. Both normal Trail screens were
confirmed by the user. Grant consumed; no candidate retry or recovery attempt.

The NVS preservation correction worked for this attempt. Frame count matches the
boundary before the final Noise handshake operation if ordering was intact.
A non-yielding100-handshake burst, five-second idle watchdog and direct SDK
backtrace output support a watchdog-interference hypothesis; the rejected line
was not retained, so no watchdog event or crash is proven. Correct scheduling
outside measured intervals and add precise rejection diagnostics before another
trial. See [result and limitations](testing/OT-236-INTERVAL-TRIAL-2026-09-15.md)
and [physical proof](../tests/benchmarks/crypto/OT-236-INTERVAL-PHYSICAL-2026-09-15.json).
No phone/RF/NVS-write action, V1/website change, source edit or remote operation.
Physical custody remains open; local/uncommitted.


### OT-236 Build and freeze the scheduling successor

Added a one-tick blocking delay outside benchmark timestamps and before cold
conditioning, using an additive target over pinned historical source. Added strict
privacy-safe rejection classifications and bounded last-frame context through
restoration receipts. Revision3 isolates successor capture/journal state; consumed
revision2 files remain unchanged. Final123 host tests,9 parser groups and14 exact
caller tests pass. Two fresh builds match eight raw artifact pairs;733 library
manifest files verify. Generated-loop compiled tests exercise four cases.
Independent diagnostics/caller/build review found no blocker. The exact private
successor package and one-trial proposal are frozen; no grant or hardware action.
See [evidence and remaining physical gate](testing/OT-236-SCHEDULING-SUCCESSOR-2026-09-15.md).
The previous physical failure cause remains unproven. No V1/website credit or
publication; local/uncommitted. Fresh successor physical authorization remains.


### OT-236 Pass both physical captures with the scheduling successor

One approved sequential scheduling-v3 trial completed both candidate readbacks
and all1621 strict records/eight operations per Heltec. Both407877-byte canonical
streams are retained privately and independently reparsed against the receipt.
Both exact originals, protected regions and fresh full-NVS baselines were verified
before release; controller exit0 and offline audit passed. No recovery attempt,
phone action, radio transmission or NVS write. Normal-screen confirmation is
pending. See [physical result and limits](testing/OT-236-SCHEDULING-TRIAL-2026-09-15.md).
The grant/namespace are consumed. This bounded capture gate passed; previous
watchdog cause remains unproven and new timing methodology stays distinct.
Product crypto admission/selection and full V1 field testing remain open. No V1
or website status change; local/uncommitted, no publication operation.

## 2026-09-14

### OT-234 Wire the bounded pair radio target

Started the additive Heltec radio target and actual channel/driver composition. The Python radio bridge arms B then A, enforces the exact profile, bounded counters/deadlines and confirmed stop, while retaining USB provisioning, full transcript comparison, physical local confirmation and both CLOSED replies. Distinct grant actions separate RF from nonradio trials; restore-only recovery cannot arm RF. Python 57 focused tests pass; actual target/driver startup validation, final matrix and fresh builds remain pending. No physical action, V1 or website credit. See [scope and mandatory preflight](testing/OT-234-PAIR-RADIO-TARGET-2026-09-14.md).

Final software validation passes 987 C++ groups, 26 scalar controls and 60 Python tests, including two generator tests/eight compiled cases, plus actual two-process interoperability; all 969 source pins match. Two fresh radio builds match seven raw artifact pairs; the existing USB regression build passes. Exact private physical proposal preparation is complete without enumeration, hardware access or a grant. Physical approval, RF/headroom acceptance and source publication remain pending. The reused HAL aborts on SDK GPIO/SPI errors, so those paths require external restoration rather than universal in-process CLOSED0 reporting. No V1 or website credit. See the [sanitized proof](../tests/benchmarks/crypto/OT-234-PAIR-RADIO-TARGET-HOST-2026-09-14.json).

### OT-233 Integrate independent endpoints with bounded transport

Started host-only composition of actual independent endpoints with RadioTransport and the experimental probe codec. Frames remain at most 154 bytes without fragmentation; routing IDs do not confer authority. Additive endpoint polling bounds silent loss through existing trusted role/Ready/time guards. Duplicate/order/malformed/short-send/error paths fail closed without retry or membership/traffic APIs. 39 focused actual transport groups and independent review pass. Final validation passes 896 C++ groups, 26 scalar controls, 47 Python tests and actual two-process interoperability; 954 source pins reverify. Both fresh existing-target regression builds match all seven raw artifact pairs. The regression image is distinct from the OT-232 physically accepted image; raw-byte and diff checks pass. The transport cannot cancel already queued public handshake frames; no drain is claimed. Target wiring and physical radio are later gates. No V1 or website change. See [scope and preflight](testing/OT-233-INDEPENDENT-TRANSPORT-2026-09-14.md).

### OT-232 Bound pair startup framing

Prepared the next bounded correction after both OT-231 roles reported stage 19/error 15 before HELLO. The proposal quarantines at most 4096 startup bytes, recognizes DIAG/HELLO only before transition, and sends one guarded LF per fresh host lease; strict post-HELLO behavior remains unchanged. Software application follows verified OT-231 closure. Final validation passes 857 C++ groups including 30 actual-startup cases, 26 scalar controls, 47 Python tests and actual two-process crypto interoperability, with matching source pins. Both fresh builds and isolated preparation pass without hardware access, enumeration or grant issuance. Independent preparation audit passes; independent raw-byte comparison confirms all seven artifact pairs match. Software preparation is complete; physical execution remains pending fresh exact-image authorization. No physical resolution, new hardware authority, V1 or website credit. See [scope](testing/OT-232-PAIR-STARTUP-FRAMING-2026-09-14.md).

Later, one newly authorized OT-232 attempt returned healthy diagnostics from both roles, reached matching full transcripts and reported local confirmation B then A. The user confirmed matching OLED codes and about one-second BOOT holds/releases on both devices. Both session CLOSE replies and passive closure completed; the journal records local_confirmed. Both originals passed controller readback/restoration and reset; custody closed, exit 0, local_confirmed, one candidate attempt and zero recoveries. Independent evidence audit passes all ten capture hashes, authority/source pins and closed custody; original-screen user confirmation remains pending. The earlier startup refusal did not recur in this single trial. This establishes USB evaluation handshake/local decisions, not radio, phone, product membership or V1 acceptance.

### OT-231 Expose bounded pair startup diagnostics

Started the bounded diagnostic correction after OT-230 refused on both devices before comparison. Fixed stage/error OLED and DIAG evidence, host collection from both roles before provisioning, and SDK-fault tests of actual `app_main.cpp` address the missing startup observation boundary. The fresh 852-group compiled matrix includes 25 actual-startup cases and passes with 26 scalar controls. Final 45 Python tests and actual two-process crypto interoperability pass; a final Python-only cleanup guard was validated without changing compiled matrix inputs. Both fresh builds match all seven artifact pairs, and isolated controller preparation passes without hardware access, enumeration or grant issuance. Software preparation is complete; physical execution remains pending fresh exact-image authorization. The physical root cause is unknown, historical executed evidence is preserved, and no additional hardware authority, V1 credit or website change is created. See [scope and mandatory preflight](testing/OT-231-PAIR-STARTUP-DIAGNOSTICS-2026-09-14.md).

Later, one OT-231 physical diagnostic attempt reported stage 19/error 15/cleanup 1 from both roles, matching user-observed OLED S19 E15. The first board was observed before bridge open while the second was being written; the second board was later reported to match. This identifies invalid USB input in the normal application loop before HELLO, with earlier checked initialization complete; exact byte/emitter unknown. Original restoration and independent audit pass all ten span hashes; both original resets are verified and custody is closed. The controller exited 0 with restored=true, observation trial_failed, one candidate attempt and zero recovery attempts. Executed evidence is preserved; no retry or physical correction is claimed.

### OT-230 Prepare the two-device USB confirmation milestone

Added a target with one independent endpoint per device, trusted USB evaluation provisioning, exact three-message relay, OLED transcript comparison and local GPIO0 confirmation. Initial validation passes 48 C++ groups, 9 bridge tests with separate-process real-crypto interoperability and 17 custody coordinator tests. Two fresh builds of the 459,296-byte candidate match all seven artifact pairs; final admission/matrix and physical trial/restoration remain pending. This entry records preparation only: no hardware execution, LoRa/phone acceptance, product membership, V1 credit or website change. OT-229 and OT-230 remain one combined publication-pending batch. See [evidence and planned local actions](testing/OT-230-TWO-DEVICE-BENCH-2026-09-14.md).

Later on 2026-09-14, final admission and the fresh 827-group matrix, 26 scalar controls and 40 Python tests passed. One physical trial then failed before comparison: both actual OLEDs showed `ROLE ? / REFUSED`; the bridge failed and no human confirmation was requested or reached. `ROLE ?` identifies no specific startup or INIT boundary, and the cause remains unknown. The grant is consumed; no retry occurred. Both original applications/full NVS and protected spans passed readback verification, both original resets are verified, and custody is closed. The controller exited 0 with observation `trial_failed`, one candidate attempt and zero recovery attempts; original phone Ready/running UI was not independently observed. The host proof missed actual target startup integration. The next correction is fixed stage/error DIAG and actual `app_main.cpp` SDK-fault tests before another flash. No V1 or website credit; combined publication remains pending.

### OT-229 Integrate independent invitations into endpoints

Bound v2 admission through additive real session, local confirmation owner and endpoint layers. Independent boot generations and clocks now complete endpoint handshake and separate local confirmations. 50 new groups and the fresh 779-group matrix plus 26 controls pass; frozen predecessors remain unchanged. No hardware, V1 credit or website change. See [evidence](testing/OT-229-INDEPENDENT-ENDPOINT-INTEGRATION-2026-09-14.md).

### OT-228 Authenticate independent boot and clock windows

Added version-2 signed invitation and durable one-use role admission. Different local boot generations/clocks produce the same authenticated Noise prologue. 93 new groups and the fresh 729-group affected matrix plus 26 scalar controls pass. Frozen v1 sources remain unchanged; endpoint binding and physical provisioning remain open. No V1 credit or public website change. See [evidence](testing/OT-228-INDEPENDENT-INVITATIONS-2026-09-14.md).

### OT-227 Separate the handshake endpoints

Added a target-neutral endpoint owning local session, boot/role authority and confirmation state. Two independent host endpoints exchange actual cryptographic handshake frames; one local confirmation never confirms the other side.38 focused groups and the fresh636-group security matrix plus26 scalar controls pass. Existing synthetic firmware/backend remains unchanged. The shared invitation boot/time contract remains an explicit real-device integration gate; no radio, target-image, V1 credit or website change. See [evidence](testing/OT-227-INDEPENDENT-HANDSHAKE-ENDPOINTS-2026-09-14.md).

### OT-226 Complete the post-confirmation stack measurement

Reused the exact OT-225 firmware and corrected host reporting window in one newly approved role-A trial. Protected Ready, actual local confirmation and both passive capture windows completed. BLE-task minimum-free stack was 6060 bytes at startup and 3980 bytes after confirmation; the retained windows contained no overflow or reset markers. Full original application/NVS and protected regions were independently verified, original reset completed, custody closed and the unchanged phone/data/bond automatically recovered protected Ready. This closes the bounded stack-correction case; remote membership, radio and broader lifecycle/security gates remain open. No V1 or public website status changed. See [evidence](testing/OT-226-POST-CONFIRMATION-STACK-2026-09-14.md).

### OT-225 Correct and instrument the Bluetooth task stack

Increased only the evaluation NimBLE host stack from 4096 to 8192 bytes and added safe owner-sampled task headroom in the app heartbeat. Observer, target, runtime guard and ordering checks pass, as do 84 operator tests. Two fresh evaluation builds match seven artifact pairs and the ordinary control passes. The combined diagnostic operator can capture before and after Ready/confirmation without an intervening reset. The approved exact-image attempt reached protected Ready and displayed successful local confirmation; startup BLE-task headroom was 5916 bytes. The host recorder timed out before the late attestation and final passive capture. Its reporting budget is now a fixed 180 seconds after Ready, independent of the unchanged device offer expiry; 17 operator and 29 transport tests pass after correction. Full originals and same-session protected Ready were restored, and custody closed. Post-confirmation headroom and a complete combined recorder pass remain open. No V1 or website status changed. See [correction and procedure](testing/OT-225-BLE-STACK-CORRECTION-2026-09-14.md).

### OT-224 Identify the Bluetooth task stack overflow

The improved collector retained an actual `ot_ble_host` stack overflow and backtrace immediately before software CPU reset. The exact firmware-matched ELF resolves the FreeRTOS overflow handler. The full overflowing call chain remains unknown because the backtrace is corrupted. All original regions were independently restored and verified; custody closed, and the same phone/app/bond recovered protected Ready after the validated app-process/service restart. No V1 or website status changed. See [evidence](testing/OT-224-CRASH-EVIDENCE-2026-09-14.md).

### OT-223 Reject no-reset release and complete original restoration

The approved unchanged-candidate capture returned zero bytes. Restored original bytes were verified, but the proposed no-reset path did not establish application operation. Withdrew OT-222's redundant-reset conclusion and restored the accepted hard-reset path; padded panic parsing remains. A reviewed original-only full-region verification/reset, with no flash writes or candidate retry, recovered same-session24 protected Ready. Final72 host tests passed; cause remains unknown. See [evidence](testing/OT-223-CORRECTED-CAPTURE-2026-09-14.md).

### OT-222 Prepare bounded reset-reason capture

Extended the maintained startup parser with a numeric reset reason, fixed panic/watchdog categories and receipt timing. Initial 70 affected tests passed; candidate/APK unchanged. One role-A capture observed software CPU reset0x0C; originals restored and phone session24 Ready recovered. Found and corrected redundant host reset and SDK panic-padding parser; these corrections require later physical validation. Reset caller remains unknown. See [evidence](testing/OT-222-RESET-REASON-2026-09-14.md).

## 2026-09-13

### OT-221 Prepare bounded candidate startup diagnostics

Added an opt-in sanitized startup capture to the maintained BLE trial operator, preserving its original restoration path. Existing candidate uses USB Serial/JTAG INFO logs; firmware/APK remain unchanged. Early-log uncertainty is explicit. The approved physical capture observed successful self-check/runtime startup, heartbeats, then a restart sequence. Original application/NVS and protected regions were independently verified and original reset completed; custody closed. The same phone/app/bond recovered protected Ready after app-process/service restart. Reset cause remains unknown. No V1 or website change. See [scope and validation](testing/OT-221-STARTUP-DIAGNOSTICS-2026-09-13.md).

### OT-220 Review accumulated security and BLE work for publication

Reviewed the coherent OT-200–219 snapshot and private exclusions. Preserved accepted source/report bytes through Git attributes, reverified 148 source pins/21 firmware artifacts/four APKs, and added an exact immutable-upstream-attribution exception to the publication scanner without weakening other detectors. Physical confirmation remains unproved; original restoration/Ready are accepted. Topic publication requires configured documentation and Windows host checks; observed remote outcome belongs in the workspace handoff. No V1 or website status change. See [publication review](testing/OT-220-PUBLICATION-REVIEW-2026-09-13.md).

### OT-219 Execute the bounded physical BLE confirmation attempt

Updated selected SM-N986U in place to the exact OT-216 APK; existing original connection reached Ready. Corrected a pre-custody ADB stdin collision, verified real CLI admission and passed 11 operator tests. One candidate write/readback and boot command completed, but the phone never reached a GATT profile before observation timeout. No confirmation was requested. Full original application/NVS and protected regions were independently verified, custody closed, the screen returned and the unchanged app/bond reached protected Ready. Candidate boot/BLE startup remains unproved; capture existing boot diagnostics next. No V1 credit or public website status change. See [physical evidence](testing/OT-219-BLE-PHYSICAL-TRIAL-2026-09-13.md).

### OT-218 Implement the bounded BLE confirmation trial runner

Implemented exact-span custody and real ROM transport composition, timed human observation, exact phone APK admission and independent restoration/recovery. Forty-nine focused tests and the device-free isolated runtime probe pass; existing firmware/Android pins remain unchanged. Review corrected reset-storage admission, interrupted journal/capture recovery and Ctrl+C handling. No physical execution, V1 credit or public website status change. See [evidence](testing/OT-218-BLE-TRIAL-RUNNER-2026-09-13.md).

### OT-217 Prepare the bounded physical BLE confirmation trial

OT-217 verifies 148 source pins, 21 firmware artifacts and four APKs, derives the 733184-byte application custody span, and prepares one explicit confirmation followed by restoration. Read-only ADB inspection confirms V1-Test on both phones; both installed APKs differ from OT-216 and are signing-compatible. SM-N986U/Android13 is selected; no install or board action. The existing serial runner hard-codes the shorter old range and receipt protocol, so a narrowly bound BLE execution path remains required. No physical acceptance, V1 credit or public website status change.
See [procedure and evidence](testing/OT-217-BLE-TRIAL-PREPARATION-2026-09-13.md).

### OT-216 Connect confirmation through the protected BLE evaluation lane

OT-216 connects the Android Group coordinator to the actual device confirmation owner through an explicit evaluation profile. 1,213 Android tests, 120 new C++ groups and affected regression suites pass; two fresh ESP32-S3 evaluation builds match all seven artifact pairs and the default-control build passes. Review corrected a queued-host-reset admission race; build validation corrected target selection and library dependency routing. Earlier failed/stopped attempts remain excluded from acceptance. The counterpart remains synthetic; no physical BLE, two-node acceptance, crypto selection, V1 credit or public website status change. Local/uncommitted.
See [evidence](testing/OT-216-BLE-CONFIRMATION-2026-09-13.md).

### OT-215 Add device-owned pending confirmation to the evaluation target

OT-215 adds device-owned pending confirmation to an isolated successor evaluation target. 44 real-crypto owner groups and 139 actual-target groups pass; two fresh firmware builds match all seven artifact pairs. Exact decisions invoke real durable session confirmation and independent cleanup. Transport authority, peer and human decisions remain synthetic; no BLE/two-node acceptance, crypto selection, V1 credit or public website status change. Local/uncommitted.
See [evidence](testing/OT-215-DEVICE-CONFIRMATION-2026-09-13.md).

### OT-214 Wire device-owned confirmation into the existing Group flow

OT-214 connects the existing Android Group screen through Activity, binder and service ownership to a one-use device-offer coordinator. 1164 Android tests pass with zero failures, errors or skips; all three app variants pass lint/build and the release remains unsigned. Production has no offer adapter and stays unsupported. No membership, radio, device/UI acceptance, crypto selection, V1 credit or public website status change. Local/uncommitted.
See [evidence](testing/OT-214-GROUP-CONFIRMATION-2026-09-13.md).

### OT-213 Confirm the corrected operator on the invitation candidate

OT-213 completed one approved bounded invitation-candidate attempt; audited status `pass`. Both roles accepted matching BEGIN markers and strict pass receipts for the invitation candidate through the corrected OT-212 host operator. Both original applications and full NVS were independently restored/verified and restarted. Custody is closed, grants consumed and snapshots stale. No automatic retry, radio/phone transport acceptance, crypto selection, V1 score increase or public website status change. Local/uncommitted.
See [physical evidence](testing/OT-213-DEADLINE-TRIAL-2026-09-13.md).

### OT-212 Correct host receipt deadline handling

OT-212 corrects host deadline exhaustion before a raw read, preserving the full observation window and strict receipt rejection. 335 tests in 18 suites, two isolated runtime probes and synthetic package admission passed. The OT-210 operator/runtime and OT-208 firmware remain unchanged. No hardware or publication; V1 completion and public website status are unchanged.
See [operator evidence](testing/OT-212-DEADLINE-OPERATOR-2026-09-13.md).

## 2026-09-12

### OT-211 Execute the approved invitation-candidate trial

OT-211 completed one approved bounded invitation-candidate attempt; audited status `evaluation_failed`. A: evaluation `capture_failed`; strict receipt accepted `false`; BEGIN observed `true`; matching receipt observed `true`; host read bytes `65`; capture at deadline (reported elapsed ms `30000`, clamped); inner endpoint error `endpoint_read_late`; durable stage/error `send_return/none`. B remained untouched by the candidate. Candidate-touched originals were independently restored/verified and restarted; untouched roles were guarded-released. Custody is closed, grants consumed and snapshots stale. No automatic retry, radio/phone transport acceptance, crypto selection, V1 score increase or public website status change. Local/uncommitted.
See [physical evidence](testing/OT-211-INVITATION-TRIAL-2026-09-12.md).

### OT-210 Bind the invitation target to isolated execution and restoration

OT-210 binds the exact OT-208 invitation candidate to an isolated executable operator. The affected software matrix passes 300 tests across 17 suites; two isolated runtime probes and synthetic package admission pass. Original NVS admission rejects all eight diagnostic, invitation and evaluation namespace identities. One-use observation and independent original restoration remain unchanged; frozen predecessors are preserved. Fresh exact-image physical authority/custody and the A-first confirmation remain required. Product trust/confirmation/join/rekey/reset and applicable physical/corpus gates stay open; Phase 3/selection withheld. No hardware, physical custody, V1 score increase or public website status change. Local/uncommitted.
See [operator evidence](testing/OT-210-INVITATION-OPERATOR-2026-09-12.md) and [exact validation](../tests/benchmarks/crypto/OT-210-INVITATION-OPERATOR-2026-09-12.json).

### OT-209 Inventory the exact candidate SDK composition and supplied notices

The [inventory](security/OT-209-SDK-LICENSE-INVENTORY-2026-09-12.md) binds the final
OT-208 candidate's 49 allocated archives and 362 archive members
to retained object metadata and supplied licenses/notices. Supplier/prebuilt
provenance and license limits remain explicit. This completes the bounded
inventory task without legal clearance, crypto selection or release acceptance.

### OT-208 Integrate durable invitation admission into the evaluation target

The [actual target host proof](testing/OT-208-INVITATION-TARGET-HOST-2026-09-12.md)
passes 130 groups, including isolated NVS, startup guards, retained-state refusal,
SDK faults and observed secret cleanup. Initial clean builds and final stack
configuration rebuilds retain matching 7-artifact tuples; see the
[final build report](../tests/benchmarks/crypto/OT-208-INVITATION-TARGET-BUILD-2026-09-12.json). Individual compiler stack frames do not prove
whole-call-chain or physical stack usage. The [hardware procedure](testing/OT-208-INVITATION-HARDWARE-PROCEDURE-2026-09-12.md)
requires a tested additive operator binding and fresh exact-image authority.
No hardware, publication, V1 completion or public website status change.

### OT-207 Reconcile candidate primitives and license evidence

Added10 pinned independent Ed25519 known-answer/refusal groups to the shared
crypto build. Bounded primitive mapping is reconciled before selection; existing
source/build inventories match. The linked SDK license inventory remains partial.
See [candidate evidence](security/OT-207-CANDIDATE-ADMISSION-2026-09-12.md).

### OT-206 Prove durable invitation lifecycle and session admission

Added durable boot generations, per-role consumption and a guarded wrapper around
the unchanged crypto core. Final matrix passed239 groups; ESP32-S3 compile-only
probe passed. Fault injection found and closed an unvalidated prior-slot read.
Target namespace/startup wiring and physical interruption remain untested. No
hardware, selection, score credit or website status change. See
[software proof](security/OT-206-INVITATION-LIFECYCLE-2026-09-12.md).

### OT-205 Reconcile candidate-bound security admission

Reviewed all eight OT-116 gates against the exact OT-203/204 candidate and reused
accepted evidence. Verified source/library and retained report hashes. One bounded
interoperability gate is accepted; seven remain partial. OT-206 is the first missing
software proof: role-scoped invitation consumption across reconstruction/restart.
No hardware, selection, V1 credit or website status change. See the
[assessment](security/OT-205-SECURITY-ADMISSION-2026-09-12.md).

### OT-204 Execute the approved receipt-boundary confirmation

Fresh per-role ROM/application/full-NVS/protected custody admitted the unchanged
OT-203 candidate and runtime through new one-use authority. Both nodes accepted matching BEGIN markers and strict pass receipts.
Trial status: `pass`. Original storage/protected regions were
verified and originals restarted; custody closed and grants consumed. The retained
outcome, claimed observations and restoration passed an independent read-only
audit. No retry, radio/phone operation, crypto selection, V1 credit or website
status change. See [physical evidence](testing/OT-204-RECEIPT-TRIAL-2026-09-12.md).

### OT-203 Correct retained startup output at the receipt boundary

Reproduced the 129-byte rejection with the actual writer/FIFO and host endpoint:
64 retained bytes plus the CRLF receipt. Added an exact challenge-bound BEGIN
marker and bounded preamble scanning while retaining strict receipt/trailing
checks, command count, deadline and independent restoration. Historical physical
byte contents remain unknown. Two fresh builds match all seven artifact pairs;
24 C++ groups, 21 wire fixtures, 12 boundary tests and 284 package tests pass.
The final isolated runtime passes ordinary/hostile probes and exact synthetic
package admission. Passive role matching and a concrete trial proposal are ready;
no grant, serial connection or physical trial occurred. Physical confirmation and
publication remain pending; no V1 or website status change.
See [correction and trial scope](testing/OT-203-RECEIPT-BOUNDARY-2026-09-12.md).

### OT-202 Admit and run the bounded synchronization diagnostic trial

Passive preparation verified both expected roles and the exact package. After
explicit approval, fresh ROM/application/NVS/protected custody admitted one trial.
A discarded 26 input bytes, accepted the complete command and reached send_return
without a recorded error. Host capture refused a 129-byte oversized read after
397 ms; no strict receipt was accepted. A's originals/protected regions restored
and verified, original reset confirmed; B was unflashed and guarded-released.
Independent custody and outcome audit passed; both locks cleared, grants consumed,
snapshots stale. No retry, security pass, V1 credit or website status change.
See [physical evidence](testing/OT-202-SYNC-TRIAL-2026-09-12.md) and the retained
[admission checkpoint](testing/OT-202-SYNC-ADMISSION-2026-09-12.md).

### OT-201 Bind synchronization diagnostics to executable observation and recovery

Added the exact-image operator/runtime package with distinct authority schemas,
one durable child observation claim and independent original restoration. The
complete affected matrix passes 280 tests, including 17 composed workflows with
actual candidate bytes and seven isolated launcher tests. The final runtime passes
ordinary and hostile parent/child probes; its inventory and synthetic package
admission are verified. All prior policy modules and firmware inputs remain intact.
See [operator package evidence](testing/OT-201-SYNC-OPERATOR-2026-09-12.md).

No hardware or external operation occurred. Fresh physical custody and one-use
admission remain open; the prior input cause remains unknown. Implementation is
local/uncommitted, with publication pending and no V1 or website status change.

### OT-200 Integrate bounded input synchronization and durable reasons

Added a separate diagnostic target that preserves the strict command and receipt
while bounding discarded input. One CRC-protected detail record stores exact
discard counts, first rejected-frame and terminal reasons before stage advancement.
Image-selected readback distinguishes incomplete persistence and rejects
inconsistent cross-field combinations. First-clock regression is indeterminate.

The complete affected host matrix passes, including 1,435 C++/Python wire cases,
91 actual-app/console scenarios and 32 strict capture checks. Two final fresh
firmware builds match all seven artifact pairs; prior source pins remain intact.
Sandbox toolchain access and two new harness setup errors were corrected, with
earlier evidence retained. Final review's codec consistency correction is included
in the accepted source and build hashes. See
[software evidence](testing/OT-200-INPUT-SYNC-2026-09-12.md).

No hardware or external operation occurred. The historical physical cause remains
unknown. A new executable observation/restoration package must bind this image
before separately authorized fresh physical admission. Work is local and
uncommitted; no V1 credit or public website capability change.

## 2026-09-11

### OT-199 Verify fresh input-trial backups and release originals

OT-198 publication and required checks are complete. Revalidated its exact image,
build sources and runtime, then captured and verified fresh originals for both
Heltecs. Both passed diagnostic-namespace absence and typed held-package admission.
Automatic approval review rejected the new firmware/NVS trial before process
creation because explicit approval for this exact image remained required.

No candidate was flashed and no execution grant or journal was created. Guarded
original-region readback and reset passed for both roles; both locks are absent.
Capture/release grants are consumed and released snapshots are now stale. The
trial remains blocked awaiting exact-scope approval and new backup custody.
No policy result, refusal reason, timing acceptance, V1 credit or public website
capability change. See [preflight evidence](testing/OT-199-INPUT-TRIAL-2026-09-11.md).

#### Resumed exact-image trial

Explicit approval for the exact OT-198 trial was accepted before fresh backup
capture. The first actual trial wrote and verified A's candidate; its stored
reason is `input_result / invalid_length`. The host accepted 63 command bytes
but read zero bytes in 104 reads over 30 seconds. Exact original application and
full NVS restoration, protected readbacks and restart passed. B was not flashed
and passed guarded original readback/reset. Capture custody was independently
verified; all issued grants are consumed and no active attempt remains.

Host and firmware source both specify 63 raw bytes including LF. The marker
establishes an unexpected accumulated length at LF, not the cause or exact count.
Host reset-return-to-RUN was 42 ms; this is not actual device boot time. Next
investigate startup readiness and receiver framing together. No policy pass,
V1 credit or public website capability change. See the resumed section of the
[trial report](testing/OT-199-INPUT-TRIAL-2026-09-11.md).

### OT-198 Distinguish input refusal branches and host lifecycle timing

Added a separate diagnostic image with one compact stage record and exact input
refusal reasons. Original parser states, receipts and SDK callback order remain
unchanged; bounded host timing reports reset-return/open/RUN-intent boundaries,
not the actual device boot time. Focused suites and two warning-free matching
builds pass, including seven identical artifact pairs and 41 source pins.

Composed operator checks, nine isolated-dispatch paths and ordinary/hostile
runtime probes pass. Actual-image composition used synthetic devices; retained
original-file admission is offline and does not establish fresh custody. Required
full GitHub CI and publication remain pending. No hardware, physical-cause conclusion,
policy acceptance, V1 credit or website capability change. See
[input diagnostic evidence](testing/OT-198-INPUT-DIAGNOSTICS-2026-09-11.md).

### OT-197 Run the controlled durable-stage bench trial

Fresh backups and diagnostic-namespace absence passed for both retained boards.
One nonradio trial on A received zero bytes in 104 reads over 30 seconds; the
separate captured stage was `input_result / input_refused`, before evaluation.
Exact original application/full NVS restoration, protected-region readback and
reset passed for A. B remained unflashed and passed guarded readback/reset.
Private capture custody was independently checked; no active attempt remains.

The marker narrows the failed path without choosing timeout, parser or console
fault as its cause. Next combine bounded refusal reasons and boot-to-command
timing with actual-source tests and a pinned diagnostic build. No policy pass,
V1 credit or website capability change. See
[trial evidence](testing/OT-197-STAGE-TRIAL-2026-09-11.md).

### OT-196 Assemble the executable stage diagnostic and recovery package

Added an isolated successor that binds the OT-195 image, complete source/runtime
closure, fresh original custody, distinct one-use authority and durable observation
to verified restoration. Composed tests cover interruptions, uncertain serial/reset
state, failed diagnostic capture, untouched-role release and actual parent/ROM-child
dispatch. The full host matrix and ordinary/hostile runtime probes pass; accepted
firmware sources and both complete build tuples remain exact.

The software package is ready for fresh physical admission. Earlier snapshots
remain stale and grants consumed. No device action, security pass, physical-cause
conclusion, V1 credit or public website capability change. See
[operator evidence](testing/OT-196-STAGE-OPERATOR-2026-09-11.md).

### OT-195 Prepare durable stage diagnostics and readback

Added a separately named nonradio target with an eight-byte NVS stage record,
independent of console health, plus a strict readback/freshness decoder and
restoration observation seam. Validation passes 25 actual-source lifecycle
groups, 21 decoder tests and 15 restoration tests, including actual console-send
faults and C++ record bytes passed through the real decoder. The complete host
matrix and two initially absent matching ESP32 builds pass; original OT-187
source pins remain unchanged.

Stored markers are not policy receipts and do not prove writer acknowledgment,
physical root cause or USB delivery. Next bind a fresh executable operator and
recovery package; the existing operator and consumed grants cannot execute this
image. No hardware, security acceptance, V1 credit or website capability change.
See [stage diagnostic evidence](testing/OT-195-DURABLE-STAGE-DIAGNOSTICS-2026-09-11.md).

### OT-194 Diagnose the actual policy application and console lifecycle

Added 22 application lifecycle groups, including three linked to the actual
console, 12 console fault groups and four strict receipt rejection crosschecks.
The unchanged application, control, persistence and policy session execute with
real scalar crypto and simulated device services. Controlled failures distinguish
silent startup/input exits, cleanup and receipt output failure. All 33 frozen
OT-187 source pins remain exact; the retained build audit found no selected
startup/configuration contradiction.

The complete host matrix and 13 simulator UI checks passed under the normal
Windows user. An initial sandbox DPAPI failure was isolated with the unchanged
15-group suite; no test was disabled. The first CI run exposed a retained-source
cache dependency; fresh pinned acquisition, 12 admission checks and actual alternate
compiler validation correct that setup without changing the target. See
[lifecycle evidence](testing/OT-194-POLICY-LIFECYCLE-2026-09-11.md).
Next prepare a separately validated stage-diagnostic target and bounded observation
contract. No device operation, physical-cause conclusion, security pass, V1 credit
or website capability change.

### OT-193 Complete the controlled diagnostic trial and restore originals

Fresh backups passed on both roles. An initial launch refusal caught four
reviewer-generated cache files outside the runtime manifest; exact reconciliation
preceded the sole actual trial. A's transport accepted 63 command bytes, but
94 reads received zero bytes over 30 seconds. Capture timed out; confirmed close
preceded verified original application/full-NVS restoration and reset. B was
never flashed and passed guarded original readback/reset. No active locks remain;
resets invalidate snapshot freshness.

See [diagnostic trial evidence](testing/OT-193-DIAGNOSTIC-TRIAL-2026-09-11.md).
Next test the actual-source console/startup/input lifecycle. The physical cause
remains unknown; no security pass, V1 credit or website status change.

## 2026-09-10

### OT-192 Add bounded receipt diagnostics to execution and backup handoff

Added a passive diagnostic observer around the frozen endpoint and integrated its
sanitized result into isolated execution and backup handoff. Thirty-two differential
and eight actual composition tests pass, including restoration after failed
capture, unchanged operation status and diagnostic failure containment. Matching
receipt bytes observed do not establish receipt acceptance or security success.

See [diagnostic evidence](testing/OT-192-RECEIPT-DIAGNOSTICS-2026-09-10.md).
The full host matrix and successor runtime probes pass. No hardware
attempt, grant, physical root-cause conclusion, V1 credit or website status change.

### OT-191 Correct backup launch and complete the bounded preflight trial

Fixed backup child launch after proving the initial attempts performed no serial
I/O. Renewed backups passed on both roles. Role A's candidate verified and reset,
but no solicited receipt was accepted. Its full original application/NVS restored
and verified before reset. Role B was never flashed and passed guarded original
readback/reset. No active locks remain; snapshots are stale after those resets.

See [launch correction and physical outcome](testing/OT-191-BACKUP-LAUNCH-2026-09-10.md).
The complete host matrix passed; receipt diagnosis remains open. This is not a security
pass; no V1 completion credit or public website status change.

### OT-190 Compose initial backup custody, handoff and reset-only release

Added the initial backup controller and isolated operator integration together.
Read/reset-only authority binds expected originals; complete private snapshots,
durable interruption records and finite held-ROM custody govern a one-use
execution handoff. Reset invalidates prior NVS freshness. Guarded release handles
untouched devices and verified no-write trial interruptions without inventing
candidate/restore events. Simulated composition and isolated runtime probes pass.

See [backup custody and validation](testing/OT-190-BACKUP-CUSTODY-2026-09-10.md).
No device I/O, live snapshot, current physical grant or website change; no V1 credit.

### OT-189 Verify isolated operator runtime and prepare physical trial scope

Assembled a private runtime with exact interpreter/startup files, 18 dependency
distributions and the frozen capture/recovery code. External checks precede Python
startup; parent and child probes verify permitted imports and reject inherited
startup injection. ROM child admission independently checks journal phase, spans
and write payloads. Host tests include a harmless native startup sentinel.

See [runtime verification and physical preflight scope](testing/OT-189-OPERATOR-RUNTIME-PREFLIGHT-2026-09-10.md).
The first-backup read/reset controller and live original custody remain open.
No devices, grants, live snapshots or website were changed; no V1 score credit.

### OT-188 Prepare executable security capture and full-storage recovery

Added the one-use capture/recovery composition with exact source, image and role
binding, guarded serial capture, durable interruption barriers and whole-span
original application/NVS restoration. Adversarial host tests cover wrong authority,
partial writes, missing candidate files, corrupt journals, uncertain serial leases
and unsafe stale-state recovery. The frozen OT-187 firmware builds are reused.

See [validation and remaining physical gates](testing/OT-188-SECURITY-CAPTURE-RECOVERY-2026-09-10.md).
No device was read, reset or flashed; no live snapshot or physical grant was created.
Runtime/import verification and exact live preflight remain before a physical trial.
V1 completion and public website capabilities are unchanged.

### OT-187 Bind security policy and prepare solicited evaluation capture

The additive same-chip evaluation now binds signed invitations, transcript
confirmation, real Noise, durable transmit counters and authenticated receive
replay admission. Fresh-only startup rejects retained or inconsistent state; logical
retirement wipes session keys. Actual-source tests and two matching ESP32 builds
pass. The solicited command/receipt and host capture helper are tested; full NVS
preservation and restoration are required for any later hardware attempt.

The initial direct syscall override caused duplicate definitions; the final
target uses an audited linker wrapper with normal SDK VFS configuration. Failed
build attempts remain unadmitted. See [consolidated evidence](testing/OT-187-SECURITY-POLICY-EVALUATION-2026-09-10.md).
No physical execution, product provisioning, same-key resume, full rekey or
phone-to-phone LoRa acceptance is added. V1 completion and public website
capabilities remain unchanged.

### OT-186 Audit progress history and correct task ownership

Reviewed the full log against registered tasks and linked evidence. Recent
repository work is now OT-181; successor radio diagnostics and receipt recovery
are OT-182; corrected mbedTLS measurements are OT-183; crypto admission evidence
is OT-184; and the composed security evaluation is OT-185. OT-163 retains its
original August 28 one-attempt scope. Original evidence filenames and embedded
identifiers remain unchanged so their hashes and historical references stay valid.

Separated the accumulated September 8 updates into individual headings, restored
98 older headings to their existing task IDs and two omitted task registrations,
and checked dates, links and prior results. Older general or combined headings
remain unchanged where a single task assignment is not supported.
Task numbers identify registered work, not individual runs: further updates may
reuse an ID only within that task's scope. Documentation validation now rejects
unregistered IDs, missing progress links and out-of-order dates. No engineering
result, device state, V1 completion or website capability changes.

### OT-185 Compose security evaluation and complete matched resource controls

Two fresh ESP32 evaluation builds pass with real Noise, guarded entropy and NVS
counter reservation. Actual-source tests cover peer authentication, refusal,
entropy lifecycle and persistence failures. Libsodium and corrected Monocypher
matched controls now reproduce with exact harness accounting. The target remains
local evaluation only; invitation/replay lifecycle and physical gates remain open.
See [the consolidated evidence](testing/OT-163-SECURITY-EVALUATION-2026-09-10.md).
No hardware action, website capability change or completion credit is added.

### OT-184 Consolidate resource admission, independent Noise and entropy lifecycle proofs

Corrected mbedTLS matched controls reproduce and pass signed-delta accounting.
Independent real-primitive Noise vectors pass and expose a nonnull API issue,
fixed in a narrowly scoped additive adapter successor. The new entropy lifecycle
guard passes actual-adapter concurrency/refusal tests. Historical capture custody
remains explicitly open after a broader scoped hash audit. Current status and
execution order now link the consolidated result instead of retelling each earlier
benchmark step. See [the batch evidence](security/CRYPTO_ADMISSION_BATCH_2026-09-10.md).
No hardware, publication, website capability change or completion credit is added.

### OT-183 Complete corrected mbedTLS comparison on both devices

Both physical devices passed all five comparison operations with 1,015 validated
frames each. Distinct original firmware and protected regions passed restoration
and independent postchecks. Retained canonical transcripts reparse exactly to
the accepted results. See [the comparison outcome](testing/OT-163-MBEDTLS-COMPARISON-2026-09-10.md).
No radio transmission, production crypto selection or completion credit is claimed.

### OT-183 Corrected comparison runner and parallel security preparation

Verified the retained corrected firmware, prepared separate per-device restoration
and private validated-transcript retention, and reviewed resource/custody limits.
Existing security suites passed 27 host groups while exposing the remaining
independent-crypto and target-evidence boundaries. See
[comparison preparation](testing/OT-163-COMPARISON-PREPARATION-2026-09-10.md).
No hardware execution, selection or completion credit is claimed.

### OT-184 Consolidated crypto corpus and integration review

Reconciled the successful radio trial with the retained comparison corpus.
Libsodium remains recommended; incomplete comparison/resource/custody and
security gates still prevent final selection. Grouped the remaining work in
[the selection review](security/CRYPTO_SELECTION_REVIEW_2026-09-10.md) and linked plan.

### OT-182 Complete receipt-console hardware trial and restoration

The full two-cycle benchmark passed: 14 frames, four successful final handshakes,
two intentional timeout/retry cases and zero reported loss or duplicates. Both
original images and protected regions passed independent restoration/readback
and reset checks. See [the measured outcome](testing/OT-163-RECEIPT-CONSOLE-RUN-2026-09-10.md).

### OT-182 Receipt-console physical preflight

Both roles passed fresh identity, original firmware/tail and protected-region
readbacks, then guarded resets. All region hashes match the prior baseline. No
candidate write or radio execution occurred; see [preflight evidence](testing/OT-163-RECEIPT-CONSOLE-PREFLIGHT-2026-09-10.md).

### OT-182 Consolidated bounded receipts and hardware test package

Combined fixed-storage receipt formatting, absolute FIFO deadlines and early
startup quarantine in an additive benchmark target. Composed handler, binding
and execution-package tests cover failure containment and both restorations.
The linked startup and logging audit closes the two prior software gates for
this candidate; fresh physical preflight and authority remain separate. See
[the batch evidence](testing/OT-163-BOUNDED-RECEIPT-BATCH-2026-09-10.md).

### OT-182 USB console adapter and guarded benchmark candidate

Added a separate benchmark target with FIFO/ZLP submission and terminal-fault
radio guards. Register-model and actual generated-handler tests cover packet
handoff and failed receipts. Upstream logging locks and ROM startup ownership
still prevent hardware-readiness acceptance. See
[the integration evidence](testing/OT-163-CONSOLE-INTEGRATION-2026-09-10.md).

### OT-182 Host-only bounded console writer evaluation

Evaluated a target-neutral writer with one deadline, finite attempts, explicit
logical/FIFO byte counts and latched failures. Twenty-one compiled host cases pass.
SDK inspection identifies ROM retry-contract, driver ownership/budget and
64-byte terminal-packet constraints for later integration. No target installs
the candidate and no firmware build or hardware correction is claimed. See
[the evaluation](testing/OT-163-BOUNDED-CONSOLE-EVALUATION-2026-09-10.md).

## 2026-09-09

### OT-182 Actual-source console error-reporting probe

Compiled the pinned upstream console functions and injected ROM-output failures.
Valid writes still reported their requested length. Exact source/configuration
and live-versus-discarded map admission distinguish this simple-stdio result
from unlinked VFS behavior. Twelve focused groups, including seven compiled behavior cases, pass. This is host
simulation only; no physical cause, firmware correction, hardware action or
new authority is established. See [the probe evidence](testing/OT-163-CONSOLE-SOURCE-PROBE-2026-09-09.md).

### OT-182 Observation attempt completes baseline then stops before retry transmission

Physical attempt 4 completed baseline m1/m2/m3 TX_DONE and accepted peer RX,
with END completion on both nodes. After both accepted forced-retry preparation,
Node B timed out on its initial RX_START before any retry transmission. The
observer retained 20 empty reads and zero returned, parsed or pending bytes;
this narrows the receipt boundary without proving device log delivery or root cause.
Both original applications and protected regions passed independent readback
and guarded resets. The one-use grant is consumed. Next is a bounded host/source
probe of console delivery at the immediate PREPARED-to-RX_START log boundary, not another hardware
attempt. No complete benchmark, V1 credit or website change is admitted. See
[the outcome](testing/OT-163-OBSERVATION-RUN-2026-09-09.md).

### OT-182 Exact observation binding and independent preflight preparation

Prepared the exact 42-source/three-image observation binding and isolated
attempt-4 caller. Twenty private bridge and ten read/reset preflight test groups
pass, including fresh-process raw-source bootstrap, non-reuse, restore-image
validation and independent cleanup despite diagnostic/persistence failure.
Both roles passed exact original/application-tail and protected-region reads,
with guarded reset on each. All region descriptors match the prior preflight.
No execution grant is issued; the attempt-4 execution namespace remains unused.
Firmware and all 42 source bytes are unchanged from the accepted observer gate;
the full host matrix and CI from PR #14 are reused. Next is one fresh bound
benchmark after publication and immediate hardware rechecks. V1 completion and
website status are unchanged. See [preflight evidence](testing/OT-163-OBSERVATION-PREFLIGHT-2026-09-09.md).

### OT-182 Bounded receipt-byte observation successor

Reproduced the completion-receipt ambiguity with exact generated format and
synthetic identifiers: all 318 two-fragment splits pass, while all 319 proper
prefixes time out with both checkpoints and zero parser misses. The new host-only
observer retains bounded read/byte/pending-state metadata before buffer clearing,
without changing deadlines or parser results. Twelve endpoint and eight composed
groups pass; the required full host matrix gates publication.
Its guarded 42-source session preserves all 40 frozen inputs and independent
recovery. No new grant or hardware action occurred. Next is fresh exact
source/image-bound preflight after publication checks. Physical cause, complete
radio measurements and product messaging remain unproved; V1 and website status
are unchanged. See [the evidence](testing/OT-163-RECEIPT-OBSERVATION-2026-09-09.md).

### OT-182 Contained firmware tested on both nodes and restored

Integrated the exact 40-source/three-image execution and recovery binding after
11 composed host groups, 18 private bridge groups and the complete host matrix
passed. The bounded physical attempt reached m3, where transmit and receive-rearm
both reported success but TX_DONE still timed out. This narrows the investigation
to the completion-receipt path without establishing its root cause. Both original
applications and protected flash regions passed independent restoration/readback
checks and resets. The grant is consumed; next is bounded host investigation of
receipt emission/delivery and incomplete bytes. V1 and website status are unchanged.
See [the evidence](testing/OT-163-CONTAINED-EXECUTION-2026-09-09.md).

### OT-182 Bounded radio driver and diagnostic firmware candidate

Consolidated the TX BUSY deadline, firmware error containment, strict return
checkpoints and diagnostic retention across host reconnect/cleanup. Parallel
review caught and corrected a receive-admission race and receive-rearm timeout
handling. Twenty-one focused test groups pass, including actual generated C++
behavior and real-byte 14-frame/736-byte simulation. Two clean firmware builds
are identical; the 297,792-byte candidate has not been installed. The exact
image/runtime/recovery execution binding is next. Physical root cause, complete
radio measurements and product messaging remain unproved; V1 and website status
are unchanged. See [the evidence](testing/OT-163-RADIO-CONTAINMENT-2026-09-09.md).

### OT-182 Diagnostic execution evidence reconciled for publication

Verified the reconciled source snapshots against all 26 and 27 bound files and
both physical execution records. Attempt 2 accepted the `m3` transmission-start
receipt but no valid completion receipt within five seconds; this does not prove
whether RF transmission finished. Its retained machine evidence now records the
exact stage, safe transport events and both independent application/protected-
region postchecks. Both grants remain consumed. No hardware was accessed during
this reconciliation; V1 completion and website status remain unchanged.

An actual-method RadioLib host experiment reproduced an unbounded BUSY wait
before the transmit timer starts. Timeout and healthy controls passed. This
proves a driver fault-containment gap, not the cause of the physical abort. The
reproducer and exact source/method hashes are recorded in the instrumented-run
evidence; no firmware changed.

## 2026-09-08

### OT-181 Repository presentation and contributor organization

The front page now introduces Trail and routes readers to setup, current status,
and contribution guidance. Duplicated dated reports have moved out of the entry
pages into indexed historical snapshots; all backlog task rows are preserved.
Current documentation roles are defined in the agent and contributor guides.

Community and iPhone contributor guides, conduct guidance, issue forms, a pull
request template and ownership routing provide clear starting points. GitHub
Discussions is enabled. No outreach or discussion announcement was posted.
Documentation CI checks entry-page structure, relative file links and individual
OT headings under one date per day. Older historical headings remain archival.
The stale host privacy test now checks the actual permitted preference store and
keys instead of counting type-name occurrences, including comments. Its 23
admission groups pass. Documentation fixtures (13), future-concept groups (10),
raw-byte inputs (291), scope groups (16), publication scan and preservation of
all 327 backlog rows pass locally. This changes no firmware, Android behavior,
V1 milestone score or website status.

### OT-182 Fragmented restart receipts reproduced and corrected in host successor

The benchmark transport drops a valid restart receipt when a serial timeout
splits it across reads. The new bounded stream endpoint addresses that host
defect while preserving the frozen benchmark and consumed authority. This does
not establish the old hardware root cause or enable product messaging.

Both current recovery image files match their recorded hashes, but a later
hardware bundle must bind a different restoration image to each role. Devices
and phones remain untouched. Validation and the exact successor boundary are
recorded in [restart receipt evidence](../docs/testing/OT-163-RECEIPT-STREAM-2026-09-08.md). V1 scores and website status are unchanged.

### OT-182 Compose restart recovery and independent restoration

The subsequent host composition now validates both startup contracts before
restart, reopens fresh buffered handles, and carries separate A/B restoration
images through exact grants, preflight, journal and cleanup. Real-byte tests
also exposed and corrected receipt-type incompatibility and rejection of the
firmware's three SHA-256 field names. Nonconsecutive handle reuse is rejected.

All 86 focused transport/runner/recovery cases pass, including eight composed
byte-path cases and eighteen per-role recovery cases. The integrated simulation
passes the unchanged 14-frame result validator and restores both distinct
images. The 291-input byte audit, 16 scope groups, 13 documentation tests and
publication scan pass. No hardware or result admission is implied. The next
gate is the exact executable bundle and concrete role/installed-byte preflight;
see [successor composition evidence](testing/OT-163-SUCCESSOR-COMPOSITION-2026-09-08.md).


### OT-182 Bind concrete device roles and recovery

The concrete role-checking backend now preserves independent recovery, refuses
unverified-write resets, and keeps uncertain serial handles leased. The complete
11-file source snapshot and three image hashes are checked; new checkout rules
prevent Windows line-ending drift. Two USB candidates were passively observed,
without opening ports or resetting devices. All 116 focused host cases pass. See
[device binding evidence](testing/OT-163-DEVICE-BINDING-2026-09-08.md).


### OT-182 Complete original-image physical preflight

Live preflight now passes on both boards: exact ROM identity, 16 MB flash, Trail
partition/factory boot selection, installed image plus erased sector tail, and
separate recovery paths. Both exit-reset commands succeeded. The private adapter
handles esptool's two agreeing identity lines; eight offline tests cover parsing
and cleanup. No firmware writes, radio result, phone changes or V1 score increase.
See [live preflight evidence](testing/OT-163-LIVE-PREFLIGHT-2026-09-08.md).

### OT-182 Request fresh readiness after serial open

The serial-open review found that Windows pyserial clears queued startup bytes.
A separate firmware query and buffered runtime now obtain fresh readiness after
each open, while preserving the original benchmark and frozen artifacts. The
actual handler and byte-level composition pass 26 new tests, including startup
purges, fresh handles and unchanged simulated 14-frame/736-byte results. Build,
validation and the remaining execution binding are recorded in
[solicited readiness evidence](testing/OT-163-SOLICITED-READINESS-2026-09-08.md).
No device was accessed or new attempt consumed; V1 and website status are unchanged.

### OT-182 Integrate solicited execution and record bounded abort

The solicited runner now composes the concrete guarded backend and an isolated
coordinator with independent restoration. A 24-file snapshot binds the exact
sources, accepted benchmark build and distinct recovery images. All 24 new
coordinator/backend/composition/admission tests pass, including recovery without
the benchmark file. See [execution integration](testing/OT-163-SOLICITED-EXECUTION-2026-09-08.md)
for validation and the physical outcome. The fresh one-use attempt passed
readiness/restart and the first baseline validator, then stopped at the broad
`cycle1_retry_timeout` stage. Both original images, full application/erased spans
and preserved boot/partition/OTA bytes passed restoration and postchecks. The
grant is consumed; no complete benchmark result is admitted. Next is bounded
substep diagnostics. V1 and website status remain unchanged.

### OT-182 Add bounded retry-stage diagnostics

A bounded diagnostic observer now records the last endpoint operation and safe
receipt fields without session identifiers, challenges, digests or raw errors.
Eight host test groups distinguish 13 retry failure boundaries, exercise delayed
2,196 ms timeouts and preserve the unchanged 14-frame/736-byte simulated result
and exception behavior. This locates a future failure; it does not establish the
earlier hardware cause. The frozen execution snapshot and firmware are unchanged.
See [diagnostic evidence](testing/OT-163-RETRY-DIAGNOSTICS-2026-09-08.md). No hardware
was accessed or new grant consumed. V1 and website status remain unchanged.

### OT-182 Bind diagnostics to independent recovery

The observer is now integrated at the concrete backend's endpoint-open seam.
Role selection uses exact endpoint object identity, while role verification,
application write/readback, reset and endpoint lifetime remain delegated to the
existing guarded backend. A 26-source/three-image binding includes the observer
and decorator and retains separate A/B restoration images. Attempt ordinals use
unique journal, execution and recovery records without granting an attempt.

Eight new deterministic groups cover the unchanged successful 14-frame/736-byte
result, safe failure snapshots, exact restoration, radio-handle cleanup,
no-ROM-while-leased behavior, restore-only recovery, source tamper rejection,
namespace isolation and consumed-namespace rejection. The complete affected
40-test chain and full Host matrix pass. See
[diagnostic execution evidence](testing/OT-163-DIAGNOSTIC-EXECUTION-BINDING-2026-09-08.md).
No device, firmware target, phone, authority, score or website status changed by
that host-only binding.

### OT-182 Record two instrumented attempts and exact restoration

The first instrumented physical attempt then stopped at Node B's post-restart
readiness receipt. A 27-source successor retained the same firmware, images,
runner deadlines and restoration operations while tolerating only bounded
recognized startup noise before fresh readiness. Its five deterministic groups
pass. The second one-use attempt advanced through message `m3` and timed out
waiting for the expected `TX_DONE` receipt. Both grants are consumed; both
role-specific Trail images were fully restored, read back and reset after
attempt 2. See the [instrumented run](testing/OT-163-DIAGNOSTIC-RUN-2026-09-08.md)
and its bounded
[attempt-2 outcome](../tests/hardware/OT-163-DIAGNOSTIC-LIVE-OUTCOME-2-2026-09-08.json).
The receipt boundary is established, but no root cause or complete radio result
is. V1 remains exact 45.50%, displayed 46%; the website projection is unchanged.
Next, analyze this boundary host-only before considering another correction or
physical authority, without speculative timeout changes.

### OT-171 Pairing setup simplified; numeric keypad deferred

The owner-approved second-device pairing test accepted the editable setup-label
suggestion, followed by protected Trail Bench 2 and US915 restoration and an
automatic clock-sync acknowledgment. The system-keyboard probe was inconclusive;
no simple supported override was found, so keypad-specific work is deferred.

The current Android correction keeps new-device setup after a verified reset,
places device authorization ahead of lengthy help, and removes the misleading
mode-switch control from Bluetooth setup. Final validation and installation
status are recorded in the linked evidence. V1 scores remain unchanged; website
and cold-power work remain deferred.

See [pairing-flow evidence](../docs/testing/OT-171-PAIRING-FLOW-2026-09-08.md).

## 2026-09-07

### OT-171 Setup navigation and naming updated; recovery timing corrected

Typed connection timestamps correct the earlier report that app-only recovery
stalled until a board restart. Session 9 reached Ready 30.959 seconds after
discovery began, 25.056 seconds before the later disconnect during the warm-restart test. A controlled
S24-only repeat reached Ready in 30.876 seconds without touching either Heltec,
with connected UI and automatic clock synchronization. No reconnect code or
firmware change was required; the claimed app-only stall is not a current blocker.

The owner selected Trail Bench 2. On the unchanged second pair, protected name
read was empty, Apply name succeeded, and exact device readback confirmed
Trail Bench 2. Post-update warm-restart persistence for that name now passes.

The installed Android update initially opens Device when connection setup has not
started, including saved-pair cold launches. It does not infer bond state from
disconnection or add a durable pairing hint. Explicit selected tabs remain saved
through runtime changes and Activity recreation. Final navigation and name-suggestion source passed independent review. A matched
first-use Trail label may populate the name draft only after an empty protected
readback; the connected name stays authoritative and saving still requires Apply.
Session-scoped saved state preserves rotation and user edits while rejecting stale
drafts. The complete Android matrix passes 1,089 tests with no failures, errors or skips,
all variant builds/lint and release audit; 143 Android input hashes stayed unchanged.
The final C577 APK is installed and readback-verified on the S24; initial Device
landing and corrected name/region setup wording were physically verified. The
interim A888 app recovered Ready in 30.830 seconds; Messages selected during its
scan remained selected after Ready, and Trail Bench 2 readback/clock sync passed.
Final C577 reached Ready in 31.192 seconds; warm restart recovered without a PIN
in 1.835 seconds. Fresh protected reads confirmed Trail Bench 2 and US915 with
TX disabled, alongside automatic clock sync. Physical first-use name suggestion
and rotation remain untested; no further factory reset was performed. The second 984E firmware and original control remain unchanged. V1 scores and previous historical entries are preserved. Website and
cold-power work remain deferred.

See [setup continuation and timestamp correction](../docs/testing/OT-171-SETUP-CONTINUATION-2026-09-07.md).

### OT-170 Protected region settings on hardware

The verified firmware and V1-Test app now save and freshly read back all twelve
catalog region choices on the retained Heltec/Note20 pair. The final choice is
US915. App restart and warm device restart retain the name and region, recover
authenticated Ready, and permit fresh clock synchronization. Radio transmission
remains disabled. Host checks, 998 Android tests, package auditing and two matching
firmware builds support this bounded result. See [acceptance evidence](../docs/testing/OT-170-171-REGION-INTEGRATION-2026-09-06.md).

### OT-171 Region selection prerequisite accepted

The real Android controls require an explicit choice and fresh device readback
before each write. This accepts the live region-setting prerequisite; resumable
guided onboarding, public name/visibility and automatic normal launch remain open.
V1 milestone scores are unchanged. Website synchronization remains owner-deferred.

### OT-178 Authenticated phone-status firmware installed

The previously observed PHONE UNKNOWN gap is corrected in the installed firmware:
PHONE READY requires a confirmed protected Snapshot and exact current session;
authority-only changes redraw without overriding pairing/reset screens. Host
regressions and two matching firmware builds pass. The original Heltec/Note20
passes protected Ready, name/US915 readback, clock sync and same-boot app restart
with fresh authorization/readback. Physical OLED text confirmation remains pending
while the owner is away; this is not full OLED or two-pair acceptance.

Next prioritize the real Phone A -> Heltec A -> Heltec B -> Phone B secure message
path. Admit the second pair's exact firmware/recovery baseline and finish the
required secure-radio integration before adding secondary onboarding/options.
The owner authorized second-device flashing, second-phone APK installation and
inter-device testing. Website updates and cold-power disassembly stay deferred.

See [phone-status evidence](../docs/testing/OT-178-PHONE-STATUS-2026-09-07.md).

### OT-178 Second-device installation verified

The second Heltec now has the same verified phone-status firmware, with exact
application readback and healthy runtime return. The S24 Ultra has the accepted
V1-Test APK, independently read back; its existing base app is preserved. Its
existing bond reached protected Snapshot/Ready, fresh name readback, saved US915
readback and clock synchronization. Full app restart recovered protected Ready
and a fresh US915 readback. The original Note20 session remains Ready and untouched.
No new PIN was required; cross-pair isolation and secure messages are untested.

Next diagnose the OT-163 restart-acknowledgement failure using current per-device
recovery images, then continue secure-radio integration. Pair isolation remains
a separate acceptance gate.
V1 completion is unchanged; website updates and cold-power stay deferred.

See [second-pair evidence](../docs/testing/OT-178-SECOND-PAIR-2026-09-07.md).

### OT-178 Automatic display clock accepted on both pairs

The Android app now synchronizes the display clock after authenticated Ready and
refreshes it for phone time, timezone, daylight-saving, locale and 12/24-hour
changes, with a bounded periodic refresh. Configuration work waits for the active
lane; a one-command Android queue handles an indication arriving before its write
acknowledgment. The complete Android matrix passes 1,034 tests with no failures,
errors or skips, plus all variant builds/lint and release artifact auditing.
Both updated V1-Test APKs passed exact installed-byte readback. After the normal
Device/Find device/service-start flow, both apps confirmed automatic clock sync
without pressing Read device or Sync display clock. The owner confirmed that the
second Heltec now shows the correct time. Firmware and phone settings are unchanged.

### OT-170 Meaningful connected-device names accepted

The connected card and settings now use the current protected device-name
readback instead of a phone-local authorization number. A confirmed unnamed
device gets a naming prompt; an unconfirmed name is not shown as current.
The Note20 now shows Connected to Trail Bench after automatic readback; the S24
shows Connected to unnamed device with the naming prompt, matching its empty
protected name. Original-Heltec visual confirmation, live timezone/format changes
and the six-hour refresh remain untested. V1 scores are unchanged.

With this owner-reported correction accepted on both pairs, resume the secure
Phone A -> Heltec A -> Heltec B -> Phone B message path, starting with the OT-163
restart-acknowledgment boundary and current per-device recovery images. Website
updates and cold-power disassembly remain deferred.

See [automatic clock and name evidence](../docs/testing/OT-170-178-AUTO-CLOCK-NAME-2026-09-07.md).

### OT-171 Fresh pairing and persistent setup label accepted

The second Heltec runs exact-readback-verified `ot171-label-v1`; its S24 APK is
unchanged. The owner confirmed the Trail setup label remains visible after the
pairing window closes and removed the old S24 Trail-test NimBLE bonds. After the
approved, app-verified reset, fresh pairing reached Connected to unnamed device
and automatic Display clock synchronized. Protected region readback first showed
Not configured; the approved US915 save/readback then passed with TX disabled.
The owner confirmed that the clock matches the phone and keeps advancing without
Sync on this current firmware.

The earlier generic DEVICE timeout regression is corrected without extending the
pairing deadline. Fifteen startup groups, eleven actual OLED groups, thirteen
affected native suites and seventeen structural sets pass; two builds match all
six artifacts with 373 source hashes unchanged. The S24 APK retains its accepted
1,059-test Android matrix. Host CI run 34135884030 succeeded.

S24 app restart remained FindingReturningOwner for about two minutes. A subsequent
second-only warm restart restored Connected and clock synchronization without a
new PIN. Protected post-warm readback shows Saved choice US915 with TX disabled.
Warm-restart recovery and retained region pass; app-only recovery delay remains open. The
original Heltec/Note20 stays unchanged as control and still needs the clock fix.
OT-168 retains exact-peer Android bond cleanup as follow-up; automatic forgetting
is not implemented. OT-171 also needs initial Device navigation when no paired
device exists; a disconnected saved pair must not be mistaken for an unpaired
installation. Complete the remaining reconnect gates, then resume secure two-pair
messaging. Next setup UX follow-ups are numeric-keypad feasibility for the Android-owned
Bluetooth PIN dialog and a recognizable name through setup-to-owned transition;
the boot-local label is not durable and no naming design is selected yet. V1 scores remain unchanged. Website and cold-power work stay deferred.

See [setup-label evidence](../docs/testing/OT-171-SETUP-LABEL-2026-09-07.md) and [clock refresh evidence](../docs/testing/OT-171-CLOCK-REFRESH-2026-09-07.md).

## 2026-09-06

Administrative formatting note: restored one date heading per day with individual
task subheadings, including the matching current-summary sections. Existing task
text, ordering and evidence links were preserved. This was formatting only;
implementation and V1 completion were unchanged.

### OT-170 First device-name hardware acceptance

The verified application-only firmware and corrected V1-Test APK were installed
on the retained Heltec V4.2 and Note20 pair. The phone read the initially absent
name, saved a name and received exact device readback. Full app restart recovered
Ready and fresh name readback. A warm board restart retained the name; fresh
device readback again matched. No battery disconnection or full power removal
occurred.

This accepts bounded single-pair name persistence and protected readback. OT-170
remains partial. Next, under OT-170 and OT-171, define and host-test protected
radio-region selection, durable readback and rejection rules before extending
onboarding or enabling target integration. Region selection alone must not enable
TX. Cold-power, destructive reset/erasure, two-pair operation, secure radio and
signed-release acceptance remain open. Website synchronization and deployment
remain deferred to the owner's bulk update; the canonical V1 progress record now
includes this new physical evidence.

See [physical integration evidence](../docs/testing/OT-170-178-LIVE-INTEGRATION-2026-09-06.md) and [canonical V1 progress](../docs/V1_PROGRESS.json).

### OT-178 First clock and OLED hardware acceptance

During the same installed name/clock workflow, the phone synchronized the display
clock. The owner confirmed the OLED name, time and retained region-required/TX-
disabled warnings. After the warm board restart, the display showed unknown time
until reconnection and a new successful synchronization. This accepts volatile
clock synchronization and the observed display behavior; OT-178 remains partial.

See [the same physical integration evidence](../docs/testing/OT-170-178-LIVE-INTEGRATION-2026-09-06.md).

### OT-170 Integrated name and clock candidate validated

Connected protected profile 0.2, shared request dispatch, durable device-name
readback, volatile clock sync, Android controls and the Heltec OLED. Name storage
joins complete factory-reset cleanup. The complete local host matrix passed in
reviewed segments, including Windows loader and simulator UI 13/13. Final Android
validation passed 978 tests, all affected lint/build variants and release auditing.
Firmware compile smoke passed; no new firmware or APK is installed yet.

Next produce two fresh matching firmware builds, verify the exact image/recovery
manifest, install the paired firmware/APK, and test name persistence, clock display
and saved-owner reconnect on the retained Heltec/Note20. Website and cold-power stay
deferred. V1 remains exact43.75/display44 until physical evidence changes a milestone.

See [integration evidence](../docs/testing/OT-170-178-LIVE-INTEGRATION-2026-09-06.md).

### OT-170 Configuration/time profile0.2 codecs

Implemented matched C++/Kotlin configuration/time profile0.2 codecs with explicit version/capability/kind allocation, strict single-record limits, OTTCv1 civil-time fields and unchanged OTNCv1 names. Both pass431 shared semantic vectors. Existing0.0/claim0.1 codecs remain unchanged. No profile advertisement, live dispatcher or target integration is enabled.

Next implement the host-only shared configuration/time dispatcher composing the accepted codecs and name/time owners. Prove one pending operation, shared exchange fences, output reservation, challenge continuation and status mapping with fake trusted authority/persistence. Real storage/reset and target activation follow separately. Website and cold-power remain deferred.

See [validation evidence](../docs/testing/OT-170-178-CONFIGURATION-CODECS-2026-09-06.md). V1 remains exact43.75/display44.

### OT-170 Android name receipt model

Implemented the Android name transaction model and one-use registered setup receipts. Current protocol context, exchange, expected/committed revision and exact name must match; stale results and loss callbacks cannot confirm or cancel later work. V1DeviceName now rejects malformed Unicode losslessly. This is model integration only, with no live BLE name requests or app installation.

Next implement matched successor wire codecs and explicitly allocate the version/profile, operation kinds and capability encoding under Decision0107. Verify negotiation, single-record capacities and Android/C++ parity before live dispatcher, persistence/reset or target activation. Website and cold-power remain deferred.

See [validation evidence](../docs/testing/OT-170-ANDROID-NAME-RECEIPT-2026-09-06.md). V1 remains exact43.75/display44.

### OT-170 Host name transaction owner

Implemented the host-only fixed-memory device-name transaction owner using the existing payload codec, injected trusted authority and synchronous fakeable persistence. It enforces revision CAS/readback, exact duplicate fences, admission expiry and explicit read reconciliation after uncertain commits. All12 focused groups pass; the complete host matrix is recorded in the evidence. No live wire, flash driver or phone integration is added.

Next implement typed Android pending-request/readback receipt correlation and lossless UTF-8 validation in V1DeviceName. Bind exact context/exchange/expected and committed revisions/name, consume receipts once and preserve drafts as unconfirmed intent. Matched wire codecs and real persistence/reset/target integration follow separately. Website and cold-power remain deferred.

See [implementation evidence](../docs/testing/OT-170-NAME-TRANSACTION-2026-09-06.md). V1 remains exact43.75/display44.

### OT-170 Configuration/time transport and readback contract

Accepted the bounded configuration/time transport and durable-readback implementation contract: matched148-byte buffers, normal MTU151, one operation slot, exact request/session correlation, revisioned name commits with uncertainty recovery, and reuse of the current time challenge owner. This is documentation and review only; no wire or storage capability is enabled.

Next implement a host-only fixed-memory name transaction owner with trusted authority and fake persistence. Prove duplicate fences, CAS/readback,5000-ms admission expiry, ambiguous commit recovery and revocation/reset ordering. Follow with typed Android receipts and matched wire codecs before live persistence/target integration. Website and cold-power remain deferred.

See [contract](../docs/platform/CONFIGURATION_TIME_TRANSPORT_V1.md). No V1 completion change: exact43.75/display44.

### OT-170 device-name payload parity

Imported the existing OT-170 C++ and Kotlin device-name candidate codecs without changing their production bytes or payload format. Both pass the same 151 synthetic vectors (25 accepted, 126 rejected), including decoded fields and exact re-encoding. The Android setup model now requires a matching preliminary name receipt; no live adapter issues it.

Freeze the negotiated configuration/time transport and device-name authority mapping next: matched frame capacities, exact request/revision/session correlation, durable compare-and-set/readback, uncertainty recovery and reset behavior. Resolve draft-name validation differences before enabling requests. No new opcode, target linkage, storage driver or hardware execution is accepted. Website and cold-power remain deferred.

See [validation evidence](../docs/testing/OT-170-NAME-PAYLOAD-PARITY-2026-09-06.md). V1 remains exact 43.75% / displayed 44%; final matrix results are recorded in the evidence.

### OT-178 host time-admission owner validated

OT-178 adds a host-only fixed-memory time-admission owner around OledClock and an injected trusted authority source. It binds one challenge to exact owner/session generations, rejects stale or duplicate work without refreshing time, and separates disconnect retention from revocation/reset invalidation. All 21 focused groups and the complete host matrix pass; no wire, target or phone integration is added.

Reconcile the existing unpublished OT-170 name codec and readback draft in isolation, preserve its byte format where valid, and establish cross-language parity before a negotiated configuration/time transport successor. Do not allocate an opcode or enlarge target buffers without the reviewed capacity, authorization, uncertainty and reset contract. Website and cold-power work remain deferred.

See [implementation evidence](../docs/testing/OT-178-TIME-ADMISSION-2026-09-06.md). No V1 completion increase.

### OT-178 configuration/time authority contract

Defined the device-confirmed OLED configuration/time contract: exact session and generation binding, durable settings readback, separate region/group authority, and volatile civil time admitted with a fresh device-local challenge. This is a reviewed implementation contract, not an implemented transport or new hardware evidence.

Implement the host-only fixed-memory time-admission owner using trusted-context and challenge inputs plus the existing OledClock. Prove stale-generation, duplicate, deadline, rollback and disconnect behavior before allocating or enabling a wire extension. Preserve the unpublished device-name draft for separate cross-language integration review. Website and cold-power work remain deferred.

See [contract](../docs/platform/OLED_CONFIGURATION_TIME_AUTHORITY_V1.md) and [Decision 0106](../docs/decisions/0106-oled-configuration-time-authority.md). No V1 completion increase.

### OT-178 target OLED adapter validated

OT-178 now connects the existing Heltec display port to the fixed OLED presentation owner. Ordinary target frames show region required and TX disabled because no live configuration authority is bound. The startup logo and large ephemeral pairing digits remain on their established paths. Invalid time, rollback and draw failure contain or conceal the display. No clock-sync transport, configured name/group/region authority or physical OLED acceptance is added. The complete host matrix passes and two fresh firmware builds match all six artifacts; no firmware was installed.

Prepare the authenticated configuration and time-sync contract before broad normal-page hardware acceptance. Define exact device/session binding, validated name/region/group observations, clock format and sync freshness, and retain unknown states until real sources are bound. A separate bounded display-only physical preflight may inspect the verified build and restoration route; it does not install firmware automatically. Cold-power and website updates remain owner-deferred.

See [adapter evidence and preflight](../tests/hardware/OT-178-OLED-ADAPTER-2026-09-06.md).

### OT-178 host OLED/clock foundation

OT-178 now has hardware-neutral OLED/clock presentation: fixed 128x64 frames, exclusive safety/pairing/region priority, bounded labels, truthful unknown/stale metrics, bounded radio pulses and a 12/24-hour phone-synchronized clock model. The presentation owner contains monotonic rollback. Focused tests and synthetic pixel review pass; no target wiring, firmware build, physical display or time-sync transport is accepted.

Next integrate the presentation owner through the Heltec display adapter after refreshing firmware-porting preflight. Preserve emergency pairing concealment and reset/owner semantics; map only existing coherent observations and show unavailable for missing name/group/region/time inputs. Build twice with matching artifacts before separately bounded physical OLED acceptance. Phone time-sync transport and configuration authority remain separate contracts. Cold-power and website work stay owner-deferred.

See [evidence and preflight](../tests/hardware/OT-178-OLED-FOUNDATION-2026-09-06.md) and [Decision 0105](../docs/decisions/0105-ot178-host-oled-presentation.md).

### OT-172 Existing Android visuals integrated

Integrated the existing owner-approved Android visual direction onto the published connection/service-logging baseline: Messages/Group/Device navigation, mint theme, fullscreen truthful status strip, setup/group/people surfaces, phone-local quick-message drafts and support export. The existing owner checkout is unchanged. This accepts software integration only; the combined APK is not installed and final visual or workflow acceptance is not claimed.

Next implement the OT-178 OLED/clock presentation foundation against the approved display direction, starting with host-testable priority/layout/time rules and explicit unknown/stale inputs. Read firmware-porting preflight before target changes. Preserve the accepted BLE/owner semantics. When the visuals are ready for phone acceptance, use the combined Android build and include one narrow service-log leave/reopen/stop check; do not install the superseded logging-only build or repeat a broad connection campaign. Cold-power and website updates remain owner-deferred.

See [integration evidence](../tests/hardware/OT-171-177-VISUAL-INTEGRATION-2026-09-06.md).

### OT-177 service-lifetime logging; cold-power deferred

The V1-Test recorder now observes the actual connected-device service owner before controller activation and remains attached when the UI unbinds. Owner teardown closes the exact generation once; diagnostic failures cannot interrupt connection authority. Production has no recorder provider. This is software validation only; the new APK has not been installed. The earlier four reconnect results remain scoped to the previous APK and corrected firmware.

Prepare a non-destructive installation and phone acceptance of the exact service-logging V1-Test APK: preserve the current owner/bond/data, verify saved-owner authorization/Snapshot/Ready, leave the activity while the service runs, reopen it without a false trace termination or duplicate milestones, then stop the service and verify one terminal record. Cold-power testing is owner-deferred because unplugging the battery requires opening the enclosure. Website synchronization/deployment remains deferred to the bulk update.

See [software and preflight evidence](../tests/hardware/OT-177-SERVICE-LOGGING-2026-09-06.md).

### OT-177 single-pair reconnect accepted

The corrected firmware was installed application-only on the identity-verified retained Heltec and independently read back. The existing isolated V1-Test app on the Note20 passed four saved-owner connections: initial startup, full app restart, and two explicit service disconnect/reconnect cycles. Each completed fresh authorization and Snapshot before Ready; the console recorded no response-path error. This accepts the bounded single-pair correction, not cold-power, factory-reset, two-pair or production-release behavior. Website updates remain owner-deferred.

Prepare a bounded cold-power saved-owner recovery test with the exact installed firmware and current V1-Test APK. Verify how to remove all device power safely (USB and battery), preserve the current owner/bond, and define fresh Ready/Snapshot and handback gates before requesting the necessary physical power action. Do not repeat installation, reset ownership, or start destructive factory-reset testing as part of that preparation.

See [physical evidence](../tests/hardware/OT-177-RECONNECT-ACCEPTANCE-2026-09-06.md).

### OT-177 firmware reconnect correction

Firmware correction releases the exact transport indication even when lifecycle promotion fails, and restores the Heltec provisional nonce to the existing increasing boot-local session counter with uint32 exhaustion rejection. Replay protection, secure-random boot/controller bindings and exact-generation caching remain intact. The composed regression preserves lower-nonce rejection and proves a later valid connection can promote and complete Snapshot. Hardware reconnect acceptance remains pending; website updates remain owner-deferred.

After host/build publication, prepare a separately authorized application-only installation and saved-owner reconnect acceptance using the exact new firmware artifact, fresh target/readback checks and verified restoration image. Require initial Ready/Snapshot, app restart reconnect and repeated disconnect/reconnect without stranded response state. No physical execution is authorized by the host/build increment.

See [validation and preflight](../tests/hardware/OT-177-FIRMWARE-CORRECTION-2026-09-06.md).

### OT-177 console result and host reproduction

One authorized receive-only USB-console capture during one saved-owner phone connection observed successful attribute admission followed by command error 17 (response_path_busy). A deterministic host sequence 2 -> 1 -> 3 reproduces a normal-session nonce ordering failure and stranded transport indication that blocks the following connection. This identifies a source defect consistent with the hardware symptom; the earlier physical nonce history was not captured. No production correction or reconnect acceptance is claimed.

Implement and host-test independent indication cleanup on failed promotion, and reconcile random v0.1 provisional nonces with the normal-session ordering contract without weakening replay protection. Apply firmware porting preflight and build every affected target before proposing a separately authorized hardware acceptance run. Website updates remain owner-deferred.

See [evidence](../tests/hardware/OT-177-CONSOLE-CAPTURE-2026-09-06.md).

### OT-177 authorization investigation

Host-only authorization investigation confirms that Android GATT insufficient authorization collapses several firmware admission and request failures. Two new adapter tests compare normal restored subscription with a deliberately dropped event, and reject a wrong-session claim before any authority decision. These demonstrate possible paths, not the physical root cause. Existing diagnostic strings and INFO USB-console configuration were verified in the exact retained firmware artifact. No production code, firmware, phone or device changed.

Focused validation passes 62 groups. Obtain separately authorized bounded USB-console receive evidence during one phone connection, without flash, reset, ROM entry or ownership changes. Use existing claim authorize refresh/accepted/phase/info/sub/pending and claim command disposition/error fields to distinguish the rejection branch. Verify exact device, current console availability and no-reset open behavior first. Select a correction only after the branch is established; website updates remain owner-deferred.

See [evidence](../tests/hardware/OT-177-AUTHORIZATION-INVESTIGATION-2026-09-06.md).

### OT-177 corrected-recorder physical result

The corrected isolated V1-Test recorder was installed on the retained Note20. The first saved-owner connection passed protected ProtocolInfo, MTU and Stream subscription, then failed during authorization with AUTHORIZATION_UNAVAILABLE and exact diagnostic GATT_AUTHORIZATION_REJECTED. Snapshot and Ready were not reached, so the planned app-restart step was not executed. No retry, firmware operation or ownership change followed. The earlier post-authorization Snapshot failure remains unresolved. No completion credit.

See [evidence](../tests/hardware/OT-177-FORMAT3-PHYSICAL-2026-09-06.md). Next: host-only authorization
command-write/access-admission investigation. Website publication is deferred
for the owner-requested bulk update.

Progress is grouped by calendar day, newest first. Detailed acceptance criteria
remain in [the engineering backlog](../tasks/BACKLOG.md); this log is the concise
public chronology.

## 2026-09-05

### OT-177 publication CI follow-up

The published candidate and its predecessor failed the same stale two-entry
future-concepts assertion. The governance test now includes the accepted optional
client/repeater direction and checks its unscheduled, zero-credit and measured
acceptance boundaries. Focused validation passes 10 groups; the full host run
passed through publication and loader checks, then exposed a path-sensitive
simulator privacy assertion. Its correction passes the complete simulator gate.
Remote publication and GitHub validation remain pending. No capability or progress credit
is added. See [evidence](../tests/hardware/OT-177-CI-CORRECTION-2026-09-05.md).

### OT-177 isolated recorder publication candidate

OT-177 now has an isolated V1-Test recorder candidate with atomic format-3
persistence, Clear/Save/Share UI and exact separate runtime/connection diagnostic
fields. Legacy logs remain readable without inventing missing facts. This is
software evidence only; the prior mixed-worktree app-restart observation failed
during initial Snapshot after accepted authorization, and its missing diagnostic
leaves root cause unresolved. The isolated candidate has not been installed.
No V1 credit is added. See [candidate validation](../tests/hardware/OT-177-PUBLICATION-CANDIDATE-2026-09-05.md).

### OT-177 distinct V1-Test Android variant

- Added the separate `io.github.nbjelanovic.otclient.v1test` application,
  visible `Trail V1-Test` name, and `1.0.0-v1test` version while preserving the
  existing production identity.
- Moved the typed 512-record diagnostic ring and its tests out of the production
  source set. Full DEX inspection finds no diagnostic-ring class in the unsigned
  release and finds it in V1-Test.
- The expanded four-suite matrix passes 682 unit-test executions, all three lint
  variants, debug/instrumentation/release/V1-Test assembly, publication safety,
  scope admission, and Android release admission. Durable rotating storage,
  Clear UI, support Save/Share, and physical acceptance remain open; V1 remains
  exact 43.75% / displayed 44%.
- [Exact host evidence and artifact identities](../tests/hardware/OT-169-177-HOST-FOUNDATIONS-2026-09-04.md).

## 2026-09-04

### OT-170 Setup and settings host foundations

Added isolated Android state contracts for resumable device/name/region/public
setup. Independent review replaced caller-provided trust booleans with matching
session-bound authorization and region-readback receipts. These are host models;
setup persistence and live device behavior remain open.

See [shared host-foundation evidence](../tests/hardware/OT-169-177-HOST-FOUNDATIONS-2026-09-04.md).

### OT-172 Navigation host foundation

Added Messages-first portrait/landscape navigation state and draft preservation.
The reusable Compose shell compiled but was not connected to the current activity
entry point. Physical application acceptance remained open.

See [shared host-foundation evidence](../tests/hardware/OT-169-177-HOST-FOUNDATIONS-2026-09-04.md).

### OT-173 Group-policy host foundation

Added the exact one-administrator and six-member group cap. Independent review
prevented an administrator from silently reactivating an opted-out member's
location. Invitations, persistence and authenticated wire behavior remained open.

See [shared host-foundation evidence](../tests/hardware/OT-169-177-HOST-FOUNDATIONS-2026-09-04.md).

### OT-174 Direct-contact consent host foundation

Added generated direct-contact request, accept, decline and block transitions,
with no typed-chat admission before acceptance and per-chat location OFF.
Authenticated presence, wire behavior and physical acceptance remained open.

See [shared host-foundation evidence](../tests/hardware/OT-169-177-HOST-FOUNDATIONS-2026-09-04.md).

### OT-177 Support and diagnostic host foundations

Added deterministic support text and bounded V1-Test diagnostics. Independent
review restricted ordinary diagnostics to typed fields and separated tester-
entered text. File save/share and the distinct V1-Test flavor remained separate
integration gates at this checkpoint.

The shared foundation work was host-only: live Compose workflows, persistence,
firmware/OLED work and physical acceptance remained open. No V1 completion
percentage changed. See [host evidence, independent corrections, exact matrix,
and remaining gates](../tests/hardware/OT-169-177-HOST-FOUNDATIONS-2026-09-04.md).

### OT-169 V1 user-experience profile

- Froze the owner-approved V1 product direction without implementation credit:
  streamlined device/name/region onboarding; group membership outside first
  setup; Messages/Group/Device portrait and landscape UI; one group, one
  administrator, and six total members; bounded invitations and joining;
  approved public direct contact; typed, built-in, and custom quick messages;
  group location ON at join with administrator-required/optional policy;
  per-chat location OFF; coordinates without built-in maps; redacted support
  text export; separate V1-Test diagnostics; and Heltec OLED/clock direction.
- OT-170 through OT-180 carry implementation and acceptance. No code,
  percentage, evidence status, or release-readiness claim changed.

### OT-168 final lifecycle safeguard and repeated physical pass

- Pending authorization cannot automatically retry after lifecycle stop/start;
  explicit manual scanning remains available. Independent review passed.
- Final Android matrix: 387 tests, zero failures/errors, lint/build and unsigned
  artifact inspection pass. The final debug APK also recovered automatically
  after a second 65.854-second ROM absence, with no phone input. The hardware
  note records both exact APK fingerprints and both observations.
- V1 percentages and the remaining cold-power, factory-reset, two-pair, and
  release gates are unchanged. GUI workflow review is the proposed next task.

### OT-168 periodic saved-owner reconnect passes the short physical test

- After three quick retries, the app now waits 15 seconds between five-second
  saved-owner discovery scans. Cancellation, lifecycle changes, and failed
  authorization stop or suspend recovery; every return needs a fresh Snapshot.
- The retained Heltec/Note20 pair recovered automatically after 65.866 seconds
  in ROM. One empty scan was followed by a second scan that found the restored
  device. No phone input was needed. Link returned 1.220 seconds after reset
  completion; authenticated Ready was observed within 8.373 seconds and remained
  stable at the follow-up check.
- The full Android matrix passes 385 tests, lint/build, and unsigned-artifact
  inspection. Firmware was unchanged. Cold-power, reset, and two-pair gates
  remain open; milestone completion is unchanged.
- [Test setup, artifacts, timing, and limits](../tests/hardware/OT-168-PERIODIC-2026-09-04.md).

### OT-168 repository and website synchronization authorized

- The owner requested publication of the validated checkpoint, current local
  records, and website, superseding the earlier website deferral for this
  synchronization. No unfinished feature receives completion credit.
- Current public copy distinguishes single-pair saved-owner/warm-reset passes
  from the failed long-absence recovery test. Periodic reconnect, true cold
  power recovery, factory reset, and coherent two-pair acceptance remain open.
- The Android cleanup review and battery-percentage accuracy investigation
  are recorded follow-ups, not implemented or validated improvements.

### OT-168 extended absence exposes the remaining reconnect gap

- With the Note20 app untouched, the same Heltec spent approximately 4 minutes
  38 seconds in ROM before normal reset and owner-confirmed display return.
- Three reconnect attempts exhausted approximately 22 seconds after link loss.
  The app stayed in terminal failure and made no new attempt during the
  78.664-second post-reset observation. Automatic long-absence recovery fails
  on this build; periodic saved-owner rediscovery is still required.
- No firmware, bond, or app data changed. Earlier short-restart passes remain
  valid; V1 stays exact 43.75% / displayed 44%. No public website status changed;
  synchronization remains owner-deferred to the two-pair milestone.

### OT-168 app-process and warm-reset persistence pass on the same pair

- Force-stopping and cold-launching the existing Note20 app preserved the saved
  owner. After the current mode chooser, a fresh GATT session passed discovery,
  authorization, and mandatory Snapshot/Ready. The follow-up remained connected.
- One normal physical Heltec RESET with BOOT untouched and USB connected also
  recovered automatically with no phone input. The new BLE link followed the
  old-link callback by 1.493 seconds; discovery and MTU151 passed, and Ready was
  confirmed. Exact full Ready latency was not instrumented.
- The current implementation stops after three reconnect attempts. Automatic
  return following prolonged absence remains a gap, distinct from these short
  restart tests. Cold-power removal, factory-reset recovery, production zero-tap
  launch, and coherent two-pair acceptance remain open. V1 stays 43.75% / 44%.

### OT-168 one saved-owner reconnect reaches authenticated Ready

- After the owner authorized the update, fresh device identity and installed
  bytes matched, including after the reported power interruption. No write
  was in progress when that interruption occurred.
- The canonical 563,824-byte `91D4CEB4...` application was written to
  `OT-DEV-001` at `0x10000` and independently read back with an exact SHA-256
  match. The 1,424-byte sector tail remained erased, and no write retry occurred.
- The owner confirmed the display returned. The unchanged Note20/Android 13
  app retained its saved bond and owner data, performed one saved-owner scan,
  and reached authenticated Ready with the mandatory Snapshot without a new
  PIN. Successful discovery and the stable follow-up screen are retained as
  local evidence; the owner also confirmed the connection.
- Deliberate reboot persistence, factory-reset recovery, production automatic
  launch, and coherent two-device/two-phone acceptance remain open. OT-168 is
  partial; Android remains 60%; V1 remains exact 43.75% / displayed 44%.
  Website synchronization remains owner-deferred to the two-pair milestone.

### OT-168 saved-owner reconnect successor is host-validated

- Source review found that pinned NimBLE can reload persisted CCCDs during a
  second store initialization after the rejected startup sanitation. The
  successor clears only `value_changed` after host synchronization and before
  advertising, while preserving bonds and subscriptions and failing closed on
  inconsistent storage.
- The target compiles the NimBLE client receive path needed to confirm a peer
  Service Changed indication while static checks forbid central operations.
  Android permits one same-GATT rediscovery with a 250 ms callback/result grace,
  uses no hidden cache refresh or rebonding, and performs a fresh claim with the
  retained owner secret on every connection without requesting a new PIN.
- Returning-owner discovery requires bonded inventories at scan start and
  callback time plus the scanned peer's live `BOND_BONDED` state. Android
  private-address resolution prevents reliable membership comparison with the
  earlier snapshot, so protected session admission still depends on the
  application authorization secret.
- Focused Android tests, all 16 target groups, the pinned NimBLE-order test, the
  291-input raw-byte audit, and the complete Host matrix pass.
- A test-first preflight added exact reproducible-build admission. Two initially
  absent, cache-disabled ESP-IDF 6.0.2 builds reproduce the full artifact tuple;
  the canonical 563,824-byte application has SHA-256
  `91D4CEB48CCFBCD21AC97CE604C48FBCCA04D70408D2BF749C90CB053AD04824`
  and 89% app-slot free.
- The installed Android debug APK exactly matches the local candidate. An
  initial no-write hardware preflight could not read either anonymous endpoint.
  On the second gate, exactly one anonymous endpoint was present in ROM mode
  and the complete 5,177,344-byte factory application range was read, but its
  first 551,584 bytes did not match the recorded retained-unit application.
  Qualification stopped before any write; the temporary read was removed and
  Android was not started or changed. After one requested normal reset, the
  owner reported the display restored and confirmed with certainty that this
  was the same retained phone-test unit.
- Host audit validates the original hash method. The owner-directed successor
  enrolls the factory ESP32-S3 base MAC privately as `OT-DEV-001`, matches it
  again after the read, and retains the exact 5,177,344-byte application range
  with SHA-256 `BC2421E0D11AE84FD38C17F49A182E1215DAF5F9BD38BDFA62DD8178092D1EFF`.
- The range's first 563,824 bytes exactly match local pre-reproducible build
  `587A2D55...`. It and canonical reproducible candidate `91D4CEB4...` differ at
  only 65 bytes: the embedded ELF digest and dependent checksum/validation hash.
  The earlier `B34C95FE...` expectation was stale; unknown flash drift is ruled
  out.
- No write or Android action occurred. The software run command did not restore
  the display; one owner-performed normal reset with BOOT released then restored
  it. A newly authorized exact application-only write/readback is the next
  firmware gate. OT-168 stays partial; Android stays 60%; V1 stays exact
  43.75%/displayed 44%. The website remains owner-deferred until the two-device/
  two-phone milestone.

## 2026-09-03

### OT-168 saved-owner reconnect correction remains unaccepted

- The previously accepted clean first-connection baseline remains: passkey
  bond, protected negotiation, claim, mandatory Snapshot, and Ready.
- A test-first Heltec startup change attempted to consume restored CCCD
  `value_changed` state before host exposure. Focused target tests, the complete
  affected host matrix, and an ESP-IDF 6.0.2 ESP32-S3 build passed; the verified
  551,584-byte application was flashed only to the selected test Heltec.
- A fresh Note20 attempt preserved app data and the Android bond, force-stopped
  the old app/service owner, ran the full returning-owner scan, admitted one
  candidate, and connected at the link layer. Android service discovery again
  received ATT `0x1d`, logged the incorrect-discovery-opcode warning, produced
  an empty GATT database, and closed before ProtocolInfo. No authorization,
  Snapshot, command, reset/re-pair, second-device, or downstream workaround was
  attempted.
- The correction is not physically accepted. Hardware work pauses until a
  narrower source/runtime cause is proved with a failing test.
- Finished-app behavior is now explicit: with an authorized bond, opening the
  app automatically enters production Bluetooth, starts or attaches its
  service, reconnects, and reaches Ready with zero additional taps. The current
  mode chooser, service-start button, and production-visible Local test mode are
  development scaffolding. V1 progress does not change, and no website update
  is required.

## 2026-09-02

### OT-168 host implementation checkpoint

- Implemented the shared reset gesture/executor/authority, Heltec storage and
  target bindings, automatic 60-second D1 enrollment, protected D0 saved-owner
  reconnect, Android reset/settings flow, and the privacy-safe reset receipt.
- The app creates one random nonzero u64 receipt, encodes it little-endian in
  the `OTA0/v0` subject, and requires an exact `OTR0/v0` echo. `ADMITTED`
  records durable intent only. Only after verified cleanup may the next D1 scan
  response expose `OTRR` + version `0x01` + that receipt. It is correlation,
  not identity or authorization. Unknown outcomes verify the retained receipt
  without resubmitting reset.
- Final focused firmware evidence is green: Heltec reset storage passes,
  target admission passes 15/15, companion semantics passes 14/14, the reset
  executor passes 17 scenario groups, the physical gesture passes 9 groups,
  and reset authority passes 7 groups. The pinned ESP-IDF v6.0.2 application
  is 549,184 bytes, SHA-256
  `90FE9479653F16000D71BC7AA76EA3ECB41F6FF0B4CF7A263E6056E054AC0454`,
  with 89% of its application slot free.
- The post-audit Android foundation gate is green: `BUILD SUCCESSFUL` in 57
  seconds, 137 actionable tasks (10 executed and 127 up-to-date), and 347
  protocol/debug/release tests with zero failures, errors, or skipped tests.
  Debug/release lint and assembly, instrumentation assembly, and unsigned-
  release inspection pass. The final 8,508,592-byte unsigned release APK has
  SHA-256
  `56897297b7512ef4a3fdc35a256d3a2e59fddd7b78b9efa2fc8ee69f1e15e1d3`.
- The complete Host matrix remains pending and is not claimed by this
  checkpoint.
- Power-interruption acceptance, both-device physical reset/pair/reconnect
  evidence, and coherent two-phone evidence remain open. OT-168 stays partial,
  Android remains 60%, and V1 remains exact 43.75% / displayed 44%. The owner
  deferred all website inspection/update until the two-device/two-phone
  milestone, so no website update is required here.

### OT-168 V1 factory-reset and boot-pairing design in progress

- Decision 0103 accepts `DEVICE_FACTORY_RESET_V1` as current product authority:
  no phone replacement, one automatic fresh-PIN 60-second pairing window on
  verified unowned boot, and PIN-free saved-owner reconnect on owned boot.
- Authorized-app reset requires explicit in-app confirmation but no Heltec
  confirmation. Lost-phone recovery requires a 10-second hold, LCD warning,
  release, and one short press within 10 seconds.
- Both routes converge on fail-closed verified deletion of all user data, maps,
  and BLE bonds before unowned restart. Historical OT-090/164/165/166 and map-
  policy evidence remains unchanged and is marked superseded only as current
  product authority.
- Implementation, validation, interruption recovery, physical acceptance, and
  two-phone evidence remain pending. Completion and website status do not
  change.

## 2026-08-31

### OT-166 Heltec durable V1 BLE bond-owner integration

- Added the dedicated ordinary `OTV1/v0` owner record and persistent NimBLE
  Secure Connections bond store without activating the protected `OAP0` path.
- Boot now admits only an exact empty record/empty bond inventory or one exact
  record/one exact private bond reference. Initial commit requires byte-exact
  readback and a fresh post-commit inventory; every controller authorization
  rechecks that inventory.
- Protected GATT normal commands remain closed until the exact live controller
  completes the authorization indication. Replay, drift, extra bonds,
  ambiguous storage, wrong owner, stale session, and callback reentry fail
  closed. Replacement and automatic erase/repair remain deferred.
- Focused owner/runtime/target/self-check validation passes. The complete
  ESP-IDF v6.0.2 target build produces a 539,232-byte application with 90% of
  the smallest app slot free, and the complete Windows Host matrix exits 0.
  Historical benchmark inputs are now detached from mutable current Heltec
  configuration by a first-stage 6-group dependency gate; the authoritative
  raw-byte audit passes 291/291. The first remote publication run also exposed
  and led to a deterministic correction of an older simulator-test click/busy
  synchronization race; explicit test service points and exact native row/action
  readiness preserve duplicate-input rejection. Five consecutive simulator
  suite repeats and the complete Host matrix pass after the correction. No
  hardware or phone ran, V1 remains exact 43.75%/displayed 44%, and no website
  update is required. See
  [Decision 0102](decisions/0102-accept-ot166-heltec-v1-bond-owner-integration.md)
  and [evidence](../tests/hardware/OT-166-2026-08-31.md).

### OT-181 Limited Underground organization migration

- Transferred the public repository into the `Limited-Underground`
  organization and renamed it from `OpenTrail` to `Trail`. GitHub repository
  ID `1328309614`, public visibility, `main` history, two forks, two merged pull
  requests, Host validation history, and the exact OT-165 commit were
  preserved; the former URL redirects to
  <https://github.com/Limited-Underground/Trail>.
- Replaced the oversized README release chronology with a concise V1/V1.5/V2
  boundary and links to the canonical decisions, evidence, progress, and
  backlog. Updated the stale hardware summary to OT-164 while preserving
  `OpenTrail`, `OT-*`, protocol, schema, package, cryptographic, and device
  identifiers. No hardware, V1 score, readiness, or website status changed.

## 2026-08-30

### OT-165 Android initial system-bond coordinator

- Added one Android OS-owned initial bond attempt bound to the exact selected opaque candidate and facade generation. A fresh attempt must observe `BOND_BONDING` before exact `BOND_BONDED`; an already bonded exact candidate may continue to GATT.
- Android's system UI exclusively owns passkey entry. The application adds no PIN/passkey interception, setter, display, log, or storage path.
- Cancellation/failure, permission loss, 30-second timeout, lifecycle close, disconnect, callback mismatch, and synchronous start rejection terminate fail-closed without automatic pairing retry.
- Focused tests pass 24/24. The complete Android foundation matrix records 262 test executions with zero failures and passes debug/release lint, APK builds, and unsigned release inspection. No phone or hardware ran.
- Durable ownership and persistence, reconnect, replacement cleanup, protected GATT, physical two-phone acceptance, end-to-end operation, support, and field readiness remain open. Android remains 60%; V1 remains exact 43.75%/displayed 44%. No website update is required. See [Decision 0101](decisions/0101-accept-ot165-android-system-bond-coordinator.md) and [evidence](../tests/hardware/OT-165-2026-08-30.md).

## 2026-08-29

### OT-164 two-node fresh BLE pairing-window acceptance

- Built the corrected Heltec V4 target reproducibly and installed the identical 507,296-byte application on both anonymous bench nodes using application-only writes after both exact pre-reads. Both independent readbacks passed and both displays returned after reset.
- The owner accepted on both devices that a short press does nothing, a hold of at least three seconds followed by release shows `PAIR` and six digits, the candidate disappears after approximately 30 seconds, and reset conceals an active candidate. No PIN value was reported or recorded.
- The initial V0 authority is consumed by a preacceptance emergency-concealment defect; the distinct corrected V1 authority is consumed by success, non-reusable, and grants no continuation.
- This proves only the local target-side pairing-window input/display lifecycle. Android pairing, passkey exchange, durable bond ownership, reconnect, replacement, protected GATT, end-to-end operation, support, and field readiness remain open. V1 remains exact 43.75%/displayed 44%. See [Decision 0100](decisions/0100-accept-ot164-fresh-ble-pairing-window.md), [evidence](../tests/hardware/OT-164-2026-08-29.md), and the [V1 receipt](../tests/benchmarks/display/OT-164-HELTEC-V4-BLE-PAIRING-WINDOW-EXECUTION-RECEIPT-V1.json).

## 2026-08-28

### OT-163 Noise XK radio execution abort and exact Trail restoration

- The sole OT-162-authorized two-node application-only attempt was consumed exactly once. Its canonical outcome is `noise_xk_radio_execution_aborted`; the runner failed closed as `radio_run_failed` at the allowlisted `restart_ack_a` stage.
- Both anonymous nodes restored, read back, and hard-reset exactly to Trail. `restoration_complete=true`, recovery was unnecessary, no recovery receipt exists, and the owner visually confirmed both Trail logos.
- No benchmark or radio-cost result is admitted. The authority is non-reusable, grants no retry or continuation, and no fresh Noise XK radio attempt is authorized. Phase 2 remains incomplete; its remaining crypto measurement and admission gates stay open.
- The next owner-prioritized implementation is fresh-window six-digit BLE pairing firmware. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No capability, readiness, score, or website-status change is admitted, so no website update is required. See [Decision 0099](decisions/0099-record-ot163-noise-xk-radio-execution-abort.md), [evidence](../tests/hardware/OT-163-2026-08-28.md), and the [sanitized abort receipt](../tests/benchmarks/crypto/OT-163-OT005-LIBSODIUM-NOISE-XK-RADIO-EXECUTION-ABORT-RECEIPT-V0.json).

### OT-162 corrected Noise XK one-attempt authority

- Accepted the owner-approved host-only `OT162NXRA0` authority for the exact OT-161 corrected executable/restoration bundle. The 4,545-byte canonical record has raw SHA-256 `58964547c9f38ff2688da14f31421216eb2bc2705916abeee75e202ffa876a58` and canonical payload SHA-256 `e1b16623d3b9059e6b190a37bc5c7e727479cba872d7f95232336996402d4e79`.
- The authority permits exactly one later two-node application-only attempt: both role directions, one baseline and one forced whole-handshake restart per direction, 14 transmissions, 736 radio-payload bytes, and 1,447,424 microseconds theoretical airtime. The accepted OT-160 private one-use state consumes it on success or abort; it is non-reusable, grants no continuation, and requires exact Trail restore/readback/hard-reset of every touched node.
- Focused authority validation passes 10/10, the exact OT-153 bundle, OT-157 bundle, OT-160 coordinator/adapter, OT-161 bundle, and OT-162 authority chain passes 56/56, the raw-byte audit passes 274/274, and the complete Windows Host matrix passes locally with exit 0.
- OT-162 performs no device, endpoint, serial, reset, flash, radio, phone, journal, receipt, benchmark, or cryptographic operation. At that checkpoint OT-163 was the sole permitted execution step and later consumed the authority; the unused OT-158 authority remains permanently bound to defective OT-157 and cannot transfer.
- No result, candidate/library/suite/handshake/KDF/Packet-v1 selection, Phase 2 or Phase 3 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No website update is required. See [Decision 0098](decisions/0098-accept-ot162-noise-xk-radio-one-attempt-authority.md), [evidence](../tests/hardware/OT-162-2026-08-28.md), and the [canonical authority](../tests/benchmarks/crypto/OT-162-OT005-LIBSODIUM-NOISE-XK-RADIO-ONE-ATTEMPT-AUTHORITY-V0.json).

### OT-161 corrected Noise XK executable/restoration bundle

- Froze the exact corrected host-only bundle around the already accepted OT-160 coordinator and adapter, exact OT-156 runner/runtime, unchanged OT-153 firmware/build lineage, and exact Trail restoration application.
- The new `OT161NXBP0` preparation adds no fresh coordinator, adapter, or runtime-private namespace. Runtime state remains `OT160NXJ0` / `OT160NXCR0`, and the unused OT-158 authority remains permanently bound to the defective OT-157 composition and cannot transfer.
- The OT-161 bundle suite passes 11/11, the focused OT-153/157/160/161 chain passes 46/46, the authoritative raw-byte checkout audit passes 269/269, and the complete Windows Host matrix passes locally with exit 0.
- OT-161 creates no authority and touches no hardware. OT-162 must separately accept fresh explicit non-reusable authority before any corrected hardware execution.
- No result, selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No website update is required. See [Decision 0097](decisions/0097-freeze-ot161-corrected-noise-xk-radio-executable-bundle.md), [evidence](../tests/hardware/OT-161-2026-08-28.md), and the [canonical preparation](../tests/benchmarks/crypto/OT-161-OT005-LIBSODIUM-NOISE-XK-RADIO-EXECUTABLE-BUNDLE-PREPARATION-V0.json).

### OT-160 Noise XK hash-helper host correction

- Accepted the minimal host-only successor that separates `_source_sha256(Path)` source locks from the unchanged inherited `_sha256(bytes)` application-readback contract, with fresh OT-160 private-state names and both inherited adapter paths rebound to the corrected coordinator.
- The real composed preflight passes exact mocked readbacks and fails closed as `preflight_failed` for corrupt and short readbacks after reading and resetting both anonymous roles. No write, radio open, journal, or receipt occurs; these are host-simulated commands, not physical device observations.
- Focused OT-160 validation passes 13/13 and the raw-byte checkout audit passes 264/264.
- OT-160 creates no corrected bundle or authority. OT-161 must freeze the exact corrected executable/restoration bundle, and OT-162 must later accept fresh explicit non-reusable authority before any corrected hardware execution.
- No result, selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No website update is required. See [Decision 0096](decisions/0096-accept-ot160-noise-xk-hash-helper-host-correction.md) and [evidence](../tests/hardware/OT-160-2026-08-28.md).

### OT-159 pre-consumption Noise XK radio blockage

- Both anonymous nodes passed direct exact-Trail application readback and reset, and the OT-158 authority plus bound benchmark and restoration artifacts validated.
- Both official OT-157-bound preflight attempts failed before the exclusive journal, benchmark write, radio operation, execution receipt, or recovery receipt. The deterministic host cause is a file-hash helper shadowing the inherited byte-hash helper.
- Focused OT-157-through-OT-159 regression validation passes 40/40, the raw-byte audit passes 258/258, the V1/V1.5 and future-concepts suites pass 16 and 9 groups, and the complete Windows Host matrix exits 0.
- The OT-158 authority remains unused and unconsumed, but its immutable binding cannot be repurposed for corrected host code. OT-160 must create the minimal host-only successor before a new bundle and fresh authority.
- No benchmark or radio result, selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No website update is required. See [Decision 0095](decisions/0095-record-ot159-preconsumption-noise-xk-blockage.md), [evidence](../tests/hardware/OT-159-2026-08-28.md), and the [sanitized blockage record](../tests/benchmarks/crypto/OT-159-OT005-LIBSODIUM-NOISE-XK-RADIO-PRECONSUMPTION-BLOCKAGE-V0.json).

### OT-158 one-attempt reset-aware Noise XK radio authority

- Accepted the owner-approved, host-only `OT158NXRA0` authority for the exact OT-157 reset-aware executable/restoration bundle. The canonical record is 4,545 bytes with raw SHA-256 `b696598cfdd71d04c2685dc50d74da5cd435ff064a6c1c5ffa985e490f4070f1` and canonical payload SHA-256 `1cc9b0965cec4ffc5eab87d0045aa5ee5e73e65d75e204ca338cfb2b8ffeac0d`.
- The authority permits exactly one later two-node application-only attempt: both role directions, one baseline and one forced whole-handshake restart per direction, 14 transmissions, 736 radio-payload bytes, and 1,447,424 microseconds theoretical airtime. Fresh private one-use state consumes the authority on success or abort; it is non-reusable, grants no continuation, and requires exact Trail restore/readback/hard-reset of every touched node. Recovery requires no benchmark image.
- Focused authority validation passes 10/10, the complete OT-153-through-OT-158 Noise XK chain passes 139/139, the raw-byte audit passes 254/254, and the complete Windows Host matrix passes locally with exit 0. No device, endpoint, serial, reset, flash, radio, phone, private journal, or terminal receipt operation occurred. OT-159 is the sole permitted execution step.
- No physical OT-155 root cause, result, candidate/library/suite/handshake/KDF/Packet-v1 selection, Phase 2 or Phase 3 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No website update is required. See [Decision 0094](decisions/0094-accept-ot158-noise-xk-radio-one-attempt-authority.md), [evidence](../tests/hardware/OT-158-2026-08-28.md), and the [canonical authority](../tests/benchmarks/crypto/OT-158-OT005-LIBSODIUM-NOISE-XK-RADIO-ONE-ATTEMPT-AUTHORITY-V0.json).

### OT-157 reset-aware Noise XK executable/restoration successor

- Accepted the host-only successor bundle binding the exact OT-156 runner/runtime to fresh OT-157 coordinator, adapter, journal, execution-receipt, and recovery-receipt namespaces while keeping the unchanged OT-153 firmware and exact Trail restoration application hash-locked.
- Independent success/failure/`BaseException` restoration remains unconditional. Only sixteen allowlisted OT-156 failure stages may enter sanitized receipts; unknown or private error detail remains suppressed.
- Focused OT-157 suites pass 23/23, OT-156 suites pass 17/17, the frozen OT-153 chain passes 75/75, the authoritative raw-byte audit passes, and the complete Windows Host matrix passes locally with exit 0.
- No hardware, authority, radio attempt, result, selection, Phase 2 completion, readiness, support, release, regulatory, score, or website status changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. OT-158 is the separate fresh explicit non-reusable one-attempt authority gate. See [Decision 0093](decisions/0093-freeze-ot157-reset-aware-noise-xk-radio-executable-bundle.md), [evidence](../tests/hardware/OT-157-2026-08-28.md), and the [canonical preparation](../tests/benchmarks/crypto/OT-157-OT005-LIBSODIUM-NOISE-XK-RADIO-EXECUTABLE-BUNDLE-PREPARATION-V0.json).

## 2026-08-27

### OT-156 reset-aware Noise XK radio host correction

- Accepted a host-only successor that validates both anonymous `RESTART` acknowledgements before reopening either endpoint, discards stale handles and queued receipts, uses bounded fresh opens, and requires both complete post-reboot contracts before any radio verb.
- Initial open is bounded to 10 seconds; each post-restart reopen waits 150 milliseconds and retries every 250 milliseconds for at most 15 seconds with DTR/RTS false before open. Sixteen allowlisted stage codes contain private failure detail.
- Adversarial OT-156 runtime/runner suites pass 17/17. The frozen OT-153 runner/adapter/coordinator/authority regression chain passes 52/52, and the complete Windows Host matrix passes locally with exit 0. Fixed-token result bytes and complete command order/count remain exact to the frozen happy path, with no duplication.
- This proves the corrected host lifecycle, not the physical OT-155 root cause. No hardware, firmware, radio attempt, result, selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. OT-157 is the fresh executable/restoration bundle gate. No website update is required. See [Decision 0092](decisions/0092-accept-ot156-reset-aware-noise-xk-radio-host-correction.md) and [evidence](../tests/hardware/OT-156-2026-08-27.md).

### OT-155 consumed Noise XK radio abort and exact restoration

- Executed the sole OT-154-authorized attempt only after both anonymous nodes passed exact installed-Trail readback/reset. Both nodes then passed benchmark application readback/reset before the bound radio path was invoked.
- The attempt failed closed as `radio_run_failed`; `radio_run_invoked` is true and `radio_result_validated` is false. The frozen OT-153 boundary does not preserve an exact safe substage, so no endpoint-open, restart, host, USB, firmware, or physical-radio root cause is claimed.
- The unconditional restoration boundary restored, read back, and hard-reset both touched nodes exactly to Trail. Restoration is complete, no recovery is required, and the OT-154 authority is consumed and non-reusable.
- No radio result, transmission count, timing, selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. OT-156 is the separate host-only reset/reconnect correction gate. No website update is required. See [Decision 0091](decisions/0091-record-ot155-noise-xk-radio-execution-abort.md), [evidence](../tests/hardware/OT-155-2026-08-27.md), and the [sanitized receipt](../tests/benchmarks/crypto/OT-155-OT005-LIBSODIUM-NOISE-XK-RADIO-EXECUTION-ABORT-RECEIPT-V0.json).

### OT-154 one-attempt Noise XK radio authority

- Accepted the explicitly owner-approved, host-only `OT154NXRA0` authority for the unchanged OT-153 executable/restoration bundle. The canonical record is 3,330 bytes with raw SHA-256 `d792bd6814d03a196f74fdda5a675386e74b02e7e65335892a57f51a7dc5beb0` and canonical payload SHA-256 `490abc8717f5593a137e87d6e359e4372a4c120b782f10bacd557298cd4d61e6`.
- The authority permits exactly one later two-node application-only attempt: both role directions, one baseline and one forced whole-handshake restart per direction, 14 transmissions, 736 radio-payload bytes, and 1,447,424 microseconds theoretical airtime. Private one-use state consumes the authority on success or abort; it is non-reusable, grants no continuation, and requires exact Trail restore/readback/hard-reset of every touched node. Recovery requires no benchmark image.
- Focused authority/adapter/coordinator/runner validation passes 52/52, the 230-input raw-byte audit passes, and the complete Windows Host matrix passes locally with exit 0. No device, endpoint, reset, flash, radio, phone, private journal, or terminal receipt operation occurred. OT-155 is the sole permitted execution step.
- No result, candidate/library/suite/handshake/KDF/Packet-v1 selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. No website update is required. See [Decision 0090](decisions/0090-accept-ot154-noise-xk-radio-one-attempt-authority.md), [evidence](../tests/hardware/OT-154-2026-08-27.md), and the [canonical authority](../tests/benchmarks/crypto/OT-154-OT005-LIBSODIUM-NOISE-XK-RADIO-ONE-ATTEMPT-AUTHORITY-V0.json).

### OT-153 host-only Noise XK executable/restoration bundle

- Froze the reproducible Heltec V4.2 ESP32-S3 target, strict Noise XK runner, simultaneous two-node restoration-safe coordinator, concrete fail-closed adapter, and exact 500,944-byte Trail restoration application. Two fresh cache-disabled builds reproduce the same application/provenance tuple.
- Preserved OT-152's exact raw 48/48/64-byte messages, both role directions, one baseline and one bounded whole-handshake restart per direction, fresh attempt identity, temporary-secret wipe, stale-frame rejection, strict counters, and independent restore/readback/reset for each touched node.
- Focused validation is `75/75 passed (firmware 19, runner 21, bundle 12, coordinator 12, adapter 11)`; the complete Windows Host validation matrix is `passed locally on 2026-08-27`. No device, phone, flash, radio, cryptographic execution, or physical measurement occurred, and OT-153 grants no authority. OT-154 requires fresh explicit non-reusable one-attempt owner authority before hardware.
- No candidate/library/suite/handshake/KDF/Packet-v1 selection, Phase 2 completion, readiness, support, release, regulatory, or score claim changes. V1 remains exact 43.75%/displayed 44%; no website update is required. See [Decision 0089](decisions/0089-freeze-noise-xk-radio-executable-bundle.md), [evidence](../tests/hardware/OT-153-2026-08-27.md), and the [canonical preparation](../tests/benchmarks/crypto/OT-153-OT005-LIBSODIUM-NOISE-XK-RADIO-EXECUTABLE-BUNDLE-PREPARATION-V0.json).

### OT-152 host-only Noise XK radio-cost preparation

- Frozen benchmark-only direct-LoRa mapping: Noise XK messages are exactly 48, 48, and 64 bytes, totaling 160 payload bytes and three frames per successful handshake. Packet V1 and OTA1 ACK frames are not selected.
- The accepted US915 formula yields 313,088 microseconds theoretical airtime per success. A later run must reverse roles and execute one baseline plus one bounded whole-handshake restart per direction, wiping temporary secrets and rejecting stale-attempt frames.
- Focused validation passes 20/20. OT-152 grants no device, build, flash, radio, key/entropy, benchmark, selection, Phase 2 completion, readiness, or score authority. OT-153 must freeze an exact executable/restoration bundle and separately accept fresh non-reusable radio authority. V1 remains exact 43.75%/displayed 44%; no website update is required. See [Decision 0088](decisions/0088-prepare-noise-xk-radio-cost-measurement.md), [evidence](../tests/hardware/OT-152-2026-08-27.md), and the [preparation](../tests/benchmarks/crypto/OT-152-OT005-LIBSODIUM-NOISE-XK-RADIO-COST-PREPARATION-V0.json).

### OT-151 restored mbedTLS/PSA abort and host-only correction

- The sole OT-150-authorized attempt reached Node A benchmark readback, then failed closed as `capture_failed` / `frame_count_incomplete`. Node A restored/readback/reset exactly to Trail, Node B was never benchmark-written and remained on Trail, and the owner confirmed both logos. The authority is consumed and non-reusable.
- Exact byte accounting and frozen-ELF inspection identify a deterministic benchmark-fixture defect: the all-zero X25519 peer correctly returned `PSA_ERROR_INVALID_ARGUMENT`, but the fixture incorrectly also required error `output_length == 0` despite pinned TF-PSA deliberately reporting the full randomized failure-buffer size.
- A separate host-only successor removes only that invalid length assertion, retains the mandatory status check and zeroization, and adds immediate strict classification of canonical early terminal failures without weakening the 1,015-frame success contract.
- No benchmark result, radio, selection, Phase 2 completion, readiness, or score claim is added. No further mbedTLS/PSA hardware attempt is authorized without a new immutable binding and fresh explicit one-attempt authority. V1 remains exact 43.75%/displayed 44%; no website update is required. See [Decision 0087](decisions/0087-record-ot150-abort-and-correct-mbedtls-psa-successor.md), [evidence](../tests/hardware/OT-151-2026-08-27.md), and the [sanitized receipt](../tests/benchmarks/crypto/OT-151-OT005-MBEDTLS-PSA-EXECUTION-ABORT-RECEIPT-V0.json).

### OT-150 reproducible mbedTLS/PSA executable/resource bundle

- Candidate A/B and matched no-candidate control A/B complete four fresh, initially absent, cache-disabled ESP-IDF v6.0.2 builds with fixed `PROJECT_VER=ot150-mbedtls-psa-v0`, 1,199/1,199 build steps, zero compiler warnings, and exact per-side reproduction. OT-149 remains immutable compile-validation history.
- The canonical preparation freezes each side's strict six-role executable tuple and shared sdkconfig, bootloader, and partition identities. The admitted OTMRAR1 result records linked flash 245,466 versus 145,834 bytes (`+99,632`) and static RAM 50,187 versus 49,035 bytes (`+1,152`).
- Only a future candidate application write at `0x10000` may be authorized. Any attempt must use fresh explicit owner approval, a separate authority, and the exact 500,944-byte OT-147 restoration image with SHA-256 `f2a58414f82eed585ba90bf7671b06c8ebfaa82e8b23f6ac2093de95143b4e0e`.
- No device, phone, flash, benchmark capture, radio, selection, Phase 2 completion, readiness, or score claim is added. V1 remains exact 43.75%/displayed 44%. No website update is required. See [Decision 0086](decisions/0086-freeze-ot150-mbedtls-psa-executable-resource-bundle.md), [evidence](../tests/hardware/OT-150-2026-08-27.md), [preparation](../tests/benchmarks/crypto/OT-150-OT005-MBEDTLS-PSA-EXECUTABLE-RESOURCE-BUNDLE-PREPARATION-V0.json), and [matched-resource result](../tests/benchmarks/crypto/OT-150-OT005-MATCHED-RESOURCE-RESULT-V1.json).

## 2026-08-26

### OT-149 mbedTLS/PSA target and matched-resource successor

- A separate host-only candidate and no-candidate control now compile the exact five admitted mbedTLS/PSA operations on the full ESP32-S3 graph. Both inherit the accepted configuration lineage plus the same seven-setting quiet-console delta and resolve to identical 106,890-byte sdkconfigs.
- Exact RFC known-answer and negative gates, cleanup-result propagation, the proven START/READY boundary, and a strict 1,015-frame parser/schema are host-validated. Fresh candidate/control builds complete with zero compiler warnings.
- The new generic matched-resource successor parses bounded ESP-IDF size JSON and admits exact signed linked-flash/static-RAM deltas, including zero and negative values, without weakening the historical contract.
- No benchmark, matched-resource result, device, flash, radio, authority, selection, Phase 2 completion, capability, readiness, score, or immediate website update is added. See [Decision 0085](decisions/0085-prepare-mbedtls-psa-target-and-resource-successor.md), [evidence](../tests/hardware/OT-149-2026-08-26.md), [preparation](../tests/benchmarks/crypto/OT-149-OT005-MBEDTLS-PSA-TARGET-PREPARATION-V0.json), and [resource successor](../tests/benchmarks/crypto/OT-149-OT005-MATCHED-RESOURCE-ACCOUNTING-SUCCESSOR-V1.json).

### OT-148 fail-closed Phase 2 crypto-corpus reconciliation

- The exact OT-116 plan, three candidate API/configuration admissions, OT-122 libsodium result, OT-123 matched-resource contract, and OT-146 Monocypher result reconcile without changing their accepted claims.
- Libsodium 1.0.22 is the only candidate with admitted 8/8 coverage and structural selection eligibility and is recorded as the evidence-backed recommendation only. mbedTLS/PSA and Monocypher remain 5/8 comparison-only candidates; mbedTLS/PSA still lacks a Phase 2 hardware result.
- Phase 2 remains incomplete pending matched linked-flash/static-RAM admission, Noise XK radio cost, all eight named gates, and private raw-trace custody verification. Phase 3 and every library/suite/handshake/KDF/Packet-v1 selection remain withheld. Decision 0084 supersedes only Decision 0083's premature phrase “completed Phase 2 evidence.”
- No hardware authority, device/phone access, score, capability, readiness, or immediate public website update is added. V1 remains exact 43.75%/displayed 44%. See [Decision 0084](decisions/0084-reconcile-incomplete-phase-two-before-selection.md), [OT-148 evidence](../tests/hardware/OT-148-2026-08-26.md), and the [reconciliation record](../tests/benchmarks/crypto/OT-148-OT005-PHASE-TWO-CORPUS-RECONCILIATION-V0.json).

### OT-147 two-device live battery and GNSS footer

- The explicitly approved one-attempt authority completed one successful two-device application-only update. Both anonymous Heltec units were flashed, independently read back, and hard-reset to the exact 500,944-byte application with SHA-256 `f2a58414f82eed585ba90bf7671b06c8ebfaa82e8b23f6ac2093de95143b4e0e`.
- The owner visually confirmed that both displays show live `BAT` and `GPS` values after reset. The battery percentage is an approximate voltage-derived estimate rather than a calibrated fuel-gauge result; the satellite count does not prove GNSS fix, position accuracy, or fix-loss behavior.
- LoRa activity-arrow binding remains absent. No power-endurance, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or field-readiness proof is added. V1 remains exact 43.75%/displayed 44%, and the historical baseline remains exact 31.75%/displayed 32%. See [OT-147 evidence](../tests/hardware/OT-147-2026-08-26.md).

### OT-146 two-node Monocypher comparison and exact Trail restoration

- The single OT-145-authorized application-only attempt completed successfully. Both anonymous nodes passed benchmark readback, all five admitted Monocypher comparison operations with 100 data-cache-conditioned and 100 warm samples per operation, and strict validation of all 1,014 result frames.
- Both nodes restored, read back, and hard-reset exactly to the 473,152-byte Trail application; recovery was not required, and the owner confirmed both displays were back on. Radio remained unused.
- The 6,567-byte canonical sanitized receipt has SHA-256 `9a5ea09fa8cdf465f5c83b6a0eb69fb80579806b0635ac63083e1234e4f91464`, and focused public-record validation passes 7/7. No endpoint, device identifier, path, raw capture, nonce, or backend error text is published.
- Decision 0083 admits only this bounded Monocypher result. Phase 2, candidate/library/suite, handshake/KDF, packet-v1 wire, support, regulatory, production, field-readiness, and score claims remain open; V1 remains exact 43.75%/displayed 44%.
- Decision 0084 later supersedes only the premature phrase “completed Phase 2 evidence” and records the exact remaining blockers before selection. The website sync for the demonstrated Monocypher result stays on the normal batched cadence. See [Decision 0083](decisions/0083-record-ot146-ot145-monocypher-execution-success.md), [OT-146 evidence](../tests/hardware/OT-146-2026-08-26.md), and the [sanitized receipt](../tests/benchmarks/crypto/OT-146-OT005-MONOCYPHER-EXECUTION-RECEIPT-V0.json).

### OT-145 one-attempt authority for the corrected runtime

- Decision 0082 accepts the fresh explicitly approved `OT144MOAA0` authority for the unchanged OT-144 preparation. The 3,775-byte authority has raw SHA-256 `29c84ae8de494be2ac08e35cdeba5c4409f9381bc4f457a29cef64fb391afe31` and binds the corrected application, exact Trail restoration image, OT-144 coordinator/adapter, and all accepted fail-closed boundaries.
- The authority remains unexecuted and permits only one two-node application-only attempt from this workspace. Success or abort consumes it; it is non-reusable, grants no continuation, and permits no radio use. No device, endpoint, reset, flash, benchmark, radio, or phone operation occurred, and no private journal or terminal receipt exists.
- Focused authority tests pass 10/10 and direct canonical authority validation passes. The complete local Windows host matrix passes with exit 0; remote Host validation remains the final gate. No result, selection, Phase 2 completion, support, regulatory, production, score, or website status changes. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. See [Decision 0082](decisions/0082-accept-ot145-one-attempt-authority.md), [OT-145 evidence](../tests/hardware/OT-145-2026-08-26.md), and the [authority](../tests/benchmarks/crypto/OT-144-OT005-MONOCYPHER-ONE-ATTEMPT-AUTHORITY-V0.json).
- This internal authority checkpoint does not require a public website status update.

### OT-144 corrected runtime/preparation binding

- Host-only inspection found before device I/O that the accepted OT-143 authority is unconsumed but non-executable: its preparation/authority pin the 149,824-byte corrected OT-142 application while its coordinator still pins the 149,920-byte OT-139 image. No journal or receipt exists, and no endpoint, flash, reset, benchmark, radio, or phone operation occurred.
- Decision 0081 preserves Decision 0080 and every OT-143 artifact as immutable history and accepts a fresh OT-144 coordinator, adapter, validator, and preparation that consistently bind the corrected image. Cross-layer real-file validation rejects stale or conflicting runtime pins.
- Focused validation: `39/39 passed`; raw-byte audit: `130/130 passed`; complete Windows host matrix: `passed`. OT-144 creates no authority, result, selection, Phase 2 completion, support, regulatory, production, or score claim. Fresh separate explicit non-reusable authority is required before hardware. V1 remains exact 43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed 32%. See [Decision 0081](decisions/0081-correct-ot143-runtime-binding-before-hardware.md) and [OT-144 evidence](../tests/hardware/OT-144-2026-08-26.md).
- This internal fail-closed correction does not require a public website status update.

### OT-143 immutable corrected-target binding and one-attempt authority

- Decision 0080 accepts one immutable executable bundle binding the exact OT-142 corrected-target six-file tuple, pinned ESP-IDF/source evidence, frozen OT-135 runner, strict parser/schema, fresh restoration-safe coordinator/private state, concrete adapter, and exact Trail restoration image. Only the application BIN is writable at `0x10000`; all other build artifacts are provenance-only.
- A fresh explicitly approved authority permits exactly one two-node application-only attempt from this workspace, is consumed on success or abort, is non-reusable, grants no continuation, and remains unexecuted. Normal ROM logging remains enabled and endpoint silence is not claimed.
- Corrected-target build, coordinator, authority, and adapter suites pass 9/9, 11/11, 10/10, and 14/14. No hardware, flash, benchmark result, radio, selection, Phase 2 completion, support, regulatory, production, score, or website status changes. V1 remains exact 43.75%/displayed 44%. See [Decision 0080](decisions/0080-freeze-ot143-corrected-target-bundle-and-authority.md) and [OT-143 evidence](../tests/hardware/OT-143-2026-08-26.md).
- This internal executable-binding checkpoint does not require a public website status update.

### OT-142 benchmark fixture correction

- The OT-140 authority was consumed by one fail-closed attempt. The touched node restored/readback/reset exactly to Trail, the other node remained on Trail, both logos were confirmed, and no result was admitted.
- Host investigation reproduced the terminal primitive-gate failure and traced it to a malformed RFC 8032 Ed25519 seed in the benchmark-only fixture. A real-library regression confirms the pinned Monocypher implementation is correct; the successor target changes only the seed.
- Two fresh pinned ESP-IDF builds produced matching application, ELF, map, bootloader, partition-table, and sdkconfig artifacts, and the complete Windows host matrix passes. No hardware authority, radio, selection, Phase 2 completion, or score is added; V1 remains exact 43.75%/displayed 44%.
- This contained internal correction does not require a public website status update.


## 2026-08-25
### OT-140 immutable OT-139 quiet-target binding and one-attempt authority

- Decision 0079 accepts one immutable executable bundle binding the exact OT-139 six-file tuple, pinned ESP-IDF/source evidence, frozen OT-135 runner, strict parser/schema, fresh restoration-safe coordinator/private state, concrete adapter, and exact Trail restoration image. Only the application BIN is writable at `0x10000`; all other build artifacts are provenance-only.
- A fresh explicitly approved authority permits exactly one two-node application-only attempt from this workspace, is consumed on success or abort, is non-reusable, grants no continuation, and remains unexecuted. Normal ROM logging remains enabled and endpoint silence is not claimed.
- Coordinator, authority, and adapter suites pass 11/11, 10/10, and 14/14. No hardware, flash, benchmark result, radio, selection, Phase 2 completion, support, regulatory, production, score, or website status changes. V1 remains exact 43.75%/displayed 44%. See [Decision 0079](decisions/0079-freeze-ot140-quiet-target-bundle-and-authority.md) and [OT-140 evidence](../tests/hardware/OT-140-2026-08-25.md).

### OT-139 reproducible Monocypher quiet target

- Decision 0078 accepts a separate host-only target that compiles the frozen OT-129 application/control sources by reference while resolving both ESP-IDF consoles and bootloader/default/maximum application logging to none and retaining the direct USB Serial/JTAG driver.
- Two fresh, initially absent, cache-disabled ESP-IDF 6.0.2 builds produced identical application BIN/ELF/map, bootloader BIN, partition-table BIN, and generated sdkconfig artifacts. Normal ROM logging remains unchanged, so physical endpoint silence from reset is not claimed.
- OT-139 creates no executable binding or authority. Before device access, the next gate is a separate immutable exact-bundle binding and fresh explicit non-reusable one-attempt authority. No hardware, flash, benchmark, radio, result, selection, Phase 2 completion, or score claim is added. V1 remains exact 43.75%/displayed 44%. See [Decision 0078](decisions/0078-accept-reproducible-monocypher-quiet-target.md), [OT-139 evidence](../tests/hardware/OT-139-2026-08-25.md), and the [canonical build evidence](../tests/benchmarks/crypto/OT-139-OT005-MONOCYPHER-QUIET-TARGET-BUILD-EVIDENCE-V0.json).


### OT-138 host-only Monocypher boot/control classification

- Decision 0077 accepts a fabricated-only reproduction of the complete public OT-137 counter shape and proves the frozen host can exhaust its shared 512-byte pre-READY budget before the 250 ms START retry.
- The exact accepted build structurally shares USB Serial/JTAG between INFO-level startup console traffic and its later direct control protocol; application log suppression occurs only in app_main. The unretained OT-137 byte contents remain unconfirmed.
- The next gate is a host-only console-isolated quiet target plus two fresh matching BIN/ELF/map/sdkconfig builds. OT-138 creates no successor firmware, executable bundle, authority, hardware attempt, result, radio, Phase 2 completion, or score claim. V1 remains exact 43.75%/displayed 44%. See [Decision 0077](decisions/0077-classify-monocypher-boot-control-transport-conflict.md) and [OT-138 evidence](../tests/hardware/OT-138-2026-08-25.md).

### OT-137 OT-136-authorized execution abort

- Decision 0076 accepts the sanitized result of the single OT-136-authorized attempt. The non-consuming preflight verified and reset both exact Trail applications; the owner confirmed both logos before execution.
- Node A passed benchmark readback, then capture failed closed as `capture_failed` / `preamble_invalid`. Two 512-byte reads observed 1,024 bytes; 11 complete opaque pre-READY records remained within the accepted complete-record allowance, then remaining partial pre-READY data crossed the cumulative 512-byte bound before any frame. Node A restored/readback/reset exactly to Trail, Node B remained untouched on Trail, and the owner confirmed both logos after the abort.
- The authority is consumed and non-reusable. OT-137 passes 7/7 and the raw-byte audit passes 82/82. No benchmark result, timing, resource result, radio, selection, Phase 2 completion, support, regulatory, production, end-to-end, or score claim is added. V1 remains exact 43.75%/displayed 44%; the latest admitted benchmark remains OT-122. No further Monocypher hardware attempt is authorized. See [Decision 0076](decisions/0076-record-ot137-ot136-execution-abort.md), [OT-137 evidence](../tests/hardware/OT-137-2026-08-25.md), and the [sanitized abort receipt](../tests/benchmarks/crypto/OT-137-OT005-MONOCYPHER-EXECUTION-ABORT-RECEIPT-V0.json).

### OT-136 immutable OT-135 successor binding and one-attempt authority

- Decision 0075 accepts one executable bundle binding the exact OT-135 byte-bounded runner, unchanged strict parser/schema, fresh restoration-safe coordinator/private state, concrete adapter, exact benchmark application, and exact Trail restoration application.
- A fresh authority permits exactly one two-node application-only attempt from this workspace, is consumed on success or abort, is non-reusable, and remains unexecuted. The one-use guarantee is workspace-local operational state, not a global, hardware-backed, signed, or copy-proof mechanism.
- Coordinator, authority, and adapter suites pass 11/11, 10/10, and 14/14; OT-135 and frozen OT-132 pass 14/14 each, frozen OT-133 passes 11/11 + 10/10 + 14/14 + 7/7, and the raw-byte audit passes 81/81. No hardware, flash, benchmark, radio, result, selection, Phase 2 completion, support, regulatory, production, score, or website status changes. V1 remains exact 43.75%/displayed 44%. See [Decision 0075](decisions/0075-freeze-ot136-immutable-successor-binding-and-authority.md) and [OT-136 evidence](../tests/hardware/OT-136-2026-08-25.md).
### OT-135 host-only Monocypher byte-bounded preamble correction

- Decision 0074 accepts a fresh host-only successor while preserving OT-129 through OT-133 byte-for-byte. Complete opaque pre-READY records are bounded by the unchanged cumulative 512-byte budget and fixed control deadline; the independent eight-record ceiling is removed because the byte budget already bounds record count.
- Fourteen adversarial OT-135 groups admit nine fabricated records totaling exactly 512 bytes and 64 short records within budget, reject byte 513 and a frame after nine pre-READY records, preserve exact/duplicate/post-READY rules and privacy-safe counters, and pass the unchanged real 1,014-frame parser. The frozen OT-132 14-group suite and 71-input deterministic-byte audit also pass.
- No hardware, flash, benchmark, radio, execution authority, result, selection, Phase 2 completion, support, regulatory, production, secure-LoRa, end-to-end, score, or website status claim changes. V1 remains exact 43.75%/displayed 44%. Next require a new immutable executable binding and fresh explicit non-reusable one-attempt authority before any device access. See [Decision 0074](decisions/0074-host-only-monocypher-byte-bounded-preamble-correction.md) and [OT-135 evidence](../tests/hardware/OT-135-2026-08-25.md).
## 2026-08-24

### OT-134 deterministic Windows raw-evidence checkout

- Decision 0073 makes all known raw-SHA contract inputs deterministic across Windows checkouts: canonical LF, authoritative CRLF, and nine deliberately mixed-EOL files are preserved without changing any accepted bytes or hashes.
- The last green was OT-092 run 210. OT-093 run 211 was the first red with the older OTCBL0 signature; exact OTCAI failure began at OT-098 run 217. OT-098 exists, is 5,454 bytes versus MAX_BYTES 131,072, and matches its expected SHA-256. Unpinned Windows conversion alone produced the 5,494-byte mismatch.
- The first correction run 262 passed OTCAI 4/4 and OT-099 5/5 before exposing the same issue at OT-100. A new OTRBC0 audit now checks 69 frozen inputs and their existence, length, digest, EOL, BOM, final newline, and Git policy; focused OT-100 passes 6/6. Run 263 then exposed the separate depth-one checkout omission at the later OT-093 historical gate; complete-history checkout and an early regression now preserve the required OT-092/OT-093 objects, and the complete Windows matrix passes locally. No hardware, phone, firmware, accepted artifact, product capability, score, or website status changes. See [Decision 0073](decisions/0073-freeze-windows-raw-evidence-checkout-bytes.md) and [OT-134 evidence](../tests/hardware/OT-134-2026-08-24.md).

### OT-133 immutable successor execution abort

- Decision 0072 accepts the fresh coordinator/private-state boundary, OT-132 runner, adapter, strict parser/schema, exact benchmark image, exact Trail restoration image, and one non-reusable authority as one immutable successor bundle.
- The single attempt reached Node A benchmark readback, then failed closed as `capture_failed` / `preamble_invalid`: one 512-byte read held nine complete pre-READY records, exceeding the eight-record cap before any frame. Node A restored/readback/reset exactly to Trail, Node B remained untouched on Trail, and the owner confirmed both Trail logos.
- The authority is consumed. No result, radio, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added. V1 remains exact 43.75%/displayed 44%. Next correct and adversarially test the nine-record boundary host-only; no further Monocypher hardware attempt is authorized. See [Decision 0072](decisions/0072-record-ot133-immutable-successor-execution-abort.md) and [OT-133 evidence](../tests/hardware/OT-133-2026-08-24.md).

### OT-132 host-only Monocypher opaque-preamble correction

- Decision 0071 accepts a new host-only successor runner rather than changing the OT-129 transport bound into OT-130/OT-131 history. Complete pre-READY records may be opaque only within the unchanged eight-record/512-byte limits.
- Exact READY, frame-before-READY rejection, duplicate READY rejection, post-READY frame strictness, fixed deadlines, privacy-safe counters, and the unchanged real 1,014-frame parser remain enforced. OT-132 adversarial tests pass 14/14 and all frozen OT-129 through OT-131 regression gates pass. Fabricated opaque fixtures are not recovered hardware bytes and imply no physical root cause.
- No hardware, flash, benchmark, radio, authority, result, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added. OT-131 remains consumed. V1 remains exact 43.75%/displayed 44%; the next gate is a new immutable executable binding and fresh explicit one-attempt authority. See [Decision 0071](decisions/0071-host-only-monocypher-opaque-preamble-correction.md) and [OT-132 evidence](../tests/hardware/OT-132-2026-08-24.md).

### OT-131 executable Monocypher attempt abort

- Decision 0070 accepts the sanitized result of the one executable OT-131 attempt. Node A passed exact benchmark readback, then capture failed closed as `capture_failed` / `preamble_invalid`; the bounded diagnostics retain lifecycle `stable_continuous`, one reset/open/START write, 512 observed bytes, one complete line, and zero frame lines without retaining the preamble.
- Node A restored/readback/reset exactly to Trail. Node B was never benchmark-flashed and remained on Trail. Restoration completed, and the owner visually confirmed both Trail logos after the abort. The private journal and receipt remain unchanged and unpublished.
- The one-attempt authority is consumed and nonreusable. No result, radio, candidate or suite selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added. V1 remains exact 43.75%/displayed 44%; no further Monocypher hardware attempt is authorized. See [Decision 0070](decisions/0070-record-ot131-monocypher-execution-abort.md) and [OT-131 evidence](../tests/hardware/OT-131-2026-08-24.md).

### OT-130 immutable Monocypher execution bundle and one-attempt authority

- Decision 0069 accepts the host-only immutable bundle binding the exact OT-129 firmware inputs and six-file build tuple, START/READY transport, strict parser/schema, restoration-safe two-node coordinator, benchmark application, and exact Trail restoration image. Two fresh cache-disabled ESP-IDF 6.0.2 builds reproduced the same six artifacts with zero compiler warnings.
- Coordinator tests pass 11/11 and preparation/authority tests pass 11/11. A separate fresh authority grants exactly one non-reusable two-node application-only attempt, consumed on success or abort, with exact Trail restoration of every touched node; it is accepted but not executed.
- No hardware, flash, benchmark, radio, phone, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added. V1 remains exact 43.75%/displayed 44%. The next gate is only the OT-130-authorized two-node attempt with restoration of both nodes. See [Decision 0069](decisions/0069-freeze-monocypher-execution-bundle-and-one-attempt-authority.md) and [OT-130 evidence](../tests/hardware/OT-130-2026-08-24.md).

### OT-129 Monocypher START/READY protocol correction

- Decision 0068 accepts the computer-only successor target and transport: retrying exact START, drained READY-before-frame ordering, partial-byte accumulation across read timeouts, verified endpoint lifecycle, bounded startup chatter, privacy-safe failures/counters, the unchanged real 1,014-frame parser, and pinned ESP-IDF 6.0.2 compile-only validation pass.
- No hardware, flash, benchmark, radio, authority, selection, Phase 2 completion, or score claim was added. At that checkpoint an immutable firmware/runner/restoration binding and fresh authority remained required; OT-130 later supplies them without executing hardware. V1 remained exact 43.75%/displayed 44%. See [Decision 0068](decisions/0068-host-only-monocypher-start-ready-protocol-correction.md) and [OT-129 evidence](../tests/hardware/OT-129-2026-08-24.md).

### OT-128 Monocypher second corrective-retry execution abort

- Decision 0067 accepts the privacy-safe abort/restoration record. Both nodes passed exact installed-Trail readback; only Node A received and readback-verified the benchmark image, capture did not validate, and Node A restored/readback/reset exactly to Trail. Node B was never benchmark-written.
- A later non-writing reset succeeded on both devices and both USB endpoints returned. The private receipt does not classify the capture failure, so the physical root cause remains unconfirmed; source inspection requires a start-ready handshake, partial-byte accumulation, verified endpoint lifecycle, and privacy-safe failure categories before any fresh authority.
- After the immutable receipt was published, the owner visually confirmed both Trail displays on. This later restoration observation does not rewrite the receipt and admits no benchmark result.
- Decision 0066 was consumed and nonreusable. At that checkpoint, no further Monocypher hardware attempt was authorized; OT-130 later grants one fresh unexecuted attempt. No benchmark result, radio, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added; V1 remains exact 43.75%/displayed 44%. See [Decision 0067](decisions/0067-record-monocypher-second-corrective-retry-abort.md) and [OT-128 evidence](../tests/hardware/OT-128-2026-08-24.md).

### OT-127 one-time Monocypher second corrective-retry authority

- Decision 0066 grants exactly one fresh, non-reusable two-node application-only attempt after OT-126 consumed Decision 0064. The authority binds immutable OT-125/OT-126 lineage, OT-123 preparation, exact benchmark/Trail images, and successor runner SHA-256 `ff81188b1f211aaf504192d3827147b2f572b29e895e45eeeee1bc505ffb5438`.
- The capture deadline is fixed at 180 seconds with no CLI override. Each fresh handle keeps a 10-second first-frame grace under one non-restarting deadline, no reopen occurs after any accepted frame, and both preflight devices are verified and reset before journal/write even on failure. Authority tests pass 8/8 and runner tests pass 34/34.
- Hardware execution remains pending this published authority. No benchmark result, radio, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added; V1 remains exact 43.75%/displayed 44%. See [Decision 0066](decisions/0066-one-time-monocypher-second-corrective-retry-authority.md) and [OT-127 evidence](../tests/hardware/OT-127-2026-08-24.md).

### OT-126 Monocypher corrective-retry execution abort

- Decision 0065 accepts the privacy-safe abort/restoration record. Both nodes passed exact installed-Trail readback; only Node A received and readback-verified the benchmark image, no frame was accepted, and Node A was restored/readback/reset exactly to Trail. Node B was never rewritten.
- The OT-125 capture window could abandon a fresh handle before the firmware's first frame and its abort path did not reset an untouched preflight node. A final non-writing hard reset returned both devices to normal runtime, both USB endpoints returned, and the owner observed both Trail displays on.
- Decision 0064 is consumed and nonreusable. No Monocypher result, radio, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added; V1 remains exact 43.75%/displayed 44%. See [Decision 0065](decisions/0065-monocypher-corrective-retry-execution-abort.md) and [OT-126 evidence](../tests/hardware/OT-126-2026-08-24.md).

### OT-125 one-time Monocypher corrective-retry authority

- Decision 0064 grants exactly one fresh, non-reusable two-node application-only Monocypher five-of-eight retry after the consumed OT-124 attempt. The authority binds the OT-124 abort, immutable OT-123 preparation, exact benchmark/restore images, and corrected runner SHA-256 `47022c46ce6d911998b5457516e250e3dec7dcc8dbe1e0c8e799a0cacfc23150`.
- The runner now completes an esptool hard reset before opening a fresh Windows serial handle, never clears the new handle, and allows exactly one second reset/open cycle only before the first accepted frame. Configured re-enumeration plus all open retries remain below the firmware's fixed startup delay. Authority/abort validation passes 7/7 groups and runner validation passes 30/30 groups.
- Hardware execution is pending exactly two USB endpoints and visible reset of both displays. No benchmark result, radio, selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added. V1 remains exact 43.75%/displayed 44%. See [Decision 0064](decisions/0064-one-time-monocypher-corrective-retry-authority.md) and [OT-125 evidence](../tests/hardware/OT-125-2026-08-24.md).

### OT-124 Monocypher comparison execution abort

- Decision 0063 accepts the sanitized abort receipt only. Both anonymous nodes passed exact installed-Trail readback. Node A then passed exact benchmark write/readback, but bounded serial capture ended without an accepted frame; Node A was restored, readback-verified, and reset to exact Trail. Node B remained untouched after preflight.
- No Monocypher frame, timing, primitive, resource, or comparative result was admitted. No radio or phone was used. The capture timeout is observed without claiming a confirmed root cause.
- Decision 0059 is consumed and nonreusable. The private failed-attempt journal and receipt remain unchanged and unpublished. No selection, Phase 2 completion, support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added; V1 remains exact 43.75%/displayed 44%. See [Decision 0063](decisions/0063-monocypher-comparison-execution-abort.md) and [OT-124 evidence](../tests/hardware/OT-124-2026-08-24.md).
## 2026-08-23

### OT-123 Monocypher comparison benchmark preparation

- Decision 0062 accepts the computer-only Monocypher 4.0.3 five-of-eight comparison preparation. The closed target/parser expects 1,014 frames, and the fail-closed runner pins the reviewed benchmark digest, existing bounded authority, application-only offset, exact Trail restore image, conservative ROM path, exact OT-122 continuation receipt, and fixed private recovery journal. Both installed Trail applications must be read back and hash-verified before that journal or any write exists.
- Two fresh, initially absent, cache-disabled and network-disabled ESP-IDF 6.0.2 builds completed with zero compiler warnings and reproduced the same 186,640-byte image SHA-256 `5e075fb791a658546fca714fc60de095ecbf14f7c443f414d3ac8642965a3b64` plus identical ELF, map, sdkconfig, and official JSON2 tuples. Path-independent normalized receipts are identical; focused validation passes 66 checks/groups. The mandatory gate pins official RFC 8032 Ed25519 and RFC 8439 ChaCha20-Poly1305 known-answer vectors plus low-order X25519 all-zero rejection.
- `OTMRAC0/v0` freezes a matched candidate-versus-no-candidate resource formula and rejects file lengths, archives, symbols, Trail, and OT-093 as false controls. Candidate absolute JSON2 values are retained with complete .noinit and TLS accounting, but the control is not built; both resource deltas remain null and unadmitted. The old positive-only validator cannot admit the signed result; a successor is required.
- No device, flash, benchmark execution, radio, selection, Phase 2 completion, support/compatibility/regulatory/production claim, or score change is added. V1 remains exact 43.75%/displayed 44%. See [Decision 0062](decisions/0062-monocypher-comparison-benchmark-preparation.md) and [OT-123 evidence](../tests/hardware/OT-123-2026-08-23.md).
### OT-122 bounded libsodium Noise XK and runtime-resource checkpoint

- Decision 0061 records the second bounded Phase 2 checkpoint. Both admitted anonymous nodes passed all eight Espressif libsodium operations, including complete benchmark-only Noise XK, with 100 data-cache-conditioned and 100 warm samples per operation.
- Both nodes measured 0 bytes peak dynamic internal-heap use, 4,312 bytes maximum use of the 8 KiB worker stack, and 0 watchdog resets. Noise XK medians were 116,256 us conditioned on both nodes and 116,255/116,256 us warm.
- The 293,120-byte benchmark image has SHA-256 `665dd55e5e21c3af7639ee2d1e0765b52250b3f3243692bb46baabe80ec1d973`; the privacy-safe receipt SHA-256 is `2b023c640bfbec8ad6eb5d1d63d65e8f1ad75dcfe593566aba6b3d468355a178`. Both nodes were restored and verified to the exact Trail image.
- The receipt remains `phase_two_complete=false` and `radio_used=false`. Other candidates, radio, matched linked-flash/static-RAM admission, Phase 3, and explicit selection remain open. No support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added; V1 remains exact 43.75%/displayed 44%.

### OT-121 bounded libsodium local-primitives checkpoint

- Decision 0059 grants one bounded Phase 2 execution session; Decision 0060 records only the privacy-safe `OT121LPER1/v1` checkpoint. The public receipt SHA-256 is `731824641945c9930e2afc401ea583154dedf6051fcb1ede0f3b165fb8c1eb7f`.
- Both admitted anonymous experimental nodes passed all seven Espressif libsodium local primitives with 100 data-cache-conditioned and 100 warm samples per operation. Both benchmark readbacks, captures, exact Trail restorations, restore readbacks, and resets validated.
- The 288,448-byte benchmark image has SHA-256 `405a1ac4b508d591aa70e4ba2c76c1ffcd6e90cdee1489802182573b530def31`; the accepted sdkconfig remains exact SHA-256 `b4fb46a1d2fa27953a9e9f02cd87da8be60c09d7f5e3ef00905839f7f38f2f9f`. A 3,584-byte main-task stack overflow was corrected with a core-pinned 8 KiB benchmark worker without changing that sdkconfig.
- The receipt records `phase_two_complete=false` and `radio_used=false`. Other candidates, Noise XK, radio, resource measurements, Phase 3 admission, and explicit selection remain open. No support, compatibility, regulatory, production, secure-LoRa, end-to-end, or score claim is added; V1 remains exact 43.75%/displayed 44%, and the historical baseline remains exact 31.75%/displayed 32%. See [Decision 0060](decisions/0060-bounded-libsodium-local-primitives-checkpoint.md) and [OT-121 evidence](../tests/hardware/OT-121-2026-08-23.md).

## 2026-08-22

### OT-120 retained candidate import/build admission

- Accepted the exact retained import/build graphs and evidence for Espressif libsodium, ESP-IDF mbedTLS/PSA, and Monocypher plus append-only atomic `OTCIBA1/v1`. Graph raw SHA-256 values are `c939dbc7...`, `7338e238...`, and `9e59ab26...`; admission raw/canonical SHA-256 is `90af3196...` / `0c55f498...`.
- Each candidate completed two independent, initially absent, cache-disabled and component-manager-network-disabled ESP-IDF 6.0.2 builds. All six builds returned zero with zero compiler warnings, reproduced the accepted OT-107 sdkconfig, retained every admitted operation anchor, and produced equal two-run artifact tuples.
- Source/API-configuration/import counts advance atomically to `3/3/3`; phase 0 and phase 1 are complete. Measurement remains false and blocked only by absent fresh benchmark execution authority. Libsodium remains structurally eligible but unselected; mbedTLS/PSA and Monocypher remain five-of-eight, comparison-only, and structurally nonselectable.
- No benchmark, hardware, flash, radio, key/entropy operation, suite/wire selection, secure-LoRa, Packet V1, support, compatibility, regulatory, physical, or score claim is added. Android remains 60%; V1 exact 43.75%/displayed 44%; baseline exact 31.75%/displayed 32%. See [Decision 0058](decisions/0058-retained-candidate-import-build-admission.md) and [OT-120 evidence](../tests/hardware/OT-120-2026-08-22.md).

### OT-119 second measurement-node exact-profile admission

- Accepted privacy-safe `OTRTPR0/v0`, exact second-node `OTRTPE1/v1`, and append-only `OTRTPA1/v1`. Receipt raw/canonical SHA-256 is `16e69159aed7b9e7d9304cd7cc16d25b7205fc9283ee7751f26b3b9580df5f7c` / `e89f3e027f695d88e764af01b1e032b360a23455a7122121833720d2fbf7adf7`; evidence is `0e8a9862091f7a1c58630bb64fc9250bdb24bddfdf8c09856629dd7dc73255e1` / `7f470316d446cdc3be5a878580418c08bff628e703dd8f419aa5e83f9001d223`; admission is `afd3d8b17f80c49560f9fad71e93703ef6d142ee538146fc5829b2a0799d0e36` / `0eff2d934891f36999bdafb2a14ffc755b258c19bccb96a5a8d96db06105a443`.
- Independently bound owner-selected `OT-DEV-002` to ESP32-S3 revision v0.2, 40 MHz crystal, 16 MiB flash, 2 MiB embedded PSRAM, and same-unit `HTIT-WB32LAF` / `V4.2` markings. The normal `ot_bench` heartbeat returned after transient ROM entry. Raw probe/photo data, port, identifiers, paths, and EXIF/location are not retained; no flash or raw eFuse content was read.
- The exact-profile registry now contains two independently evidenced units. Phase 0 is complete, counts remain `3/3/0`, and measurement remains false with exactly two blockers: absent retained candidate import/build admissions and absent fresh benchmark execution authority. Ten focused adversarial groups pass.
- No firmware/persistent-state change, flash, radio, key/entropy operation, candidate import/build, benchmark, suite/wire selection, secure-LoRa, Packet V1, support, compatibility, regulatory/range, or score claim is added. Android remains 60%; V1 exact 43.75%/displayed 44%; baseline exact 31.75%/displayed 32%. See [Decision 0057](decisions/0057-second-measurement-node-exact-profile-admission.md) and [OT-119 evidence](../tests/hardware/OT-119-2026-08-22.md).

### OT-118 partial Monocypher API/configuration admission

- Accepted exact host-only `OTCAPIOE0/v0`, `OTCAPI0/v2`, and append-only `OTMAPIA0/v0` evidence for Monocypher 4.0.3 under the frozen OT-108, OT-116, and OT-117 boundaries.
- Two fresh configuration-only runs reproduce the exact 106,913-byte OT-107 Monocypher sdkconfig. Ed25519 sign/verify, X25519, and ChaCha20-Poly1305 encrypt/decrypt are admitted; SHA-256, HKDF-SHA256, and Noise XK remain unavailable. The benchmark-only API adapter passes 4/4 strict host groups, and the admission suite passes 8/8 adversarial groups.
- Counts advance to `3/3/0`; all candidate API/configuration registries are populated. Monocypher and mbedTLS/PSA remain partial, comparison-only, and structurally nonselectable; libsodium remains structurally eligible but unselected and unauthorized. Phase 0 remains incomplete only on the second node's exact profile, and all retained import/build admissions plus fresh benchmark authority remain absent.
- No retained candidate import/build, benchmark, device, flash, radio, production key/entropy operation, suite/wire selection, secure-LoRa implementation, physical evidence, or score credit is added. See [Decision 0056](decisions/0056-host-only-monocypher-api-configuration-admission.md) and [OT-118 evidence](../tests/hardware/OT-118-2026-08-22.md).

### OT-117 complete libsodium API/configuration admission

- Accepted exact host-only `OTCAPIOE0/v0`, `OTCAPI0/v2`, and append-only `OTLAPIA0/v0` evidence for Espressif libsodium 1.0.22 under the frozen OT-108 and OT-116 boundaries.
- Two fresh configuration-only runs reproduce the candidate-specific OT-107 sdkconfig. All eight fixed operations are structurally eligible, including the separately hash-bound benchmark-only `OTNXK0/v0` Noise XK composition; its strict C11/C++20 fixture passes 4/4 groups, and the admission suite passes 10/10 adversarial groups.
- Counts advance to `3/2/0`. Libsodium is structurally selection eligible but is not selected and execution remains unauthorized. Phase 0 remains incomplete pending Monocypher API/configuration and the second node's exact profile; all retained import/build admissions and fresh benchmark authority remain absent.
- No retained candidate import/build, benchmark, device, flash, radio, production key/entropy operation, suite/wire selection, secure-LoRa implementation, physical evidence, or score credit is added. See [Decision 0055](decisions/0055-host-only-libsodium-api-configuration-admission.md) and [OT-117 evidence](../tests/hardware/OT-117-2026-08-22.md).

### OT-116 successor crypto readiness review and phased benchmark plan

- Accepted append-only `OTCBR1/v0`: all six historical OT-094 requirements have exact accepted closure evidence, while benchmark measurement remains blocked rather than being inferred ready.
- Froze immutable `OTCBX1/v1` as a phased, fail-closed procedure: candidate-specific API/configuration admission, retained import/build admission, then exact-target measurement only under fresh separate authority.
- Counts remain `3/1/0`. The current mbedTLS/PSA five-of-eight evidence is comparison-only and structurally nonselectable; libsodium and Monocypher still need candidate-specific evidence, and every executable candidate still needs accepted import/build evidence, and the second measurement node still needs exact-profile admission.
- Host validation covers parent pins, candidate/configuration/radio invariants, partial-comparison boundaries, authority and claim denial, privacy, parser limits, and deterministic plan semantics. No candidate was imported or built, no hardware or radio was used, no cryptography was selected, and no score changed. See [Decision 0054](decisions/0054-successor-crypto-benchmark-readiness-and-execution-plan.md) and [OT-116 evidence](../tests/hardware/OT-116-2026-08-22.md).

## 2026-08-21
### OT-115 two-device compact-footer install and acceptance

- Added content-aware view ownership so a footer pixel change redraws under an unchanged BLE phase while an identical complete view remains suppressed; invalid footer frames fail closed.
- The pinned ESP-IDF 6.0.2 build produced a 473,152-byte application with SHA-256 `0C40AEB6C95ADE9940AA21065CBC73A72DCD82E96ADE9D13126693147FEB5741` and 91% of the smallest application slot free.
- Automatic full-image write, hash verification, and hard reset passed on both Heltec test units. Both emitted bounded OpenTrail heartbeats. Owner-provided views show both OLEDs lit, and a clear close view accepts `BAT:--% GPS:-- BLE:A` with no traffic arrow; the views were not copied into the repository.
- BLE advertising is the only live footer field accepted here. Battery, GNSS satellites, and LoRa activity remain unbound placeholders. OT-114 remains historical radio evidence; no support, regulatory, production, end-to-end, or score claim changes. See [OT-115 evidence](../tests/hardware/OT-115-2026-08-21.md).
### OT-114 US915 direct-radio profile evidence admission

- Accepted strict `OTRPE1/v1` physical evidence and append-only `OTRPA1/v1` admission under the corrected OT-113 executable successor contract.
- The exact two-node close-bench run reconciles 242/242 probe/data frames and 240/240 acknowledgements with zero loss, duplication, corruption, or unexpected traffic; per-frame DATA/ACK hashes, RSSI/SNR, device-monotonic RTT, 220 exact 2,318 ms bounds for 163-byte DATA, 20 exact 2,452 ms bounds for 255-byte DATA, local 256-byte no-transmit rejection, and post-restart profile retention all pass.
- The final 216,112-byte image passes the ESP-IDF 6.0.2 build and nine focused source groups. Strict validators, independent reconstruction, eight OT-113 adversarial groups, and six OT-114 adversarial groups pass.
- This closes only `direct_radio_mtu_phy_region_unresolved`. Counts remain `3/1/0`; readiness and progress values do not advance pending a successor readiness decision and new executable benchmark plan. No EIRP, regulatory, range, support, compatibility, secure-LoRa, Packet V1, production, benchmark, or selection claim is added. See [Decision 0053](decisions/0053-admit-us915-direct-radio-profile-evidence-v1.md) and [OT-114 evidence](../tests/hardware/OT-114-2026-08-21.md).

### OT-113 executable US915 direct-radio profile contract

- Froze corrected strict `OTRPX1/v1`, replacing only OT-110 execution preconditions that were unsuitable for disposable test nodes while preserving all historical evidence and claim boundaries.
- Added explicit session lifecycle, exact DATA/ACK receipt reconciliation, device-monotonic RTT, fixed timeout components, bounded recovery through the ROM bootloader plus committed source/image, and privacy-safe two-node execution requirements. See [Decision 0052](decisions/0052-host-only-us915-direct-radio-profile-execution-contract-v1.md) and [OT-113 evidence](../tests/hardware/OT-113-2026-08-21.md).

### OT-112 identical-node Heltec V4 direct-radio diagnostic

- Corrected the live-boot SPI lifecycle defect by binding RadioLib HAL `init()`/`term()` to the target SPI begin/end operations; the full ESP-IDF build and 10 focused source groups pass.
- Flashed the same 210,816-byte image (`A50B6F19C728CC8FE40256CF5786385BDA0F34AF35EA3BD65326A03CFF7D3E6D`) to both V4.2 bench nodes. Both booted receive-only with `ready=yes`, `armed=no`, and the fixed 915 MHz profile.
- Controlled OTD1 frames passed A→B and B→A at 17 total wire bytes and exactly 163 total wire bytes; each node ended at `rx=2`, `tx=2`, `armed=no`.
- This closes the bounded OT-112 diagnostic, not the OT-110 acceptance contract. Stress, measured ceiling, rejection, latency, RSSI/SNR recording, restart persistence, RF output/EIRP, regulatory acceptance, compatibility, and support remain open; readiness and progress values do not change. See [OT-112 evidence](../tests/hardware/OT-112-2026-08-21.md).

### OT-110 US915 direct-radio profile evidence contract

- Accepted strict host-only `OTRPF0/v0`, canonical SHA-256 `d5b44cea761b12ad6422be250bf0a827469441643d6f5e944932a91cc92b68d9` / raw SHA-256 `8af36e000d5cd0478d1a829fb5a1f2b330cdf09bad188445d30579c348f7e2e1`, as the contract for future evidence resolving the US915 direct-radio region/MTU/full-PHY requirement.
- Froze a two-node evidence sequence covering exact per-node firmware/configuration/radio-adapter/antenna/profile readback, successor recovery evidence, bidirectional 1-byte, 163-byte protocol-test, measured-ceiling, 256-byte local-rejection, restart-persistence, packet-integrity, latency, RSSI/SNR, close-bench, timeout, and airtime evidence. The peer identity must be resolved independently before execution.
- All profile values remain unmeasured. A privacy-safe read-only USB preflight observed two connected ESP32 candidates; the owner confirmed the generic candidate is the other Heltec and both antennas are attached. No device state change, firmware build, flash, radio transmission, physical radio evidence, regulatory claim, benchmark authority, or selection authority was added. Fresh authority and regulatory preflight remain mandatory before future hardware work.
- `direct_radio_mtu_phy_region_unresolved` remains the sole blocker; counts stay `3/1/0`; readiness remains blocked; and every progress value remains unchanged. See [Decision 0051](decisions/0051-host-only-us915-direct-radio-profile-evidence-contract.md), the [contract](../tests/benchmarks/crypto/OT-110-OT005-US915-DIRECT-RADIO-PROFILE-EVIDENCE-CONTRACT-V0.json), and [OT-110 evidence](../tests/hardware/OT-110-2026-08-21.md).

### OT-109 mbedTLS/PSA API/configuration evidence admission

- Accepted exact generated host-only `OTCAPIOE0/v0` operation evidence, canonical SHA-256 `6a17a6f5a753a19d2d78d7cb6f0c757ef9791e0bf2e953e27afc3eccb04f27ed` / raw SHA-256 `ea85f548deee36ca34241747cdf567036febfb9eecd88d9e134d3383edf2379e`, and `OTCAPI0/v2` candidate evidence, canonical SHA-256 `22975ac7fbd3c9faab1ae0c9fa952a58dc4a7a893de3cc74604182b3492fe1f8` / raw SHA-256 `67532e10704d02489b72a72ef55607743c00a5bd8504276750931b5d986f6155`.
- Two fresh, initially absent, component-manager-disabled configuration-only runs reproduced the exact 106,921-byte OT-107 mbedTLS/PSA sdkconfig SHA-256 `9fc68f61f2fd5ce5f277c3050bdb33e520038349100d60ac142df9fe37d91686`. No candidate source was copied or compiled.
- Accepted append-only `OTCAPIA0/v0`, canonical SHA-256 `fed7b009a97a60678b2dfbba23d933b974aa0fec46d0b460ac7eb221e91931dd` / raw SHA-256 `0311b8b264d264d4a005ac9be8531c06175521362ed54ac9f40bdef1fd7a5df0`. X25519, SHA-256, HKDF-SHA256, and ChaCha20-Poly1305 encrypt/decrypt are admitted for comparison measurement; Ed25519 sign/verify and Noise XK remain unavailable. Five-of-eight partial coverage is structurally nonselectable.
- Counts become `3/1/0`; the mbedTLS/PSA API/configuration requirement closes, while `direct_radio_mtu_phy_region_unresolved` remains the sole readiness blocker. Readiness remains blocked, no execution or selection is authorized, and all progress values remain unchanged. See [Decision 0050](decisions/0050-host-only-mbedtls-psa-api-configuration-admission.md), the [operation bundle](../tests/benchmarks/crypto/OT-109-OT005-MBEDTLS-PSA-API-CONFIG-OPERATION-EVIDENCE-V0.json), [candidate evidence](../tests/benchmarks/crypto/OT-109-OT005-MBEDTLS-PSA-API-CONFIG-EVIDENCE-V2.json), [admission](../tests/benchmarks/crypto/OT-109-OT005-MBEDTLS-PSA-API-CONFIG-ADMISSION-DELTA-V0.json), and [OT-109 evidence](../tests/hardware/OT-109-2026-08-21.md).
- Nine focused adversarial groups, exact raw-byte tamper rejection, independent review, publication-safety checks, and the complete host gate (exit zero, session `22143`) pass. The aggregate gate's existing privacy-safe USB loader precheck is separate from OT-109 and added no device, flash, radio, or physical evidence to this increment.

### OT-108 versioned per-candidate API/configuration acceptance contract

- Accepted append-only `OTCAC0/v1`, canonical SHA-256 `ccdb11e19031a4a01c717e30c172332c5e71ca79ee2b36b721277e55ca9a6c22`, raw SHA-256 `575e8747cdba643f2abb6f3252a62adbf3f12a9faaa46ca1d4bf4ce8bd9d23f3`.
- Bound each candidate to its distinct OT-107 generated sdkconfig and accepted source evidence. Future complete eight-operation evidence may be structurally selection-eligible without granting selection; strict nonempty partial evidence is comparison-only, measurable only for evidenced operations, and nonselectable.
- Nine focused adversarial groups cover exact identity/counts, per-candidate configuration substitution, complete/partial partitions, partial-primary and selection/execution rejection, unsupported-operation evidence, empty independent registries, readiness integration, and historical OT-094 through OT-107 preservation.
- Accepted no API/configuration evidence and granted no import/build/benchmark/device/radio/key/selection authority. Counts remain `3/0/0`, OT-096 remains 5/8, the same two blockers remain, readiness remains blocked, and all progress values remain unchanged. See [Decision 0049](decisions/0049-versioned-per-candidate-api-configuration-acceptance-contract.md) and [OT-108 evidence](../tests/hardware/OT-108-2026-08-21.md).


### OT-107 final per-candidate build-configuration admission

- Accepted owner-approved proposal raw SHA-256 `f9072a602a9c139b1e7728735db04cc270720bc37e0429c22bcdb0cd56202a15`, exact configuration-generation evidence raw SHA-256 `0c1b8cb574a210c6123b82b565e6ea8e12cee59bacd6ab4b94b293ddf9d2dfbc`, and append-only admission raw SHA-256 `3d71dfb02b6fd25e0881ac63cc085174c2cdd7e5ac2cd1e12c320ec34928f5a2`.
- Two fresh, initially absent, component-manager-disabled configuration-only runs per candidate reproduced exact generated sdkconfig pairs for native-SHA libsodium, ChaCha20/ChaChaPoly-enabled mbedTLS/PSA, and the Monocypher core-plus-optional-Ed25519 source requirement. No candidate source was copied or compiled.
- Closed only `final_candidate_build_configuration_unresolved`. The mbedTLS/PSA API/configuration and direct-radio region/MTU/full-PHY requirements remain open; history retains six/prior five/prior four/prior three/current two states, counts remain `3/0/0`, OT-096 remains 5/8, and readiness remains blocked.
- No candidate import/build, benchmark, hardware/device/radio/key operation, selection, packet-v1, support, regulatory, physical, continuing-authority, or score claim was added. Android stays 60%, V1 exact 43.75%/displayed 44%, baseline exact 31.75%/displayed 32%, and V1.5/V2 remain unmeasured. See [Decision 0048](decisions/0048-host-only-final-candidate-build-configuration-admission.md) and [OT-107 evidence](../tests/hardware/OT-107-2026-08-21.md).


### OT-106 Heltec compact-footer build integration

- Promoted the accepted OT-101/OT-101A implementation into the production UI component and linked it into the Heltec V4 bench target. The build-linked footer is `BAT:--% GPS:-- BLE:<S/A/C/R/E>` with a blank five-column direction field; terminal BLE errors retain compact `BLE:E`, while the startup logo and explicit full-screen `SELF CHECK FAIL` path remain separate.
- No live battery, GNSS, or LoRa-activity source is bound. Two fresh, initially absent, cache-isolated pinned ESP-IDF v6.0.2 builds used the exact 309-file staged input, exited zero with zero warnings, reproduced the same ordered seven artifacts, built a 473,024-byte application, and left 4,704,320 bytes free in the verified 5,177,344-byte smallest application slot. Aggregate SHA-256 is `3ba1145cf56cdad3447ce4a1a01c1098e2e78f2c2ffaa8e5378bc4f911b59dc9`.
- Preserved all five accepted OT-093 files byte-for-byte. Its immutable historical mixed-EOL raw digest `3837dbce...` is non-reconstructible because no per-line map was retained; the successor's deterministic Git-blob transforms separately reproduce distinct checkout aggregate `c84ba0e3...` and do not replace or reconstruct `3837dbce...`.
- Focused footer, adapter, startup, target, successor, evidence, and tamper gates passed; independent audit cleared the slice and full Test-Host session 99300 passed. No hardware/device access, flash/erase, radio/BLE/key/entropy/benchmark operation, physical-display/live-telemetry/support/readiness/configuration/crypto/regulatory/score claim was added. Three current readiness requirements remain; Android stays 60%, V1 exact 43.75%/displayed 44%, baseline exact 31.75%/displayed 32%. See [OT-106 evidence](../tests/hardware/OT-106-2026-08-21.md).
### OT-105 pinned ESP-IDF mbedTLS/PSA source-lock admission

- Accepted exact `OTCSLE0/v1` evidence SHA-256 `ae12ad7da6702ac85092e9cb8ad793b749871153fadee8b1a276e5a46b036e49`, strict `OTMPSLA0/v0` admission SHA-256 `26b6acdc9928eb9510a0baed53c609a4f9a23288155636c6462747745f28ac85`, and project-lock SHA-256 `12f8699d8d286a484e054df186fb0e8c97b75263d23caf4bd77ed48082e9c7ab`.
- Covered all 3,551 source and 198 glue files exactly once. Zero patches means only zero OpenTrail-applied patches after the pinned Espressif gitlink; Espressif/upstream divergence is unassessed.
- Counts become `3/0/0`; no blocker closes. Historical six/prior five/prior four/prior three/current three states remain; OT-096 stays 5/8 and the composite API/configuration blocker remains open.
- Direct, focused 9, generic 17, static 17, deterministic nine-output, publication, independent-review, and full Test-Host session 76051 gates pass. No acquisition/copy/import/build/API eligibility/device/radio/key/benchmark/selection/legal/support/physical/score claim was added. V1 exact43.75%/display44%; baseline31.75%/display32%. See [Decision 0047](decisions/0047-host-only-mbedtls-psa-source-lock-admission-delta.md) and [OT-105 evidence](../tests/hardware/OT-105-2026-08-21.md).

### OT-101A host-only compact-footer adapters

- Added pure target-neutral adapters under `tests/host_support` from the existing power assessment and BLE runtime status into the accepted OT-101 footer contract; OT-101 remains `partial`.
- Valid battery percentages reconstruct the original sample time from the assessment time, while a separate render time controls freshness. Delayed composition preserves and expires the old sample; unavailable or invalid assessments, out-of-range percentages, unsafe unsigned subtraction, and render time before assessment time fail closed.
- BLE maps dormant, waiting-for-host-sync, advertising, connected, restart-wait, and contained to `-`, `S`, `A`, `C`, `R`, and `E`. Terminal errors take precedence; unknown phases fail closed to unavailable. Composition intentionally provides no GPS source and uses an unsupported activity owner, so it renders `GPS:--` with a blank direction field.
- Ten C++17 warnings-as-errors adapter groups, the existing twelve footer groups, and the corrected complete host gate all pass (exit zero, session 17704). There is no firmware or target wiring, renderer/OLED, battery sensor, GNSS, BLE transport, radio-event or accepted real-traffic binding, target build, device access, flash, telemetry, traffic, physical-display, support, regulatory, or score evidence. V1 progress is unchanged. See [OT-101A evidence](../tests/hardware/OT-101A-2026-08-21.md).

### OT-101 host-only compact status footer prototype

- Advanced OT-101 from planned to partial with a target-neutral prototype/contract under `tests/host_support`; it remains deliberately outside the firmware tree.
- Formatted the owner-finalized `BAT:100% GPS:12 BLE:C` fields in one exact 128-column by 8-row page. Invalid, unavailable, stale, future, and out-of-range battery/GPS observations fail closed to `--`; BLE is limited to documented `-`, `S`, `A`, `C`, `R`, and `E` codes.
- Added one arrow field with host-injected latest-event semantics: `↑` for TX, `↓` for RX, equal-time replacement accepted, regressive time rejected, and blank while idle, unsupported, future-dated, expired, or cleared. No accepted real-transport source is wired.
- Twelve focused C++17 warnings-as-errors groups and the complete host gate pass (exit zero, session 4000), including both publication-safety gates and the Windows tail. There is no target renderer/OLED, battery/GNSS/BLE/radio binding, firmware or target build, device access, flash, telemetry, traffic, physical-display, support, regulatory, or score evidence. V1 progress is unchanged. See [OT-101 evidence](../tests/hardware/OT-101-2026-08-21.md).

## 2026-08-20

### OT-103 exact received target-profile admission

- Accepted exact `OTRTPE0/v0` received-target evidence, SHA-256 `517809caf31250d126cc3619f9d05386a92811a594dca0087d9acbf1b671147e`, and strict append-only `OTRTPA0/v0`, raw SHA-256 `98cce120cadc1bddf5851f1480ae181488e17277ba0a2c8c8c38a70a062be105`, for `OT-DEV-001`.
- Bound Heltec Automation WiFi LoRa 32 V4 / `HTIT-WB32LAF` / received `V4.2` / ESP32-S3R2 v0.2 / 16 MiB flash / 2 MiB PSRAM from five owner-supplied photos, existing OT-059/OT-061 evidence, and the official V4.2.0 datasheet. Raw photos/PDF, local paths, EXIF/location data, and private identifiers are not retained.
- Preserved official Table 1.5 `868-928 MHz`, Table 3.5.1 `863-928 MHz`, and package `HF 863-928` literals separately; no checkbox state, electrical front-end/antenna proof, region selection, regulatory acceptance, compatibility, or support claim follows.
- Closed only `exact_received_target_profile_unresolved`. Historical six-blocker and prior current four-blocker states remain recorded; three current requirements remain, readiness stays blocked, and crypto source/API-config/import counts remain `2/0/0`.
- Seven focused groups, the full host gate (exit zero, session 19027), publication-safety scans, and independent review pass. No final configuration, firmware/device/flash/radio/key action, benchmark, selection, packet-v1, continuing authority, or score was added. Android 60%; V1 exact 43.75%/display44%; baseline exact31.75%/display32%; V1.5/V2 unmeasured. See [Decision 0046](decisions/0046-exact-received-target-profile-admission-delta.md) and [OT-103 evidence](../tests/hardware/OT-103-2026-08-20.md).

### OT-102 exact Monocypher source-lock admission

- Accepted exact `OTCSLE0/v1` source evidence, SHA-256 `fe037820304103f7ca2253665076e4dc41740598ca9742ba8d45f6ec64ebc06f`, and strict host-only `OTMSLA0/v0`, raw SHA-256 `6dbeeac0266f9e6dd90265cdd71a721acfd36b4308dcb87180bd9d7c24c77e52`.
- Retained all 161 Monocypher 4.0.3 upstream Git blobs under a complete canonical acquisition/tree/license/SPDX/transitive/zero-patch/project-lock chain. The owner selected `BSD-2-Clause`; no legal-clearance or compatibility claim follows.
- Accepted one Monocypher source lock and closed only `monocypher_source_lock_absent`. Historical six-blocker and prior five-blocker states remain recorded; four current requirements remain. The accepted source count is two, while every API/configuration and candidate-import anchor remains empty.
- Seven focused groups, exact 161/161 staged source comparison, publication-safety checks, the complete host gate, and independent review pass. No firmware import/build, crypto/device/radio/key action, benchmark, selection, packet-v1, physical evidence, authority, or score was added. Android 60%; V1 exact 43.75%/display44%; baseline exact31.75%/display32%; V1.5/V2 unmeasured. See [Decision 0045](decisions/0045-monocypher-source-lock-admission-delta.md) and [OT-102 evidence](../tests/hardware/OT-102-2026-08-20.md).

### OT-100 exact libsodium source-lock admission

- Accepted host-only `OTCSLA0/v0`, raw SHA-256 `df595f2d07ba1b5d0a9bdf70237b1f0ea5a01fe8cb5a63ffb3575fe484faede0`, and result `LIBSODIUM-1.0.22-SOURCE-LOCK-ADMITTED-HOST-ONLY; FIVE-OTCBR0-REQUIREMENTS-REMAIN; NO-API-CONFIG-OR-IMPORT-ACCEPTANCE; OTCBR0-READINESS-BLOCKED`.
- Bound unchanged OT-097 policy and OT-099 evidence and accepted only exact libsodium 1.0.22 source evidence. API/configuration and import anchors remain empty.
- Preserved historical OT-094/OT-097 six-blocker evidence while recording five current unresolved requirements. Readiness remains blocked; no target/final-config/device/flash/radio/key/crypto execution/benchmark/selection/packet-v1/legal/physical/authority/score claim changed.
- Focused validation passes 5 groups and independent review is clear. Android 60%; V1 exact 43.75%/display44%; baseline exact31.75%/display32%; V1.5/V2 unmeasured. See [Decision 0044](decisions/0044-libsodium-source-lock-admission-delta.md) and [OT-100 evidence](../tests/hardware/OT-100-2026-08-20.md).

### OT-099 libsodium managed-import evidence

- Accepted host-only `OTLMI0/v0`, raw SHA-256 `8285fa7308bfc83a5d55503a7a3e1fa4c21895a42b095197b3ec75f634411ec9`, and result `ESPRESSIF-LIBSODIUM-1.0.22-MANAGED-IMPORT-EVIDENCE-COMPLETE; SOURCE-LOCK-ADMISSION-PENDING; ISOLATED-COMPUTER-BUILD-PASSED; NO-DEVICE-OR-CRYPTO-EXECUTION; OTCBR0-READINESS-BLOCKED`.
- Exact managed lock/source/license/SPDX/dependency/patch evidence is complete, but OTCSL0/v1 admission remains pending.
- The isolated generic ESP32-S3 build passed; the archive entered the link graph but probe symbols were not retained. No exact-target, final-config, crypto-execution, benchmark, or selection claim follows.
- Focused validation passes 4 groups and independent review is clear. All six blockers remain open. Android 60%; V1 exact 43.75%/display44%; baseline exact31.75%/display32%; V1.5/V2 unmeasured. See [Decision 0043](decisions/0043-libsodium-managed-import-evidence.md) and [OT-099 evidence](../tests/hardware/OT-099-2026-08-20.md).

### OT-098 external candidate acquisition and static inspection

- Accepted host-only `OTCAI0/v0`, raw SHA-256 `b7be03e305c6253e10f69f624132a736cce5aea3f559760cde4f948ae79abad6`, and result `EXTERNAL-CANDIDATE-SOURCES-ACQUIRED-AND-STATICALLY-INSPECTED; ZERO-SOURCES-IMPORTED; ZERO-SOURCE-LOCKS-ACCEPTED; OTCBR0-READINESS-BLOCKED`.
- Exact clean libsodium 1.0.22 and Monocypher 4.0.3 trees were acquired and statically inspected. Source paths cover 7/8 and 5/8 fixed operations; neither contains Noise XK.
- Signature trust, complete inventories, Monocypher's project license choice, project locks, final configuration, import, build, benchmark, and selection remain unresolved or absent. All six blockers remain open.
- Focused validation passes 3 scenario groups and independent review is clear. Android remains 60%; V1 exact 43.75%/displayed 44%; historical baseline exact 31.75%/displayed 32%; V1.5/V2 remain unmeasured. See [Decision 0042](decisions/0042-external-candidate-acquisition-static-inspection.md) and [OT-098 evidence](../tests/hardware/OT-098-2026-08-20.md).

### OT-097 license-aware source-lock admission v1

- Accepted strict host-only `OTCSL0/v1`, admission ID `OT-097-OT005-LICENSE-AWARE-SOURCE-LOCK-ADMISSION-V1`, canonical/policy SHA-256 `51639e1b9342dc9e501fb0682d044c0f7c05e691e1a26f463358a753f28a123a`, and result `LICENSE-AWARE-SOURCE-LOCK-ADMISSION-V1-FROZEN-HOST-ONLY; ZERO-SOURCES-ACQUIRED-OR-IMPORTED; OTCBR0-READINESS-BLOCKED`.
- Future acceptance now requires separate upstream SPDX expression, project choice, complete license inventory, and inventory digest. OTCSL0/v0 remains valid historical evidence but permanently non-admitting.
- Zero sources were accepted/acquired/imported; all six blockers remain open. No legal clearance, compatibility determination, authority, readiness, benchmark, selection, support, implementation, physical evidence, or score was added.
- Focused validation passes 17 scenario groups. Android remains 60%; V1 exact 43.75%/displayed 44%; historical baseline exact 31.75%/displayed 32%; V1.5/V2 remain unmeasured. See [Decision 0041](decisions/0041-license-aware-source-lock-admission-v1.md) and [OT-097 evidence](../tests/hardware/OT-097-2026-08-20.md).

### OT-096 host-only mbedTLS/PSA static eligibility

- Accepted strict `OTCMSE0/v0`, canonical SHA-256
  `3034da5a9f21ed663f82dc45ba976f8b5d6ec4ff353c2f96a3d5de4b586c013e`,
  and result `MBEDTLS-STATIC-ELIGIBILITY-FROZEN-HOST-ONLY; FIXED-OT005-OPERATION-SET-INELIGIBLE; OTCBR0-BLOCKER4-REMAINS-OPEN`.
- The pinned clean source has concrete paths for 5/8 operations; Ed25519
  sign/verify and Noise XK are absent, final configuration is unresolved, and
  generic APIs/identifiers/defaults cannot close those gaps.
- OT-096 acquired/imported zero source. No source lock, readiness, benchmark,
  selection, support, implementation, physical evidence, authority, or score
  changed; all six blockers remain open.
- Focused validation passes 17 scenario groups. Android remains 60%; V1 exact
  43.75%/displayed 44%; historical baseline exact 31.75%/displayed 32%;
  V1.5/V2 remain unmeasured. See [Decision 0040](decisions/0040-host-only-mbedtls-psa-static-eligibility.md)
  and [OT-096 evidence](../tests/hardware/OT-096-2026-08-20.md).

### OT-095 host-only candidate source-lock admission contract

- Accepted strict `OTCSL0/v0`, admission ID
  `OT-095-OT005-CANDIDATE-SOURCE-LOCK-ADMISSION-V0`, canonical and policy
  SHA-256 `c0bd923782d0977f8b375cbd2fe8cde5ff132a26b8b6a7ea34a62111bd101f1f`,
  status `admission_contract_frozen_host_only`, and result
  `SOURCE-LOCK-ADMISSION-CONTRACT-FROZEN-HOST-ONLY; ZERO-SOURCES-ACQUIRED-OR-IMPORTED; OTCBR0-READINESS-BLOCKED`.
- Distinguished acquisition receipts, immutable source trees, project
  dependency locks, API/configuration eligibility, candidate import, and
  benchmark execution. Admission semantics are defined for the first five;
  benchmark-execution admission remains undefined and blocked. No evidence
  layer is sufficient alone.
- Kept the source-lock, API/configuration, and candidate-import accepted-digest
  registries separate, candidate-specific, and empty. Anchor mutation alone
  cannot advance the current zero-source blocked contract.
- Accepted, acquired, and imported zero sources. The installed mbedTLS/PSA
  observation remains neither a project dependency lock nor proof of required
  API, Ed25519, or final-configuration eligibility.
- Kept all six OTCBR0 requirements open and OTCB0 `draft_blocked`. No acquisition,
  import, benchmark, build, target support, cryptographic selection,
  implementation, device/radio/key action, physical evidence, authority, or
  score credit was added.
- Focused validation passes 14 OTCSL0, 16 OTCBR0, 10 OTCB0, and 13 OTCBL0
  scenario groups; independent adversarial machine-contract audit is clear.
  The complete host gate exits zero, including both publication-safety layers,
  59 loader scenarios, and simulator groups 33/23/15/10 plus 13/13 UI scenarios.
- Android remains 60%; V1 exact 43.75%/displayed 44%; the historical baseline
  exact 31.75%/displayed 32%; V1.5 and V2 remain unmeasured. See
  [Decision 0039](decisions/0039-host-only-candidate-source-lock-admission-contract.md)
  and [OT-095 evidence](../tests/hardware/OT-095-2026-08-20.md).

### OT-094 host-only OT-005 candidate-readiness contract

- Accepted the strict `OTCBR0/v0` ledger, readiness ID
  `OT-094-OT005-CANDIDATE-READINESS-V0`, canonical SHA-256
  `705b30693196e2f46d8bda7c17acb1e04d7b9092c4a3817286c14d189001b9d3`,
  status `readiness_blocked`, and result
  `CANDIDATE-READINESS-CONTRACT-FROZEN-HOST-ONLY; OTCB0-EXECUTION-BLOCKED`.
- Bound the unchanged historical OT-005 plan and accepted OT-093 baseline,
  baseline-only target/tool/configuration facts, fixed comparison order, and
  the exact fields required for a later direct-radio benchmark profile.
- Preserved six ordered blockers: exact received target profile, final common
  and candidate build configuration, libsodium project lock, mbedTLS/PSA
  dependency lock plus API/config eligibility, Monocypher project lock, and
  direct-radio region/MTU/full-PHY. Every closure digest remains null.
- Hardened legacy admission so a caller-declared `ready` OTCB0/v0 plan is
  structural only. Without an independently accepted, fully resolved readiness
  artifact it cannot create a result template or yield pass. The accepted-ready
  trust-anchor set remains empty.
- Focused OTCB0 10, OTCBR0 13, OTCBL0 13, Heltec target 12, and V1/V1.5 scope
  16 scenario groups pass; both publication-safety layers pass and the complete
  `tools/Test-Host.ps1` run exits `0`.
- No dependency acquisition, candidate import, benchmark build/execution,
  target support, suite/wire selection, implementation, device/radio/key action,
  physical evidence, or score credit occurred. Android remains 60%; V1 exact
  43.75%/displayed 44%; the historical baseline exact 31.75%/displayed 32%;
  V1.5 and V2 remain unmeasured.
- Next: close all six readiness requirements, accept a new immutable executable
  benchmark plan, run the exact comparison under separate authority, and make a
  later explicit suite/wire decision. See
  [Decision 0038](decisions/0038-host-only-ot005-candidate-readiness-contract.md)
  and [OT-094 evidence](../tests/hardware/OT-094-2026-08-20.md).

### OT-093 deterministic pre-crypto OT-005 build baseline

- Accepted `OTCBL0/v0`, baseline ID
  `OT-093-OT005-BUILD-BASELINE-V0`, canonical SHA-256
  `16ffe83af7e3c1f00b5d123eae30e3ac4a0ea2dea0cb08bcc60b990d3e881733`,
  and result `BUILD-BASELINE-FROZEN; OTCB0-EXECUTION-BLOCKED`.
- Ran two independent, initially absent, cache-disabled build profiles with
  stable project version `ot093-precrypto-v0`, exact source/raw-byte,
  configuration, ESP-IDF, tool-executable, and isolated-Python locks. Both
  exited zero, produced zero warnings, and yielded identical ordered
  application BIN, ELF, map, bootloader, partition-table, sdkconfig, and
  partition-CSV tuples. Their normalized receipt SHA-256 values both equal
  `265ee99c47784100c8a00dd021c3f10a29ca71cc97361639f7f85e6ea13d10df`.
- Preserved aggregate-only authority: each run receipt remained
  `BUILD-RUN-CAPTURED` and reconciliation-pending; only the aggregate validator
  derived exact receipt and artifact equality.
- Focused OTCBL0 12, Heltec target 12, historical OTCB0 8, and V1/V1.5 scope 16
  groups pass. Independent aggregate audit is clear, and the fresh complete
  `tools/Test-Host.ps1` run exits `0`.
- Preserved Decision 0003. The OT-005 plan remains `draft_blocked`, execution
  authority false, and final candidate-ready target/toolchain/sdkconfig
  applicability unresolved. No candidate or secure-LoRa adapter was imported
  or executed; no suite/library, handshake/KDF, packet-v1 wire, radio profile,
  benchmark result, device operation, implementation, or physical evidence is
  accepted.
- This build-only result adds no score. Android remains 60%; V1 remains exact
  43.75%/displayed 44%; the historical baseline remains exact 31.75%/displayed
  32%; V1.5 remains unmeasured. Next: make the OT-005 plan final-candidate
  ready, execute the exact candidate benchmark, then explicitly accept the
  suite/wire selection. See [Decision 0037](decisions/0037-pre-crypto-build-baseline.md)
  and [OT-093 evidence](../tests/hardware/OT-093-2026-08-20.md).

## 2026-08-19

### OT-092 post-V2 future-concepts register and Public Assistance direction

- Created the durable [future-concepts register](FUTURE_CONCEPTS.md) with one
  required field set and explicit separation between accepted direction,
  scheduling, implementation, support, and progress evidence.
- Accepted a provisioning-independent regional public lane and independently
  configurable Public Assistance Broadcast as direction only, deferred until
  V2 is fully functional and accepted. One LoRa radio time-shares logical lanes;
  no simultaneous-profile capability is claimed.
- Required deliberate public-content and location confirmation, fresh/stale-
  location handling, private-text isolation, nonconfidential public packets,
  bounded radio/abuse controls, and truthful receipt/dispatch language.
- Preserved the existing boundaries: `OTQ0/v0` is not the Public Assistance
  packet, `OTSL0/v0` grants no broadcast authority, and exact packet, radio,
  security, regulatory, and physical-acceptance designs remain future work.
- This is planning/governance evidence only. No hardware, phone, key, location,
  radio, firmware, install, account, upload, or distribution action ran.
  Android remains 60%; V1 remains exact 43.75%/displayed 44%; V1.5 and V2 remain
  unmeasured. The next V1 security checkpoint remains the exact OT-005 target
  benchmark and explicit suite/wire selection. See [Decision 0036](decisions/0036-post-v2-public-lane-and-assistance-direction.md).

### OT-091 host-tested secure-LoRa lifecycle/admission contract

- Accepted `OTSL0/v0`, the algorithm-neutral Decision 0033 contract for V1's
  exact two-node pairwise-unicast key lifecycle and protected-radio admission.
- Froze one secret-free authenticated invitation per candidate/attempt, mutual
  device-authentication and complete-transcript obligations, matching local
  confirmation, exact candidate commit/readback, and exact peer activation
  before routine traffic.
- Required epoch replacement to advance by exactly one with fresh material for
  retained exact identities, block traffic while unresolved, and forbid old-
  epoch fallback after possible/new activation. Known no-change failure may
  retain the prior coherent epoch; ambiguity requires reconciliation with no
  traffic.
- Bound group/epoch, both full identities, ordered direction, and purpose before
  the existing traffic-context, durable counter-lease, and nonce-composition
  obligations. Packet v0, plaintext downgrade, random-nonce fallback, counter
  reuse, alias/name/caller-Boolean trust, and phone-held LoRa keys are denied.
- Required authentication before replay mutation, durable cryptographic replay
  and receive admission before plaintext release, and protected acknowledgement
  afterward. Exact retries reuse the same sealed bytes; byte-identical retries
  are not redelivered. A positive LoRa acknowledgement means peer-device durable
  admission, not phone display or user read.
- Preserved Decision 0003: the OT-005 public benchmark plan remains blocked, so
  no suite/library, handshake/KDF, packet-v1 wire, target storage, MTU/PHY, or
  production retry values are selected.
- No hardware/phone access, device/storage write, entropy/key/signer operation,
  BLE action, radio transmission, physical input/display, installation, account,
  upload, or distribution operation ran. No secure-LoRa implementation or
  physical acceptance is claimed.
- Android remains 60%; V1 remains exact 43.75%/displayed 44%; the historical
  baseline remains exact 31.75%/displayed 32%; V1.5 remains unmeasured. The next
  gate is the exact OT-005 target benchmark and explicit suite/wire selection.
  See [OT-091 evidence](../tests/hardware/OT-091-2026-08-19.md).

### OT-090 host-tested BLE pairing/replacement contract

- Accepted `OTBP0/v0`, the exact normally closed physical-presence pairing,
  saved-bond reconnect, and confirmed phone-replacement contract required by
  Decision 0033.
- Froze the target-neutral physical gesture: hold the designated local input for
  at least 3000 ms and release it to open one exact 30-second, one-attempt,
  single-candidate window. No GPIO/button mapping is selected. Each admitted
  window receives one fresh uniformly sampled, locally displayed six-decimal-
  digit passkey.
- Required Bluetooth LE Secure Connections-only, MITM-authenticated passkey
  pairing, bonding, and an exact 16-byte/128-bit key; legacy pairing, `Just Works`, and
  static/debug passkeys are denied. Reconnect rechecks the exact saved bond,
  link security, and separate application authorization without rewriting
  ownership.
- Required replacement confirmation by a second qualifying 3000-ms hold/release
  after the candidate secure bond and before the original deadline. The
  candidate owner commit and exact readback precede old-authorization
  invalidation; old-bond removal and verified absence precede publication of
  the new controller.
- Required timeout, mismatch, authentication/bond failure, cancellation,
  disconnect, stale/replayed events, second candidates, clock failure/rollback,
  restart, and ambiguous persistence to fail closed. Restart never restores a
  passkey or pending window. Abort, expiry, interruption, or known pre-mutation
  failure preserves the exact prior owner only after candidate-bond removal and
  verified absence; ambiguous commit, readback, candidate cleanup, or old-bond
  cleanup publishes neither controller.
- Kept PINs, bond keys, phone identifiers, BLE addresses, device-specific
  identifiers, private owner bindings, and storage contents out of ordinary
  logs and public evidence.
- No target, Android, storage, phone, Bluetooth, pairing, PIN, bond, key, signer,
  radio, installation, write, account, upload, or distribution operation ran.
  Implementation and physical acceptance remain open.
- Android remains 60%; V1 remains exact 43.75%/displayed 44%; V1.5 remains
  unmeasured. At OT-090 acceptance the separate secure-LoRa contract was the
  next host gate; OT-091 later froze it without implementation or score credit.
  See [OT-090 evidence](../tests/hardware/OT-090-2026-08-19.md).

### OT-089 permanent V1/V1.5 scope and security boundary

- Adopted the owner-approved permanent V1 topology: two supported Heltecs, two
  approved Android phones, one current phone per Heltec, and exact
  bidirectional BLE/direct-LoRa/BLE message acceptance with no relay, server, or
  internet dependency.
- Adopted practical physical-presence authorization: normally closed pairing,
  a short deliberate window, one fresh locally displayed six-digit PIN,
  authenticated BLE Secure Connections pairing/bonding, saved-bond reconnect,
  and confirmed phone replacement. V1 discloses that reset, reflash, invasive
  access, or old-flash restoration may reset/roll back ownership; no secure
  element or independent monotonic floor is required.
- Kept LoRa security separate: authentication, encryption, sender/destination
  identity, unique IDs, integrity, replay/duplicate rejection, acknowledgement,
  bounded retry, key provisioning/replacement, implementation, and physical
  acceptance remain open.
- Defined V1.5 as four supported nodes with mixed hardware allowed and
  preferred but not mandatory. Four phones are not required; any relay claim
  requires a physical three-radio path.
- Preserved earlier decisions/evidence and superseded only their incompatible
  four-pair, four-phone, and mandatory-authorization-floor clauses. No hardware,
  phone, pairing, key, signer, radio, installation, account, upload, or
  distribution operation occurred.
- Result: `OWNER-APPROVED-SCOPE-ADOPTED`. Owner-approved V1 scope and security
  boundary adopted; implementation and physical acceptance remain open.
  Android remains 60%; V1 remains exact 43.75%/displayed 44%; V1.5 remains
  unmeasured. See [OT-089 evidence](../tests/hardware/OT-089-2026-08-19.md).

### OT-088 Android private-pilot operational policy freeze

- Froze one policy revision for offline/account-free/transient privacy and
  data safety, complete backup/transfer exclusion, privacy-safe public
  evidence, and mandatory later inspection of logs, notifications, recent
  tasks, screenshots, crash output, storage, and cleanup.
- Froze first-release rollback as disconnect, service stop, uninstall and
  verified app-data removal with no downgrade. A retry may use only the same
  accepted version, artifact digest, signer, and private source; changed output
  starts a new evidence set.
- Froze private-pilot support as best-effort/no-SLA and unavailable until a
  complete OTAR pass. Support uses an owner-provided private-pilot channel;
  `SECURITY.md` remains the sensitive-report route.
- Satisfied exactly five of eight OTAR prerequisites. Physical matrix, release
  identity, and signer/custody remain blocked; the release gate stays
  `NOT-EVALUATED`, plan outcome stays `PLAN-ACCEPTED-EXECUTION-BLOCKED`, and
  execution authority stays false. No phone, install, signing, account, upload,
  or distribution operation occurred.
- Android remains 60%, and V1 Companion remains exact 43.75%/displayed 44%.
  See [OT-088 evidence](../tests/hardware/OT-088-2026-08-19.md).

### OT-087 Android unsigned release-build foundation

- Froze Android version code/name `1` / `1.0.0`, retained a `-dev` debug
  suffix, and configured an explicit non-debuggable unsigned release build
  type with no signing configuration.
- Passed 248 JVM test executions across protocol/debug/release suites, both
  warning-as-error lint variants, debug and instrumentation assembly, and
  unsigned release assembly.
- Inspected the packaged disposable APK for exact identity/version/SDK, the
  exact six-permission union, backup and transfer exclusion, non-debuggable/
  non-test-only state, no instrumentation or OT-085 helper classes, valid DEX
  checksums, and the exact unsigned verification result. No phone, hardware,
  key/certificate, account/store, installation, upload, or distribution
  operation occurred.
- Satisfied exactly two of eight OTAR prerequisites. Physical matrix, privacy/
  data-safety, release identity, rollback, signer/custody, and support remain
  blocked; the release gate stays `NOT-EVALUATED` and plan outcome stays
  `PLAN-ACCEPTED-EXECUTION-BLOCKED`.
- Android remains 60%, and V1 Companion remains exact 43.75%/displayed 44%.
  See [OT-087 evidence](../tests/hardware/OT-087-2026-08-19.md).

### OT-086 Android operational-release admission plan

- Accepted the machine-checkable `OTAR0/v0` operational-release contract,
  canonical plan, fail-closed validator, and deterministic denial cases.
- Froze `private-sideload-v1-pilot` as the only current distribution scope:
  controlled private installation on four V1 pilot phones that must each be
  approved and frozen before execution, not public or store distribution. Any
  future Play path requires a separate current target-API policy recheck and
  required toolchain/target-SDK update.
- The exact accepted result is `PLAN-ACCEPTED-EXECUTION-BLOCKED`. No production
  variant, signer/custody policy, immutable artifact, supported-device matrix,
  lifecycle/endurance/privacy/support result, install, distribution, or release
  pass exists, and no signing, phone, store/account, or device authority was
  exercised.
- Android remains 60%, and V1 Companion remains exact 43.75%/displayed 44%.
  The next release-track gate is to satisfy and execute the accepted private-
  sideload plan as one coherent candidate evidence set. Protected one-phone
  authorization/`Ready` and the four-pair field proof remain separate gates.
  See [OT-086 evidence](../tests/hardware/OT-086-2026-08-19.md).

### OT-085B physical automatic BLE link-termination acceptance

- Reused the exact installed and verified OT-085 image without a target write,
  reset, recovery action, protected access, or unit-2 access.
- One Android 13 phone found exactly one compatible service advertiser, read
  the exact fixed 16-byte value from the READ-only suffix-`0x04`
  characteristic, and made no disconnect request. The target disconnected the
  bound GATT inside the frozen timing window.
- The owner observed `BLE CONNECTED` followed by `BLE ADVERTISING`; the phone
  then found exactly one compatible service advertiser without requiring or
  inferring a stable address identity.
- Rejected an earlier RPA-sensitive address-equality postcondition, registered
  the exact custom test-only runner, and added instrumentation assembly to the
  standard gate. The Android gate passes 139 JVM tests across fifteen suites,
  lint, debug assembly, and instrumentation assembly; all twelve target-
  admission groups pass.
- Heltec remains 25%, Android remains 60%, and V1 Companion remains exact
  43.75%/displayed 44%. Protected authorization, Ready, operational release,
  support, and field evidence remain open. See
  [OT-085B evidence](../tests/hardware/OT-085B-2026-08-19.md).

### OT-085A physical bounded public BLE link/status acceptance

- Installed and read-back verified the exact OT-085 factory application on the
  selected experimental Heltec target under one consumed owner authorization.
- One Android 13 phone selected the only compatible advertiser, connected, read
  the exact fixed 16-byte zero-capability public value from the READ-only
  suffix-`0x04` characteristic, disconnected, and rediscovered the same
  in-memory endpoint. No device name, address, or private binding was retained.
- The owner observed `BLE CONNECTED` during the link and return to
  `BLE ADVERTISING` after phone disconnect. The firmware's independent
  15-second automatic termination was not physically exercised.
- Removed the superseded exported debug Activity. The retained one-use
  instrumentation is test-only, correlates one exact GATT and phase, fails
  closed on stale or unexpected callbacks, and emits only fixed pass/deny
  fields. The Android gate passes 138 JVM tests across fourteen suites, lint,
  debug assembly, and instrumentation compilation.
- Accepted the third of five equal Android evidence gates, raising V1 Companion
  from exact 39.75%/displayed 40% to exact 43.75%/displayed 44%. Protected
  authorization, Ready, production support, and field evidence remain open. See
  [OT-085A evidence](../tests/hardware/OT-085A-2026-08-19.md).

## 2026-08-18

### OT-085 bounded public BLE link/status build

- Added one fixed 16-byte public `OTB0/v0` read under UUID suffix `0x04`.
  It carries zero capability bits and no unit, phone, owner, group, radio,
  location, key, path, or operation identity; no write property exists.
- Retained every protected Protocol Info, Command, and Stream permission and
  kept authorization claims plus normal commands closed. One connection may
  remain for 15 seconds, followed by exact termination and a two-second
  disconnect-acknowledgement bound before fail-closed containment.
- Five fixed-value groups, fifteen BLE-owner groups, the complete 148-executable
  native host matrix, eleven target-admission groups, and two identical pinned
  ESP-IDF v6.0.2 builds pass. No hardware was accessed or flashed. See
  [OT-085 evidence](../tests/hardware/OT-085-2026-08-18.md).

### Decision 0028 current-Heltec authorization deferral

- Deferred rollback-protected ownership/control beyond current Heltec V1 after
  both on-chip floor candidates were rejected. Protected foundations remain
  dormant; no control is relabeled secure and V1 scoring is unchanged.

### OT-084 SECURE_VERSION rollback-floor viability review

- Rechecked ESP32-S3 `SECURE_VERSION` against seven pinned ESP-IDF 6.0.2
  sources. It is a 16-step firmware anti-rollback field, not an independent
  companion-authorization namespace.
- The native anti-rollback layout requires OTA slots without factory/test,
  while OpenTrail's accepted layout and recovery route retain and restore the
  exact factory application.
- A pure source-bound evaluator, fixed sanitized outcome, and six plan groups
  pass. No provider or external part is selected, no device or target build
  input changed, and V1 completion is unchanged. See
  [OT-084 evidence](../tests/hardware/OT-084-2026-08-18.md).

### OT-083 rollback-floor descriptor viability review

- Rechecked the conditional custom USER_DATA eFuse thermometer against pinned
  ESP-IDF 6.0.2 source and proved its Reed-Solomon coding unit is writable only
  once, so it cannot implement repeated independent floor advances.
- Added a pure source-bound viability evaluator, fixed sanitized outcome, and
  fail-closed plan tests; existing physical-provider admission now remains
  false even when all old factual fields are populated.
- The complete 146-executable host gate and eleven Heltec target-admission
  groups pass. No target build input, device, eFuse, or runtime changed. The
  two HMAC roles remain selected by type, the rollback-floor provider is now
  unselected, and V1 completion is unchanged. See
  [OT-083 evidence](../tests/hardware/OT-083-2026-08-18.md).

### OT-082 build-only configuration/security metadata source

- Added a target-local, one-use source for the default NVS build configuration
  and four distinct decoded ESP32-S3 security-state values.
- Strict synthetic tests cover NVS configuration permutations, all 16 security-
  state combinations, exact call order, all-or-nothing publication, re-entry,
  reuse, and deterministic fresh instances. The complete 145-executable host
  gate, eleven target-admission groups, and two identical pinned target builds
  pass.
- The source is build-compiled but has no runtime call path and was not executed
  on a device. It grants no read or inventory authority and cannot resolve
  runtime NVS overrides, configured-key conflict, or the rollback-floor
  descriptor. V1 completion is unchanged. See
  [OT-082 evidence](../tests/hardware/OT-082-2026-08-18.md).

### OT-081 build-only protected-root key-roster adapter

- Implemented the target-local one-use six-slot adapter using only the five
  decoded read-only ESP-IDF APIs accepted by OT-080.
- Strict synthetic tests prove exact call ordering, fail-fast invalid-purpose
  handling, all-or-nothing publication, contradiction denial, and re-entry/
  reuse containment. The complete 144-executable host gate, ten target-
  admission groups, and two identical pinned target builds pass.
- The adapter is build-compiled but not runtime-injected or device-executed. It
  does not infer provisioning or reservation and cannot produce complete
  inventory evidence or provider authority. V1 completion is unchanged. See
  [OT-081 evidence](../tests/hardware/OT-081-2026-08-18.md).

### OT-080 offline protected-root reader-route admission

- Rejected the host Python eFuse inventory path because it materializes raw key
  blocks in host memory.
- Accepted a pure target-side metadata-interface contract pinned to ESP-IDF
  6.0.2 and five decoded key-purpose/protection/unused APIs. Raw key/block
  reads, HMAC, writes, burns, protection changes, and unlisted APIs remain
  denied.
- No adapter was created, the floor descriptor and physical read remain
  unavailable, no hardware was accessed, and every deployment/read/write/
  provisioning/provider/runtime authority stays false. V1 completion is
  unchanged. See [OT-080 evidence](../tests/hardware/OT-080-2026-08-18.md).

### OT-079 offline protected-root inventory admission

- Accepted a pure, supplied-evidence inventory verifier and an exact offline
  plan for a possible later read-only ESP32-S3 protected-root inventory.
- A complete future inventory must cover all six key slots, configured-NVS
  conflict state, complete floor-candidate facts, cleanup, and the disabled
  security-feature state required by OT-077. Complete unfavorable evidence is
  reviewable but cannot select or admit a provider.
- At OT-079 acceptance no complete inventory reader/orchestrator was created, no device was accessed, all allocation fields remain
  absent, and every read/write/eFuse/provisioning/runtime authority stays false.
  V1 Companion remains 40%. See
  [OT-079 evidence](../tests/hardware/OT-079-2026-08-18.md).

### OT-078 offline protected-root provider selection

- Selected distinct ESP32-S3 `HMAC_UP` provider types for `ot_auth` NVS
  encryption and private bond-binding PRF use without selecting physical blocks.
- Conditionally selected a dedicated custom user-eFuse thermometer provider
  class for the independent authorization floor. Exact allocation, capacity,
  provisioning, protection, and target behavior remain unknown.
- Pure fail-closed host contracts cover absent/unprovisioned key evidence,
  role/purpose/distinctness/read-protection/self-test binding, canonical floor
  encoding, one-step advance, uncertainty, exhaustion, and reboot reconciliation.
- No device was accessed and no key generation, eFuse write, protected-storage
  activation, rollback advance, partition transition, or physical authority was
  added. V1 Companion remains 40%. See
  [OT-078 evidence](../tests/hardware/OT-078-2026-08-18.md).

### OT-077 offline exact recovery-route acceptance

- Accepted one exact ESP32-S3 ROM source-restore contract: unconditional exact
  OT-064 application first, exact `OTHP0/v0` source partition table last, then
  closed-connection independent readback and separately bounded boot evidence.
- The source-table recipe, no-stub 115,200-baud/no-reset tooling, strict denial
  cases, two distinct protected-key roles, and independent monotonic rollback-
  floor requirements are frozen offline. One private application copy is
  retained; a second independently hashed staged copy remains a physical gate.
- Future admission also requires a fresh same-operation/evidence-set read-only
  proof that secure boot, flash encryption, and secure download are disabled.
  Unknown or mismatch denies. Any failure after the first write stays in ROM as
  `RECOVERY-UNCERTAIN`, preserves private evidence before transient cleanup,
  makes no boot-success claim, never auto-retries, and needs fresh authority.
- No device was accessed and no physical recovery, write, erase, reset, key,
  eFuse, rollback, or partition-transition authority was added. V1 Companion
  remains 40%. See
  [OT-077 evidence](../tests/hardware/OT-077-2026-08-18.md).

## 2026-08-17

### OT-076 exact installed application recovery capture

- One owner-authorized, one-use read-only operation captured the exact
  470,928-byte OT-064 factory application and independently reread it after
  closing the device connection; its SHA-256 matches the accepted installed
  application identity.
- The exact binary is retained only as a private ignored recovery artifact.
  The temporary reader/tests/bytecode were deleted, and no private device or
  operation identity or detailed transport output is retained publicly.
- No recovery route or write authority was accepted. The partition transition
  remains denied. After manual RST, the owner observed the Trail logo followed
  by `BLE ADVERTISING`. V1 Companion remains 40%. See
  [OT-076 evidence](../tests/hardware/OT-076-2026-08-17.md).

### OT-075 offline candidate partition and recovery gate

- Pinned ESP-IDF v6.0.2 generated and decoded the exact 3,072-byte `OTPS0/v0`
  candidate partition artifact; focused tests reject any source, row, checksum,
  length, padding, toolchain, or physical-surface mismatch.
- A clean rebuild from the recorded OT-064 source commit did not match the
  application installed on the unit. The rebuild was rejected and its
  temporary worktree removed, leaving the exact recovery application absent.
- The recovery bundle and transition remain denied. Active target/runtime and
  device state are unchanged; no device access or physical action occurred.
  V1 Companion remains 40%. See
  [OT-075 evidence](../tests/hardware/OT-075-2026-08-17.md).

### OT-074 protected-storage source proof

- A bounded read-only operation matched the exact installed 3,072-byte
  partition table and verified that the complete 1 MiB protected-storage
  source region was all `0xFF`.
- The fixed result was `OTPSTE1/v0` / `SOURCE-PROOF-SATISFIED-ONLY`. No raw
  bytes, paths, port, device identifier, private operation/evidence identity,
  or detailed transport output was retained; the temporary executor and
  bytecode were deleted with cleanup verified.
- After manual RST, the owner observed the Trail logo followed by
  `BLE ADVERTISING`. This satisfies only OT-070's source prerequisite and does
  not authorize a partition transition or protected runtime. V1 Companion
  remains 40%. See
  [OT-074 evidence](../tests/hardware/OT-074-2026-08-17.md).

### OT-073 protected-storage source-read attempt

- Consumed one owner-authorized, one-use OT-DEV-001 read-only attempt using
  esptool 5.3.1, one no-reset ROM connection attempt, no RAM stub, and only the
  two OT-071 allowlisted ranges.
- The attempt returned only `OTPSTE0/v0` / `DENY-READ-FAILURE`; it was not
  repeated. No raw bytes, paths, port, device identifier, private operation
  identity, or detailed transport output was retained, and the ephemeral
  executor files were deleted with cleanup verified.
- After manual RST, the owner observed the Trail logo followed by
  `BLE ADVERTISING` status.
  Source proof remains absent; no partition transition or protected-runtime
  authority is added, and V1 Companion remains 40%. See
  [OT-073 evidence](../tests/hardware/OT-073-2026-08-17.md).

### OT-072 V1 Companion release measurement

- Established a distinct six-milestone V1 Companion track whose weights total
  100. The exact evidence-weighted result is 39.75% and displays as 40%.
- Android Companion is 40% because two of five equal gates are accepted:
  tested application plus physical install/lifecycle/artwork observations, and
  exact-service discovery. Physical GATT, protected authorization and Ready,
  operational release acceptance, and four-person field proof remain open.
- The historical standalone baseline remains exact 31.75%/displayed 32%, V2
  Integrated remains unmeasured, and no implementation or physical evidence
  changed. See [OT-072 evidence](../tests/hardware/OT-072-2026-08-17.md).

### OT-071 read-only protected-storage transition evidence

- Added a streaming offline verifier for the exact installed partition table
  and complete 1 MiB all-`0xFF` source region. It emits only a fixed sanitized
  result and does not retain raw bytes, paths, identities, or nonblank details.
- Added a separate denied Heltec read plan for a future exact owner-authorized
  session. It contains no executable hardware reader; no unit, port, command,
  or authority is selected now, and no hardware read occurred.
- Eight verifier groups, six transition-manifest groups, and the existing 9/9
  target admission pass. Active target, runtime, image, and device state remain
  unchanged; source proof is still absent and V1 remains 32%. See
  [OT-071 evidence](../tests/hardware/OT-071-2026-08-17.md).

### OT-070 protected-storage partition transition admission

- Added a pure host guard for the exact `OTHP0/v0` to `OTPS0/v0` transition.
  It requires fresh installed-layout evidence, verified blank media or a
  separately verified migration, recovery artifacts, isolated operation scope,
  and exact operation authority; it performs no I/O.
- Added a design-only Heltec manifest that binds both table hashes and requires
  a future all-`0xFF` proof across the complete 1 MiB source region without
  retaining bytes. It remains denied and grants no read or write authority.
- Thirteen strict C++ groups, 100 repeated runs, five manifest groups, the
  existing 9/9 target admission, and the complete host gate pass. Active target
  configuration, runtime, image, and device remain unchanged. Historical V1
  remains 32%. See [OT-070 evidence](../tests/hardware/OT-070-2026-08-17.md).

### OT-069 inactive Heltec authorization NVS context

- Added one target-local owner for the exact candidate encrypted NVS context.
  It consumes existing security configuration only, performs one exact open,
  zeroes temporary configuration, and contains native ambiguity and reentry.
- Ten strict lifecycle groups, a separate disabled-configuration zero-I/O
  check, and nine target-admission groups pass. Two pinned ESP-IDF v6.0.2
  builds reproduce the same 470,928-byte BIN with SHA-256
  `9D4EBCD8BB68183798BF47267252A1B2A94A114FACD16E8CF975AEBE43314EEF`.
- The owner is build-compiled but not runtime-injected. Active partition,
  configuration, denied authorities, installed firmware, and devices remain
  unchanged. Historical V1 remains 32%. See
  [OT-069 evidence](../tests/hardware/OT-069-2026-08-17.md).

### OT-068 inactive Heltec authorization NVS backend

- Added one target-local ESP-IDF NVS adapter for the exact OT-067 protected-KV
  slot contract. It accepts only an already-opened handle and exposes exact
  get/set/commit behavior; it cannot initialize, open, erase, reset, retry,
  provision, or log.
- Eight strict backend groups, the unchanged ten-group slot-media regression,
  and nine target-admission groups pass. Two pinned ESP-IDF v6.0.2 builds
  reproduce the same 470,928-byte BIN with SHA-256
  `9F5AFB320A015E3BFFD866A9EE31F76198739521FA7519845ACDA12B9B52BAE5`.
- The adapter is build-compiled but not runtime-injected. The active partition,
  sdkconfig, denied authorities, installed firmware, and physical device remain
  unchanged. Historical V1 remains 32%. See
  [OT-068 evidence](../tests/hardware/OT-068-2026-08-17.md).

### OT-067 protected authorization KV slot media

- Added one exact key/value record-media adapter for the two accepted
  authorization slots, with fixed private binding names and exact 32-byte
  values.
- Ten strict groups prove missing and malformed values, typed backend failures,
  commit durability, reentry containment, alternating-slot rotation, reboot
  restore, and fail-closed rollback, prepared-ahead, and ambiguous media.
- The backend remains injected. No target partition/config/runtime/image/device,
  key, rollback authority, bond, pairing, GATT authorization, or Ready state
  changed. Historical V1 remains 32%. See
  [OT-067 evidence](../tests/hardware/OT-067-2026-08-17.md).

### OT-066 trusted phone GATT authority composition

- Added one target-neutral composition from an exact private bond reference and
  device-secret binding resolver to the durable one-phone and GATT authorities.
- Eight strict groups prove exact-tuple caching, changed-reference and stale-
  generation denial, re-pair identity separation, physical-gated first claim,
  exact-owner reconnect, wrong-phone denial, explicit replacement, release,
  reentry containment, and persistence uncertainty.
- The target still injects denied authorities. No private target bond store,
  keys, physical control, pairing, GATT exchange, Ready state, image, or device
  changed. Historical V1 remains 32%. See
  [OT-066 evidence](../tests/hardware/OT-066-2026-08-17.md).

### OT-065 reversible protected authorization-store foundation

- Added a target-neutral two-slot store that accepts only the exact record at a
  freshly read independent generation floor. New records are written and
  exactly verified in the inactive slot before the floor advances, then both
  authorities are reread before publication.
- Twelve strict host groups cover rotation, reboot, corrupt/stale/conflicting
  media, prepared-ahead state, safe pre-write failure, ambiguous writes, floor
  conflicts, and post-advance uncertainty.
- Added an exact inactive Heltec candidate partition/provisioning plan. It
  selects no key or rollback provider, grants no physical authority, and does
  not alter the active partition table, sdkconfig, runtime, or device.
- This is host/build planning evidence, not target encryption, eFuse or key
  provisioning, physical rollback protection, durable bond storage, GATT
  authorization, Ready, or device-write evidence. Historical V1 remains 32%.
  See [OT-065 evidence](../tests/hardware/OT-065-2026-08-17.md).

### OT-064 physical Trail OLED startup and BLE status

- Added a target-local 128 x 64 one-bit startup/status display owner, a
  fail-contained SSD1315-compatible Heltec V4 adapter, and a deterministic
  Limited Underground Trail bitmap.
- Two pinned ESP-IDF v6.0.2 builds were byte-identical. One owner-authorized
  factory-app-only update wrote the exact 470,928-byte image at `0x010000`;
  no full erase or other partition write occurred. Exact read-only verification
  passed before reset.
- The owner observed the recognizable Trail logo followed by `BLE ADVERTISING`.
  A 16-second privacy-safe USB observation found boot self-check PASS, four
  heartbeats, and no failure/panic marker. Android found exactly one compatible
  service candidate without selection, connection, pairing, or identifier retention.
- This advances only the Heltec target milestone from 20% to 25%. Exact
  evidence-weighted V1 is 31.75% and displays as 32%; protected storage, secure
  GATT/Ready, LoRa, GNSS, interactive display/input, complete-unit, and field
  evidence remain open. See
  [OT-064 evidence](../tests/hardware/OT-064-2026-08-17.md).

## 2026-08-16

### OT-063 read-only protected-storage admission probe

- Replaced target placeholder security booleans with a typed, ordered,
  target-linked probe for configuration, named NVS-partition presence, selected
  HMAC_UP purpose, key read protection, and a private operational HMAC
  self-test.
- The current configuration short-circuits at
  `nvs_encryption_not_configured` before any partition, eFuse, or HMAC read.
  The probe contains no NVS initialization/open/write, key generation, eFuse
  programming, pairing, bonding, or GATT-admission path.
- Six strict host groups, the deterministic companion boot self-check at
  100/100, five target-only static admission groups, and two pinned ESP-IDF
  v6.0.2 builds pass. The builds reproduce a 440,240-byte BIN with SHA-256
  `0D064045D44D7F4D1120D164912CEAE9E1103ECE159E226B1CEEE2B11489B650`.
- This is `BUILD-LINKED-NOT-RUN` evidence. No build was flashed and no device,
  phone, port, emulator, or simulator was accessed. The physical OT-DEV-001
  remains on the accepted OT-061 image; secure GATT, protected storage, keys,
  bonds, authorization, and Ready remain denied. Historical V1 remains 31%;
  current V1 Companion and V2 Integrated remain unmeasured. See
  [OT-063 evidence](../tests/hardware/OT-063-2026-08-16.md).

### OT-062 exact Trail artwork and physical Android visual acceptance

- Added the owner-supplied 1774 x 887 Limited Underground Trail PNG
  byte-for-byte to the real Compose entry surface above the existing accessible
  brand text. It is fitted without a timed splash, sleep, delayed post, new
  navigation state, permission, service, or Bluetooth behavior.
- The isolated Android gate passes 136 JVM tests across thirteen suites
  (protocol 29; application 107), lint with `No issues found.`, manifest
  inspection, and debug assembly. The 12,236,702-byte APK has SHA-256
  `0E3A9C91E4AB68F0D6C45FB1D5A613CED7EE33154155AB2D0E76CE453F52918E`;
  the packaged 2,559,044-byte artwork matches the approved source SHA-256
  `A3024504BA261ADDAFD2A85F49F6BCE630D1E9AB994EEA348D5842A6D2AB7422`.
- That APK replaced the prior debug build in place on the physical Android
  13/API 33 phone. Cold launch succeeded, the owner visually accepted the
  artwork and framing, and Home/background plus reopen succeeded. No screenshot
  or device identifier was retained.
- This is Android entry-artwork evidence only—not an Android system splash,
  clean install, broad accessibility, secure GATT/Ready, Heltec OLED,
  touchscreen, release, endurance, or field proof. The historical V1
  calculation remains 31%; current V1 Companion and V2 Integrated scores remain
  unmeasured. See [OT-062 evidence](../tests/hardware/OT-062-2026-08-16.md).

### OT-061 first physical OpenTrail target and BLE advertisement

- Selected only `OT-DEV-001`; `OT-DEV-002` remained disconnected and
  untouched. Manual ESP32-S3 ROM entry/exit returned to the unchanged public
  MeshCore runtime before the owner authorized one full-chip erase and one
  write of the four frozen OpenTrail regions. No private flash backup was
  requested.
- Exact input hashes matched. The single erase/write completed, a separate
  `verify-flash` pass compared the four public written regions successfully,
  and the board remained in ROM until verification finished. No retry occurred
  and no additional write or recovery authority remains.
- One manual reset reached the deterministic boot self-checks, NimBLE runtime,
  and at least two five-second USB heartbeat records with no self-check, runtime,
  panic, abort, or assertion failure. The blank OLED is expected.
- The exact 9,677,165-byte Android APK (SHA-256
  `9CE206EEEAE2B13FC5C1092CEF41C226607FD3A9905A5797D4EBE31F3DC7F01C`)
  was rebuilt with 135/135 JVM tests and clean lint, installed on one physical
  Android 13/API 33 phone, and reported exactly one nearby compatible OpenTrail
  service. No candidate was selected, connected, paired, or identified.
- This is experimental physical target, bounded runtime, and BLE advertisement
  visibility evidence—not protected storage, GATT exchange, authorization,
  Ready, LoRa, GNSS, display, GPIO, support, or field evidence. The historical
  phone-independent evidence calculation advances to 31%; current V1 Companion
  and V2 Integrated release scores remain unmeasured. See
  [OT-061 evidence](../tests/hardware/OT-061-2026-08-16.md).

### OT-060 Android foreground screen retention and physical install

- Added Activity-window `FLAG_KEEP_SCREEN_ON` immediately after
  `MainActivity` superclass creation. It is active only while the Trail window
  is visible and adds no wake lock, permission, lock-screen behavior, brightness
  override, or foreground-service coupling.
- The Android-only gate passes 135 JVM tests across thirteen suites, lint with
  `No issues found.`, manifest inspection, and debug assembly. The 9,677,165-byte
  APK has SHA-256
  `9CE206EEEAE2B13FC5C1092CEF41C226607FD3A9905A5797D4EBE31F3DC7F01C`.
- One owner-authorized physical Android 16/API 36 handset installed and launched
  that exact APK. With the original USB stay-awake setting restored and a
  30-second timeout, the untouched visible Trail Activity remained awake,
  interactive, and at normal active brightness for 40 seconds. Backgrounding
  released focus and reopening succeeded.
- The same APK reached visibly fake Local test mode without a Bluetooth prompt
  or real BLE service. This is not BLE, LoRa, target-firmware, authorization,
  Ready, release, endurance, or field evidence. V1 remains 30%.
  See [OT-060 evidence](../tests/hardware/OT-060-2026-08-16.md).
## 2026-08-15

### OT-059 exact Heltec memory and recovery-layout build profile

- Replaced the stale generic 2 MiB/single-app/no-PSRAM build profile with an
  OT-DEV-001-bound configuration selecting 16 MiB flash, QIO/80 MHz, embedded
  2 MiB quad PSRAM at 80 MHz, boot initialization/memory test, and explicit
  capability allocation.
- Added an exact five-row partition layout: otadata, a 5,177,344-byte factory
  slot, two 5,242,880-byte OTA slots, and a 1 MiB application-owned state row
  ending at 16 MiB. This does not implement storage, OTA, updater, or recovery
  authority.
- Target-only admission passes 4/4. Two pinned ESP-IDF v6.0.2 builds reproduce
  exact configuration, partition binary, and artifacts. The 437,552-byte BIN
  has SHA-256
  `F0E81310C62CA0C17CA2531AF9B0D5BD5E6E115E1649F84C97514F72D51D6A3A`.
- No simulator gate was run, and no hardware, port, or flash was accessed.
  Physical profile behavior, recovery, authorization, and runtime remain open.
  OT-059 is `done`, OT-034 remains `partial`, and V1 remains 30%.

### OT-058 bounded simulator native-session pump

- Replaced the simulator UI's unbounded native-session notification behavior
  with bounded coalescing while preserving exact request ordering and the
  existing five-second failure timeout.
- The focused simulator gate passes 33 Core, 23 Windows bridge, 15 private
  helper, 10 native-protocol, and 13 integrated WPF groups. Full Test-Host exits
  0. This is local simulator evidence, not physical LCD, phone, BLE-device, or
  radio evidence. V1 remains 30%.

### OT-057 Android Group / Location presentation

- Added a renderer-neutral Group / Location presentation model with one card
  per bounded peer observation. Production Bluetooth truthfully reports
  coordinates unavailable because no accepted real BLE coordinate feed exists.
  Local test mode uses separate, visibly synthetic deterministic card data.
- No phone GPS, map, tile, network, location permission, or storage permission
  was added, and private device correlation remains outside presentation.
- The accepted gate passes 134 JVM tests across thirteen suites (protocol 29;
  application 105), lint with `No issues found.`, and debug assembly. The
  9,677,165-byte APK has SHA-256
  `697D73A6E48F1850A2756FB0886A8201C653804FB5A2B9628DD26790C8EC65B1`.
  No phone/device/install/live-location proof exists. V1 remains 30%.

### OT-056 bounded NimBLE runtime owner

- Added a fixed-memory one-connection runtime owner and real ESP-IDF v6.0.2
  adapter for exact startup ordering, protected GATT registration, service-only
  advertising-data fields, queued host callbacks, disconnect cleanup, bounded
  delayed re-advertising, watchdog containment, and exact host stop/deinit.
- OT-054 protected authorization storage remains denied. SC/MITM/bonding
  configuration is not usable-bond evidence; claims and normal commands remain
  closed, and every connection is immediately terminated so an unauthenticated
  peer cannot monopolize the sole connection.
- Thirteen strict owner groups pass at 100/100, target self-check passes
  100/100, static admission passes 3/3, pinned NimBLE indication/stop ordering
  passes, and two builds reproduce the 433,104-byte BIN with SHA-256
  `8A25508B50B29FE2A09CF3390AE53473BBA0BF04F60AE9A6366B930D516FCE2A`.
  All 123 native entries and full Test-Host pass. This is
  `CODED-BUILD-LINKED-NOT-RUN`, `NOT-FLASHED`, no-device evidence. See
  [OT-056 evidence](../tests/hardware/OT-056-2026-08-15.md). V1 remains 30%.

### OT-055 Android connected-device foreground-service owner

- Moved the production BLE facade, runtime, authorization controller, GATT
  leases, and timers into one non-exported `connectedDevice` foreground
  service. Only a visible explicit Bluetooth action can start it; it calls
  foreground disclosure before constructing BLE, returns `START_NOT_STICKY`,
  has no boot receiver/background auto-start, and never retries a claim
  automatically.
- The Activity now owns Local test state separately and observes the service
  through a bounded binder generation. Stop, rotation, and unbind release only
  that observation; explicit Bluetooth-mode exit stops the service, and service
  destruction closes the production graph exactly once. Notification denial on
  Android 13+ is reported as reduced drawer visibility rather than invented
  service failure or invisibility.
- The accepted gate passes 124 JVM tests across twelve suites (protocol 3, 10,
  6, and 10; application 8, 15, 17, 11, 2, 21, 1, and 20), lint with `No issues
  found.`, manifest inspection, and debug assembly. The 9,660,781-byte APK has
  SHA-256
  `33174B72792E2AFC0D03AB52DFAC6613BAE48618BF268C3197D7E04105897722`.
  It was not installed or run on Android, and the firmware service remains
  dormant, so no OS-service, notification, pairing, authorization, Ready, or
  live BLE evidence exists. V1 remains 30%.

### OT-054 protected authorization persistence prerequisite

- Added the exact fixed 32-byte `OAP0/v0` owner/tombstone record and an injected
  protected-store contract requiring fresh expected-generation comparison,
  atomic complete-record plus independently rollback-resistant floor commit,
  and exact readback. CRC is corruption detection only; post-write ambiguity is
  uncertain and keeps authorization faulted closed.
- Added an opaque private bond-reference plus generation boundary and a separate
  device-secret PRF seam for the 128-bit controller token. Public BLE address,
  public ID, peer name/value, and raw key material do not enter this path;
  re-pairing must allocate a new private reference or generation.
- Seventeen strict groups pass at 100/100, the deterministic target reboot
  self-check passes 100/100, static admission passes 3/3, all 122 native host
  executables pass, and two pinned builds are identical. The image is 175,701
  bytes; the 175,824-byte BIN has SHA-256
  `D39430096B7BEDD0F69D9ECCDE2424EDCD635C0BEA904EB2E4FCA3EEED307080`.
  Current target preflight denies because protected NVS/key/private-bond/PRF/
  rollback-floor prerequisites are unavailable. No target production code opens
  NVS or accesses eFuse/HMAC state, and nothing was flashed. See
  [OT-054 evidence](../tests/hardware/OT-054-2026-08-15.md). V1 remains 30%.

### OT-053 Android protected-read production composition

- Wired the accepted provisional authorization client into the explicit
  Bluetooth-mode production composition. There is no fake/local fallback.
  Android bond state remains only a prerequisite; successful protected exact
  20-byte `OTB0/v0.1` Protocol Info access is the device-enforced current-link
  security evidence.
- The composed path performs Protocol Info, advertised MTU 151, exact Stream
  indication subscription, one Claim Start, correlated Pending/terminal, and
  an explicit Snapshot Request only after Accepted/Replaced. Permission,
  disconnect, malformed/stale result, or lifecycle loss closes without
  manufacturing security or authorization success.
- The combined gate passes 101 JVM tests across ten suites (protocol 29;
  application 8, 15, 17, 11, 1, and 20), with zero failures, errors, or skips.
  Lint reports `No issues found.` The 9,644,209-byte debug APK has SHA-256
  `BE385FEB8966210C4C09027388C3F560745F6A075B9CBB1ABF25DC0893C0033C`.
  The target service remains dormant and unregistered, so no phone/device
  pairing, authorization, Ready, install, signing, or live BLE evidence exists;
  V1 remains 30%.

### OT-052 real NimBLE provisional callback adapter

- Added a fixed-memory callback owner and wired the real ESP-IDF v6.0.2 GATT
  registration, connection, security/MTU, exact Stream subscription, AUTHOR,
  indication completion/timeout, disconnect, and physical-decision seams to
  the accepted provisional lifecycle. The generated CCCD is discovered
  independently; no handle arithmetic is used.
- Protected Protocol Info and Command access re-read current device-side
  encryption, authentication, bond, 16-byte key, MTU, and private trusted
  binding evidence. Only authorization claims pass before promotion. Response
  capacity precedes mutation, and immutable connection/generation/session/
  exchange/value/token correlation plus pinned NimBLE teardown ordering closes
  stale completion after handle reuse.
- Ten strict callback-adapter groups at 100/100, target self-check 100/100,
  static admission 3/3, the pinned teardown-order test, all 121 native host
  executables, and two identical pinned builds pass. The image is 170,313
  bytes; the 170,432-byte BIN has SHA-256
  `22CAE43F7AEA9D980602C41E1ACEB49CA1174315EE87598D15E6717A27A1E4D4`.
  The service is `NOT-REGISTERED`, controller `NOT-STARTED`, advertising absent,
  and nothing was flashed. See
  [OT-052 evidence](../tests/hardware/OT-052-2026-08-15.md). V1 remains 30%.

### OT-051 Android provisional-authorization orchestration

- Added the separate exact 20-byte `OTB0/v0.1` decoder and a production-shaped
  runtime claim client. It requires encrypted/authenticated-bond evidence, reads
  Protocol Info at the default MTU, requests the advertised normal MTU, enables
  exact Stream indications, writes one Claim Start, and accepts only correlated
  Pending then terminal authorization frames. A claim-capable payload limit must
  be 28 through 128 bytes.
- Accepted/Replaced permits an explicit Snapshot Request; normal state is never
  inferred before promotion. Denial, timeout, permission loss, disconnect,
  malformed/stale input, and lifecycle release close the exact lease without
  automatic claim retry. Transport timeout remains local uncertainty, not an
  invented device denial.
- The combined gate passes 90 JVM tests across ten suites (protocol 6, 10, 10,
  and 3; application 7, 9, 17, 11, 1, and 16), with zero failures, errors, or
  skips. Lint reports `No issues found.` The 9,644,209-byte debug APK has
  SHA-256
  `28ED3014ACE420F8C531625211D26BD3FB9D522F1349BACA0878F94726534D8A`.
  `MainActivity` still injects the disabled claim client and the default
  security authority remains deny-all. No emulator, phone, peripheral, ADB,
  install, signing, or live authorization evidence exists; V1 remains 30%.

### OT-050 restricted device provisional authorization lifecycle

- Added exact `OTB0/v0.1` claim-capability evidence and a fixed-memory
  one-connection lifecycle binding trusted encrypted/authenticated-bond state,
  exact registered Protocol Info/Command/Stream/CCCD handles, MTU, provisional
  session, exchange, purpose, correlation, and distinct delivery tokens.
- Claim admission requires MTU at least 51 for the fixed 48-byte terminal
  envelope. Pending is reserved and confirmed before later physical/device-
  authority resolution; terminal capacity is reserved before authority
  mutation, and Accepted/Replaced promotes only after exact terminal indication
  confirmation. Normal traffic requires MTU 151. Exact 27-reject/28-accept
  payload-limit boundaries close Protocol Info coherence.
- Twenty strict groups and 100/100 repeats, the complete 120-executable host
  matrix, target self-check 100/100, static admission 3/3, and two pinned ESP-IDF
  v6.0.2 builds pass. The image is 165,349 bytes; the 165,472-byte BIN has
  SHA-256
  `E2ACF6672925D2FF298BD58E7C7BCBA564D46F1B7A6853D67865CE62F09D12B9`.
  The lifecycle is `BUILD-LINKED-NOT-RUN`; real NimBLE provisional access stays
  AUTHOR-denied, the controller/service/advertiser never starts, and nothing was
  flashed. See [OT-050 evidence](../tests/hardware/OT-050-2026-08-15.md). V1
  remains 30%.

### OT-049 Android authorization-wire parity

- Added pure Kotlin parity for the frozen `OTL0/v0` claim Start,
  `OTP0/v0` correlated Pending, and `OTF0/v0` terminal authorization records
  plus their dedicated `OTC0` kinds. Ten shared C++ vectors fix exact payload
  and envelope bytes.
- The externally serialized Kotlin tracker mirrors encrypted/authenticated and
  explicitly negotiated provisional evidence, exact transport generation,
  session, exchange, purpose, and correlation checks, pending-before-terminal,
  one terminal maximum, and exact-close-only connection release. Accepted or
  Replaced is only a client observation of an exact device result; it is not
  device authority or live transport evidence.
- The combined gate passes 77 JVM tests across eight suites (protocol suites 6,
  10, and 10; application suites 6, 17, 11, 1, and 16) and lint with no issues. The
  9,627,825-byte debug APK has SHA-256
  `967FCD7A032ECED63789378F5B3C0F6AC86D06CE9CF3B6B16205E7C49B8093A3`.
  The production claim client remains disabled. No MainActivity/BLE-runtime/
  GATT transport integration, emulator, phone, peripheral, ADB, install,
  signing, or field evidence exists; V1 remains 30%.

### OT-048 fixed authorization wire and response tracker

- Added exact fixed `OTL0/v0` (8-byte Start), `OTP0/v0` (24-byte Pending),
  and `OTF0/v0` (28-byte terminal) records under dedicated `OTC0` kinds
  `0x03`, `0x84`, and `0x85`. The device-issued 128-bit correlation is
  nonzero, boot-privately bound to the exact session/exchange/purpose, and is
  never an identity, address, credential, secret, display value, log value, or
  persisted value.
- A fixed-memory C++ tracker requires explicit future negotiated-support evidence
  plus an encrypted authenticated bond before provisional admission. It
  requires Pending before one exact Accepted/Denied/Replaced terminal result,
  rejects stale/wrong/duplicate/out-of-order input, keeps timeout as a local
  unknown-authority state rather than the wire Unknown denial enum, and requires
  its owner to call exact connection close before another transport generation
  may open.
- Fourteen strict groups, 100/100 repeats, ten shared vectors, and the complete
  119-executable host matrix pass. At OT-048 acceptance `OTB0/v0` had no claim
  capability, the GATT path required application authorization before
  negotiation, and no
  provisional GATT, authorization target/runtime integration, device access,
  or physical evidence exists. Because three shared sources are already target-
  linked, two pinned ESP-IDF v6.0.2 builds also reproduced the generic
  157,957-byte image (158,080-byte BIN) after adding exact kind recognition and
  normal-path rejection. The new wire/tracker source is absent from the link
  map and remains host-only; see
  [OT-048 target evidence](../tests/hardware/OT-048-2026-08-15.md). V1 remains
  30%.

### OT-047 device-authoritative Android authorization UX

- Added explicit authorize-this-phone and replace-lost-phone flows to Bluetooth
  mode. The UI instructs the user to operate the physical device within 30
  seconds and distinguishes Pending, Accepted, authoritative Denied, Replaced,
  local invalid-result, expired/unknown, and unavailable outcomes.
- Device-issued opaque claim tokens are bounded before any callback queue,
  matched to the exact purpose and controller generation, and never displayed
  or persisted. Timeout or malformed/lost result reports unknown device
  authority and requires reconnect/resync; it cannot claim rollback.
- Permission loss, mode switch, lifecycle stop/close, observer re-entry, stale
  callbacks, queue pressure, and synchronous timer completion release owned
  leases. If injected claim cleanup throws, the attempt is contained and local
  claim authority plus timer/runtime ownership still close independently. The
  production claim client remains disabled, so no bonding or live authorization
  occurs.
- The exact gate passes 66 JVM tests and lint. The 9,611,441-byte debug APK has
  SHA-256
  `3EB3986BD17F3DFC918936CF8978E44A36089E38D9CDCD877336BB9A16024C44`.
  No phone, emulator, ADB, BLE peripheral, or LoRa device was accessed; V1
  remains 30%.

### OT-046 one-phone authorization authority

- Added a fixed-memory, target-neutral device authority for one bonded phone.
  A trusted lower layer supplies a stable opaque 128-bit bond token that cannot
  be an address, public/client identifier, client value, or cryptographic key.
- Encrypted authenticated claims bind exact boot, strictly increasing session,
  and private controller challenges. Explicit physical claim, revoke, replace,
  and reset windows expire after 30 seconds and reject replay, clock rollback,
  invalid actions, a second controller, and stale sessions.
- An injected backend owns atomic compare/commit/exact-readback plus a rollback-
  resistant generation floor. Failed commit guarantees no durable change;
  uncertain/conflicted/rollback evidence latches closed. Status/results are
  redacted.
- Sixteen strict groups, 100/100 repeats, and the complete 118-executable host
  matrix pass. This is host-only, target-neutral, not build-linked, and has no
  BLE bond-store, persistence, physical-input, target, or device evidence; V1
  remains 30%.

### OT-045 explicit Android Bluetooth mode and lifecycle wiring

- Replaced the fake-only entry point with an explicit choice between Local test
  mode and Bluetooth-device mode. Bluetooth mode requests Android 12+ Nearby
  Devices permission, provides settings recovery, scans, selects one candidate,
  connects/disconnects, and exposes the accepted typed actions. It never falls
  back silently to local simulation.
- One controller/lifecycle binding owns runtime and facade startup, stop,
  resume, destruction, late permission callbacks, mode switches, observer re-
  entry, and exactly-once final cleanup. The production application-security
  authority remains deny-all, so the real path cannot reach Ready yet.
- Six envelope, ten semantic, six Android-policy, 17 BLE-runtime, 11 fake-
  controller, and nine new mode/lifecycle tests pass with clean lint. The
  9,595,057-byte debug APK has SHA-256
  `0CCD4DECAAAE712A587DB97BC744B515E97008532FAA834BBF3D7BE4C715D76C`
  and declares only Scan with `neverForLocation`, Connect, and AndroidX's
  generated same-app permission. No phone, emulator, ADB, BLE peripheral, or
  LoRa device was accessed; V1 remains 30%.

### OT-044 response-safe GATT session lifecycle

- Added a fixed-memory, target-neutral one-connection session owner with exact
  Command, Stream, and registered CCCD handles; ATT MTU; encrypted,
  authenticated, and application-authorized evidence; indication-only
  subscription; exact coordinator session; and one outstanding response token.
- The indication sink reserves the complete response before coordinator
  mutation. Congestion and guarded callback re-entry reject without mutation or
  state advance; wrong/stale completion preserves the exact pending response.
  Unsubscribe, security loss, submit failure, negative exact completion, or
  timeout contain and block; exact disconnect clears the terminal tombstone.
- Fifteen strict groups and 100/100 repeats pass. Target boot self-check and
  static admission pass 100/100; two pinned ESP-IDF v6.0.2 builds reproduce a
  157,957-byte generic image with a 158,080-byte BIN. Exact hashes are recorded
  in [OT-044 evidence](../tests/hardware/OT-044-2026-08-15.md).
- The result remains generic 2 MB, `BUILD-LINKED-NOT-RUN`, `NOT-FLASHED`,
  controller `NOT-STARTED`, advertising `NOT-IMPLEMENTED`, authorization
  `NOT-INJECTED`, and real NimBLE Command dispatch denied. No device or port was
  accessed; V1 remains 30%.

### OT-043 unwired Android BluetoothGatt facade

- Added a concrete Android 12+ Bluetooth facade behind the accepted lifecycle
  owner. It filters the exact service, bounds scan duration/results and opaque
  tokens, keeps callbacks on the main thread, validates the complete GATT
  profile, and uses indication-only Stream subscription.
- API 31/32 legacy and API 33+ value-safe GATT calls are version-gated. Every
  active state- or data-bearing queued scan/GATT callback rechecks its
  operation-specific Nearby Devices permission; disconnected cleanup remains
  best-effort. Revocation and contained `SecurityException` clear local
  ownership and emit typed privacy-safe failure without leaking an address or
  platform exception.
- Six base-protocol, ten semantic, six Android-policy, 17 BLE-runtime, and 11
  controller tests pass with clean lint. The 9,656,378-byte debug APK has
  SHA-256
  `CAAC3922EBC2BD011F12EE4A334DA98FBA1AE9467228C23174ED658F3F650AFE`
  and declares only Scan with `neverForLocation`, Connect, and AndroidX's
  generated same-app permission. The activity remains fake-only/unwired and
  cannot request Nearby Devices access; no emulator, ADB, or BLE device was
  accessed. V1 remains 30%.

### OT-042 dormant NimBLE GATT definition linked into the target

- Added the exact BLE Companion GATT v0 service and three characteristics plus
  one-connection Secure Connections-only NimBLE peripheral/GATT-server
  configuration to the generic ESP32-S3 target candidate.
- Registration requires injected application authorization and coordinator
  authority. The application does not register the service, start NimBLE or the
  controller, or advertise. Command writes are denied before coordinator
  mutation until exact registered CCCD handles and per-connection indication
  subscription/disconnect ownership exist.
- Static admission passes 3/3 and 100/100 repeats. Two pinned ESP-IDF v6.0.2
  builds reproduce a 155,061-byte image and retain all five companion/GATT/self-
  check objects. Exact hashes are recorded in
  [OT-042 evidence](../tests/hardware/OT-042-2026-08-15.md).
- The result remains generic 2 MB, `BUILD-LINKED-NOT-RUN`, `NOT-FLASHED`,
  controller `NOT-STARTED`, advertising `NOT-IMPLEMENTED`, authorization
  `NOT-INJECTED`, and runtime logging `UNREVIEWED`. No device or port was
  accessed; V1 remains 30%.

## 2026-08-14

### OT-041 lifecycle-safe unwired Android BLE runtime boundary

- Added a pure Kotlin owner for one scan/GATT/reconnect generation behind
  injected Android Bluetooth and timer facades. It fixes the four v0 GATT
  identifiers and orders encrypted/authenticated bond plus application
  authorization before MTU, Protocol Info, indication-only Stream subscription,
  and the initial authoritative snapshot.
- Global and negotiated fragment bounds, active session/action correlation,
  owner-thread callbacks, phase and result timeouts, reconnect exhaustion,
  stale generations, observer re-entrancy, and lifecycle stop/destroy fail
  closed; stop/destroy releases every scan, GATT, reconnect, and timer lease.
  A throwing presentation observer is detached without interrupting or
  orphaning the coherently owned transport.
- Six base-protocol, ten semantic, 17 BLE-runtime, and eleven controller tests
  pass in a clean isolated build; lint reports zero issues. The 9,545,745-byte
  debug APK has SHA-256
  `54C79FA4773A25704D1D33619B0AA93EED3CB7EA78E8B921A2D31FADEDD072BB`.
  The visible app remains fake-only and the manifest remains Bluetooth,
  location, internet, and storage permission-free. No Android Bluetooth facade,
  phone/device/emulator/ADB/BLE access, install, signing, or field evidence
  exists; V1 remains 30%.

### OT-040 companion coordinator linked into the build-only target

- Linked the accepted fixed-memory request coordinator into the generic
  `heltec_v4_bench` candidate and added a deterministic target-local boot
  self-check over fixed fake authorities.
- Exact action/result and snapshot/status envelopes, one prepare/commit
  application, response correlation, and byte-identical duplicate replay
  without a second authority call pass strict native checks and 100/100 repeats.
  Static target admission and the complete 116-executable host matrix pass.
- ESP-IDF v6.0.2 reproducibly builds a 148,949-byte application image with the
  protocol, semantics, coordinator, and boot-self-check objects retained. Exact
  artifacts are recorded in
  [OT-040 evidence](../tests/hardware/OT-040-2026-08-14.md).
- The result remains generic 2 MB, `BUILD-LINKED-NOT-RUN`, `NOT-FLASHED`, and
  `UNREVIEWED-RUNTIME`. The target path did not open or write a device; fixed
  fake authorities provide no NimBLE/GATT, real authority, radio, GNSS,
  storage, delivery, or physical evidence. OT-034 stays `partial`; V1 remains
  30%.

### OT-039 duplicate-safe device companion request coordinator

- Added one fixed-memory C++ owner above the accepted session guard and
  semantic codecs. It accepts only one complete client request, invokes
  injected snapshot/action authority, and returns an exactly correlated
  snapshot or action-result envelope.
- Actions use a pure prepare followed by one atomic commit. Output capacity and
  exact semantic/envelope response bytes are established before commit;
  non-successful commit guarantees no action was applied. Exact duplicate
  requests replay the cached response without calling authority again, while
  same-ID byte conflicts, stale/old sessions, and exhausted IDs fail closed.
- Sixteen strict groups plus 100/100 repeats cover response vectors, aliasing,
  duplicates/conflicts, queue-full/stale-alert results, terminal authority
  failures, unchanged output, and close/reopen isolation. The complete host
  matrix is now 115 executed C++ test binaries. No BLE stack, target adapter,
  radio delivery, hardware access, or physical result exists; V1 remains 30%.

### OT-038 Android semantic parity and typed fake workflow

- Added strict Kotlin `OTX0/v0`, `OTN0/v0`, `OTA0/v0`, and `OTR0/v0`
  codecs using nine shared C++ golden rows and exact single-fragment `OTC0`
  kind binding.
- The connected fake-only Compose surface now presents typed test status and
  submits all four quick statuses, an exact pending-alert acknowledgement, and
  explicit position-sharing Start/Stop. Fake session/exchange IDs are bounded
  and monotonic; result envelopes are correlated and round-tripped; queue,
  revision, session, and exchange exhaustion reject before mutation.
- Six envelope, ten semantic, and eleven app-state tests pass with clean lint
  and debug APK assembly. The current local APK is 9,914,201 bytes with SHA-256
  `8ED7B6C4789160CB7AD6BBC8BC43E914F73CB1F928BE23EE42D7D10A4A840F75`.
  UI outcome copy is explicitly fake/test-only and the main surface scrolls.
  No Bluetooth permission, adapter, device/emulator access, lifecycle-safe
  session, install, signing, or field evidence exists; V1 remains 30%.

### OT-037 companion codecs linked into the build-only target

- Linked the accepted `OTB0/v0`, `OTC0/v0`, `OTX0/v0`, `OTN0/v0`,
  `OTA0/v0`, and `OTR0/v0` C++ sources into the generic
  `heltec_v4_bench` ESP-IDF candidate.
- Added a boot-path self-check that compares exact fixed Protocol Info,
  action, and full envelope-plus-action vectors, decodes them, and requires the
  semantic dispatcher to accept the exact action-request binding. Success and
  failure logs are fixed; failure suspends before startup or heartbeat.
- Static admission passes 3/3 and 100/100 repeats. The pinned ESP-IDF v6.0.2
  build and a hash-stable incremental rebuild pass. The application image is
  145,657 bytes, 3,692 bytes larger than OT-034, and both companion source
  objects are present in the link map. Exact artifacts are recorded in
  [OT-037 evidence](../tests/hardware/OT-037-2026-08-14.md).
- The result remains `BUILD-LINKED-NOT-RUN`, `NOT-FLASHED`, and
  `UNREVIEWED-RUNTIME`. No device was accessed. The generic 2 MB/DIO/80 MHz
  profile, exact-board authority, recovery, BLE/GATT runtime, radio, GNSS,
  storage, and physical evidence remain open. OT-034 stays `partial`; V1
  remains 30%.

### OT-036 buildable Android client foundation

- Added a native Kotlin/Jetpack Compose Android project with a stable technical
  application/package identity and the visible working name `Limited
  Underground Trail`. The shell presents explicit Disconnected, Selecting,
  Connecting, Connected, and Failed states over a deterministic fake transport;
  it performs no Bluetooth discovery or device I/O.
- Added a pure Kotlin strict `OTB0/v0` and `OTC0/v0` codec. Its six tests consume
  the shared C++ golden bytes and cover exact vectors, every known frame kind,
  maximum fragmentation, malformed/version/reserve/enum rejection, invalid
  limits and identifiers, and rejection of payloads over 128 bytes before copy.
  Four application-state tests cover selection, connection, failure,
  disconnect, single-active-connection, and invalid-transition containment.
- Pinned Java 17, Gradle 8.11.1 with checksum, Android platform 35/build-tools
  35.0.0, AGP 8.7.3, and Kotlin/Compose 2.0.21. The focused gate passes all 10
  JVM tests, warning-as-error lint with no issue, and debug APK assembly. An
  independent audit confirmed the package/label/SDK bounds and no Bluetooth,
  nearby-device, location, internet, storage, or management permission.
- The controller is not Android lifecycle-safe, errors are fake-only strings,
  and there is no live BLE, real GATT/security session, semantic device binding,
  install, signing, store package, or physical evidence. No device was accessed,
  and V1 remains 30%.

### OT-035 fixed companion semantic payloads

- Added four exact brand-neutral, fixed-capacity semantic records above OT-033:
  the 8-byte `OTX0/v0` snapshot request, 32-byte `OTN0/v0` status snapshot,
  20-byte `OTA0/v0` user intent, and 20-byte `OTR0/v0` action result. A strict
  dispatcher rejects every record under the wrong `OTC0` frame kind.
- The snapshot carries only typed device-owned radio/GNSS/power/position state,
  queue count, revision, and optional exact pending critical-alert ID. Actions
  admit the four canonical quick-status IDs, exact-alert acknowledgement, and
  distinct position-sharing Start/Stop. Results separate local admission,
  device queue admission, and rejection; queued is never radio-delivery proof.
- Thirteen focused warning-free groups, 100/100 repeats, and the complete
  114-executable host/publication-safety gate pass. OT-035 itself contains no
  BLE stack, Android binding, target runtime owner, result cache, coordinates,
  text, message history, group secret, or device evidence. OT-037 later links
  these codecs into a build-only target without executing them. No hardware was
  accessed or written, and V1 remains 30%.

### OT-033 one-controller BLE companion protocol foundation

- Added brand-neutral `OTB0/v0` Protocol Info and `OTC0/v0` fragment codecs for
  a three-characteristic production GATT boundary. Fixed arrays, exact lengths,
  a 128-byte fragment payload, 16-fragment ceiling, and strict version/role/
  capability/kind/reserve validation keep the surface bounded.
- Added a one-controller session guard that requires injected encrypted-link,
  authenticated-bond, and application-authorization evidence. Exact private
  controller/session binding, monotonic non-wrapping session/request IDs,
  duplicate classification, stale rejection, and direction/single-fragment
  action rules fail closed.
- Fifteen focused warning-free host groups, 100/100 repeats, and the complete
  113-executable host/publication-safety gate pass. This is not a BLE stack,
  pairing method, Android app, state/action payload, target binding, radio/GNSS
  path, or physical-device result. No device was accessed or written, and V1 is
  unchanged.

### OT-034 build-only Heltec V4 ESP32-S3 target candidate

- Added a separate `firmware/targets/heltec_v4_bench` ESP-IDF candidate with a
  machine-readable `OTTB0` contract pinned to ESP-IDF v6.0.2 and `esp32s3`.
  The exact received revision remains unknown, support is false, and device
  writing is explicitly unauthorized.
- The application emits one fixed startup line plus a recurring USB
  Serial/JTAG heartbeat. Its only application-owned dynamic value is boot-local
  elapsed milliseconds, and it reads no device-specific identifier. ESP-IDF
  boot/runtime logs and the generated default partition table remain unreviewed
  build/runtime surfaces. The application does not initialize, access, or bind
  radio, BLE, Wi-Fi, GNSS, persistence, identity, secrets, GPIO, display,
  power, or the complete portable-client composition.
- Three host admission groups enforce those boundaries and reject device-write
  tooling. PowerShell, Python, JSON, and publication-safety checks pass. The
  pinned ESP-IDF v6.0.2 native build/size gate also passes: 141,965 application
  bytes, 86% of the application partition free, exact artifact hashes, and a
  hash-stable 8.05-second incremental rerun. The result is explicitly
  `NOT-FLASHED`; no device was discovered, opened, or changed. Its generic
  2 MB/DIO/80 MHz image header and NVS/PHY/factory table are not the observed
  16 MB/2 MB-PSRAM Heltec profile. Exact-board authority, profile rebuild,
  runtime-log review, manual ROM recovery, physical behavior, and support remain
  open. OT-034 is `partial`; V1 is 30%.

### OT-032 Provisional Limited Underground Trail product-family names

- Accepted `Limited Underground` as the parent working identity and `Limited
  Underground Trail` as both the Android application and umbrella family.
  Essential identifies the screenless phone-required LoRa companion; Gold the
  one-touchscreen client; Platinum the two-display client; and `Limited
  Underground Trail Repeater` the optional repeater.
- Accepted `Limited Underground Firmware Loader` for the shared desktop utility.
  It remains visibly `Preview` and `Inspection only` until real firmware writing
  and recovery have passed their applicable physical acceptance gates.
- Decision 0008 keeps all names provisional pending professional clearance,
  prohibits `®`, and preserves the existing OpenTrail repository/folders,
  namespaces, `OT-*` records, protocols, GATT/schema/crypto/compatibility/board
  identifiers, and device IDs. No V1 evidence, support, firmware, hardware, or
  release claim changes.
- The warning-free 59-scenario Windows loader suite passed with the new title.
  A temporary self-contained 464-file package then built under the new archive
  and manifest identity, passed independent inspection-only verification, and
  was removed; no public release artifact was created.

### OT-030C shared bounded messages, Compose, and critical acknowledgement

- Extended the renderer-neutral C++ `PortableUiShell` and render plan with
  Message center, Inbox, Outbox, detail, fixed-template Compose, and
  confirmation screens. The compact `UiFrame` remains exactly 24 bytes; copied
  message/text presentation lives in a shell-owned `UiPresentationSidecar` for
  the exact offered frame, preserving the legacy embedded ABI and result-object
  memory budgets. The shared boundary owns newest-first ordering, selection,
  epoch-scoped read markers, read-on-successful-detail-presentation, eight fixed
  templates, and held acknowledgement of an exact active inbound critical
  alert; WPF remains only a renderer and action-slot adapter.
- Fixed the presentation snapshot at 12 messages and 96 printable-ASCII bytes
  per message. Four pointer-free owned-text slots carry visible copies. Text
  that cannot be represented has an explicit mutually exclusive truncated or
  unavailable state and canonical C++ presentation rather than an invented or
  partially trusted host string.
- Added native UI protocol v2 with a 4096-byte command and 8192-byte reply
  limit, newline completion, exact fields, uppercase hexadecimal text, one
  pending offer, and generation/revision/request/session/template/sequence
  correlation. Version 1, embedded NUL, partial EOF, oversized input, malformed
  hex or exceptional state, stale input, replayed evidence, and contradictory
  completion fail without applying portable state.
- Preserved transport authority below the shared presentation model. Queue
  admission returns the applied bridge-session epoch and message sequence;
  fixed-template completion requires exact newer matching evidence. Alert ACK
  requires an exact newer acknowledgement for the selected active critical
  message. Local loopback supports both flows. Live USB template chat and
  acknowledgement requests fail closed. The helper protocol can decode an
  inbound correlated `OTS0:A` observation, but it can advance only an already-
  outbound matching critical alert and provides no authentication or
  authoritative delivery evidence.
- The accepted warning-free focused gate passes strict C++ shell/render tests, 33
  Core groups, 23 Windows bridge groups, 15 private USB-helper groups, ten
  native-protocol groups, and 11 WPF groups. The integrated WPF run includes
  exact-once request handling and two native LCD sessions crossing one exact
  fixed-template message over local loopback.
- The Home, Compose, post-send Client A, and inbound-detail Client B renders
  passed representative visual review. After message presentation moved to the
  exact-offer sidecar, the complete expanded 112-executable host matrix and both
  publication-safety layers passed. Remote publication verification remains
  pending. OT-030C is `done` for this bounded host/shared-model increment;
  parent OT-030 remains `partial`, V1 stays at 29%, and no production packet,
  real LoRa, authenticated peer, physical LCD/input, target-firmware, clean-
  machine, installer, or supported-hardware result follows.

### OT-030B shared portable UI and bounded companion bridge

- Retired the OT-030A generic WPF application screens and moved portable Home,
  Status, Quick, Critical, Archive, recovery, and fault behavior into the shared
  C++ `PortableUiShell` and canonical fixed logical render plan. WPF renders
  offered primitives inside the 466 x 466 circle and maps input to exact action
  slots; host connection/evidence controls remain outside that surface.
- Added two-phase offer/present/commit with one pending offer, strict generation
  and revision checks, typed request completion, render rejection, recovery/
  fault arbitration, and close-time service draining. A failed presentation or
  stale input cannot mutate portable state or emit a request.
- Added passive VID/PID-only USB-candidate discovery. A recognized candidate is
  never opened or queried until explicit selection; open rechecks its private
  binding and exact allowlisted companion runtime. One endpoint cannot belong to
  both clients, assignment changes publish coherent A/B snapshots, and Forget
  removes the private association. The SenseCAP repeater role is excluded.
- Bounded helper/native process input, output, stderr, timeouts, cancellation,
  teardown, and restart. Ambiguous post-write failure is terminal. The live USB
  application admits only fixed quick-status and critical-alert requests;
  acknowledgement, arbitrary chat, archive, and position requests fail closed.
  The helper can decode an inbound correlated `OTS0:A` observation, which can
  advance only an already-outbound matching alert. This remains unauthenticated
  simulator-test evidence.
- The accepted focused gate passed 32 Core, 23 Windows bridge, 15 private
  helper, and 11 integrated WPF groups with warning-free Release builds,
  deterministic scale renders, and visual review. No hardware or serial port
  was accessed. The result proves shared host presentation and bounded bridge
  behavior, not a production OpenTrail packet, radio/peer delivery, target
  firmware, physical LCD/input, or supported hardware.

### OT-030A isolated dual virtual-LCD simulator shell

- Added one laptop-only .NET 8 WPF simulator process that opens separate
  Client A and Client B virtual-LCD windows over independently owned connection,
  outgoing-queue, message-history, alert-history, freshness, and error state.
- The current injected transport is explicitly local synthetic loopback. Two
  allowlisted simulated companions use private opaque endpoints with exclusive
  assignment; no USB enumeration/open, MeshCore command, reset, flash,
  configuration, network service, cloud, account, or persistent assignment is
  present.
- Fixed limits are 32 outgoing commands per client, 128 message entries, 32
  alert entries, and 64 pending observations per synthetic peer. Text is
  bounded/printable, full queues reject, stale state is visible, clock rollback
  faults, and one client disconnect/reconnect or close does not change the
  other.
- The LCD copy separates queued-local, accepted-by-local-bridge, observed-at-
  peer-simulator, and peer-simulator-acknowledgement evidence. The test-alert
  action is explicitly synthetic and does not claim the canonical held critical
  confirmation. A failed message request retains its draft.
- Focused Release runs pass 17 core groups and ten integrated WPF groups,
  including two-window construction, real core-presenter traffic, minimum 44 x
  44 target size at the 560 x 640 window minimum, theme round trip, classic
  disabled contrast, navigation, failed-draft retention, and one-window close
  isolation, plus close-time draining of an in-flight periodic service tick.
  Core repeats pass 100/100; the overlapping-command group passes 100 serialized
  Connect/Reconnect races with explicit post-await Dispatcher marshalling.
  Deterministic
  100%/125%/150%/200% bitmap checks pass; the 100% Client A home render received
  visual review with no layout blocker. The complete local `tools/Test-Host.ps1`
  gate exits 0 with the existing 111 C++ executables, 59 loader groups, both
  publication-safety layers, and this warning-free 17-core/10-WPF simulator
  gate. The aggregate loader roster is separate, pre-existing loader evidence;
  remote CI confirmation remains a per-push gate.
- OT-030 remains `partial`: live two-device USB/MeshCore binding, generation-
  safe reconnect, private remembered assignments, actual protocol/firmware,
  real LoRa, physical LCD/touch/readability/power/thermal/boot/recovery, real-
  monitor DPI/theme/assistive-technology acceptance, packaging, installer,
  signing, clean-machine, and supported-hardware evidence remain open. V1 stays
  at 29%.

### OT-031 Shared Android-companion and standalone-touchscreen direction

- Accepted one-repository, shared-protocol direction for a future affordable
  Android companion using a separately approved mesh device and the original
  self-contained touchscreen client. The simulator is a shared behavior
  reference; platform and hardware adapters retain separate evidence gates.
- The Android path does not introduce a phone dependency into the existing
  four-self-contained-unit V1, and no current milestone changes. Android
  lifecycle/permissions/accessibility/signing/distribution and device approval
  remain open; iPhone and app-store direction are undecided.

### OT-020B host-only Wio GNSS Windows authority

- Added the Windows authority required below a future supervised Wio adapter.
  A bounded, no-overwrite DPAPI CurrentUser store owns one 32-byte HMAC key;
  separate HMAC domains derive an opaque target token and a session-scoped
  continuity token. The latter is not a device boot identity.
- A nonblocking per-target named mutex covers same-process and cross-process
  ownership. Busy, abandoned, raced, wait-failed, release-uncertain, or handle-
  close-uncertain paths fail closed; uncertain cleanup poisons the target for
  the process rather than permitting a second owner.
- Two reduced observations span a requested five-second quiet interval and
  require unchanged transport generation, plausible monotonic uptime, zero
  pending work, and no packet/airtime/flood/direct change. The prior-window
  authority gap is exactly bounded: 180 seconds passes and 180.001 seconds
  fails. Clock/read/wait failures and raw exception tracebacks remain private
  and latch the authority closed.
- Exact focused outputs were `PASS: 15 host-only Wio GNSS authority scenario
  groups` and, separately, `PASS: 15 host-only Wio GNSS lifecycle scenario
  groups`. The hardened complete host gate exited 0 with publication safety;
  Windows PowerShell parsing and the final diff check passed.
- OT-020B contains no serial, PnP, BLE, MeshCore, discovery, live-device, or
  mutable device-command surface. The complete gate's pre-existing read-only
  loader precheck separately observed the public one-Heltec/one-SenseCAP/one-
  Wio roster; it is not OT-020B device evidence.
- OT-020 remains `partial`, the Wio remains `experimented`, its missing
  shipping/pre-write state and entire live GNSS phase remain open, and V1 stays
  at 29%. No hardware compatibility, support, or regulatory claim follows.

### OT-020A host-only Wio GNSS lifecycle/recovery coordinator

- Added a deterministic host-only coordinator for a future supervised Wio GNSS
  pass. It requires an exclusive lease, exactly bound public target/firmware/
  role, location-safe policy, GPS read back off, zero pending work, and no
  existing recovery journal before it can request GPS on.
- The coordinator creates durable no-overwrite recovery authority before
  enable, resolves enable acknowledgement by readback, exposes only telemetry
  presence, and always attempts GPS-off restoration. It deletes the journal only
  after off readback and post-restore target rebinding; expected-record
  replacement/deletion rejects journal conflicts.
- Two settled post-restore counter reads must match the baseline with the same
  session-scoped continuity token, zero pending work, and no traffic delta. Reset,
  continuity loss, pending work, transmission, or an unsettled read invalidates
  the guard. An existing journal forces recovery-only handling that can verify/
  request off but cannot enable GPS.
- Exact focused output was `PASS: 15 host-only Wio GNSS lifecycle scenario
  groups`. The complete `tools/Test-Host.ps1` gate then exited 0 with that exact
  result, publication safety, all host matrices, and existing read-only loader
  acceptance. The tests use synthetic injected adapters only; no live adapter
  or device I/O, GNSS change, transmission, coordinate capture, BLE/DFU action,
  reset, or flash occurred.
- OT-020 remains `partial`, the Wio remains `experimented`, its missing
  shipping/pre-write state is preserved, and the entire live GNSS phase remains
  open. This adds no compatibility/support claim and leaves V1 at 29%.

### OT-019AI source-free minimum-window accessibility probe

- An independent source-free probe passed against the exact retained package
  and the public `Heltec V4 OLED`, `SenseCAP Solar`, and `Wio Tracker L1`
  roster. At 96 DPI, UI Automation Transform resized the packaged production
  window to exactly 900 x 620.
- The Wio card began offscreen at x=425, y=1085, width=342, height=635. Its real
  out-of-process `ScrollItem` provider moved it onscreen to x=425, y=254 without
  changing its size. Refresh focus, empty selection, disabled bundle/Flash
  authority, enabled Refresh, and the exact three-found/three-runtime-
  identified/zero-ready summary held.
- No `inspection-error` peer was present before or after. Cleanup left zero
  owned processes and zero owned temporary directories.
- The first integrated combined assertion exposed a verifier timing race: it
  could sample post-refresh state before the complete UI had settled. That
  failure did not establish a product defect. The verifier now waits for the
  complete roster, summary, selection, action, Refresh, and error state before
  evaluating the assertions.
- Three consecutive hardened runs—a two-repeat batch and one final reviewer-
  hardened run—then each passed exact package/roster verification, three UI
  Automation Refresh cycles, minimum-window `ScrollItem`, initial/selected/
  post-refresh no-error checks, privacy, manifest/hash/launch, and zero-residue
  cleanup. The complete `tools/Test-Host.ps1` gate and Windows PowerShell 5.1
  parse/publication-safety checks pass. OT-019AI is `done`.
- This adds no physical-input, Narrator, clean-machine, writer/recovery,
  hardware-compatibility, or V1-progress claim.

### Wio loader recognition and failed-refresh accessibility recovery

- Extended both current-tree privacy-safe loader paths to recognize the public
  Wio USB/runtime family without emitting local ports, private identity, raw
  replies, channel data, PINs, or coordinates. The warning-free C# suite now
  passes 59 groups.
- Three consecutive built-in production refreshes returned the expected current
  roster of one Heltec V4 companion, one SenseCAP Solar repeater, and one Wio
  Tracker L1 companion. All three were runtime-identified, zero were ready to
  flash, each refresh cleared selection/action state, and no mutation occurred.
- The new failure-to-recovery gate found a real accessibility defect: after an
  inspection failure recovered, the collapsed error peer could retain stale
  assertive text. Hidden error state now clears its text, Automation ID, and
  help, sets its live setting Off, and disappears from the recovered automation
  tree; only an actual current visible failure is assertive.
- Replaced the second-Heltec visual fixture with the current Wio card and
  regenerated all nine production-XAML images. Desktop, 900×620 minimum,
  scrolled/focused, deterministic high-contrast, and 125%/150%/200% review
  shows the longer Wio profile copy wrapping within its card with no horizontal
  clipping; at minimum width the third card remains vertically reachable.
- The complete 111-executable native host matrix, seven fixture-driven Wio
  preflight scenarios, updated Python loader/runtime/discovery groups,
  publication-safety scans, cross-tool signature vector, and warning-free
  59-group Windows suite pass from the integrated tree.
- RID-restored the accepted source into a replacement 464-file self-contained
  package. Independent verification matched every payload hash, enforced the
  inspection-only boundary, launched a fresh extraction, and completed three
  external UI Automation selection/Refresh/live-event/heading cycles while
  requiring the exact public roster `Heltec V4 OLED`, `SenseCAP Solar`, and
  `Wio Tracker L1`. The retained ZIP is 72,103,538 bytes with SHA-256
  `133A4E133A78D0CE789873B6E43226EAA455B59EDFF81D8DCF4369C172DED2C5`.
  A non-remediating Windows Defender custom scan inspected the exact archive
  with exclusions ignored and found no threats.
- This remains local engineering/package evidence. OT-020 stays
  `partial`/`experimented`; packaged failure injection, installer/clean-machine,
  code-signing, distribution, and physical update remain open, and the
  evidence-weighted V1 percentage is unchanged.

## 2026-08-13

### OT-020 First privacy-safe Wio Tracker L1 USB/runtime pass

- Advanced OT-020 from `planned` to `partial` and classified the arrived owner-
  reported Wio Tracker L1 Pro only as `experimented`. Windows correlated its
  public USB model as `Seeed Wio Tracker L1`, family `2886:1667`, without
  retaining a transient COM assignment, device path, serial number, identity,
  channel value, PIN, BLE address, or coordinate. No `TRACKER L1` DFU volume was
  present in normal runtime; DFU was not entered.
- Recorded the owner's boundary that the unit was already flashed as MeshCore
  USB Companion and configured for a USA frequency plan before inspection.
  Shipping/pre-write firmware, role, settings, exact flasher target, and erase
  history therefore were not preserved or independently verified.
- A fixed read-only MeshCLI pass returned firmware `v1.17.0-727fc05`, build
  09-Aug-2026, repeat false, 910.525 MHz/BW 62.5 kHz/SF7/CR5/configured and
  maximum 22 dBm, a transient 4.111 V battery snapshot, and zero errors, queue,
  packets, airtime, and receive errors. Three additional cycles kept the public
  model, firmware, profile, and zero error/traffic state stable while uptime
  increased.
- GNSS was detected but inactive with no GPS telemetry, and no setting changed.
  A non-transmitting comparison with the connected Heltec reduced channel 0 to
  in-memory match booleans, found both default scopes unconfigured, confirmed
  distinct identities without emitting them, and found clocks within one
  second. No transmission, BLE, reset, flash, recovery, coordinate capture, or
  clean-machine validation occurred.
- Over-air interoperability, GNSS activation/fix/loss, exterior label/SKU/
  revision, antenna/RF/regulatory, power/endurance, BLE, and DFU/recovery remain
  open. Current-tree loader recognition subsequently passed locally on
  2026-08-14; replacement-package/external verification remains open. No
  supported/validated hardware or field-legality claim follows, and the
  evidence-weighted V1 percentage is unchanged.

See [the dated OT-020 evidence](../tests/hardware/OT-020-2026-08-13.md).

### Every disabled production button accepted through its rendered surface

- Replaced the palette-only/one-footer sampling with a shown-window six-state
  matrix: classic and deterministic high contrast, each in ready/unselected,
  ready/selected, and held busy-refresh states. It enumerates the exact disabled
  controls—three card Flash actions, footer Flash, conditional bundle selection,
  and busy Refresh—and measures each resolved foreground against its actual
  rendered `ButtonBorder` background.
- The first instance-level run exposed a real style-precedence defect: local
  button foreground values could outrank the shared disabled-state trigger even
  though the semantic resource pair passed. Removing those local values leaves
  one template responsible for enabled and disabled colors. Every measured brush
  is now opaque and matches the semantic pair at >=4.5:1 classic and >=7:1
  deterministic high contrast; refresh completion restores three unselected
  cards and keeps bundle/Flash authority blocked.
- Regenerating the retained evidence also exposed a harness-ordering artifact:
  captures taken after the shared fixture had been shown and resized could keep
  its 1120-pixel layout inside a 900-pixel bitmap. Baseline bitmap capture now
  occurs before that fixture is shown; fresh classic and high-contrast review
  again shows the intended two-plus-one minimum-width wrap without clipping.
- The warning-free suite remains 58 groups because this strengthens the existing
  contrast group. It proves resolved WPF control/template colors, not final pixel
  antialiasing, live switching through every Windows contrast theme, Narrator or
  Braille UX, installer lifecycle, or clean-machine operation.
- The production-XAML change was RID-restored into a fresh 464-file self-contained
  package. Its independent extraction, manifest/hash, source-free launch, and
  three Windows PowerShell 5.1 external UI Automation selection/Refresh/live-
  event/heading cycles pass. The retained archive is 72,103,021 bytes with
  SHA-256 `A6D60D0188F5DD7BA51B9792187080EEF4575F0B30653EF6AAC9AFE448CACAC2`;
  it remains Git-ignored and is not a public release. The contrast matrix itself
  remains local shown-window/template evidence, not packaged pixel evidence.

### Packaged heading hierarchy and reverse focus traversal

- Added semantic headings to the production XAML without changing its visible
  layout: the full utility title is level 1; current inspection, bundle, and
  safe-mode status are level 2; and each validated public device name is level
  3. The exact seven-heading sequence contains no internal candidate or
  transport identifiers and remains current through selection and refresh.
- Added an independent 900×620 reverse-focus path. With device three selected,
  Previous traversal is Refresh → enabled bundle action → the exact selected
  card → Refresh. With no selection, it skips the disabled bundle action,
  enters and leaves the list without selecting a device, and returns to
  Refresh. All three card Flash buttons and the footer Flash action remain
  disabled. This is deterministic WPF traversal, not physical Shift+Tab.
- The warning-free suite now passes 58 groups. A new 464-file self-contained
  package passed independent extraction, manifest/hash checks, launch, and
  three Windows PowerShell 5.1 external UI Automation selection/Refresh/live-
  event cycles. The external client also required the exact heading sequence
  before selection, after selection, and after every refresh. The retained
  archive is 72,103,101 bytes with SHA-256
  `0D1E82B978CA33DBAF912448D81936EB98FBBD4F51751F784F91AE9EEC715137`;
  it remains Git-ignored and is not a public release.
- Narrator/Braille heading commands, spoken order/verbosity, physical keyboard
  input, installer lifecycle, and clean-machine operation remain separate
  gates.

### OT-019AE Functional UI Automation scroll reachability

- Invoked the actual third device item's `ScrollItem` provider in a shown
  900×620 production window instead of only asserting that the pattern exists.
  The card begins wholly outside the outer content viewport with its UI
  Automation peer offscreen; the provider moves the real vertical offset into
  range, reveals the card, and changes the peer to onscreen.
- Scrolling leaves Refresh keyboard-focused, device selection empty, the
  privacy-safe item name/help unchanged, the zero-ready summary intact, and
  bundle selection plus the footer Flash action disabled. The warning-free suite
  now passes 56 groups.
- This is deterministic in-process production-peer invocation. Narrator,
  Braille/other assistive-technology UX, packaged out-of-process scrolling,
  physical wheel/touch/mouse input, virtualization or larger candidate sets,
  and clean-machine operation remain separate gates.

### OT-019AD Shown-window wide/minimum/wide resize transition

- Added a deterministic transition on the real shown production window from an
  effective wide size to the 900×620 minimum and back. Geometry must match the
  realized host capacity, and both window width and content viewport must change
  materially then restore. On the local 1920×1080 display, the exact
  1120×760 → 900×620 → 1120×760 run moves three 330-pixel cards from one row to
  the expected two-plus-one wrap and then returns to one row.
- The same last-card model, selected index, and generated keyboard-focused
  `ListBoxItem` must survive both transitions. The stricter unassisted run found
  minimum-size reflow could leave it below the viewport and drop keyboard
  focus. Resize now defers until layout settles, verifies the captured selection
  is unchanged, brings that item into view, and restores its focus. Focus moves
  to Refresh or a different nonselected card before settlement are preserved;
  the queued update does not reclaim them, and an inactive, hidden, or
  minimized utility never restores focus.
- Selection status, the item's public UI Automation name, bounded bundle-action
  availability, disabled Flash state, and all three exposed item peers remain
  intact without test-side scrolling after either resize; the vertical offset
  remains finite and within the current scrollable range. The warning-free
  suite now passes 55 groups. This does not prove physical resize input, a real
  monitor/DPI transition, Narrator behavior, or clean-machine operation.
- Rebuilt the corrected production source as a 464-file self-contained package.
  The builder launched an independent extraction, then Windows PowerShell 5.1
  repeated manifest/hash/capability checks, launch, three external UI Automation
  selection/Refresh cycles, and native live-region event acceptance. The new
  local archive is 72,103,016 bytes with SHA-256
  `6D6A487B23B44E67E8CCBC37F1FD61B001C2514C31600400613FE2609E5AB5F7`;
  it remains Git-ignored and is not a public release.

### Cross-process live-region delivery and Refresh focus continuity

- Subscribed a compiled native UI Automation client to the exact packaged
  window's `LiveRegionChanged` subtree. A compiled handler is required because
  callbacks arrive on a worker thread without a PowerShell runspace; the exact
  handler is removed before the owned process is closed.
- Three source-free cycles delivered the same privacy-safe sequence. Selection
  raised current bundle then current selection status. Refresh raised selection
  cleared, bundle waiting, inspection busy, bundle reset, the settled zero-ready
  summary, then the selection prompt. Event names matched the settled properties;
  unexpected IDs, missing/wrong order, callback errors, private identifiers, and
  stale selection events fail the verifier.
- Windows PowerShell 5.1 exposed one verifier encoding defect: its source-file
  ellipsis literal did not match the packaged Unicode event. The expectation is
  now built from code point U+2026, and all three cycles pass on 5.1.
- Extended routed keyboard acceptance to invoke F5 from the focused last wrapped
  device rather than from Refresh. Because refresh destroys the focused item,
  the window now restores focus to Refresh after success or failure. Success
  permits the next Tab into the newly generated list; failure leaves the error,
  empty list, disabled bundle/Flash actions, and enabled focused Refresh.
- The exact accepted 464-file package is 72,102,589 bytes with SHA-256
  `D065E1259A81803DC2BD535FC066E844E99864176FACCB770EE20C4BD0A5F734`.
  The warning-free 55-group suite and three live USB refresh cycles pass. This
  still is not physical keyboard input or Narrator speech acceptance.

### OT-019AA Source-free external UI Automation and refresh acceptance

- Added stable privacy-safe Automation IDs for the packaged window, Refresh,
  dynamic summary/selection/bundle regions, device list, bounded bundle action,
  and disabled Flash action. The in-process production-peer acceptance locks
  those IDs to their existing names, help, control types, and patterns.
- Extended the independent package verifier with an opt-in native Windows UI
  Automation client. From a unique source-free extraction it found the real
  packaged window, three ListItem/SelectionItem/ScrollItem device peers, public
  summary and blocker help, and disabled card/footer Flash actions. Candidate,
  COM-port, and MAC-like identifiers remained absent.
- The two same-model Heltec cards have intentionally identical public names,
  but WPF exposes their privacy-safe set positions as 1/3 and 2/3; the SenseCAP
  is 3/3. The verifier now requires every position and set size so assistive
  technology can distinguish otherwise identical peers without a private ID.
- Three external cycles selected a current item through SelectionItem, enabled
  only bounded bundle inspection, invoked the read-only Refresh action, then
  required empty selection, three republished devices, zero ready to flash,
  bundle selection disabled, and every Flash action still disabled. No file
  picker or mutation action was invoked. Each refreshed public-name multiset
  matches the initial privacy-safe roster, and owned process/temp cleanup passed.
- Windows PowerShell 5.1 compatibility reruns found that its legacy UI
  Automation client reports the newer WPF live-setting property as unsupported.
  The external verifier requires the Polite settings when its client exposes
  them and otherwise relies on the mandatory dynamic-name checks plus the .NET
  8 in-process live-setting regression; cleanup ran after both failed probes.
- The exact accepted 464-file package is 72,102,589 bytes with SHA-256
  `D065E1259A81803DC2BD535FC066E844E99864176FACCB770EE20C4BD0A5F734`.
  This is cross-process Windows UI Automation evidence on the current host,
  not physical keyboard/mouse, Narrator speech, installer, or clean-machine
  acceptance.

### Hardened source-free Windows utility package refresh

- Rebuilt the self-contained `win-x64` engineering ZIP from the source after
  the resize, scale, contrast, live-refresh, keyboard, automation-peer, and
  in-window theme-transition fixes. The builder independently extracted its
  own output, matched all 464 manifest-bound payload files, and launched the
  exact source-free executable.
- A separate verifier then repeated clean extraction, complete length/SHA-256
  matching, capability-boundary checks, forbidden-payload checks, and hidden
  launch verification. The retained archive is 72,102,589 bytes with SHA-256
  `D065E1259A81803DC2BD535FC066E844E99864176FACCB770EE20C4BD0A5F734`.
- The package remains local and Git-ignored. It is inspection-only, has no
  production signer, firmware, writer, erase/reset/DFU/recovery authority,
  private key, or debug/source payload, and is not an installer, signed build,
  clean-machine result, public release, or distribution claim.

### In-window theme-transition state and focus acceptance

- Exercised the shown 900×620 production `MainWindow` through classic →
  deterministic high contrast → classic using the same dynamic-resource path
  as the application theme owner. The last wrapped device remained selected
  and keyboard-focused at the same vertical scroll offset; its UI Automation
  name, enabled bounded bundle action, disabled Flash action, and zero-ready
  summary also remained intact.
- Assigned the explicit accessible focus visual to each selectable device
  container. Pixel review of the first transition render found that yellow was
  serving both as the high-contrast focus color and the selected-card outline.
  Focus is now white while selection remains yellow, preserving two distinct
  semantic cues in the deterministic palette.
- The first opt-in live-refresh rerun then found that an eager focus-style
  resource prevented the supported pre-application fixture window from loading.
  The item style now resolves that application resource dynamically, retaining
  the production visual while keeping both construction paths valid.
- Fixed classic and high-contrast transition renders were reviewed at the
  minimum layout, and the warning-free Windows suite now passes 54 groups.
  This is in-window WPF resource/state evidence; no Windows theme setting was
  changed, so real accessibility notification timing, every system/custom
  theme, physical input, and Narrator remain separate gates.

### OT-019X Wrapped-layout device keyboard navigation

- Exercised routed production-window keyboard events against both the wide
  three-card row and the 900×620 two-plus-one wrapped layout. Native Right/Left
  and Down/Up navigation followed the actual card geometry while keeping focus,
  selected-device status, and bounded bundle availability synchronized.
- The first minimum-width run found native WPF End could remain on the first
  card because the horizontal wrap panel treated End as a row-edge operation.
  The device list now owns only Home/End: each selects, scrolls to, and focuses
  the true first or last current candidate. Native spatial arrows are unchanged.
- Home/End, wide Right/Left, wrapped Down/Up, and the previously accepted Tab
  cycle pass through the real shown `MainWindow`. Routed F5 then executes the
  same bounded refresh command, republishes all three cards, clears selection,
  disables bundle selection, and restores Refresh. This is routed WPF input
  evidence, not physical keyboard injection or Narrator acceptance.

### OT-019W Production-window automation-peer semantics

- Inspected the actual UI Automation peers exposed by the production WPF
  window. The first run found device list items announcing the CLR model type
  with no blocker help, while mutable status regions exposed only fixed labels
  instead of their current visible messages.
- Moved validated device summary/help bindings onto each real `ListBoxItem`.
  The three item peers now expose the expected list-item and selection-item
  contracts, omit internal candidate ordinals from their name/help, and UI
  Automation selection reaches only the existing bounded device-selection path.
- Summary, safety notice, selection, bundle, and error peers now expose their
  current visible messages with explicit supporting help. Refresh exposes the
  Button/Invoke contract; the list exposes single optional selection; disabled
  Flash remains disabled while exposing its name and blocker help.
- The warning-free Windows suite now passes 53 groups. This is real
  production-peer evidence, not proof of Narrator wording, timing, verbosity,
  Braille output, or another assistive technology on a physical desktop.

### OT-019V Production-window Tab focus acceptance

- Opened a second real production `MainWindow` in the STA acceptance runner and
  exercised WPF keyboard focus traversal after publishing and selecting one of
  the three validated fixture cards.
- The first run found that Tab entered noninteractive blocker `ItemsControl`
  content instead of leaving the device list. The blocker list is now removed
  from the Tab sequence and the connected-device list is one Tab group.
- The accepted order is Refresh, the current connected-device list selection,
  the enabled bounded bundle action, then back to Refresh. Both disabled Flash
  actions are skipped. The warning-free Windows suite now passes 52 groups.
- This is production-window focus-manager evidence. Physical Tab/arrow input,
  focus appearance under every Windows theme, Narrator announcements, and
  assistive-technology review remain separate gates.

### Focused Windows utility visual and live-refresh follow-up

- Rechecked the production `MainWindow` at 900×620 and 1600×900, its scrolled
  minimum view, and 125%, 150%, and 200% deterministic DPI profiles. Wrapping,
  fixed footers, selection state, and scroll access remained intact.
- The classic disabled-button palette measured only 3.79:1 against its actual
  button face. Darkening the semantic disabled-text brush from `#5A5A5A` to
  `#404040` raises that production pairing above 5.5:1; the acceptance runner
  now enforces at least 4.5:1 on the real disabled Flash control.
- Added an opt-in production-window live-refresh run. Three consecutive reads
  through the packaged Windows USB/runtime adapter each republished the three
  connected bench candidates, kept zero ready to flash, cleared selection,
  disabled bundle selection, and restored Refresh without exposing private
  device data or adding mutation authority.
- The direct Windows interaction bridge could not enumerate windows on this
  host because of an OS permission error. Source focus semantics and automation
  properties plus production-window Tab focus-manager traversal now pass, but
  physical Tab/arrow input, Narrator, live theme switching, and physical
  monitor-to-monitor DPI acceptance remain open.

### OT-019U System-aware contrast palette and deterministic theme acceptance

- Replaced hard-coded production control colors with named dynamic brush
  resources while preserving the approved classic Windows 95 palette as normal
  mode. Header, information, warning, critical, selection, success, focus,
  disabled, and button surfaces now have explicit semantic pairings.
- Added a bounded theme owner that maps high-contrast mode to the current WPF
  `SystemColors` window/text, control/text, highlight/highlight-text, and
  disabled-text pairs. Application startup reads `SystemParameters.HighContrast`;
  accessibility, color, visual-style, window, and general preference changes
  cause the current system palette to be read again on the UI dispatcher.
- Added one deterministic black/white/yellow contrast profile through the same
  production resource-application path. The test requires at least 7:1 text
  and disabled-label contrast, proves resources reach the real Refresh and
  disabled Flash controls, retains three cards plus the current selection and
  scroll viewport, and rejects a blank/collapsed render.
- Pixel review accepted the 900×620 contrast render: selected state remains
  visible through a yellow border, every key status/safety line is readable,
  the bundle and safe-mode boundaries remain intact, and both footer buttons
  retain legible labels. The classic render is restored afterward.
- The warning-free Windows suite now passes 51 groups. Live activation of each
  built-in/custom Windows contrast theme, keyboard/Narrator, and clean-machine
  acceptance remain open rather than inferred from deterministic rendering.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,101,915
  bytes with SHA-256
  `CC47BB6BB3BDD952B6717861F71AA1A067ED08D486314FC98888B86614C2395E`;
  it remains local, ignored, inspection-only, and not a public release.

### OT-019T Explicit per-monitor DPI configuration and scaled-render acceptance

- Added a production application manifest that declares Windows
  `PerMonitorV2` awareness plus the older `true/pm` fallback. The project now
  embeds that exact manifest instead of relying on an implicit runtime default.
- Extended the real-`MainWindow` STA acceptance path with minimum-window
  renders at 125%, 150%, and 200% pixel density. Each profile preserves the
  900×620 logical layout, produces the exact scaled bitmap dimensions and DPI,
  retains nonblank production pixels, and keeps Refresh, firmware selection,
  and the scroll viewport measurably available.
- Pixel review accepted all three scaled renders. Header and inspection state,
  selected-device copy, two reachable device cards, bundle blocker, safe-mode
  boundary, and disabled Flash label remain readable. This is deterministic
  high-DPI evidence only; real monitor-to-monitor movement, Windows theme/high-
  contrast switching, keyboard/Narrator, and clean-machine acceptance remain
  open.
- The warning-free Windows suite now passes 50 scenario groups. Its live
  read-only precheck remains two Heltec companions plus one SenseCAP repeater,
  three runtime-identified and zero ready to flash; no maintenance or radio
  mutation occurred.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,098,493
  bytes with SHA-256
  `DBB746434C8EABF1DE772913091A353502DCE9D8609427A6B51DD117BE4D0EC4`;
  it remains local, ignored, inspection-only, and not a public release.

### OT-019S Production-window repeated refresh/selection state acceptance

- Added an internal dependency seam that preserves the public WPF constructor
  while allowing the production window to consume a controlled, validated,
  read-only inspection source during host acceptance. No test-only transport,
  writer, reset, or device authority enters the application.
- The real `MainWindow` now completes three refresh/selection cycles in one STA
  session. Each refresh republishes three cards, clears the prior selection,
  disables bundle selection until one current card is selected, restores the
  Refresh control, and preserves the zero-ready-to-flash summary. Each new
  selection re-enables only bounded local bundle inspection and binds its
  visible status to that current card.
- The cycle exposed one stale footer message: after inspection succeeded but
  before a card was selected, it still said device inspection was pending. The
  production window now shows `No firmware bundle selected`, then switches to
  current-device wording only after selection.
- The warning-free Windows suite now passes 49 scenario groups, and the live
  read-only precheck still reports two Heltec companions plus one SenseCAP
  repeater, three runtime-identified and zero ready to flash. Real clicking,
  keyboard traversal, and live repeated-refresh acceptance remain explicitly
  open rather than inferred from this deterministic result.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,098,580
  bytes with SHA-256
  `A47CAE1B13F99598927FE26D6F5D5EA61BE2950674ABD599FBC9468E6ED3CC60`;
  it remains local, ignored, inspection-only, and not a public release.

### OT-019R Deterministic Windows loader rendered-layout acceptance

- Added an opt-in STA WPF renderer to the existing warning-free loader test
  executable. It composes the real production `MainWindow` with a validated,
  privacy-safe three-device document and captures desktop, minimum-window, and
  scrolled minimum-window pixels without opening a device transport.
- Pixel review at 1600×900 and 900×620 exposed and fixed two production-XAML
  defects: a transparent content root could hide the summary against a black
  backing surface, and device cards stayed in one clipped horizontal row at
  minimum width. The root now owns the classic gray surface and cards wrap to
  the constrained visible width.
- The accepted renders show all three cards at desktop size, two-plus-one
  wrapping at minimum size, vertical access to the third card, a clear selected
  state, fixed bundle/safe-mode footers, and readable disabled Flash labels.
  This is rendered layout/resize evidence only; Narrator, keyboard traversal,
  high-DPI/system-theme, repeated live refresh, and clean-machine acceptance
  remain open.
- The full 111-executable host matrix, Python/publication-safety checks,
  cross-tool signature vector, and 48 Windows loader groups pass. The read-only
  runtime check still reports three inspected, three runtime-identified, and
  zero ready to flash; no radio was reset, written, or placed in maintenance
  mode.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,098,432
  bytes with SHA-256
  `96720DD25C63151F303522A07D93D65315CC2CC0ED380BEF62D159A47B92CDC6`;
  it remains local, ignored, inspection-only, and not a public release.

### OT-019Q Exact selected-device bundle-match boundary

- Added one pure matcher between the explicitly selected current device and the
  inspected firmware manifest. It compares only exact hardware-profile ID,
  processor, product role, received board revision, bootloader schema, and
  image-size capacity from a separate authoritative device profile.
- Runtime model names, USB family, installed MeshCore role, vendor-family
  baseline, and the visible profile-candidate label cannot manufacture that
  authority. The two Heltec cards and SenseCAP card therefore remain
  `Exact-device match unavailable`.
- Exact field mismatches fail independently. A complete match proves only that
  the selected received-unit profile fits the signed manifest; it does not
  imply signer approval, release-generation admission, destructive consent,
  writer availability, or Flash permission.
- The warning-free Windows suite now passes 48 scenario groups against the live
  three-device inspection result. No device was reset, erased, written,
  rebooted, or placed into maintenance mode; V1 progress is unchanged.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,098,162
  bytes with SHA-256
  `8AB5CA9FF9FE0348AB23E5ACDE84BF2CD84F9F82B9EB5D48338F92BE6F7A3510`;
  it remains local, ignored, inspection-only, and not a public release.

### OT-019P Explicit current-device selection boundary

- Replaced the passive connected-card list with a keyboard-accessible,
  single-selection list. The selected Windows 95-style card receives a visible
  navy border and a live status message that explicitly says selection is not
  Flash permission.
- Added a pure selection authority that accepts only reduced generic candidate
  ordinals from the current validated snapshot. It stores no COM port, hardware
  identifier, serial number, device identity, or pairing data; unknown or stale
  ordinals fail closed.
- Every refresh and window close clears selection. Changing the selected card
  invalidates an in-flight or displayed bundle result, and local bundle
  selection remains disabled until both the current device snapshot and one
  explicit selection exist.
- All Flash controls remain disabled, and no admission consumer, writer, reset,
  erase, reboot, or recovery adapter was added. The
  warning-free Windows suite now passes 47 scenario groups; V1 progress is
  unchanged.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,094,172
  bytes with SHA-256
  `A38946C82CCC8F55A3BEAAE3083DF3EC923E700F0F7798EE45B5F4C90FEC8BDE`;
  it remains local, ignored, inspection-only, and not a public release.

### OT-019N Device-snapshot-bound bundle inspection

- Added a separate revision authority that binds every local firmware-bundle
  inspection to one current connected-device snapshot. Device refresh begins
  by discarding the prior bundle display and invalidating any in-flight result;
  only the current inspection can publish and complete once.
- Bundle selection now starts disabled, becomes available only after a valid
  device inspection, and remains blocked after a failed/timed-out refresh.
  Window close invalidates both snapshot and bundle authority.
- This closes a stale-state UI boundary only. Exact-device matching, firmware
  admission, signer approval, and every writer/reset/recovery path remain
  absent. The warning-free Windows suite now passes 46 scenario groups.
- A fresh 464-file self-contained `win-x64` engineering package independently
  passed manifest/hash and source-free launch verification. It is 72,092,522
  bytes with SHA-256
  `364B32BA1431DC79BDEEF43579817F009C537769A0619C908001F5B9BCD522B9`;
  it remains local, ignored, inspection-only, and not a public release.
- The preceding public Windows run passed the complete C++/Python/privacy
  matrix, then exposed one checkout-only defect: Windows converted the strict
  public signature-vector fixture to CRLF. A narrow repository attribute now
  forces that exact fixture to LF on every checkout; the canonical-vector test
  remains strict rather than accepting changed bytes.

### OT-019O Heltec maintenance-failure recovery observation

- Performed one supervised `--no-stub` read-only ESP32 `chip-id` attempt on
  assembled bench client `OT-DEV-002`. Host serial configuration failed before
  the ROM handshake; no stub, flash read, erase, write, eFuse, or firmware
  action occurred, and the attempt was not repeated.
- The selected Heltec temporarily stopped answering its normal MeshCore runtime
  query. After USB reconnection/re-enumeration, all three bench candidates were
  again runtime-identified and zero were ready to flash.
- The recovered unit retained its MeshCore firmware, companion role, repeat
  setting, and complete radio configuration; it reported 0 errors, an empty
  queue, and 0 receive errors. This is manual recovery evidence for one unit on
  this host, not a working automatic ROM-entry or supported-board claim.
- See [OT-019O](../tests/hardware/OT-019O-2026-08-13.md). Exact low-level
  hardware identity remains unresolved, and V1 progress is unchanged.

### OT-019M Fail-closed maintenance-attempt safety gate

- Added an explicit one-attempt-per-session maintenance policy for the future
  low-level board profiler. A recognized device cannot enter that future path
  until the operator confirms disruption, and a consumed attempt can never be
  retried in the same session. A failed attempt requires normal runtime
  recovery to be verified before any later session is considered.
- Updated both inspection producers and the Windows 95-style device cards with
  a visible recovery warning. Heltec guidance now says to stop after an
  automatic-reset failure and reconnect USB when needed; SenseCAP guidance
  similarly requires both normal enumeration and runtime inspection after a
  failed maintenance entry. Unknown hardware receives zero attempt authority.
- This is a pure policy and presentation boundary. The utility still has no
  reset, line-toggle, esptool, DFU, erase, write, reboot, or recovery adapter,
  and every Flash action remains disabled.
- Four Python loader-view groups and all 45 warning-free Windows loader groups
  pass. The canonical V1 percentage is unchanged because no authoritative
  received-board profile, physical update, rollback, or recovery gate closed.

### OT-019L Candidate-only hardware profile guidance

- Added a strict hardware-profile evidence object to both the development and
  source-free Windows inspection paths. A recognized card now separates what
  the connected runtime proved, the published vendor-family baseline, and the
  deliberate maintenance step still required.
- The two live Heltec cards resolve only to the `Heltec WiFi LoRa 32 V4 family`
  candidate; the SenseCAP resolves only to the `SenseCAP Solar Node family`
  candidate. Every result is visibly labeled `Runtime candidate only` and
  `authoritative_for_flash=false`. Unknown USB devices receive no automatic
  restart offer.
- Official Heltec documentation supplies the V4 ESP32-S3R2/16 MB/SX1262/OLED
  family baseline. Official Seeed documentation supplies the Solar Node XIAO
  nRF52840 Plus/Wio-SX1262 baseline and notes that P1-Pro adds L76K GNSS. These
  are reference specifications, not measurements of the enclosed received
  units.
- Repeated the live privacy-safe run with both Heltec companions and the
  SenseCAP repeater connected: `3 found · 3 inspected · 0 ready to flash`.
  No reset, line toggle, bootloader entry, erase, write, identity capture, or
  coordinate capture occurred. A future low-level probe remains an explicit
  operator-approved maintenance action.
- The warning-free Windows suite now passes 45 scenario groups and the four
  Python loader-view groups pass. The Windows 95-style cards compile with the
  new profile panel and accessible summary.
- Fixed the package builder/verifier to run under both Windows PowerShell 5.1
  and PowerShell 7 by using portable BOM-free UTF-8, relative-path, and process-
  stop APIs. A fresh source-free package independently passed manifest/hash and
  launch verification: 464 payload files, 72,089,805 bytes, SHA-256
  `49351D2B963BB5E765D8EC20B4D20A5252664193E2C5CF70DBEF029F8419E15D`.
- A direct rendered acceptance attempt was not counted: the Windows app-control
  helper failed before app selection with `EPERM` on the Codex installation
  path. Its exact temporary extraction was removed. Final layout, resize, DPI,
  and assistive-technology acceptance remain open, and V1 progress is
  unchanged.

### OT-019K Fixed cross-tool firmware-signature vector

- Added one public-only verification fixture containing an exact 435-byte
  canonical manifest, RSA-3072 public SubjectPublicKeyInfo, and 384-byte
  signature. Its private key was generated only in memory and was never written
  to the repository, package, logs, or retained evidence.
- The real Windows loader verifies that exact vector through its pinned public-
  key catalog. The same manifest/signature passes OpenSSL 3.5.6 and Espressif
  `espsecure` 5.3.1 Secure Boot v2 verification with a 32-byte PSS salt;
  `cryptography` 50.0.0 supplies the pinned Espressif runtime dependency.
- Both OpenSSL and Espressif reject a changed manifest. The cross-tool verifier
  reconstructs only temporary public files and a Secure Boot v2 signature block
  under one automatically removed system-temporary directory.
- Added the fixed vector to the warning-free C# loader run, raising that suite
  to 44 groups. Added pinned cross-tool requirements and the cross-tool command
  to the complete Windows host-validation workflow. Public CI confirmation
  still requires a later commit/push and successful Actions run.
- This closes the initial .NET/OpenSSL/Espressif interoperability and explicit
  salt-length evidence gate. Independent security review, production signing-
  key custody, approved public-key pinning, revocation/generation state,
  authoritative board matching, admission composition, and every write/
  recovery/target gate remain open. The canonical V1 progress record is
  unchanged.

### OT-019J RSA-PSS firmware-bundle verification boundary

- Selected exact RSA-PSS-3072/SHA-256 signatures over the canonical firmware-
  bundle manifest. The signed manifest already binds image length/SHA-256,
  hardware profile, processor, target role, revision range, bootloader schema,
  and release generation; the detached signature is exactly 384 bytes.
- Added an immutable public-key catalog capped at three RSA-3072 keys with
  exponent 65537. Its 16-character signer ID is derived from the public-key
  SubjectPublicKeyInfo for lookup only; verification always uses the complete
  pinned public key.
- Kept firmware release, radio identity/group transport, and target Secure Boot
  key roles explicitly separate. No private signing key is present anywhere in
  the repository, utility, package, log, or test artifact.
- The packaged signer catalog is deliberately empty pending approved offline
  key custody, rotation/revocation, and release procedure. Therefore the app can
  inspect a candidate but cannot trust, admit, or write it.
- Ephemeral-key tests prove matching verification plus fail-closed empty/
  unrelated catalogs, changed signature, changed signed manifest, and wrong
  RSA key size. The warning-free Windows suite initially passed 43 scenario
  groups and now passes 44 with the fixed vector. Production key material, admission composition,
  exact-board authority, and all write/recovery evidence remain open. This does
  not change the evidence-weighted V1 percentage.
- Built and independently reverified a new 464-file self-contained Windows ZIP
  from a fresh extraction. It is 72,087,792 bytes with SHA-256
  `9B6847E6E2DA1569B499551F3F6E542233BF96CB2338097DDD2656F20B54D754`.
  Its capability manifest declares the verifier, no configured production
  signer, no protected revocation state, no signature admission, and no write
  or recovery authority. The launch smoke test passed; this remains a local
  engineering package rather than an installer or public release.
- Strengthened the publication-safety command to scan both tracked content and
  nonignored untracked content. A newly written document or source file is now
  checked before its first commit instead of becoming visible to this guard
  only after Git starts tracking it.

### OT-019I Bounded Windows firmware-bundle candidate inspection

- Enabled the Windows 95-style shell's `Select firmware bundle` action for
  local `.fwbundle` files. Selection is inspection-only: the chosen path and
  filename are not displayed or retained, no archive content is extracted, and
  every Flash action remains disabled.
- Added a bounded three-entry ZIP adapter requiring exactly `manifest.json`,
  `image.bin`, and `manifest.sig`. It caps the archive at 20 MiB, the canonical
  manifest at 4 KiB, the image at 16 MiB, and the RSA-3072 signature at exactly
  384 bytes; duplicates, extra entries, alternate names, and all-zero
  signature bytes fail closed.
- The manifest uses exact compact UTF-8 bytes, fixed property order/types,
  strict processor/role values, nonzero profile/release/image fields, lowercase
  digest/signer hex, and its own exact canonical byte count. The complete image
  is streamed through SHA-256 and must match both its declared length and
  manifest digest.
- A positive packaged result says only that candidate structure and image
  SHA-256 were verified because no production signer is configured. The
  subsequent RSA-PSS increment adds verifier/test evidence without production
  trust, admission, exact-device matching, or device mutation authority.
- Seven initial candidate-format groups raised the Windows suite to 38 C#
  scenario groups; the subsequent signature increment raises it to 43. The
  warning-free live run still identifies both Heltec V4
  OLED companions and the SenseCAP Solar repeater, with zero ready to flash.
  This does not change the evidence-weighted V1 percentage.

### Source-free Windows MeshCore runtime identification

- Replaced the packaged utility's generic-only serial-map view with direct
  Windows SetupAPI Ports-class discovery. This path does not use the laptop's
  access-denied CIM/PnP inventory query, Python, MeshCLI, a shell, or a network
  service. Exact allowlisted USB VID/PID pairs and COM names remain private to
  the probe and are never serialized or shown.
- Added bounded native 115200-baud inspection for two fixed runtime shapes. The
  companion path sends only MeshCore app-start and device-info requests and
  skips the private BLE-PIN bytes without decoding them. The repeater path sends
  only `board`, `ver`, and `get role`. There is no arbitrary serial command,
  line-toggle, reset, erase, bootloader, or firmware-write API.
- The live built-in C# path independently reports three connected candidates,
  three runtime identities, and zero ready to flash: two `Heltec V4 OLED`
  MeshCore USB companions and one `SenseCAP Solar` MeshCore repeater. The public
  result contains no ports, serials, hardware-instance paths, raw replies,
  pairing data, device identities, keys, PINs, or coordinates.
- Runtime identity is explicitly non-authoritative for the enclosed received
  hardware. Exact processor/memory, hardware profile, product target role,
  board revision, bootloader schema, RF variant, antenna, and regulatory gates
  remain blocked. The current 45-group C# suite and warning-free build pass.

### Local self-contained Windows utility package

- Added a repeatable `win-x64` package builder that performs the required
  runtime-specific restore before a self-contained .NET 8 WPF publish. Its
  repository-scoped NuGet configuration clears external sources, and all build,
  staging, extraction, and launch work occurs under one exact temporary tree.
- The retained ZIP contains 464 manifested payload files. The manifest records
  each exact length and SHA-256 hash, states that the display name is a working
  identity pending attorney review, and fixes the capability boundary to
  read-only connected-device inspection plus bounded local bundle-candidate
  structure/image-SHA-256 inspection. It explicitly denies signature trust,
  authoritative hardware-profile status, and firmware writes. Package admission
  rejects source, firmware images, writer/recovery tools, private keys, debug
  symbols, and filenames containing repository engineering names.
- A separately runnable verifier extracted the ZIP into a new source-free
  directory, matched all 464 files to the manifest, found no prohibited entry,
  launched `DeviceUtility.exe`, and cleaned up its exact process and temporary
  directory. The current verified archive is 72,085,475 bytes with SHA-256
  `B9E04B536CA39061B124616E67AC05317CEE4D887A8EB275BFF6DA2AE3E3507F`.
- This is a local engineering ZIP, not an installer, signed artifact,
  clean-machine result, supported product, or public release. It adds no
  signature trust, write, erase, reset, DFU, recovery, or device authority, and
  does not change the evidence-weighted V1 percentage.

### Replaceable Windows utility identity

- Removed the `OpenTrail` engineering name from the Windows application's
  visible title/header and from loader presentation/blocker copy. The current
  local working display is `Limited Underground Trail Device Utility`, with an
  explicit attorney-review-pending status.
- Added one replaceable identity object for parent, family, and utility-role
  copy. Existing `OpenTrail.Loader` namespaces, repository/script paths,
  protocol schemas, `OT-*` records, board identifiers, and compatibility fields
  did not change.
- The identity boundary rejects standalone `LU`, `LU Link`, `LU Studio`, every
  `LU`-plus-number form, retired `TLU` / `LUT` / `LUTrail` compact names, control
  characters, oversized values, and `®`. The inspection JSON retains the
  brand-neutral role title `Device Utility`.
- Thirty-eight C# scenario groups and four Python loader-view groups pass with a
  zero-warning/error build. This is local source/test evidence and a working
  presentation pending attorney review; it does not authorize public-product
  adoption, repository renaming, public distribution, hardware marking, or a V1
  progress increase.

### Initial built-in Windows USB inspection fallback

- Added the initial dependency-free inspection path for loader builds that
  cannot find
  the OpenTrail source tree. It reads the Windows serial map locally, admits
  only entries whose private transport label indicates USB, validates and
  deduplicates their COM values, then discards both the labels and port names.
- This initial revision emitted only generic candidate cards and could not claim a board,
  runtime, or firmware identity, and leaves signed-bundle selection, Flash,
  clean install, and recovery disabled. It does not call Python, CIM, a shell,
  a device writer, or a network service.
- At that stage, the laptop exposed seven serial-map entries, three of which met the
  private USB-only filter. Twenty C# scenario groups now include live registry
  exercise, port-name omission, deduplication, bounded candidate count, and
  source-tree-absent backend selection; the application builds with zero
  warnings and errors.
- That revision removed Python/source-tree dependence only for generic transport
  discovery. Exact board probing, public publication, installer and
  clean-machine lifecycle, and physical write/recovery evidence remain open,
  so the evidence-weighted V1 percentage is unchanged.

### Windows loader validation isolation

- Reproduced two independent Windows access-denied failures against an old WPF
  markup cache and a prior loader executable even after the .NET build servers
  were stopped; source compilation succeeded when those artifacts were not
  reused.
- Added conditional, project-specific intermediate and output roots for the
  loader validation workflow. Each run now uses one unique directory beneath
  the resolved system temporary directory and deletes only that exact tree in
  its `finally` path.
- The isolated workflow restores both projects, builds the WPF application and
  independent test executable warning-free, and passes all 11 existing loader
  document, refresh, and process-boundary scenario groups.
- This is build-reliability evidence only. It adds no firmware picker, writer,
  device mutation authority, packaging claim, or visible UI acceptance, so the
  evidence-weighted V1 percentage is unchanged.

### Windows loader keyboard and accessibility boundary

- Added F5 as a second route to the exact existing read-only Refresh command,
  with a visible orange focus treatment for keyboard users.
- Marked the changing summary and error copy as automation live regions and
  raise the corresponding event after inspection progress, success, or
  failure changes.
- Device cards now bind their connection and inspection status instead of
  displaying hard-coded values. Their accessible summaries use only validated
  public fields, omit the internal candidate reference, and explain why Flash
  remains unavailable.
- Blocker text now rejects empty values, more than 240 characters, and control
  characters before reaching the view. Fifteen C# document, accessibility,
  refresh, and process-boundary scenario groups pass warning-free.
- No screen-reader/high-DPI/resize session has been accepted yet, and the
  controls still have no firmware selection or mutation authority.

### Windows 95-style loader presentation

- Replaced the dark rounded presentation with the owner-requested classic
  Windows utility direction: gray work surfaces, navy headings, square panels,
  compact Microsoft Sans Serif typography, pixel-aligned edges, and beveled
  buttons. No Windows logo or copied system artwork is included.
- Fixed a user-observed disabled-button defect where the platform template
  produced nearly white labels on white backgrounds. The application now owns
  the complete button template and explicitly renders disabled labels in dark
  gray on the classic gray face while retaining a visible dotted focus cue.
- The revised application builds warning-free and a fresh connected-device
  preview was launched. Final layout, resize, DPI, keyboard, screen-reader, and
  disabled-state visual acceptance remain open until the new window is
  reviewed; no device or firmware authority changed.

## 2026-08-12

### OT-019H First real Windows loader desktop shell

- Added a .NET 8 WPF development application that invokes the existing
  privacy-safe inspection pipeline, revalidates the reduced document in C#,
  and renders the connected candidates as familiar device cards.
- The application and an independent dependency-free console test project
  build warning-free. Eleven C# scenario groups reject malformed counts, a
  nonzero ready-to-flash count, enabled global Flash authority, and private
  local-port disclosure; they also ensure only the newest active refresh may
  publish, window close invalidates pending output, and helper output remains
  bounded.
- Cancellation, timeout, invalid output, or an excessive helper response
  triggers best-effort termination of the exact process tree owned by that
  inspection. Raw stderr remains discarded.
- Refresh is the only active application action. Firmware selection and every
  device mutation control remain absent or disabled; no writer, reset, erase,
  DFU, recovery, or firmware-file path exists.
- This is source/build evidence only. Visible launch, layout, resize,
  accessibility, repeated live refresh, packaged operation, and clean-machine
  acceptance remain.

### OT-019G Live Windows loader inspection view model

- Added the future Windows loader's first presentation model on top of the
  privacy-safe USB/runtime adapters. It emits fixed screen copy, candidate
  cards, blocker explanations, action state, and aggregate counts without
  exposing transport or device identity.
- The live three-device result reads `3 found · 3 inspected · 0 ready to flash`
  and presents one SenseCAP Solar MeshCore repeater plus two Heltec V4 OLED
  MeshCore companions, all on the observed firmware build.
- Refresh and Inspect are enabled. Select Firmware, Flash, Clean Install, and
  Recovery are disabled with fixed reasons. The five unresolved board-evidence
  gates are shown in plain language on each card.
- Four scenario groups cover the live shape, private-field omission, generic
  failure presentation, and fail-closed schema/permission handling. A rendered
  application shell now exists under OT-019H, and OT-019I subsequently adds a
  separate bounded local bundle-candidate inspector. Signature trust, final
  admission, a writer, and visual/physical evidence remain.

### OT-019F Final firmware-write admission composition

- Composed independent bundle admission and board/install preflight results
  into one final pure `ready_to_write` decision. Neither half can authorize the
  future writer by itself.
- The bundle policy and install requirements must agree exactly on hardware
  profile, processor, target role, supported revision range, minimum bootloader
  schema, and maximum image size. The signed image length must equal the
  board-preflight candidate length.
- Bundle failure, disconnected/incompatible board, or any cross-gate mismatch
  blocks readiness. Clean/recovery erase confirmation and physical recovery
  authorization remain intact.
- Eight scenario groups pass. The result performs no I/O; exclusive one-use
  ownership/invalidation, concrete parsers/probes, writer/readback, target boot,
  rollback/recovery, Windows UI, and physical evidence remain.

### OT-019E Fail-closed signed firmware-bundle admission

- Added a pure pre-device admission policy for the future loader. It keeps
  container/manifest parsing, manifest digest, signature verification, signer
  trust, image read/digest, hardware binding, and rollback evidence distinct.
- Exact hardware profile, processor, target role, board-revision range,
  minimum bootloader schema, nonzero release generation, image length/capacity,
  SHA-256 digest, and opaque signer ID must agree with owner-approved policy.
- A digest or signer ID merely being present never counts as verification.
  Unknown roles/processors, untrusted/wrong signers, truncated or oversized
  images, and generations below the trusted floor fail closed.
- Twelve scenario groups pass. Admission only permits evaluation by the
  separate board/install preflight; it cannot authorize erase/write. Canonical
  container parsing, reviewed SHA-256/signature adapters, key custody/rotation,
  signed release bundles, protected trust storage, and physical update evidence
  remain.

### Privacy-safe Windows USB candidate discovery

- Added the future loader's first Windows-facing adapter. It enumerates USB
  serial runtimes without opening them, reduces records to coarse transport
  families, and treats USB VID/PID as non-authoritative for flashing.
- The default live run found exactly three current bench candidates: two
  Espressif application USB runtimes and one Seeed TinyUSB serial runtime.
  It omitted COM names, serial numbers, hardware-instance paths, device
  locations, runtime identity, and raw enumerator data.
- All three candidates remained inspectable but explicitly blocked from Flash
  because low-level processor/memory, exact profile/revision, target role, and
  bootloader evidence remain unresolved. Discovery performs no serial I/O,
  erase, write, reset, DFU, firmware, settings, or recovery action.
- Added a second read-only layer that strictly reduces MeshCore `ver`, `board`,
  and runtime-role responses. The live run identified two Heltec V4 OLED
  MeshCore companions and one Seeed SenseCAP Solar MeshCore repeater on the
  same firmware build. Raw replies, pairing fields, identity, local ports, and
  unexpected values are never emitted.
- Runtime role remains separate from the unresolved OpenTrail target role and
  is explicitly non-authoritative for Flash. Four discovery groups, four
  runtime-reduction groups, and the publication-safety scan pass. Low-level
  probes, approved physical profiles, signed bundle verification, UI/packaging,
  and physical flash/recovery evidence remain.

### Privacy-safe three-device GNSS evidence

- Confirmed through official MeshCore source that Heltec V4 USB Companion
  includes the GNSS pins/sensor manager and exposes its custom `gps` variable
  only after detecting serial GNSS data. Both connected Heltecs exposed that
  variable, changed from disabled to enabled under authorized bench testing,
  verified enabled on readback, and returned a GPS telemetry field.
- Used the repeater CLI's coordinate-free `gps` status command on the packaged
  SenseCAP. It began powered off, accepted explicit enablement, progressed from
  active/no-fix/0 satellites to a live fix, with later checks at 4, 7, and 8
  satellites.
- Added a reusable read-only snapshot tool that reduces coordinate-bearing
  companion telemetry in memory to one boolean and emits only role-labeled
  detection/active/fix/satellite evidence. Default output omits local ports,
  raw responses, coordinates, identities, keys, and PINs.
- Four parser/redaction scenario groups pass, followed by a successful live
  three-device snapshot. GPS remained enabled; no firmware, radio, repeater,
  channel, identity, or location-advertising setting was otherwise changed.
- The result closes basic GNSS detection/activation for the two assembled bench
  clients and live-fix capability for this packaged repeater. Heltec current
  fix/satellites, exact modules/wiring, accuracy, cold-start/loss/power behavior,
  complete-client binding, and field evidence remain open.

### OT-019D Fail-closed firmware-install board preflight

- Added one pure loader-facing policy that keeps read-only inspection separate
  from permission to flash. A connected device may be described even while
  incomplete or conflicting evidence blocks every install mode.
- Exact processor, flash, required PSRAM, hardware profile, revision,
  target role, bootloader schema, and image-size evidence must agree. Runtime
  board names alone never unlock Flash. A bench-client profile cannot accept a
  complete-client image, and a packaged repeater cannot accept a client image.
- Clean install requires explicit destructive-erase confirmation; recovery
  requires that plus separate physical recovery authorization. The policy
  performs no USB, signature, erase, write, reboot, or recovery operation.
- Thirteen focused scenario groups pass. Windows probe adapters, signed bundle
  verification, approved physical profiles, UI/packaging, and on-device
  interruption/recovery evidence remain.

### Connected GPS/GNSS inventory clarification

- The owner's report that GPS/GNSS was connected to both Heltec clients and the
  SenseCAP repeater established the physical test setup. The redacted electronic
  detection/activation and SenseCAP live-fix evidence recorded above later
  strengthened that report without resolving exact module/wiring identity or
  OpenTrail target compatibility.
- GNSS is deliberately excluded from flash identity. A board profile and
  post-flash check must handle initialization and no-fix behavior separately.
- Owner-provided purchase records identify the two clients as the Meshnology
  V4 GPS two-unit bundle (ASIN `B0FS1WQWKF`) and the repeater as SenseCAP Solar
  Node P1-Pro (ASIN `B0FMDHBWX8`). Seeed currently maps its MeshCore P1-Pro to
  SKU `100023690`. Received-unit labels/minor revisions remain open; GNSS
  performance evidence remains only partial under the bounded result above.
- The assembled Heltecs are bench clients, not parts for the first complete
  touchscreen build. The integrated solar P1-Pro is the packaged-repeater
  candidate and may be validated physically in that role. The complete client
  remains a separate board/display/control/power/enclosure hardware freeze.

### OT-029B Quick-status parent page and restored selection handoff

- Added one narrow semantic status page with exactly Quick status and Back. It
  enters the two-page chooser at the exact next revision and restores itself at
  the menu's returned newer revision.
- A typed choice is retained privately until parent restoration succeeds.
  Display-not-ready exposes no early selection and retries without polling a
  second input; deferred menu opening leaves the existing parent retryable.
- The result means only a local selection after truthful UI restoration. The
  owner has no queue/radio/identity/storage/GPS/archive/server/alert reference
  and cannot claim selected means sent, received, or delivered.
- Ten groups plus 100/100 focused repeats and the complete 109-executable host
  matrix pass. Broader shell, authenticated outbound/outcome UX, target
  renderer/input, and physical-device evidence remain later gates.

### OT-029A Revision-safe generic quick-status menu

- Added two canonical four-action pages so all four generic statuses retain a
  visible Back action within the portable interface limit. Page one is I'm OK,
  Need assistance, Next, Back; page two is Anyone online?, Available to help,
  Previous, Back.
- Exact-revision transitions own their next frame. Display-not-ready during a
  page change retries the pending revision without reading a second input;
  stale/invalid input cannot produce a selection.
- A valid choice returns only one typed local request plus the minimum newer
  parent revision. No queue/radio/delivery dependency exists, and no local
  selection is presented as sent or delivered.
- Ten menu groups and the now-thirteen-group local-interface suite pass 100/100
  focused repeats and the complete 109-executable matrix. Parent-shell,
  authenticated outbound, renderer/target, and physical UX remain later gates.

### OT-029 Generic quick-status payload

- Added one exact 12-byte `OTQ0/v0` payload for the four generic meanings
  selected for the first small-group experience: I'm OK, Need assistance,
  Anyone online?, and Available to help.
- The payload contains only its fixed semantic value plus canonical framing and
  CRC-32. Participant/device/group/location/time/message/ACK/text/key/routing
  data are structurally absent; CRC does not claim authentication.
- Ten groups plus 100/100 focused repeats cover the independent canonical
  vector, all four round trips, strict failure classes, output preservation,
  and corruption at every byte. The complete 109-executable matrix passes.
- Authenticated packet-v1 binding, priority/replay/expiry/ACK policy, outbound
  admission, menu/confirmation UI, renderer, target/radio, and physical
  delivery remain explicit later gates.

### OT-028M Optional archive parent page and restoration

- Added one non-copyable semantic `status` page with exactly Archive controls
  and Back. Explicit activation presents the parent without reading archive
  storage, touching runtime, or allocating a lease.
- Exact local Open enters the navigation/bootstrap chain. Nested Cancel
  restores this page at the returned newer revision; Back exits to the still-
  future broader application shell. Re-entry reuses the one boot lease.
- Initial display deferral retries safely. Deferred restoration retains its
  pending revision and does not re-enter navigation/storage. Invalid summary,
  input/display failure, or lease/navigation failure stays inside this
  optional page and cannot directly affect base messaging.
- Nine groups plus 100/100 focused repeats and the complete 109-executable host
  matrix pass. This is deliberately not a full client home/menu, renderer,
  physical input, target task/backend, or device claim.

### OT-028L Exact-revision archive parent/workflow handoff

- Added one non-copyable local router that accepts only an already resolved
  `open_archive_controls` action matching the exact active parent revision.
  First entry derives the next workflow revision and initializes the durable
  lease bootstrap before controls can be presented.
- Cancel now returns an explicit minimum newer parent revision without
  inventing a home/status frame. A later exact active parent action re-enters
  the same boot workflow and lease without another storage allocation.
- Invalid/stale/already-active/exhausted entry rejects before storage;
  allocation failure latches before runtime/display access. Open remains only
  navigation and cannot Start capture.
- Eight groups plus 100/100 focused repeats and the complete 109-executable
  host matrix pass. The complete application shell, exact target bindings,
  renderer/physical input, concurrency, recovery UX, and on-device evidence
  remain.

### OT-028K Durable archive lease-to-workflow bootstrap

- Added a fixed-memory, explicit-initialization owner that commits and reads
  back one restart-safe archive session range before constructing the local
  archive workflow. Dormant service/entry cannot read storage, poll input,
  present UI, or touch the archive runtime.
- Successful same-boot reinitialization is idempotent. Any invalid,
  corrupt/uncommitted, conflicting, exhausted, failed, or uncertain lease
  result latches the optional path without a same-object retry or reset; a
  committed-but-uncertain range is skipped after restart.
- Made the consent controller, workflow coordinator, and bootstrap explicitly
  non-copyable/non-movable so a leased cursor cannot be cloned accidentally.
- Eight bootstrap groups plus 100/100 focused repeats and the complete
  109-executable host matrix pass. Exact target backend/seed composition,
  recovery UX, parent navigation, renderer/physical input, concurrent stress,
  reset/brownout/endurance, and on-device evidence remain.

### OT-028J Restart-safe breadcrumb archive session leases

- Added a two-slot, 64-byte, commit-last `OTBL/v1` store that durably reserves
  an inclusive nonoverlapping session-ID range before any ID is returned.
  Unused IDs are abandoned on reboot; a committed-but-uncertain range is
  skipped rather than reused.
- Isolated the record in a fifth persistent-storage domain and exact
  `ot_archive` key/value namespace. The record contains only generation and
  range bounds—no participant, device, group, location, endpoint, account,
  credential, or key identity.
- Tightened local consent and the complete workflow to require explicit
  first/final lease bounds. Start refuses to cross the final ID and never wraps
  or silently allocates another range.
- Nine store groups, five real key/value-composition groups, the eleven-group
  consent suite, 100/100 focused repeats, and the complete 109-executable host
  matrix pass. ESP-IDF/NVS binding, secure blank-state entropy, authenticated
  integrity/rollback resistance, recovery UX, target boot composition,
  physical interruption, and on-device evidence remain.

### OT-028I Complete local breadcrumb archive workflow

- Added one cooperative revision owner for snapshot-backed archive controls,
  Start/Stop confirmation, Cancel, consent application, and post-action status
  refresh. Every control action resolves against the exact displayed revision.
- A coherent stopped snapshot offers Start; active state offers Stop. Failed,
  unknown, or incoherent state can offer only the privacy-safe Stop path, never
  Start. Start still requires hold while Stop remains immediate.
- Snapshot contention prevents input polling. Runtime contention retains the
  confirmation for an explicit retry. If active state cannot be shown after a
  successful Start, the coordinator attempts Stop and latches the workflow;
  revision exhaustion also fails privacy-safe by stopping.
- Fourteen deterministic groups plus 100/100 focused repeats and the complete
  109-executable host matrix pass. The workflow now requires explicit durable
  session-range bounds and refuses to cross the inclusive final ID. A parent
  menu/navigation owner, renderer, physical input, target lease composition,
  ESP-IDF binding, concurrent target stress, and on-device evidence remain.

### OT-028H Revision-bound local breadcrumb archive consent

- Added canonical local Start and Stop confirmation frames. Start requires a
  hold on the exact active revision; Stop resolves immediately from its exact
  local frame. Archive actions are invalid on every other screen.
- The controller accepts only an already resolved local action. Stale, cancel,
  unsupported, failed-input, and clock-failed paths make no archive runtime
  call; Stop remains clock-independent for privacy control.
- Confirmed Start uses one checked monotonic sample and one nonzero ID inside
  its explicit inclusive lease. Contention preserves the candidate for a new
  explicit hold; uncertain post-operation state consumes it so it cannot be
  reused, and the final lease ID permanently exhausts that controller.
- Eleven deterministic groups plus 100/100 focused repeats pass within the
  current 109-executable host matrix. No radio/server/automatic start input,
  renderer, physical input, target lease composition, ESP-IDF binding, or
  on-device evidence exists.

### OT-028G Private serialized breadcrumb archive runtime owner

- Added one target-shaped owner that privately constructs the capture session,
  bounded outbox, uploader, retry coordinator, and snapshot adapter.
- Start, stop, capture, upload service, and snapshots now share one injected
  lock without exposing a direct mutable-owner reference. Temporary contention
  attempts nothing; component rejection remains separate from lock failure.
- Acquire uncertainty latches before mutation. Release uncertainty after a call
  marks the outcome uncertain and blocks later archive operations without an
  unsafe compensating mutation; base radio remains outside this owner.
- Ten deterministic groups plus 100/100 focused repeats and the complete
  98-executable host matrix pass. Local consent/authorization, real ESP-IDF
  synchronization, concurrent target stress, and physical evidence remain.

### OT-028F Serialized breadcrumb archive snapshot adapter

- Added one target-shaped source over the concrete capture session, bounded
  outbox, and retry coordinator under a single injected nonblocking lock.
- Ready output requires one acquire, all three copies while held, and one
  successful release. Contention redacts output and defers; lock/unlock failure
  or unknown state redacts and latches this optional observation path closed.
- The source has no archive mutation, upload, input, storage, or base-radio
  authority and composes directly with the single-owner privacy-safe UI.
- Ten deterministic groups plus 100/100 focused repeats and the complete
  97-executable host matrix pass. A real ESP-IDF primitive, common writer
  discipline, concurrent target proof, resource measurement, and physical
  behavior remain absent.

### OT-028E Single-owner breadcrumb archive UI coordinator

- Added one cooperative UI owner that performs exactly one complete archive
  snapshot read per valid service call and owns all semantic-frame revisions.
- Unchanged state performs no display write and consumes no revision. Temporary
  snapshot/display unavailability and display failure retain the last truthful
  frame; recovery retries the same candidate revision after a fresh snapshot.
- Failed, unknown, or incoherent source state remains the redacted action-free
  archive warning. Maximum revision permits unchanged service but refuses a
  changed frame because no strictly newer revision can be represented.
- Ten deterministic groups plus 100/100 focused repeats and the complete
  96-executable host matrix pass. No target task/lock, renderer, physical
  display, resource measurement, or archive/base-radio execution authority was
  added.

### OT-028D Single-read breadcrumb archive status snapshot

- Added one target-facing source contract for a complete capture-session,
  bounded-outbox, and retry-coordinator status tuple; common code performs
  exactly one source call per presentation capture.
- Temporary not-ready produces no frame. Failed or unknown source state ignores
  partial output and emits only the generic action-free archive warning with a
  redacted zero queue count; revision zero is refused before source access.
- The tuple is trivially copyable, contains no breadcrumb records or
  coordinates, measures 200 bytes on the current 64-bit host toolchain, and has
  a compile-time ceiling of 208 bytes.
- Ten deterministic groups plus 100/100 focused repeats pass through the
  checked local-interface boundary. The exact ESP-IDF task/lock, target adapter,
  concurrent copy proof, renderer, physical display, and archive execution
  authority remain absent.

### OT-028C Privacy-safe breadcrumb archive presentation

- Added a fixed-memory, pure adapter from copied archive session, bounded
  outbox, and checked-time retry status into the existing semantic local-
  interface frame.
- Operators can distinguish stopped, active, queued, waiting to retry, full,
  and failed states with only a bounded 0-through-16 queue count. The frame has
  no coordinates, record bytes, endpoint, credentials, participant identity,
  retry deadline, or receipt detail.
- Every archive frame is action-free. Optional archive failure remains an
  ordinary warning rather than a base system-fault claim; incoherent copied
  state fails visibly and an impossible count is redacted to zero.
- Ten deterministic groups plus 100/100 focused repeats pass through the
  checked local-interface boundary. Target snapshotting, renderer, physical
  display, recovery/discard/retention/export/deletion authority, server, and
  real-coordinate evidence remain absent.

### OT-028B Checked-time breadcrumb archive retry boundary

- Added a fixed-memory coordinator that reads the guarded boot-local monotonic
  clock before any optional archive upload and attempts at most one FIFO head
  per cooperative service call.
- Transient not-ready/failure outcomes retain the exact head and double a
  nonzero retry delay to a fixed maximum. Calls before the exact deadline make
  no remote attempt; durable acknowledgement plus exact local commit restores
  the initial delay for the next record.
- Empty queue performs no clock read. Temporary clock not-ready defers, while
  rollback/source failure, remote rejection, deadline overflow, or uploader
  ambiguity retain the FIFO and latch this optional boot composition closed.
- Ten deterministic groups plus 100/100 focused repeats pass. No target task,
  reviewed field interval, connectivity detector, authenticated network
  adapter, server receipt, persistence, power result, UI, or physical upload
  exists; base radio behavior remains independent.

### OT-028A Bounded breadcrumb archive outbox and durable-ack handoff

- Added a 16-record fixed-memory FIFO that validates exact `OTBA/v0`, requires
  sequence 1 at each strictly increasing session start, and refuses duplicate,
  gap, rollback, corrupt, or noncanonical input before mutation.
- Full capacity never overwrites or evicts an uncommitted private record. The
  archive session receives typed pressure and retries the same sequence after
  space opens; stopping capture leaves already accepted outbox records intact.
- Added a cooperative uploader that removes only the exact FIFO head after an
  injected `durable_ack`. Not-ready, rejection, and failure retain it; an
  impossible post-ACK local commit mismatch latches upload closed.
- Removed the draft's unnecessary second copy of the latest full record, so
  ordering history retains only opaque session/sequence metadata after a record
  leaves. Ten groups and 100/100 focused repeats pass.
- This queue is volatile RAM and the durable-ACK result is only a host adapter
  contract. No server, endpoint, protected persistence, authentication,
  account/access, retention/export/deletion, target, or physical evidence exists.

### OT-028 Opt-in breadcrumb archive session boundary

- Added a fixed-memory client-side archive session that composes the existing
  explicit position scheduler with an injected nonblocking transport while
  remaining separate from base radio operation.
- Fixed canonical `OTBA/v0` at 56 bytes: opaque nonzero session ID,
  session-local sequence, boot-local capture time, the existing exact 16-byte
  current-position payload, canonical reserves, and CRC-32.
- Required strictly increasing nonzero session IDs within one object lifetime;
  sequence advances only after local transport acceptance, while retryable
  pressure retains the same record number. Invalid/stale fixes and clock faults
  fail closed.
- Ten deterministic groups and 100/100 focused repeats pass. Local acceptance
  is not remote acknowledgement or persistence; server, account, authorization,
  encryption, retention/export/deletion, target binding, and physical evidence
  remain absent. Precise coordinates remain private.

### OT-027 Base-versus-optional product boundary

- Added one public capability/dependency map separating the self-contained base
  client from optional repeater, server/archive, OpenGauge vehicle, offline-map
  display, and post-session management roles.
- Defined base v0 around local display/input, battery, GNSS-aware group state,
  messaging/alerts, privacy-safe logging, and USB recovery with no infrastructure
  dependency during operation.
- Required each add-on to fail independently: repeater loss falls back to direct
  behavior, archive loss stops remote retention only, vehicle loss removes
  normalized vehicle alerts only, and map/display loss retains simpler local UI.
- Kept provider accounts, hosting/DNS operations, costs, credentials, private
  routes/participants, and implementation-specific deployment details outside
  the public boundary.

### OT-026 First-release capacity boundary

- Fixed the planned v0 ceiling at eight active clients in one group plus at
  most one optional authorized repeater. The repeater is not a client and
  cannot become a base-client dependency.
- Required evidence remains deliberately staged: four standalone clients,
  four clients plus one repeater, then eight clients plus one repeater, all on
  frozen hardware/firmware with versioned procedures and privacy-safe results.
- Clarified that host capacities, airtime estimates, close-bench tests, and one
  successful field session do not create a support claim. No phase has passed,
  so the ceiling remains a release target rather than current capability.
- Removed a larger-capacity statement from the public pilot interpretation;
  changing the release ceiling now requires a versioned policy, analysis,
  security/recovery review, and staged physical evidence.

### Cross-project `ORS0` target-shaped storage sync

- Reconciled OpenTrail's public cross-project status with current OpenGauge
  evidence instead of leaving the target adapter described as unimplemented.
- OpenGauge now binds exact 1280-byte `ORS0` slots through a backend-neutral
  `og_state` / `og_recovery` / `ors0_a|b` key/value adapter and composes its
  real boot/save coordinators through restarted adapter/store instances.
- Thirteen adapter groups and 100/100 repeats cover normal one/two-slot boot,
  verified save, applied-uncertain trusted-floor catch-up, and
  unapplied-uncertain prior-generation recovery in the public 43-executable
  matrix. No OpenTrail ESP-IDF binding, protected keys/trust, physical power
  interruption, or on-device recovery result is claimed.

### ACK boot-session allocation through key/value storage

- Composed the real commit-last `OTAS` allocator through the isolated
  multi-domain key/value adapter using only `ot_state` / `ot_proto` /
  `slot_a|b` and exact 64-byte values.
- Proved restart session increment/slot rotation, retry after a confirmed
  unapplied prepared commit, skipping a session whose marker became durable
  despite a reported failure, and explicit durable two-key reset before
  different consumer/authorization reseed.
- Six deterministic groups and 100/100 focused repeats pass in the complete
  90-executable host matrix including publication safety. ESP-IDF binding,
  authenticated integrity, trusted rollback, reset/reseed UI, locking,
  physical interruption/endurance, and on-device evidence remain open.

### Rollback-safe counter leasing through key/value storage

- Composed the real `OTCN` outbound counter lease store through the isolated
  multi-domain key/value adapter using only `ot_state` / `ot_counter` /
  `slot_a|b` and exact 64-byte values.
- Proved restart slot rotation and non-overlap, retry after a confirmed
  unapplied prepared commit, and permanent skipping of a range whose marker
  became durable even though backend commit reported failure.
- Five deterministic groups and 100/100 focused repeats pass in the complete
  89-executable host matrix including publication safety. ESP-IDF binding,
  protected integrity/rollback, target locking, physical interruption,
  endurance, packet-v1, and on-device evidence remain open.

### OT-016AB Non-erasable map trust-domain storage boundary

- Added a backend-neutral key/value adapter for the two exact 80-byte
  `OTMD/v0` slots with fixed `ot_state` / `ot_map_domain` / `otmd_a|b` binding
  and no erase or reset API.
- Preserved prepared-before-marker ordering by rereading the exact prepared
  blob and rewriting it with only byte 75 committed, while keeping failed
  commits uncertain for boot inspection instead of rollback or blind retry.
- Five deterministic groups, all twenty-seven map suites at 100/100, and the
  complete 88-executable host matrix pass including publication safety.
  ESP-IDF binding, protected rollback/authentication, target locking, physical
  interruption/endurance, and on-device evidence remain open.

### OT-014A NVS-ready multi-domain persistent storage boundary

- Added a backend-neutral adapter for the four existing 64-byte persistence
  domains, with separate `ot_config`, `ot_secret`, `ot_proto`, and `ot_counter`
  namespaces and two fixed keys per namespace.
- Preserved erase-before-program, zero-to-one refusal, partial RAM accumulation,
  full-blob sync/commit, durable-only reads, and fail-latched uncertain writes.
  Configuration body sync, commit-marker sync, rotation, and restart discovery
  after an applied-then-failed final commit pass through the real store.
- Twelve deterministic groups and 100/100 focused repeats pass in the complete
  88-executable host matrix including publication safety. The secret namespace
  is structural only; protected secret storage, ESP-IDF binding, locking,
  authentication, rollback protection, power interruption, and endurance
  remain open.

### OT-008D NVS-ready replay checkpoint storage boundary

- Added a backend-neutral key/value adapter for the two context-bound
  `ODS0/v1` replay slots with exact `ot_state` / `ot_replay` / `ods_dup_a|b`
  binding and strict 704-byte value validation.
- Required an explicit backend commit after every write or present-key erase,
  preserved missing-key erase as idempotent, and verified that a durable record
  is discovered after an applied-then-failed commit rather than blindly retried.
- Nine deterministic groups and 100/100 focused repeats pass in the complete
  86-executable host matrix including publication safety. Protected ESP-IDF
  namespace access, target locking, authentication, rollback protection,
  physical power interruption, and endurance remain open.

### OT-019C NVS-ready update checkpoint storage boundary

- Added a backend-neutral key/value adapter for the recoverable two-slot
  `OTU0/v0` store with exact `ot_state` / `ot_update` / `otu_chk_a|b` binding
  and strict 64-byte value validation.
- Made write and erase success depend on an explicit backend commit, retained
  missing-key erase as idempotent, and kept applied-then-failed commits visible
  so a restart can reconcile the durable record through the existing store.
- Nine deterministic groups and 100/100 focused repeats pass in the complete
  85-executable host matrix including publication safety. ESP-IDF binding,
  partition/security configuration, target locking, hardware-backed trust,
  power interruption, and endurance remain open.

### OT-016AA Domain-aware map runtime transitions

- Added the runtime boundary after domain-aware trial boot. It handles healthy
  trial reads and promotion, trial deadline/failure, valid fallback completion,
  and previous-package cleanup without accepting caller-supplied generations.
- Fixed the durable order at private selector generation `N+1`, unchanged-domain
  recheck, exact selector verification, protected-domain advance/readback,
  selector recheck, `OTMD/v0` accepted-generation save/readback, final
  three-owner rechecks, then live publication.
- Expanded restart recovery to canonical active checkpoints left after an
  interrupted promotion, fallback completion, or cleanup. Invalid fallback
  evidence retains protected/domain history for service instead of returning
  to first-use state. Eleven deterministic groups and all twenty-seven map suites
  pass 100/100 focused repeats in the complete 88-executable host matrix,
  including publication safety. Protected target adapters and locking, physical
  package operations, interruption/wear, rendering, and on-device evidence
  remain open.

## 2026-08-11

### OT-016Z Restart-safe domain-aware map trial boot

- Added the restart boundary after domain-aware candidate entry. It accepts
  only exact synchronized durable state or either single-generation gap that
  candidate entry or a prior trial boot can leave after interruption.
- Fixed the recovery order at private selector boot/save, unchanged-domain and
  selector recheck, protected advance/readback, selector recheck, accepted-
  generation save/readback, final three-owner recheck, then live publication.
- Added trial boot-limit persistence, already-persisted fallback restart,
  replacement-domain recovery, generation/race/write/readback containment, and
  degraded-peer repair coverage. Fourteen deterministic groups and all twenty-
  five map suites pass 100/100 focused repeats in the complete 83-executable
  host matrix including publication safety. Promotion, fallback completion,
  cleanup, protected target adapters, and physical evidence remain open.

### OT-016Y Domain-aware map candidate entry

- Added the runtime entry from one stable active map to a privately persisted
  alternate-slot trial. The coordinator derives current generation from active
  `OTMD/v0` and the exact domain-bound protected source rather than caller state.
- Fixed the durable order at trial selector save/readback, domain recheck,
  protected advance/readback, selector recheck, accepted-domain-generation
  save/readback, final three-owner recheck, then live trial publication.
- Added safe candidate-rejection rechecks and fail-visible interruption behavior
  after selector persistence; no path rolls back protected or domain history.
  Thirteen deterministic groups and all twenty-five map suites pass 100/100
  focused repeats in the complete 83-executable host matrix including
  publication safety. Trial boot/recovery is now a separate composition;
  promotion, fallback completion, cleanup, protected target adapters, and
  physical evidence remain open.

### OT-016X Read-only active map trust-domain boot

- Added the restart boundary for an already-active stable trust domain. It
  requires exact agreement among the active `OTMD/v0` record, protected domain
  and accepted generation, stable `OTM0/v0` selector, policy, and supplied
  package evidence.
- Fixed the read order at domain, protected source, private selector restore,
  domain recheck, exact selector recheck, protected-source recheck, then live
  publication. Boot has no domain/selector write, repair, erase, or protected-
  mutation authority.
- Added thirteen deterministic groups covering fresh/replacement boot,
  degraded exact records, invalid or incomplete state, rollback/ahead evidence,
  trial refusal, read failures, and domain/selector/source races. All twenty-
  three map suites pass 100/100 focused repeats, and the complete 81-executable
  host matrix passes locally including publication safety. Candidate/trial/
  fallback/cleanup domain synchronization and physical target boot remain open.

### OT-016W Recoverable stable map trust-domain activation

- Added the stable-baseline activation coordinator for a provisioned pending
  trust domain. Fresh commissioning uses selector generation 1; replacement
  reseed uses exactly one generation above the retired-domain quarantine floor.
- Fixed the durable order at exact selector save/readback, atomic protected
  source advance/readback, exact selector recheck, pending-to-active
  `OTMD/v0` save/readback, final protected-source recheck, then live-map
  publication. No intermediate state exposes a map.
- Added restart reconciliation after selector persistence, protected advance,
  applied-then-failed source mutation, uncertain domain commit, and an already
  active exact stable baseline. Divergent selector, source, domain, policy, or
  package evidence remains mapless and requires service or reconciliation.
- Added fourteen deterministic scenario groups. All twenty-two map suites pass
  100/100 focused repeats, and the complete 80-executable host matrix passes
  locally including publication safety. Active-domain boot, candidate/trial/
  fallback/cleanup synchronization, protected target adapters, and physical
  power-cut evidence remain open.

### OT-016V Authorized map trust-domain provisioner

- Added the sole common-code consumer for the protected-domain permit. It burns
  exact binding, boot-session, and checked-time authority before any I/O and
  requires exclusive stopped/mapless ownership throughout the operation.
- Fixed the mutation order at verified pending `OTMD/v0` record, verified-empty
  selector media, then protected-source establishment/readback at generation
  zero. The source boundary can establish only independently uninitialized
  state and exposes no reset or rebind operation.
- Added exact new-permit resume for matching pending state, including recovery
  when a source call applied the domain before reporting failure. Every
  post-pending failure remains mapless and reconciliation-required; successful
  preparation still requires a later baseline/reseed activation.
- Added thirteen deterministic scenario groups. All twenty-one map suites pass
  100/100 focused repeats, and the complete 79-executable host matrix passes
  locally including publication safety. Protected target adapters, concrete
  credentials/continuity/entropy, exclusive target tasking, physical power-cut
  evidence, and active-domain completion remain open.

### OT-016U Recoverable map trust-domain lifecycle store

- Added a separate two-slot storage boundary for exact 80-byte `OTMD/v0`
  records; it does not share keys, slots, erase, or reset authority with the
  64-byte `OTM0/v0` selector store.
- Required readable empty media plus fresh pending commissioning for generation
  1, then exact next-generation maintenance, pending-to-active, monotonic
  selector-acceptance, or linked replacement transitions. Backward state,
  lowered retirement floors, binding changes, and immediate retired-domain
  reuse fail before writes.
- Preserved the prior committed record across twelve interrupted prepared-write
  boundaries, committed byte 75 last, verified exact readback, reconciled both
  sides of a commit-call error at boot, and repaired known degraded peers while
  refusing unreadable, invalid-only, conflicted, or exhausted media.
- Added ten deterministic store groups. All twenty map suites pass 100/100
  focused repeats, and the complete 78-executable host matrix passes locally
  including publication safety. Protected target storage/rollback, the permit-
  consuming provisioner, cross-store ordering, target locking, and physical
  durability remain open.

### OT-016T Canonical map trust-domain lifecycle record

- Added fixed 80-byte `OTMD/v0` instead of breaking the existing 64-byte
  `OTM0/v0` selector checkpoint or squeezing a truncated domain into its six
  reserved bytes.
- Bound current and retired 128-bit domains, quarantined selector-generation
  floor, accepted selector generation, domain epoch, record generation,
  commit-last marker, and CRC across fresh/pending-reseed/active lifecycles.
- Tightened protected-domain authorization: same-device replacement must name a
  distinct nonzero retired domain, while first commissioning must name none.
- Added ten deterministic codec groups. All nineteen map suites pass 100/100
  focused repeats, and the complete 77-executable host matrix passes locally
  including publication safety. Recoverable domain-record storage, a permit
  consumer/provisioner, target locking, and physical durability remain open.

### OT-016S Protected map-domain authorization handoff

- Added separate same-device replacement and blank-new-device commissioning
  scopes derived from the reset/replacement policy before backend access.
- Required an atomically consumed local-USB grant bound to exact lifecycle,
  coherent empty or quarantined selector evidence, a fresh nonzero 128-bit
  domain, boot session, six confirmations, committed local revision, and short
  checked-time window.
- Rejected temporary source failure, retained state on claimed new hardware,
  wireless/radio transport, malformed or mismatched grants, expiry, and replay.
  Retained same-device selector state remains quarantined and cannot be imported.
- Added ten deterministic groups. All eighteen map suites pass 100/100 focused
  repeats, and the complete 76-executable host matrix passes locally including
  publication safety. The move-only permit has no consumer; no domain record,
  reset/provision executor, concrete credentials, target lock, or physical
  result exists.

### OT-016R Map-selector reset and device-replacement boundary

- Separated ordinary factory reset, authorized selector reseed, same-device
  protected-source recovery, and whole-device commissioning into four explicit
  lifecycle routes.
- Kept ordinary reset outside both map persistence domains. It may reset
  identity/configuration under their own policy, but cannot erase selector
  records or lower protected map history.
- Blocked selector reseed when protected history is unavailable or missing,
  required future independent external authority for same-device source
  replacement, and rejected retained-selector import through new-device
  commissioning.
- Added ten deterministic groups and an accepted architecture decision. All
  seventeen map suites pass 100/100 focused repeats, and the complete
  75-executable host matrix passes locally including publication safety. No
  physical continuity detector, external recovery authority, fresh-domain
  provisioner, target executor, or on-device result is claimed.

### OT-016Q Protected-generation map-selector service reseed

- Added a service-recovery composition that derives the reviewed floor from
  protected history before selector access and requires the existing single-use
  permit to match that exact value.
- Kept verified selector clear and replacement save on a private guard, then
  advanced and exactly read back protected history before publishing the
  recovered map.
- Left a permit retryable after initial temporary trust failure, prevented every
  selector failure from advancing trust, and contained every post-save trust
  conflict or uncertainty as ambiguous-mapless for fresh-boot reconciliation.
- Added twelve deterministic groups and completed 100/100 focused repeats. All
  sixteen map suites and the complete 74-executable host matrix pass locally,
  including publication safety. Concrete credential and protected-generation
  backends, reset/replacement authority, target locking, physical durability,
  and on-device results remain open.

### OT-016P Protected-generation map-selector first baseline

- Added a first-use composition that inspects protected history before selector
  access and permits only an exact clean `no_selector` owner with zero history.
- Saved canonical stable selector generation 1 against a private guard, then
  advanced protected history from 0 to 1 with exact readback before publishing
  the first active map.
- Kept a retryable initial trust read clean and retryable. Nonzero history blocks
  selector access; selector-save failure never advances trust; and every
  post-save conflict or uncertainty remains ambiguous-mapless for fresh-boot
  reconciliation.
- Added eleven deterministic groups and completed 100/100 focused repeats. All
  fifteen map suites and the complete 73-executable host matrix pass locally,
  including publication-safety checks. Protected reseed composition, a concrete
  protected backend, reset/replacement authority, target/package locking,
  physical durability, and on-device results remain open.

### OT-016O Protected-generation map-selector candidate replacement

- Added a replacement composition that derives both selector generation values
  from protected history before selector-store access.
- Kept candidate staging and the commit-last selector save private, then
  advanced and exactly read back trust before publishing trial state.
- Required a final exact trust recheck before a rejected candidate may retain
  the active map. Selector-save failure never advances trust; every post-save
  conflict or uncertain advance remains mapless for reconciliation.
- Added eleven deterministic groups and completed 100/100 focused repeats. All
  fourteen map suites and the complete 72-executable host matrix pass locally,
  including publication-safety checks. Baseline/reseed protected composition,
  a concrete protected backend, target/package-slot locking, physical
  durability, and on-device results remain open.

### OT-016N Protected-generation map-selector runtime transitions

- Added a runtime composition that obtains both the current selector generation
  and rollback floor from the protected-generation source before selector-store
  access.
- Kept trial reads, deadline handling, fallback completion, and prior cleanup on
  a private guard until unchanged trust is rechecked or a saved selector is
  followed by an atomic protected advance and exact readback.
- Contained a currently visible map after trust failure/change and retained
  protected history after invalid-fallback selector clearing, routing that state
  to service reconciliation instead of treating it as clean first use.
- Added eleven deterministic groups and completed 100/100 focused repeats. All
  thirteen map suites and the complete 71-executable host matrix pass locally,
  including publication-safety checks. Candidate/baseline/reseed protected
  composition, a concrete protected backend, target locking, physical
  durability, and on-device results remain open.

### OT-016M Protected-generation map-selector boot composition

- Added the first map coordinator that derives its rollback floor directly
  from the protected-generation boundary instead of accepting it from an
  ordinary caller.
- Kept restored and boot-updated selector state private until the protected
  value is rechecked or atomically advanced and read back at the exact selector
  generation.
- Made nonzero trusted history with empty selector media service-required,
  retained only fail-visible mapless state for selector rollback, and withheld
  saved selector state after any uncertain protected advance or final conflict.
- Added ten deterministic groups and completed 100/100 focused repeats. All
  twelve map suites and the complete 70-executable host matrix pass locally,
  including publication-safety checks.
  No protected backend, ESP-IDF composition, physical durability, hardware
  counter, reset/replacement authority, or on-device result is claimed.

### OT-016L Protected map-selector trusted-generation boundary

- Added a backend-neutral source contract whose mutation must atomically match
  the exact current generation before advancing to a strictly greater value.
- Added a boot-local, non-copyable common enforcer that distinguishes source
  rollback from stale conflict, rejects nonincreasing requests without a write,
  and requires exact post-advance readback.
- Treated every advance error as commit-uncertain. Advance failure, failed
  readback, frozen readback, and advanced-past readback latch all later source
  I/O closed until reconciliation through a fresh boot instance.
- Added ten deterministic groups. All eleven map suites pass 100/100 focused
  repeats, and the complete 69-executable host matrix passes locally. No
  protected backend, target composition, reset/replacement authority, hardware
  counter, ESP-IDF implementation, or physical anti-rollback result is claimed.

### OT-016K Single-use local-service authorization for map reseed

- Replaced the reseed coordinator's five caller-created booleans with a
  non-copyable permit minted only through an injected authorization backend.
- Bound each grant to the exact boot session, selector-reseed scope, local USB
  or independently authenticated local-wireless transport, activation policy,
  baseline package evidence, reviewed trusted floor, five service
  confirmations, and committed local-confirmation revision.
- Enforced a configurable short lifetime under a hard five-minute ceiling,
  exact-expiry rejection, backend handle consumption, move-without-copy permit
  ownership, and burn-before-selector-access behavior. Remote radio, replay,
  mismatch, invalid time, denial, unavailable backend, and failure mint no
  permit.
- Added ten authorization groups and retained twelve reseed groups. All ten map
  suites pass 100/100 focused repeats, and the complete 68-executable host
  matrix passes. No credential verifier, target service UI, protected replay
  store, audit backend, or on-device authentication is claimed.

### OT-016J NVS-ready map selector key/value boundary

- Fixed one backend-neutral selector binding: `ot_state` partition label,
  `ot_maps` namespace, and exact 64-byte `otm_sel_a` / `otm_sel_b` blobs.
- Required a backend commit after every staged blob write or key erase. Marker
  commit reads the prepared record, changes only byte 59, rewrites the complete
  blob, commits it, and leaves exact readback to the upper store.
- Kept missing keys distinct from I/O, made missing-key erase idempotent, and
  rejected wrong sizes, bindings, offsets, marker values, and already-committed
  blobs without guessing state.
- Added ten deterministic groups including normal two-slot rotation and
  verified selector clear through the real store. The ESP-IDF/NVS plan fixes
  service scope and physical interruption gates without claiming a target
  backend or hardware durability. At this checkpoint nine map suites passed
  100/100 repeats and the complete 67-executable host matrix passed; the newer
  authorization section above supersedes the current matrix count.

### OT-016I Authorized map selector service reseed

- Added a separate service-only coordinator for dirty or previously used map
  selector state; clean first use and healthy active replacement remain routed
  to their non-destructive coordinators.
- Required five explicit caller acknowledgements, an already-mapless owner,
  exact policy, valid package evidence, and pre-erase generation review.
- Added `reset_and_verify_empty`: both abstract selector records are erased and
  read back, and reported-success erase without exact emptiness fails closed.
  Package bytes and other persistence domains are never touched.
- Advanced the new stable record beyond the greater of observable local and
  reviewed trusted history, rechecked emptiness through `save_if_empty`, and
  allowed exposure only after commit-last exact readback.
- Added twelve reseed groups and raised the selector store to fourteen groups.
  Partial/dishonest erase, exhaustion, write/commit/readback uncertainty, and a
  post-clear selector race remain mapless. All eight map suites pass 100/100
  repeats, and the complete 66-executable host matrix passes.

### OT-016H Restart-safe first map baseline

- Added a first-use coordinator that accepts only a clean `no_selector`
  mapless guard, exact policy, fully evidenced package, two readable empty
  selector slots, and zero trusted generation history.
- Avoided an unencodable no-prior trial. The initial package becomes private
  stable state and canonical selector record generation 1 is committed/read
  back before map exposure.
- Added `save_if_empty` so a selector appearing between preflight and save is
  never overwritten. Exclusive target ownership is still required; the check
  is not a lock.
- Refused existing, dirty, unreadable, conflicted, previously trusted, and
  changed selector state. This path cannot reset or reseed a used device.
- Added ten deterministic groups covering success/restart, owner/policy/package
  rejection, trusted history, media states, write/commit/readback failure, and
  the inspect/save race. All six affected suites pass 100/100 repeats; the full
  65-executable matrix is the publication gate.

### OT-016G Safe replacement-map candidate ordering

- Added a typed candidate coordinator for replacing one stable active map with
  externally staged and fully evidenced alternate-slot package bytes.
- Candidate lifecycle changes occur on a private guard; the trial becomes live
  only after commit-last selector save and exact readback.
- Added exact-generation guarded saves to close the preflight-to-save gap for
  boot, runtime-transition, and candidate coordinators. The caller still must
  provide exclusive store ownership; this is not a lock.
- Invalid package evidence leaves the current active map unchanged. Unreadable,
  conflicting, stale, changed-generation, failed-write, uncertain-commit, and
  corrupt-readback states fail mapless with typed service/reconciliation
  outcomes.
- Kept first-ever map installation explicitly out of scope because restart-
  safe trial state requires a real prior-good package rather than invented
  fallback authority.
- Added eleven deterministic candidate groups, including a newer checkpoint
  appearing after preflight but before save. Candidate, transition, boot, and
  store suites each pass 100/100 focused repeats; the full 64-executable matrix
  is the publication gate.

### OT-016F Verified runtime map transition persistence

- Added read-only exact live-checkpoint verification to the two-slot store; a
  stale or arbitrary in-memory guard cannot become the next durable state.
- Added a transition coordinator that applies trial reads/time, fallback
  completion, and prior cleanup to a private guard copy and publishes durable
  changes only after commit-last save plus exact readback.
- Avoided writes for healthy reads/time that do not change checkpoint state and
  for rejected operations.
- Verified-cleared only the two selector records when fallback evidence was
  invalid; partial clearing, storage uncertainty, rollback, conflicts, policy,
  and generation mismatch remain fail-visible and mapless.
- Passed thirteen store and thirteen transition groups plus 100/100 focused
  repeats. No physical storage, package deletion, renderer, target task, or
  on-device behavior is claimed.

### OT-016E Persist-before-exposure map selector boot

- Added a typed boot coordinator that restores only into a private map guard
  and releases stable, trial, fallback, or mapless state through explicit
  outcomes.
- Required every resumed-trial boot increment and trial-limit fallback to pass
  a new commit-last store write plus exact readback before the candidate or
  fallback state becomes live.
- Kept failed writes, uncertain commits, bad readback, unreadable media,
  conflicts, rollback-floor rejection, and package mismatch mapless; the
  private candidate is never exposed.
- Preserved map/communications independence and kept physical storage, package
  access, rendering, trusted-floor ownership, and target task binding outside
  the coordinator.
- Passed ten coordinator groups and 100/100 focused repeats under strict C++17
  warnings-as-errors. No physical or on-device boot result is claimed.

### OT-016D Recoverable map selector store

- Reserved `OTM0` byte 59 as commit marker `0xA5`; CRC covers the committed
  form, so a complete prepared record with zero there is explicitly invalid.
- Added an abstract two-slot store that writes prepared bytes, commits last,
  verifies exact readback, alternates away from prior-good state, and chooses
  only a unique newest committed generation.
- Preserved older state through partial writes, separated known-uncommitted from
  uncertain commit failures, repaired invalid/uncommitted peers, and rejected
  unreadable slots, equal-generation conflict, and generation exhaustion.
- Added optional external trusted-floor comparison without claiming protected
  anti-rollback state. Trial restore exposes its incremented boot count for the
  boot coordinator to persist before candidate use.
- Passed thirteen store groups plus all five map executables 100/100 repeats.
  No physical backend, atomicity/endurance/power-loss result, authentication,
  target filesystem, renderer, display, or on-device behavior is claimed.

### OT-016C Restart-safe map selector checkpoint

- Added canonical 64-byte `OTM0/v0` for stable, candidate-trial, and fallback-
  required map state with abstract slots/generations, bounded trial policy,
  record generation, canonical reserved bytes, and CRC-32.
- Wired atomic guard export/restore. Every selected package is re-evidenced;
  trial/fallback also require the exact prior package. Restart discards volatile
  reads/time, increments a persisted boot count, and requires full health again.
- Reaching the trial-boot limit enters visible fallback rather than repeatedly
  restarting an unproven candidate. Corrupt, future, incoherent, policy-
  mismatched, active-mismatched, or missing-prior input fails closed.
- Covered ten checkpoint groups and 100/100 focused repeats alongside 100/100
  unchanged activation-guard repeats with strict warnings-as-errors.
- `OTM0` contains no path, geographic content, identity, credential, key, URL,
  or free text. CRC is not authentication/anti-rollback; durable two-slot
  storage, trusted generation, filesystem integration, and hardware remain.

### OT-016B Fail-safe offline map activation policy

- Added a fixed-memory C++ guard for mapless/active/staged/trial/fallback state
  without selecting a filesystem, selector record, renderer, or target.
- Boot refuses missing, unreadable, ambiguous, or invalid selections. Staging
  leaves the current map untouched, and trial begins only after an adapter
  confirms the exact staged slot/generation selector was committed.
- Retained the prior package until a bounded complete-read threshold passes.
  Trial read failure, deadline, clock regression, and media removal require an
  exact verified prior restore or enter visible mapless state without guessing.
- Covered ten deterministic groups plus 100/100 focused repeats with strict
  C++17 warnings-as-errors. The interface contains no paths, geographic data,
  identity, secrets, free text, radio, message, alert, or USB authority.
- This is lifecycle-policy evidence, not authentication, selector durability,
  storage/renderer integration, received-display, or on-device evidence.

### OT-016A Offline map package manifest and verifier

- Added strict `OTMP0/v0` metadata for source/licence/offline rights/visible
  attribution, experimental container/encoding/scheme, Web Mercator coverage,
  exact bytes/tile count/SHA-256, and reader/firmware/storage/scratch needs.
- Limited v0 experiments to MBTiles/JPEG/TMS, PMTiles/JPEG/XYZ, and indexed-
  raster JPEG-or-RGB565/XYZ. Unsupported formats, extra fields, bad bounds,
  incompatible pairs, and insufficient storage fail before package reads.
- Added a read-only host verifier that streams the supplied package digest and
  rejects truncation and same-length mutation. It performs no download, write,
  transfer, mount, signing, activation, deletion, rollback, or rendering.
- Passed seven focused groups covering all accepted candidates, strict shape,
  bounds/zooms, coherence, rights/attribution and blocked public OSM endpoints,
  exact-byte verification, mutation/truncation, and rejected-path redaction.
- Hardened the Windows PowerShell host harness so the four intentional negative
  diagnostic-CLI smoke checks capture native stderr and exit status instead of
  being prematurely terminated by the script-wide stop preference.
- The tests use synthetic bytes. No real map data, provider, package approval,
  received display, or target result is claimed.

### OT-016 Offline-map architecture gate

- Rechecked current OSMF policy and made the public OpenStreetMap tile servers
  an explicit non-source for offline packs. Any package requires a provider or
  self-hosted pipeline with documented offline/redistribution permission plus
  visible attribution.
- Compared MBTiles 1.3, PMTiles v3, and a pre-rendered indexed-raster reference
  without selecting one before target evidence. The first display spike will
  compare incrementally decoded JPEG with RGB565 and may reject every option.
- Fixed an off-device, immutable update boundary: complete staging and
  verification precede a small recoverable activation; normal reads are read-
  only; prior-good data is retained; interruption or removal falls back to a
  mapless UI without stopping messages, alerts, or privacy controls.
- Added the owner-reported pair of incoming Waveshare 1.75-inch round AMOLED
  boards as unreceived candidates only. Exact variant, shipping firmware,
  storage, display/touch behavior, memory, performance, power, and usability
  remain unverified OT-018 evidence gates.
- This increment is current-source research and a measured-test plan. It adds
  no map data, provider selection, package, target build, renderer, or hardware
  compatibility claim.

### One offline diagnostic entry point

- Added `opentrail_diagnostic_cli` as one operator-facing command for the
  existing strict `OTPD0` position-UI and `OTRD0` update-recovery records.
- Kept each original parser authoritative. Exact supported prefixes dispatch to
  their complete validators; malformed records and unknown prefixes fail with
  fixed errors that do not echo rejected content.
- Preserved the narrow authority boundary: one command-line record only, with
  no file, log, device, radio, identity, location, network, retention, export,
  position-control, update, cleanup, reboot, or recovery access.
- Passed both canonical record smoke checks, malformed supported input,
  unsupported input, all 58 C++ executables, and every Python/publication-
  safety gate in the complete local host run. The exact published increment
  passes in GitHub Actions run `31502841481`.

### OT-019B Strict offline update-recovery diagnostic decoder

- Added a checked host parser for the exact uppercase
  `OTRD0=XXXXXXXX` logger record. Wrong length/prefix/case/hex, unsupported
  versions, reserved bits, unknown categories, altered flags, and incoherent
  recovery combinations fail before a decoded event is returned.
- Added stable names for every v0 operation, operator state, reason, action,
  and parser error plus a one-shot CLI with deterministic `key=value` output.
  Rejected input is never echoed.
- Kept the decoder local and offline: one command-line argument is the entire
  input, with no file, device, log, network, persistence, retention, deletion,
  or export access.
- Covered ten operator-decoding groups, canonical and invalid CLI smoke tests,
  100/100 focused repeats, the complete 58-executable host matrix, and every
  Python/publication-safety check. Target log binding, accessible rendering,
  execution authority, and physical recovery evidence remain separate gates.

### OT-012I Strict offline position UI diagnostic decoder

- Added a checked host parser for the exact uppercase
  `OTPD0=XXXXXXXX` logger record. It rejects wrong length/prefix/case/hex,
  unsupported versions, reserved bits, unknown categories, and incoherent
  field combinations before returning any decoded event.
- Added stable operator names for every v0 event, outcome, notice, reason, and
  parser error plus a one-shot CLI that prints deterministic `key=value`
  output. Invalid input produces only a fixed error category and is never
  echoed.
- Kept the decoder local and offline: it reads one command-line argument and
  performs no network, file, log, device, identity, location, retention, or
  export work.
- Covered ten operator-decoding groups, canonical and invalid CLI smoke tests,
  100/100 focused repeats, the complete 58-executable host matrix, and every
  Python/publication-safety check. Target log binding and physical service
  capture remain separate gates.

### OT-012H Privacy-safe position UI diagnostic event

- Added the versioned 32-bit `OTPD0/v0` adapter for one validated
  position-sharing UI coordinator result. It normalizes presentation, observed
  refresh, action, input rejection, and failure into coarse outcome, displayed
  position notice, reason, and safety flags.
- Routed the fixed `OTPD0=XXXXXXXX` message through the existing bounded logger
  with info/warn/error severity. Runtime filtering is an accepted non-write,
  sink rejection remains visible, and normal idle polls are deliberately
  suppressed to prevent bounded-log churn.
- Kept revisions, timestamps, scheduler/runtime counters, coordinates,
  payloads, messages, peer/device identity, addresses, credentials, and free
  text outside the diagnostic payload. The caller-supplied logger timestamp is
  record metadata, not encoded event content.
- Distinguished successful critical-frame publication from UI service failure,
  and distinguished display containment, unavailable presentation, revision
  exhaustion, clock deferral, outbound fault, stale input, and invalid input
  without exporting source detail.
- Covered ten groups, 100/100 focused repeats, the complete 58-executable host
  matrix, and every Python/publication-safety check. Target log binding,
  retention/export/clear policy, persistence, and physical
  service evidence remain open.

### OT-012G Observed position-state refresh before input

- Extended the single-owner position UI service to remember the last
  successfully presented semantic frame and compare it with current live
  outbound/scheduler state before polling local input.
- A user-visible transition caused outside the UI path—GPS wait or recovery,
  sink pressure/failure, or a permanent outbound clock fault—now publishes a
  higher revision first. An action queued against the superseded revision is
  left unread during refresh and is rejected as stale on the next service call.
- Compared only screen, attention, notice, summary, and all canonical action
  bindings. Service timestamps, attempt deadlines, and counters do not create
  display churn when the visible meaning is unchanged.
- Failed observed-state publication invokes clock-independent Stop and latches
  further UI input closed. Revision exhaustion does the same before either
  refresh or input can proceed.
- Covered ten dedicated groups, 100/100 focused repeats, the complete
  58-executable host matrix, and every Python/publication-safety check. Exact
  ESP-IDF task/lock serialization, renderer behavior, physical display/input,
  and real concurrent service timing remain open.

### OT-012F Single-owner position-sharing UI coordination

- Added one cooperative owner for position frame revisions, current live
  presentation, one checked input poll, coordinator-owned Start/Stop, and the
  required result-frame refresh. Target callers no longer assemble copied
  scheduler/runtime state or choose revisions/timestamps for this path.
- Kept retry and mutation behavior distinct. Temporary clock-not-ready changes
  no state and retains the current truthful Start frame/revision; every applied
  or permanent-rejection path publishes a higher-revision active, stopped, or
  critical no-action frame.
- Failed closed around uncertain UI state. Initial display failure can retry the
  same unused revision, while post-action display failure immediately stops
  sharing and latches further input closed. Revision exhaustion stops and
  latches before another input is polled or action applied.
- Covered ten groups, 100/100 focused repeats, the complete 58-executable host
  matrix, and every Python/publication-safety check. Exact ESP-IDF task/lock,
  renderer/retry UX, reboot policy, diagnostics, physical input, and concurrency
  remain open.

### OT-012E Checked-time outbound position commands

- Moved target-facing Start/Stop authority into the outbound coordinator. Start
  now obtains one checked sample when the action is applied; callers cannot
  provide stale or invented `now_ms`. A successful Start only arms scheduling
  and performs no GPS read, payload submission, delivery, or radio service.
- Kept temporary and permanent clock behavior distinct. Not-ready defers with
  no scheduler access and can be retried with a new sample; source failure or
  rollback stops sharing and latches the boot composition closed; a later Start
  consumes no clock sample. Stop remains immediate and clock-independent.
- Routed the semantic UI action adapter through that live command boundary and
  added bounded command counters. The safety presentation now validates clock
  evidence against service plus command operations while copied status is no
  longer action authority.
- Covered ten command groups plus 100/100 focused repeats, repeated the updated
  safety suite 100/100 times, and passed the complete 58-executable host matrix
  plus every Python/publication-safety check. Target task synchronization,
  concrete clock binding, rendered retry UX, reboot behavior, and physical
  input remain open.

### OT-012D Fail-visible outbound position safety

- Added a target-facing position presentation overload that requires both
  scheduler and outbound-runtime status. A coherent latched clock rollback
  or source failure now overrides the scheduler's ordinary stopped state with a
  critical `position_sharing_failed` frame containing no actions.
- Validated the coarse runtime status before use. Unknown clock states,
  contradictory fault evidence, impossible counters, and faulted-but-active
  scheduler combinations fail closed to the same safe frame instead of
  offering Start.
- Rechecked action authority through the live coordinator: a Start resolved
  from an older healthy frame is rejected after the fault without scheduler
  mutation; a newly presented fault revision invalidates old input; Stop
  remains safe/idempotent.
- Covered ten groups using real coordinator source-failure and rollback paths,
  100/100 focused repeats, the complete 58-executable host matrix, and every
  Python/publication-safety check. Exact renderer, target synchronization,
  reboot recovery, and physical input remain open.

### OT-003F Checked-time outbound service coordination

- Added one fixed-memory cooperative coordinator that reads the guarded
  boot-local clock once and uses that exact value for active-sharing location,
  position scheduling, priority handoff, delivery, and opaque-radio service in
  a fixed order.
- Preserved privacy and fail-closed behavior: stopped position sharing does not
  read GPS; temporary clock not-ready invokes no downstream component;
  rollback or source failure stops sharing and latches the coordinator closed
  without consuming later clock samples.
- Kept subsystem failure independent. Missing GPS or invalid position policy
  does not block existing queued traffic, handoff rejection does not block
  already accepted delivery, and full delivery retains priority work until a
  later checked cycle frees capacity.
- Covered ten groups including same-cycle exact position packet delivery to a
  fake-radio peer, 100/100 focused repeats, the complete 58-executable host
  matrix, and every Python/publication-safety check. This is cooperative host
  ordering, not ESP-IDF task/concurrency, inbound processing, authentication,
  target adapters, or physical-radio evidence.

### OT-010A Loss-aware priority-to-delivery handoff

- Added a fixed-memory, single-owner handoff that peeks the strict-priority/FIFO
  head and removes it only after `DeliveryController` accepts the exact frame.
  Delivery capacity or typed rejection leaves the original priority entry
  available instead of losing it during transfer.
- Preserved the original deadline across layers: remaining priority-queue
  lifetime can shorten but never extend the delivery class expiry. Expiry at
  the queue boundary still wins and remains visible through the queue event;
  impossible commit mismatch latches the coordinator closed.
- Covered ten groups for ordering, exact peek/commit, full-queue deferral,
  duplicate/MTU rejection, expiry, unsafe time spans, and the complete
  scheduler-to-packet-to-priority-to-delivery fake-radio path. The focused
  executable passes 100/100 repeats and the complete 58-executable host matrix
  plus every Python/publication-safety check passes. This is host-only,
  unauthenticated packet-v0 composition, not real-coordinate or physical-radio
  evidence.

### OT-012C Experimental position packet and priority admission

- Added a fixed-memory sink that revalidates only canonical current-position
  payloads, obtains injected ephemeral packet-v0 metadata, encodes the exact
  38-byte frame, and admits it as `MessageClass::position` background traffic.
- Passed the scheduler's actual service timestamp into its sink so queue
  creation and expiry start from real attempted work, not an unrelated clock
  sample. Metadata is consumed before admission and never reused after pressure.
- Kept failure semantics typed: metadata or queue not-ready/rate pressure is
  retryable; reserved/full capacity maps to full; malformed/noncurrent payload,
  invalid metadata, duplicate IDs, invalid policy, and queue failure fail closed.
- Covered ten groups including scheduler composition, decode round-trip,
  priority ordering, exact expiry, pressure, and failure paths; the focused
  executable passes 100/100 repeats and the complete 58-executable host matrix
  plus every Python/publication-safety check passes. This is explicitly
  unauthenticated packet-v0 host evidence, not real-coordinate or radio use.

### OT-012B Local position-sharing privacy control

- Added fixed semantic notices for stopped, active, waiting-for-fix, deferred,
  and failed position sharing, plus explicit start/stop actions through the
  existing checked local-interface boundary.
- Kept authority narrow: start only arms the scheduler and performs no sink
  submission; stop disables it immediately. Unrelated or unknown UI actions
  cannot mutate scheduler state, and repeated start/stop remains idempotent.
- Preserved fail-visible behavior. Missing fixes and recoverable sink/encoding
  conditions remain warning states with stop available; invalid policy,
  monotonic rollback, and time exhaustion become critical action-free faults.
- Covered ten groups through button and touch capability shapes, 100 focused
  repeats, the complete 58-executable host matrix, and every Python/publication-
  safety check. Exact renderer/text, target synchronization, direct radio/GPS
  composition, and physical privacy UX remain open.

### OT-012A Start/stop position broadcast scheduling

- Added a fixed-memory scheduler around the existing canonical 16-byte position
  payload. It starts only by explicit command, stops immediately, and treats
  repeated start while active as idempotent rather than a forced send.
- Scheduled the next cadence from the actual accepted time and the next retry
  from actual deferred work. Delayed service submits only the newest snapshot
  once, preventing a stale catch-up queue.
- Allowed only current validated fixes into the injected sink. Unavailable,
  stale, invalid, and malformed-current snapshots are suppressed or rejected
  before sink access; not-ready/full/failure outcomes remain typed.
- Covered ten groups, 100 focused repeats, the complete 58-executable host
  matrix, and every Python/publication-safety check. Exact cadence, rendered UX,
  authenticated packet/priority composition, direct radio/GPS binding, field
  behavior, and regulatory acceptance remain open.

### OT-019A Fail-visible update recovery presentation

- Connected decoded `OTRD0/v0` outcomes to the existing fixed semantic UI
  frame instead of introducing a parallel renderer or free-form recovery text.
- Mapped nonblocking trial, rejected-transition, and cleanup states to warning
  notices with acknowledgement only. Rollback, safe mode, service, and reboot
  reconciliation become critical system-fault frames with no reboot, cleanup,
  confirmation, or service execution action.
- Made corrupt/unsupported/incoherent diagnostic words fail visibly to a generic
  critical service-required frame when a valid revision exists; revision zero
  cannot create a presentable frame.
- Covered nine groups through the real checked local-interface boundary, 100
  focused repeats, the complete 58-executable host matrix, and every Python/
  publication-safety check. Exact renderer, target task/revision ownership,
  physical recovery execution, and operator workflow remain open.

### Bounded runtime diagnostic ring

- Added a production-facing fixed-capacity `LogSink` that retains the newest 32
  canonical records in RAM, assigns boot-local sequences, and snapshots the
  complete retained set oldest-first without partial caller output.
- Made pressure visible: normal rollover overwrites exactly the oldest entry
  and increments its counter, while malformed direct records are rejected and
  reach the existing logger's sink-drop accounting. Clear erases records but
  preserves boot-local order and lifetime counters.
- Kept the boundary narrow: it allocates no dynamic storage, accepts redacted
  records only as `[REDACTED]`, and is neither a serialized/persistent format
  nor an internally synchronized target service.
- Covered eight groups including actual `OTRD0` capture, 100 focused repeats,
  the complete 58-executable host matrix, and every Python/publication-safety
  check. Exact target composition, measured RAM/timing, persistent audit/export,
  and physical failure capture remain open.

### Versioned redacted update-recovery diagnostic event

- Added canonical `OTRD0/v0`: one 32-bit recovery outcome logged through the
  existing bounded logger as exactly `OTRD0=XXXXXXXX` under the fixed
  `update-recovery` component.
- Omitted observed/trusted generations and all identity, policy, checkpoint,
  key, address, and raw adapter detail. The mandatory redaction bit, fixed magic
  and version, zero reserved bits, enum ranges, flags, and state/action/reason
  coherence all fail closed on encode and decode.
- Kept logger authority intact: info/warn/error severity follows operator state,
  runtime filtering is an accepted non-write, and full-sink rejection remains
  visible rather than becoming false success.
- Covered eight scenario groups, 100 focused repeats, the complete 58-executable
  matrix, and all Python/publication-safety checks. Target sink binding,
  persistent retention/export, display rendering, and physical failure capture
  remain open.

### Redacted update-recovery operator status

- Added one fixed, pointer-free operator record for boot, normal save, and
  trial-time transition outcomes: coarse state, reason, action, two generation
  values, and bounded success/attention/reboot/confirmation/cleanup flags.
- Structurally excluded hardware and candidate identity, checkpoint payloads,
  raw guard/trusted errors, and nested persistence results. The record is
  trivially copyable and bounded to 32 bytes.
- Validated source state, reason, flags, generations, operation, guard outcome,
  lifecycle publication, and nested persistence coherence. Unknown, default,
  incomplete, or contradictory input fails closed to blocked service with no
  inherited continue, reboot, confirmation, or cleanup claim.
- Covered eight scenario groups, 100 focused repeats, the complete 43-executable
  host matrix, and all Python/publication-safety checks. Target logging,
  rendering, retained audit, reboot/cleanup execution, and physical service UX
  remain open.

### Durable trial-time update transitions

- Added a lifecycle-transition coordinator for health reporting, checked ticks,
  confirmation, and explicit rollback. Every operation runs against a private
  guard copy first.
- Boot-local health/time changes publish without flash writes. Confirmation or
  rollback intent becomes live only after the next checkpoint and exact trusted
  generation are verified; failed persistence leaves the attempted state
  unpublished, stops the original guard, and requires the typed recovery path.
- Covered committed confirmation/rollback, both deadline routes, rejected and
  volatile behavior, uncertain writes, generation mismatch, and post-write
  trust failures across ten groups, 100 focused repeats, and the complete 43-
  executable matrix.
- Kept the target claim bounded: staging/install, boot and rollback execution,
  terminal cleanup/reset, scheduling/watchdog behavior, protected backends, and
  physical interruption evidence remain open.

### Verified normal update persistence

- Added read-only two-slot checkpoint inspection so normal persistence can
  compare local state with independent trust without restoring a guard or
  changing storage. Empty, known-degraded, unreadable, invalid-only, and
  equal-generation conflict results remain distinct.
- Added a typed save coordinator that requires a running guard and exact
  local/trusted generation agreement, verifies the next checkpoint before
  advancing trust, and requires exact trust readback before reporting committed.
  Rollback enters safe mode; local-ahead, uncertain-write, and post-write trust
  failures require reboot reconciliation and no same-boot retry.
- Covered ten save-coordinator groups and the expanded 20-group checkpoint store
  in the complete 41-executable matrix and across 100 focused repeats each.
- Kept the claim bounded: this generic coordinator persists an already-mutated
  guard. A target-facing wrapper must still own lifecycle mutation, persistence
  failure shutdown, scheduling, reboot, protected storage/trust, and physical
  interruption evidence.

### Typed update-recovery boot ordering

- Added a boot coordinator that starts/restores only a private guard and exposes
  it to the application only after exact image validation and all required
  persistence steps succeed.
- Persisted each new trial attempt and boot-mismatch/attempt-limit rollback
  decision before release; exact rollback completion is persisted before the
  recovered baseline can operate.
- Advanced and exactly read back the injected trusted generation only after a
  fully verified checkpoint write. Uncertain checkpoint or trust state requires
  reboot reconciliation and leaves the live guard untouched.
- Covered 15 typed baseline/trial/rollback/terminal/failure groups in the
  complete 40-executable matrix and across 100 focused repeats. No ESP-IDF boot
  task, protected backend, authorized cleanup/reset, or physical result is
  claimed.

### Trusted update-generation boundary

- Added an explicit trusted-floor restore path that rejects missing or stale-
  but-valid `OTU0` media before any live boot-guard mutation.
- Added save allocation beyond the greater of the newest local checkpoint and
  caller-supplied last-trusted generation, including fail-closed 64-bit
  exhaustion before export or write.
- Covered absent, rollback, exact-boundary, newer, local-ahead, trust-ahead,
  and exhausted cases. All 16 checkpoint-store groups pass in the complete
  host matrix and across 100 focused repeats.
- Kept the security claim bounded: OpenTrail consumes but does not yet provide
  a hardware-backed trusted source or authenticated target checkpoint store.

## 2026-08-10

### Canonical update-state checkpoint

- Added the fixed 64-byte `OTU0/v0` record for hardware/version/policy binding,
  candidate state, trial-boot count, rollback reason, and a future store-owned
  generation.
- Wired atomic export/restore into the update boot guard; trial restoration
  preserves the attempt count but clears session, clock, and accumulated health
  so a restarted image must prove health again.
- Added an abstract two-slot store that owns generation allocation, preserves
  the previous valid record across partial/corrupt writes, verifies exact
  readback, repairs known invalid redundancy, and refuses unreadable or
  equal-generation-conflicted media.
- Covered deterministic round trip, restart, rollback completion, exact policy
  mismatch, corruption/canonical/version failures, invalid state, and output
  preservation across eight codec/guard groups plus 100 repeats, then ten store
  groups plus 100 repeats; the complete host matrix passes.
- Kept authenticated two-slot target storage, trusted generation persistence,
  ESP-IDF/bootloader adapters, power interruption, wear, and physical recovery
  explicitly open.

### Fail-safe update and recovery boundary

- Defined signed, hardware-bound release bundles and a USB-first transport that
  cannot weaken artifact verification.
- Required inactive-slot write/readback, persisted bounded trial boot,
  independent health confirmation, automatic rollback, and a trusted version
  floor.
- Added a pure lifecycle guard with eight passing host groups for candidate and
  write evidence, stable health, exact deadline, boot/clock failures, bounded
  trials, and exact rollback completion.
- Kept exact target partitions, signer/key custody, implementation, protected
  rollback storage, and physical interruption/recovery evidence explicitly
  open.

### OT-006C Verified protected-fragment reassembly

- Added a fixed-memory reassembler that accepts only future crypto-adapter-
  produced verified fragment metadata/plaintext and never parses raw radio
  packets or manufactures authentication.
- Bounded state to four concurrent messages, 16 fragments, 103 bytes per
  fragment, and 1,648 bytes per complete message with no dynamic allocation.
- Covered the real 39+25-byte alert shape out of order, exact duplicates,
  changed-byte/count conflicts, invalid context, full capacity, exact timeout,
  clock rollback, and maximum-size completion across ten groups.
- Released no partial plaintext and kept packet-v1, signature scope, AEAD,
  receiver replay persistence, retry behavior, target resources, and physical
  evidence open.

### OT-006B Critical-alert protected-radio feasibility

- Applied the corrected signed-group profile to the real 64-byte `OGA0` alert
  and `OGK0` ACK instead of assuming either would fit one radio frame.
- Each requires two candidate fragments, 312 transmitted bytes, and 1,025,024
  us theoretical source airtime at the 163-byte example MTU and bench PHY.
- Alert plus ACK is four source fragments; one exact-byte repeater copy raises
  aggregate theoretical transmission airtime to 4,100,096 us before retries,
  contention, or scheduling.
- Added a tenth deterministic budget group and kept fragmentation blocked until
  signature scope, nonce/replay/reassembly, ACK/retry, bounded-resource, target,
  and regulatory gates close.

### OT-005F Protected-header destination reconciliation

- Stopped before encoding the 36-byte candidate header because it could not
  carry both the forwarding policy's authenticated 64-bit destination alias and
  fragment metadata.
- Corrected the sizing profile to 44 header bytes with explicit destination and
  no mutable TTL; base overhead is now 60 bytes and the signed-group candidate
  leaves 39 plaintext bytes at the 163-byte example MTU.
- Updated all then-existing nine budget groups and current architecture/status/backlog claims;
  the 16-byte signed position is now 140 bytes/461,312 us at the bench PHY.
- Kept final offsets, flags/types, fragment/reassembly rules, signature coverage,
  AEAD, destination privacy, and packet-v1 approval open.

### OT-005E Canonical traffic-key derivation context

- Added the fixed 52-byte `OTKD/v1` public context for a future audited KDF.
- Bound nonzero group ID, epoch, full authoritative sender fingerprint, and
  distinct AEAD-key, nonce-prefix, and counter-domain purposes in network byte
  order; short aliases and display names are excluded.
- Failed closed with zero output for zero group/epoch/fingerprint or unknown
  purpose across eight deterministic scenario groups.
- Kept epoch secrets, KDF selection, secret outputs, wiping, independent
  vectors, AEAD, and target evidence behind the exact-device benchmark gate.

### OT-005D Lease-bound AEAD nonce composition

- Added an algorithm-neutral 96-bit nonce composer that requires the durable
  counter lease and traffic key to carry the same nonzero 128-bit domain.
- Fixed the candidate nonce bytes as a crypto-adapter-supplied four-byte prefix
  followed by the nonzero 64-bit counter in network byte order.
- Failed closed with zero output for missing domains, domain mismatch, or
  counter zero; seven deterministic scenario groups cover canonical and
  boundary cases.
- Kept KDF/key/prefix derivation, AEAD, packet-v1, target storage, and library
  selection behind OT-005's exact-target benchmark gate.

### OT-003A Hardware and US regulatory reconciliation

- Reconciled the two runtime-identified Heltec V4 OLED companions and the Seeed
  SenseCAP Solar repeater against official manufacturer family documentation
  without claiming exact SKUs from runtime strings.
- Recorded family-level MCU/radio/display/GNSS/power/antenna characteristics
  separately from facts observed on the connected units.
- Added a fail-closed US field gate requiring physical model/revision and FCC ID,
  equipment-grant/exhibit review, installed antenna/gain/cable evidence, and a
  frozen firmware/radio configuration before any authorization claim.
- Kept OT-003A partial: a USA preset, 902-928 MHz center frequency, or lower
  transmit power does not independently prove Part 15 authorization for the
  62.5 kHz MeshCore mode.

### OT-003E Portable-client composition and whole-contract review

- Added a hardware-independent composition preflight for the first self-
  contained portable client. It binds radio, GPS, diagnostics, two distinct
  storage surfaces, entropy, monotonic time, power, display, and local input.
- Audited every abstract target-facing interface. The review caught the separate
  704-byte replay-checkpoint storage obligation instead of incorrectly treating
  the existing 64-byte multi-domain storage surface as sufficient.
- Exposed power-policy and display-capability validation as shared pure checks,
  then reused them in composition so preflight performs no power/display/input
  I/O and cannot drift from component rules.
- Aggregated all missing and incompatible bindings, validated required/observed
  radio MTU plus UI action/hold capability, and kept GPS no-fix and entropy not-
  ready as valid structural states.
- Passed eight composition groups and the complete 33-executable host matrix.
  No ESP-IDF target, concrete adapter, board build, pin/partition map, rendered
  UI, or physical hardware behavior is claimed.

### Local display and input foundation

- Added a production-facing fixed semantic-frame boundary for small OLED/button
  clients, touch displays, and later adapters without exposing pixels, touch
  coordinates, GPIO identities, or private peer/message content to application
  state logic.
- Bound every normalized action-slot event to the exact successfully presented
  boot-local revision; stale, disabled, out-of-range, unknown, not-ready, and
  failed input is explicit and cannot resolve an action.
- Required a canonical critical-confirmation screen and hold gesture before the
  local confirm request resolves; this remains separate from radio delivery.
- Passed twelve capability/frame/failure/revision/input/critical/system-fault/
  bounded-fake groups, the complete 32-executable host matrix, and 100 focused
  repeats.
- Kept renderers, localization, accessibility, readability, target adapters,
  distracted-driving policy, resource/power measurements, and physical display/
  input evidence explicitly open.

### Power-state foundation

- Added a production-facing atomic power observation and evaluator that keeps
  source readiness, external power, battery presence, charge state, optional
  percentage/voltage, and monotonic sample age distinct.
- Required composition to inject low/critical percentage and staleness policy;
  the common component does not infer percentage from voltage or choose a
  hardware threshold.
- Passed eleven normal/low/critical/charging/external-only/missing/fault/time/
  validation/FIFO groups, the complete 31-executable host matrix, and 100
  focused repeats.
- Kept board adapter, charger/shutdown behavior, hardware thresholds, endurance,
  rendered UX, and physical power-failure evidence explicitly open.

### Monotonic clock foundation

- Added a production-facing checked boot-local millisecond boundary with typed
  not-ready, source-failure, rollback, and latched-fault outcomes plus fixed
  saturating status counters.
- Defined equal ticks as valid, temporary not-ready as recoverable, and source
  failure or decreasing time as closed for the current boot composition without
  consuming later samples after the latch.
- Passed eight lifecycle/failure/boundary groups, the complete 30-executable
  host matrix, and 100 focused repeats.
- Kept ESP-IDF timer/task binding, deep-sleep/brownout behavior, accuracy/drift,
  long-run continuity, and physical failure injection explicitly open.

### Secure randomness foundation

- Added an algorithm-neutral production-facing randomness interface with typed
  not-ready, ready, and failed entropy state, bounded 1-64-byte requests, and
  an atomic full-output-or-no-change rule with no weaker fallback.
- Isolated a predictable 512-byte scripted source under test support only; it
  exposes failure injection and exact attempt/success/consumption accounting.
- Passed eight readiness, failure, exhaustion, retry, transition, validation,
  and boundary groups, the complete 29-executable host matrix, and 100 focused
  repeats.
- Kept ESP-IDF entropy/DRBG binding, production key generation, cold-start,
  reboot, brownout, radio/ADC concurrency, and physical evidence explicitly open.

### Funding foundation

- Added a brand-neutral funding packet with a factual project sheet, reusable
  application answers, a vendor-neutral hardware request, preliminary
  milestone budget, qualification/submission checklist, and dated opportunity
  register.
- Kept the public product name replaceable and identified the legal applicant,
  payee, final bill of materials, quotes, and opportunity eligibility as
  required pre-submission decisions. No application or external request was
  sent.
- Preserved local-first operation: the optional server may add recovery and
  convenience but cannot become a requirement for base radio communication.
- Placed every cash, hardware, discount, loan, sponsorship, and service-credit
  request on owner-directed hold. The packet remains preparation material only;
  no opportunity research for outreach, contact, submission, account activity,
  acceptance, shipment, or announcement is authorized.

### Field-test capacity foundation

- Added a deterministic group-load model and runnable CLI for the planned four
  standalone, four-plus-repeater, and eight-plus-repeater field phases.
- Separated logical messages, source attempts, repeater copies, and exact LoRa
  airtime. Under one fixed one-hour profile, scheduled demand is 1.2727%,
  2.5455%, and 5.0911%; the model explicitly makes no RF, collision, range, or
  regulatory claim.
- Added a privacy-safe live-session evidence contract covering loss, duplicates,
  retries, latency distribution, counters, queues, resets, GPS state, power, and
  route/environment context.
- Passed the expanded matrix locally and in public GitHub Actions: 24 strict C++
  executables, three CLI builds, and the four-group Python MeshCore lease suite.

### Four-person pilot definition

- Defined the first live-test boundary as four identical self-contained clients
  with no repeater, server, internet, phone, laptop, or vehicle connection
  required during the session.
- Added a machine-validated one-hour plan with at least three broad environment
  classes, 300 message origins, 900 peer-delivery opportunities, privacy-safe
  evidence requirements, and provisional pass/fail thresholds.
- Kept the plan explicitly `draft_blocked`: it cannot claim readiness until one
  exact client model and firmware are frozen across four units with battery,
  enclosure, GNSS, display, local input, and USB recovery.
- Added two fail-closed host groups for canonical plan validation, traffic math,
  and the blocked-to-ready hardware transition. The complete current-main host
  matrix passes publicly in GitHub Actions.
- Added the strict `OTPR0/v0` result contract and evaluator. It derives expected
  traffic from the plan and distinguishes an eligible pass, eligible measured
  failure, ineligible setup, and malformed/privacy-unsafe record.
- Added six result groups covering exact-match pass, blocked-plan refusal,
  threshold failure, setup mismatch, privacy rejection, canonical shape, and
  impossible delivery counts. They pass publicly in GitHub Actions.
- Added fail-closed result-template generation. It refuses a blocked plan,
  unknown scenario, existing output, or abandoned temporary output; copies only
  frozen public configuration; and leaves evidence claims false. Three added
  groups bring the publicly passing result suite to nine.

### Cryptographic decision gate

- Completed a current primary-source review of the official Espressif libsodium
  component, pinned ESP-IDF mbedTLS/PSA direction, Monocypher, Noise, and
  Noise-C. Made libsodium the first target benchmark, retained mbedTLS/PSA and
  Monocypher comparisons, and limited Noise-C to reference/vector use.
- Selected Noise XK only as the leading invitation prototype when a signed
  invitation pins a separate X25519 Noise key to the Ed25519 device identity;
  refused silent downgrade or plaintext group-key transfer.
- Recorded entropy, sender-specific traffic keys, rollback-safe nonce counters,
  resource/interoperability benchmarks, protected storage, and physical
  lifecycle evidence as hard gates before packet v1 or a security claim.
- Prohibited irreversible Secure Boot/flash-encryption/eFuse experiments on the
  current bench radios; production enablement needs a sacrificial device and a
  separately proven recovery path.
- Added the algorithm-neutral `OTCN` outbound counter lease store. It commits
  nonoverlapping ranges before use, keeps its two slots separate from existing
  protocol/configuration/secret state, and skips unused ranges after restart.
- Added ten host groups covering allocator lifecycle, exact record/domain
  isolation, restart, mismatch, corruption/conflict/version, exhaustion, reads,
  malformed state, and every persistence mutation boundary. They pass locally
  and in public GitHub Actions run `31368305188`; target protected storage,
  physical power loss, nonce packing, and AEAD remain.
- Added the strict `OTCB0/v0` cryptographic benchmark plan/result boundary and a
  public `draft_blocked` ESP32-S3 plan. A ready plan requires exact target,
  toolchain, sdkconfig, candidate commits/locks/licenses, and radio profile.
- Added eight evidence groups covering ready/block transitions, exact candidate
  and gate sets, canonical plan hashing, no-overwrite result templates,
  complete pass/measured fail, config mismatch, privacy rejection, and invalid
  measurements. They pass locally and in public GitHub Actions run
  `31369215213`. No target benchmark or library selection is claimed.
- Added a fixed-memory protected-packet budget model that charges every fragment
  explicit authenticated-header/tag overhead and theoretical LoRa airtime.
- Added eight groups covering the 163/255-byte MTU examples, a 16-byte position,
  a larger layered header, a 300-byte three-fragment message, empty payload,
  exact fragment boundary, fragment-limit refusal, and invalid PHY/capacity.
  They pass locally and in public GitHub Actions run `31369948699`; this initial
  36-byte header estimate was superseded later the same day by the 44-byte
  destination-inclusive reconciliation above.
- Recorded Decision 0004 after comparing OSCORE's inner/outer split, IPsec
  mutable-field handling, COSE countersignatures, and the RFC Editor final-review
  Group OSCORE design. The first release permits one authorized repeater to
  validate and forward exact immutable bytes once; no protected TTL is rewritten.
- Separated group AEAD access from individual source authentication. A 64-byte
  initial Ed25519 signed-group estimate raised the 163-byte-MTU overhead to 116
  bytes and left 47 plaintext bytes. The destination-inclusive reconciliation
  above supersedes those numbers with 124-byte overhead and 39-byte capacity.
  A ninth budget group passes locally; target signature cost,
  exact wire format, and target evidence remain. The expanded budget passes in
  public GitHub Actions run `31371354045`.
- Added the algorithm-neutral immutable single-repeater forwarder. It requires
  adapter-supplied source authentication/authorization, verified context/epoch,
  and immutable forwarding permission before replay observation, then queues
  the exact protected bytes without a TTL rewrite.
- Added nine groups covering exact bytes, fail-before-replay auth/context/
  permission, exactly one authorized repeater, duplicates/reflections, self/
  local destination, queue/rate congestion, non-rescuable replays, exact expiry,
  enqueue/process clock regression, and invalid input. The full 27-executable
  matrix passes locally and in public GitHub Actions run `31371354045`;
  cryptography, target binding, restart persistence, and field evidence remain.
- Added the single-repeater replay coordinator. It requires protected storage-
  namespace evidence matching the expected group/epoch, restores and repairs
  the two-slot duplicate checkpoint before operation, and readback-verifies a
  new checkpoint before a queued exact frame can be released.
- Failed or uncertain saves and unreadable media disable forwarding. Queue/rate
  congestion observations are also persisted, preventing reboot from rescuing
  a consumed forwarding opportunity into amplification.
- Added nine restart/failure groups covering authorized first provisioning,
  missing checkpoint service, restart suppression, failed-save transmit block,
  congestion persistence, known-degraded repair, epoch mismatch, unreadable
  media, binding, clean owner, and one-shot boot. The complete 28-executable
  matrix passes locally and in public GitHub Actions run `31372816356`.
- Accepted the explicit availability tradeoff: because only replay state is
  durable, power loss after verified save but before radio transmission can
  lose the volatile frame. A coordinated durable outbox, protected target
  storage, rollback defense, power cuts, and endurance remain later gates.
- Evolved the same fixed 704-byte checkpoint envelope to context-bound
  `ODS0/v1`. The old eight reserved header bytes now carry the 64-bit group-
  context ID and the old four reserved tail bytes carry the group epoch; every
  inner replay key must match that epoch.
- Added typed refusal for zero bindings, valid records from another group or
  epoch, and structurally valid legacy unbound v0 media. Neither restore nor
  save mutates/overwrites those records, and the repeater coordinator maps
  bound-media and legacy cases to service before operation.
- Expanded the store suite from nine to ten groups while retaining nine
  coordinator groups. The complete 28-executable matrix and 100 consecutive
  focused repeats of each suite pass locally; the exact published matrix passes
  in GitHub Actions run `31374678550`. No target storage, authenticated
  integrity, anti-rollback, physical migration, power-cut, or endurance claim
  is made.

### Privacy-safe hardware evidence

- Added the `OTFL0` converter/validator so raw local captures can be published as
  aggregate role-labeled evidence without transport ports, serials, addresses,
  channels, coordinates, keys, PINs, or secrets.
- Added four deterministic groups covering redaction, count/latency/topology
  coherence, prohibited key/value detection, and atomic overwrite refusal.
- Ran a one-minute alternating two-second three-radio burst: 30/30 delivered,
  zero loss/duplicates/new errors, median 268.4 ms, p95 275.6 ms, maximum
  431.2 ms, exact +30 repeater flood RX/TX, repeat preserved, empty final client
  queues, 2/2 cleanup, and no remaining lease journal.
- Published only the validated aggregate JSON and dated interpretation; the raw
  capture remains in ignored local build state.
- Confirmed the privacy-safe logger expansion in public GitHub Actions before
  adding the separately scoped pilot-plan validation groups.

## 2026-08-09

### Connected hardware

- Used two Heltec V4 OLED USB Companion nodes and one Seeed SenseCAP Solar
  repeater with matching USA/Canada radio settings.
- Completed a five-hour alternating three-radio bench soak: 300/300 deliveries,
  zero loss/duplicates/errors, exact +300 repeater flood RX/TX, repeat preserved,
  and verified cleanup.
- Completed a post-soak packet-v0 regression and role-reversed physical
  OpenGauge alert/ACK cycles through the same three-radio setup.
- Recorded a non-destructive arrival plan for the ordered Wio Tracker L1 Pro;
  it has not arrived or been tested.

### OpenTrail and OpenGauge integration

- Exercised accepted, terminal stale-rejection, retryable rate-limit,
  retry-to-accept, and live-state alert/ACK lifecycles with zero observed radio
  loss, duplicates, or new errors.
- Added OpenGauge restart checkpoints for ACK replay and outbox state, combined
  them in `OCR0`, and added a recoverable two-slot host store with store-owned
  generations and uncertain-commit reconciliation.
- Added OpenGauge's canonical `OPA0` peer-authorization checkpoint as the next
  prerequisite for restoring authorization epochs after reboot. It has a
  passing 33-executable host matrix and 100 focused repeats.
- Added OpenGauge's `OPS0` two-slot host store around `OPA0`. Automatic
  generations, exact readback, ten interrupted-write boundaries, full-write
  error reconciliation, the complete 34-executable matrix, and 100 focused
  repeats pass.
- Added OpenGauge's `ORS0` system checkpoint, binding peer authorization and
  ACK/outbox recovery to one generation. Dependency-correct private candidates
  preflight all three owners before live import; the complete 35-executable
  matrix and 100 focused repeats pass.
- Added a recoverable two-slot host store for exact `ORS0` generations.
  Store-owned allocation, exact readback, eleven interrupted-write boundaries,
  full-write error reconciliation, the complete 36-executable matrix, and 100
  focused repeats pass.
- Added a caller-owned trusted-generation boundary: below-floor restore is
  rejected before live import, and new saves advance beyond trusted/local state.
  Ten focused groups, the unchanged 36-executable matrix, and 100 repeats pass.
- Documented OpenGauge's target recovery-adapter boundary: two-slot persistence,
  protected opaque-handle resolution, a separate trusted-generation source,
  boot/save ordering, coordinated reset, and physical evidence requirements.
  No on-device implementation is claimed.
- Added OpenGauge protected key-handle preflight to direct and stored `ORS0`
  restore. Active handles validate before any live import, revoked peers are
  skipped, and failures remain typed. Eight system and eleven store groups plus
  100 repeats each pass.
- Added OpenGauge's typed system-recovery boot coordinator. It distinguishes
  genuine first boot, restored, degraded, safe-mode, and service-required
  outcomes, and enables transport only after protected-key restore plus exact
  trusted-floor reconciliation. Nine groups, the 37-executable matrix, and 100
  repeats pass.
- Added OpenGauge's verified recovery-save ordering. Local and trusted
  generations must exactly agree before a normal save; checkpoint verification
  precedes trust advancement and exact readback. Missing/behind/ahead/uncertain
  states remain typed. Eight groups, the 38-executable matrix, and 100 repeats
  pass.
- Hardened OpenGauge boot recovery for an unreadable peer slot that could hide a
  newer committed generation. Unlike known empty/invalid media, unreadable state
  now remains service-only with no trust advancement or transport enablement.
  Ten boot groups, the 38-executable matrix, and 100 repeats pass.
- Added OpenGauge known-degraded repair for exactly one valid plus one known
  empty/invalid slot. It revalidates boot evidence, commits the next generation,
  advances/readbacks trust, and proves both slots valid; unreadable/stale/
  uncertain cases fail closed. Five groups, the 39-executable matrix, and 100
  repeats pass.
- Added OpenGauge's redacted recovery-status boundary for boot, save, and
  repair results. It retains operator state/reason/action, slot health,
  generations, protected-key failure class, and transport/repair flags while
  structurally omitting peer IDs and key handles. Unknown/incoherent results
  fail closed. Seven groups, the 40-executable matrix, and 100 focused repeats
  pass locally.
- Added OpenGauge's versioned diagnostics adapter for that status. One atomic
  32-bit ring event carries only the coarse outcome, slot health, protected-key
  failure class, and flags; generations and identity-bearing fields are omitted,
  and malformed/incoherent words fail closed. Eight groups, the 41-executable
  matrix, and 100 focused repeats pass locally.

### Project operations

- Published Apache-2.0 licensing, contribution guidance, and security reporting.
- Reorganized the repository home page so current hardware, results, limitations,
  and this dated log are visible before the deeper architecture material.
- Added OpenTrail's own public GitHub Actions workflow. The commit-pinned Windows
  2025/Python 3.13/UCRT64 job builds both verifier CLIs and passes all 23 C++
  test executables plus the four-group Python MeshCore lease suite. Its
  current-main
  warning-free run returned zero annotations.
- Linked the public OpenGauge GitHub Actions workflow that validates the shared
  Windows host matrix on every `main` push and pull request. Its current-main
  warning-free run passes all 41 executables with zero annotations.

## 2026-08-08

### Foundation

- Bootstrapped OpenTrail as its own repository with architecture, project status,
  hardware inventory, and an evidence-based backlog.
- Identified and configured both Heltec V4 OLED companions over USB without
  persisting private pairing identifiers.
- Added deterministic host foundations for the radio abstraction, packet v0,
  delivery behavior, diagnostics, GPS state, position encoding, group lifecycle,
  and recoverable non-secret configuration.

### Three-radio repeater evidence

- Runtime-identified the Seeed SenseCAP Solar node as a MeshCore repeater.
- Proved bidirectional close-bench relay and then a software-forced one-hop route;
  disabling repeat made the same route fail, providing the negative control.
- Preserved the temporary-channel cleanup evidence and recorded the remaining
  field-range, exact-SKU, power, antenna, and regulatory gates.

### OT-241 Close diagnostic trials and retain exact TX deadline evidence

The first authorized attempt reached comparison while the user was away, then
refused during A/STATUS confirmation polling. A separately authorized same-image
retry refused at handshake 3 A/RFPOLL: fault 8, TX age 2060 ms, two attempted/one
completed transmission. A transient displayed code is recorded separately from
the absent retry controller comparison prompt. Both attempts restored and verified
original application/NVS for both roles, closed custody and exited 0 without a
recovery attempt. The user separately confirmed both normal screens after each restoration.
See [physical proof](../tests/benchmarks/crypto/OT-241-PHYSICAL-2026-09-16.json).
No RF status, phone-path, V1 or website acceptance was earned.

### OT-242 Begin completion-only TX pump correction

The measured retry deadline now has an actual-path host reproduction with
synthetic 172 us/read and a 1200 ms host gap. A completion-only TX service path is
being implemented and validated; no further physical retry is authorized. This
work does not retrospectively prove causes of earlier uninstrumented refusals.


P4 dependency reconciliation (2026-10-28): see the existing OT-0266b decision packet section "P4 shared-security dependency reconciliation" and build/repeater-baseline/p4-dependency-resolution-20261028/. Verified reciprocal Project 9 OT-0266b-4 / Project 1 OT-0237e requests; OT-0237c actual-target persistence is not a generic ledger API. Implementation BLOCKED pending actual shared-owner contracts; no status/acceptance or runtime changes.

Build milestone result: PASS ELF/HEX;68304 flash bytes and13348 staticRAM bytes against BSP app limits811008/237568. Eight portable sources unchanged; seven newlib POSIX stub linker warnings retained, not runtime accepted. Short task-owned tool copies required on Windows; no upload/RF. Exact commands/package hashes/map/symbol evidence retained in build/repeater-baseline/p5-p1pro-build-20261029/. Broader P5/P4 and hardware gates stay open.

Final adapter result (2026-10-30): PASS10 new controlled groups +63 affected
regression groups =73 executed groups; native strict C++17 warnings-as-errors.
Final P1-Pro ELF/HEX PASS:103716 bytes flash of811008,14892 bytes staticRAM
of237568. Seven existing newlib POSIXstub linker warnings remain; no stub
runtime or stack/power behavior accepted. Symbols/map retain RX initialize,
rearm and IRQ probes; setup never invokes them. Independent integration/security
review CLEAR. No portable source edits. Normal readiness invalidation preserves
current attempt receipts; hard uncertainty remains sticky, no retries/refunds.
Exact source/library/artifact hashes, initial failure outputs, incrementalpatch
and reproduction evidence retained under build/repeater-baseline/p5-sx1262-adapter-20261030/.
