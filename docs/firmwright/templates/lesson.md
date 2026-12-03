# Template: lesson

A lesson is a prevention another device needs. It is written as soon as it is
found, not when the device is finished (D-248), in [LESSONS.md](../LESSONS.md),
the lessons' only home (D-253). If a problem repeats an existing lesson,
strengthen that lesson instead: add a dated *Strengthened* note to its text
saying what happened and why it was missed, and keep its number.

Steps:

1. Add the entry at the end of [LESSONS.md](../LESSONS.md) with the next
   `L-nn`, and a row in its index table.
2. Link it from the problem row (`lesson: L-nn`) and from the journal entry of
   the session.
3. If it can be checked before hardware, add it to
   [firmware-porting-lessons.md](../../firmware-porting-lessons.md) and to the
   pre-mortem of every device still in progress (`source: L-nn`).

Required fields: `device`, `date`, `source`. L-01 to L-26 carry `playbook:`
(their former number) instead of `date`, which was not recorded for all of them.

```markdown
## L-27: <rule, as an instruction>

- device: <device the problem happened on>
- date: YYYY-MM-DD
- source: I-nnn, W-nnn

What happened, with dates and PR numbers. Why it was missed, if it repeats
earlier work (caused-by: W-nnn). The prevention, written so it can be checked:
a test, a build guard, a bench step.
```

Index row:

```markdown
| L-27 | — | <short title> | I-nnn |
```
