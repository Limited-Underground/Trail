#pragma once

#include <cstdint>
#include <cstring>

#include "opentrail/packet_v1.hpp"

// D-295 (quiet Block): the board that blocks a chat tells the other board,
// once, inside that chat's own authenticated session, that the chat is closed.
// The other board keeps its chat (D-294) as closed: no traffic, no key
// renewal; its phone greys the text box with "You can't send messages in this
// chat" and never mentions a block. Sent as one ACKed DATA on the chat's own
// lease, in the OTXT/OTLP/OTCR/OTNM envelope style, so only the two boards of
// this exact chat can make or read it (SR-6); a copy replayed on the air is
// refused by the lease's replay record. Nothing else is ever sent to a
// blocked device. RAM only.
//
// Layout (16 bytes; the scope ID big-endian as OTCR):
//   0..3   magic "OTCL"
//   4      version 1
//   5      kind 1 (the sender closed this chat)
//   6..7   reserved, zero
//   8..15  the conversation's scope ID (direct_location_scope_id of its scope)
namespace opentrail::companion::direct_closed {

inline constexpr std::size_t frame_bytes = 16;

namespace detail {
inline constexpr std::uint8_t magic[] = {0x4f, 0x54, 0x43, 0x4c};  // "OTCL"
inline constexpr std::uint8_t version = 1;
inline constexpr std::uint8_t kind_closed = 1;
}  // namespace detail

// Zero, nothing written, for a zero scope ID or a short buffer.
inline std::size_t encode(std::uint64_t scope_id, protocol::v1::MutableView out) {
    if (!out.data || scope_id == 0 || out.size < frame_bytes) return 0;
    std::memcpy(out.data, detail::magic, sizeof detail::magic);
    out.data[4] = detail::version;
    out.data[5] = detail::kind_closed;
    out.data[6] = 0;
    out.data[7] = 0;
    for (unsigned i = 0; i < 8; ++i) out.data[8 + i] = static_cast<std::uint8_t>(scope_id >> (8 * (7 - i)));
    return frame_bytes;
}

// True only for an exact frame naming this scope ID.
inline bool decode(protocol::v1::View payload, std::uint64_t scope_id) {
    if (!payload.data || payload.size != frame_bytes || scope_id == 0 ||
        std::memcmp(payload.data, detail::magic, sizeof detail::magic) != 0 ||
        payload.data[4] != detail::version || payload.data[5] != detail::kind_closed || payload.data[6] != 0 ||
        payload.data[7] != 0) return false;
    std::uint64_t scope = 0;
    for (unsigned i = 0; i < 8; ++i) scope = (scope << 8) | payload.data[8 + i];
    return scope == scope_id;
}

}  // namespace opentrail::companion::direct_closed
