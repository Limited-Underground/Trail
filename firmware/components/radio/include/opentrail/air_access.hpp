#pragma once

#include <algorithm>
#include <cstdint>

namespace opentrail::radio {

// How soon a frame may go when others want the air too. Only the sending board
// knows it: nothing in a frame says so, and no other board can tell.
enum class AirPriority : std::uint8_t {
    prompt = 0,  // a confirmation, or an exchange another board waits in
    urgent,      // "Need assistance"
    normal,      // texts, keys, member lists
    background,  // locations, names, people nearby, beacons
    forward,     // a repeater's copy of another board's frame
};

// When one waiting frame may be tried (I-633). A first wait by priority, then a
// new one each time the channel was found busy. Every wait is random and none
// depends on the frame's length: boards that heard the same frame would
// otherwise try again together. The waits grow, so two urgent senders do not
// keep meeting. The frame is given up by time, never by a number of tries.
class AirAccess {
public:
    // At most this long in the radio. Below the shortest time after which a
    // sender repeats an unanswered frame (4 s).
    static constexpr std::uint64_t kLimitMs = 3000;

    struct Waits {
        std::uint16_t first_from, first_to;  // before the first try
        std::uint16_t busy_from, busy_to;    // after the first busy channel
        std::uint16_t busy_most;             // busy_to doubles up to this
        std::uint16_t limit{kLimitMs};       // given up after this long
    };
    [[nodiscard]] static constexpr Waits waits(AirPriority priority) {
        switch (priority) {
            case AirPriority::prompt: return {0, 0, 10, 80, 160};
            case AirPriority::urgent: return {0, 20, 10, 60, 240};
            case AirPriority::normal: return {20, 100, 60, 240, 960};
            // As before I-633: one to three frame lengths (92 ms the largest),
            // three times at most. The sender repeats an unanswered text after
            // 4 s and its contact takes a copy for one only within 2 s, so a
            // late copy is worse than none.
            case AirPriority::forward: return {0, 0, 60, 270, 270, 830};
            case AirPriority::background: break;
        }
        return {60, 300, 120, 480, 1200};
    }

    void queued(AirPriority priority, std::uint64_t now_ms, std::uint32_t random) {
        priority_ = priority;
        queued_ms_ = now_ms;
        busy_ = 0;
        const auto w = waits(priority);
        try_ms_ = now_ms + draw(w.first_from, w.first_to, random);
    }
    [[nodiscard]] bool may_try(std::uint64_t now_ms) const { return now_ms >= try_ms_; }

    // The channel was busy. False: the frame has waited long enough, give it up.
    [[nodiscard]] bool busy(std::uint64_t now_ms, std::uint32_t random) {
        const auto w = waits(priority_);
        const auto to = std::min<std::uint32_t>(w.busy_most, std::uint32_t{w.busy_to} << std::min(busy_, 4U));
        if (busy_ < 4U) ++busy_;
        try_ms_ = now_ms + draw(w.busy_from, to, random);
        return try_ms_ < queued_ms_ + w.limit;
    }

    // Something more urgent waits behind this frame: it takes that priority, so
    // it does not hold the other one up. Its time in the radio stays.
    void raise(AirPriority priority, std::uint64_t now_ms, std::uint32_t random) {
        if (priority_ <= priority) return;
        priority_ = priority;
        busy_ = 0;
        const auto w = waits(priority);
        try_ms_ = std::min(try_ms_, now_ms + draw(w.first_from, w.first_to, random));
    }

    [[nodiscard]] std::uint64_t waited_ms(std::uint64_t now_ms) const {
        return now_ms > queued_ms_ ? now_ms - queued_ms_ : 0;
    }
    [[nodiscard]] AirPriority priority() const { return priority_; }
    [[nodiscard]] std::uint64_t try_ms() const { return try_ms_; }

private:
    static std::uint64_t draw(std::uint32_t from, std::uint32_t to, std::uint32_t random) {
        return from + random % (to - from + 1U);
    }
    AirPriority priority_{AirPriority::normal};
    std::uint64_t queued_ms_{0};
    std::uint64_t try_ms_{0};
    unsigned busy_{0};
};

}  // namespace opentrail::radio
