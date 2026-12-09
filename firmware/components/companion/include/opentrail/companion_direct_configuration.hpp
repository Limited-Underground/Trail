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
    read = 6,          // slot: conversation state and current traffic generation
    end = 7,           // binding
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
};

// Same order as DirectResult.
enum class DirectConfigurationStatus : std::uint8_t {
    ok = 0, busy = 1, refused = 2, blocked = 3, full = 4, expired = 5, stale = 6, unavailable = 7,
};

enum class DirectConfigurationState : std::uint8_t {
    empty = 0, waiting_for_peer = 1, accepted = 2, ready = 3, ending = 4,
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
    bool current{true};  // false: stale (150 s and older); gone at 240 s
    std::uint32_t age_seconds{0};
    std::int32_t latitude_e4{0};
    std::int32_t longitude_e4{0};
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

struct DirectConfigurationCommand {
    DirectConfigurationOperation operation{DirectConfigurationOperation::review};
    std::uint8_t role{0};          // begin: 1 starts, 2 joins
    std::uint32_t code{0};         // begin
    std::uint8_t slot{0};          // read, read_blocked
    DirectConfigurationBinding binding{};  // accept, finish, end, block; unblock uses peer only
    DirectConfigurationText text{};        // send; received, delivery, location and collected
    DirectConfigurationApproval approval{};  // approve (attempt, kind, peer, value); reject (attempt)
};

struct DirectConfigurationResult {
    DirectConfigurationOperation operation{DirectConfigurationOperation::review};
    DirectConfigurationStatus status{DirectConfigurationStatus::unavailable};
    // review ok: binding. read ok: slot, state, generation, binding.
    // read_blocked ok: slot, binding.peer.
    std::uint8_t slot{0};
    DirectConfigurationState state{DirectConfigurationState::empty};
    std::uint64_t generation{0};
    DirectConfigurationBinding binding{};
    DirectConfigurationText text{};  // received; delivery uses slot, generation, message_id
    DirectConfigurationDelivery phase{DirectConfigurationDelivery::queued};
    DirectConfigurationLocation location{};  // location ok
    DirectConfigurationApproval approval{};  // approval ok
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
