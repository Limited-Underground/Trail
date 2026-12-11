# Wio Tracker L1 Pro: problems

One row per problem, from the moment it is seen ([template](../../templates/problem-row.md)).
The ID is the Portfolio issue number (`Portfolio/ISSUES.md`). The owner's
workbook (`Portfolio/devices/WIO-TRACKER-L1-PRO.md`) keeps one line per
problem and links here. Started 2026-12-10 (W-005); earlier problems are in
the workbook's Problems table.

| ID | Date | Stage | Seen | Cause | Fix | Prevention for next device | Status | Links |
|---|---|---|---|---|---|---|---|---|
| I-273 | 2026-12-10 | 4 | The storage pages 0xED000-0xF4000 hold the Meshtastic file system now (the unit is MeshParty's test radio). | Another firmware uses the same pages. | None yet: by design the first MeshTrail boot reports `region=foreign` and keeps storage closed. | An owner-approved erase of the 7 pages in the first-boot bench prep; check the bootloader keeps the pages on an update at stage 2. | open | risk: R-20 |
| I-274 | 2026-12-10 | 4 | The core's `InternalFS` (LittleFS) looked like the ready-made store; its Bluetooth library keeps bonds there. | It maps 128-byte blocks onto 4 KB pages through one RAM page cache, so a power cut during a page flush can lose unrelated files; `InternalFS.begin()` formats what it cannot mount. | Own page journal (#412); the Bluetooth step drives the SoftDevice directly. | Read the storage code down to the erase and program calls before using it. | fixed (not verified) | lesson: L-36; risk: R-21; fixed-by: #412 |
| I-275 | 2026-12-10 | 4 | Internal flash holds at most 2,048 B of live records. | 7 pages, the journal keeps the live set within half a page. | None yet. | Budget storage per device before porting features. | open | - |
| I-283 | 2026-12-10 | 3 | The owner asked whether every Wio step was logged: the Firmwright hooks had captured nothing for W-004 (no build records, no transcript). | The session was started in the workspace folder, not the Trail checkout, so the Trail repo's hooks never loaded. Nobody checked the capture was live before code was written. | Backfilled evidence and transcript (W-005). Owner decision 2026-12-10, "Start in Trail only": every Wio session starts in the Trail checkout or a Trail worktree, so the hooks load; the hooks are not switched on for the workspace folder. | Before the first line of device code, confirm in the same session that the capture is live (L-37). | fixed (not verified) | caused-by: W-004; lesson: L-37; risk: R-22 |
