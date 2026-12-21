#pragma once

// D-353: the feature bits this build advertises to the phone (Protocol Info
// and the compatibility answer). The radio runtime exists only in Link Test
// builds today, so the group, chat and people-nearby features come with it.
#include <cstdint>

#include "opentrail/companion_compatibility.hpp"

namespace opentrail::target::heltec_v4_bench {

inline constexpr std::uint64_t kBoardDeviceFeatures =
#if OPENTRAIL_LORA_LINK_TEST
    companion::kRadioFeatures;
#else
    companion::kStandaloneFeatures;
#endif

// I-441: the oldest app step this build serves; the Protocol Info and the
// compatibility gate both use it (a major release raises it, D-354).
inline constexpr std::uint16_t kBoardOldestAppStep = companion::kOldestAppStep;

}  // namespace opentrail::target::heltec_v4_bench
