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

// The board pairing runtime's whole people-nearby check, one attempt at a
// time: the first-frame filter, the review and vote check, ending an attempt
// that reached another key, and settling the request once, only for the
// picked key and never after the attempt ended.
class DiscoveryPairingGuard {
public:
    // I-511 (range walk 2026-12-23): a pairing that starts a chat again and
    // hears nothing from the other board ends after this long. It used to hold
    // the chat radio closed for its request's whole five minutes, also when
    // the other board had dropped its own start.
    static constexpr std::uint64_t kAgainUnansweredMs = 60000;

    void begin(const std::optional<PairingStart>& start, std::uint64_t now_ms = 0) {
        start_ = start;
        settled_ = false;
        begun_ms_ = now_ms;
    }
    // The start to give up now, if any.
    [[nodiscard]] std::optional<PairingStart> gave_up(bool heard_peer, std::uint64_t now_ms) const {
        if (!start_ || !start_->again || heard_peer || now_ms < begun_ms_ ||
            now_ms - begun_ms_ < kAgainUnansweredMs) return std::nullopt;
        return start_;
    }
    void end() {
        start_.reset();
        settled_ = false;
    }
    [[nodiscard]] bool active() const { return start_.has_value(); }
    [[nodiscard]] bool frame_allowed(const protocol::pairing::Frame& frame) const {
        return pairing_frame_allowed(start_, frame);
    }
    [[nodiscard]] bool key_allowed(const IdentityKey& key) const { return pairing_key_allowed(start_, key); }
    // A people-nearby attempt whose handshake reached another key ends now.
    [[nodiscard]] bool reached_other_key(const IdentityKey& reached) const {
        return start_ && !candidate_matches(*start_, reached);
    }
    // Both boards committed with `reached`: the start to settle, once.
    [[nodiscard]] std::optional<PairingStart> settle(const IdentityKey& reached) {
        if (!start_ || settled_ || !candidate_matches(*start_, reached)) return std::nullopt;
        settled_ = true;
        return start_;
    }

private:
    std::optional<PairingStart> start_;
    bool settled_{false};
    std::uint64_t begun_ms_{0};
};

}  // namespace opentrail::companion::discovery
