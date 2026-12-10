// MeshTrail Firmware, Seeed Wio Tracker L1 Pro, radio-off build-only target.
// Build-only: never upload. The LoRa radio is held in reset, Bluetooth is
// never started (the SoftDevice is not enabled), nothing transmits. Storage is
// only probed read-only: this image never formats, writes or erases flash.

#include <Arduino.h>
// The core's USB CDC Serial lives in its bundled TinyUSB library; including
// the header makes the build link it. No other TinyUSB API is used.
#include <Adafruit_TinyUSB.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

#include "nrf_gpio.h"
#include "opentrail/companion_device_name_codec.hpp"
#include "opentrail/persistent_storage_kv.hpp"
#include "wio_l1_board.hpp"
#include "wio_l1_flash_journal.hpp"
#include "wio_l1_journal_kv.hpp"
#include "wio_l1_nvmc_flash.hpp"

namespace {

namespace board = opentrail::wio_l1;
namespace companion = opentrail::companion;
namespace persistence = opentrail::persistence;
namespace storage = opentrail::wio_l1::storage;

constexpr unsigned long kSerialWaitMs = 2000;
constexpr unsigned long kHeartbeatMs = 5000;
unsigned long last_heartbeat_ms = 0;
bool self_check_passed = false;

storage::NvmcFlashPort flash_port;
storage::FlashJournal journal(flash_port);
storage::JournalKvBackend kv_backend(journal);
persistence::PersistentStorageKv kv_storage(kv_backend);
storage::RegionReport storage_report{};
const char* configuration_slot = "closed";

// Read-only storage probe: classify the internal-flash region and, when it
// holds a journal, read one shared configuration slot through the same seam
// the Heltec target serves from NVS. Nothing is formatted, written or erased.
void storage_probe()
{
    storage_report = journal.open_read_only();
    if (storage_report.state != storage::RegionState::journal) {
        return;
    }
    std::array<std::uint8_t, persistence::kPersistentSlotBytes> slot{};
    const auto read = kv_storage.read_slot(persistence::StorageDomain::configuration, 0, {slot.data(), slot.size()});
    if (!read.read()) {
        configuration_slot = "error";
    } else if (std::all_of(slot.begin(), slot.end(), [](std::uint8_t byte) { return byte == 0xFFU; })) {
        configuration_slot = "empty";
    } else {
        configuration_slot = "present";
    }
}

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
    storage_probe();
    Serial.println(board::kBootLine);
    Serial.print("build ");
    Serial.println(board::kBuildIdentity);
    Serial.print("shared code self-check ");
    Serial.println(self_check_passed ? "PASS" : "FAIL");
    Serial.print("storage region=");
    Serial.print(storage::region_state_name(storage_report.state));
    Serial.print(" generation=");
    Serial.print(storage_report.generation);
    Serial.print(" live_keys=");
    Serial.print(storage_report.live_keys);
    Serial.print(" free=");
    Serial.print(storage_report.free_bytes);
    Serial.print(" stale_pages=");
    Serial.print(storage_report.stale_pages);
    Serial.print(" config_slot=");
    Serial.println(configuration_slot);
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
