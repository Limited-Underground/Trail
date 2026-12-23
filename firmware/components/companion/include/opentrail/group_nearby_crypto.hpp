#pragma once
// Groups nearby: the values a request to join is checked and answered with
// (docs/security/GROUPS_NEARBY_V1.md). Pure functions over libsodium.
//
// The order matters more than the primitives: the joiner commits to its key
// before it sees the admin's, so neither side, nor anyone between them, can
// look for keys that give a chosen code.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/discovery_group_frame.hpp"
#include "opentrail/discovery_tokens.hpp"

namespace opentrail::companion::discovery {

inline constexpr char kGroupReplyDomain[] = "MeshTrail group reply v1";
inline constexpr char kJoinCommitDomain[] = "MeshTrail join commit v1";
inline constexpr char kJoinTranscriptDomain[] = "MeshTrail join transcript v1";
inline constexpr char kJoinCodeDomain[] = "MeshTrail join code v1";
inline constexpr char kJoinAnswerInfo[] = "MeshTrail join answer v1";

using HiddenValue = std::array<std::uint8_t, 8>;
using JoinDigest = std::array<std::uint8_t, 32>;
using AnswerKey = std::array<std::uint8_t, 32>;
using JoinCode = std::array<char, 5>;  // four characters and a zero; shown as K7-42

// One frame exactly as it was sent.
struct SentFrame {
    std::uint8_t size{0};
    wire::FrameBuffer bytes{};
};

// What a sealed answer says; its value is the cipher's nonce.
enum class JoinVerdict : std::uint8_t { invite = 1, not_approved = 2 };

wire::Token group_token(const IdentityKey& admin, const wire::ProbeId& probe, const wire::Salt& salt,
                        const HiddenValue& hidden);
wire::Nonce join_commitment(const wire::Token& group, const wire::Token& joiner, const wire::Salt& joiner_salt,
                            const wire::JoinKey& key);
// The first 8 bytes of SHA-256 of a request frame, as the check names it.
wire::JoinPrefix request_hash(const SentFrame& request);
JoinDigest join_transcript(const SentFrame& reply, const SentFrame& request, const SentFrame& check,
                           const SentFrame& reveal);
JoinCode join_code(const JoinDigest& transcript);

bool join_public_key(const wire::JoinKey& secret, wire::JoinKey& out);
// False (out untouched) when the shared value is all zero.
bool join_answer_key(const wire::JoinKey& own_secret, const wire::JoinKey& peer, const JoinDigest& transcript,
                     AnswerKey& out);

bool seal_answer(const AnswerKey& key, JoinVerdict verdict, const wire::Token& joiner, const std::uint8_t* body,
                 std::size_t size, wire::JoinAnswer& out);
// body needs kJoinBodyMaxBytes. False leaves size at 0.
bool open_answer(const AnswerKey& key, JoinVerdict verdict, const wire::JoinAnswer& answer,
                 std::array<std::uint8_t, wire::kJoinBodyMaxBytes>& body, std::size_t& size);

// Constant-time comparison and wiping for the values above.
bool same_bytes(const std::uint8_t* a, const std::uint8_t* b, std::size_t size);
void wipe(void* bytes, std::size_t size);
template <std::size_t N>
bool same_bytes(const std::array<std::uint8_t, N>& a, const std::array<std::uint8_t, N>& b) {
    return same_bytes(a.data(), b.data(), N);
}
template <std::size_t N>
void wipe(std::array<std::uint8_t, N>& a) {
    wipe(a.data(), N);
}

template <class Frame>
bool as_sent(const Frame& frame, SentFrame& out) {
    out = {};
    out.size = static_cast<std::uint8_t>(wire::encode(frame, out.bytes.data(), out.bytes.size()));
    return out.size != 0;
}

}  // namespace opentrail::companion::discovery
