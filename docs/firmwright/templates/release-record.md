# Template: release record

Written when the owner accepts a firmware image for a device, as
`RELEASE-<version>.md` in the device folder. It lets anyone rebuild the same
bytes and restore the unit later.

Required fields: all of them. Write `unknown` where a value was not kept, and
say why.

```markdown
# Release <version>: <device>

- date: YYYY-MM-DD
- version: <firmware version string>
- device: <device name, unit IDs it was tested on, PCB revision>
- commit: <full 40-hex commit>
- pr: #nnn
- accepted-by: owner, decision: D-nnn
- journal: W-nnn (the acceptance session)

## Toolchain

| Part | Version or pin |
|---|---|
| PlatformIO | |
| Platform | |
| Framework / core | |
| Compiler | |
| SoftDevice | |
| Bootloader | |

## Images

| File | Bytes | SHA-256 |
|---|---|---|
| firmware.hex | | |
| firmware.uf2 (or .zip) | | |

## Tests passed

The stage test plans and smoke test results this release rests on: T-nn with
run records (W-nnn). Anything not tested is listed under open problems.

## Open problems

I-nnn rows still open at release, and pre-mortem rows still open (R-nn).

## Restore

The image to go back to, its hash, where it is kept
(`D:\LimitedUnderground\Backup\<Device>\…`), and the command. Tried on: W-nnn.
```
