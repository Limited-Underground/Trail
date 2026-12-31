#pragma once
// Which screen a board shows, for any board with a display and one button:
//   the start logo, then page 0; a press goes to the next page;
//   30 s after the last press the logo as screen saver, after 3 minutes the
//   display goes off; a press then brings back page 0;
//   an alert (a PIN, a reset question, an error) lights the display and stays
//   until it is taken back; then page 0 again.
// ScreenPump puts it on the display in small steps: at most one eighth of the
// screen per call, so a loop that also reads a radio is never held up by a
// whole picture (about 25 ms at 400 kHz; an eighth is about 3.5 ms).
//
// No hardware and no clock here; one task.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/oled_presentation.hpp"

namespace opentrail::ui {

enum class ScreenView : std::uint8_t { logo, page, off, alert };

class ScreenPager final {
public:
    static constexpr std::uint64_t kLogoAfterMs = 30'000;
    static constexpr std::uint64_t kOffAfterMs = 180'000;
    static constexpr std::uint64_t kDebounceMs = 30;

    // The start logo stays until pages_from_ms.
    ScreenPager(std::size_t pages, std::uint64_t pages_from_ms) : pages_(pages), used_ms_(pages_from_ms) {}

    // The button as read now; call it often. True when this was a new press.
    // A button already held at the start counts only after it was let go.
    bool button(bool pressed, std::uint64_t now) {
        if (pressed != raw_) {
            raw_ = pressed;
            raw_since_ms_ = now;
        }
        if (raw_ == steady_ || now - raw_since_ms_ < kDebounceMs) return false;
        steady_ = raw_;
        if (!steady_) return false;
        const auto was = view(now);
        if (was == ScreenView::alert) return true;  // stays, whatever is pressed
        page_ = was == ScreenView::page ? (page_ + 1) % pages_ : 0;
        used_ms_ = now;
        return true;
    }

    void alert(bool on, std::uint64_t now) {
        if (alert_ && !on) {
            page_ = 0;
            used_ms_ = now;
        }
        alert_ = on;
    }

    [[nodiscard]] ScreenView view(std::uint64_t now) const {
        if (alert_) return ScreenView::alert;
        if (now < used_ms_) return ScreenView::logo;
        const auto idle = now - used_ms_;
        return idle >= kOffAfterMs ? ScreenView::off : idle >= kLogoAfterMs ? ScreenView::logo : ScreenView::page;
    }
    [[nodiscard]] std::size_t page() const { return page_; }

private:
    const std::size_t pages_;
    std::uint64_t used_ms_;
    std::uint64_t raw_since_ms_{0};
    std::size_t page_{0};
    bool raw_{true}, steady_{true}, alert_{false};
};

using ScreenPixels = std::array<std::uint8_t, oled_presentation::kWidth * oled_presentation::kHeight / 8>;

// `Panel` has draw_strip(row, 128 bytes) and light(on), each false when it failed.
template <typename Panel>
class ScreenPump final {
public:
    explicit ScreenPump(Panel& panel) : panel_(panel) {}

    // What the display should show; nothing is sent here.
    void show(const ScreenPixels& wanted) {
        wanted_ = wanted;
        on_ = true;
    }
    void off() { on_ = false; }

    // One step towards it. True while there is more to do. A dark display is
    // lit only once the new picture is complete, so an old one never flashes up.
    bool step() {
        if (failed_) return false;
        if (!on_) {
            if (lit_ && check(panel_.light(false))) lit_ = false;
            return false;
        }
        for (std::size_t row = 0; row < oled_presentation::kRows; ++row) {
            const auto from = wanted_.begin() + static_cast<std::ptrdiff_t>(row * oled_presentation::kWidth);
            const auto to = shown_.begin() + static_cast<std::ptrdiff_t>(row * oled_presentation::kWidth);
            const auto end = from + static_cast<std::ptrdiff_t>(oled_presentation::kWidth);
            if (known_[row] && std::equal(from, end, to)) continue;
            if (!check(panel_.draw_strip(row, &*from))) return false;
            std::copy(from, end, to);
            known_[row] = true;
            return true;
        }
        if (!lit_ && check(panel_.light(true))) lit_ = true;
        return false;
    }
    [[nodiscard]] bool failed() const { return failed_; }  // stays: the caller goes on without a display

private:
    bool check(bool done) {
        failed_ = failed_ || !done;
        return done;
    }
    Panel& panel_;
    ScreenPixels wanted_{}, shown_{};
    std::array<bool, oled_presentation::kRows> known_{};
    bool on_{true}, lit_{true}, failed_{false};
};

}  // namespace opentrail::ui
