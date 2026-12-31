#pragma once
// The MeshTrail Repeater's screens, from values to pixels. The pictures for the
// documentation come from this same code. A row holds 21 characters.
#include <array>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string_view>

#include "heltec_v4_battery.hpp"
#include "opentrail/gps_clock.hpp"
#include "opentrail/screen_pager.hpp"
#include "trail_startup_logo.hpp"

namespace opentrail::target::heltec_v4_bench {

struct RepeaterFacts {
    const char* version{""};
    std::uint32_t id{0};
    unsigned devices{0};
    const char* region{""};
    std::uint32_t frequency_hz{0};
    heltec_v4::BatteryReading battery{};
    std::uint64_t uptime_s{0};
    std::optional<std::int64_t> utc{};
    time::TimeZone zone{};
    time::GpsClock::Receiver gps{time::GpsClock::Receiver::searching};
    // Since the start; a restart begins at zero.
    std::uint32_t messages{0};
    std::uint32_t heard{0}, passed_on{0}, refused{0}, other{0}, waits{0};
    // The last frame of any kind on the channel.
    bool signal{false};
    std::uint64_t signal_age_s{0};
    int rssi_dbm{0};
    int snr_quarter_db{0};
    std::uint32_t free_memory{0};
};

using RepeaterRows = std::array<std::array<char, 40>, ui::oled_presentation::kRows>;
inline constexpr std::size_t kRepeaterPages = 4;

template <typename... Values>
void repeater_row(RepeaterRows& rows, std::size_t row, const char* format, Values... values) {
    std::snprintf(rows[row].data(), rows[row].size(), format, values...);
}

// "2H 05M" or "3D 00H 01M".
inline std::array<char, 24> repeater_uptime(std::uint64_t s) {
    std::array<char, 24> text{};
    const auto days = static_cast<unsigned>(s / 86400 % 100000);
    const auto hours = static_cast<unsigned>(s / 3600 % 24), minutes = static_cast<unsigned>(s / 60 % 60);
    if (days) std::snprintf(text.data(), text.size(), "%uD %02uH %02uM", days, hours, minutes);
    else std::snprintf(text.data(), text.size(), "%uH %02uM", hours, minutes);
    return text;
}

// At most 7 characters: from ten million on "12.3M".
inline std::array<char, 16> repeater_count(std::uint32_t n) {
    std::array<char, 16> text{};
    if (n < 10'000'000) std::snprintf(text.data(), text.size(), "%" PRIu32, n);
    else std::snprintf(text.data(), text.size(), "%" PRIu32 ".%" PRIu32 "M", n / 1'000'000, n / 100'000 % 10);
    return text;
}

inline RepeaterRows repeater_page(std::size_t page, const RepeaterFacts& f) {
    RepeaterRows r{};
    switch (page) {
    case 0:
        repeater_row(r, 0, "REPEATER          1/4");
        // No time, no clock: the row stays empty.
        if (f.utc) repeater_row(r, 2, "TIME %s", time::clock_text(*f.utc, f.zone).data());
        // The voltage is cut to two decimals, never rounded up; the log has the millivolts.
        if (f.battery.valid) {
            repeater_row(r, 3, "BAT %u.%02uV %u%%", f.battery.millivolts / 1000U, f.battery.millivolts % 1000U / 10U,
                         static_cast<unsigned>(f.battery.percent));
        } else {
            repeater_row(r, 3, "BAT ?");
        }
        repeater_row(r, 4, "UP %s", repeater_uptime(f.uptime_s).data());
        repeater_row(r, 6, "MESSAGES PASSED ON");
        repeater_row(r, 7, "%" PRIu32 " SINCE START", f.messages);
        break;
    case 1:
        repeater_row(r, 0, "RADIO             2/4");
        repeater_row(r, 2, "REGION %s", f.region);
        repeater_row(r, 3, "FREQ %u.%u MHZ", static_cast<unsigned>(f.frequency_hz / 1000000),
                     static_cast<unsigned>(f.frequency_hz / 100000 % 10));
        if (!f.signal) {
            repeater_row(r, 5, "NOTHING HEARD YET");
            break;
        }
        if (f.signal_age_s < 60) repeater_row(r, 5, "HEARD %uS AGO", static_cast<unsigned>(f.signal_age_s));
        else if (f.signal_age_s < 86400) repeater_row(r, 5, "HEARD %s AGO", repeater_uptime(f.signal_age_s).data());
        else repeater_row(r, 5, "HEARD %uD AGO", static_cast<unsigned>(f.signal_age_s / 86400 % 100000));
        repeater_row(r, 6, "SIGNAL %d DBM", f.rssi_dbm);
        {
            const int tenths = f.snr_quarter_db * 10 / 4, size = tenths < 0 ? -tenths : tenths;
            repeater_row(r, 7, "SNR %s%d.%d DB", tenths < 0 ? "-" : "", size / 10, size % 10);
        }
        break;
    case 2:
        repeater_row(r, 0, "TRAFFIC           3/4");
        repeater_row(r, 1, "FRAMES SINCE START");
        repeater_row(r, 3, "%-13s %7s", "HEARD", repeater_count(f.heard).data());
        repeater_row(r, 4, "%-13s %7s", "PASSED ON", repeater_count(f.passed_on).data());
        repeater_row(r, 5, "%-13s %7s", "REFUSED", repeater_count(f.refused).data());
        repeater_row(r, 6, "%-13s %7s", "OTHER TRAFFIC", repeater_count(f.other).data());
        repeater_row(r, 7, "%-13s %7s", "AIR BUSY", repeater_count(f.waits).data());
        break;
    default:
        repeater_row(r, 0, "DEVICE            4/4");
        repeater_row(r, 2, "%.39s", f.version);
        repeater_row(r, 3, "NUMBER %08" PRIX32, f.id);
        repeater_row(r, 4, "SERVES %u DEVICE%s", f.devices, f.devices == 1 ? "" : "S");
        repeater_row(r, 5, "FREE MEMORY %" PRIu32 " KB", f.free_memory / 1024);
        repeater_row(r, 7, "%s", f.gps == time::GpsClock::Receiver::searching   ? "GPS SEARCHING"
                                 : f.gps == time::GpsClock::Receiver::not_found ? "GPS NOT FOUND"
                                                                                : "GPS IDLE");
        break;
    }
    return r;
}

// Nothing is passed on any more; `why` and `then` say it in one row each.
inline RepeaterRows repeater_alert(const char* why, const char* then, const char* version) {
    RepeaterRows r{};
    repeater_row(r, 0, "REPEATER STOPPED");
    repeater_row(r, 2, "%.21s", why);
    repeater_row(r, 4, "NOTHING IS PASSED ON");
    repeater_row(r, 5, "%.21s", then);
    repeater_row(r, 7, "%.39s", version);
    return r;
}

inline ui::ScreenPixels repeater_pixels(const RepeaterRows& rows) {
    ui::ScreenPixels pixels{};
    for (std::size_t i = 0; i < rows.size(); ++i) ui::oled_presentation::draw_text_row(pixels, i, rows[i].data());
    return pixels;
}

// The start logo and the screen saver, with "REPEATER <version>" below it.
inline ui::ScreenPixels repeater_logo(std::string_view line) {
    ui::ScreenPixels pixels = kTrailStartupLogoSsd1306;
    ui::oled_presentation::draw_text_row(pixels, ui::oled_presentation::kRows - 1, line);
    return pixels;
}

}  // namespace opentrail::target::heltec_v4_bench
