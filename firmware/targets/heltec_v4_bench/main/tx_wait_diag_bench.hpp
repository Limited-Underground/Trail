#pragma once

// The board side of the I-554 diagnostic (tx_wait_diag.hpp): picks each
// beacon's case, keeps every sent and heard frame in memory, and logs them.
// The board may run from its battery: records are also logged again after a
// USB host connects, twice (10 s and 60 s later). Included only with
// OPENTRAIL_TX_WAIT_DIAG.

#include <array>
#include <cstddef>
#include <cstdint>

#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"

#include "heltec_v4_lora.hpp"
#include "tx_wait_diag.hpp"

namespace opentrail::target::heltec_v4_bench::tx_wait_diag {

class Bench {
public:
    void start() {
        ring_.attach(static_cast<Record*>(heap_caps_malloc(kRecords * sizeof(Record), MALLOC_CAP_SPIRAM)), kRecords);
        ESP_LOGW(kTag_, "I-554 test build: varied transmit waits; not for normal use");
    }

    // Before a beacon is sent: its case, given to the driver and to the beacon.
    std::uint8_t next(HeltecV4Lora& radio, std::uint32_t sequence) {
        const auto which = order_.next([] { return esp_random(); });
        radio.set_tx_case(which);
        sequence_ = sequence;
        checked_ = false;
        return which;
    }
    // In the transmit permission: the chat case reads a live chat's keys here,
    // exactly where a direct text's own check runs.
    [[nodiscard]] static bool wants_key_check(const HeltecV4Lora& radio) {
        return radio.tx_case() == static_cast<std::uint8_t>(Case::chat_check);
    }
    void key_check(bool live) { checked_ = live; }

    void heard(const std::uint8_t* frame, std::size_t size, std::uint32_t sequence, std::uint8_t which,
               std::int16_t rssi, std::int16_t snr_q, std::uint64_t now_ms) {
        Record record{};
        record.at_ms = static_cast<std::uint32_t>(now_ms);
        record.sequence = sequence;
        record.rssi = rssi;
        record.snr_q = snr_q;
        record.bytes = static_cast<std::uint8_t>(size);
        record.which = which;
        if (size >= 2) record.head = {frame[0], frame[1]};
        keep(record);
        if (which >= kCases) return;
        auto& level = levels_[which];
        if (level.count == 0 || rssi < level.low) level.low = rssi;
        if (level.count == 0 || rssi > level.high) level.high = rssi;
        level.sum += rssi;
        ++level.count;
    }

    void service(HeltecV4Lora& radio, std::uint64_t now_ms) {
        Record record{};
        if (radio.take_tx_record(record)) {
            if (record.which < kCases) {
                record.sequence = sequence_;
                record.checked = checked_;
            }
            keep(record);
        }
        const bool connected = usb_serial_jtag_is_connected();
        if (connected && !connected_) {
            dump_at_ms_ = now_ms + 10'000;
            dumps_ = 2;
        }
        connected_ = connected;
        if (!connected) dumps_ = 0;
        if (dumps_ != 0 && now_ms >= dump_at_ms_) {
            if (at_ == 0) ESP_LOGI(kTag_, "kept begin total=%lu kept=%u",
                                   static_cast<unsigned long>(ring_.total()), static_cast<unsigned>(ring_.kept()));
            for (unsigned i = 0; i < 4 && ring_.read(at_, record); ++i, ++at_) log("kept", record);
            if (at_ >= ring_.kept()) {
                ESP_LOGI(kTag_, "kept end");
                at_ = 0;
                --dumps_;
                dump_at_ms_ = now_ms + 50'000;
            }
        }
        if (now_ms >= summary_ms_) {
            summary_ms_ = now_ms + 60'000;
            for (std::uint8_t i = 0; i < kCases; ++i) {
                const auto& level = levels_[i];
                if (level.count == 0) continue;
                ESP_LOGI(kTag_, "heard case=%s n=%lu rssi low=%d mean=%ld high=%d", name(i),
                         static_cast<unsigned long>(level.count), level.low,
                         static_cast<long>(level.sum / static_cast<std::int32_t>(level.count)), level.high);
            }
        }
    }

private:
    static constexpr const char* kTag_ = "tx_wait";
    static constexpr std::size_t kRecords = 2048;  // about 80 KB of PSRAM
    struct Level { std::uint32_t count{0}; std::int32_t sum{0}; int low{0}; int high{0}; };

    void keep(const Record& record) {
        ring_.add(record);
        log("now", record);
    }
    static void log(const char* what, const Record& r) {
        if (r.sent) {
            ESP_LOGI(kTag_, "%s tx t=%lu seq=%lu case=%s bytes=%u head=%02x%02x off_us=%lu on_us=%lu wait_us=%lu "
                     "launch_us=%lu dbm=%d supply=%u csd=%u cps=%u keys=%u",
                     what, static_cast<unsigned long>(r.at_ms), static_cast<unsigned long>(r.sequence), name(r.which),
                     r.bytes, r.head[0], r.head[1], static_cast<unsigned long>(r.off_us),
                     static_cast<unsigned long>(r.on_us), static_cast<unsigned long>(r.wait_us),
                     static_cast<unsigned long>(r.launch_us), r.setpoint_dbm, r.pins & 1U, (r.pins >> 1U) & 1U,
                     (r.pins >> 2U) & 1U, static_cast<unsigned>(r.checked));
        } else {
            ESP_LOGI(kTag_, "%s rx t=%lu seq=%lu case=%s bytes=%u head=%02x%02x rssi=%d snr_q=%d", what,
                     static_cast<unsigned long>(r.at_ms), static_cast<unsigned long>(r.sequence), name(r.which),
                     r.bytes, r.head[0], r.head[1], r.rssi, r.snr_q);
        }
    }

    Ring ring_{};
    Order order_{};
    std::array<Level, kCases> levels_{};
    std::uint32_t sequence_{0};
    bool checked_{false};
    bool connected_{false};
    unsigned dumps_{0};
    std::size_t at_{0};
    std::uint64_t dump_at_ms_{0};
    std::uint64_t summary_ms_{60'000};
};

}  // namespace opentrail::target::heltec_v4_bench::tx_wait_diag
