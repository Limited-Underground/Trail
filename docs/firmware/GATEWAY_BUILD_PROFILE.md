# Gateway build profile (design note)

**Status:** design note 2026-12-22 (OT-0613); first step built 2026-12-23 (OT-0631, see "Step 1: the dev-0 link" below). Owner decision D-374: Trail gets a "gateway" build profile, worked on in parallel with V1. V1 never waits for it. Asked for by Trail-Server (SRV-211; `Portfolio/requirements/SERVER-V1.md`, "What Trail must provide", items 1 to 8).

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
| Boards | Heltec V4.2, V4.3 | Heltec V4 first (V4.2 or V4.3, `OPENTRAIL_BOARD`). ThinkNode G3: board layer built (`OPENTRAIL_BOARD=thinknode_g3`, US915; [THINKNODE_G3_TARGET.md](THINKNODE_G3_TARGET.md)), not yet on a bench. |

It is a build profile of the Heltec V4 bench target, like `OPENTRAIL_V1_PRODUCTION` (A11 step 1), for example `OPENTRAIL_GATEWAY=ON`. It needs the radio runtime and refuses Bluetooth and every bench switch.

## Step 1: the dev-0 link (built, not yet on a board)

D-385 set the first link: Trail-Server's plain development link **dev-0**, JSON text frames over a WebSocket on the LAN (`ws://<server>/api/gateway/link`, port 80, no authentication; Trail-Server `docs/contracts/gateway-link-dev.md`). [Step 3](#step-3-the-secure-link-ot-0722-built-not-yet-on-a-board) protects it. It carries decoded group texts and member positions only, so a real board can appear on the server's map. GWIP, with its own keys, replaces it later.

What is built:
- **Build flag** `OPENTRAIL_GATEWAY=ON` on the Heltec V4 bench target (V4.2 or V4.3). It turns on the radio runtime and Wi-Fi (`sdkconfig.gateway.defaults`, Wi-Fi and lwIP buffers in PSRAM where they can go). It refuses Link Test, the evaluations, the USB update path, V1 production and any release generation other than 0: a development build only.
- **Settings outside the checkout.** The Wi-Fi network, the server address and the gateway name come from a local file named by `-DOPENTRAIL_GATEWAY_SETTINGS=<file>` (`main/gateway_settings.cmake` documents its lines). On a ThinkNode G3 an optional `region=us915` line also sets its region ([details](THINKNODE_G3_TARGET.md#region-from-the-settings-file-ot-0665)). `gateway.settings.example` is a template with fake values. The build stops if the file is missing or inside the checkout, and `.gitignore` covers `gateway.settings`. The values go only into a generated header in the build folder. The image therefore holds the Wi-Fi password: it is a bench image, never published.
- **Gateway images stay local.** A gateway `.bin` (and its build folder) holds the Wi-Fi password. It is never committed, never attached to an issue or pull request, never listed for backup and never copied to cloud storage. Keep it only in the local build folder and delete it after the bench session.
- **Link code, host-tested** (`firmware/components/gateway`, `tests/host/gateway_link_dev0_tests.cpp`): the `hello`, `ping`, `position`, `position_gone` and `group_text` JSON objects, reading the server's `welcome`, `ack` and `error`, the WebSocket opening request and frames (RFC 6455, client frames masked), and an outbox that resends anything not acknowledged after 10 s or after a reconnect. It holds up to 16 texts and always has room for one position or stop per member and group. A newer position or stop replaces one still waiting for the same member and group. The server applies a repeated id once, so resending is safe.
- **Its own label.** The board screen shows `GATEWAY <version>` instead of `FW <version>`. The boot log's `lu_ident` line ends in `profile=gateway`, and the version is that of the gateway for its board in [`versions.json`](../../versions.json), for example `1.0.0-dev-6f8c8704`. The server gets it in the `hello` as `meshtrail-gateway 1.0.0-dev-6f8c8704`. Nobody can take it for a phone build at the bench.
- **Internal RAM for the radio** (first bench, 2026-12-23). The first gateway image looped at boot: the radio's SPI bus found no DMA memory (`ESP_ERR_NO_MEM` in `HeltecV4RadioHal::spiBegin`) before Wi-Fi had even started. Linking Wi-Fi and lwIP had left 50 KB less static internal RAM than the Link Test image. In the gateway image only:
  - Wi-Fi and lwIP code stays in flash (`CONFIG_ESP_WIFI_IRAM_OPT`, `_RX_IRAM_OPT`, `_EXTRA_IRAM_OPT` and `CONFIG_LWIP_IRAM_OPTIMIZATION` off; four static Wi-Fi receive buffers);
  - the link's outbox and the link task's stack are in PSRAM;
  - with `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`, the two board-pair state objects (`g_board_pairing`, `g_board_messaging`, about 83 KB, marked `EXT_RAM_BSS_ATTR`) and the static data Wi-Fi and lwIP allow there are in PSRAM. In the other images the attribute is empty and they stay where they were.

  Static internal RAM left over (DIRAM, `esp_idf_size`, same commit): Link Test 52,060 B, the first gateway image 2,080 B, the gateway image now 128,160 B. The boot log's `gateway: heap before_wifi` and `heap after_wifi` lines give the running numbers for the measurement plan below.
- **Link task** (`main/gateway_link_runtime.cpp`): joins the network, opens the link, sends `hello`, then sends what is due and reads the answers. After 30 s without sending anything it sends the contract's `ping`, because the server closes a link that is silent for 90 s. It reconnects after 5 s, backing off to 60 s, as the contract asks.
- **What it forwards.** Each pass of the app task hands new group texts and positions to the outbox, in the phone's place: texts the board took (`next_inbound`), each member's current position in each group (`any_pin_at`), when it moves or once a minute, and each stop (`any_stop_at`). The board keeps a text until the server acknowledges it, as it keeps one until the phone collects it (D-377). A text's id is made of its group, its sender and the sender's message number, so it stays the same across a restart and the server never applies it twice. A text the contract cannot carry is skipped. The member's name is the one in the group roster. When a roster is still to be read, a text or position of a member without a known name waits, for at most 12 seconds; without a name in the end it is "Member" and the first 4 bytes of the key in hex (I-522).

- **Positions per group** (OT-0680, built, not yet on a board). `hello` says `positionGroups: true`. A position counts only for the group it was shared in, so someone sharing in two groups goes out twice, each with its `group`.
  - `heardAgo` is the time since the board received the position, not the age of the GPS fix. It is worked out at each send, so a message that waited through an outage has its true age.
  - When a member stops sharing in a group, `position_gone` goes out. A position that only got old, or that the board dropped at its age limit, never causes one.
  - After every `welcome` the board gives the server each current position and each stop again.
  - The board keeps a stop in RAM only. If it restarts before the server acknowledged it, the server keeps the last place, with its age.
  - Trail-Server must know the field first. An older server answers `position_gone` with an error, and the board drops the message.

What step 1 does not do yet:
- **Bluetooth stays on.** The board is set up and joins its group from its phone, as any board does, and keeps doing so with the gateway image. This leaves G-1 open on purpose. Turning Bluetooth off and the RAM measurement plan are still to do.
- The gateway collects the texts it has forwarded, so a phone connected to a gateway board does not see them in its chat list.

**Next gate:** a bench session with the owner: a Heltec V4 with the gateway image, set up and in a group with a second board, appears on TS-002's map with its position, and a group text from the second board shows on the server.

## Step 2: the server's group commands (built, not yet on a board)

[Gateway link commands (dev-1)](GATEWAY_LINK_COMMANDS.md) is the contract. In the gateway image only:
- **One group implementation.** `OwnerGroupPort` (`firmware/components/gateway`) turns each command into the operation a phone administrator uses today and gives it to the same group owner, on the same task and storage. `group.remove` uses the path a member's own Leave takes on the administrator's board (D-337). The keys stay on the board.
- **In place of the phone's authority.** The owner accepts work only from a live, admitted phone. `ServerAuthority` stands in for it only while a server command runs; at any other time the phone's own rules apply unchanged. This is what G-1 has to replace: on the plain link there is no sign-in, so whoever controls the server end administers the gateway's groups.
- **Two tasks.** The link task reads a command and puts it in a queue of four. The app task runs one per pass and hands back the result. The queue, the results and the remembered ids are in PSRAM.
- **Events.** A stored roster is compared with the last one, and each difference goes to the outbox as `member.joined`, `member.left` or `group.ended`.
- **Log.** Each command logs its kind, whether it went well, its time in ms, the app task's lowest free stack and `internal_minimum`. It never logs a name, a text, an invite or a key.

### Trying the commands without the server

`tools/gateway_link_client.py` is the server's end of the link on a PC. The board connects to it, and the commands are typed in a terminal. It shows an invite as a QR code on a page only this PC can open (with `segno` installed). With `--server` it passes positions and texts on to a real server, which sees a dev-0 gateway.

```powershell
python tools/gateway_link_client.py --port 8090 --server ts-002.lan
```

Build the gateway image with a settings file whose `server_host` is the PC's LAN address and `server_port` is 8090. Windows may ask once to let Python accept connections: allow private networks only. Type `help` for the commands.

**Private texts with one member** ([contract](GATEWAY_LINK_COMMANDS.md#direct-messages)) need a gateway image with `OPENTRAIL_SERVER_DIRECT=ON` and `OPENTRAIL_SERVER_DIRECT_BENCH_LINK=ON`, a member's board with `OPENTRAIL_SERVER_DIRECT=ON`, and the client started with `--direct`. The link is not protected, so use made-up texts only. The client never passes them on to a server. Type `dstatus` for a member before the first `dsend`.

### Bench table

Devices: the gateway board (Heltec V4.3, gateway image), a phone with its own board, the PC with the client, and the server. Before step 1, both boards run images that can be restored.

**Each board needs its own identity first.** A Heltec makes it when its paired phone asks about groups, which the app does right after it connects (OT-0663). So connect a paired phone once to each new or erased Heltec before step 2; the serial log then says `board identity: created`. Pairing the two boards with each other is no longer needed. Without an identity `create` answers `unavailable`, and a server command never makes one. A board that has one keeps it; clearing only `ot_state` keeps it too, a factory reset or a full erase removes it. A ThinkNode G3 makes its identity itself (`THINKNODE_G3_TARGET.md`).

| Step | Device | Action | Info |
|---|---|---|---|
| 1 | PC | Start the client with `--server`. | "waiting for the gateway board on port 8090". |
| 2 | Gateway board | Flash the gateway image and restart. | The client shows "connected (meshtrail-gateway <version>, dev-1)", then "passing positions and texts on". Note `heap after_wifi` in the serial log. |
| 3 | PC | `list` | The groups the board already holds. With 4 groups there is no room for a new one. |
| 4 | PC | `create "Bench server" optional` | OK, version 1. `list` shows it with 1 member, administrator. `unavailable` means the board has no identity yet: pair it once (above). |
| 5 | PC | `invite "Bench server"` | A QR code opens in the browser. It lives 3 minutes. |
| 6 | Phone | Scan the QR code in the app and join, with sharing on. | Nothing to press on the gateway. The client shows `member.joined`. |
| 7 | PC | `roster "Bench server"` | Two members. The phone's member becomes "connected" within a minute or so. |
| 8 | PC, Phone | `roster` with the phone's board beside the gateway; carry it to another room, wait for a text or position from it, `roster` again. | A signal in dBm with its age. Weaker (further from 0) from the other room, and the age starts again. No signal is shown for the gateway itself. |
| 9 | PC | `send "Bench server" Hello from the gateway` | OK with a number. The text appears on the phone; nobody accepts anything (D-375). |
| 10 | PC | `delivery "Bench server"` | Delivered to 1 of 1. |
| 11 | PC | `again` after another `send` | The same number again, and the phone shows that text once. |
| 12 | Phone | Send a group text. | It shows in the client and on the server. |
| 13 | Phone | Move, or wait a minute, with a GPS fix. | The position shows in the client and on the server's map. |
| 14 | PC | Leave the client alone for 3 minutes. | The link stays open (the board's 30 s ping). |
| 15 | PC | `drop` | The board reconnects by itself in about 5 s. |
| 16 | PC | `remove "Bench server" NAME` | OK, a new version, then `member.left`. The phone shows it is no longer in the group. |
| 17 | PC, Phone | `invite` again (`busy` until the first invite is 3 minutes old), join again, then `end "Bench server"`. | The client shows `group.ended`; the phone shows the group ended. |
| 18 | PC | `delivery "Bench server" 0`, then `forget "Bench server"` once it says 1 of 1. | `list` no longer shows the group. |
| 19 | Gateway board | Read the serial log. | Every `internal_minimum` at least 16384, `spi_failed=0`, no panic. Note the longest `ms=`. |

## Step 3: the secure link (OT-0722, built, not yet on a board)

Built to the design in Trail-Server `docs/contracts/gateway-link-security-proposal.md`; its rules move to "The secure link" in `docs/contracts/gateway-link-dev.md` there. The link is TLS to the server's own certificate, and the board shows the server its own key. It is on only when the settings file has both lines; without them the plain link works as before.

```
server_cert=<PEM file with one or two certificates: current, and next>
gateway_key=<64 hex characters>
```

- **The settings step** (`main/gateway_settings.cmake`) refuses:
  - one line without the other;
  - a key that is not 64 hex characters, or is the design's public example;
  - a certificate file with a private key in it, also one labelled as a certificate, or with anything but one or two certificates.

  A relative path starts at the folder of the settings file. No message shows the key or the path. The port is 8443 unless `server_port` says otherwise; take a `server_port=80` line out.
- **The certificate check** (`gateway_tls.cpp`, on Mbed TLS): the server must show exactly one of the certificates in the settings, byte for byte, and prove it has the private key. One that is only signed by a trusted certificate is refused. The host name and the dates are not checked, and no server name is sent. The board speaks TLS 1.2; the server's port must allow it.
- **What the link may carry** (`LinkGuard` in `gateway_secure_link.hpp`): with a certificate in the settings nothing is said or taken before the check, so the board never falls back to the plain link and takes no command over it. The key goes into `hello` only inside TLS. The link counts as secure when the certificate was checked and `welcome` came; no field from the server changes that.
- **`key_refused`:** the board closes the link and waits 60 s before each new try, until the server takes the key. After any other loss it is 5 s, backing off to 60 s, as before.
- **Private texts** are offered on a secure link in an image with `OPENTRAIL_SERVER_DIRECT=ON`, which stays off in normal images.
- **Asking to join** is taken only on a secure link, in an image with `OPENTRAIL_GROUPS_NEARBY=ON` (OT-0744), which is also off by default ([contract](GATEWAY_LINK_COMMANDS.md#asking-to-join-built-not-yet-on-a-board)). `OwnerJoinPort` gives the four commands to the board's own groups nearby code; `JoinWatch` looks twice a second for requests that came or ended.
- **Memory:** the TLS buffers (about 20 KB), the certificates and the link task's larger stack (16 KB) are in PSRAM. Every gateway image now lets Mbed TLS allocate in PSRAM, also one without the two lines.
- **Log line for the bench**, after each handshake, without secrets: `tls ok certificate=1 handshake_ms=… internal_lowest=… internal_minimum=… stack_free=…`. `internal_lowest` is the lowest free internal memory during that handshake, `internal_minimum` the lowest since the start, `stack_free` the link task's least free stack. `certificate` is 1 for the current one and 2 for the next. Another word instead of `ok` says why it failed: `certificate_refused`, `bad_settings`, `no_memory`, `timed_out` or `failed`.
- **Who can read the key:** anyone with the image, the build folder or the board's flash. The answer is to withdraw it on the server.
- **Host tests:** `gateway_tls_link_tests.py` runs the board's TLS and link code on a PC against a stand-in server, with certificates and keys made at run time and the Mbed TLS version of ESP-IDF 6.0.2.

**Build figures** (ESP-IDF 6.0.2, made-up settings, `esp_idf_size`):

| Image | App size | Free in its slot | Static internal RAM left |
|---|---|---|---|
| Heltec V4.3, plain link, before this change | 1,723,472 bytes | 67% | 120,272 bytes |
| Heltec V4.3, plain link | 1,724,112 bytes | 67% | 120,272 bytes |
| Heltec V4.3, secure link | 1,768,720 bytes | 66% | 120,176 bytes |
| Heltec V4.3, secure link and private texts | 1,794,512 bytes | 65% | 113,680 bytes |
| Heltec V4.2, secure link | 1,767,936 bytes | 66% | 120,176 bytes |
| ThinkNode G3, plain link | 1,695,184 bytes | 59% | 231,198 bytes |
| ThinkNode G3, secure link | 1,739,616 bytes | 58% | 231,102 bytes |

TLS adds about 45 KB of flash. What a handshake takes at run time is only known from a board.

### Bench table for the secure link

Devices: the gateway board (Heltec V4 or ThinkNode G3), a second board with its phone, and the server with its TLS port. The previous image can be restored. The settings file stays outside the checkout; the built image holds the key, so it stays private.

**Going back to a plain image:** once a gateway has connected with its key, the server refuses its name on the plain port (`not_allowed`), also after the key is withdrawn. To let a board with a plain image back in under the same name:

1. While that gateway is not connected, open Gateways on the server's admin page, "Manage" on it, then "Remove from the list". This forgets its key, label, note and connection history.
2. With "Ask me first" on, allow it again as a new gateway.

Going back to the secure image later needs a new key, so a new build.

| Step | Device | Action | Info |
|---|---|---|---|
| 1 | Server | Add a gateway. Save its key and the certificate for the settings file. | The server shows the key once. |
| 2 | PC | Add `server_cert` and `gateway_key` to the settings file and take `server_port=80` out. Build. | The build says "secure link, 1 server certificate(s)". |
| 3 | Gateway board | Flash and restart. Read the serial log. | `gateway started … secure=1`, `tls ok certificate=1 …`, `link open`, `link welcome … secure=1`. Note `handshake_ms`, `internal_lowest` and `stack_free`. |
| 4 | Server, Phone | Bring the board to four groups. Then close the link from the server ("Reconnect"). | It comes back in about 5 s. **`internal_lowest` at least 16384** with four groups. No panic, `spi_failed=0`. |
| 5 | Phone | Send a group text and share a position, before and after a reconnect. | Both arrive at the server once. |
| 6 | Server | Send a group text and an invite from the admin screen. | They work over the secure link. |
| 7 | Server | Withdraw the key. Wait three minutes. | "the server does not take this gateway's key", then one try every 60 s. |
| 8 | Server, PC | Add the gateway again, build with the new key, flash. | As step 3. |
| 9 | Server | Stop it for two minutes, start it. | The board retries (5 s to 60 s) and comes back. |
| 10 | PC | Build with another certificate than the server's, flash. | `tls certificate_refused`. The board does not appear on the server, also not over the plain port. |
| 11 | PC | Build with the right settings again, flash, leave it running for an hour. | One link, no reconnects, `internal_minimum` at least 16384. |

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
