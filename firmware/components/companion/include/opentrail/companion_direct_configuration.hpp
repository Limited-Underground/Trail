#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/companion_configuration_codec.hpp"

namespace opentrail::companion {

// OTDC v1: the protected app's commands for conversations outside a group
// (F9/A6). The payload rides inside a negotiated OTC0 configuration frame.
// Wire validation only: the board's DirectConversationOwner decides authority.
// Carried on negotiated profile 5 (OTC0 minor 5) as kinds 0x0c and 0x90.
inline constexpr std::uint8_t kConfigurationDirectCommandKind = 0x0c;
inline constexpr std::uint8_t kConfigurationDirectResultKind = 0x90;
inline constexpr std::size_t kDirectConfigurationHeaderBytes = 8;
inline constexpr std::size_t kDirectConfigurationIdentityBytes = 32;
inline constexpr std::size_t kDirectConfigurationConversations = 8;
inline constexpr std::size_t kDirectConfigurationBlocked = 16;
inline constexpr std::size_t kDirectConfigurationMaxTextBytes = 90;  // OTXT, one frame (D-060)
inline constexpr std::size_t kDirectConfigurationAttemptBytes = 16;
inline constexpr std::uint8_t kDirectConfigurationApprovalKindMax = 8;
inline constexpr std::uint32_t kDirectConfigurationApprovalWindowMs = 300000;  // D-110

enum class DirectConfigurationOperation : std::uint8_t {
    begin = 1,         // role + code: start an invitation attempt
    review = 2,        // read the peer the authenticated attempt reached
    accept = 3,        // binding: local consent for exactly that peer and scope
    decline = 4,
    finish = 5,        // binding: busy until both boards have committed
    // slot: conversation state and current traffic generation. ok: slot,
    // state, name size, 1 reserved, u64 generation, binding, then (D-287) the
    // other device's own name when this board holds one for exactly that
    // binding (accepted, ready or ended only): 0 to 44 bytes, so 84 to 128
    // bytes in all. The name came inside the conversation's authenticated session.
    read = 6,
    end = 7,           // binding: the keys are deleted at once
    block = 8,         // binding
    unblock = 9,       // peer
    read_blocked = 10, // block slot
    send = 11,         // slot + generation + message id + text
    // The phone's polls (F9, like F8's group chat). Request: slot + generation
    // + message id, no text. received: the id is the cursor (the last receive
    // serial the phone has, 0 for none); ok returns the next text with its
    // serial in the id field, busy means nothing new. delivery: the id is a
    // sent message; ok returns its phase. Other statuses carry no body.
    // I-213 (D-264): the received ok body is slot, 3 reserved, u64 generation,
    // u32 receive serial, u32 sender message id (the id the other phone gave
    // the text: 1 to 0x7fffffff), then the text. The phone keeps the sender id
    // to drop a resent copy and names it in collected.
    received = 12,
    delivery = 13,
    // Requirement 7: the peer's latest position in this conversation. Request:
    // the poll layout with message id 0. ok (32 bytes): slot, pin state (1
    // current, 2 stale), 2 reserved, u64 generation, u32 age in seconds, i32
    // latitude E4, i32 longitude E4. busy: no position held.
    location = 14,
    // I-213 (D-264): the phone has stored the received text whose sender
    // message id is named (poll layout; the id is 1 to 0x7fffffff). Plain
    // answer: ok, the board holds a receipt for the other board (holding the
    // same id twice is ok and takes one place); busy, no room yet, ask again
    // later; stale or unavailable as the polls; refused for anything else.
    collected = 15,
    // D-271 (DESIGN.md 3.1): the board's approval slots, which replace every
    // button press. approval: no body; ok returns the oldest open slot of this
    // phone owner (attempt 16, kind 1, 3 reserved, u32 remaining ms, local key
    // 32, peer key 32, value 32), busy means none. approve: attempt 16, kind 1,
    // 3 reserved, peer 32, value 32; ok approved it, stale means no open slot
    // with that attempt (ignored), refused means a field differed (the slot is
    // closed), expired means its time ran out. reject: attempt 16; ok closed
    // it, stale and expired as approve. The fields come from the card the
    // person tapped, never from a second read.
    approval = 16,
    approve = 17,
    reject = 18,
    // D-271 checkpoint 2 (DESIGN.md 4.1-4.3): people nearby. Names are claims
    // (never authenticated); tokens are one-time commitments to a key.
    // search: action (1 start a search for people, 2 stop), 3 reserved. Plain
    // answer: ok; busy, the board's probe limit (6 per 10 minutes) holds it.
    search = 19,
    // heard: index 0-15. ok: index, flags, name size, 1 reserved, probe ID 4,
    // salt 8, token 10, 2 reserved, name 20 (zero padded). busy: no entry.
    heard = 20,
    // ask: probe ID 4, salt 8, token 10, 2 reserved, from the card tapped (a
    // person the current search heard). Plain answer: ok, the request is out;
    // stale, not a person this search heard; refused, no public name; busy,
    // no secure random bytes yet.
    ask = 21,
    // outgoing: no body. ok: state (1 waiting, 2 answered: the pairing reached
    // the picked key, 3 no answer), 3 reserved. busy: no request.
    outgoing = 22,
    // requests: index 0-2. ok: index, name size, 2 reserved, request id u32,
    // remaining ms u32, name 13 (zero padded), 3 reserved. busy: no entry.
    requests = 23,
    // answer: request id u32, action (1 accept, 2 not now, 3 mute), 3
    // reserved. Plain answer: ok; stale, no such waiting request; busy, the
    // last accepted pairing has not started yet.
    answer = 24,
    // start: no body. ok: a pairing to start now: role (1 starts, 2 joins),
    // name size, again 1 (D-295: 1 when this pairing starts a chat again
    // with a contact; the phone runs it without asking; D-296: the side that
    // asked gets no name, name size 0), 1 reserved,
    // code u32, remaining ms u32, the other side's claimed name 20. The phone
    // then sends begin with that role and code. busy: none.
    start = 25,
    // D-295 Remove from contacts: peer 32. Plain answer: ok, this board no
    // longer trusts that device (also when it did not); refused, a chat with
    // it is still on this board (end it first); unavailable, not saved.
    forget = 26,
    // D-295 "Only my contacts can ask to chat": action 1 (0 read, 1 off, 2
    // on), 3 reserved. ok: on 1 (0 off, 1 on), 3 reserved; unavailable, not
    // saved or not readable (the board then treats it as on).
    contacts_only = 27,
    // D-296 start a chat again with a contact, without a search and also
    // while either side is not discoverable: peer 32. The request goes
    // straight to that device, tagged with the pair's contact secret; follow
    // it with outgoing and start as after ask. Plain answer: ok, the request
    // is out; unavailable, a contact whose contact secret has not been
    // exchanged yet (the two must chat once more, nearby); stale, not a
    // contact here (removed or blocked); refused, no public name; busy, no
    // secure random bytes yet, or its request counter (D-304) not saved.
    again = 28,
    // D-309 (I-340) Block from Contacts without an open chat: peer 32. With a
    // chat with that device it blocks the chat (as block); without one it
    // blocks a device this board trusts (a contact). Plain answer: ok
    // (also when blocked already); refused, a device this board does not
    // know; full, the block list is full; unavailable, not saved.
    block_key = 29,
    // I-538 (D-416, feature bit 19): End chat that leaves location sharing
    // alone. Binding. Plain answer: ok, ended (also when it was already): with
    // either person sharing the chat's link stays, for location only, and read
    // shows state 5; else the keys are deleted as by end. Others as end.
    end_chat = 30,
    // I-538: open an ended chat again on its own link. Binding. Plain answer:
    // ok; stale, no ended chat with that binding (start it again, 28).
    reopen = 31,
    // I-563 (D-428, feature bit 22): send an urgent text; body as send. It goes
    // before every regular text this board holds: those of its own chat are
    // dropped and read failed, so the phone sends them again later. With all
    // places taken it takes the newest regular text's place, in any chat. With
    // another frame of its chat on the air it is held and goes next. Plain
    // answer: as send; ok also when the same id is held or on the air already;
    // busy only when every place holds an urgent text.
    send_first = 32,
};

// Same order as DirectResult.
enum class DirectConfigurationStatus : std::uint8_t {
    ok = 0, busy = 1, refused = 2, blocked = 3, full = 4, expired = 5, stale = 6, unavailable = 7,
    // I-414: review, accept or finish of a chat by code the other person declined.
    declined = 8,
    // I-539, only toward an app with feature bit 20 (another app reads refused,
    // and busy for try_later).
    // Review, accept, finish: the two boards did not have the same code.
    wrong_code = 9,
    // Review: only a board with older firmware answered this code.
    other_needs_update = 10,
    // Begin of a chat by code: too many wrong codes in the last 30 minutes.
    try_later = 11,
};

enum class DirectConfigurationState : std::uint8_t {
    empty = 0, waiting_for_peer = 1, accepted = 2, ready = 3, ending = 4,
    // I-538: ended by the person; its link carries location until both have
    // stopped. Only toward an app with feature bit 19 (others read 2 or 3).
    // The generation is 0 while the link has no keys yet.
    ended = 5,
};

// delivered: the other board ACKed it. collected (I-213): the other phone
// stored it and its receipt came back; never goes back to delivered.
enum class DirectConfigurationDelivery : std::uint8_t {
    queued = 1, delivered = 2, failed = 3, unconfirmed = 4, collected = 5,
};

// Phone text message ids: 1 to 0x7fffffff. The board's own frames use the top bit.
inline constexpr std::uint32_t kDirectConfigurationTextIdLimit = 0x80000000U;

struct DirectConfigurationBinding {
    std::array<std::uint8_t, kDirectConfigurationIdentityBytes> peer{};
    std::array<std::uint8_t, kDirectConfigurationIdentityBytes> scope{};
    bool operator==(const DirectConfigurationBinding& other) const {
        return peer == other.peer && scope == other.scope;
    }
    bool operator!=(const DirectConfigurationBinding& other) const { return !(*this == other); }
};

struct DirectConfigurationText {
    std::uint8_t slot{0};
    std::uint64_t generation{0};
    std::uint32_t message_id{0};
    std::uint32_t sender_id{0};  // received ok only: the other phone's message id
    std::uint8_t size{0};
    std::array<std::uint8_t, kDirectConfigurationMaxTextBytes> bytes{};
};

// Requirement 7: a received position. Never logged.
struct DirectConfigurationLocation {
    std::uint8_t slot{0};
    std::uint64_t generation{0};
    bool current{true};  // false: stale (750 s and older, D-288); gone at 1200 s
    std::uint32_t age_seconds{0};
    std::int32_t latitude_e4{0};
    std::int32_t longitude_e4{0};
};

// D-287: the other device's own public name in a read ok (size 0: none held).
inline constexpr std::size_t kDirectConfigurationPeerNameBytes = 44;
struct DirectConfigurationPeerName {
    std::uint8_t size{0};
    std::array<std::uint8_t, kDirectConfigurationPeerNameBytes> bytes{};
};

// D-271 approval slot fields (kinds as ApprovalKind: 7 is a board pairing).
struct DirectConfigurationApproval {
    std::array<std::uint8_t, kDirectConfigurationAttemptBytes> attempt{};
    std::uint8_t kind{0};
    std::uint32_t remaining_ms{0};  // approval ok only
    std::array<std::uint8_t, kDirectConfigurationIdentityBytes> local{};  // approval ok only
    std::array<std::uint8_t, kDirectConfigurationIdentityBytes> peer{};
    std::array<std::uint8_t, kDirectConfigurationIdentityBytes> value{};
};

// D-271 checkpoint 2 fields (see search to start above).
inline constexpr std::size_t kDirectConfigurationHeard = 16;
inline constexpr std::size_t kDirectConfigurationRequests = 3;
inline constexpr std::size_t kDirectConfigurationDiscoveryNameBytes = 20;
inline constexpr std::size_t kDirectConfigurationRequestNameBytes = 13;
struct DirectConfigurationDiscovery {
    std::uint8_t action{0};      // search: 1 start, 2 stop; answer: 1 accept, 2 not now, 3 mute
    std::uint8_t index{0};       // heard, requests
    std::uint8_t flags{0};       // heard ok, as the reply carried it
    std::array<std::uint8_t, 4> probe{};
    std::array<std::uint8_t, 8> salt{};
    std::array<std::uint8_t, 10> token{};
    std::uint8_t name_size{0};
    std::array<std::uint8_t, kDirectConfigurationDiscoveryNameBytes> name{};
    std::uint32_t id{0};           // requests ok, answer
    std::uint32_t remaining_ms{0}; // requests ok, start ok
    std::uint8_t state{0};         // outgoing ok: 1 waiting, 2 answered, 3 no answer
    std::uint8_t role{0};          // start ok: 1 starts, 2 joins
    std::uint32_t code{0};         // start ok
    std::uint8_t again{0};         // start ok (D-295): 1 starting again with a contact
};

struct DirectConfigurationCommand {
    DirectConfigurationOperation operation{DirectConfigurationOperation::review};
    std::uint8_t role{0};          // begin: 1 starts, 2 joins
    std::uint32_t code{0};         // begin
    std::uint8_t slot{0};          // read, read_blocked
    DirectConfigurationBinding binding{};  // accept, finish, end, block; unblock, forget, again and block_key use peer only
    DirectConfigurationText text{};        // send; received, delivery, location and collected
    DirectConfigurationApproval approval{};  // approve (attempt, kind, peer, value); reject (attempt)
    DirectConfigurationDiscovery discovery{};  // search, heard, ask, requests, answer
    std::uint8_t contacts_only{0};  // contacts_only: 0 read, 1 off, 2 on (D-295)
};

struct DirectConfigurationResult {
    DirectConfigurationOperation operation{DirectConfigurationOperation::review};
    DirectConfigurationStatus status{DirectConfigurationStatus::unavailable};
    // review ok: binding. read ok: slot, state, generation, binding, peer_name.
    // read_blocked ok: slot, binding.peer.
    std::uint8_t slot{0};
    DirectConfigurationState state{DirectConfigurationState::empty};
    std::uint64_t generation{0};
    DirectConfigurationBinding binding{};
    DirectConfigurationPeerName peer_name{};  // read ok (D-287), zero padded
    DirectConfigurationText text{};  // received; delivery uses slot, generation, message_id
    DirectConfigurationDelivery phase{DirectConfigurationDelivery::queued};
    DirectConfigurationLocation location{};  // location ok
    DirectConfigurationApproval approval{};  // approval ok
    DirectConfigurationDiscovery discovery{};  // heard, outgoing, requests, start ok
    std::uint8_t contacts_only{0};  // contacts_only ok: 0 off, 1 on (D-295)
};

[[nodiscard]] ConfigurationEncodeResult encode_direct_configuration_command(
    const DirectConfigurationCommand&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<DirectConfigurationCommand> decode_direct_configuration_command(
    const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_direct_configuration_result(
    const DirectConfigurationResult&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<DirectConfigurationResult> decode_direct_configuration_result(
    const std::uint8_t*, std::size_t);

}  // namespace opentrail::companion
