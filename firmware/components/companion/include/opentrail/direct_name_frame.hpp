#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>

#include "opentrail/discovery_frame.hpp"
#include "opentrail/packet_v1.hpp"

// D-287 (DESIGN.md 3.4): the other device's own public name, sent inside a
// direct conversation's authenticated session. Each board sends its name once
// per Packet-v1 lease (after each pairing, key renewal and restart) as one ACKed
// DATA on the conversation's own lease, in the OTXT/OTLP/OTCR envelope style.
// The lease's keys come from the F5 rekey over this conversation's verified
// scope, which is bound to the other board's identity key, so the name is that
// board's own claim, authenticated by the session. RAM only.
//
// Layout (16 + n bytes, n = 1 to 44; multi-byte fields big-endian as OTCR):
//   0..3   magic "OTNM"
//   4      version 1
//   5      kind 1 (the sender's public name)
//   6      name size n
//   7      reserved, zero
//   8..15  the conversation's scope ID (direct_location_scope_id of its scope)
//   16..   the name, UTF-8
//
// 44 bytes is what the OTDC read result has room for. A sender fits its stored
// public name (up to 40 characters) to 44 bytes at a character boundary, as
// people nearby fits it to 20; every name of 40 ASCII characters fits whole.
namespace opentrail::companion::direct_name {

inline constexpr std::size_t header_bytes = 16;
inline constexpr std::size_t max_name_bytes = 44;
inline constexpr std::size_t max_frame_bytes = header_bytes + max_name_bytes;
// The stored public profile's limit (CompanionPublicProfileCodec, the app's 40 characters).
inline constexpr std::size_t max_utf16_units = 40;

struct Name {
    std::uint8_t size{0};
    std::array<std::uint8_t, max_name_bytes> bytes{};
};

namespace detail {
inline constexpr std::uint8_t magic[] = {0x4f, 0x54, 0x4e, 0x4d};  // "OTNM"
inline constexpr std::uint8_t version = 1;
inline constexpr std::uint8_t kind_public_name = 1;
}  // namespace detail

// A name another board may show for this one: the people-nearby rules (well-
// formed UTF-8, no control, format or default-ignorable character, no leading
// or trailing space; DESIGN.md 5.1), 1 to 44 bytes and at most 40 UTF-16 units.
inline bool valid(const std::uint8_t* bytes, std::size_t size) {
    if (!protocol::discovery::valid_name(bytes, size, max_name_bytes)) return false;
    std::size_t units = 0;
    for (std::size_t i = 0; i < size; ++i) {
        if ((bytes[i] & 0xc0U) == 0x80U) continue;  // a continuation byte
        units += bytes[i] >= 0xf0 ? 2 : 1;
    }
    return units <= max_utf16_units;
}

// The name to send for a stored public name: the whole stored name must pass the
// rules, then it is fitted to 44 bytes. Empty (size 0) when it does not.
inline Name own(const std::uint8_t* bytes, std::size_t size) {
    Name name{};
    if (bytes == nullptr || size == 0 || !protocol::discovery::valid_name(bytes, size, size)) return name;
    const auto fit = protocol::discovery::fitted_name_size(bytes, size, max_name_bytes);
    if (fit == 0 || !valid(bytes, fit)) return name;
    name.size = static_cast<std::uint8_t>(fit);
    std::memcpy(name.bytes.data(), bytes, fit);
    return name;
}

// Framing only (the sending board checked the name with own()). Zero, nothing
// written, for a zero scope ID, an empty or too long name or a short buffer.
inline std::size_t encode(std::uint64_t scope_id, const std::uint8_t* name, std::size_t size,
                          protocol::v1::MutableView out) {
    if (!out.data || scope_id == 0 || name == nullptr || size == 0 || size > max_name_bytes ||
        out.size < header_bytes + size) return 0;
    std::memcpy(out.data, detail::magic, sizeof detail::magic);
    out.data[4] = detail::version;
    out.data[5] = detail::kind_public_name;
    out.data[6] = static_cast<std::uint8_t>(size);
    out.data[7] = 0;
    for (unsigned i = 0; i < 8; ++i) out.data[8 + i] = static_cast<std::uint8_t>(scope_id >> (8 * (7 - i)));
    std::memcpy(out.data + header_bytes, name, size);
    return header_bytes + size;
}

// The name, only for an exact frame naming this scope ID whose name passes the
// rules (valid). The receiving board refuses anything else before its ACK.
inline std::optional<Name> decode(protocol::v1::View payload, std::uint64_t scope_id) {
    if (!payload.data || payload.size <= header_bytes || payload.size > max_frame_bytes || scope_id == 0 ||
        std::memcmp(payload.data, detail::magic, sizeof detail::magic) != 0 ||
        payload.data[4] != detail::version || payload.data[5] != detail::kind_public_name ||
        payload.data[7] != 0 || payload.size != header_bytes + payload.data[6]) return std::nullopt;
    std::uint64_t scope = 0;
    for (unsigned i = 0; i < 8; ++i) scope = (scope << 8) | payload.data[8 + i];
    const auto size = payload.data[6];
    const auto* bytes = payload.data + header_bytes;
    if (scope != scope_id || !valid(bytes, size)) return std::nullopt;
    Name name{};
    name.size = size;
    std::memcpy(name.bytes.data(), bytes, size);
    return name;
}

}  // namespace opentrail::companion::direct_name
