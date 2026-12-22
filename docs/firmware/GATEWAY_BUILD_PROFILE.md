# Gateway build profile (design note)

**Status:** design only, 2026-12-22 (OT-0613). Owner decision D-374: Trail gets a "gateway" build profile, worked on in parallel with V1. V1 never waits for it. Asked for by Trail-Server (SRV-211; `Portfolio/requirements/SERVER-V1.md`, "What Trail must provide", items 1 to 8). Nothing here is built yet.

## Why a Trail profile, not a separate gateway

The MeshTrail server runs a group as its admin (D-368). That means reading group texts and positions, sending group texts, and later adding and removing members and changing the group key. All of that is encrypted and signed by the board's own owners in this firmware:
- group pairs and roster signing;
- Packet-v1 counters;
- the stored records and their power-cut rules (F12).

A gateway with its own SX1262 driver and framing would have to re-implement all of that, and keep it in step with every protocol change. A raw "frame received / send frame" interface would hand the server ciphertext it cannot use, and would open a path around the board's security. So the gateway is this firmware, with the server in the place the phone has today.

## Shape

| | Phone build (today) | Gateway build |
|---|---|---|
| Owner | One phone, over Bluetooth (GATT, bonded) | The server, over Wi-Fi through Trail-Server's link module (GWIP) |
| Bluetooth | On | **Off** (frees RAM, and there is no phone) |
| Wi-Fi | Off | On, with lwIP |
| Radio, pairing, chats, groups, location | Same code | Same code |
| Boards | Heltec V4.2, V4.3 | Heltec V4 first (V4.2 or V4.3, `OPENTRAIL_BOARD`). ThinkNode G3 only after a board layer is written for it and it has been on a bench, as the V4.3 was (#613). |

It is a build profile of the Heltec V4 bench target, like `OPENTRAIL_V1_PRODUCTION` (A11 step 1), for example `OPENTRAIL_GATEWAY=ON`. It needs the radio runtime and refuses Bluetooth and every bench switch.

## The boundary: an internal queue at the companion-command level

Today the phone drives the board with companion commands over GATT: snapshots, actions, configuration, group commands, chat and location reads. The board answers with decoded results. `companion_nimble_gatt.cpp` admits each command into one configuration lane; the owners do the work (`companion_group_runtime`, `board_group_messages_runtime`, `board_direct_runtime`, `companion_location_owner`).

The gateway build keeps the owners and replaces only the transport:
- **Commands in.** An internal queue (one command at a time, as the GATT lane is today) takes the same semantic commands from the link task, for example: create group, invite, join with a code, send a group text, share location on or off, read the roster, read group positions. Later commands: remove a member, change the group key, send a marked-position note.
- **Events out.** A second queue carries decoded events: a group text from member X, a position from member X, a roster change, a delivery result, the radio state. They are the same records the phone reads today, as pushes instead of polls.
- **Link task.** Trail-Server's module owns the GWIP session, its crypto and the Wi-Fi TCP runtime. It talks to these two queues only. It never sees keys, frames or storage.
- **Ownership.** Today a board's owner is whoever holds the Bluetooth bond and passes the claim. The gateway build needs an owner proof that does not use Bluetooth, for example a pairing done once over USB at install. That is open question G-1 below.

Trail-Server defines its side of the boundary (its event and command list) against this note.

## RAM: what must be measured first

RAM, not flash, decides whether this fits. The current Link Test image is about 1.17 MB of a 4.9 MB app slot. The 2026-12-22 board A heartbeat on `bdba3d70` showed:
- internal free heap about 28 KB;
- DMA-capable free about 20 KB, with the largest block 10.7 KB;
- the lowest internal free since boot 25.8 KB.

RAM panics came from exactly this budget (I-347). Wi-Fi plus lwIP needs tens of KB of internal RAM even with PSRAM use enabled. Bluetooth off gives some back.

**Measurement plan.** PC builds first, then one device session with the owner's go-ahead.

1. Build three images from the same commit, each with its static RAM use from `idf.py size-components`:
   - a. today's Link Test image;
   - b. the same with Bluetooth off;
   - c. (b) plus Wi-Fi station and lwIP, with `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` and the Wi-Fi buffer counts at their minimum. It connects to one access point and holds one idle TCP connection.
2. On a bench board (open, restorable; the owner's go-ahead for the session), run each image for 15 minutes in each of two states:
   - idle;
   - a group of three with one group text every 30 s and positions on.

   Read from the heartbeat:
   - `heap internal_free`, `internal_minimum`, `dma_free` and `dma_largest`;
   - `app_stack minimum_free_bytes`;
   - `lora_link counters … spi_failed`;
   - any panic or `Failed to allocate`.
3. **Pass rule.** In (c) over both runs:
   - `internal_minimum` at least 16 KB;
   - `dma_largest` at least 8 KB (the radio HAL's DMA block and Wi-Fi's DMA buffers both live there);
   - `spi_failed=0`, no panic, and no Wi-Fi reconnects caused by allocation failures.

   If (c) fails, the next step is to find what in the group and chat state can move to PSRAM. Dropping features is not the next step.

## Open questions for Trail (later work, not V1)

These are recorded in the Portfolio issues list (I-457 to I-461, one per row) so V1 does not have to decide them now.

| ID | Question | Why it matters |
|---|---|---|
| G-1 | **Server ownership without Bluetooth.** How a gateway board is claimed and bonded to its server: a one-time USB pairing at install, and how a lost server hands over. | The owner proof today is the Bluetooth bond (SERVER-V1 items 1, 6, 7). |
| G-2 | **Member removal and group key change.** What V1 groups support today, and what the server needs: remove a member, then a new key the removed member never gets. | The server runs groups (SERVER-V1 item 8). |
| G-3 | **A reserved kind for marked-position notes.** Reserve a group frame kind and version now; build it later. | SERVER-V1 item 4; a kind taken later by something else would break the server. |
| G-4 | **Group size.** The roster and message-record budgets (`board_storage_budget.hpp`) are sized for small groups. Confirm the size the server needs, and what it costs in storage and airtime. | A park or a large search (SERVER-V1 item 5). |
| G-5 | **Tracker-only role.** A device that only reports its position into a group, with no phone. | SERVER-V1 item 3; another build profile of the same firmware. |
