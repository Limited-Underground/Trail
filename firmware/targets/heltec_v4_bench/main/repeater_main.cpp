// MeshTrail Repeater (docs/firmware/REPEATER_BUILD_PROFILE.md): passes relayed
// chat frames on between the devices on its list. It holds public keys only and
// writes nothing to storage. The rules are in delivery/repeater_relay.hpp.

#include <array>
#include <cinttypes>
#include <cstdint>
#include <cstdio>

#include "bootloader_random.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sodium/core.h"
#include "spi_flash_mmap.h"

#include "heltec_board_check.hpp"
#include "heltec_startup_display.hpp"
#include "heltec_v4_battery.hpp"
#include "heltec_v4_lora.hpp"
#include "heltec_v4_oled.hpp"
#include "heltec_v4_secure_random.hpp"
#include "lora_link_test.hpp"
#include "opentrail/repeater_loop.hpp"
#include "opentrail/repeater_self_check.hpp"
#include "repeater_page.hpp"
#include "repeater_settings.h"

namespace {
using namespace opentrail;
using namespace opentrail::target::heltec_v4_bench;
using delivery::RepeaterRelay;
using Result = RepeaterRelay::Result;

constexpr char kTag[] = "repeater";
constexpr std::uint64_t kHeartbeatMs = 5000;
constexpr std::uint64_t kRefusalLogMs = 1000;
constexpr std::uint64_t kRadioRestartMs = 10000;
constexpr std::uint64_t kLogoMs = 3000;
constexpr std::uint64_t kBatterySamplePeriodMs = 30000;  // as on every board

constexpr delivery::relay::PublicKey kServed[]{OPENTRAIL_REPEATER_DEVICES};
static_assert(sizeof(kServed) / sizeof(kServed[0]) == OPENTRAIL_REPEATER_DEVICE_COUNT &&
              OPENTRAIL_REPEATER_DEVICE_COUNT <= delivery::relay::kMaximumServed);

HeltecV4SecureRandom g_random;
HeltecV4Lora g_radio{g_random};
HeltecV4Oled g_screen;
StartupDisplayOwner g_display{g_screen};

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }
std::int64_t now_us() { return esp_timer_get_time(); }
bool transmit_permitted(void*) { return lora_link_test::transmit_allowed(OPENTRAIL_REPEATER_REGION_ID); }

// The app partition this code runs from; 0 if it can't be told.
unsigned long running_app_offset() {
    const std::size_t here = spi_flash_cache2phys(reinterpret_cast<const void*>(&running_app_offset));
    unsigned long offset = 0;
    auto it = esp_partition_find(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for (; it != nullptr; it = esp_partition_next(it)) {
        const auto* p = esp_partition_get(it);
        if (here != SPI_FLASH_CACHE2PHYS_FAIL && p != nullptr && here >= p->address && here - p->address < p->size)
            offset = p->address;
    }
    return offset;
}

[[noreturn]] void stop(const char* why) {
    g_radio.stop();
    for (;;) {
        ESP_LOGE(kTag, "stopped: %s; the radio is off", why);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void show_page(const char* version, const heltec_v4::BatteryReading& battery, std::uint64_t now) {
    const auto page = repeater_page(version, battery, now / 1000);
    (void)g_screen.show_rows({"MESHTRAIL REPEATER", page.firmware.data(), "", page.battery.data(), "",
                              page.uptime.data(), "", ""});
}

void log_counters(const RepeaterRelay& relay) {
    const auto& c = relay.counters();
    const auto by = [&](Result r) { return c.by_result[static_cast<std::size_t>(r)]; };
    // Everything refused: heard less what was passed on and what is not for a repeater at all.
    ESP_LOGI(kTag, "counters heard=%" PRIu32 " passed_on=%" PRIu32 " sent=%" PRIu32 " not_sent=%" PRIu32
             " expired=%" PRIu32 " not_relay=%" PRIu32 " refused=%" PRIu32,
             c.heard, by(Result::passed_on), c.sent, c.not_sent, c.expired, by(Result::not_relay),
             c.heard - by(Result::passed_on) - by(Result::not_relay));
    for (std::size_t i = 0; i < c.by_result.size(); ++i) {
        const auto r = static_cast<Result>(i);
        if (c.by_result[i] && r != Result::passed_on && r != Result::not_relay)
            ESP_LOGI(kTag, "refused %s=%" PRIu32, RepeaterRelay::name(r), c.by_result[i]);
    }
    ESP_LOGI(kTag, "signature checks=%" PRIu32 " last_ms=%" PRIu32 ".%" PRIu32 " most_ms=%" PRIu32 ".%" PRIu32,
             c.signature_checks, c.check_last_us / 1000, c.check_last_us % 1000 / 100, c.check_most_us / 1000,
             c.check_most_us % 1000 / 100);
}

}  // namespace

extern "C" void app_main() {
    apply_board_radio_hold();
    const auto* description = esp_app_get_description();
    const char* version = description != nullptr ? description->version : "unknown";
    std::array<char, 40> line{};
    std::snprintf(line.data(), line.size(), "REPEATER %.30s", version);
    g_screen.set_firmware_line(line.data());
    if (!g_display.start()) ESP_LOGW(kTag, "no screen; the repeater goes on");

    // Neither Bluetooth nor Wi-Fi runs here, so the chip's random numbers need
    // their other source while the ID is made.
    bootloader_random_enable();
    std::uint32_t id = 0;
    while (id == 0) id = esp_random();
    const bool crypto_ready = sodium_init() >= 0;
    bootloader_random_disable();
    // From here only the random wait before a retry on a busy channel uses it.
    g_random.set_entropy_state(security::EntropyState::ready);

    if (!crypto_ready || !delivery::relay::self_check()) stop("self-check failed");
    static RepeaterRelay relay{id, &now_us};
    for (const auto& key : kServed)
        if (!relay.serve(key)) stop("a key on the list can't be used");

    std::array<char, 144> identity{};
    std::snprintf(identity.data(), identity.size(), "generation=%lu version=%.32s partition=0x%lx board=%s profile=repeater",
                  static_cast<unsigned long>(OPENTRAIL_RELEASE_GENERATION), version, running_app_offset(),
                  board_name(kBuiltBoard));
    ESP_LOGI(kTag, "lu_ident %s self_check=PASS", identity.data());
    ESP_LOGI(kTag, "start id=%08" PRIx32 " devices=%u reset_reason=%u", relay.id(),
             static_cast<unsigned>(relay.served()), static_cast<unsigned>(esp_reset_reason()));

    const auto check = run_board_check();
    ESP_LOGI(kTag, "board_check built=%s probe=%d/%d radio=%s", board_name(kBuiltBoard),
             check.probe.csd_with_vfem_off_pull_up, check.probe.csd_with_vfem_on_pull_down,
             check.radio_allowed ? "allowed" : "refused");
    if (!check.radio_allowed) stop("this image is for another board");
    g_radio.set_board_check(check.identity, check.g3_memory);
    g_radio.set_transmit_permission(&transmit_permitted, nullptr);
    bool running = g_radio.start();
    ESP_LOGI(kTag, "radio %s transmit=%s", running ? "started" : "did not start",
             transmit_permitted(nullptr) ? "allowed" : "not allowed");

    // The board's own reading, not corrected (I-268).
    if (!heltec_v4::battery_init()) ESP_LOGW(kTag, "no battery reading; the repeater goes on");
    auto battery = heltec_v4::battery_read();
    std::uint64_t next_battery_ms = now_ms() + kLogoMs;

    delivery::RepeaterLoop<HeltecV4Lora> loop{g_radio, relay};
    std::uint64_t next_heartbeat_ms = 0, next_refusal_ms = 0, radio_failed_ms = 0;
    for (;;) {
        const auto now = now_ms();
        if (running && g_radio.status().state != radio::RadioState::fault) {
            if (const auto result = loop.pass(now)) {
                if (*result == Result::passed_on) {
                    ESP_LOGI(kTag, "passed on, signature check %" PRIu32 " us", relay.counters().check_last_us);
                } else if (*result != Result::not_relay && now >= next_refusal_ms) {
                    next_refusal_ms = now + kRefusalLogMs;  // a flood can't flood the log; the counters have it all
                    ESP_LOGI(kTag, "not passed on: %s", RepeaterRelay::name(*result));
                }
            }
        } else if (radio_failed_ms == 0) {
            radio_failed_ms = now;
            ESP_LOGE(kTag, "radio error=%u; restarting in %u s", static_cast<unsigned>(g_radio.status().last_error),
                     static_cast<unsigned>(kRadioRestartMs / 1000));
        } else if (now - radio_failed_ms >= kRadioRestartMs) {
            esp_restart();  // nobody is there to do it
        }
        if (now >= next_battery_ms) {
            next_battery_ms = now + kBatterySamplePeriodMs;
            battery = heltec_v4::battery_read();
            show_page(version, battery, now);
        }
        if (now >= next_heartbeat_ms) {
            next_heartbeat_ms = now + kHeartbeatMs;
            ESP_LOGI(kTag, "lu_ident %s self_check=PASS", identity.data());
            log_counters(relay);
            if (battery.valid) {
                ESP_LOGI(kTag, "battery mv=%u percent=%u uptime_s=%" PRIu64, static_cast<unsigned>(battery.millivolts),
                         static_cast<unsigned>(battery.percent), now / 1000);
            } else {
                ESP_LOGI(kTag, "battery mv=? percent=? uptime_s=%" PRIu64, now / 1000);
            }
            const auto r = g_radio.counters();
            ESP_LOGI(kTag, "radio tx=%" PRIu32 "/%" PRIu32 " refused=%" PRIu32 " busy_dropped=%" PRIu32 " rx=%" PRIu32
                     " rx_err=%" PRIu32 " uptime_s=%" PRIu64 " heap_low=%u stack_low=%u",
                     r.tx_completed, r.tx_attempts, r.tx_refused, r.tx_busy_dropped, r.rx_frames, r.rx_errors,
                     now / 1000, static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
                     static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        }
        vTaskDelay(1);
    }
}
