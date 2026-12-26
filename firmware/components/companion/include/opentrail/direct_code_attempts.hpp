#pragma once
// I-539: how often another board may try a code here. A chat by code proves
// the code with CPace, so one attempt tests exactly one code. This counts the
// attempts in which the other board could test one and did not prove it knew the
// right one. RAM only: every attempt needs this board's person to enter a code.

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::companion {

class DirectCodeAttempts final {
public:
    static constexpr std::size_t kLimit = 5;
    static constexpr std::uint64_t kWindowMs = 30ULL * 60 * 1000;

    [[nodiscard]] bool allowed(std::uint64_t now_ms) const {
        std::size_t recent = 0;
        for (std::size_t i = 0; i < count_; ++i) {
            // A clock that went back counts as recent.
            if (now_ms < spent_[i] || now_ms - spent_[i] < kWindowMs) ++recent;
        }
        return recent < kLimit;
    }
    void spent(std::uint64_t now_ms) {
        if (count_ == kLimit) {
            for (std::size_t i = 1; i < kLimit; ++i) spent_[i - 1] = spent_[i];
            --count_;
        }
        spent_[count_++] = now_ms;
    }

private:
    std::array<std::uint64_t, kLimit> spent_{};
    std::size_t count_{0};
};

}  // namespace opentrail::companion
