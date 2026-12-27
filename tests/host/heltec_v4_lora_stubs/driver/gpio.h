#pragma once
#include <string>
#include "RadioLib.h"
using gpio_num_t = int;
constexpr int ESP_OK = 0;
constexpr int GPIO_MODE_OUTPUT = 1, GPIO_PULLUP_DISABLE = 0, GPIO_PULLDOWN_DISABLE = 0, GPIO_INTR_DISABLE = 0;
struct gpio_config_t { std::uint64_t pin_bit_mask; int mode, pull_up_en, pull_down_en, intr_type; };
inline int gpio_config(const gpio_config_t*) { return radio_mock::op("gpio_config"); }
inline int gpio_set_level(gpio_num_t pin, int level) {
    radio_mock::gpio[static_cast<std::size_t>(pin)] = level;
    // SX1262 reset (GPIO12; GPIO21 on the G3) low: the chip leaves any mode and DIO2 drops.
    if ((pin == 12 || pin == 21) && level == 0) radio_mock::chip_mode = radio_mock::Mode::standby;
    radio_mock::gpio_writes.push_back({pin, level, radio_mock::chip_mode});
    return radio_mock::op("gpio_" + std::to_string(pin));
}
inline int gpio_input_enable(gpio_num_t) { return ESP_OK; }
// DIO1: GPIO14 on the Heltec boards, GPIO15 on the ThinkNode G3.
inline int gpio_get_level(gpio_num_t pin) { return pin == 14 || pin == 15 ? radio_mock::dio1() : 0; }
