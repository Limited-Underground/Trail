# Template: pre-mortem row

The pre-mortem is written before the first new code for a device and asks:
"it is three months from now and this port went badly; what went wrong?"
Each row is seeded from earlier lessons and problems where possible, and is
revisited at every stage exit (see [stage-exit-review.md](stage-exit-review.md)).
It is a simplified design FMEA: no scoring arithmetic, one severity word.

Severity:

- `High`: could damage hardware, break a radio rule, lose keys or user data,
  or leave the unit unrecoverable.
- `Medium`: could waste a bench session or more, or ship a wrong behaviour.
- `Low`: could cost desk time only.

Status: `open`, `prevented (<how, link>)`, `happened (I-nnn)`, `retired (<why>)`.

```markdown
| ID | What could go wrong | Effect | Severity | Prevention | Detection | Check at stage | Status | Links |
|---|---|---|---|---|---|---|---|---|
| R-nn | The failure, in one sentence | What it would cost | High | What we do so it cannot happen | How we would notice early if it does | 5 | open | source: L-nn, I-nnn |
```
