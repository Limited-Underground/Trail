#include "repeater_gps.hpp"

#include "board_kind.hpp"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "heltec_v4_gnss.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr auto kUart = static_cast<uart_port_t>(kHeltecV4GnssUartNumber);
constexpr auto kEnable = static_cast<gpio_num_t>(kHeltecV4GnssEnableGpio);
constexpr auto kReset = static_cast<gpio_num_t>(kHeltecV4GnssResetGpio);

bool pins(std::uint64_t mask, gpio_mode_t mode) {
    gpio_config_t config{};
    config.pin_bit_mask = mask;
    config.mode = mode;
    return gpio_config(&config) == ESP_OK;
}
}  // namespace

// The same pins and levels as HeltecV4Gnss, which stays on once started.
bool RepeaterGps::power(bool on) {
    if (!on) {
        (void)uart_driver_delete(kUart);
        // An idle serial line is high and would feed the module through its input.
        const bool lines = pins((1ULL << kHeltecV4GnssTxGpio) | (1ULL << kHeltecV4GnssRxGpio), GPIO_MODE_DISABLE);
        const bool reset = gpio_set_level(kReset, kHeltecV4GnssResetAssertedLevel) == ESP_OK;
        return gpio_set_level(kEnable, kHeltecV4GnssInactiveLevel) == ESP_OK && lines && reset;
    }
    uart_config_t config{};
    config.baud_rate = static_cast<int>(kHeltecV4GnssBaud);
    config.data_bits = UART_DATA_8_BITS;
    config.parity = UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_1;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.source_clk = UART_SCLK_DEFAULT;
    return pins((1ULL << kHeltecV4GnssEnableGpio) | (1ULL << kHeltecV4GnssResetGpio), GPIO_MODE_OUTPUT) &&
           gpio_set_level(kReset, kHeltecV4GnssResetAssertedLevel) == ESP_OK &&
           uart_param_config(kUart, &config) == ESP_OK &&
           uart_set_pin(kUart, kHeltecV4GnssTxGpio, kHeltecV4GnssRxGpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) == ESP_OK &&
           uart_driver_install(kUart, 1024, 0, 0, nullptr, 0) == ESP_OK &&
           gpio_set_level(kEnable, kHeltecV4GnssEnableLevel) == ESP_OK &&
           gpio_set_level(kReset, kHeltecV4GnssResetReleasedLevel) == ESP_OK;
}

void RepeaterGps::service(time::GpsClock& clock, std::uint64_t now_ms) {
    const bool wanted = clock.wants_receiver(now_ms);
    if constexpr (!board_has_gnss(kBuiltBoard)) return;  // its pins have other uses there
    if (failed_) return;
    if (wanted != on_) {
        if (!power(wanted)) {
            failed_ = true;
            if (wanted) (void)power(false);
            ESP_LOGW("repeater", "GPS power %s failed; the repeater goes on without it", wanted ? "on" : "off");
            return;
        }
        on_ = wanted;
        ESP_LOGI("repeater", "GPS %s", on_ ? "on" : clock.utc(now_ms) ? "off, time known" : "off, nothing heard from it");
    }
    if (!on_) return;
    std::uint8_t bytes[128];
    const int got = uart_read_bytes(kUart, bytes, sizeof(bytes), 0);
    for (int i = 0; i < got; ++i) clock.byte(static_cast<char>(bytes[i]), now_ms);
}

}  // namespace opentrail::target::heltec_v4_bench
