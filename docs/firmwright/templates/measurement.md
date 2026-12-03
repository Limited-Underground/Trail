# Template: measurement

One row per measured value in the device's `MEASUREMENTS.md`. A number without
its conditions cannot be compared later, so every column is required; write
`unknown` where a condition was not recorded.

```markdown
| ID | Date | Quantity | Value | Instrument | Conditions | Firmware | Run record | Links |
|---|---|---|---|---|---|---|---|---|
| M-nn | YYYY-MM-DD | Sleep current, battery input | 1.23 mA | <meter model, range> | Battery 3.90 V, USB unplugged, 21 °C, radio in reset, OLED off | commit abcd123, image SHA-256 abcd…, build profile | W-nnn | test: T-nn; risk: R-nn |
```

- `Quantity` names what and where (which rail, which pin, which direction).
- `Value` includes the unit, and a range or the number of samples when it
  varied.
- `Instrument` is the actual meter, probe, phone or log tool, with its range or
  setting.
- `Firmware` is the commit and the image hash, so the measurement belongs to
  one exact image.
