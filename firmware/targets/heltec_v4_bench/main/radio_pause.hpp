#pragma once

// The main loop's pause between two passes, with the radio read in every tick.
//
// The SX1262 keeps one received frame, and reading it restarts reception. A
// loop that looks once per pass therefore loses the second of two frames that
// come close together: a repeater's copy starts about 30 ms after the original
// ends, and reading the original later than that cuts the copy off (OT-0765).
//
// Only the radio's completions are served here (a frame received, a
// transmission over). Received frames wait in the driver's queue and are handled
// in the pass, one per pass, in the order received. While none waits, the frame
// to send may start here too (I-633): its waits are shorter than a pass.

#include <cstdint>

namespace opentrail::target::heltec_v4_bench {

template <typename Radio, typename SleepTick, typename NowMs>
void pause_reading_radio(Radio& radio, std::uint32_t ticks, SleepTick&& sleep_tick, NowMs&& now_ms) {
    for (std::uint32_t tick = 0; tick < ticks; ++tick) {
        sleep_tick();
        if (!radio.running()) continue;
        const auto now = now_ms();
        radio.service(now);
        radio.launch_queued(now);
    }
}

}  // namespace opentrail::target::heltec_v4_bench
