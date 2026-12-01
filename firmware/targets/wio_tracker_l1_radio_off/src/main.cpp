// MeshTrail Firmware, Seeed Wio Tracker L1 Pro, radio-off build-only target.
// Build-only: never upload. The LoRa radio is held in reset, Bluetooth is
// never started (the SoftDevice is not enabled), nothing transmits.

#include <Arduino.h>
// The core's USB CDC Serial lives in its bundled TinyUSB library; including
// the header makes the build link it. No other TinyUSB API is used.
#include <Adafruit_TinyUSB.h>

#include <cstdint>
#include <cstring>

#include "nrf_gpio.h"
#include "opentrail/companion_device_name_codec.hpp"
#include "wio_l1_board.hpp"

namespace {

namespace board = opentrail::wio_l1;
namespace companion = opentrail::companion;

constexpr unsigned long kSerialWaitMs = 2000;
constexpr unsigned long kHeartbeatMs = 5000;
unsigned long last_heartbeat_ms = 0;
bool self_check_passed = false;

// Runs shared MeshTrail code (the companion device-name codec, unchanged)
// once on the target: encode a snapshot, decode it, compare.
bool shared_code_self_check()
{
    companion::DeviceNamePayload original{};
    original.kind = companion::DeviceNameKind::snapshot;
    original.revision = 1;
    constexpr char kName[] = "Wio L1";
    original.name_bytes = static_cast<std::uint8_t>(sizeof(kName) - 1);
    std::memcpy(original.name.data(), kName, sizeof(kName) - 1);

    std::uint8_t wire[companion::kDeviceNameMaxPayloadBytes]{};
    const auto encoded = companion::encode_device_name_payload(original, wire, sizeof(wire));
    if (!encoded.encoded()) {
        return false;
    }
    const auto decoded = companion::decode_device_name_payload(wire, encoded.encoded_bytes);
    return decoded.decoded() && decoded.value.kind == original.kind &&
           decoded.value.revision == original.revision &&
           decoded.value.name_bytes == original.name_bytes &&
           std::memcmp(decoded.value.name.data(), original.name.data(), original.name_bytes) == 0;
}

bool radio_reset_held()
{
    for (const auto& action : board::kRadioOffHold) {
        // Both the latch level and the output direction must still hold:
        // a pin switched back to input would let the SX1262 pull-up release reset.
        if (nrf_gpio_pin_dir_get(action.gpio) != NRF_GPIO_PIN_DIR_OUTPUT) {
            return false;
        }
        const bool high = nrf_gpio_pin_out_read(action.gpio) != 0;
        if (high != (action.level == board::PinLevel::high)) {
            return false;
        }
    }
    return true;
}

} // namespace

// Called from initVariant(), before setup(): preset each latch, then make the
// pin an output, so the line is driven low without a high glitch. Before this
// (power-on, bootloader) the line floats high on the SX1262 pull-up and the
// radio sits in standby; nothing commands it, so it cannot transmit.
extern "C" void wio_l1_hold_radio_off(void)
{
    for (const auto& action : board::kRadioOffHold) {
        if (action.level == board::PinLevel::low) {
            nrf_gpio_pin_clear(action.gpio);
        } else {
            nrf_gpio_pin_set(action.gpio);
        }
        nrf_gpio_cfg_output(action.gpio);
    }
}

void setup()
{
    Serial.begin(115200);
    const unsigned long start = millis();
    while (!Serial && (millis() - start) < kSerialWaitMs) {
        delay(10);
    }
    self_check_passed = shared_code_self_check();
    Serial.println(board::kBootLine);
    Serial.print("build ");
    Serial.println(board::kBuildIdentity);
    Serial.print("shared code self-check ");
    Serial.println(self_check_passed ? "PASS" : "FAIL");
}

void loop()
{
    const unsigned long now = millis();
    if (now - last_heartbeat_ms >= kHeartbeatMs) {
        last_heartbeat_ms = now;
        Serial.print("heartbeat ms=");
        Serial.print(now);
        Serial.print(" radio_reset_held=");
        Serial.print(radio_reset_held() ? "yes" : "NO");
        Serial.print(" self_check=");
        Serial.println(self_check_passed ? "PASS" : "FAIL");
    }
    delay(50);
}
