#pragma once
#include <cstdint>
#include "RadioLib.h"
namespace opentrail::target::heltec_v4_bench {
class HeltecV4RadioHal {
public:
    HeltecV4RadioHal(int sck, int miso, int mosi) { radio_mock::hal_pins = {sck, miso, mosi}; }
    void yield() { radio_mock::now_us += 1000; }
    std::uint32_t spi_failures() const { return 0; }
    void delayMicroseconds(std::uint32_t us) {
        radio_mock::now_us += us;
        (void)radio_mock::op("delay_" + std::to_string(us));
    }
    // BUSY: GPIO13 on the Heltec boards, GPIO47 on the ThinkNode G3.
    std::uint32_t digitalRead(std::uint32_t pin) { return (pin == 13 || pin == 47) && radio_mock::busy_stuck ? 1U : 0U; }
    void digitalWrite(std::uint32_t, std::uint32_t) {}
    void spiBeginTransaction() {}
#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
    struct FrontEndTimes { std::int64_t csd_off{0}, csd_on{0}, cps_on{0}; bool csd{false}, cps{false}; };
    FrontEndTimes front_end_times() const { return {}; }
#endif
    void spiEndTransaction() {}
    // GetStatus (0xC0, NOP): chip mode in bits 6-4 of the second byte.
    void spiTransfer(std::uint8_t* out, std::size_t length, std::uint8_t* in) {
        for (std::size_t i = 0; i < length; ++i) in[i] = 0;
        if (length != 2 || out[0] != 0xC0) return;
        ++radio_mock::status_reads;
        (void)radio_mock::op("get_status");
        if (radio_mock::status_override >= 0) {
            in[1] = static_cast<std::uint8_t>(radio_mock::status_override);
            return;
        }
        unsigned mode = 0x2;  // STDBY_RC
        if (radio_mock::chip_mode == radio_mock::Mode::rx || radio_mock::chip_mode == radio_mock::Mode::cad) mode = 0x5;
        if (radio_mock::chip_mode == radio_mock::Mode::tx) mode = 0x6;
        in[1] = static_cast<std::uint8_t>(mode << 4);
    }
};
}  // namespace opentrail::target::heltec_v4_bench
