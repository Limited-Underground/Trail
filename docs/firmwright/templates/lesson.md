# Template: lesson

A lesson is a prevention another device needs. It is written as soon as it is
found, not when the device is finished (D-248). If a problem repeats an
existing lesson, strengthen that lesson instead (add a dated "Strengthened"
note saying why it was missed) and keep its number.

Steps:

1. Add the lesson to Portfolio `playbooks/DEVICE.md` (until the owner decides
   the lesson text moves here, see [LESSONS.md](../LESSONS.md)).
2. Register it in [LESSONS.md](../LESSONS.md) with the next `L-nn`.
3. Link it from the problem row (`lesson: L-nn`) and from the journal entry of
   the session.
4. If it can be checked before hardware, add it to
   [firmware-porting-lessons.md](../../firmware-porting-lessons.md) and to the
   pre-mortem of every device still in progress (`source: L-nn`).

Lesson text, in the playbook:

```markdown
27. **<Rule, as an instruction> (<device>, I-nnn).** What happened, with dates
    and PR numbers. Why it was missed, if it repeats earlier work
    (caused-by: W-nnn). The prevention, written so it can be checked: a test, a
    build guard, a bench step.
```

Register row:

```markdown
| L-27 | 27 | <short title> | I-nnn |
```
