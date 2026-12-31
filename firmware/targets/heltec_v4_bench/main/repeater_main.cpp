// MeshTrail Repeater (docs/firmware/REPEATER_BUILD_PROFILE.md): passes relayed
// chat frames on between the devices on its list. It holds public keys only and
// writes nothing to storage. The rules are in delivery/repeater_relay.hpp.

#include <algorithm>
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
#include "heltec_v4_factory_reset_input.hpp"
#include "heltec_v4_battery.hpp"
#include "heltec_v4_lora.hpp"
#include "heltec_v4_oled.hpp"
#include "heltec_v4_secure_random.hpp"
#include "lora_link_test.hpp"
#include "opentrail/repeater_loop.hpp"
#include "opentrail/repeater_self_check.hpp"
#include "repeater_gps.hpp"
#include "repeater_screens.hpp"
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
constexpr std::uint64_t kScreenMs = 500;  // the values on a page, at most this old
constexpr time::TimeZone kZone{OPENTRAIL_REPEATER_ZONE_MINUTES, OPENTRAIL_REPEATER_US_SUMMER_TIME};

constexpr delivery::relay::PublicKey kServed[]{OPENTRAIL_REPEATER_DEVICES};
static_assert(sizeof(kServed) / sizeof(kServed[0]) == OPENTRAIL_REPEATER_DEVICE_COUNT &&
              OPENTRAIL_REPEATER_DEVICE_COUNT <= delivery::relay::kMaximumServed);

HeltecV4SecureRandom g_random;
HeltecV4Lora g_radio{g_random};
HeltecV4Oled g_screen;
StartupDisplayOwner g_display{g_screen};
ui::ScreenPump<HeltecV4Oled> g_pump{g_screen};
const char* g_version = "unknown";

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

[[noreturn]] void stop(const char* why, const char* on_screen) {
    g_radio.stop();
    g_pump.show(repeater_pixels(repeater_alert(on_screen, "THE RADIO IS OFF", g_version)));
    while (g_pump.step()) {}
    for (;;) {
        ESP_LOGE(kTag, "stopped: %s; the radio is off", why);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

void log_counters(const RepeaterRelay& relay) {
    const auto& c = relay.counters();
    const auto by = [&](Result r) { return c.by_result[static_cast<std::size_t>(r)]; };
    // Everything refused: heard less what was passed on and what is not for a repeater at all.
    ESP_LOGI(kTag, "counters heard=%" PRIu32 " passed_on=%" PRIu32 " sent=%" PRIu32 " not_sent=%" PRIu32
             " expired=%" PRIu32 " not_relay=%" PRIu32 " refused=%" PRIu32 " messages=%" PRIu32,
             c.heard, by(Result::passed_on), c.sent, c.not_sent, c.expired, by(Result::not_relay),
             c.heard - by(Result::passed_on) - by(Result::not_relay), c.messages);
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
    if (description != nullptr) g_version = description->version;
    const char* version = g_version;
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

    if (!crypto_ready || !delivery::relay::self_check()) stop("self-check failed", "SELF-CHECK FAILED");
    static RepeaterRelay relay{id, &now_us};
    for (const auto& key : kServed)
        if (!relay.serve(key)) stop("a key on the list can't be used", "A KEY IS NOT USABLE");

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
    if (!check.radio_allowed) stop("this image is for another board", "WRONG BOARD");
    g_radio.set_board_check(check.identity, check.g3_memory);
    g_radio.set_transmit_permission(&transmit_permitted, nullptr);
    bool running = g_radio.start();
    ESP_LOGI(kTag, "radio %s transmit=%s", running ? "started" : "did not start",
             transmit_permitted(nullptr) ? "allowed" : "not allowed");

    // The board's own reading, not corrected (I-268).
    if (!heltec_v4::battery_init()) ESP_LOGW(kTag, "no battery reading; the repeater goes on");
    auto battery = heltec_v4::battery_read();
    std::uint64_t next_battery_ms = now_ms() + kBatterySamplePeriodMs;

    static RepeaterGps gps;
    static time::GpsClock clock;
    static const auto logo = repeater_logo(line.data());
    HeltecV4FactoryResetInput button;
    if (!button.initialize()) ESP_LOGW(kTag, "no button; the screen saver still works");
    ui::ScreenPager pager{kRepeaterPages, now_ms() + kLogoMs};
    auto shown = ui::ScreenView::logo;
    std::uint64_t next_screen_ms = 0;
    std::int64_t pass_most_us = 0, screen_most_us = 0, gps_most_us = 0;

    delivery::RepeaterLoop<HeltecV4Lora> loop{g_radio, relay};
    std::uint64_t next_heartbeat_ms = 0, next_refusal_ms = 0, radio_failed_ms = 0;
    for (;;) {
        const auto now = now_ms();
        const auto pass_us = now_us();
        bool heard = false;
        if (running && g_radio.status().state != radio::RadioState::fault) {
            if (const auto result = loop.pass(now)) {
                heard = true;
                if (*result == Result::passed_on) {
                    ESP_LOGI(kTag, "passed on, signature check %" PRIu32 " us", relay.counters().check_last_us);
                } else if (*result != Result::not_relay && now >= next_refusal_ms) {
                    next_refusal_ms = now + kRefusalLogMs;  // a flood can't flood the log; the counters have it all
                    ESP_LOGI(kTag, "not passed on: %s", RepeaterRelay::name(*result));
                }
            }
        } else if (radio_failed_ms == 0) {
            radio_failed_ms = now;
            pager.alert(true, now);
            ESP_LOGE(kTag, "radio error=%u; restarting in %u s", static_cast<unsigned>(g_radio.status().last_error),
                     static_cast<unsigned>(kRadioRestartMs / 1000));
        } else if (now - radio_failed_ms >= kRadioRestartMs) {
            esp_restart();  // nobody is there to do it
        }
        if (now >= next_battery_ms) {
            next_battery_ms = now + kBatterySamplePeriodMs;
            battery = heltec_v4::battery_read();
        }

        // Clock, button and screen, in steps that never wait: the radio is read
        // again within about 10 ms. A pass that took a frame leaves them out.
        if (!heard) {
            const auto gps_us = now_us();
            gps.service(clock, now);
            gps_most_us = std::max(gps_most_us, now_us() - gps_us);
            const auto screen_us = now_us();
            bool pressed = false;
            const bool turn = button.sample(pressed) && pager.button(pressed, now);
            const auto view = pager.view(now);
            if (turn || view != shown || now >= next_screen_ms) {
                shown = view;
                next_screen_ms = now + kScreenMs;
                if (view == ui::ScreenView::off) {
                    g_pump.off();
                } else if (view == ui::ScreenView::logo) {
                    g_pump.show(logo);
                } else if (view == ui::ScreenView::alert) {
                    const auto left = kRadioRestartMs - std::min(kRadioRestartMs, now - radio_failed_ms);
                    std::array<char, 24> then{};
                    std::snprintf(then.data(), then.size(), "RESTART IN %u S", static_cast<unsigned>((left + 999) / 1000));
                    g_pump.show(repeater_pixels(repeater_alert("RADIO ERROR", then.data(), version)));
                } else {
                    const auto& c = relay.counters();
                    RepeaterFacts facts{};
                    facts.version = version;
                    facts.id = relay.id();
                    facts.devices = static_cast<unsigned>(relay.served());
                    facts.region = OPENTRAIL_REPEATER_REGION_NAME;
                    facts.frequency_hz = bench_profile().first_channel_hz;
                    facts.battery = battery;
                    facts.uptime_s = now / 1000;
                    facts.utc = clock.utc(now);
                    facts.zone = kZone;
                    facts.gps = clock.receiver();
                    facts.messages = c.messages;
                    facts.heard = c.heard;
                    facts.passed_on = c.by_result[static_cast<std::size_t>(Result::passed_on)];
                    facts.other = c.by_result[static_cast<std::size_t>(Result::not_relay)];
                    facts.refused = c.heard - facts.passed_on - facts.other;
                    facts.waits = g_radio.counters().cad_backoffs_scheduled;
                    if (const auto& last = loop.last_heard(); last && last->rssi_valid && last->snr_valid) {
                        facts.signal = true;
                        facts.signal_age_s = (now - last->received_at_ms) / 1000;
                        facts.rssi_dbm = last->rssi_dbm;
                        facts.snr_quarter_db = last->snr_db_quarter;
                    }
                    facts.free_memory = static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
                    g_pump.show(repeater_pixels(repeater_page(pager.page(), facts)));
                }
            }
            (void)g_pump.step();
            screen_most_us = std::max(screen_most_us, now_us() - screen_us);
        }
        pass_most_us = std::max(pass_most_us, now_us() - pass_us);
        if (now >= next_heartbeat_ms) {
            next_heartbeat_ms = now + kHeartbeatMs;
            const auto log_us = now_us();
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
            // Without this block of log lines; the sleep of 10 ms comes on top.
            ESP_LOGI(kTag, "loop most_us=%lld screen_most_us=%lld gps_most_us=%lld log_us=%lld clock=%s", pass_most_us,
                     screen_most_us, gps_most_us, now_us() - log_us, clock.utc(now) ? "set" : "unknown");
            pass_most_us = screen_most_us = gps_most_us = 0;
        }
        vTaskDelay(1);
    }
}
