#pragma once

#include <cstdint>
#include <cstring>
#include <optional>

#include "opentrail/packet_v1.hpp"

// I-213 (D-264): the "collected" receipt of a direct conversation. The
// receiving phone has stored a text; its board tells the sending board, which
// shows the text as collected. One receipt per Packet-v1 DATA on the
// conversation's own lease, in the OTXT/OTLP envelope style. RAM only.
//
// Layout (20 bytes, multi-byte fields big-endian as OTXT and OTLP):
//   0..3   magic "OTCR"
//   4      version 1
//   5      kind 1 (collected)
//   6..7   reserved, zero
//   8..15  the conversation's scope ID (direct_location_scope_id of its scope)
//   16..19 the collected text's message id as its sender gave it (1 to 0x7fffffff)
namespace opentrail::companion::direct_receipt {

inline constexpr std::size_t frame_bytes = 20;

namespace detail {
inline constexpr std::uint8_t magic[] = {0x4f, 0x54, 0x43, 0x52};  // "OTCR"
inline constexpr std::uint8_t version = 1;
inline constexpr std::uint8_t kind_collected = 1;
inline constexpr std::uint32_t text_id_limit = 0x80000000U;
}  // namespace detail

// Zero (nothing written) for a zero scope ID or an ID outside the text space.
inline std::size_t encode(std::uint64_t scope_id, std::uint32_t collected_id, protocol::v1::MutableView out) {
    if (!out.data || out.size < frame_bytes || scope_id == 0 || collected_id == 0 ||
        collected_id >= detail::text_id_limit) return 0;
    std::memcpy(out.data, detail::magic, sizeof detail::magic);
    out.data[4] = detail::version;
    out.data[5] = detail::kind_collected;
    out.data[6] = 0;
    out.data[7] = 0;
    for (unsigned i = 0; i < 8; ++i) out.data[8 + i] = static_cast<std::uint8_t>(scope_id >> (8 * (7 - i)));
    for (unsigned i = 0; i < 4; ++i) out.data[16 + i] = static_cast<std::uint8_t>(collected_id >> (8 * (3 - i)));
    return frame_bytes;
}

// The collected id, only for an exact receipt naming this scope ID.
inline std::optional<std::uint32_t> decode(protocol::v1::View payload, std::uint64_t scope_id) {
    if (!payload.data || payload.size != frame_bytes || scope_id == 0 ||
        std::memcmp(payload.data, detail::magic, sizeof detail::magic) != 0 ||
        payload.data[4] != detail::version || payload.data[5] != detail::kind_collected ||
        payload.data[6] != 0 || payload.data[7] != 0) return std::nullopt;
    std::uint64_t scope = 0;
    for (unsigned i = 0; i < 8; ++i) scope = (scope << 8) | payload.data[8 + i];
    std::uint32_t id = 0;
    for (unsigned i = 0; i < 4; ++i) id = (id << 8) | payload.data[16 + i];
    if (scope != scope_id || id == 0 || id >= detail::text_id_limit) return std::nullopt;
    return id;
}

}  // namespace opentrail::companion::direct_receipt
