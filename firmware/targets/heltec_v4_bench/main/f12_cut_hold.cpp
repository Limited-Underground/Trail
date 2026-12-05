#include "f12_cut_hold.hpp"

#if defined(OPENTRAIL_F12_CUT_TEST) && OPENTRAIL_F12_CUT_TEST

#include <cinttypes>
#include <cstdint>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "opentrail/f12_cut_point.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {

using persistence::CutKind;
using persistence::CutPath;
using persistence::CutPoint;
using persistence::CutStep;

constexpr char kTag[] = "f12cut";
std::uint32_t g_sequence = 0;

const char* path_name(CutPath path) {
    switch (path) {
        case CutPath::packet_lane: return "packet_lane";
        case CutPath::direct_chat: return "direct_chat";
        case CutPath::group_qr_pair: return "group_qr_pair";
        case CutPath::group_introduced: return "group_introduced";
    }
    return "unknown";
}

void hold(const CutPoint& point) {
    const auto sequence = ++g_sequence;
    ESP_LOGW(kTag, "F12CUT HOLD n=%" PRIu32 " path=%s owner=%u lane=%u slot=%u kind=%s step=%s value=%" PRIu64
                   " hold_ms=%u",
             sequence, path_name(point.path), point.owner, point.lane, static_cast<unsigned>(point.slot),
             point.kind == CutKind::send_counter ? "send_counter" : "receive_floor",
             point.step == CutStep::body ? "body" : "committed", point.value, kF12CutHoldMs);
    // vTaskDelay lets the idle tasks run, so the task watchdog stays quiet.
    vTaskDelay(pdMS_TO_TICKS(kF12CutHoldMs));
    ESP_LOGW(kTag, "F12CUT GO n=%" PRIu32, sequence);
}

}  // namespace

void install_f12_cut_hold() {
    persistence::set_f12_cut_handler(&hold);
    ESP_LOGW(kTag, "F12CUT image: holds %u ms after each send counter or receive floor write", kF12CutHoldMs);
}

}  // namespace opentrail::target::heltec_v4_bench

#endif
