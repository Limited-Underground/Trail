#pragma once
// D-271 checkpoint 2 (DESIGN.md 3.3, Portfolio I-280): a direct pairing
// started from people nearby keeps to the key the person picked or accepted.
// - At the first frame: a candidate frame whose identity key does not match
//   the start's token commitment is dropped quietly; the attempt goes on.
// - At the end: nothing is committed, shown to the phone or settled unless
//   the key the handshake reached matches it.
// A pairing without a people-nearby start (the code route) is not filtered.

#include <algorithm>
#include <optional>

#include "opentrail/discovery_requests.hpp"
#include "opentrail/pairing_frame.hpp"

namespace opentrail::companion::discovery {

inline bool pairing_key_allowed(const std::optional<PairingStart>& start, const IdentityKey& key) {
    return !start || candidate_matches(*start, key);
}

// The candidate frame's identity key sits after its version and profile.
inline constexpr std::size_t kCandidateKeyOffset = 8;

inline bool pairing_frame_allowed(const std::optional<PairingStart>& start, const protocol::pairing::Frame& frame) {
    if (!start || frame.type != protocol::pairing::FrameType::candidate) return true;
    if (frame.payload == nullptr ||
        frame.size != protocol::pairing::payload_bytes(protocol::pairing::FrameType::candidate)) return false;
    IdentityKey key{};
    std::copy_n(frame.payload + kCandidateKeyOffset, key.size(), key.begin());
    return candidate_matches(*start, key);
}

}  // namespace opentrail::companion::discovery
