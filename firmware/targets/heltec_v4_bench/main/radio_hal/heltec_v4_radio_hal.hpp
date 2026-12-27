#pragma once

// The product's RadioLib HAL for the Heltec V4 SX1262 (I-347).
//
// Pins, timing and interrupts come from the shared Esp32RadioLibHal
// (heltec_v4_radio_diag), unchanged: earlier evaluation builds pin its exact
// bytes. Only the SPI bus is this HAL's own: every transfer is copied through
// one DMA-capable block made once at start (spi_bounce_transfer.hpp), so the
// SPI driver never allocates per transfer, and a transfer that cannot run
// returns an error to RadioLib instead of aborting the board.

#include <cstddef>
#include <cstdint>

#include <RadioLib.h>
#include "driver/spi_master.h"
#include "esp32_radiolib_hal.hpp"

namespace opentrail::target::heltec_v4_bench {

class HeltecV4RadioHal final : public RadioLibHal {
public:
    HeltecV4RadioHal(int sck, int miso, int mosi);
    HeltecV4RadioHal(const HeltecV4RadioHal&) = delete;
    HeltecV4RadioHal& operator=(const HeltecV4RadioHal&) = delete;

    void init() override;
    void term() override;

    void pinMode(uint32_t pin, uint32_t mode) override;
    void digitalWrite(uint32_t pin, uint32_t value) override;
    uint32_t digitalRead(uint32_t pin) override;
    void attachInterrupt(uint32_t interrupt_num, void (*callback)(void), uint32_t mode) override;
    void detachInterrupt(uint32_t interrupt_num) override;
    void delay(RadioLibTime_t milliseconds) override;
    void delayMicroseconds(RadioLibTime_t microseconds) override;
    RadioLibTime_t millis() override;
    RadioLibTime_t micros() override;
    long pulseIn(uint32_t pin, uint32_t state, RadioLibTime_t timeout) override;
    void spiBegin() override;
    void spiBeginTransaction() override;
    void spiTransfer(uint8_t* out, size_t length, uint8_t* in) override;
    void spiEndTransaction() override;
    void spiEnd() override;
    void yield() override;
    void pullUpDown(uint32_t pin, bool enable, bool up) override;

    // Transfers that did not run (no DMA block, oversize, bus error). RadioLib
    // read all-zero input for each, an error status, and the driver faulted.
    [[nodiscard]] uint32_t spi_failures() const { return spi_failures_; }

#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
    // I-554: when the V4.2 front end's CSD (GPIO2) and CPS (GPIO46) last changed.
    struct FrontEndTimes { int64_t csd_off{0}, csd_on{0}, cps_on{0}; bool csd{false}, cps{false}; };
    [[nodiscard]] FrontEndTimes front_end_times() const { return front_end_; }
#endif

private:
    // Its own SPI is never started; only its pin and timing calls are used.
    Esp32RadioLibHal pins_;
    int sck_;
    int miso_;
    int mosi_;
    spi_device_handle_t spi_{nullptr};
    bool bus_initialized_{false};
    // One DMA-capable block, allocated once and kept: transmit half, then
    // receive half, kSpiBounceBytes each.
    uint8_t* dma_{nullptr};
    uint32_t spi_failures_{0};
#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
    FrontEndTimes front_end_{};
#endif
};

}  // namespace opentrail::target::heltec_v4_bench
