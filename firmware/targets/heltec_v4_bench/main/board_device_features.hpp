#pragma once

// D-353: the feature bits this build advertises to the phone (Protocol Info
// and the compatibility answer). The radio runtime exists in Link Test and
// V1 production builds (OPENTRAIL_RADIO_RUNTIME, A11 step 1), so the group,
// chat and people-nearby features come with it.
#include <cstdint>

#include "opentrail/companion_compatibility.hpp"

namespace opentrail::target::heltec_v4_bench {

// Groups nearby and request to join (group operations 20 to 28) are not in V1:
// bit 18 is kept for them in docs/protocol/COMPATIBILITY.md and advertised
// only by a build with the switch.
inline constexpr std::uint64_t kGroupsNearbyFeature = companion::feature_bit(companion::Feature::groups_nearby);

// Private texts with a group's server (group operations 29 to 33, bit 21) are
// not in V1 either. A gateway's phone does not get them.
inline constexpr std::uint64_t kServerDirectFeature =
#if OPENTRAIL_SERVER_DIRECT && !OPENTRAIL_GATEWAY
    companion::feature_bit(companion::Feature::server_direct);
#else
    0;
#endif

inline constexpr std::uint64_t kBoardDeviceFeatures = kServerDirectFeature |
#if OPENTRAIL_GROUPS_NEARBY
    companion::kRadioFeatures | kGroupsNearbyFeature;
#elif OPENTRAIL_RADIO_RUNTIME
    companion::kRadioFeatures;
#else
    companion::kStandaloneFeatures;
#endif

// I-441: the oldest app step this build serves; the Protocol Info and the
// compatibility gate both use it (a major release raises it, D-354).
inline constexpr std::uint16_t kBoardOldestAppStep = companion::kOldestAppStep;

// D-353 (B2): the oldest step of another board this build still talks to
// (QR join admissions). V1: step 1.
inline constexpr std::uint16_t kBoardOldestPartnerStep = 1;

}  // namespace opentrail::target::heltec_v4_bench
