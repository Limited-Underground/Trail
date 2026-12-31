# MeshTrail Firmware V1

Start here for the firmware's current scope, implementation, evidence and remaining V1 criteria. Development is active under the [working contract](../../CONTRIBUTING.md#working-contract); device sessions, signing and releases each need my approval first.

## Purpose and present result

V1 connects Android phones, each paired with its own Heltec V4 board, through protected BLE and separately protected direct LoRa: one-to-one chats, groups of up to six, and location sharing. The board owns radio security, membership, queues, delivery identity and durable state; the phone submits intent and presents the board's results. Internet, maps and other products are optional. See [Decision 0009](../decisions/0009-one-phone-companion-authority.md) and the [architecture](../architecture/README.md).

Built and shown on the bench with Heltec V4 boards:

- [chats](../security/DIRECT_CONVERSATIONS_V1.md) between two people, with delivery receipts and automatic new keys;
- [groups](../security/GROUP_PAIRWISE_V1.md) created on the phone and joined by QR code, with texts [kept and sent again](../security/GROUP_DELIVERY_V1.md) until each member has them;
- [location sharing](../security/V1_LOCATION_SHARING.md) that stays on until it is turned off;
- people nearby, board readings for the app's log, and factory reset.

This radio runtime is built in Link Test, V1 production and gateway builds. A build without any of those switches has only the phone link, settings and reset.

Not done: the field test, [production security](PRODUCTION_SECURITY_PLAN.md) on real boards, and the signed release. Bench results do not cover range, endurance or unlisted hardware.

The first two-phone exchange, on November 2, 2026, was a fixed-status diagnostic run with unauthenticated RF. It passed in both directions with matching diagnostic ACKs. The [diagnostic record](../PROGRESS_LOG.md#ot-0005j-two-phone-diagnostic-lora-exchange-delivered-both-ways) keeps the details. A later rebuild of that firmware **does not equal the accepted diagnostic image**; [Build and recovery](BUILD_AND_RECOVERY.md) explains the comparison. [V1 acceptance](V1_ACCEPTANCE.md) maps the unfinished criteria.

## Nine assessment areas

| Area | Current reading route and finding |
| --- | --- |
| Product | [Product boundaries](../PRODUCT_BOUNDARIES_V0.md), [V1 UX](../product/V1_USER_EXPERIENCE.md), [acceptance map](V1_ACCEPTANCE.md). Chats, groups and location sharing are built; the field test and release remain. |
| Architecture | [Twelve arc42 sections](../architecture/README.md), [versioned C4 source](../architecture/workspace.dsl), [detailed architecture](../ARCHITECTURE.md). Device authority and phone projection remain separate. |
| Protocol & Interfaces | [Protocol selection](../protocol/README.md) separates standard BLE/LoRa mechanisms, custom records, experimental packet v0 and diagnostic traffic. Protected traffic uses [Packet-v1](../security/PACKET-V1-HOST-PROFILE.md); [compatibility](../protocol/COMPATIBILITY.md) covers versions between releases. |
| Security | [Threat model](../security/THREAT_MODEL_V0.md), [OTSL0](../security/SECURE_LORA_KEY_TRANSPORT_V0.md), [security policy](../../SECURITY.md). BLE ownership does not secure radio. Secure boot and storage encryption are planned, not switched on. |
| Source & Build | [Build/recovery guide](BUILD_AND_RECOVERY.md), [components](../../firmware/components/), [bench target](../../firmware/targets/heltec_v4_bench/README.md), [target lock](../../firmware/targets/heltec_v4_bench/dependencies.lock), [radio regions](RADIO_REGIONS.md), [production security plan](PRODUCTION_SECURITY_PLAN.md) (A11, plan only), [virtual eFuse rehearsal](EFUSE_REHEARSAL.md) (A11 step 4), [gateway build profile](GATEWAY_BUILD_PROFILE.md) and [gateway link commands](GATEWAY_LINK_COMMANDS.md) (development build, D-374), [repeater build](REPEATER_BUILD_PROFILE.md) (development build), [ThinkNode G3 target](THINKNODE_G3_TARGET.md) (gateway only, D-396). The November 2 diagnostic image used source overlays that are not in main. |
| Quality | [Acceptance map](V1_ACCEPTANCE.md), [host tests](../../tests/host/), [testing records](../testing/). The host tests run on every pull request; bench and product acceptance are separate. |
| Ops & Recovery | [Five recovery claims](BUILD_AND_RECOVERY.md#recovery-claims), [current handoff](../PROJECT_STATUS.md), [porting lessons](../firmware-porting-lessons.md). Exact artifact retrieval, source reconstruction, equality and runtime/data restoration are distinct. |
| IP | The repository [Apache-2.0 license](../../LICENSE) does not replace third-party obligations. Retain exact SDK/library versions and their own licenses/notices with source-lock evidence. [License-aware admission](../decisions/0041-license-aware-source-lock-admission-v1.md) preserves the existing dependency-admission boundary; no whole-distribution legal clearance is claimed. |
| Engineering Controls | [Working contract](../../CONTRIBUTING.md#working-contract), [agent adapter](../../AGENTS.md), [backlog](../../tasks/BACKLOG.md) and [Firmware Project #1](https://github.com/orgs/Limited-Underground/projects/1). Current owner authority controls execution; source records retain evidence; historical physical grants cannot be reused. |

## Read by role

- A new maintainer follows this guide → architecture → protocol selection → build/recovery → V1 acceptance → current task. Private evidence is identified through its custodian; it is not secretly required to navigate a public clone.
- An Android maintainer starts with the [Android guide](../../android/README.md) and the same shared device/phone contracts. Android source and acceptance remain separately owned in [Project #8](https://github.com/orgs/Limited-Underground/projects/8).
- An installer maintainer uses the separate [Limited Underground Firmware Loader repository](https://github.com/Limited-Underground/Firmware-Loader). The in-tree Windows loader is a frozen predecessor and does not accept the current Loader or authorize a writer.

Use full Limited Underground product names in current prose. Preserve `OT-` task IDs, `OpenTrail` historical references, package names, UUIDs, protocol bytes and other technical compatibility keys. arc42/C4 organize these reading paths; ISO/IEC/IEEE 42010:2022 is a review reference, with no conformance claim.
