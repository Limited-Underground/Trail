#pragma once

// MeshTrail radio region plans (I-155, D-220): data and validation only.
//
// One row per region of the shared selection catalog
// (companion_region_catalog.hpp). Each row records the regulatory band the
// default channels sit in, the limits read in the regulator's own document,
// and the LoRa Alliance RP002-1.0.5 default channels (an industry channel
// plan, not a regulator). Sources and the open points are listed in
// docs/firmware/RADIO_REGIONS.md.
//
// Nothing here starts the radio or changes a transmit setting. Only US915
// transmits, on the unchanged D-135 bench profile and under D-079. Every
// other region stays silent (D-135) until the owner approves a technical
// review (I-012). Board band coverage is a separate record so another
// board, for example the Repeater, can use the same region rows.
//
// Header-only, C++17, standard library only.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "opentrail/radio_profile.hpp"

namespace opentrail::radio {

// The regulator's power figure and what it is measured as.
enum class RegionPowerReference : std::uint8_t {
    none = 0,       // no single confirmed figure
    conducted = 1,  // at the antenna port
    erp = 2,        // effective radiated power
    eirp = 3,       // equivalent isotropically radiated power
};

enum class RegionLimitEvidence : std::uint8_t {
    // Band, power and access rule read in the regulator's own current text.
    regulator_confirmed = 0,
    // At least one figure could not be confirmed from an official current text.
    regulator_unverified = 1,
    // A LoRa Alliance plan used by several countries; limits are set per country.
    per_country = 2,
};

enum class RegionUseCondition : std::uint8_t {
    // Licence-exempt for general data (non-specific short range devices).
    general_data = 0,
    // The limits are read, but which device category a messenger falls in
    // is an interpretation still to be confirmed.
    category_to_confirm = 1,
    // The band item is restricted to another use (CN470: civil metering).
    not_for_messaging = 2,
    // Depends on the country using the plan.
    per_country = 3,
};

enum class RegionTransmitState : std::uint8_t {
    // US915 only: the D-135 bench profile, under D-079.
    bench_profile = 0,
    // Data only. D-135 silence until a technical review (I-012) is approved.
    silent_pending_review = 1,
};

inline constexpr auto kNoRadioProfile = static_cast<RadioProfileId>(0);
inline constexpr std::size_t kMaximumListedChannels = 3;

struct RegionRadioPlan {
    std::uint16_t region_selection_id;  // companion region catalog id
    std::string_view code;              // companion region catalog code
    // Regulatory band holding the channels below.
    std::uint32_t band_low_hz;
    std::uint32_t band_high_hz;
    // Channels: a grid (spacing > 0) or up to three listed centres (spacing 0).
    // A channel may sit exactly on a band edge; a frequency error margin is a
    // bench and review point (docs/firmware/RADIO_REGIONS.md).
    std::uint32_t first_channel_hz;
    std::uint32_t channel_spacing_hz;
    std::uint8_t channel_count;
    std::array<std::uint32_t, kMaximumListedChannels> listed_channels_hz;
    std::uint32_t bandwidth_hz;
    // Regulator limits. Zero means no such rule, or not confirmed (see evidence).
    std::uint16_t power_limit_mw;
    RegionPowerReference power_reference;
    std::uint32_t duty_cycle_limit_ppm;  // 1 % = 10'000 ppm
    std::uint16_t duty_cycle_window_s;   // period the duty cycle is measured over; 0 = not stated
    bool lbt_may_replace_duty_cycle;
    bool lbt_required;
    std::uint16_t single_transmission_limit_ms;
    std::uint16_t dwell_limit_ms;        // per channel
    std::uint8_t minimum_hop_channels;   // when the limit assumes hopping
    RegionLimitEvidence evidence;
    RegionUseCondition use;
    RegionTransmitState transmit_state;
    RadioProfileId transmit_profile;     // kNoRadioProfile unless bench_profile
};

// A board's stated radio band.
struct BoardBandCoverage {
    std::string_view model;
    std::uint32_t low_hz;
    std::uint32_t high_hz;
};

// Heltec WiFi LoRa 32 V4, model HTIT-WB32LAF (bench boards A and B are V4.2,
// the second pair V4.3). Heltec V4.2.0 datasheet table 3.5.1: 863-928 MHz.
// Heltec sells separate low-power models for 433 MHz and 470-510 MHz; this
// model does not cover those bands.
inline constexpr BoardBandCoverage kHeltecV4HighBand{"HTIT-WB32LAF", 863'000'000, 928'000'000};

[[nodiscard]] constexpr std::uint32_t region_channel_hz(
    const RegionRadioPlan& plan, std::size_t channel_index) {
    if (channel_index >= plan.channel_count) return 0;
    if (plan.channel_spacing_hz == 0) {
        return channel_index < kMaximumListedChannels ? plan.listed_channels_hz[channel_index] : 0;
    }
    return plan.first_channel_hz +
           plan.channel_spacing_hz * static_cast<std::uint32_t>(channel_index);
}

namespace detail {

constexpr std::array<std::uint32_t, kMaximumListedChannels> kNoList{};

constexpr RegionRadioPlan grid(
    std::uint16_t id, std::string_view code, std::uint32_t low, std::uint32_t high,
    std::uint32_t first, std::uint32_t spacing, std::uint8_t count, std::uint32_t bandwidth) {
    RegionRadioPlan plan{};
    plan.region_selection_id = id;
    plan.code = code;
    plan.band_low_hz = low;
    plan.band_high_hz = high;
    plan.first_channel_hz = first;
    plan.channel_spacing_hz = spacing;
    plan.channel_count = count;
    plan.listed_channels_hz = kNoList;
    plan.bandwidth_hz = bandwidth;
    plan.power_reference = RegionPowerReference::none;
    plan.evidence = RegionLimitEvidence::regulator_confirmed;
    plan.use = RegionUseCondition::general_data;
    plan.transmit_state = RegionTransmitState::silent_pending_review;
    plan.transmit_profile = kNoRadioProfile;
    return plan;
}

constexpr RegionRadioPlan listed(
    std::uint16_t id, std::string_view code, std::uint32_t low, std::uint32_t high,
    std::array<std::uint32_t, kMaximumListedChannels> channels, std::uint8_t count,
    std::uint32_t bandwidth) {
    auto plan = grid(id, code, low, high, channels[0], 0, count, bandwidth);
    plan.listed_channels_hz = channels;
    return plan;
}

constexpr RegionRadioPlan limits(
    RegionRadioPlan plan, std::uint16_t power_mw, RegionPowerReference reference,
    std::uint32_t duty_ppm, std::uint16_t duty_window_s, bool lbt_alternative) {
    plan.power_limit_mw = power_mw;
    plan.power_reference = reference;
    plan.duty_cycle_limit_ppm = duty_ppm;
    plan.duty_cycle_window_s = duty_window_s;
    plan.lbt_may_replace_duty_cycle = lbt_alternative;
    return plan;
}

constexpr RegionRadioPlan with_evidence(
    RegionRadioPlan plan, RegionLimitEvidence evidence, RegionUseCondition use) {
    plan.evidence = evidence;
    plan.use = use;
    return plan;
}

constexpr RegionRadioPlan us915() {
    // 47 CFR 15.247(a)(2), (b)(3), (e): digital modulation, 1 W conducted,
    // 8 dBm in any 3 kHz. The single channel is the unchanged D-135 bench
    // profile (925.1 MHz, 500 kHz); the V1 product route is hopping (D-133).
    auto plan = listed(1, "US915", 902'000'000, 928'000'000,
                       {925'100'000, 0, 0}, 1, 500'000);
    plan = limits(plan, 1000, RegionPowerReference::conducted, 0, 0, false);
    plan.transmit_state = RegionTransmitState::bench_profile;
    plan.transmit_profile = RadioProfileId::bench_us915_v2;
    return plan;
}

constexpr RegionRadioPlan eu868() {
    // (EU) 2025/105 annex band 48 and ERC 70-03 annex 1 h1.5:
    // 868.0-868.6 MHz, 25 mW e.r.p., 1 % duty cycle per hour or LBT+AFA.
    auto plan = grid(2, "EU868", 868'000'000, 868'600'000, 868'100'000, 200'000, 3, 125'000);
    return limits(plan, 25, RegionPowerReference::erp, 10'000, 3600, true);
}

constexpr RegionRadioPlan au915() {
    // LIPD Class Licence 2025 schedule 1 table 8 item 1 and clause 39:
    // frequency hopping, 1 W EIRP, at least 20 hopping frequencies.
    auto plan = grid(3, "AU915", 915'000'000, 928'000'000, 915'200'000, 200'000, 64, 125'000);
    plan = limits(plan, 1000, RegionPowerReference::eirp, 0, 0, false);
    plan.minimum_hop_channels = 20;
    return plan;
}

constexpr RegionRadioPlan eu433() {
    // (EU) 2025/105 annex band 44b and ERC 70-03 annex 1 g1:
    // 433.05-434.79 MHz, 10 mW e.r.p., 10 % duty cycle per hour.
    auto plan = grid(4, "EU433", 433'050'000, 434'790'000, 433'175'000, 200'000, 3, 125'000);
    return limits(plan, 10, RegionPowerReference::erp, 100'000, 3600, false);
}

constexpr RegionRadioPlan cn470() {
    // MIIT announcement 2019 No. 52 item 1(4): civil metering only,
    // 50 mW e.r.p., at most 1 s per transmission, mandatory LBT. Channels:
    // the first three RP002 common join channels.
    auto plan = grid(5, "CN470", 470'000'000, 510'000'000, 470'900'000, 1'600'000, 3, 125'000);
    plan = limits(plan, 50, RegionPowerReference::erp, 0, 0, false);
    plan.lbt_required = true;
    plan.single_transmission_limit_ms = 1000;
    return with_evidence(plan, RegionLimitEvidence::regulator_confirmed,
                         RegionUseCondition::not_for_messaging);
}

constexpr RegionRadioPlan as923(std::uint16_t id, std::string_view code,
                                std::uint32_t low, std::uint32_t high, std::uint32_t first) {
    // RP002-1.0.5 section 3.10: two default channels, 400 ms dwell.
    // Power, duty cycle and LBT are set by each country using the plan.
    auto plan = grid(id, code, low, high, first, 200'000, 2, 125'000);
    plan.dwell_limit_ms = 400;
    return with_evidence(plan, RegionLimitEvidence::per_country, RegionUseCondition::per_country);
}

constexpr RegionRadioPlan kr920() {
    // MSIT notice 2026-70 art. 8(4): channels 26-32 (922.1 MHz up) 25 mW
    // EIRP; LBT, hopping, or 1 % occupancy per 40 s at up to 25 mW.
    auto plan = grid(10, "KR920", 917'000'000, 923'500'000, 922'100'000, 200'000, 3, 125'000);
    plan = limits(plan, 25, RegionPowerReference::eirp, 10'000, 40, true);
    return with_evidence(plan, RegionLimitEvidence::regulator_confirmed,
                         RegionUseCondition::category_to_confirm);
}

constexpr RegionRadioPlan in865() {
    // G.S.R. 853(E) 2021 table I (non-specific devices):
    // 865-868 MHz, 25 mW e.r.p., 1 % duty cycle (period not stated in the
    // text read). Type approval required.
    auto plan = listed(11, "IN865", 865'000'000, 868'000'000,
                       {865'062'500, 865'402'500, 865'985'000}, 3, 125'000);
    plan = limits(plan, 25, RegionPowerReference::erp, 10'000, 0, false);
    return with_evidence(plan, RegionLimitEvidence::regulator_confirmed,
                         RegionUseCondition::category_to_confirm);
}

constexpr RegionRadioPlan ru864() {
    // SCRF decision 07-20-03-001 appendix 11: the 868.7-869.2 MHz row could
    // not be read unambiguously, and no current official text was found.
    auto plan = grid(12, "RU864", 868'700'000, 869'200'000, 868'900'000, 200'000, 2, 125'000);
    return with_evidence(plan, RegionLimitEvidence::regulator_unverified,
                         RegionUseCondition::general_data);
}

}  // namespace detail

inline constexpr std::array<RegionRadioPlan, 12> kRegionRadioPlans{{
    detail::us915(),
    detail::eu868(),
    detail::au915(),
    detail::eu433(),
    detail::cn470(),
    detail::as923(6, "AS923-1", 915'000'000, 928'000'000, 923'200'000),
    detail::as923(7, "AS923-2", 920'000'000, 923'000'000, 921'400'000),
    detail::as923(8, "AS923-3", 915'000'000, 921'000'000, 916'600'000),
    detail::as923(9, "AS923-4", 917'000'000, 920'000'000, 917'300'000),
    detail::kr920(),
    detail::in865(),
    detail::ru864(),
}};

[[nodiscard]] constexpr const RegionRadioPlan* region_radio_plan(std::uint16_t region_selection_id) {
    for (const auto& plan : kRegionRadioPlans) {
        if (plan.region_selection_id == region_selection_id) return &plan;
    }
    return nullptr;
}

// Every channel's occupied span lies inside the board's stated band.
[[nodiscard]] constexpr bool board_covers_region(
    const BoardBandCoverage& board, const RegionRadioPlan& plan) {
    if (plan.channel_count == 0) return false;
    const std::uint32_t half = plan.bandwidth_hz / 2;
    for (std::size_t index = 0; index < plan.channel_count; ++index) {
        const auto centre = region_channel_hz(plan, index);
        if (centre < board.low_hz + half || centre + half > board.high_hz) return false;
    }
    return true;
}

[[nodiscard]] constexpr bool region_radio_plan_valid(const RegionRadioPlan& plan) {
    if (plan.region_selection_id == 0 || plan.code.empty()) return false;
    if (plan.band_low_hz >= plan.band_high_hz || plan.channel_count == 0) return false;
    if (plan.bandwidth_hz != 125'000 && plan.bandwidth_hz != 250'000 &&
        plan.bandwidth_hz != 500'000) return false;
    if (plan.channel_spacing_hz == 0) {
        if (plan.channel_count > kMaximumListedChannels) return false;
        if (plan.first_channel_hz != plan.listed_channels_hz[0]) return false;
        for (std::size_t index = plan.channel_count; index < kMaximumListedChannels; ++index) {
            if (plan.listed_channels_hz[index] != 0) return false;
        }
    } else if (plan.channel_spacing_hz < plan.bandwidth_hz) {
        return false;
    }
    const std::uint32_t half = plan.bandwidth_hz / 2;
    std::uint32_t previous = 0;
    for (std::size_t index = 0; index < plan.channel_count; ++index) {
        const auto centre = region_channel_hz(plan, index);
        if (centre < plan.band_low_hz + half || centre + half > plan.band_high_hz) return false;
        if (index != 0 && centre < previous + plan.bandwidth_hz) return false;
        previous = centre;
    }
    if (plan.duty_cycle_limit_ppm > 1'000'000) return false;
    if (plan.lbt_may_replace_duty_cycle && plan.duty_cycle_limit_ppm == 0) return false;
    if (plan.duty_cycle_limit_ppm == 0 && plan.duty_cycle_window_s != 0) return false;
    if ((plan.power_limit_mw == 0) != (plan.power_reference == RegionPowerReference::none)) {
        return false;
    }
    if (plan.evidence == RegionLimitEvidence::regulator_confirmed && plan.power_limit_mw == 0) {
        return false;
    }
    if ((plan.evidence == RegionLimitEvidence::per_country) !=
        (plan.use == RegionUseCondition::per_country)) return false;
    switch (plan.transmit_state) {
        case RegionTransmitState::silent_pending_review:
            return plan.transmit_profile == kNoRadioProfile;
        case RegionTransmitState::bench_profile: {
            // Only US915, on the unchanged D-135 bench profile, with confirmed limits.
            if (plan.region_selection_id != 1 || plan.code != "US915") return false;
            if (plan.transmit_profile != RadioProfileId::bench_us915_v2) return false;
            if (plan.evidence != RegionLimitEvidence::regulator_confirmed ||
                plan.use != RegionUseCondition::general_data) return false;
            const auto* profile = radio_profile(plan.transmit_profile);
            if (profile == nullptr || !profile->transmit_enabled) return false;
            if (profile->channel_count != plan.channel_count ||
                profile->bandwidth_hz != plan.bandwidth_hz) return false;
            for (std::size_t index = 0; index < plan.channel_count; ++index) {
                if (radio_profile_channel_hz(*profile, index) != region_channel_hz(plan, index)) {
                    return false;
                }
            }
            return true;
        }
    }
    return false;
}

[[nodiscard]] constexpr bool region_radio_plans_valid() {
    for (std::size_t index = 0; index < kRegionRadioPlans.size(); ++index) {
        const auto& plan = kRegionRadioPlans[index];
        if (plan.region_selection_id != index + 1) return false;
        if (!region_radio_plan_valid(plan)) return false;
        for (std::size_t other = 0; other < index; ++other) {
            if (kRegionRadioPlans[other].code == plan.code) return false;
        }
    }
    return true;
}
static_assert(region_radio_plans_valid(), "MeshTrail region radio plans failed validation");

enum class RegionTransmitDecision : std::uint8_t {
    permitted_bench_profile = 0,  // US915 on the D-135 bench profile (D-079)
    silent_pending_review = 1,    // D-135 silence until the I-012 review
    silent_board_band = 2,        // the board's radio band does not cover the region
    unknown_region = 3,
};

// The decision a board would reach for a saved region. A record: the bench
// target still applies D-079 itself (lora_link_test::transmit_allowed), and
// a host test keeps the two equal for every region id.
[[nodiscard]] constexpr RegionTransmitDecision region_transmit_decision(
    std::uint16_t region_selection_id, const BoardBandCoverage& board) {
    const auto* plan = region_radio_plan(region_selection_id);
    if (plan == nullptr) return RegionTransmitDecision::unknown_region;
    if (!board_covers_region(board, *plan)) return RegionTransmitDecision::silent_board_band;
    return plan->transmit_state == RegionTransmitState::bench_profile
        ? RegionTransmitDecision::permitted_bench_profile
        : RegionTransmitDecision::silent_pending_review;
}

}  // namespace opentrail::radio
