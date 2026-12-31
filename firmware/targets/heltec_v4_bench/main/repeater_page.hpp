#pragma once

#include <array>
#include <cstdint>
#include <cstdio>

#include "heltec_v4_battery.hpp"

namespace opentrail::target::heltec_v4_bench {

// The MeshTrail Repeater's screen: one photo shows its version, battery and
// uptime together. A row holds 21 characters; a longer version ends in '~'.
struct RepeaterPage {
    std::array<char, 40> firmware{};
    std::array<char, 22> battery{};
    std::array<char, 22> uptime{};
};

// "4.01V 79%", or "?" without a valid reading. The voltage is cut to two
// decimals, never rounded up; the log has the millivolts.
inline RepeaterPage repeater_page(const char* version, const heltec_v4::BatteryReading& battery,
                                  std::uint64_t uptime_s) {
    RepeaterPage page{};
    std::snprintf(page.firmware.data(), page.firmware.size(), "%.39s", version);
    if (battery.valid) {
        std::snprintf(page.battery.data(), page.battery.size(), "BAT %u.%02uV %u%%", battery.millivolts / 1000U,
                      battery.millivolts % 1000U / 10U, static_cast<unsigned>(battery.percent));
    } else {
        std::snprintf(page.battery.data(), page.battery.size(), "BAT ?");
    }
    const auto days = static_cast<unsigned>(uptime_s / 86400 % 100000);
    const auto hours = static_cast<unsigned>(uptime_s / 3600 % 24);
    const auto minutes = static_cast<unsigned>(uptime_s / 60 % 60);
    if (days != 0) {
        std::snprintf(page.uptime.data(), page.uptime.size(), "UP %uD %02uH %02uM", days, hours, minutes);
    } else {
        std::snprintf(page.uptime.data(), page.uptime.size(), "UP %uH %02uM", hours, minutes);
    }
    return page;
}

}  // namespace opentrail::target::heltec_v4_bench
