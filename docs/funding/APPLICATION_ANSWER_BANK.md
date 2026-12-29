# Funding application answer bank

Status date: 2026-12-29

Replace all bracketed fields and tailor each response to the actual program. The owner
approves each submission. Check claims against the
[fact sheet](PROJECT_FACT_SHEET.md). Some programs do not accept AI-written answers;
read their rules first.

## 50-word summary

MeshTrail is an open-source project that lets small groups share messages and
location over LoRa radio when there is no cell signal. It works on the bench with
Heltec boards and Android phones. Support would fund the field test and a first full
six-person group.

## 150-word summary

MeshTrail is an open-source project under the Limited Underground umbrella. Each
person pairs an Android phone with a small LoRa radio board, and the boards carry
messages, quick statuses and location directly between them. No internet service,
account or central server is needed. It is meant for trail groups, families, rural
property, camping and volunteer field work. On the bench, with Heltec V4 boards and
two Android phones, pairing, one-to-one chats, QR-code groups and location sharing
work, and messages are encrypted and authenticated between boards. Groups were tried
with three boards. The field test for range and endurance is still open, production
security is not switched on yet, and there is no public release. The proposed
milestone is narrow: equip one full six-person group with matching boards, run
repeatable field sessions, and publish the results, including failures and limits.

## Need statement

Groups frequently operate where normal cellular coverage is absent, congested,
or unreliable. Available systems can be closed, subscription-dependent,
optimized for one activity, or difficult to inspect and
modify. This project builds a transparent phone-and-radio pair that works locally
first and treats repeaters, vehicle integration, larger displays, and remote
backup as optional additions rather than prerequisites.

## Proposed use of support

Support will be restricted to the next evidence milestone:

- six matching boards for one full group, plus spares;
- antennas, power and enclosures for field use;
- repeatable field sessions in different surroundings; and
- published results, build instructions, defects and an itemized use-of-funds report.

## Why this team/project can execute

The project has public source under Apache-2.0, host tests that run on each change,
versioned protocols, dated device records and written limits on what each test
proves. Pairing, chats, groups and location sharing already work on the bench.

## Deliverables

1. Parts list and versioned firmware for the test group.
2. Build, installation and recovery instructions.
3. One working six-person group with spares.
4. Privacy-safe results from the field sessions.
5. Public list of defects and limits.

## Public benefit

All generally useful software, specifications, test tools, and nonprivate
evidence produced by the funded milestone will be published under the project's
open-source and contribution policies. Other builders will be able to reproduce
the setup, examine tradeoffs, report incompatible hardware honestly, and adapt
the modular system to different activities without making the base device
dependent on a proprietary cloud service.

## Success measures

Success is not defined as a flawless demonstration. It means:

- the exact funded hardware and firmware are reproducible;
- all units meet the declared readiness gates;
- planned sessions run without infrastructure dependencies;
- evidence passes the privacy and structural validators;
- delivery, duplicate, latency, battery, usability, recovery, and failure data
  are complete enough to support a deterministic verdict; and
- failures and limitations produce an actionable next plan.

## Sustainability

The base system is designed to operate without recurring hosting. Public source,
reproducible hardware tiers, community contributions, small hardware grants,
transparent milestone funding, and optional paid or self-hosted server services
may support later work. No application should promise a particular revenue
model until the legal entity, product name, support obligations, and server
privacy model are decided.

## Risks and mitigations

| Risk | Mitigation |
| --- | --- |
| Radio or regulatory constraints | Freeze region, radio settings, antennas, and applicable rules before public field use |
| Hardware availability changes | Maintain evidence-based candidate/experimented/validated tiers and avoid a single undocumented supplier assumption |
| Security design is incomplete | Keep experimental traffic nonproduction, benchmark reviewed libraries on the exact target, and fail closed on missing trust |
| Field reliability differs from bench | Use multiple environments, publish failures, repeat sessions, and expand group size only after evidence |
| Privacy harm from location history | Aggregate public evidence, make server capture opt-in, minimize retention, and provide export/deletion |
| Name or trademark conflict | Keep the public name replaceable and out of protocols, persistent formats, device identities, and hardware until cleared |
| Server outage or vendor change | Keep local device functions independent and preserve portable APIs, exports, and data formats |

## Applicant fields still required

- `[LEGAL APPLICANT NAME]`
- `[ENTITY TYPE AND JURISDICTION]`
- `[AUTHORIZED SIGNER]`
- `[MAILING ADDRESS]`
- `[CONTACT EMAIL AND PHONE]`
- `[TAX OR REGISTRATION ID, WHEN REQUIRED]`
- `[BANKING/PAYMENT METHOD, ONLY IN THE PROGRAM'S SECURE PORTAL]`
- `[CONFLICT-OF-INTEREST DISCLOSURES]`
- `[PROJECT DATES]`
- `[FINAL ITEMIZED BUDGET]`
- `[WRITTEN CONFIRMATION THAT THE PRIVATE LEGAL AND FINANCIAL CHECK IS DONE]`
