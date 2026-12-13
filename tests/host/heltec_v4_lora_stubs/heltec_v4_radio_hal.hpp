#pragma once
#include <cstdint>
#include "RadioLib.h"
namespace opentrail::target::heltec_v4_bench {
class HeltecV4RadioHal {
public:
    HeltecV4RadioHal(int, int, int) {}
    void yield() { radio_mock::now_us += 1000; }
    std::uint32_t spi_failures() const { return 0; }
};
}  // namespace opentrail::target::heltec_v4_bench
