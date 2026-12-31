#pragma once
// The GPS module's power and its bytes, for the repeater's clock. Nothing here
// reads a position (opentrail/gps_clock.hpp takes the time only).
#include <cstdint>

#include "opentrail/gps_clock.hpp"

namespace opentrail::target::heltec_v4_bench {

class RepeaterGps final {
public:
    // Powers the module as the clock asks and hands over what has arrived;
    // never waits for more.
    void service(time::GpsClock& clock, std::uint64_t now_ms);

private:
    bool power(bool on);
    bool on_{false};
    bool failed_{false};
};

}  // namespace opentrail::target::heltec_v4_bench
