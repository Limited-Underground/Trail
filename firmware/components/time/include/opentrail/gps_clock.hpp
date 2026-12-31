#pragma once
// A clock set from a GPS receiver's NMEA "RMC" sentences, for a board without
// another source of time. The receiver runs from the start until the time is
// known, then about once a day. No time known: no clock, never a guess.
//
// Only the time, the date and the receiver's own "valid" flags are read; the
// position in the sentence is skipped and never kept. One task; no hardware.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>

namespace opentrail::time {

// Days since 1970-01-01 of a Gregorian date from 1970 on.
[[nodiscard]] constexpr std::int64_t days_since_1970(int year, int month, int day) {
    std::int64_t days = 365LL * (year - 1970) + (year - 1969) / 4 - (year - 1901) / 100 + (year - 1601) / 400;
    constexpr int before[]{0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return days + before[month - 1] + (leap && month > 2) + day - 1;
}

struct TimeZone {
    std::int16_t standard_minutes{0};  // from UTC, without summer time
    bool us_summer_time{false};        // second Sunday of March to first Sunday of November, 2:00
};

// The local time for a UTC time, both in seconds since 1970.
[[nodiscard]] constexpr std::int64_t local_seconds(std::int64_t utc, TimeZone zone) {
    const std::int64_t standard = utc + zone.standard_minutes * 60;
    if (!zone.us_summer_time) return standard;
    int year = 1970 + static_cast<int>(standard / 86400 / 366);
    while (days_since_1970(year + 1, 1, 1) * 86400 <= standard) ++year;
    // 1970-01-01 was a Thursday; the first Sunday on or after a day:
    const auto sunday = [](std::int64_t day) { return day + (6 - (day + 3) % 7); };
    const auto begin = (sunday(days_since_1970(year, 3, 1)) + 7) * 86400 + 2 * 3600;  // standard time
    const auto end = sunday(days_since_1970(year, 11, 1)) * 86400 + 1 * 3600;         // 2:00 summer time
    return standard >= begin && standard < end ? standard + 3600 : standard;
}

// Reads one byte at a time. Every sentence with a good checksum counts; the
// time comes only from an RMC sentence that the receiver marks valid.
class RmcTimeReader final {
public:
    // The UTC time (seconds since 1970) when this byte completed such a sentence.
    std::optional<std::int64_t> take(char c) {
        if (c == '$') {
            size_ = 0;
            open_ = true;
            return {};
        }
        if (!open_) return {};
        if (c == '\r' || c == '\n') {
            open_ = false;
            return finish();
        }
        if (size_ == text_.size() || c < ' ' || c > '~') {
            open_ = false;
            return {};
        }
        text_[size_++] = c;
        return {};
    }
    [[nodiscard]] std::uint32_t sentences() const { return sentences_; }

private:
    static int hex(char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    }
    std::optional<std::int64_t> finish() {
        if (size_ < 9 || text_[size_ - 3] != '*') return {};
        const int high = hex(text_[size_ - 2]), low = hex(text_[size_ - 1]);
        const std::size_t body = size_ - 3;
        unsigned sum = 0;
        for (std::size_t i = 0; i < body; ++i) sum ^= static_cast<unsigned char>(text_[i]);
        if (high < 0 || low < 0 || sum != static_cast<unsigned>(high * 16 + low)) return {};
        ++sentences_;
        if (text_[2] != 'R' || text_[3] != 'M' || text_[4] != 'C' || text_[5] != ',') return {};
        // 1 time hhmmss(.s), 2 status, 9 date ddmmyy, 12 mode (newer receivers).
        std::array<std::size_t, 14> at{};
        std::size_t fields = 0;
        for (std::size_t i = 0; i < body && fields < at.size(); ++i)
            if (text_[i] == ',') at[fields++] = i + 1;
        if (fields < 9) return {};
        const auto length = [&](std::size_t field) { return (field < fields ? at[field] - 1 : body) - at[field - 1]; };
        if (length(1) < 6 || length(2) != 1 || text_[at[1]] != 'A' || length(9) != 6) return {};
        if (fields >= 12 && length(12) == 1) {
            const char mode = text_[at[11]];
            if (mode == 'N' || mode == 'E' || mode == 'M' || mode == 'S') return {};  // none, estimated, by hand, simulated
        }
        int hour = 0, minute = 0, second = 0, day = 0, month = 0, year = 0;
        if (!two(at[0], hour) || !two(at[0] + 2, minute) || !two(at[0] + 4, second) || !two(at[8], day) ||
            !two(at[8] + 2, month) || !two(at[8] + 4, year)) return {};
        constexpr int longest[]{31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (hour > 23 || minute > 59 || second > 60 || month < 1 || month > 12 || day < 1 || day > longest[month - 1] ||
            year < 26) return {};  // before this program existed: not a real time
        return days_since_1970(2000 + year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
    }
    bool two(std::size_t at, int& out) const {
        const char a = text_[at], b = text_[at + 1];
        if (a < '0' || a > '9' || b < '0' || b > '9') return false;
        out = (a - '0') * 10 + (b - '0');
        return true;
    }
    std::array<char, 100> text_{};  // the standard's longest is 82
    std::size_t size_{0};
    std::uint32_t sentences_{0};
    bool open_{false};
};

class GpsClock final {
public:
    static constexpr std::uint64_t kSilentMs = 15'000;         // no sentence by then: no receiver
    static constexpr std::uint64_t kEveryMs = 86'400'000;      // next reading, also when there was no receiver
    static constexpr std::uint64_t kRefreshMs = 900'000;       // a later reading gives up after this
    static constexpr std::uint64_t kRetryMs = 3'600'000;       // and tries again after this
    static constexpr std::uint64_t kGoodForMs = 7 * kEveryMs;  // without a new reading the time is no longer shown

    enum class Receiver : std::uint8_t { searching, off, not_found };

    // Whether the receiver should have power now.
    [[nodiscard]] bool wants_receiver(std::uint64_t now) {
        if (receiver_ == Receiver::searching) {
            const auto on = now - since_ms_;
            if (!reader_.sentences() && on >= kSilentMs) rest(Receiver::not_found, now, kEveryMs);
            // Without any time yet it goes on until there is one.
            else if (utc(now) && on >= kRefreshMs) rest(Receiver::off, now, kRetryMs);
        } else if (now >= next_ms_) {
            receiver_ = Receiver::searching;
            since_ms_ = now;
            reader_ = {};
            last_.reset();
        }
        return receiver_ == Receiver::searching;
    }

    void byte(char c, std::uint64_t now) {
        if (receiver_ != Receiver::searching) return;
        const auto read = reader_.take(c);
        if (!read) return;
        // Two readings must agree with the time that passed between them.
        const auto apart = last_ ? *read - *last_ - static_cast<std::int64_t>((now - last_ms_) / 1000) : 99;
        last_ = read;
        last_ms_ = now;
        if (apart < -1 || apart > 1) return;
        set_utc_ = *read;
        set_ms_ = now;
        rest(Receiver::off, now, kEveryMs);
    }

    [[nodiscard]] std::optional<std::int64_t> utc(std::uint64_t now) const {
        if (!set_utc_ || now - set_ms_ >= kGoodForMs) return {};
        return *set_utc_ + static_cast<std::int64_t>((now - set_ms_) / 1000);
    }
    [[nodiscard]] Receiver receiver() const { return receiver_; }

private:
    void rest(Receiver why, std::uint64_t now, std::uint64_t for_ms) {
        receiver_ = why;
        next_ms_ = now + for_ms;
    }
    RmcTimeReader reader_{};
    std::optional<std::int64_t> last_{}, set_utc_{};
    std::uint64_t last_ms_{0}, set_ms_{0}, since_ms_{0}, next_ms_{0};
    Receiver receiver_{Receiver::searching};
};

// "3:05 PM", or "15:05 UTC" for the zone without an offset.
[[nodiscard]] inline std::array<char, 12> clock_text(std::int64_t utc, TimeZone zone) {
    const auto minute = static_cast<unsigned>(local_seconds(utc, zone) / 60 % 1440);
    std::array<char, 12> text{};
    if (zone.standard_minutes == 0) {
        std::snprintf(text.data(), text.size(), "%02u:%02u UTC", minute / 60 % 24, minute % 60);
    } else {
        std::snprintf(text.data(), text.size(), "%u:%02u %s", minute / 60 % 12 ? minute / 60 % 12 : 12, minute % 60,
                      minute < 720 ? "AM" : "PM");
    }
    return text;
}

}  // namespace opentrail::time
