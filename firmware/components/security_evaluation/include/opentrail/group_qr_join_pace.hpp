#pragma once

// I-550: when a QR group join uses the radio and the app task, and when other
// group traffic may. Local timing only: no frame, check or stored record
// changes. Host model: the caller gives a monotonic clock in ms.

#include <cstdint>

namespace opentrail::security_evaluation {

class GroupQrJoinPace {
public:
    // The other board reads its radio once per loop pass and its radio holds
    // one more frame. Two join frames closer than this could reach it inside
    // one pass, and a third would be lost and cost a 2.3 to 4 s repeat.
    static constexpr std::uint64_t kFrameGapMs = 500;
    // Slow group message work waits while join frames come and go; a join
    // that stands still (the other board is away) holds nothing back.
    static constexpr std::uint64_t kExchangeMs = 3000;
    // After this board's join ends, the other board may still be storing its
    // last receipt.
    static constexpr std::uint64_t kQuietAfterMs = 1500;

    // Work after a finished join (keys into place, roster N+1: seconds) waits
    // this long at most for the last receipt to go out first.
    static constexpr std::uint64_t kLastReceiptMs = 2000;

    void received(std::uint64_t now) { note(now); }
    void launched(std::uint64_t now) {
        note(now);
        launched_at_ = now;
        any_launched_ = true;
    }
    void finished(std::uint64_t now) {
        finished_at_ = now;
        finished_ = true;
    }
    void reset() { *this = {}; }

    // True while the work after a finished join lets the last receipt go first.
    // `owes`: that receipt has not been sent yet.
    [[nodiscard]] bool last_receipt_first(bool owes, std::uint64_t now) {
        if (!owes) return false;
        if (!owing_) {
            owing_ = true;
            owing_since_ = now;
        }
        return since(now, owing_since_) < kLastReceiptMs;
    }

    // A join frame may go to the radio.
    [[nodiscard]] bool may_launch(std::uint64_t now) const {
        return !any_launched_ || since(now, launched_at_) >= kFrameGapMs;
    }
    // Join frames are coming and going right now.
    [[nodiscard]] bool exchanging(std::uint64_t now) const {
        return !finished_ && any_frame_ && since(now, frame_at_) < kExchangeMs;
    }
    // A finished join that only answers repeats no longer holds back group
    // messages; its own frames still go first.
    [[nodiscard]] bool lets_groups_send(std::uint64_t now) const {
        return finished_ && since(now, finished_at_) >= kQuietAfterMs;
    }

private:
    // Two callers read the clock at different points of one pass.
    static std::uint64_t since(std::uint64_t now, std::uint64_t at) { return now >= at ? now - at : 0; }
    void note(std::uint64_t now) {
        frame_at_ = now;
        any_frame_ = true;
    }
    std::uint64_t frame_at_{0}, launched_at_{0}, finished_at_{0}, owing_since_{0};
    bool any_frame_{false}, any_launched_{false}, finished_{false}, owing_{false};
};

}  // namespace opentrail::security_evaluation
