// Host tests for the MeshTrail region radio plans (I-155):
// firmware/components/radio/include/opentrail/region_radio_plan.hpp.

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include "lora_link_test.hpp"
#include "opentrail/companion_region_catalog.hpp"
#include "opentrail/radio_profile.hpp"
#include "opentrail/region_radio_plan.hpp"

namespace {
using namespace opentrail::radio;

int failures = 0;
#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL at line " << __LINE__ << ": " #expr "\n"; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

const RegionRadioPlan& plan(std::uint16_t id) { return *region_radio_plan(id); }

// The plans cover exactly the regions the app and firmware offer (D-220).
void plans_match_region_catalog() {
    const auto& catalog = opentrail::companion::kRegionCatalog;
    CHECK(kRegionRadioPlans.size() == catalog.size());
    for (std::size_t index = 0; index < catalog.size(); ++index) {
        CHECK(kRegionRadioPlans[index].region_selection_id == catalog[index].id);
        CHECK(kRegionRadioPlans[index].code == std::string_view{catalog[index].code});
    }
    for (std::uint32_t id = 0; id <= 0xffffU; ++id) {
        const auto key = static_cast<std::uint16_t>(id);
        CHECK((region_radio_plan(key) != nullptr) ==
              opentrail::companion::region_selection_supported(key));
    }
}

// Only US915 transmits, and only on the unchanged D-135 bench profile.
void only_us915_uses_the_bench_profile() {
    CHECK(region_radio_plans_valid());
    for (const auto& entry : kRegionRadioPlans) {
        CHECK(region_radio_plan_valid(entry));
        const bool us915 = entry.region_selection_id == 1;
        CHECK((entry.transmit_state == RegionTransmitState::bench_profile) == us915);
        CHECK((entry.transmit_profile == RadioProfileId::bench_us915_v2) == us915);
        if (!us915) CHECK(entry.transmit_profile == kNoRadioProfile);
    }
    const auto& us = plan(1);
    const auto* bench = radio_profile(RadioProfileId::bench_us915_v2);
    CHECK(bench != nullptr);
    if (bench == nullptr) return;
    CHECK(region_channel_hz(us, 0) == 925'100'000U && us.bandwidth_hz == 500'000U);
    CHECK(radio_profile_channel_hz(*bench, 0) == 925'100'000U && bench->bandwidth_hz == 500'000U);
    CHECK(bench->transmit_enabled);
}

// A changed row fails validation instead of reaching a board.
void validation_refuses_bad_rows() {
    auto enabled_elsewhere = plan(2);
    enabled_elsewhere.transmit_state = RegionTransmitState::bench_profile;
    enabled_elsewhere.transmit_profile = RadioProfileId::bench_us915_v2;
    CHECK(!region_radio_plan_valid(enabled_elsewhere));

    auto silent_with_profile = plan(2);
    silent_with_profile.transmit_profile = RadioProfileId::hybrid_us915_v1;
    CHECK(!region_radio_plan_valid(silent_with_profile));

    auto moved_bench = plan(1);
    moved_bench.listed_channels_hz[0] = 915'000'000;
    CHECK(!region_radio_plan_valid(moved_bench));

    auto hybrid_bench = plan(1);
    hybrid_bench.transmit_profile = RadioProfileId::hybrid_us915_v1;
    CHECK(!region_radio_plan_valid(hybrid_bench));

    auto narrower_bench = plan(1);
    narrower_bench.bandwidth_hz = 250'000;
    CHECK(!region_radio_plan_valid(narrower_bench));

    auto two_bench_channels = plan(1);
    two_bench_channels.channel_count = 2;
    two_bench_channels.listed_channels_hz[1] = 926'000'000;
    CHECK(!region_radio_plan_valid(two_bench_channels));

    auto first_not_listed = plan(11);
    first_not_listed.first_channel_hz = 865'100'000;
    CHECK(!region_radio_plan_valid(first_not_listed));

    auto window_without_duty = plan(3);
    window_without_duty.duty_cycle_window_s = 3600;
    CHECK(!region_radio_plan_valid(window_without_duty));

    auto outside_band = plan(2);
    outside_band.first_channel_hz = 868'600'000;
    CHECK(!region_radio_plan_valid(outside_band));

    auto edge = plan(2);
    edge.first_channel_hz = 868'062'500;  // exactly at the lower edge: allowed
    CHECK(region_radio_plan_valid(edge));
    edge.first_channel_hz = 868'062'499;
    CHECK(!region_radio_plan_valid(edge));
    auto upper = plan(2);
    upper.first_channel_hz = 868'137'500;  // last channel ends exactly at 868.6 MHz: allowed
    CHECK(region_radio_plan_valid(upper));
    upper.first_channel_hz = 868'137'501;
    CHECK(!region_radio_plan_valid(upper));

    auto overlapping = plan(2);
    overlapping.channel_spacing_hz = 100'000;
    CHECK(!region_radio_plan_valid(overlapping));

    auto odd_bandwidth = plan(2);
    odd_bandwidth.bandwidth_hz = 62'500;
    CHECK(!region_radio_plan_valid(odd_bandwidth));

    auto power_without_reference = plan(2);
    power_without_reference.power_reference = RegionPowerReference::none;
    CHECK(!region_radio_plan_valid(power_without_reference));

    auto confirmed_without_power = plan(12);
    confirmed_without_power.evidence = RegionLimitEvidence::regulator_confirmed;
    CHECK(!region_radio_plan_valid(confirmed_without_power));

    auto lbt_without_duty = plan(2);
    lbt_without_duty.duty_cycle_limit_ppm = 0;
    CHECK(!region_radio_plan_valid(lbt_without_duty));

    auto stray_listed = plan(11);
    stray_listed.channel_count = 2;
    CHECK(!region_radio_plan_valid(stray_listed));

    auto as923_confirmed = plan(6);
    as923_confirmed.use = RegionUseCondition::general_data;
    CHECK(!region_radio_plan_valid(as923_confirmed));
}

// The bench boards' radio band: 433 and 470 MHz plans are marked, not silent by accident.
void heltec_band_coverage() {
    for (const auto& entry : kRegionRadioPlans) {
        const bool low_band = entry.code == "EU433" || entry.code == "CN470";
        CHECK(board_covers_region(kHeltecV4HighBand, entry) == !low_band);
    }
    constexpr BoardBandCoverage low_power_433{"433 MHz board", 433'000'000, 435'000'000};
    CHECK(board_covers_region(low_power_433, plan(4)));
    CHECK(!board_covers_region(low_power_433, plan(2)));
    constexpr BoardBandCoverage narrow{"narrow", 868'000'000, 868'500'000};
    CHECK(!board_covers_region(narrow, plan(2)));  // 868.5 MHz channel spills over
}

// The record's decision equals the bench target's D-079 grant for every id.
void decisions_match_bench_grant() {
    using opentrail::target::heltec_v4_bench::lora_link_test::transmit_allowed;
    for (std::uint32_t id = 0; id <= 0xffffU; ++id) {
        const auto key = static_cast<std::uint16_t>(id);
        const auto decision = region_transmit_decision(key, kHeltecV4HighBand);
        CHECK((decision == RegionTransmitDecision::permitted_bench_profile) == transmit_allowed(key));
    }
    CHECK(region_transmit_decision(0, kHeltecV4HighBand) == RegionTransmitDecision::unknown_region);
    CHECK(region_transmit_decision(13, kHeltecV4HighBand) == RegionTransmitDecision::unknown_region);
    CHECK(region_transmit_decision(1, kHeltecV4HighBand) ==
          RegionTransmitDecision::permitted_bench_profile);
    CHECK(region_transmit_decision(4, kHeltecV4HighBand) == RegionTransmitDecision::silent_board_band);
    CHECK(region_transmit_decision(5, kHeltecV4HighBand) == RegionTransmitDecision::silent_board_band);
    constexpr std::array<std::uint16_t, 9> kReviewPending{2, 3, 6, 7, 8, 9, 10, 11, 12};
    for (const auto id : kReviewPending) {
        CHECK(region_transmit_decision(id, kHeltecV4HighBand) ==
              RegionTransmitDecision::silent_pending_review);
    }
}

// Spot checks of the recorded limits against the cited documents.
void recorded_limits() {
    CHECK(plan(1).power_limit_mw == 1000 && plan(1).power_reference == RegionPowerReference::conducted);
    CHECK(plan(2).power_limit_mw == 25 && plan(2).power_reference == RegionPowerReference::erp);
    CHECK(plan(2).duty_cycle_limit_ppm == 10'000 && plan(2).lbt_may_replace_duty_cycle);
    CHECK(plan(2).duty_cycle_window_s == 3600 && plan(4).duty_cycle_window_s == 3600);
    CHECK(plan(10).duty_cycle_window_s == 40 && plan(11).duty_cycle_window_s == 0);
    CHECK(plan(5).channel_count == 3 && region_channel_hz(plan(5), 2) == 474'100'000U);
    CHECK(plan(3).power_limit_mw == 1000 && plan(3).power_reference == RegionPowerReference::eirp);
    CHECK(plan(3).minimum_hop_channels == 20 && plan(3).channel_count == 64);
    CHECK(region_channel_hz(plan(3), 63) == 927'800'000U && region_channel_hz(plan(3), 64) == 0);
    CHECK(plan(4).power_limit_mw == 10 && plan(4).duty_cycle_limit_ppm == 100'000);
    CHECK(plan(5).use == RegionUseCondition::not_for_messaging && plan(5).lbt_required);
    CHECK(plan(5).single_transmission_limit_ms == 1000 && plan(5).power_limit_mw == 50);
    constexpr std::array<std::uint16_t, 4> kAs923{6, 7, 8, 9};
    for (const auto id : kAs923) {
        CHECK(plan(id).evidence == RegionLimitEvidence::per_country);
        CHECK(plan(id).power_limit_mw == 0 && plan(id).dwell_limit_ms == 400);
    }
    CHECK(region_channel_hz(plan(6), 0) == 923'200'000U);
    CHECK(region_channel_hz(plan(7), 0) == 921'400'000U);
    CHECK(region_channel_hz(plan(8), 0) == 916'600'000U);
    CHECK(region_channel_hz(plan(9), 0) == 917'300'000U);
    CHECK(plan(10).power_limit_mw == 25 && plan(10).power_reference == RegionPowerReference::eirp);
    CHECK(plan(10).use == RegionUseCondition::category_to_confirm);
    CHECK(region_channel_hz(plan(11), 2) == 865'985'000U && region_channel_hz(plan(11), 3) == 0);
    CHECK(plan(11).power_limit_mw == 25 && plan(11).duty_cycle_limit_ppm == 10'000);
    CHECK(plan(12).evidence == RegionLimitEvidence::regulator_unverified);
    CHECK(plan(12).power_limit_mw == 0);
}
}  // namespace

int main() {
    plans_match_region_catalog();
    only_us915_uses_the_bench_profile();
    validation_refuses_bad_rows();
    heltec_band_coverage();
    decisions_match_bench_grant();
    recorded_limits();
    if (failures != 0) return EXIT_FAILURE;
    std::cout << "PASS: 6 region radio plan scenario groups\n";
    return EXIT_SUCCESS;
}
