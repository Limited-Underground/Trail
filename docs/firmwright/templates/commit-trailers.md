# Template: commit trailers and PR links

Every commit that changes a device's firmware or its records ends with Git
trailers, so the journal and the history can be cross-checked by the phase 3
checker. Trailers go in the last paragraph of the commit message, one per line,
before `Co-Authored-By`.

| Trailer | When | Example |
|---|---|---|
| `Refs:` | The problem, risk or test step the commit works on. Several IDs separated by commas. | `Refs: I-201, R-08` |
| `Wio-Stage:` | Every commit that touches Wio firmware or Wio records: the device playbook stage (1 to 8). | `Wio-Stage: 3` |
| `Journal:` | Optional: the journal entry of the session. | `Journal: W-002` |

Example:

```text
Wio: hold the SX1262 reset from initVariant

The radio stays in reset from before setup() for the whole run.

Refs: R-12
Wio-Stage: 3
Journal: W-002
Co-Authored-By: ...
```

Every pull request description names its GitHub issue (`Closes #n` or
`Part of #n`, D-036, D-055). The session's journal entry names the PR
(`- pr: #nnn`) and the commits.

Trailers are read with `git log --format='%(trailers:key=Refs,valueonly)'`.
The checker (`tools/firmwright/fwr.py check --base <rev> --history`, run on
every pull request) checks them on every commit since the base. `Wio-Stage:` is
required on Wio commits from 2026-12-16 (see the README, "Rules the checker
enforces"). A squash merge keeps the trailers only if the squash message keeps
them as the last paragraph, so prefer a merge commit for Wio pull requests.
