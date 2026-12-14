#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>

#include "opentrail/packet_v1.hpp"

// D-295, D-296 (contacts can always start again): the two boards of a chat
// each send a random half of a contact secret once per Packet-v1 lease, as one
// ACKed DATA inside the chat's own authenticated session (OTXT/OTLP/OTCR/OTNM
// envelope style). Each board keeps its own half and the other board's half
// with the trusted device (DirectTrust); the contact secret is
// SHA-256("MeshTrail contact v1" || the two halves in byte order). Only the two
// boards hold it, so a request to start a chat again tagged with it cannot be
// made by anyone else, and a board answers it without being discoverable.
//
// Layout (32 bytes; the scope ID big-endian as OTCR):
//   0..3   magic "OTCS"
//   4      version 1
//   5      kind 1 (the sender's half)
//   6..7   reserved, zero
//   8..15  the conversation's scope ID (direct_location_scope_id of its scope)
//   16..31 the sender's half, 16 bytes, never all zero
namespace opentrail::companion::direct_contact_secret {

inline constexpr std::size_t half_bytes = 16;
inline constexpr std::size_t frame_bytes = 16 + half_bytes;
using Half = std::array<std::uint8_t, half_bytes>;

namespace detail {
inline constexpr std::uint8_t magic[] = {0x4f, 0x54, 0x43, 0x53};  // "OTCS"
inline constexpr std::uint8_t version = 1;
inline constexpr std::uint8_t kind_half = 1;
inline bool nonzero(const std::uint8_t* b, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) if (b[i]) return true;
    return false;
}
}  // namespace detail

// Zero, nothing written, for a zero scope ID, an all-zero half or a short buffer.
inline std::size_t encode(std::uint64_t scope_id, const Half& half, protocol::v1::MutableView out) {
    if (!out.data || scope_id == 0 || out.size < frame_bytes || !detail::nonzero(half.data(), half.size())) return 0;
    std::memcpy(out.data, detail::magic, sizeof detail::magic);
    out.data[4] = detail::version;
    out.data[5] = detail::kind_half;
    out.data[6] = 0;
    out.data[7] = 0;
    for (unsigned i = 0; i < 8; ++i) out.data[8 + i] = static_cast<std::uint8_t>(scope_id >> (8 * (7 - i)));
    std::memcpy(out.data + 16, half.data(), half.size());
    return frame_bytes;
}

// The half, only for an exact frame naming this scope ID.
inline std::optional<Half> decode(protocol::v1::View payload, std::uint64_t scope_id) {
    if (!payload.data || payload.size != frame_bytes || scope_id == 0 ||
        std::memcmp(payload.data, detail::magic, sizeof detail::magic) != 0 ||
        payload.data[4] != detail::version || payload.data[5] != detail::kind_half || payload.data[6] != 0 ||
        payload.data[7] != 0 || !detail::nonzero(payload.data + 16, half_bytes)) return std::nullopt;
    std::uint64_t scope = 0;
    for (unsigned i = 0; i < 8; ++i) scope = (scope << 8) | payload.data[8 + i];
    if (scope != scope_id) return std::nullopt;
    Half half{};
    std::memcpy(half.data(), payload.data + 16, half.size());
    return half;
}

}  // namespace opentrail::companion::direct_contact_secret
