---
name: meshtrail-orientation
description: Routing aid for the MeshTrail (Limited-Underground/Trail) repo. Use for any work on its firmware, Android app, protocol, security, Heltec/Wio targets, tests, or project records.
---

# MeshTrail orientation

This skill is a routing aid only and grants no authority of its own. The rules come from, in this order:

1. On the owner's machine, the workspace rules in `C:\Projects\LimitedUnderground\AGENTS.md` and the owner's decisions in `C:\Projects\LimitedUnderground\Portfolio\DECISIONS.md`. Where a repository file disagrees with them, the workspace rules win and the repository file is corrected.
2. This repository's `AGENTS.md`, `CONTRIBUTING.md` (working contract) and `docs/PROJECT_STATUS.md`.

If anything here disagrees with either, they win. The skill's job is to get you to the right record fast and keep claims inside the evidence.

## 1. Orient before touching anything

1. Confirm the checkout: `git rev-parse --show-toplevel`, `git status`, current branch and HEAD. Preserve all existing dirty work; never stash, reset, or bundle it into your change.
2. Find the owning task. On the owner's machine, start with the Portfolio: the `I-nnn` issue in `C:\Projects\LimitedUnderground\Portfolio\ISSUES.md` and the matching status file. Then read the current handoff in `docs/PROJECT_STATUS.md#current-recovery-handoff` and the `OT-` item in `tasks/BACKLOG.md` or its `Registers:` line in `docs/progress/`. GitHub Project #1 (Firmware) and #8 (App) hold the product-level task state. A board status is not execution permission.
3. State the purpose, scope, checks you will run and your stopping condition before editing. Work on a clean topic branch.

## 2. Stop and ask the owner first, every time

- **Device sessions**: flashing, resets, installs, USB/serial/BLE/radio work with a board or phone. The owner must be present and the device, port and firmware confirmed.
- **Anything involving signing keys or credentials.**
- **Releases and deployment**, including the website, store uploads, and any merge that itself publishes or deploys.

A successful build, a documented command, or an earlier approval never authorizes a physical write. Approvals are single-use. The Firmwright `PreToolUse` hook blocks device commands that have no recorded go-ahead; only the owner records one. If it blocks you, stop and report; never rephrase a command to get past it.

## 3. Covered by standing owner decisions (no need to ask)

- Host implementation, host tests, builds and documentation that serve the approved task (D-233, D-234).
- **D-156:** pushing topic branches (never `main`) and opening PRs, for work you have reviewed.
- **D-236:** merging a PR when it is reviewed, every check passes on its current head, it is up to date with its base with no conflicts, and the merge itself publishes or deploys nothing. Merge through the PR, never by pushing to `main`.

Never force-push, rewrite history, push to `main` directly, bypass branch protection, or disable a required check. These decisions change the repository's older "ask before push and merge" wording; if a repository file still says that, the workspace rules win (see the top of this skill), and the file should be corrected.

**Hooks and settings:** `.claude/settings.json` denies edits to `.claude/hooks/**` and the settings files. Don't try to work around it. If a task needs a change there, prepare it and tell the owner, who makes it.

## 4. Where to read first

| Task touches | Read first |
|---|---|
| Any firmware target | `docs/firmware/README.md`, then `docs/firmware-porting-lessons.md`. Apply its preflight and record a result or a skip reason for each item. |
| Build or recovery of an image | `docs/firmware/BUILD_AND_RECOVERY.md` |
| Remaining V1 criteria | `docs/firmware/V1_ACCEPTANCE.md`, `android/docs/V1_ACCEPTANCE.md` |
| Wire formats, packets, delivery | `docs/protocol/README.md` (the contract selection index), then the specific `*_V0.md`/`*_V1.md` it routes to |
| Keys, pairing, enrollment, replay | `docs/security/` via the protocol index; decisions 0033 and 0103 in `docs/decisions/` |
| BLE companion/GATT | `docs/platform/BLE_COMPANION_GATT_V0.md` and the configuration/public profiles it links |
| Android app | `android/README.md`, then `android/docs/SOURCE_BUILD.md` |
| Architecture or boundaries | `docs/architecture/README.md`, then `docs/ARCHITECTURE.md` and `docs/decisions/` |
| A specific board | `docs/firmwright/devices/<device>/` (journal, pre-mortem, pin map) and `docs/firmwright/LESSONS.md`. Use `hardware/INVENTORY.md` for compatibility labels. |
| Firmware Loader | The separate `Firmware-Loader` repo. In-tree `tools/windows-loader` is frozen history; add nothing there. |

## 5. Claim discipline: the usual way to get this repo wrong

- **Delivery words are precise.** *Queued* means the local device queue accepted it. *Sent* means local transport accepted it. *Delivered* requires an authenticated recipient ACK under the selected contract, and it never means *read*. A diagnostic ACK is narrower still.
- **Diagnostic is not protected.** The November 2 two-phone exchange was unauthenticated diagnostic RF. Packet-v1 is not selected in main. CRC is not authentication. A bond is not authorization.
- **Host success is not device, field, release or owner acceptance.** Each result is bound to the exact source, artifact and setup in its evidence record.
- **Hardware labels** are `candidate`, `experimented` or `validated`, never inferred from a spec sheet.
- **Missing evidence stays unknown.** Do not reconstruct it from a summary, and don't design or enable a protocol just to close a documentation gap.
- **Emergency features are safety aids**, not guaranteed rescue. Loss of GPS, radio, maps or Display must degrade independently.

## 6. Engineering rules (summary of AGENTS.md)

- **Clean-room:** use manufacturer docs, schematics and reference drivers, published standards and public LoRa specs. Exclude Meshtastic and MeshCore source, architecture and implementation patterns, including from your own background knowledge. Don't cite their source files as the evidence for a hardware fact either; find the manufacturer's page or datasheet, or mark the fact unknown. Third-party libraries count only as dependencies actually used, with their licenses preserved.
- Board-specific code goes behind interfaces in `firmware/components/`. Deployable board apps go in `firmware/targets/`. No giant `.ino` files. Keep protocol and state logic host-testable.
- Version every over-the-air protocol, and reject malformed or incompatible packets defensively. Keep LoRa payloads compact: no map data, no high-rate telemetry.
- Never hard-code credentials, group secrets, private keys or device identifiers.
- **Naming:** say MeshTrail, MeshTrail Firmware and MeshTrail App in prose. Keep `OT-` IDs, `OpenTrail`/`otclient`/`otprotocol` identifiers, UUIDs, magic and version fields, and board IDs unchanged. A prose rename never authorizes a technical migration. Keep working names out of wire, schema and crypto fields.

## 7. Validate (focused while working, the full matrix once at the end)

- **Firmware/protocol host tests:** `.\tools\Test-Host.ps1` (MSYS2 UCRT64 GCC, C++17, warnings as errors). PlatformIO is not used.
- **Target builds:** the matching `tools/Build-*.ps1` for each affected target. Record the toolchain and board configuration.
- **Android:** the recipe in `android/docs/SOURCE_BUILD.md`.
- **Docs changed:** `python -B tools/check_repository_docs.py --base-ref <base>` and `python -B tests/host/repository_docs_tests.py`.
- **Radio work** needs two or more physical nodes, which is a device session (see section 2). Report packet counts, loss, duplicates, latency, range context and configuration.

Time-box unexpected failures to one focused evidence pass. If the fix grows beyond the task, record it as the next bounded increment.

## 8. Close out

- If you touched a device target, add a `W-nnn` entry to that device's `JOURNAL.md` using `docs/firmwright/templates/journal-entry.md`. The Stop hook enforces this.
- Add your task's record as a new file `docs/progress/<YYYY-MM-DD>-OT-<nnnn>.md`: one `### OT-nnnn Description` heading, then the outcome, exact source/candidate, preserved dirty work, verified results and limits, blockers and the next safe action. A new task registers itself there with `Registers: OT-nnnn — <scope>`. See `docs/progress/README.md`.
- Don't edit `docs/PROGRESS_LOG.md`, `docs/PROJECT_STATUS.md` or `tasks/BACKLOG.md` unless the status or backlog itself changes. Every PR that edits those shared files conflicts with every other open PR.
- Change `docs/V1_PROGRESS.json` only when accepted evidence moves a milestone. Append a `change_log` entry, keep the weights totalling 100, and never rewrite history.
- Report whether public website status changed. If publishing wasn't authorized, end with `implementation complete; publication pending` and name the remaining step.

**Portfolio close-out (owner's machine).** After the Trail records, follow the close-out in `C:\Projects\LimitedUnderground\AGENTS.md`. It covers the status file, `Portfolio\LOG.md`, `Portfolio\ISSUES.md`, the device workbook (D-248), worktree cleanup and the dashboard data. That file is authoritative for these steps; don't skip any because the Trail records are already done.
