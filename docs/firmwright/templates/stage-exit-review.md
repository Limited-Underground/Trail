# Template: stage-exit review

At the end of every device playbook stage, a journal entry records what went
wrong, what would have caught it earlier, and which lessons were added. The
stage is not done until this entry exists and every new lesson is registered
(D-248).

```markdown
## W-nnn: Stage n exit review

- date: YYYY-MM-DD
- stage: n
- author: <who>
- hardware: none
- go-ahead: none needed (review)
- commits: none
- refs: <every I-nnn and R-nn touched in this stage>

### Stage result

Did every test step of the stage pass? List T-nn with result and run record.

### What went wrong

For each problem in this stage: I-nnn, a few words, how long it cost.

### What would have caught it earlier

For each problem: the check, test or record that would have caught it, and the
earliest stage it could have run in. Was there a lesson or pre-mortem row that
should have caught it? If so, why did it not (`lesson: L-nn`, `risk: R-nn`)?

### Lessons

New lessons (`lesson: L-nn`, registered) and strengthened lessons, or "none".

### Pre-mortem revisited

Each R-nn whose status changed, with the new status; new risks added (R-nn).

### Records check

- [ ] Journal has an entry for every session of the stage.
- [ ] Every problem has a PROBLEMS.md row with cause, fix and links.
- [ ] Every `caused-by` has its `causes` line on the earlier record.
- [ ] Pin map rows touched in this stage have their new status and evidence.
- [ ] Measurements have instrument, conditions and firmware.
- [ ] Portfolio workbook summary and status file updated.

### Next

### Later findings
```
