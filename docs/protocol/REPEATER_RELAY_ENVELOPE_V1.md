# MeshTrail Repeater relay over protected frames (relay envelope v1)

Status: host candidate, 2026-12-01. Not a selected wire format. The owner's
decision on the relay security authority is pending (the question is at the
end). No board builds, sends or relays this; the P1-Pro image keeps refusing
(`verify_frame` refuses, transmit is stubbed, D-134). Part of issue #281.

## What it solves

[SINGLE_REPEATER_FORWARDING_V0.md](SINGLE_REPEATER_FORWARDING_V0.md) needs a
"protected-packet adapter" that proves, for the exact bytes, the source, the
destination, current membership and epoch, and permission to relay, without
the Repeater holding any endpoint key. Until now nothing could produce that
proof: V1 traffic is pairwise Packet-v1 under symmetric pair keys, so a third
party cannot check the AEAD tag.

## Facts it builds on (Trail main `94279595`)

| Fact | Source |
| --- | --- |
| Every board has an Ed25519 identity key; the group admin signs the roster that lists each member's public key. | `docs/security/GROUP_PAIRWISE_V1.md`, `identity/include/opentrail/group_roster.hpp` |
| A member's Packet-v1 alias is the first 8 bytes of its identity public key, big endian. | `GroupPairChannel`, `companion/src/group_pair_channel.cpp` |
| Packet-v1 keeps epoch, both aliases, message ID, counter, fragment index/count and length in a 44-byte clear header; the group ID is only in the AEAD associated data. | `protocol/src/packet_v1.cpp` |
| A full F8 group DATA frame is 163 bytes (`kFrameMtu`); a Packet-v1 ACK is 68 bytes. | `group_pair_channel.hpp` |
| An endpoint retry sends the exact retained bytes again; F8 sends a frame at most 4 times, 5 s apart, within 40 s. | `PACKET-V1-HOST-PROFILE.md`, `group_pair_channel.cpp` (`kPolicy`) |
| The forwarder's replay key is (source alias, epoch, message ID). | `single_repeater_forwarder.cpp` |

## The design

A sender that wants a frame relayed wraps the unchanged Packet-v1 frame in an
envelope and signs it with its identity key:

```
'O' 'R' | version 1 | proof kind 1 | inner length | inner Packet-v1 frame | signature (64)
signature input = "MeshTrail relay envelope v1" NUL | group ID (8) | envelope bytes before the signature
```

- The Repeater holds only the admin-signed roster: public keys, the group ID,
  the epoch and a per-member relay permission. No private, agreement, traffic
  or ACK key; it never opens the inner frame.
- Checks run cheapest first, and the signature only when everything else
  passed: shape, epoch, not from or to the Repeater, both ends are members,
  both allow relaying, then the signature by the claimed sender over the exact
  bytes and the group.
- The Repeater sends the whole envelope unchanged. Recipients strip the 5-byte
  header and 64-byte signature and decode the inner frame as today; their
  replay floor drops the copy that also arrived directly.
- One relay only: clients never relay, there is no hop counter, and the
  forwarder allows exactly one authorized Repeater.
- Replay identity: the forwarder's message ID slot gets a per-frame value from
  recipient, counter, message ID, fragment, type and the AEAD tag. Fragments
  of one message and the DATA and ACK of one exchange stay distinct (the
  forwarding doc's "never collapse distinct fragments"). An exact retry gets
  the same value.
- Retry rule: the duplicate window's retention must be shorter than the
  endpoint retry (5 s for F8). A retry inside it is dropped; a retry after it
  is relayed again, which repairs a lost relay. The forwarder's rate limit
  still caps how often that can happen.
- Sizes: F8 DATA 163 → 232 bytes, ACK 68 → 137. The largest inner frame is
  186 bytes, so every envelope fits 255 bytes.
- Not relayed: raw Packet-v1, F5 pairing (`OP`), QR join, anything unknown,
  malformed, of another epoch or another group.

## Code and host tests

| File | What |
| --- | --- |
| `firmware/components/delivery/include/opentrail/relay_envelope.hpp`, `src/relay_envelope.cpp` | Keyless envelope and Packet-v1 public-header parse, signing input, builder, frame identity. |
| `firmware/components/delivery/include/opentrail/protected_relay_adapter.hpp`, `src/protected_relay_adapter.cpp` | Roster checks and admission into `VerifiedForwardingMetadata`; the signature check is injected. |
| `tests/host/protected_relay_adapter_tests.cpp` | 13 groups: header cross-checked with the real Packet-v1 codec, sizes, DATA and ACK admission, every single-byte change refused, wrong signer or group, refusals before any signature check, non-envelope traffic, invalid rosters, the forwarder releasing identical bytes, fragments not collapsed, retry after retention, new-epoch roster. |
| `tools/repeater_power_session.py relay-budget` | LoRa airtime from the datasheet formula and 72-hour cases for relayed exchanges. |

The test signature is a deterministic stand-in, not cryptography. Binding a
real Ed25519 verifier is a later step on the chosen construction.

## Airtime and power (planning figures, not measured)

Dispatch-contract PHY: SF7, BW125, CR4/5, 8 preamble symbols, explicit header,
CRC, LDRO off. The formula reproduces the US915 review's 128.256, 307.456 and
399.616 ms.

| Frame | Direct | Signature envelope v1 | Group MAC alternative (16 B) |
| --- | ---: | ---: | ---: |
| F8 DATA | 163 B, 266.496 ms | 232 B, 363.776 ms | 184 B, 297.216 ms |
| ACK | 68 B, 123.136 ms | 137 B, 225.536 ms | 89 B, 153.856 ms |

The largest envelope (363.776 ms) stays under a 400 ms dwell. A relayed
exchange costs the Repeater 0.589 s of transmit.

72-hour cases, D-098 currents and factors (118 mA transmit is the +22 dBm
planning bound; nothing lower is measured):

| GNSS | Exchanges/h | Copies | Nominal pack needed |
| --- | ---: | ---: | ---: |
| on (41 mA) | 15 | 1 | 9,000 mAh |
| on | 60 | 2 | 9,300 mAh |
| on | 60 | 4 (every F8 attempt) | 9,700 mAh |
| off | 15 | 1 | 2,700 mAh |
| off | 60 | 4 | 3,300 mAh |

Every case fits the assumed 13,400 mAh pack. Only GNSS left on pushes a case
past the 9,000 mAh D-098 target; relay traffic adds at most about 4.4 mA
(60 exchanges an hour, every frame sent 4 times). Not
modelled: signature-check CPU time on the nRF52840, the real transmit current
at the chosen power, GNSS duty, CAD and receive-rearm gaps.

## What the Repeater must adopt from the shared region profiles (I-155)

Not changed here. The shared plans landed with PR #350 in
`firmware/components/radio/include/opentrail/region_radio_plan.hpp`
(`RegionRadioPlan`, header-only): a board declares its own
`BoardBandCoverage` and asks `region_transmit_decision`. Adopting it in the
Repeater is on hold by the owner's order (2026-12-01). The Repeater needs:

1. its radio settings from the same versioned profile as the Heltec boards
   (REVIEW-US915 F2), not its own constants;
2. the dispatch contract (`repeater_dispatch_controller.cpp:78-95`, BW125/SF7
   only, 399,616 µs maximum frame) derived from that profile, with the airtime
   debit recomputed and unsupported profiles still refused;
3. the profile's channel plan and dwell rule (64-channel hybrid for the US,
   D-133/D-136), counted per physical transmission including relayed retries;
4. its transmit permission still off in the first US release (D-134).

## Still open

- Owner decision on the relay authority (below).
- A real Ed25519 verifier on the nRF52840 and its time per frame.
- Sender side: which frames go in an envelope and when (all group traffic
  once a Repeater is in the roster, or only after a direct failure).
- The roster carrying the Repeater and a per-member relay permission
  (`GROUP_PAIRWISE_V1.md` has no Repeater role yet; lifecycle v0 had one).
- Persistence and wiring: replay coordinator, P2/P3 budgets, a receive path
  on the P1-Pro, the radio profile above. Transmit stays refused.

## Owner question: who authorizes a relay?

| Option | Repeater holds | Cost per frame | Proves |
| --- | --- | --- | --- |
| A. Sender signs each relayed frame (this candidate) | Public keys from the signed roster | +69 bytes, about +97 ms on a full DATA frame | The exact sender, the exact bytes and the group |
| B. Group relay key (shared MAC) | One secret relay key per group | +21 bytes, about +31 ms | Some group member sent it; any member can pose as another, and a stolen Repeater can forge relay tags |
| C. Relay anything well-formed from roster aliases | Nothing secret | None | Nothing; anyone who hears an alias can spend the Repeater's airtime. Breaks D-026 (D4) |

Recommendation: A. It needs no new key, keeps the Repeater free of secrets,
matches D-026 (D4/D5), and the envelope still fits one frame within the
400 ms dwell.
