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
| [devices/wio-tracker-l1-pro/](devices/wio-tracker-l1-pro/) | The Wio Tracker L1 Pro records: [journal](devices/wio-tracker-l1-pro/JOURNAL.md), [pre-mortem](devices/wio-tracker-l1-pro/PREMORTEM.md), [pin map](devices/wio-tracker-l1-pro/PINMAP.md), [problems](devices/wio-tracker-l1-pro/PROBLEMS.md). |
| [devices/heltec-v4.3/](devices/heltec-v4.3/) | The Heltec WiFi LoRa 32 V4.3 records (board C, #385): [journal](devices/heltec-v4.3/JOURNAL.md), [pre-mortem](devices/heltec-v4.3/PREMORTEM.md), [pin map](devices/heltec-v4.3/PINMAP.md). |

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

The linker ([Checker](#checker)) finds IDs with one regular expression:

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
| `caused-by` | This problem or result came from that earlier work. Also add the reverse `causes:` line to the earlier record (D-248). Written only on a journal entry, a problem row or a lesson; a risk, measurement, pin or test row links its problem instead (for a risk, status `happened (I-nnn)`). | W, I, ADR, commit |
| `causes` | Back-reference written later on the earlier record: this work caused that problem. In a journal entry it goes in the entry's `Later findings` section as a dated line (`- 2026-12-20 causes: I-230`); that section is the only part of an earlier entry that may be added to. | I (or W or L, when the later record is a journal entry or lesson with no problem number) |
| `fixed-by` | The problem was fixed by that work. | W, commit, PR |
| `lesson` | The lesson this record applies, creates or strengthens. | L |
| `source` | Where a pre-mortem risk or lesson came from. | L, I, W, D |
| `risk` | The pre-mortem risk this record addresses or found realised. | R |
| `test` | The test step that checks this. | T |
| `measurement` | The measurement this record relies on. | M |
| `pin` | The pin map row this record verifies or changes. | net name |
| `decision` | The owner decision or ADR this follows. | D, ADR |
| `corrects` | This journal entry corrects that earlier one (the earlier one is never edited). Only on a journal entry. | W |
| `issue`, `pr` | GitHub issue or pull request in this repository. | `#nnn` |
| `commit` | Git commit. | 7 to 40 hex digits |

Four journal and record fields also hold typed IDs: `refs` (any ID, or free
text such as an old `OT-` task number), `journal` (W), `risks-covered` (R) and
`commits` (commit hashes). In a `source` or `refs` value, an item that is not
an ID (`OT-168 review`) is kept as text; in every other relation it is an
error.

Text inside code (fenced blocks such as the templates, indented code, and
`inline code`) is ignored by the linker, and so are this README and
`templates/`. Rules the checker enforces on every pull request:

- every typed reference names an ID that exists (I-nnn and D-nnn only when the
  Portfolio is present, since it is not in this repository: in CI they are
  checked for form only), and of a kind its relation takes (the table above).
  A bare ID in prose is a mention and is not checked;
- `caused-by` is written only on a journal entry, a problem row or a lesson,
  and every `caused-by` that names a record here has a matching `causes` on the
  earlier record (D-248). The `causes` names the later record, or a problem
  (I-nnn) the later record references. In a journal entry `causes` sits only
  in `Later findings`. The other way round, a `causes` that names a record
  here needs that record's `caused-by`;
- every required field of a record is present and not empty (`unknown` and
  `none (<reason>)` count as values; template placeholders such as `W-nnn` or
  `YYYY-MM-DD` do not). Required: journal entry `date`, `stage`, `author`,
  `hardware`, `go-ahead`, `commits`; lesson `device`, `source`, and `date` or
  `playbook`; release record all fields; stage test plan `stage`, `image`,
  `written`, `risks-covered`; table rows every column except a problem's
  `Links`, a pin's `Notes` and a test step's `Result` and `Run record`;
- IDs are unique (per device for W, R, M, T and pins; workspace-wide for L and
  problem rows) and never removed, so never reused: an ID that existed at the
  pull request base must still exist;
- journals are append-only: compared with the pull request base, an earlier
  W-entry may change only by new dated lines (`- YYYY-MM-DD ...`) at the end
  of its `Later findings`; entries are not moved, removed or inserted before
  existing ones, and W numbers increase down the file;
- a per-device ID used outside its device folder carries the device prefix
  (`wio-tracker-l1-pro/W-001`), in typed references and mentions alike;
- a pre-mortem risk marked `happened` names its problem: `happened (I-nnn)`,
  optionally followed by a note (`happened (I-216; W-001: ...)`);
- on a pull request (`--history`, which needs `--base`): every commit hash the
  change newly names (`commits`, `commit`, `fixed-by`, `caused-by`) is in the
  repository's history (a shallow checkout is an error). Hashes already at the
  base are not checked again: append-only entries may name commits that were
  squashed away or never pushed. Also the trailers of every commit since the base
  ([commit-trailers.md](templates/commit-trailers.md)): a commit that changes
  Wio firmware (`firmware/targets/wio_tracker_l1_*`) or Wio records has
  `Wio-Stage:` with a stage from 1 to 8 (required for commits from 2026-12-16;
  earlier commits predate the check), and no other commit has it; `Journal:`
  names an entry in the journal of the device folder the commit changes (with
  a device prefix when it changes several), and for the Wio its stage matches
  `Wio-Stage:`; `Refs:` holds IDs that resolve like typed references. A trailer
  is fixed by amending the commit message on the topic branch. A commit that
  changes a device's firmware target (the `paths` in the hooks' `config.json`)
  also counts as changing that device's folder here;
- on a pull request (`--history`), every change is journaled (I-283, I-227): if
  a commit from 2026-12-21 on changes the files of a device that keeps a journal
  (its `paths` in `.claude/hooks/firmwright/config.json`, or its records folder,
  the journal itself excepted), the pull request adds a new W-nnn entry to that
  device's journal, or the changing commit names an existing entry with
  `Journal: W-nnn` (rule `journal-missing`). This is the same rule the Stop hook
  applies in a session opened in Trail, so device work done from a session
  started elsewhere (the workspace folder, Codex, a person) is caught at review.

The checker also keeps the LESSONS.md index equal to its entries, table headers
equal to the templates, pre-mortem severity and status words, pin status words,
and a run record (`W-nnn, T-nn`) on every pin marked `Verified on hardware`.

## Checker

`tools/firmwright/fwr.py` (Python 3, standard library only) is the linker and
the checker. From the repository root:

```text
python tools/firmwright/fwr.py check
python tools/firmwright/fwr.py check --base origin/main --portfolio C:\Projects\LimitedUnderground\Portfolio
python tools/firmwright/fwr.py graph --out D:\LimitedUnderground\Build\firmwright\graph.json
```

- `check` prints each problem as `file:line: [rule] what is wrong. Fix: how`
  and exits 1 if there is any. `--base <rev>` adds the append-only and
  removed-ID checks against that revision (in CI, the pull request base).
  `--history` (with `--base`) adds the commit-hash, commit-trailer and
  journaled-change checks.
  CI passes it on pull requests only, because a squash merge drops the branch
  commits and their trailers, so a push to `main` cannot be checked that way.
  `--portfolio <folder>` checks I- and D- numbers against `ISSUES.md` and
  `DECISIONS.md` in full; without it they are checked for form only.
  `--graph-out <file>` also writes the graph.
- `graph` writes the record graph as JSON for the phase 4 viewer and exits 0.
  Default output: `D:\LimitedUnderground\Build\firmwright\graph.json` on the
  workspace PC, otherwise the system temp folder (`$RUNNER_TEMP` in CI). The
  JSON (`"schema": "firmwright-graph/1"`) has `nodes` (id, kind, device,
  title, file, line, fields, external), `edges` (from, to, relation, typed,
  file, line, text) and `errors`; the full description is at the top of
  `fwr.py`.
- CI: the "Repository documentation" check (`.github/workflows/documentation.yml`)
  runs the checker's tests and `check --base <PR base>` on every pull request.
  Host tests: `tests/host/firmwright_tests.py`, also in `tools/Test-Host.ps1`.

Run `check` with `--base origin/main --portfolio …` before pushing a record
change; CI cannot see the Portfolio.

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

## Capture and enforcement

Phase 2 (D-252). Claude Code hooks in this repository capture builds and
flashes and enforce the records, so that the record does not depend on anyone
remembering. They run in every Claude Code session opened in this repository
(or a worktree of it). Files:

| Path | What it is |
|---|---|
| `.claude/settings.json` | Wires the hooks to Claude Code events and denies Claude edits to the hooks, the settings and the go-ahead folder. |
| `.claude/hooks/firmwright/fwr_hook.py` | All the hooks: one Python script (standard library only), called as `fwr_hook.py <event>`. |
| `.claude/hooks/firmwright/config.json` | Devices (ID, command hints, file paths, journal, transcript folder) and the folders below. |
| `.claude/hooks/firmwright/New-GoAhead.ps1` | The owner's tool for recording a flash go-ahead. Only the owner runs it. |
| `tests/host/firmwright_hooks_tests.py` | Pass and block cases for every hook, run by `tools/Test-Host.ps1` (Python shard). |

### What each hook does

| Event | Hook | Result |
|---|---|---|
| SessionStart, and the first tool call in any other checkout | Baseline | For each checkout or worktree the session works in: each device's last journal entry number, the length of the Git `HEAD` reflog and a hash of the device files' uncommitted state. |
| PreToolUse (Bash, PowerShell) | **Flash gate** | Refuses any flash or bootloader command unless the owner's go-ahead for this session and device is recorded (D-255). Build-only commands pass. Fails closed. |
| PreToolUse (all) | Guard | Refuses Claude's writes to the go-ahead folder, to `.claude/hooks/**` and to `.claude/settings*.json` (the target path is resolved first, so `..` and links do not get round it); refuses a script whose content writes to the go-ahead folder or runs `New-GoAhead`; refuses any shell command that is not read-only and names the go-ahead, `New-Go…` or the hook files, including inside a heredoc or here-string fed to `bash`, `python`, `pwsh` and the like. Claude may list and read them, and run the host tests that name them. Files under `tests/` may mention them. |
| PostToolUse, PostToolUseFailure (Bash, PowerShell) | **Evidence log** | Appends one JSON line per build, flash or bootloader command, including failed ones, to `evidence/<device>.jsonl`. |
| PostToolUse (Write, Edit) | Device file changes | Notes edits to a device's target or record files, in whichever checkout or worktree they are made. |
| Stop | **Journal gate** | A session that built or flashed for a device, or changed its files (by an edit, by one of its own shell commands, or in a commit made in this session), cannot stop until that device's `JOURNAL.md` in the same checkout or worktree has a new `W-nnn` entry with the required fields. A change that appeared without any of this session's tool calls (a parallel session, another process, a stash) only gives the owner a warning. Respects `stop_hook_active`: the second stop is let through with a warning to the owner and is recorded, so it cannot loop. |
| PreCompact | Notes | Saves a copy of the transcript and a notes file (devices touched, build and flash commands so far, the last messages) to `sessions/<session>/`. |
| SessionEnd | Transcript archive | Copies the full transcript (and its subagent transcripts) of a session that touched a device to that device's transcript folder: for the Wio, `D:\LimitedUnderground\Backup\TRL-WIO\transcripts\`. |

`.claude/settings.json` also denies Claude's file tools (`Edit` rules, which
cover Write and NotebookEdit) on the go-ahead folder, `.claude/hooks/**` and
the settings files, in this checkout and in the worktrees under
`D:\LimitedUnderground\Build\worktrees\`.

The journal gate applies to devices with a `journal` in `config.json` (now
the Wio Tracker L1 Pro: `firmware/targets/wio_tracker_l1_*` and
`docs/firmwright/devices/wio-tracker-l1-pro/`; and the Heltec V4.3:
`firmware/targets/heltec_v43_*` and `docs/firmwright/devices/heltec-v4.3/`;
the journal file itself does not count as a change). Other devices, such as
the Heltec V4 (V4.2 boards A and B), are logged but not gated. A command is
assigned to a device by the first matching hint in `config.json`
(`wio_tracker`, `heltec_v43` / `heltec-v4.3`, then `heltec`), so the V4.3
entry sits before the V4 one; a command with no hint (for example a plain
`esptool read-flash` with no board in its file names) is logged as
`unassigned`.

**Worktrees.** Work happens in worktrees under
`D:\LimitedUnderground\Build\worktrees\` (AGENTS.md), while Claude Code's
project folder stays the main checkout. So the hooks find the checkout from
the file being edited, or from the command (`cd`/`Set-Location` targets, `-C`,
`-d`, absolute paths, then the session's folder): whichever Git checkout
holding `docs/firmwright/` contains it. The baseline, the Git checks and the
journal read at Stop are all for that checkout.

**Only this session's commits count.** Commits are read from the checkout's
`HEAD` reflog entries added after the baseline, and only `commit` and
`cherry-pick` entries count, so a `git pull`, fetch, merge or checkout that
brings in other people's Wio changes does not block Stop.

**Only this session's shell changes count.** Before each shell command that
is not read-only, the hook takes a hash of the journaled devices' uncommitted
files in that command's checkout, and again after it. A difference across the
command is this session's change. A difference that shows up only between the
baseline and Stop is not blamed on the session: Stop shows a warning and does
not block, so Claude is never pushed to write a journal entry for work it did
not do. This costs about 0.05 s more on such commands.

### Which commands count

**The hooks guard against accidents. They are not a security boundary.**
They stop a device command run by mistake without the owner's go-ahead, and
plain attempts to write a go-ahead or change the hooks. A command made to get
past them on purpose can. Known ways through, as of this version: a shell
write after `cd .claude`; a file name built up in pieces
(`'New'+'-Go'+'Ahead.ps1'`); `python -c "import esptool…"`;
`pwsh -EncodedCommand`; a git alias. So D-255's rule that Claude never
creates a go-ahead is enforced for the Write and Edit tools and for ordinary
commands, not against deliberate disguise.

Before a command is classified, a heredoc or here-string body is dropped only
when it feeds text to a message command (`git`, `gh`, `cat` or `tee` into a
file, `Set-Content`, `Out-File`, `echo`, `Write-Host`, or a here-string put in
a `$variable`). A body fed to anything else (`bash`, `sh`, `python`, `pwsh
-Command`, `Invoke-Expression`, `node`, `cat <<EOF | bash` and so on) is
checked line by line as commands. Message commands (`git`, `gh`, `echo`,
`printf`, `Write-Host`, `Write-Output`, `Set-Content`, `Out-File`, `tee`, and
the search commands `rg`, `grep`, `Select-String`, `findstr`) lose their
arguments, so a commit message, a PR body or a search for `write_flash` is
never a command. A known tool counts only where a command starts: at the
beginning, after a separator, after `bash -c "`, `cmd /c`, `-Command`,
`-File`, `--`, `&` or `Start-Process`, or after a prefix such as `FOO=1`,
`env`, `timeout 60`, `timeout -s KILL 60`, `nohup`, `xargs`, `sudo`; through
`python`/`py` (any flags, `-m`) or a path, also a quoted path with spaces
(`& 'C:\Program Files\Nordic\nrfutil.exe'`).

| Kind | Commands |
|---|---|
| Build | `pio run` / `platformio run` without an upload target; `arduino-cli compile`; `idf.py build` (and `all`, `app`, `bootloader`, `size`, `reconfigure`, `set-target`, `clean`, `uf2`); `tools/Build-*.ps1`; `esptool merge_bin` / `elf2image`; `nrfutil pkg generate`; `adafruit-nrfutil dfu genpkg`; `uf2conv -c` |
| Flash or bootloader | `pio run -t upload` / `-tupload` (and `program`, `fuses`, `bootloader`, `erase`); any `idf.py …flash`, `erase-*`, `efuse-*`; any `esptool` device command (including `read_flash` and `chip_id`); `espefuse`; `nrfutil dfu` / `device` / `program` / `recover`; `adafruit-nrfutil` or `python -m nordicsemi` `dfu …`; `nrfjprog`; `arduino-cli upload` (or `compile --upload`); `picotool load` and its other device commands; `uf2conv` without `-c`; **any copy or move command with a `.uf2` file in it** (`Copy-Item`, `cp`, `xcopy`, `robocopy`, `mv`, `Move-Item`, …), whatever the destination; a 1200-baud touch (`mode COMn BAUD=1200`, `--touch 1200`, `stty … 1200`, a `SerialPort` opened at 1200) |
| Flash, by the backstop | Even from a tool not listed: `write_flash`, `erase_flash`, `erase_region`, `write_mem`, `burn_efuse`, `bootloader-flash`, `app-flash`, `dfu-flash`, `dfu-util`, `dfu serial`/`usb-serial`/`ble`, an `upload` target, or a `.uf2` with a copy verb, anywhere outside quoted text |

A command with both is treated as a flash. Scripts that flash through
their own code without any of these words (for example older
`tools/ot1*_runner.py` bench runners) are not recognised; add a regular
expression to `extra_flash_patterns` in `config.json` before using one.

### Files outside Git

Nothing the hooks write is in this repository. Default state root:
`D:\LimitedUnderground\Build\firmwright\`, changed with `state_root` in
`config.json` or the `FIRMWRIGHT_STATE_ROOT` environment variable; a whole
other config file can be named with `FIRMWRIGHT_CONFIG`. These variables are
read from Claude Code's own environment when it starts, which a tool call
cannot change.

| Folder | Contents |
|---|---|
| `evidence\<device>.jsonl` | The evidence log. One line per command: `time`, `session`, `device`, `kind` (`build` or `flash`), `tool`, `command` (secrets redacted, below), `cwd`, `repo` (the checkout), `result` (`ok`, `exit N`, `interrupted`, `failed`), `exit_code`, `output_sha256` and `output_bytes` of the command's output, `tool_use_id`, `duration_ms`, and for a flash the `go_ahead` file used. |
| `go-ahead\` | Owner go-ahead files (below). |
| `state\<session>.jsonl` | Each session's hook events, which the journal gate reads. |
| `sessions\<session>\` | Pre-compaction notes and transcript copies. |

Before a command is written anywhere it is redacted: `--password`,
`--token`, `--secret`, `--api-key` values; `NAME=value`, `$env:NAME = value`,
`export NAME=…`, `set NAME=…` and `-DNAME=…` where the name contains `PASS`,
`PWD`, `TOKEN`, `SECRET`, `KEY`, `AUTH`, `CREDENTIAL` or `PSK` (mesh pre-shared keys), and `--psk`/`--key` values; `Authorization:`
headers and `Bearer`/`Basic`/`token` values. Transcript copies are not
redacted: they are Claude Code's own files, kept outside Git.

A Bash command that succeeds has no exit code in Claude Code's hook input, so
it is logged as `ok` with `exit_code` 0; a failed command comes through
PostToolUseFailure and its exit code is read from the error text
(`Exit code N`).

### Flash go-ahead file

The owner approved this format and process on 2026-12-03 (Portfolio D-255).
A device session needs the owner present and the owner's go-ahead for that
session (AGENTS.md). When the flash gate refuses a command, its message gives
the session ID and the command for the owner to run in their own terminal
(a normal PowerShell window, not a Claude tool):

```powershell
pwsh -File .claude\hooks\firmwright\New-GoAhead.ps1 -Device wio-tracker-l1-pro -Session <session ID>
```

It asks for the owner's words and writes
`<state root>\go-ahead\<YYYY-MM-DD>-<device>-<first 8 characters of the session>.md`:

```markdown
# Firmwright go-ahead

- device: wio-tracker-l1-pro
- session: <full session ID>
- owner-words: Go ahead and flash the Wio on COM7
- recorded: 2026-12-10T14:05:00+01:00
- expires: 2026-12-11T02:05:00+01:00
- scope: flash, bootloader
- recorded-by: owner, New-GoAhead.ps1 run by hand on <computer>
```

The gate accepts a file only if `device`, `session`, `owner-words`,
`recorded` and `expires` are all present, `session` is the current session,
`device` is the command's device (or `any`), it has not expired (12 hours by
default, 24 at most) and `scope` includes flash. The journal entry quotes the
same words in its `go-ahead` field.

What stops Claude from recording a go-ahead itself: the guard and the
`permissions.deny` rules above, and `New-GoAhead.ps1` refusing to run inside a
Claude Code tool shell or without an interactive console. Like the flash
gate, these stop mistakes and plain attempts, not deliberate disguise (see
"Which commands count" for the known ways through).

### Changing the hooks

Because the guard and the deny rules stop a Claude session in this repository
from editing `.claude/hooks/**` and `.claude/settings*.json`, a change to the
hooks is made by a person, or by a Claude session started outside this
repository (for example from the workspace folder, which does not load these
hooks), on a topic branch, and merged after review in a pull request. The
tests in `tests/host/firmwright_hooks_tests.py` run on every pull request.

### Failure behaviour and speed

- Every hook fails open: if the script itself fails, the action goes ahead and
  Claude Code shows a `Firmwright hook` warning.
- The flash gate fails closed: if the script fails while checking a command
  that looks like a device command, the command is refused; and
  `settings.json` sets `onFailure: block` (Claude Code 2.1.295 or later), so a
  Bash or PowerShell call is refused if Python itself cannot start or the hook
  times out. Python must be on `PATH` as `python`.
- An ordinary tool call costs one Python start: about 0.12 s measured on the
  workspace PC (median), and about 0.17 s for a shell command that is not
  read-only, which also takes the before-and-after hash.
