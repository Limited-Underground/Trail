# MeshTrail project fact sheet

Status date: 2026-12-29

## Identification

| Field | Current value |
| --- | --- |
| Project name | MeshTrail |
| Umbrella identity/domain | Limited Underground / `limitedunderground.com` |
| Repository | https://github.com/Limited-Underground/Trail |
| License | Apache License 2.0 |
| Legal applicant/payee | To be confirmed before any application or acceptance |
| Current phase | Working on the bench; field test open; not released |

`OpenTrail` and `OT-` remain in technical identifiers. Use MeshTrail in applications.

## One-sentence description

MeshTrail is an open-source project for sharing messages, location and status
directly between the people in a group, using a phone paired with a small LoRa
radio board.

## The problem

Small groups on trails, at camps, on rural property, at outdoor events or in
volunteer field work need to keep in touch and know where everyone is. MeshTrail
does that directly between their radios. It does not depend on cell service and
works the same with or without it. It needs no internet service, account or central
server.

## Current evidence

On the bench, with Heltec V4 boards and two Android phones, as stated in the
[repository README](../../README.md#current-status):

- pairing a phone with its board;
- one-to-one chats and groups of up to six people, joined by QR code (groups were
  tried with three boards);
- typed texts, quick messages and location sharing; and
- encryption and authentication of chats and group messages between boards.

Public GitHub Actions run the host tests on each change.

The August 2026 soak (300 of 300 messages in five hours), quoted in older versions
of this packet, ran on **MeshCore** firmware. It says nothing about MeshTrail's own
radio link. Do not use it as MeshTrail evidence.

## What is not yet proven

- The field test for range and endurance is open. No range is claimed.
- A full six-person group has not been tried with six boards.
- Secure boot and encrypted storage are not switched on in the boards yet.
- Acceptance on two phones with the signed app, and the tester package, are open.
- There is no iPhone app and no public release.
- No hardware is production-supported.

## Why the work is open

Open development lets anyone check protocol choices, hardware evidence, failures
and how support is used.

## Safety and privacy boundary

MeshTrail is a supplemental communication aid. It cannot guarantee delivery,
location accuracy, range or rescue. Public evidence leaves out precise locations,
personal identifiers, device addresses and secrets.

## Near-term support request

Matching boards for one full six-person group plus spares, and hardware for the
field test. See the [hardware request](HARDWARE_SUPPORT_REQUEST.md) and
[budget](BUDGET_AND_MILESTONES.md).
