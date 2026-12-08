# MeshTrail V1 location sharing

Design for F10/A7 and requirements 6 and 7. D-155 accepts the design decisions below and selects phone GPS for V1. [Milestone #102](https://github.com/Limited-Underground/Trail/issues/102) · [Consent #119](https://github.com/Limited-Underground/Trail/issues/119) · [Protected location #120](https://github.com/Limited-Underground/Trail/issues/120) · [Acceptance checklist](../testing/OT-176-LOCATION-SHARING-ACCEPTANCE-CHECKLIST.md)

## Group consent (requirement 6)

The admin chooses the policy. The board applies the current signed roster and the app shows the verified rule before joining. [Group pair design](GROUP_PAIRWISE_V1.md)

| Rule | Join choice and effect |
| --- | --- |
| Off | Join or cancel. Group location stays disabled for every member. The board cancels queued positions and clears pins when it installs an Off roster. |
| Preferred | Share and join, or join without sharing. Either choice can complete admission. A member who declines may receive permitted positions and choose to share later. |
| Required | Agree to share or cancel. Refusal leaves the person outside the roster. Wait for a fresh fix from the phone GPS before finishing admission. The app shows what it needs and offers Cancel. |

Bind consent to the exact join and signed rule. Keep the fix on the phone until membership and recipient authority are active. The protected join exchange can report source readiness without coordinates. A changed rule or audience clears queued copies and requires new consent when sharing would continue under the change. The matching roster update that completes the original join carries that join's consent into the new member state. Stop local sending immediately when consent is withdrawn. Leaving or removal invalidates the affected member's state and preserves other pairs. During a partition, show the change as pending for disconnected members. Their boards apply the signed change on receipt. D-059 limits eligible recipients to members heard from with the current roster within 10 minutes. Revisit a shorter authorization lease only if a tighter remote cutoff is needed.

When a member stops sharing under Required or declines a switch to Required, stop sending immediately. Keep their roster entry and pause group participation until they consent or leave. After consent, a temporary loss of phone GPS or app visibility still allows ordinary text.

Older app data uses two rules and forced sharing at join. Read the old values during migration and collect fresh consent before enabling location.

## Direct consent (requirement 7)

Offer Share when accepted to the inviter and Share back to the recipient. Each starts off. Hold pending choices locally and bind them to the exact authenticated invitation. Once both boards confirm the conversation is ready, each direction may start independently. Cancel, decline, expiry or loss of the app, board or conversation context invalidates the pending choice. A retained acceptance receipt cannot reactivate sharing. At any point in an active [direct conversation](DIRECT_CONVERSATIONS_V1.md), either person may start or stop their own sharing. Closing or blocking cancels pending positions and clears pins for that conversation.

## Phone GPS, lease and privacy

The MeshTrail App uses the phone's GPS. The Heltec V4 needs an add-on for onboard GNSS, which can be added later. Ask for foreground location permission after the person chooses to share. Keep GPS sampling scoped to the visible app and the selected conversation or group. Direct invitations collect intent only. A Required group join may check for a fresh fix after consent while keeping coordinates on the phone.

Once the audience is authorized, the app rounds coordinates to four decimal places and sends the latest fresh position over the protected Bluetooth link. Each update is bound to the current app attachment, lease and audience. The board owns a 15-second lease, renewed every five seconds by the authorized, visible app while permission and a fresh phone fix remain available. The board checks fix age and elapsed time using its own monotonic clock after admission. Renewing a lease cannot make an old fix fresh.

Stop sampling and clear outgoing phone state when the user stops sharing, revokes permission, turns off phone location, backgrounds the app or loses the board link. Send a protected stop when possible. The board cancels pending positions when it observes a stop or authority loss. The lease bounds any delay if it cannot receive the stop. Require explicit Resume after a background or link pause. At launch the board must still have a valid lease, a fresh fix and the exact active audience.

Show **Allow phone location** when permission is missing and **Turn on phone location** when location services are disabled. Show **Waiting for phone GPS** while a permitted phone has no fresh fix, **Sharing** while the board confirms an active lease and a fresh position, **Paused** when sharing needs Resume, and **Off** when consent is absent. A GPS or permission change cannot turn sharing on by itself.

Keep the latest fix and each received position only in bounded memory. Discard raw coordinates after rounding for transmission. Exclude coordinates and location history from logs, F11, exports and durable inbox. Show live coordinate details only while current scope authority permits it. Review external copy and open actions under [coordinate details #121](https://github.com/Limited-Underground/Trail/issues/121).

Send protected best-effort positions and stop events per eligible pair. Check consent, scope, epoch, fix age and radio budget before launch. Coalesce updates and prioritize text, rekey and roster traffic. Use durable replay admission and receiver freshness proof before showing a pin. Show a received pin as stale at 150 seconds and remove it by 240 seconds. Stop clears a pin on receipt. If the stop is lost, expiry clears it. Require fresh consent after rekey or authority loss.

## Protected phone commands in the Link Test candidate

The profile 5 Command and Stream use the existing authenticated owner,
selected configuration session, Ready snapshot, nonce and exchange fence.
The location request kind is 0x0a. The 112-byte body starts with version 1,
operation, scope kind and slot. The rest is big-endian scope ID, generation,
lease, monotonic sample ID (all 8 bytes), fix age in ms, signed latitude and
longitude in E4 (all 4 bytes), then the 32-byte admin fingerprint and 32-byte
roster digest. A group uses slot 0 through 3 and the current roster version
for its generation. A direct scope uses slot 255 and zero roster fields.

Operations 1 through 5 mean Consent, Start, Renew, Stop and Withdraw. Only
Start and Renew can include a fix. Renew can reuse an already admitted fix
with zeroed fix fields. Consent, Start and Withdraw use a zero lease field.
The 28-byte reply (kind 0x8c) echoes version, operation, status (1 accepted,
2 denied, 3 unavailable), a reserved zero, scope ID, generation and lease.
Only a successful Start or Renew returns a lease ID. A repeat cannot obtain
a new result or extend the lease.

The Link Test resolves a group scope against the current trusted signed
roster without a storage write. Consent, lease and fix occupy bounded RAM
and add zero NVS entries.

## Direct location in the Link Test candidate (requirement 7)

A direct scope ID is the first 8 bytes of the conversation's scope (the
`scope` field that OTDC read returns), read little-endian. Its generation
is the conversation's current traffic generation from OTDC read. The board
verifies a direct scope only when exactly one accepted conversation has
that ID and that current traffic generation. Each rekey starts a new
generation, so sharing needs fresh consent after it.

While the phone's lease is current, the board sends its own position to
the peer at once, then at most every 60 s. When the lease ends and a
position went out, it sends one stop. Each frame is a direct OTLP frame
inside the conversation's Packet-v1 lease, the same lease that carries
text. Only one DATA waits at a time. A position or stop never starts while
a text waits. A text sent while a position waits answers busy for a few
seconds. A location frame uses message IDs with the top bit set, and phone
text IDs with that bit are refused. Since I-213 location IDs stay in
0x80000001 to 0xbfffffff; collected receipts use 0xc0000001 and up
([direct conversations](DIRECT_CONVERSATIONS_V1.md#collected-receipts-i-213-d-264)).
Text and receipts go before a position. Location frames never enter the
phone's delivery records or text inbox. A location frame has one attempt
and a short expiry. Losing it ends only that frame, never the text lease.
The board receives a position only when it names this conversation's scope
ID. It keeps the peer's latest position in RAM for the live conversation.
The pin is current until 150 s old, stale until 240 s, then gone. A stop
clears it, as do End, Block, closing the conversation on the radio and any
new traffic generation. Logs show counts only: `location sent total=n` and
`location received total=n`.

Not built in this candidate: the separate receiver freshness grant. Like the
group candidate (I-212), the shown age relies on the frame's fix age,
Packet-v1 replay admission and local aging. In the MeshTrail App the choice
made with the invitation starts sharing only once the chat is Ready and open
on screen, and leaving the chat withdraws consent.

The phone polls the pin with OTDC operation 14 (`location`). The request
uses the poll layout: slot, three zero bytes, u64 generation and a zero u32
message ID (24 bytes). An ok answer is 32 bytes. After the 8-byte header,
the body holds the slot, the pin state (1 current, 2 stale), two zero
bytes, the u64 generation, the u32 age in seconds, then the i32 latitude
and longitude in E4, all little-endian. Busy means no position is held.
Stale means the slot or generation is no longer current. Unavailable means
the board has no radio route. The codec refuses an age of 240 s or more, a
pin state that does not match the age and coordinates out of range. The
shared vectors are in `tests/fixtures/companion_direct_configuration_v1.tsv`.
One conversation uses the radio at a time (I-190), so pins exist only for
the live conversation.

## Radio fit and acceptance

D-133 and D-136 select the US 64-channel, 125 kHz hybrid route on 902.3–914.9 MHz, pending exact qualification. D-135 sets the separate 925.1 MHz/500 kHz interim bench. D-134 keeps Repeater transmit off in the first US release, and D-138 requires fresh pairing on the hopping profile.

Estimated full payloads are 138 B for a group position, 118 B for a group freshness grant, 92 B for a direct position and 72 B for a direct grant. Each fits D-137's 236 B size cap. At modeled SF7/125 kHz the group position takes about 226 ms and the grant about 200 ms. Six active members use about 12.8 aggregate RF seconds per 120 s for 30 positions and 30 grants before other traffic, hopping and contention. Use a nominal 120 s interval and keep D-058's 60 s minimum between group updates. The qualified scheduler may defer or drop location and must preserve the existing pairing and F5 deadlines. If 112 ms is confirmed as a burst ceiling, these intact frames fail the airtime check. Bring the owner costed framing and cadence options if the qualified burst limit or measured load cannot carry the design. Enable location only once it fits the qualified profile.

Verify the consent matrix, including Required refusal, all four direct choices, phone permission denied or revoked, stale or unavailable phone fixes, background or Bluetooth loss, immediate local stop and a delayed or missing stop receipt. Observe two real boards and phones, then measure the six-member load on the qualified profile. Record eligible deliveries, forbidden deliveries, age, congestion drops and launches after local revocation. Keep interim bench evidence separate from hopping measurements.
