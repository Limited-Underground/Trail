# MeshTrail architecture

Foundation documentation of November 3, 2026, corrected on December 26, 2026 to match the code. The [working contract](../../CONTRIBUTING.md#working-contract) has the current development rules. This page is the shared architecture reading path, mapping existing decisions, source and evidence with arc42/C4. It grants no behavior change, device operation, deployment, release or merge authority.

Read [firmware V1](../firmware/README.md) for what is built, the nine assessment areas and the remaining criteria, [protocol selection](../protocol/README.md) for contract status, and [the working contract](../../CONTRIBUTING.md) before using any procedure. Intended requirements, implemented source and demonstrated results are distinguished below.

## 1. Introduction and Goals

Trail exchanges compact messages, status and consented location without requiring internet. V1 is for Heltec V4 devices and Android phones, one phone per device, using BLE → direct LoRa → BLE: one-to-one chats and groups of up to six. Each message goes from one device straight to another; nothing is relayed. Messaging must survive unavailable GNSS without inventing a current location. Queued, sent, delivered and read are different facts. Trail is a supplemental communication aid, not guaranteed rescue.

Participants need truthful connection/delivery/privacy state. Maintainers need exact build/artifact identity, recoverable source and clear evidence limits. [Product boundaries](../PRODUCT_BOUNDARIES_V0.md), [Decision 0033](../decisions/0033-permanent-v1-v1-5-scope-and-security-boundary.md) and [V1 user experience](../product/V1_USER_EXPERIENCE.md) retain the detailed requirements. Pairing, chats, groups and location sharing are built and shown on the bench; the field test, production security and the signed release are not done.

## 2. Architecture Constraints

Use bounded ESP32-class resources and compact radio payloads under the selected region's operating constraints. BLE phone ownership and LoRa peer membership are independent. A phone's bond, UI flag, display name or region selection cannot create radio authentication or transmission authority.

The current V1 threat boundary discloses that physical firmware-writing access or old-flash restoration can reset/roll back ownership; it makes no rollback-proof physical-attacker claim. [Decision 0103](../decisions/0103-adopt-ot168-v1-factory-reset-and-boot-pairing.md) supersedes older pairing/replacement clauses without discarding other Decision 0033 constraints. Product names remain presentation; existing OT technical identifiers are preserved.

Development is active. Device sessions, signing and releases each need my approval first ([working contract](../../CONTRIBUTING.md#working-contract)).

## 3. System Scope and Context

The intended field path is:

```text
Phone A ⇄ protected BLE ⇄ Heltec A ⇄ protected direct LoRa ⇄ Heltec B ⇄ protected BLE ⇄ Phone B
```

The Heltec owns security, radio, queues, message/ACK identity, truthful delivery, GNSS freshness and durable state. Android renders authoritative state and submits intent. A repeater, Server, Gateway, Display, Tracker, Console, map, cloud account, internet or maintenance laptop is not required by this direct V1 path. Those products retain their own source/status and acceptance.

The November 2 diagnostic run used laptop control and observation. The product does not need a laptop. [Decision 0009](../decisions/0009-one-phone-companion-authority.md) explains the device-authority boundary. C4 view keys `TrailContext` and `TrailContainers` are defined in [workspace.dsl](workspace.dsl); generated views require successful official parsing/export.

The current model passed official validation and JSON/static export with pinned Structurizr 2026.09.19. Generated presentation is a derivative of this model, not a separate manually maintained diagram. Parser/export success does not establish architecture truth, visual readability or product acceptance; those remain review concerns.

## 4. Solution Strategy

Existing architecture separates portable C++ codecs/state owners from board/stack adapters. Android separates pure Kotlin wire codecs, connection/runtime ownership and Compose presentation. Failures must remain typed and bounded; unknown/uncertain security or persistence state fails closed. A reconnect obtains authoritative state rather than trusting a phone cache.

Protected radio traffic uses [Packet-v1](../security/PACKET-V1-HOST-PROFILE.md) on libsodium primitives, with keys that only the two devices of a pair hold. The radio runtime is built in Link Test, V1 production and gateway builds ([build profiles](../firmware/BUILD_AND_RECOVERY.md#build-profiles-of-the-bench-target)). Secure boot and storage encryption are [planned](../firmware/PRODUCTION_SECURITY_PLAN.md), not switched on. [Existing architecture detail](../ARCHITECTURE.md) retains dated implementation/evidence narratives and links.

## 5. Building Block View

| Boundary | Existing source responsibility | Evidence limit |
|---|---|---|
| [Android app](../../android/app/) | UI/controller graph, connected-device foreground service, BLE facade/runtime and generation-bound session owner. | Bench runs used two phones; other phones are not covered. |
| [Android protocol module](../../android/protocol/) | Pure Kotlin custom companion codecs and semantic records. | Host codec parity is distinct from BLE stack/device acceptance. |
| [Firmware companion](../../firmware/components/companion/) | Custom BLE records, sessions, authorization and configuration dispatch. | Target/stack and exact profile composition must be identified. |
| [Firmware protocol/delivery/security](../../firmware/components/) | Packet codecs, budgets, queues, identity, durable-counter and security boundaries. | Packet-v1 carries the protected traffic. Experimental v0 is not used for it. |
| [Heltec target composition](../../firmware/targets/heltec_v4_bench/) | ESP-IDF/NimBLE/radio, NVS, display/input/GNSS/power adapters and application wiring. | Bench-tested on V4.2 and V4.3 boards. The November 2 diagnostic image also used source overlays that are not in main. |

C4 containers represent the Android application, embedded firmware runtime and device-owned durable-state boundary. Individual classes and two copies of the same runtime are not separate products. The model's view descriptions record intended versus implemented boundaries and evidence limits.

The [Android architecture](../../android/docs/ARCHITECTURE.md) and versioned [AndroidComponents model](../../android/docs/android-components.dsl) refine the Android application container. They share these system/interface boundaries; a component view does not imply protected-radio or device acceptance.

## 6. Runtime View

**Intended pairing/reconnect.** Verified unowned boot opens one 60-second pairing window with a fresh locally displayed six-digit PIN and D1 marker. Owned boot exposes neither PIN nor D1. Returning-owner discovery uses the existing bond and D0 route, then protected ProtocolInfo/current owner authorization before Ready. No lost-phone transfer/replacement is implied; destructive reset has its own contract and physical gates.

**Implemented lifecycle boundary.** Android's service/session owner retains one controller/runtime/facade graph and rejects stale-generation callbacks. UI binding is separate from graph lifetime. Existing host and exact-phone evidence remains scoped in [Android guidance](../../android/README.md) and [current status](../PROJECT_STATUS.md).

**Demonstrated diagnostic exchange.** The November 2 attempt `981e43cff4914a948386933fb3edb7fb` delivered a fixed status Note20 → A → direct LoRa → B → S24 and a fixed reply back. Diagnostic ACKs matched; each board recorded two completed transmissions, one DATA receive, one ACK receive and zero rejected frames. Four RF transmissions, no retry, 57.2 seconds opt-in to close and verified stopped/phone closure were recorded. RF was unauthenticated diagnostic traffic. It does not accept authenticated production delivery or prove a person read a message.

**Protected messaging.** Two devices set up keys once, in a [chat](../security/DIRECT_CONVERSATIONS_V1.md) or through a [group's](../security/GROUP_PAIRWISE_V1.md) signed roster, and renew them by themselves after a restart. Every text and position is one encrypted frame to one device, answered by an authenticated acknowledgement. Send counters and receive history are stored, so a restart neither reuses a counter nor accepts an old frame. A group text a member missed is [kept and sent again](../security/GROUP_DELIVERY_V1.md). A pairing, a group join, the group frames and the chats share one radio; the main loop decides which may send.

**Still open.** Acceptance of the exact signed release on two phone and device pairs, and the field test. The [V1/V1.5 scope](../testing/V1_V1_5_ACCEPTANCE_SCOPE_V0.md) retains that gate; bench results and the diagnostic run do not close it.

## 7. Deployment View

Every person has the same pair: the Android application on a phone and the firmware on a device. The mapped canonical target is ESP32-S3 Heltec V4 bench firmware using ESP-IDF 6.0.2; its [dependency lock](../../firmware/targets/heltec_v4_bench/dependencies.lock) and [target guide](../../firmware/targets/heltec_v4_bench/README.md) retain build constraints. This is not universal supported-hardware qualification.

Canonical Android configuration pins compile/target SDK 36 (I-147), build tools 35.0.0, minimum SDK 26, JVM 17, AGP 8.9.3, Kotlin 2.0.21 and Gradle 8.11.1 with a distribution checksum. `v1Test` has a separate application suffix and diagnostic surface. Exact accepted APK identity and signer/source overlays come from maintained evidence, not `versionName` alone.

No product build was run for this documentation. The separate independent frozen-evidence review now qualifies declared-host firmware reconstruction and unsigned Android source-build/focused-test evidence. Firmware raw equality failed; Android non-signing entries match but signed-container equality/signer execution is unproved. [Build/recovery](../firmware/BUILD_AND_RECOVERY.md) records the exact result. This is not new-OS/hermetic reconstruction or device/runtime restoration; emulators do not establish Samsung BLE/radio acceptance.

## 8. Crosscutting Concepts

- **Authority:** device-issued state and exact current generations govern operations; stale callbacks, replay, unsupported profiles and uncertain state fail closed. BLE Ready is not LoRa membership.
- **Security:** [OTSL0](../security/SECURE_LORA_KEY_TRANSPORT_V0.md) requires device-local secrets, independent purpose/direction contexts, durable activation and replay/counter safety. Recognized primitives and library benchmarks do not establish Trail's complete composition.
- **Delivery:** local acceptance, transport acceptance, authenticated recipient acknowledgement and human reading remain distinct. Host retry/expiry examples are not measured deployed timing.
- **Privacy:** phones must not receive radio private/conversation/nonce secrets. Credentials, signing keys, raw captures, private identifiers and recovery payloads stay in protected custody and outside ordinary logs/handbook inputs.
- **Storage at rest:** keys and kept texts are readable on today's open boards; production security is planned to close that.
- **Time/data:** monotonic deadlines, GNSS freshness, durable readback and uncertain-write containment must be explicit. Optional location/maps cannot silently become prerequisites for messaging.

## 9. Architectural Decisions

Preserve original IDs and explicit supersession: [0033](../decisions/0033-permanent-v1-v1-5-scope-and-security-boundary.md) defines direct V1 and separate V1.5 (V1 has since added groups and chats); [0103](../decisions/0103-adopt-ot168-v1-factory-reset-and-boot-pairing.md) replaces pairing/replacement clauses; [0104](../decisions/0104-freeze-ot169-v1-user-experience-profile.md) defines UX; [0009](../decisions/0009-one-phone-companion-authority.md) defines device-authoritative state. Configuration/time decisions [0106](../decisions/0106-oled-configuration-time-authority.md) through [0109](../decisions/0109-bind-companion-name-and-time-configuration.md) and [0110](../decisions/0110-protected-region-selection-without-transmit-authority.md) retain their boundaries.

The [decision directory](../decisions/) retains rationale/history. Newer timestamps alone do not supersede accepted decisions.

## 10. Quality Requirements

Existing acceptance requires a candidate-bound coherent protected path, rejected unauthenticated/replayed/corrupt/wrong-recipient input, bounded failure/recovery, truthful stale position, correct one-phone ownership and exact signed-release identity. [V1/V1.5 scope](../testing/V1_V1_5_ACCEPTANCE_SCOPE_V0.md), [backlog](../../tasks/BACKLOG.md), [V1 progress](../V1_PROGRESS.json) and the dedicated Firmware/Android Projects own criteria and evidence.

| Existing scenario | Required observable outcome | Evidence limit |
|---|---|---|
| Wrong peer, invalid authentication or replay | No false application delivery or authenticated-success claim. | Host tests of Packet-v1, the pair links and rosters, and bench runs; acceptance of the signed release remains open. |
| BLE owner/session changes or runtime closes | Stale generation cannot publish current results or gain control. | Host lifecycle tests and exact-phone observations; no universal phone acceptance. |
| GNSS is absent or position becomes stale | Position is unavailable/stale truthfully; messaging must remain independent. | Position sharing with aging pins is built and bench-tested; not field-tested. |
| Persistence or operation outcome is uncertain | Preserve uncertainty; do not release authority or automatically invent/retry success. | Host tests cut writes at every step, and bench power cuts of the send counters and receive history passed. Flash wear over time is not measured. |
| Original source environment is unavailable | Retrieve declared source and exact binary separately; identify rebuild/equality/runtime limits. | Declared-host reconstruction/focused tests qualified; firmware raw equality failed. Exact artifact retrieval and runtime/data restore remain distinct. |

Use the [development guide](../DEVELOPMENT.md), [Android guide](../../android/README.md#build) and target guide for declared recipes. Tests and builds demonstrate their recorded scope; this documentation does not rerun or broaden them. The in-tree Windows loader is historical; current Firmware Loader lives in its separate repository.

## 11. Risks and Technical Debt

Secure boot, storage encryption and a signed update path for production boards, acceptance of the signed release, and field range and endurance remain open. A device handles one radio exchange at a time, so a long exchange delays the others. A group has a single administrator device; if it is lost, nobody can change the group. Source/history preservation, exact-binary retrieval, source rebuild, byte equality/differences and runtime restore are separate recovery claims; see [OT-0340](../testing/OT-0340-TRAIL-SOURCE-RECOVERY-2026-10-23.md) and current handoff.

Main is not the exact source of the November 2 diagnostic image. Older contract/guide openings retain historical states that must not override later exact evidence. Retained private evidence may not be available to a public clone; record that access limit instead of fabricating remote retrievability. Parser/build success and independent editorial review cannot by themselves prove architectural truth or product acceptance.

## 12. Glossary

| Term | Meaning here |
|---|---|
| Ready | The current BLE lane's admitted state; no radio membership/delivery implication. |
| Diagnostic ACK | Fixed-test peer correlation from unauthenticated diagnostic RF. |
| Delivered | Authenticated recipient acknowledgement under the selected product contract; no read receipt. |
| Intended | Accepted design/requirement whose complete implementation or acceptance may remain open. |
| Implemented | Identifiable source exists at the stated boundary; acceptance is separate. |
| Demonstrated | Exact recorded result for its artifact/setup and stated limits. |
| OpenTrail / OT identifiers | Preserved technical/historical names, not new branding. |

This document follows arc42 and uses C4/Structurizr views. ISO/IEC/IEEE 42010:2022 is a review reference; no conformance or certification is claimed. Original contracts and evidence retain authority.
