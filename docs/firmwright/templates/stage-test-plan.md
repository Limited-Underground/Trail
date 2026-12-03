# Template: stage test plan and the fixed smoke test

Before a device playbook stage starts, its test plan lists the checks that
define "done" for that stage, in the device's `TESTS.md`. Test step IDs
(`T-nn`) are unique per device and never reused. T-01 to T-06 are always the
fixed smoke test below.

## Fixed smoke test (T-01 to T-06)

Run and record on every new image written to a unit, before any other test.
The result goes in that session's journal entry (`test: T-01` to `T-06`, each
pass, fail or not applicable). A step is "not applicable" only when the image
does not contain that feature yet (L-15); say which.

| ID | Step | Pass when |
|---|---|---|
| T-01 | Boot | The board starts and prints its boot line with build identity and firmware commit within the expected time. |
| T-02 | USB | The USB device appears with the expected ID, the serial port opens, and it reopens after a reset (L-06). |
| T-03 | Self-check | The firmware's own self-check reports pass; a failure names its code (L-09). |
| T-04 | Radio state | The radio is in the state the image claims (held in reset, idle, or receiving) and the screen or log shows the live state (L-23). No transmit unless the stage plan allows it. |
| T-05 | Bluetooth advertise | The board advertises with the agreed identity and the phone's scanner sees it (L-01). |
| T-06 | Restart | A reset or power cycle returns to T-01 cleanly, and the stack low-water mark is logged (L-07). |

## Stage test plan

```markdown
## Stage n: <stage name>

- stage: n
- image: <build identity, commit, image SHA-256>
- written: YYYY-MM-DD, before the stage started
- risks-covered: R-nn, R-nn

| ID | Check | Pass when | How | Result | Run record |
|---|---|---|---|---|---|
| T-nn | <what is checked> | <exact pass condition> | <host test, bench step, measurement> | pass / fail / not run | W-nnn |
```

Write the plan before the stage starts. Results are filled in from the journal
entries; a changed pass condition is a new row, not an edit.
