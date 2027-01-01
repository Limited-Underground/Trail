#pragma once

// One pass of a repeater between its radio and its rules (repeater_relay.hpp).
// Only what RepeaterRelay hands out is ever given to the radio, one frame at a
// time. `Radio` is a radio::RadioTransport with launch_queued() and counters()
// (the Heltec driver; a stand-in in the host test).

#include <array>
#include <cstdint>
#include <optional>

#include "opentrail/radio_transport.hpp"
#include "opentrail/repeater_relay.hpp"

namespace opentrail::delivery {

template <typename Radio>
class RepeaterLoop {
public:
    RepeaterLoop(Radio& radio, RepeaterRelay& relay) : radio_(radio), relay_(relay) {}

    // What became of the frame received in this pass, if there was one.
    std::optional<RepeaterRelay::Result> pass(std::uint64_t now_ms) {
        const auto before = radio_.counters();
        radio_.service(now_ms);
        std::optional<RepeaterRelay::Result> result;
        std::array<std::uint8_t, radio::kMaximumFrameBytes> frame{};
        const auto got = radio_.receive({frame.data(), frame.size()});
        if (got.has_frame()) {
            last_heard_ = got.metadata;
            last_heard_->received_at_ms = now_ms;
            result = relay_.on_frame({frame.data(), got.received_bytes}, now_ms);
        }
        // Received frames first: the next pass may bring another.
        else radio_.launch_queued(now_ms);

        const auto status = radio_.status();
        if (handed_ && status.transmit_queue_depth == 0) {
            const auto after = radio_.counters();
            if (after.tx_refused != before.tx_refused || after.tx_prelaunch_dropped != before.tx_prelaunch_dropped ||
                status.state != radio::RadioState::transmitting) relay_.not_sent();
            else relay_.sent(now_ms);
            handed_ = false;
        }
        if (!handed_ && status.transmit_queue_depth == 0 && status.state == radio::RadioState::receiving) {
            const auto next = relay_.next(now_ms);
            if (next.size) handed_ = radio_.send_as(next, now_ms, radio::AirPriority::forward).accepted();
        }
        return result;
    }

    // The signal of the last frame of any kind.
    [[nodiscard]] const std::optional<radio::LinkMetadata>& last_heard() const { return last_heard_; }

private:
    Radio& radio_;
    RepeaterRelay& relay_;
    std::optional<radio::LinkMetadata> last_heard_{};
    bool handed_{false};  // the radio holds the frame relay_.next() gave
};

}  // namespace opentrail::delivery
