# MeshTrail

## About MeshTrail

MeshTrail is an open-source project for sharing messages, location, and status between
people exploring, working, or traveling together. It pairs a
phone with a portable radio device and carries compact traffic over direct LoRa.

```text
Phone ← BLE → MeshTrail device ← direct LoRa → MeshTrail device ← BLE → Phone
```

An internet service is not required by the
V1 design; optional maps and later repeater work have separate scope.

## Current status

**Development is active.** Device sessions, signing and releases each need my
approval first; see the [working contract](CONTRIBUTING.md#working-contract).

MeshTrail is an experimental project, not a production release. On the bench, with
Heltec V4 boards and two Android phones, these work: pairing a phone with its board,
one-to-one chats, groups of up to six people joined by QR code (tried with three
boards), typed texts, quick messages and location sharing. Chats and group messages
are encrypted and authenticated between boards.

Still open before a first limited release: the field test (range and endurance),
the boards' production security (secure boot and encrypted storage are not switched
on yet), acceptance on two phones with the signed app, and the tester package.
An iPhone app is not yet implemented. MeshTrail is a supplemental communication aid,
not a guaranteed rescue system.

The first exchange, on November 2, 2026, was a fixed status in both directions
between two phones over BLE and direct LoRa. It was a diagnostic run with
unauthenticated radio; later bench runs use the protected link.

See [current project status](docs/PROJECT_STATUS.md), the
[V1 progress figures](docs/v1-progress.json), and the
[engineering backlog](tasks/BACKLOG.md) for accepted evidence and next gates.

## Resume work

Start with the [working contract](CONTRIBUTING.md#working-contract) and the
[current handoff](docs/PROJECT_STATUS.md#current-recovery-handoff).
[MeshTrail Firmware Project #1](https://github.com/orgs/Limited-Underground/projects/1)
and [MeshTrail App Project #8](https://github.com/orgs/Limited-Underground/projects/8)
own their current task scope, status and dependencies; repository records hold the
technical evidence. On my recovery machine, use the approved checkout;
historical copies are provenance, not active source. The October 23 bounded
local recovery acceptance remains historical; OT-0340 retains its exceptions.
The current working contract controls execution.
A board status
or these setup examples do not authorize device operations or publication.

## Get started

1. Read the [MeshTrail Firmware V1 guide](docs/firmware/README.md) for its nine
   assessment areas, [build/recovery evidence](docs/firmware/BUILD_AND_RECOVERY.md)
   and [remaining V1 criteria](docs/firmware/V1_ACCEPTANCE.md).
2. Explore the [Android client](android/README.md),
   [firmware components](firmware/components/), and
   [hardware inventory](hardware/INVENTORY.md).
3. Match validation to the authorized change; hardware installation has separate
   target, recovery, and operating requirements.

For documentation validation, from the repository root:

```powershell
python -B tools/check_repository_docs.py
python -B tests/host/repository_docs_tests.py
```

For setup recipes use the [development guide](docs/DEVELOPMENT.md); Android
validation has its own [Android guide](android/README.md). The qualified host
firmware rebuild remains byte-different from the accepted diagnostic image.
Focused independent review now accounts for [every compared image difference](docs/firmware/BUILD_AND_RECOVERY.md#reviewed-attribution-of-the-image-differences),
with explicit symbol-range and ELF limits. It does not establish runtime
equivalence, authorize substitution, or satisfy protected product/release acceptance.

## Contribute

We welcome focused contributions to clients, firmware, testing, and documentation.
One contribution opportunity is the
[iPhone companion app contributor brief](docs/community/IOS_CONTRIBUTOR_BRIEF.md).

Read [CONTRIBUTING.md](CONTRIBUTING.md), reconcile the current Project item with
the [backlog](tasks/BACKLOG.md), and confirm scope before implementation.
The [community guide](docs/community/README.md) explains how to get involved.
Report sensitive issues through [SECURITY.md](SECURITY.md).

## Documentation

The [concise architecture](docs/architecture/README.md) and
[protocol selection index](docs/protocol/README.md) explain current boundaries
and evidence limits. The [documentation index](docs/README.md) routes readers to
hardware, build/recovery guidance and project records. Dated engineering updates live
in the [progress log](docs/PROGRESS_LOG.md). The
[future-concepts register](docs/FUTURE_CONCEPTS.md) separates longer-term ideas
from current release commitments.

## License

MeshTrail is available under the [Apache License 2.0](LICENSE).
