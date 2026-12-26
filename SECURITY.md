# Security Policy

MeshTrail is pre-release research software and is not suitable for emergency-response dependency, safety-critical control, or protection of sensitive information.

## Reporting a security concern

Do not include credentials, private keys, channel secrets, precise private locations, or exploit details in a public issue. Prefer a private GitHub Security Advisory when that feature is enabled. Otherwise, contact the repository owner privately before sharing sensitive details.

## Current state

Development is active and nothing is released yet. The [firmware guide](docs/firmware/README.md), the [group design](docs/security/GROUP_PAIRWISE_V1.md), the [chat design](docs/security/DIRECT_CONVERSATIONS_V1.md) and the [production security plan](docs/firmware/PRODUCTION_SECURITY_PLAN.md) hold the details.

- **Radio.** In current builds, chats, group messages and shared locations go over a protected link between two boards: Noise XK or a signed handshake sets up keys that only those two boards hold, and every frame is encrypted and authenticated (Packet-v1, built on libsodium). A group has no shared key; each message goes to each member separately. Link Test builds also send unauthenticated bench beacons; they are test images only.
- **Bluetooth.** A phone's pairing with its board does not by itself secure radio traffic. The two are separate.
- **Storage.** Secure boot, flash encryption and encrypted key storage are planned for production boards and are **not switched on yet**. Anyone holding a board today can read its keys and stored texts over USB, or write an older copy back.
- **Review.** The designs were reviewed inside the project, with AI assistance. No outside party has audited the design or the implementation.
- The two-phone exchange of November 2, 2026 used unauthenticated diagnostic radio. It is a transport result, not evidence of protected delivery.

## Security boundaries

- Emergency and priority features are supplemental aids, not guaranteed rescue services.
- Pairing is possible only from a verified unowned boot: the board opens exactly one 60-second window, shows one fresh six-digit passkey on its own display, and permits one Bluetooth LE Secure Connections, MITM-authenticated pairing attempt with bonding and a 128-bit key. An owned board accepts only its saved phone, without a PIN. V1 has no phone replacement or lost-phone transfer. Recovery is a destructive factory reset, started from the authorized app after confirmation there, or by the 10-second hold, warning, release and short-press sequence on the board. Both must erase all user data and bonds, and verify it, before the board restarts unowned ([Decision 0103](docs/decisions/0103-adopt-ot168-v1-factory-reset-and-boot-pairing.md)).
- V1 does not claim protection against ownership rollback by factory reset, reflashing, invasive physical access or restoring old flash. A secure element or external monotonic component is not a V1 requirement.
- Protected radio traffic must never use Packet v0, a plaintext fallback, authentication flags supplied by a caller, trust based on an alias or name, random-nonce fallback, counter reuse, a replay-state reset under the same key, unauthenticated acknowledgements, or an old epoch after activation.
- Hardware test tools must redact node identities, keys, coordinates, PINs and secrets.
- No firmware or hardware configuration should be described as secure or production-ready without documented threat modeling and validation.

How the cryptographic library was chosen and measured is recorded in the [decisions](docs/decisions/) and the [benchmark evidence](docs/security/CRYPTO_BENCHMARK_EVIDENCE_V0.md). Those are dated records, not the current state.
