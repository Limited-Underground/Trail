# Progress records

Each task adds its record here as a new file, so pull requests running at the
same time never edit the same file and never conflict over the log.

- Name: `<YYYY-MM-DD>-OT-<nnnn>.md`, for example `2026-12-21-OT-0549.md`. For a
  second record of the same task on the same day add a word: `2026-12-21-OT-0549-fix.md`.
- Content: exactly the entry you would have added to
  [PROGRESS_LOG.md](../PROGRESS_LOG.md). The file starts with one
  `### OT-nnnn Description` heading, then the body. No date heading: the date
  comes from the file name. Links are relative to this folder (`../testing/...`).
- A new task registers itself on a line of its own in the body:
  `Registers: OT-nnnn — <scope>`. That replaces a new row in
  [tasks/BACKLOG.md](../../tasks/BACKLOG.md). An ID may be registered only once.
- Don't edit `docs/PROGRESS_LOG.md`, `docs/PROJECT_STATUS.md` or
  `tasks/BACKLOG.md` unless the status or backlog itself changes.

`python tools/check_repository_docs.py` checks these files like the log: the
name, one individual OT heading, a registered task and working links.

Now and then one pull request of its own runs
`python tools/fold_progress.py --older-than 14` (or `--all`). It moves the
records into PROGRESS_LOG.md under their date headings, newest first, fixes
their relative links, points links to a moved record at the log, and deletes
the moved files.
