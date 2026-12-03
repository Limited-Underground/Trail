# Template: journal entry

One entry per working session that changes, builds, flashes or tests a
device's firmware, appended to the end of the device's `JOURNAL.md` in the
same session. Entries are never rewritten. A mistake is corrected by a new
entry with `- corrects: W-nnn`. The only part of an earlier entry that may be
added to is its `Later findings` section, one dated line at a time
(`- 2026-12-20 causes: I-230`), when later work traces a problem back to it
(D-248).

Required fields: `date`, `stage`, `author`, `hardware`, `go-ahead`, `commits`.
Write `unknown` or `none (<reason>)` rather than leaving a field out.

Copy from the line below:

```markdown
## W-nnn: <short title of what the session did>

- date: YYYY-MM-DD
- stage: <device playbook stage 1-8>
- author: <who did the work: owner, Claude (session name), Codex (chat name)>
- hardware: none | <unit ID, port, cable or dock>
- go-ahead: none needed (no hardware) | D-nnn, or the owner's words with date and time
- commits: <short hashes, or none>
- pr: #nnn
- issue: #nnn
- refs: <I-nnn, R-nn, T-nn, ADR-nnnn this session worked on>

### Goal

What this session set out to do, in one or two sentences.

### Done

What was actually done, in order.

### Commands

The exact commands, copied, not retyped. Include the working folder and any
environment variables that matter.

    <command>

### Results

What each command or test produced: pass or fail, sizes, hashes, counts, log
file names. Failures are recorded exactly as seen (L-09).

### Dead ends

What was tried and did not work, and why it was dropped. "None" if none.

### Decisions

Choices made in this session, with who made them: `decision: D-nnn` or
`decision: ADR-nnnn` for recorded ones; owner decisions not yet recorded are
quoted and added to DECISIONS.md the same day.

### Back-references

Typed links to earlier work this session found to be connected:

- caused-by: W-nnn
- lesson: L-nn
- risk: R-nn

When a `caused-by` is written here, add `- YYYY-MM-DD causes: I-nnn` to the
earlier entry's Later findings in the same commit.

### Next

The next step, and what it waits for.

### Later findings

(Dated lines only, added later. Empty when the entry is written.)
```
