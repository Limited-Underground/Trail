# MeshTrail agent guide

On the maintainer's PC this repository sits in the Limited Underground workspace. Its rules in `C:\Projects\LimitedUnderground\AGENTS.md` come first, including the device register; where this file disagrees, the workspace file wins and this file should be corrected.

## Scope

This repository contains MeshTrail Firmware and MeshTrail App. Keep project files within the maintainer-approved checkout and assigned scope. If reusable code becomes justified, document the dependency and evaluate a separately versioned library first. The human-readable rules and handoff linked below govern any developer or AI; user-local skills are optional routing aids, never additional authority or prerequisites.

## Current phase

Development is active. On 2026-11-11 I ended the November 2, 2026 product freeze and its November 3 and November 4 exceptions. Priority: MeshTrail Firmware, then Firmware Loader (separate repository), then MeshTrail App. Work that serves an approved task may proceed without asking. The maintainer approves each of these first, every time: a device session (with the maintainer present), pushing to GitHub, merging, anything involving signing keys or credentials, and releases or deployment. Select the exact task/source/evidence, preserve dirty overlays and use a clean isolated topic before mutation. Bounded evidence retains its exact source/setup limits; full product acceptance remains open. Read the human-readable working contract in `CONTRIBUTING.md`, the current handoff in `docs/PROJECT_STATUS.md`, and the dedicated Firmware Project #1 or Android App Project #8 before future work. A board status is not execution permission.

Wio Tracker work may start; it follows the device playbook from the beginning.

Use `docs/firmware/README.md` for firmware's V1 reading path, `android/README.md` for Android, `docs/architecture/README.md` for shared arc42/C4 source and `docs/protocol/README.md` for contract selection. The existing detailed architecture and original decisions/evidence remain preserved. Capabilities are intended unless identified source and demonstrated evidence support them.

## Current names and retained identifiers

- Use MeshTrail, MeshTrail Firmware and MeshTrail App in current project prose. Use Limited Underground MeshTrail on organization profiles, repository descriptions and other public product entry points. Use Firmware Loader and Display in project prose. Use Limited Underground Business throughout.
- Never use `®` without documented federal registration for the exact mark and relevant goods or services. Use `™` only where an unregistered trademark symbol is appropriate.
- New public product or family names require documented preliminary screening and explicit maintainer approval; obtain professional clearance before permanent hardware marking, packaging, sales, or another hard-to-reverse release.
- Keep working names out of protocol fields, compatibility identifiers, device IDs, persistent schemas, API contracts, cryptographic material, and board identifiers so branding remains replaceable.
- Preserve existing `OT-` IDs, OpenTrail historical references, filenames, namespaces, package/application IDs, UUIDs, protocol magic/version fields, schemas, board identifiers and compatibility keys. A prose naming correction does not authorize technical migration.

## Working rules

1. Identify the owning task and current handoff in `docs/PROJECT_STATUS.md` before work. Record each task as a new file in `docs/progress/` (see Documentation roles); don't edit `docs/PROGRESS_LOG.md`, `docs/PROJECT_STATUS.md` or `tasks/BACKLOG.md` unless the status or backlog itself changes. Follow the [continuity closeout gate](CONTRIBUTING.md#continuity-closeout-gate): record owner/edit scope, preserve other work and leave evidence, blockers and next action before completion or transfer. Use the product, architecture and protocol reading routes above for relevant constraints; reuse unchanged guidance.
2. Preserve existing work and unrelated changes. Do not delete, rename, or broadly restructure without a documented reason.
3. Keep board-specific code behind interfaces in `firmware/components`; place deployable board applications in `firmware/targets`.
4. Avoid giant `.ino` files. Prefer bounded components with host-testable protocol and state logic.
5. Version every over-the-air protocol and defensively reject malformed or incompatible packets.
6. Do not hard-code credentials, group secrets, private keys, or device-specific identifiers.
7. Treat emergency functions as safety aids, not guaranteed rescue systems. Loss of GPS, radio, maps, or Display must degrade independently.
8. Record hardware model, radio region/frequency plan, firmware version, test setup, and observed result for hardware tests.
9. Keep LoRa payloads compact. Do not transport map data or high-rate vehicle telemetry over LoRa.
10. Do not use public OpenStreetMap tile servers for bulk/offline downloads. Verify provider, license, attribution, and redistribution terms before selecting a map pipeline.
11. Before implementing or materially changing any firmware target, read and apply `docs/firmware-porting-lessons.md`. Record the applicable preflight results and a reason for each skipped item; do not begin hardware execution while an applicable checklist gate is unresolved.
12. The in-tree `tools/windows-loader` is a frozen historical predecessor. Current Firmware Loader implementation and acceptance belong to the separate `Firmware-Loader` repository; its older MeshTrail tests do not accept the current Loader. Cross-repository changes require explicit scope and provenance review.
13. A successful build never authorizes a physical write. Current foundation work excludes device operations. If the maintainer later grants an exact physical procedure, retain its target/artifact/endpoint/recovery checks and sequential device-write safeguards; never reuse a consumed grant.

14. For authorized Windows serial operations, use the [documented hardware-access route](docs/HARDWARE_INTEGRATION_RUNBOOK.md#windows-serial-access-from-codex) outside AppContainer through tool approval; retain per-operation physical authorization and never reuse a consumed attempt.

15. For new MeshTrail development, use manufacturer documentation/schematics/reference drivers, published standards/public LoRa specifications and independently developed MeshTrail code; exclude Meshtastic and MeshCore source, architecture and implementation patterns, and treat third-party libraries only as actually used dependencies with preserved licenses/attribution, not implementation starting points.

## Validation expectations

- Protocol/state logic: deterministic host tests where practical.
- Firmware: build every affected target and record toolchain/board configuration.
- Radio work: test with at least two physical nodes and report packet counts, loss, duplicates, latency, range context, and configuration.
- Hardware compatibility: use `candidate`, `experimented`, or `validated` labels; never infer compatibility from specifications alone.

## Documentation roles

Keep the entry documents useful as stable starting points. Do not prepend dated
OT task reports to the README, architecture, project status, or backlog.

- `README.md`: a concise project introduction and navigation, at most 120 lines.
- `docs/ARCHITECTURE.md`: current system boundaries, responsibilities, and links
  to accepted architecture decisions; not an implementation diary.
- `docs/PROJECT_STATUS.md`: the current evidence-backed capability, blockers,
  and exact next acceptance gate; replace stale summaries instead of stacking them.
- `tasks/BACKLOG.md`: actionable work and acceptance gates. Use OT identifiers in
  task tables or body text, without dated report sections or OT report headings.
- `docs/progress/`: new task records, one file per record, so parallel pull
  requests never edit the same file. Add your task's record as a new file
  `docs/progress/<YYYY-MM-DD>-OT-<nnnn>.md` (add `-<word>` for a second record
  the same day). It starts with one `### OT-nnnn Description` heading, then the
  body; the date comes from the file name. A new task registers itself there with
  a line `Registers: OT-nnnn — <scope>` instead of a row in `tasks/BACKLOG.md`.
  Don't edit `docs/PROGRESS_LOG.md`, `docs/PROJECT_STATUS.md` or `tasks/BACKLOG.md`
  unless the status or backlog itself changes. See [docs/progress/README.md](docs/progress/README.md).
- `docs/PROGRESS_LOG.md`: the archive of task history. `tools/fold_progress.py`
  moves older records from `docs/progress/` into it, in a pull request of its own.
  It has one `## YYYY-MM-DD` heading per day, newest first, and individual
  `### OT-123 Description` entries underneath; no repeated dates or range
  headings. Preserve historical facts, ordering, and evidence links.
  Use the registered backlog ID whose scope actually covers the work. Register
  distinct work before logging it; never repurpose a closed task as a general
  umbrella. Updates within the same task may reuse its ID. Preserve immutable
  evidence identifiers when correcting a progress heading.
- `docs/decisions/`: durable decisions that constrain future work.
- `docs/testing/` and `tests/hardware/`: detailed validation and hardware evidence.
- `docs/V1_PROGRESS.json`: the sole weighted V1 completion record.
- `docs/v1-progress.json`: the published V1 summary the website reads: a date, the overall percentage and one percentage each for Firmware, Firmware Loader and Android app. Keep exactly that shape and those three names; the website refuses anything else.

Update only records whose role and current facts are affected. Put the dated
result in a `docs/progress/` record and link to detailed evidence rather than copying
that result across the entry documents. Existing earlier historical progress
headings remain archival; individual OT headings are enforced from 2026-09-08.

This repository is public. Write its records in the maintainer's own voice, first
person singular ("I accepted revision 2", "my go-ahead"), or neutrally. Do not
record who directed or assigned the work: no third-person notes on the owner's or
maintainer's instructions, approvals, choices or deferrals ("the owner accepted",
"owner-deferred"), no notes on which AI tool was asked to do what, no private
workspace paths or references to the maintainer's private records, and no links to
private task systems. Those stay in the maintainer's private records. Technical uses
of "owner" (the device or phone owner role, code or component ownership) are
unaffected.

Run `python tools/check_repository_docs.py --base-ref <relevant-base-revision>` and
`python tests/host/repository_docs_tests.py` after documentation changes. The
checker covers curated roles/progress headings and the current V1 reading paths,
including Markdown anchors, exact filename case and identities derived from the
selected diagnostic progress entry/current handoff. It rejects known stale
permissions, blanket absence claims and temporary PR-next-step instructions.
The base comparison also checks development/evidence closeout records; omission of
`--base-ref` performs structural checks only. Dates alone do not establish freshness. Retained evidence/history is not rewritten
to satisfy current-overview rules; these checks do not prove evidence truth,
privacy completeness, source reproducibility or product/device acceptance.

## Lean execution cadence

- Keep recovery increments coherent and verifiable. Larger authorized recovery work may span sessions; preserve a readable handoff rather than refusing it solely for duration. The October 23 bounded recovery acceptance and remaining OT-0340 exceptions are historical context; the current working contract in CONTRIBUTING controls execution.
- Reuse a previously validated implementation, build, test, and publication path when its boundary and prerequisites have not changed. If it fails, diagnose the concrete conflict before abandoning the proven path.
- Run focused validation while implementing and one complete affected matrix at the final gate. Do not repeatedly run the full matrix after every small edit.
- Update affected project records for each accepted increment. Website synchronization and deployment require their own scope; documentation work does not impose a task-count publication cadence or authorize either operation.
- Time-box unexpected failures to a focused evidence-gathering pass. If the correction is a separate capability or materially expands the task, record it and split it into the next bounded increment.
- Do not create redundant backups, recovery copies, or duplicate evidence solely for preservation. Retain only artifacts required for deterministic validation, recovery, publication, or an accepted contract.

## Completion and publication gate

- Follow the portable human-readable working contract in [CONTRIBUTING.md](CONTRIBUTING.md#working-contract); the six-section ceremony is retired. On the maintainer's recovery machine, local parent routing selects the approved firmware/Android checkout; it is not a prerequisite for other clones. Verify the actual checkout before acting. GitHub Projects owns current task scope, status, priority and dependencies; repository records own engineering evidence. Legacy trackers, hosted-checklist approval and historical checkout paths are not execution prerequisites.
- Once a MeshTrail task is implemented and validated, update the affected repository records only within the accepted scope. Commit, push, open a PR, merge and verify remote main only when the corresponding operation is authorized. The maintainer's standing decisions authorize, without asking each time: pushing topic branches and opening PRs for work the session has reviewed (D-156), and merging a PR that is reviewed, has every check passing on its current head, is up to date with its base with no conflicts, and whose merge publishes or deploys nothing (D-236). Device sessions, signing keys and credentials, merges that publish or deploy, releases and store uploads still need the maintainer's go-ahead each time. These decisions are kept in the maintainer's private records; where this file and those records disagree, the records win. Never push directly to `main`. Use a topic branch and require all configured required checks before an authorized merge. Do not bypass branch protection or disable documentation checks.
- If accepted evidence changes public project status or V1 progress, identify the corresponding website synchronization. Perform its validation, publication, deployment and live verification only when those operations are explicitly in scope; otherwise report the pending website work.
- If no public website status changed, say so explicitly in the completion report. If any required push, synchronization, deployment, or verification is blocked, report `implementation complete; publication pending` and identify the remaining step.
- Do not bundle unrelated or unvalidated dirty-worktree changes merely to satisfy this gate, and never publish private or unsafe material.

## V1 progress completion gate

- `docs/V1_PROGRESS.json` is the canonical MeshTrail V1 progress record, with separate historical standalone and Companion tracks. Do not maintain a separate percentage in the README, firmware, or website source. A dated score is not a fresh readiness measurement; documentation alone changes no score.
- Before calling any task complete, compare its accepted evidence with every affected V1 milestone. Planning, code volume, or an unvalidated implementation does not increase completion.
- When evidence changes a milestone, update its completion, evidence references, next gate, and `as_of` date; append a dated `change_log` entry with the newly calculated weighted overall. Never rewrite prior history.
- Milestone weights must remain positive and total exactly 100. A regression or newly discovered blocker may lower completion and must be recorded just like an increase.
- The public website projection is generated separately from this canonical record. After changing it, run the Limited Underground website's V1 sync/check flow and publish the result when website publication is in scope. If publication is not authorized or available, report the pending website synchronization explicitly.
