# Template: pin map row

One row per board signal in the device's `PINMAP.md`. The firmware's board
header (for the Wio, `firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_board.hpp`)
holds the numbers the code uses, and a host test keeps it equal to the
schematic table; `PINMAP.md` adds what the code cannot say: how sure we are.

Status is exactly one of:

- `Verified on hardware`: a run on the physical unit showed the signal on this
  pin. `Evidence` names the journal entry and the test step (`W-nnn`, `T-nn`).
- `From schematic`: read from the named schematic and revision, not yet seen on
  the unit.
- `Unknown`: no source states it, or sources disagree.

A row moves to `Verified on hardware` only with a run record. A row whose
schematic revision differs from the unit's confirmed revision goes back to
`Unknown` until checked.

```markdown
| Net | nRF52840 pin | Arduino pin | Function | Status | Date | Evidence | Notes |
|---|---|---|---|---|---|---|---|
| LoRa_RST | P1.07 | 39 | SX1262 reset, active low | From schematic | YYYY-MM-DD | Schematic Rev v1.3 sheet 6; W-nnn | |
```

For a verified row, `Evidence` reads: `W-nnn, T-nn: <what was seen>`.
