#include "heltec_v4_radio_hal.hpp"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
#include "esp_timer.h"
#endif
#include "spi_bounce_transfer.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
// Same bus, clock and mode as the shared Esp32RadioLibHal.
constexpr spi_host_device_t kSpiHost = SPI2_HOST;
constexpr int kSpiClockHz = 8'000'000;
}  // namespace

HeltecV4RadioHal::HeltecV4RadioHal(int sck, int miso, int mosi)
    : RadioLibHal(GPIO_MODE_INPUT, GPIO_MODE_OUTPUT, 0, 1, GPIO_INTR_POSEDGE, GPIO_INTR_NEGEDGE),
      pins_(sck, miso, mosi), sck_(sck), miso_(miso), mosi_(mosi) {}

void HeltecV4RadioHal::init() { spiBegin(); }

void HeltecV4RadioHal::term() { spiEnd(); }

void HeltecV4RadioHal::pinMode(uint32_t pin, uint32_t mode) { pins_.pinMode(pin, mode); }

void HeltecV4RadioHal::digitalWrite(uint32_t pin, uint32_t value) {
    pins_.digitalWrite(pin, value);
#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
    const bool high = value != 0;
    if (pin == 2 && high != front_end_.csd) {
        front_end_.csd = high;
        (high ? front_end_.csd_on : front_end_.csd_off) = esp_timer_get_time();
    } else if (pin == 46 && high != front_end_.cps) {
        front_end_.cps = high;
        if (high) front_end_.cps_on = esp_timer_get_time();
    }
#endif
}

uint32_t HeltecV4RadioHal::digitalRead(uint32_t pin) { return pins_.digitalRead(pin); }

void HeltecV4RadioHal::attachInterrupt(uint32_t interrupt_num, void (*callback)(void), uint32_t mode) {
    pins_.attachInterrupt(interrupt_num, callback, mode);
}

void HeltecV4RadioHal::detachInterrupt(uint32_t interrupt_num) { pins_.detachInterrupt(interrupt_num); }

void HeltecV4RadioHal::delay(RadioLibTime_t milliseconds) { pins_.delay(milliseconds); }

void HeltecV4RadioHal::delayMicroseconds(RadioLibTime_t microseconds) { pins_.delayMicroseconds(microseconds); }

RadioLibTime_t HeltecV4RadioHal::millis() { return pins_.millis(); }

RadioLibTime_t HeltecV4RadioHal::micros() { return pins_.micros(); }

long HeltecV4RadioHal::pulseIn(uint32_t pin, uint32_t state, RadioLibTime_t timeout) {
    return pins_.pulseIn(pin, state, timeout);
}

void HeltecV4RadioHal::yield() { pins_.yield(); }

void HeltecV4RadioHal::pullUpDown(uint32_t pin, bool enable, bool up) { pins_.pullUpDown(pin, enable, up); }

void HeltecV4RadioHal::spiBegin() {
    if (spi_ != nullptr) return;
    // I-347: made once and kept for the life of the board, so no transfer ever
    // allocates. Without it every transfer fails safely (spiTransfer).
    if (dma_ == nullptr) {
        dma_ = static_cast<uint8_t*>(heap_caps_aligned_alloc(radio_hal::kSpiBounceAlignment,
                                                             2 * radio_hal::kSpiBounceBytes,
                                                             MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    }
    spi_bus_config_t bus{};
    bus.mosi_io_num = mosi_;
    bus.miso_io_num = miso_;
    bus.sclk_io_num = sck_;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 512;
    ESP_ERROR_CHECK(spi_bus_initialize(kSpiHost, &bus, SPI_DMA_CH_AUTO));
    bus_initialized_ = true;
    spi_device_interface_config_t device{};
    device.clock_speed_hz = kSpiClockHz;
    device.mode = 0;
    device.spics_io_num = -1;
    device.queue_size = 1;
    ESP_ERROR_CHECK(spi_bus_add_device(kSpiHost, &device, &spi_));
}

void HeltecV4RadioHal::spiBeginTransaction() {}

void HeltecV4RadioHal::spiTransfer(uint8_t* out, size_t length, uint8_t* in) {
    // I-347: the bus only ever sees the fixed DMA-capable halves, so the SPI
    // driver never makes a bounce buffer and never reaches its clean-up after
    // a failed one (ESP-IDF 6.0.2 copies from a null pointer there). A failure
    // is counted and RadioLib reads zeros, an error status, never an abort.
    uint8_t* const tx = dma_;
    uint8_t* const rx = dma_ == nullptr ? nullptr : dma_ + radio_hal::kSpiBounceBytes;
    const bool done = radio_hal::spi_bounce_transfer(
        tx, rx, radio_hal::kSpiBounceBytes, out, length, in,
        [this](uint8_t* tx_dma, uint8_t* rx_dma, size_t bytes) {
            if (spi_ == nullptr) return false;
            spi_transaction_t transaction{};
            transaction.length = bytes * 8;
            transaction.tx_buffer = tx_dma;
            transaction.rx_buffer = rx_dma;
            return spi_device_polling_transmit(spi_, &transaction) == ESP_OK;
        });
    if (!done) ++spi_failures_;
}

void HeltecV4RadioHal::spiEndTransaction() {}

void HeltecV4RadioHal::spiEnd() {
    if (spi_ != nullptr) {
        ESP_ERROR_CHECK(spi_bus_remove_device(spi_));
        spi_ = nullptr;
    }
    if (bus_initialized_) {
        ESP_ERROR_CHECK(spi_bus_free(kSpiHost));
        bus_initialized_ = false;
    }
}

}  // namespace opentrail::target::heltec_v4_bench
