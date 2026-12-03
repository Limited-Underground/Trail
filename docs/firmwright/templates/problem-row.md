# Template: problem row

Every problem on a device gets a row in the device's `PROBLEMS.md` when it is
seen, not when it is solved (D-248). The ID is the Portfolio issue number
(`I-nnn`), so the same problem has one number everywhere; open it in
`Portfolio/ISSUES.md` first. Update the row when the cause or fix is found; the
journal entry of that session records the change.

`Links` holds typed references (see [README](../README.md#references)):
`caused-by:` the earlier work it came from, `fixed-by:` the PR or commit,
`lesson:` the lesson it created or repeated, `risk:` the pre-mortem row it
realised. The journal entry of the session where it was seen lists it under
`refs:`.

Status values: `open`, `fixed (not verified)`, `fixed (verified on hardware)`,
`won't fix (<reason>)`.

```markdown
| ID | Date | Stage | Seen | Cause | Fix | Prevention for next device | Status | Links |
|---|---|---|---|---|---|---|---|---|
| I-nnn | YYYY-MM-DD | n | What was observed, exactly | Cause once known, or UNKNOWN | What fixed it, with PR and commit | What would have caught it earlier on any device | open | caused-by: W-nnn; lesson: L-nn; risk: R-nn; fixed-by: #nnn |
```

In the owner's workbook (`Portfolio/devices/<DEVICE>.md`) the same problem is
one line: date, ID, a few words, and a link to this row.
