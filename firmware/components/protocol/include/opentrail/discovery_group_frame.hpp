#pragma once
// MeshTrail groups nearby: the discovery frames only this feature uses
// (docs/security/GROUPS_NEARBY_V1.md). Framing only; nothing here is
// authenticated on its own.
//
// They belong to the same 'O' 'D' family and version as discovery_frame.hpp,
// but have their own decoder: discovery_frame.hpp keeps refusing these types
// as unknown, so a build without the feature reads exactly what it did before.
// The request itself is discovery_frame.hpp's type 4 with kind join, and its
// nonce field carries the commitment.
//
//   3 group reply   probe ID 4, salt 8, token 10, mode and rule 1,
//                   name length 1, name <= 24                            <= 51
//   6 join check    joiner's token 10, request hash 8, E_A 32               53
//   7 join reveal   joiner's token 10, first 8 bytes of E_A, E_J 32         53
//  11 join answer   joiner's token 10, sealed body 0..206, tag 16       <= 235
//
// Only type 11 may be longer than 54 bytes.
//
// Mode and rule byte: bits 0-1 join mode (2 approved by the admin, 3 PIN,
// reserved), bits 2-3 location rule (0 off, 1 preferred, 2 required), bit 4
// accepts devices without a phone (reserved, carried as received), bits 5-7
// zero.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/discovery_frame.hpp"

namespace opentrail::protocol::discovery {

inline constexpr std::uint8_t kGroupReplyType = 3;
inline constexpr std::uint8_t kJoinCheckType = 6;
inline constexpr std::uint8_t kJoinRevealType = 7;
inline constexpr std::uint8_t kJoinAnswerType = 11;

inline constexpr std::size_t kGroupNameMaxBytes = 24;
inline constexpr std::size_t kJoinPrefixBytes = 8;
inline constexpr std::size_t kJoinKeyBytes = 32;
inline constexpr std::size_t kJoinTagBytes = 16;
inline constexpr std::size_t kJoinBodyMaxBytes = 206;

using JoinPrefix = std::array<std::uint8_t, kJoinPrefixBytes>;
using JoinKey = std::array<std::uint8_t, kJoinKeyBytes>;

enum class JoinMode : std::uint8_t { approved = 2, pin = 3 };

struct GroupReply {
    ProbeId probe{};
    Salt salt{};
    Token token{};
    JoinMode mode{JoinMode::approved};
    std::uint8_t rule{0};
    bool accepts_devices{false};
    Name<kGroupNameMaxBytes> name{};
};
struct JoinCheck {
    Token joiner{};
    JoinPrefix request_hash{};
    JoinKey key{};
};
struct JoinReveal {
    Token joiner{};
    JoinPrefix check_key{};
    JoinKey key{};
};
struct JoinAnswer {
    Token joiner{};
    std::uint8_t sealed_size{0};  // body and tag
    std::array<std::uint8_t, kJoinBodyMaxBytes + kJoinTagBytes> sealed{};
};

inline constexpr std::size_t kGroupReplyFixedBytes = kHeaderBytes + kProbeIdBytes + kSaltBytes + kTokenBytes + 1 + 1;
inline constexpr std::size_t kGroupReplyMaxBytes = kGroupReplyFixedBytes + kGroupNameMaxBytes;
inline constexpr std::size_t kJoinCheckBytes = kHeaderBytes + kTokenBytes + kJoinPrefixBytes + kJoinKeyBytes;
inline constexpr std::size_t kJoinAnswerFixedBytes = kHeaderBytes + kTokenBytes + kJoinTagBytes;
inline constexpr std::size_t kJoinAnswerMaxBytes = kJoinAnswerFixedBytes + kJoinBodyMaxBytes;
static_assert(kGroupReplyMaxBytes == 51 && kJoinCheckBytes == 53 && kJoinCheckBytes <= kMaxFrameBytes);
static_assert(kJoinAnswerMaxBytes == 235, "one radio frame (236) with room to spare");

using AnswerBuffer = std::array<std::uint8_t, kJoinAnswerMaxBytes>;

struct GroupFrame {
    std::uint8_t type{0};
    GroupReply reply{};
    JoinCheck check{};
    JoinReveal reveal{};
    JoinAnswer answer{};
};

namespace detail {
inline void group_header(std::uint8_t* out, std::uint8_t type) {
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = static_cast<std::uint8_t>((kVersion << 4U) | type);
}
}  // namespace detail

// As the other encoders: the size, or 0 (nothing written) for a bad field or
// too little room.
inline std::size_t encode(const GroupReply& r, std::uint8_t* out, std::size_t capacity) {
    const auto size = kGroupReplyFixedBytes + r.name.size;
    if (out == nullptr || capacity < size || (r.mode != JoinMode::approved && r.mode != JoinMode::pin) || r.rule > 2 ||
        !valid_name(r.name.bytes.data(), r.name.size, kGroupNameMaxBytes)) return 0;
    std::size_t at = kHeaderBytes;
    detail::group_header(out, kGroupReplyType);
    detail::put(out, at, r.probe);
    detail::put(out, at, r.salt);
    detail::put(out, at, r.token);
    out[at++] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(r.mode) | (r.rule << 2U) |
                                          (r.accepts_devices ? 0x10U : 0U));
    (void)detail::put_name(out, at, r.name);
    return at;
}
inline std::size_t encode(const JoinCheck& c, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr || capacity < kJoinCheckBytes) return 0;
    std::size_t at = kHeaderBytes;
    detail::group_header(out, kJoinCheckType);
    detail::put(out, at, c.joiner);
    detail::put(out, at, c.request_hash);
    detail::put(out, at, c.key);
    return at;
}
inline std::size_t encode(const JoinReveal& r, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr || capacity < kJoinCheckBytes) return 0;
    std::size_t at = kHeaderBytes;
    detail::group_header(out, kJoinRevealType);
    detail::put(out, at, r.joiner);
    detail::put(out, at, r.check_key);
    detail::put(out, at, r.key);
    return at;
}
inline std::size_t encode(const JoinAnswer& a, std::uint8_t* out, std::size_t capacity) {
    const std::size_t size = kHeaderBytes + kTokenBytes + a.sealed_size;
    if (out == nullptr || a.sealed_size < kJoinTagBytes || a.sealed_size > a.sealed.size() || capacity < size) return 0;
    std::size_t at = kHeaderBytes;
    detail::group_header(out, kJoinAnswerType);
    detail::put(out, at, a.joiner);
    for (std::size_t i = 0; i < a.sealed_size; ++i) out[at++] = a.sealed[i];
    return at;
}

// True for a frame of one of these types at this version, valid or not.
inline bool is_group_frame(const std::uint8_t* in, std::size_t size) {
    if (in == nullptr || size < kHeaderBytes || in[0] != kMagic0 || in[1] != kMagic1 || (in[2] >> 4U) != kVersion) return false;
    const auto type = in[2] & 0x0fU;
    return type == kGroupReplyType || type == kJoinCheckType || type == kJoinRevealType || type == kJoinAnswerType;
}

// Strict: exact sizes, known values, valid names. out changes only on ok.
inline DecodeResult decode(const std::uint8_t* in, std::size_t size, GroupFrame& out) {
    if (in == nullptr || size < kHeaderBytes || in[0] != kMagic0 || in[1] != kMagic1) return DecodeResult::not_discovery;
    if ((in[2] >> 4U) != kVersion) return DecodeResult::bad_version;
    const std::uint8_t type = in[2] & 0x0fU;
    if (type != kJoinAnswerType && size > kMaxFrameBytes) return DecodeResult::bad_length;
    GroupFrame f{};
    f.type = type;
    std::size_t at = kHeaderBytes;
    switch (type) {
        case kGroupReplyType: {
            if (size <= kGroupReplyFixedBytes) return DecodeResult::bad_length;
            detail::get(in, at, f.reply.probe);
            detail::get(in, at, f.reply.salt);
            detail::get(in, at, f.reply.token);
            const auto flags = in[at++];
            const std::uint8_t mode = flags & 0x03U;
            f.reply.rule = (flags >> 2U) & 0x03U;
            f.reply.accepts_devices = (flags & 0x10U) != 0;
            if ((mode != 2 && mode != 3) || f.reply.rule > 2 || (flags & 0xe0U) != 0) return DecodeResult::bad_field;
            f.reply.mode = static_cast<JoinMode>(mode);
            const auto r = detail::get_name(in, size, at, f.reply.name);
            if (r != DecodeResult::ok) return r;
            break;
        }
        case kJoinCheckType:
            if (size != kJoinCheckBytes) return DecodeResult::bad_length;
            detail::get(in, at, f.check.joiner);
            detail::get(in, at, f.check.request_hash);
            detail::get(in, at, f.check.key);
            break;
        case kJoinRevealType:
            if (size != kJoinCheckBytes) return DecodeResult::bad_length;
            detail::get(in, at, f.reveal.joiner);
            detail::get(in, at, f.reveal.check_key);
            detail::get(in, at, f.reveal.key);
            break;
        case kJoinAnswerType:
            if (size < kJoinAnswerFixedBytes || size > kJoinAnswerMaxBytes) return DecodeResult::bad_length;
            detail::get(in, at, f.answer.joiner);
            f.answer.sealed_size = static_cast<std::uint8_t>(size - at);
            for (std::size_t i = 0; i < f.answer.sealed_size; ++i) f.answer.sealed[i] = in[at++];
            break;
        default:
            return DecodeResult::unknown_type;
    }
    out = f;
    return DecodeResult::ok;
}

}  // namespace opentrail::protocol::discovery
