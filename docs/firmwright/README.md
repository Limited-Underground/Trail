# Firmwright: firmware build records

Firmwright documents a firmware port from the first line of code until the
owner is satisfied with the result, so that every problem is linked to the work
that caused it and every lesson reaches the next device before it becomes a
problem there (Portfolio decisions D-248, D-250, D-251, D-252).

The records are plain Markdown in this repository. Firmwright is the set of
templates and rules in this folder now; later phases add Claude Code hooks that
capture builds and flashes (phase 2) and a linker and checker that runs on
every pull request (phase 3). Tracking issue: #370. First device: the Seeed
Wio Tracker L1 Pro port (#344).

## Contents

| Path | What it is |
|---|---|
| [README.md](README.md) | This page: the record set, the ID scheme, the reference format and where each record lives. |
| [LESSONS.md](LESSONS.md) | Every lesson, L-01 onward: the lessons' only home (D-253). |
| [templates/](templates/) | One template per record type. Copy, never edit in place. |
| [devices/wio-tracker-l1-pro/](devices/wio-tracker-l1-pro/) | The Wio Tracker L1 Pro records: [journal](devices/wio-tracker-l1-pro/JOURNAL.md), [pre-mortem](devices/wio-tracker-l1-pro/PREMORTEM.md), [pin map](devices/wio-tracker-l1-pro/PINMAP.md). |

## The record set

Numbers are the record numbers of the Wio firmware record proposal
(Portfolio `playbooks/WIO-FIRMWARE-RECORD.md`). Phase 1 covers records 1, 2,
5, 6, 8, 9 and 11.

| # | Record | Template | Device file |
|---|---|---|---|
| 1 | Engineering journal: one entry per session, append-only | [journal-entry.md](templates/journal-entry.md) | `JOURNAL.md` |
| 2 | Problems, pin map and measurements (the detailed part of the device record) | [problem-row.md](templates/problem-row.md), [pin-map-row.md](templates/pin-map-row.md), [measurement.md](templates/measurement.md) | `PROBLEMS.md`, `PINMAP.md`, `MEASUREMENTS.md` |
| 5 | Pre-mortem: what could go wrong, before the first new code | [premortem-row.md](templates/premortem-row.md) | `PREMORTEM.md` |
| 6 | Stage test plan and the fixed smoke test | [stage-test-plan.md](templates/stage-test-plan.md) | `TESTS.md` |
| 8 | Commit trailers and PR links | [commit-trailers.md](templates/commit-trailers.md) | in Git history |
| 9 | Stage-exit review | [stage-exit-review.md](templates/stage-exit-review.md) | a journal entry |
| 11 | Release record | [release-record.md](templates/release-record.md) | `RELEASE-<version>.md` |
| — | Lesson | [lesson.md](templates/lesson.md) | [LESSONS.md](LESSONS.md) |

A device file is created the first time it has content; an empty file is not
created ahead of time.

## IDs

Every record has a stable ID. An ID is never reused or renumbered; a record
that turns out wrong is corrected by a new record that says what it corrects.
Numbers are zero-padded to the width shown and may grow past it (W-1000 follows
W-999).

| ID | Record | Scope | Where it is defined |
|---|---|---|---|
| `W-nnn` | Journal entry | per device | the device's `JOURNAL.md`, heading `## W-001: <title>` |
| `I-nnn` | Problem | workspace | the existing Portfolio issue number (`Portfolio/ISSUES.md`). A device's `PROBLEMS.md` row uses the same number. |
| `L-nn` | Lesson | workspace | [LESSONS.md](LESSONS.md), heading `## L-01: <title>`. L-01 to L-26 are the former lessons 1 to 26 of the device playbook (Portfolio `playbooks/DEVICE.md`), moved here by D-253; new lessons continue from L-27. |
| `R-nn` | Pre-mortem risk | per device | the device's `PREMORTEM.md`, first table column |
| `M-nn` | Measurement | per device | the device's `MEASUREMENTS.md`, first table column |
| `T-nn` | Test step | per device | the device's `TESTS.md`, first table column. T-01 to T-06 are always the fixed smoke test. |
| `D-nnn` | Owner decision | workspace | `Portfolio/DECISIONS.md` |
| `ADR-nnnn` | Architecture decision record | repository | `docs/decisions/nnnn-*.md` in this repository (ADR-0108 is `docs/decisions/0108-…`) |

Pins are not numbered: a pin map row is identified by its schematic net name
(for example `LoRa_RST`), which is already unique on a board.

A per-device ID is written alone inside that device's files (`W-001`). From
anywhere else, prefix the device folder: `wio-tracker-l1-pro/W-001`.

### Pattern

The linker (phase 3) finds IDs with one regular expression:

```text
\b(W-\d{3,}|I-\d{3,}|L-\d{2,}|R-\d{2,}|M-\d{2,}|T-\d{2,}|D-\d{3,}|ADR-\d{4,})\b
```

## References

A link between records is written as a **relation**, a colon, and one or more
IDs separated by commas:

```text
caused-by: W-003
lesson: L-07, L-27
source: L-24, I-165
pin: LoRa_RST
```

The same form works on a field line (`- caused-by: W-003`), inside a table
cell and in running text. A bare ID in prose (`see W-003`) is only a mention;
the linker lists it but does not treat it as a typed link.

| Relation | Meaning | Takes |
|---|---|---|
| `caused-by` | This problem or result came from that earlier work. Also add the reverse `causes:` line to the earlier record (D-248). | W, I, ADR, commit |
| `causes` | Back-reference written later on the earlier record: this work caused that problem. In a journal entry it goes in the entry's `Later findings` section as a dated line (`- 2026-12-20 causes: I-230`); that section is the only part of an earlier entry that may be added to. | I |
| `fixed-by` | The problem was fixed by that work. | W, commit, PR |
| `lesson` | The lesson this record applies, creates or strengthens. | L |
| `source` | Where a pre-mortem risk or lesson came from. | L, I, W, D |
| `risk` | The pre-mortem risk this record addresses or found realised. | R |
| `test` | The test step that checks this. | T |
| `measurement` | The measurement this record relies on. | M |
| `pin` | The pin map row this record verifies or changes. | net name |
| `decision` | The owner decision or ADR this follows. | D, ADR |
| `corrects` | This journal entry corrects that earlier one (the earlier one is never edited). | W |
| `issue`, `pr` | GitHub issue or pull request in this repository. | `#nnn` |
| `commit` | Git commit. | 7 to 40 hex digits |

Text inside code (fenced blocks such as the templates, and `inline code`) is ignored by the
linker. Rules the phase 3 checker will enforce:

- every typed reference names an ID that exists (I-nnn and D-nnn only when the
  Portfolio is present, since it is not in this repository: in CI they are
  checked for form only);
- every `caused-by` has a matching `causes` on the earlier record;
- every required field of a record is present and not empty.

## Record format: why headings and field lists, not YAML

Two shapes cover every record:

1. **Entries** (journal entries, stage-exit reviews, lessons, release
   records): a level-2 heading `## <ID>: <title>`, then a list of
   `- key: value` field lines with no blank line between them, then free
   sections under level-3 headings.
2. **Rows** (problems, pre-mortem risks, pin map, measurements, test steps): a
   Markdown table with a fixed header; the first column is the ID (or the net
   name for pins).

YAML front matter was not used because:

- the journal holds many entries in one append-only file, and front matter
  allows one block per file. One file per entry would recreate the
  thousand-file archive that made the Heltec V4 history hard to use;
- YAML has silent type traps (`no` reads as false, `2026-12-03` becomes a date,
  an unquoted colon breaks a value), while a field line is always a plain string;
- a field line is read by one regular expression, `^- ([a-z][a-z-]*): (.*)$`,
  and renders as a readable list on GitHub without any plugin.

A value that is not known is written `unknown`, never left out or guessed. A
value that does not apply is written `none` with the reason.

## Where the records live

| Record | Home | Why |
|---|---|---|
| Journal, problems in detail, pre-mortem, pin map, measurements, test plans, stage-exit reviews, release records | Here, `docs/firmwright/devices/<device>/` | They change with the code, are reviewed in the same pull request, and the phase 3 checker can read them. |
| Device record summary: model, revision, installed firmware, restore method, current stage, one log line per session, one line per problem | Portfolio `devices/<DEVICE>.md` (the owner's workbook) | The owner reads it; it links here for detail. Nothing detailed is copied into it. |
| Lessons, full text | Here, [LESSONS.md](LESSONS.md) (D-253) | Every device needs them and the checker reads them; the Portfolio device playbook links here. |
| Issue list, owner decisions | Portfolio `ISSUES.md`, `DECISIONS.md` | Workspace-wide records. Referenced here by ID only. |

Each fact has one home. When a detailed record exists here, the workbook keeps
a one-line summary and a link to it, not a second copy.
