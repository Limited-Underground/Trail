# MeshTrail documentation

Use this index to find design contracts, accepted evidence, and contribution
guidance. The [project README](../README.md) is the product overview.

Development is active. The [working contract](../CONTRIBUTING.md#working-contract)
defines what needs the owner's approval first (device sessions, pushing,
merging, signing and releases).

## Start here

| Document | Purpose |
| --- | --- |
| [Current status](PROJECT_STATUS.md) | Accepted capabilities, limitations, and next gates |
| [MeshTrail Firmware V1](firmware/README.md) | Nine assessment areas, source/build/recovery and existing V1 criteria |
| [Concise architecture](architecture/README.md) | Twelve arc42 sections, C4 model, source/evidence boundaries and limitations |
| [Detailed architecture](ARCHITECTURE.md) | Preserved design detail, original decisions and dated evidence scopes |
| [Protocol selection](protocol/README.md) | Standard/custom interfaces and diagnostic/production contract status |
| [Development guide](DEVELOPMENT.md) | Toolchains and repeatable validation |
| [Backlog](../tasks/BACKLOG.md) | Scoped engineering work and acceptance criteria |
| [V1 progress](V1_PROGRESS.json) | Canonical milestone evidence and completion |
| [V1 progress summary](v1-progress.json) | Overall and per-product percentages, read by the website's numbers page |
| [Progress log](PROGRESS_LOG.md) | Dated engineering history |
| [Community guide](community/README.md) | Contribution routes and coordination |
| [iPhone contributor brief](community/IOS_CONTRIBUTOR_BRIEF.md) | Starting scope for an iOS companion |

## Product and implementation

| Area | Entry point |
| --- | --- |
| Product scope | [Product boundaries](PRODUCT_BOUNDARIES_V0.md), [V1 user experience](product/V1_USER_EXPERIENCE.md), [V1/V1.5 acceptance scope](testing/V1_V1_5_ACCEPTANCE_SCOPE_V0.md), [V1 tester guide (draft)](product/MESHTRAIL_V1_TESTER_GUIDE.md) |
| Android | [Client development](../android/README.md) |
| Firmware | [V1 guide](firmware/README.md), [build and recovery](firmware/BUILD_AND_RECOVERY.md), [remaining acceptance](firmware/V1_ACCEPTANCE.md), [porting lessons](firmware-porting-lessons.md), [Firmwright device records](firmwright/README.md), [experimental Heltec V4 bench target](../firmware/targets/heltec_v4_bench/README.md) |
| Hardware | [Inventory](../hardware/INVENTORY.md), [hardware procedures](../hardware/), [integration and troubleshooting runbook](HARDWARE_INTEGRATION_RUNBOOK.md) |
| Device setup and reset | [Factory reset contract](platform/DEVICE_FACTORY_RESET_V1.md), [decision](decisions/0103-adopt-ot168-v1-factory-reset-and-boot-pairing.md) |
| Display | [Heltec OLED V1 layout](product/HELTEC_OLED_V1.md) |
| Protocols | [Contract selection and traceability](protocol/README.md), [versioned contracts](protocol/) |
| Security | [Threat model](security/THREAT_MODEL_V0.md), [security contracts](security/) |
| Location and maps | [Location](location/), [maps](maps/) |
| Platform and persistence | [Platform contracts](platform/), [persistence](persistence/) |
| Integrations | [Integration contracts](integration/) |
| Future work | [Future concepts](FUTURE_CONCEPTS.md) |

Versioned contracts may describe historical experiments. Check current status and
the relevant [architecture decision](decisions/) before treating an older
document as implementation authority.

The experimental Heltec V4 bench target guide records the pinned ESP-IDF v6.0.2
environment requirement and build helper. It is not a supported product target
or an ESP-IDF installation guide. Device writes have a separate authorization,
identity, and recovery gate.

## Evidence and history

- [Testing documentation](testing/) describes validation contracts and results.
- [Hardware evidence](../tests/hardware/) records exact experimental setups and
  their limitations.
- [Host tests](../tests/host/) validate software behavior without establishing
  physical radio or field performance.
- [Architecture decisions](decisions/) preserve the reasoning behind constraints.
- [Progress log](PROGRESS_LOG.md) preserves dated task outcomes.
- [Funding preparation](funding/README.md) is separate from release readiness.

**Planned** behavior is a goal. **Host-tested** behavior has software evidence.
**Bench evidence** applies only to its recorded setup. **Supported** hardware
requires repeatable compatibility, recovery, power, radio, and field acceptance.
A build alone does not establish any of those outcomes.

## Repository policies

Read [CONTRIBUTING.md](../CONTRIBUTING.md) and [AGENTS.md](../AGENTS.md) before
implementation. Use [SECURITY.md](../SECURITY.md) for sensitive reports.
The project uses the [Apache License 2.0](../LICENSE).
