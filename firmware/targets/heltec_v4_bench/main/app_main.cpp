#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "spi_flash_mmap.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "companion_boot_self_check.hpp"
#include "companion_group_runtime.hpp"
#include "companion_authorization_storage.hpp"
#include "companion_nimble_gatt.hpp"
#include "companion_nimble_runtime.hpp"
#include "diagnostic_sensor_display.hpp"
#include "confirmation_evaluation_config.hpp"
#include "heltec_startup_display.hpp"
#include "board_pair_policy.hpp"
#include "heltec_board_check.hpp"
#if OPENTRAIL_USB_UPDATE
#include "usb_update_runtime.hpp"
#endif
#if OPENTRAIL_BOARD_THINKNODE_G3
#include "serial_download_mode.hpp"
#endif
#include "heltec_v4_battery.hpp"
#include "heltec_v4_gnss.hpp"
#include "heltec_v4_oled.hpp"
#include "heltec_enrollment_input_arbiter.hpp"
#include "heltec_v4_secure_random.hpp"
#include "opentrail/air_frame_version.hpp"
#include "opentrail/companion_protocol.hpp"
#include "opentrail/companion_pairing_window.hpp"
#include "opentrail/companion_semantics.hpp"
#include "opentrail/device_parameters.hpp"
#if OPENTRAIL_RADIO_RUNTIME
#include "esp_mac.h"
#include "heltec_v4_lora.hpp"
#include "radio_pause.hpp"
#include "f12_cut_hold.hpp"
#include "lora_link_test.hpp"
#include "board_pairing_runtime.hpp"
#include "board_messaging_runtime.hpp"
#include "board_group_join_runtime.hpp"
#if OPENTRAIL_GROUPS_NEARBY
#include "board_group_nearby_runtime.hpp"
#endif
#include "board_direct_runtime.hpp"
#include "opentrail/discovery_frame.hpp"
#include "board_group_messages_runtime.hpp"
#include "companion_group_runtime.hpp"
#include "companion_location_sharing_storage.hpp"
#include "opentrail/companion_location_owner.hpp"
#include "pairing_nvs_storage.hpp"
#endif
#if OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST
#include "board_phone_text_backend.hpp"
#endif
#if OPENTRAIL_GATEWAY
#include "gateway_link_runtime.hpp"
#endif

namespace {
using opentrail::target::heltec_v4_bench::HeltecV4Oled;
using opentrail::target::heltec_v4_bench::CompactStatusSnapshot;
using opentrail::target::heltec_v4_bench::HeltecV4Gnss;
using opentrail::target::heltec_v4_bench::StartupDisplayFrame;
using opentrail::target::heltec_v4_bench::StartupDisplayOwner;
using opentrail::target::heltec_v4_bench::startup_display_frame_for_ble_phase;
using opentrail::target::heltec_v4_bench::companion_nimble_runtime_status;
using opentrail::companion::CompanionFactoryResetGestureEvent;
using opentrail::target::heltec_v4_bench::PairingPinDisplayPortAdapter;
using opentrail::target::heltec_v4_bench::HeltecEnrollmentInputArbiter;
using opentrail::target::heltec_v4_bench::HeltecV4SecureRandom;

namespace parameters = opentrail::device_parameters;

constexpr char kLogTag[] = "ot_bench";

#ifndef OPENTRAIL_RELEASE_GENERATION
#error "OPENTRAIL_RELEASE_GENERATION must be set by the build"
#endif
// L7 step 4: one release and health line for the Firmware Loader's boot check. It is printed
// only after the boot self-check passed, then again with every heartbeat, so a host that
// reopens the USB port after a reset still sees it. Built once; logging it formats one string.
char g_release_line[112] = "generation=unknown";

// Offset of the app partition this code executes from: the physical flash address of this
// function, matched against the app partitions. 0 if it cannot be determined.
unsigned long running_app_offset() {
    const std::size_t here = spi_flash_cache2phys(reinterpret_cast<const void*>(&running_app_offset));
    unsigned long offset = 0;
    esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    while (it != nullptr) {
        const esp_partition_t* partition = esp_partition_get(it);
        if (here != SPI_FLASH_CACHE2PHYS_FAIL && partition != nullptr && here >= partition->address &&
            here - partition->address < partition->size) {
            offset = partition->address;
        }
        it = esp_partition_next(it);
    }
    return offset;
}

parameters::Firmware prepare_release_line() {
    const auto* description = esp_app_get_description();
    const auto partition = running_app_offset();
    std::snprintf(g_release_line, sizeof(g_release_line),
                  "generation=%lu version=%.32s partition=0x%lx board=%s",
                  static_cast<unsigned long>(OPENTRAIL_RELEASE_GENERATION),
                  description != nullptr ? description->version : "unknown",
                  partition,
                  // D-371: the board this image is built for, so a wrong-board flash shows at once.
                  opentrail::target::heltec_v4_bench::board_name(
                      opentrail::target::heltec_v4_bench::kBuiltBoard));
#if OPENTRAIL_GATEWAY
    // D-374: the gateway build names itself in the boot log too.
    std::strncat(g_release_line, " profile=gateway", sizeof(g_release_line) - std::strlen(g_release_line) - 1);
#endif

    parameters::Firmware firmware{};
    if (description == nullptr) return firmware;
    firmware.release_generation = OPENTRAIL_RELEASE_GENERATION;
    firmware.application_partition_offset = static_cast<std::uint32_t>(partition);
    while (firmware.version_length < firmware.version.size() &&
           description->version[firmware.version_length] != '\0') {
        firmware.version[firmware.version_length] = description->version[firmware.version_length];
        ++firmware.version_length;
    }
    return firmware;
}

parameters::ResetReason map_reset_reason(esp_reset_reason_t reason) {
    using Reason = parameters::ResetReason;
    switch (reason) {
        case ESP_RST_UNKNOWN: return Reason::unknown;
        case ESP_RST_POWERON: return Reason::power_on;
        case ESP_RST_EXT: return Reason::external;
        case ESP_RST_SW: return Reason::software;
        case ESP_RST_PANIC: return Reason::panic;
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return Reason::watchdog;
        case ESP_RST_DEEPSLEEP: return Reason::deep_sleep;
        case ESP_RST_BROWNOUT: return Reason::brownout;
        default: return Reason::other;
    }
}
constexpr std::uint32_t kHeartbeatPeriodMs = 5000;
// D-088: long enough to read the firmware version on the logo (D-081).
constexpr std::uint32_t kMinimumLogoPeriodMs = 5000;
constexpr std::uint64_t kBatterySamplePeriodMs = 30'000;
constexpr std::uint64_t kBatteryFreshForMs = 60'000;
constexpr std::uint64_t kGnssFreshForMs = 5'000;
constexpr std::uint64_t kParameterCollectionPeriodMs = 1'000;
HeltecV4Oled g_oled_port;
StartupDisplayOwner g_startup_display{g_oled_port};
PairingPinDisplayPortAdapter g_pairing_display{g_startup_display};
HeltecV4SecureRandom g_pairing_random;
opentrail::companion::CompanionPairingWindow g_pairing_window{
    g_pairing_random, g_pairing_display};
#if !OPENTRAIL_CONFIRMATION_EVALUATION
HeltecEnrollmentInputArbiter g_factory_reset_input{g_startup_display};
#endif
HeltecV4Gnss g_gnss;
opentrail::ui::compact_status_footer::Metric g_battery_percent{};
bool g_display_failure_logged{false};
#if OPENTRAIL_RADIO_RUNTIME
namespace link_test = opentrail::target::heltec_v4_bench::lora_link_test;
// A11 step 1: the radio runtime runs in Link Test and V1 production builds.
// The unauthenticated bench beacons (lora_link_test.hpp) are Link Test only:
// a production build never sends one and ignores any it hears.
// OPENTRAIL_LINK_TEST_QUIET builds a Link Test image without them (battery test).
constexpr bool kLinkTestBeacons = OPENTRAIL_LORA_LINK_TEST && !OPENTRAIL_LINK_TEST_QUIET;
// Bench builds: channel power and frames lost inside the radio.
constexpr bool kMeasureRadio = kLinkTestBeacons || OPENTRAIL_BENCH_RELAY_ONLY;
HeltecV4SecureRandom g_board_pairing_random;
opentrail::target::heltec_v4_bench::HeltecV4Lora g_lora{g_board_pairing_random};
opentrail::ui::compact_status_footer::Direction g_lora_activity{
    opentrail::ui::compact_status_footer::Direction::none};
std::uint64_t g_lora_activity_at_ms{0};
constexpr std::uint64_t kLoraActivityVisibleMs = 1500;
// D-353 (COMPATIBILITY.md): frames of a known family with a version above the
// one this firmware speaks come from a newer partner: ignored and counted,
// never parsed further and never answered.
opentrail::protocol::air::NewerFrameCounter g_air_newer{};
std::uint64_t g_air_newer_logged_ms{0};
// V1 F5 R2a: first board pairing over LoRa (D-085, D-086).
// The two largest state objects (about 83 KB). EXT_RAM_BSS_ATTR places them in
// PSRAM only where CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY is on (the
// gateway build, whose Wi-Fi needs the internal RAM); elsewhere it is empty.
EXT_RAM_BSS_ATTR opentrail::target::heltec_v4_bench::BoardPairingRuntime g_board_pairing{
    g_factory_reset_input, g_board_pairing_random, opentrail::target::heltec_v4_bench::phone_approvals()};
EXT_RAM_BSS_ATTR opentrail::target::heltec_v4_bench::BoardMessagingRuntime g_board_messaging{
    g_lora, g_board_pairing_random};
// Same app task owns the one-entry queue and this exact pairing-copy tag.
bool g_pairing_frame_queued = false;
// F8 QR group join over LoRa (D-170 b: Link Test only), and its queued-copy tag.
opentrail::target::heltec_v4_bench::BoardGroupJoinRuntime g_group_join{
    g_factory_reset_input, g_board_pairing_random};
bool g_join_frame_queued = false;
// D-271 checkpoint 2 people-nearby frame in the radio's queue (I-287).
bool g_discovery_frame_queued = false;
#if OPENTRAIL_GROUPS_NEARBY
bool g_group_nearby_frame_queued = false;
#endif
// F8 member messages over the QR-joined pairs (Link Test only, like the join).
opentrail::target::heltec_v4_bench::BoardGroupMessagesRuntime g_group_messages{
    g_lora, g_board_pairing_random};
opentrail::companion::GroupConfigurationResult group_message_command(
    void*, const opentrail::companion::GroupConfigurationCommand& command) {
    return g_group_messages.command(command);
}
// D-287: the board's own GNSS fix for location sharing (RAM only, never logged).
class GnssBoardFix final : public opentrail::location::v1::BoardFixSource {
public:
    std::optional<opentrail::location::v1::TimedFix> board_fix(std::uint64_t now_ms) override {
        const auto position = g_gnss.position(now_ms, opentrail::location::v1::kBoardFixFreshMs);
        if (!position) return std::nullopt;
        return opentrail::location::v1::TimedFix{{position->latitude_e4, position->longitude_e4},
                                                 position->sampled_at_ms};
    }
};
GnssBoardFix g_board_fix;
// D-286 to D-288: the kept sharing choices' upkeep, counts only in the log.
void service_location_sharing(std::uint64_t now_ms) {
    auto* location = opentrail::target::heltec_v4_bench::companion_location_owner_started();
    if (location == nullptr) return;
    location->maintain(now_ms);
    static opentrail::companion::ConfigurationLocationOwner::Diagnostics last{};
    const auto& now = location->diagnostics();
    if (now.loads != last.loads || now.load_failures != last.load_failures || now.writes != last.writes ||
        now.write_failures != last.write_failures || now.pruned != last.pruned || now.carried != last.carried) {
        ESP_LOGI(kLogTag,
                 "location_sharing loads=%lu load_failures=%lu writes=%lu write_failures=%lu ended=%lu carried=%lu",
                 static_cast<unsigned long>(now.loads), static_cast<unsigned long>(now.load_failures),
                 static_cast<unsigned long>(now.writes), static_cast<unsigned long>(now.write_failures),
                 static_cast<unsigned long>(now.pruned), static_cast<unsigned long>(now.carried));
        last = now;
    }
}

// Board tag for the link test: the low four bytes of the factory MAC.
std::uint32_t lora_link_test_tag() {
    std::array<std::uint8_t, 6> mac{};
    if (esp_efuse_mac_get_default(mac.data()) != ESP_OK) return 1;
    const std::uint32_t tag = (static_cast<std::uint32_t>(mac[2]) << 24) |
        (static_cast<std::uint32_t>(mac[3]) << 16) |
        (static_cast<std::uint32_t>(mac[4]) << 8) | mac[5];
    return tag == 0 ? 1 : tag;
}

// Transmit grant asked by the driver at every launch (D-079, review F4).
bool lora_transmit_permitted(void*) {
    if (!link_test::transmit_allowed(
            opentrail::target::heltec_v4_bench::companion_configuration_region().selection_id)) return false;
    // The queued frame is the join's own copy, or a group message frame: the
    // same region grant covers it. A group position goes only while this board
    // still shares with that group (D-286: stop wins at launch).
    if (g_join_frame_queued) return true;
    if (g_group_messages.frame_queued()) return g_group_messages.launch_allowed();
#if OPENTRAIL_GROUPS_NEARBY
    if (g_group_nearby_frame_queued) return opentrail::target::heltec_v4_bench::group_nearby_launch_allowed();
#endif
    // A people-nearby frame: only while its owner still wants it. A reply that
    // waited out a CAD back-off must not go after Discoverable off (I-287).
    if (g_discovery_frame_queued) return opentrail::target::heltec_v4_bench::direct_discovery_launch_allowed(
        static_cast<std::uint64_t>(esp_timer_get_time() / 1000));
    // A direct chat's frame: only while its exact copy is still current.
    auto& direct = opentrail::target::heltec_v4_bench::direct_radio();
    if (direct.frame_queued()) return direct.launch_allowed();
    if (g_board_messaging.owns_radio()) return g_board_messaging.queued_launch_allowed(
        static_cast<std::uint64_t>(esp_timer_get_time() / 1000));
    if (!g_pairing_frame_queued) return true;
    // The driver calls again after CAD. Never reuse the app poll's timestamp.
    return g_board_pairing.queued_launch_allowed(
        static_cast<std::uint64_t>(esp_timer_get_time() / 1000));
}
#endif
#if OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST
opentrail::target::heltec_v4_bench::BoardPhoneTextBackend g_phone_text{g_board_messaging};
#endif

parameters::Observation<parameters::Gnss> read_gnss_parameters(
    std::uint64_t now_ms, std::uint64_t initialized_at_ms) {
    using Fix = opentrail::target::heltec_v4_bench::GnssFixState;
    using Satellites = opentrail::target::heltec_v4_bench::GnssSatelliteState;
    using State = parameters::GnssState;

    if (!g_gnss.initialized()) return {true, initialized_at_ms, {State::unavailable}};
    const auto fix = g_gnss.fix(now_ms, kGnssFreshForMs);
    State state{};
    switch (fix.state) {
        case Fix::valid: state = State::fix; break;
        case Fix::no_fix: state = State::searching; break;
        case Fix::stale: state = State::stale; break;
        case Fix::unavailable: return {true, initialized_at_ms, {State::unknown}};
        case Fix::invalid: return {};
    }
    // Preserve the measured count of an old sample. Its timestamp carries
    // staleness and is shared with the fix parsed from the same sentence.
    const auto satellites = g_gnss.satellites(now_ms, UINT64_MAX);
    const bool known = satellites.state == Satellites::valid &&
                       satellites.sampled_at_ms == fix.sampled_at_ms;
    return {true, fix.sampled_at_ms,
            {state, known, known ? satellites.satellites : std::uint8_t{0}}};
}

// D-081: the firmware version on the startup screen, the same version the boot
// log reports; a Firmware Loader release adds its generation.
void prepare_firmware_line() {
    const esp_app_desc_t* description = esp_app_get_description();
    const char* version = description != nullptr ? description->version : "UNKNOWN";
    std::array<char, 40> line{};
#if OPENTRAIL_GATEWAY
    // D-374: a gateway image says so on the board screen, so it is never taken
    // for a phone build at the bench.
    std::snprintf(line.data(), line.size(), "GATEWAY %.30s", version);
    g_oled_port.set_firmware_line(line.data());
    return;
#endif
    if (OPENTRAIL_RELEASE_GENERATION != 0) {
        std::snprintf(line.data(), line.size(), "FW R%lu %.32s",
                      static_cast<unsigned long>(OPENTRAIL_RELEASE_GENERATION), version);
    } else {
        std::snprintf(line.data(), line.size(), "FW %.32s", version);
    }
    g_oled_port.set_firmware_line(line.data());
}

void observe_display_result(bool succeeded) {
    if (!succeeded && !g_display_failure_logged) {
        ESP_LOGW(kLogTag, "startup display unavailable; runtime continues");
        g_display_failure_logged = true;
    }
}

CompactStatusSnapshot compact_status_snapshot(std::uint64_t now_ms) {
    using opentrail::target::heltec_v4_bench::GnssSatelliteState;
    using opentrail::target::heltec_v4_bench::GnssFixState;
    using opentrail::ui::compact_status_footer::ObservationState;
    using opentrail::ui::compact_status_footer::GpsFixCode;

    CompactStatusSnapshot snapshot{};
    snapshot.phone_ready = opentrail::target::heltec_v4_bench::companion_nimble_phone_ready();
    snapshot.battery_percent = g_battery_percent;
    snapshot.freshness = {kBatteryFreshForMs, kGnssFreshForMs};
    snapshot.render_now_ms = now_ms;
#if OPENTRAIL_RADIO_RUNTIME
    snapshot.activity_supported = g_lora.running();
    snapshot.activity = g_lora_activity;
    snapshot.activity_at_ms = g_lora_activity_at_ms;
    snapshot.activity_visible_for_ms = kLoraActivityVisibleMs;
#endif

    const auto gnss = g_gnss.satellites(now_ms, kGnssFreshForMs);
    const auto fix = g_gnss.fix(now_ms, kGnssFreshForMs);
    switch (fix.state) {
        case GnssFixState::valid: snapshot.gps_fix = GpsFixCode::valid; break;
        case GnssFixState::no_fix: snapshot.gps_fix = GpsFixCode::no_fix; break;
        case GnssFixState::stale: snapshot.gps_fix = GpsFixCode::stale; break;
        case GnssFixState::unavailable:
        case GnssFixState::invalid:
        default: snapshot.gps_fix = GpsFixCode::unavailable; break;
    }
    if (gnss.state == GnssSatelliteState::valid) {
        snapshot.gps_satellites = {
            ObservationState::valid, gnss.satellites, gnss.sampled_at_ms};
    } else if (gnss.state == GnssSatelliteState::stale) {
        snapshot.gps_satellites = {
            ObservationState::stale, 0, gnss.sampled_at_ms};
    } else if (gnss.state == GnssSatelliteState::invalid) {
        snapshot.gps_satellites.state = ObservationState::invalid;
    }
    return opentrail::target::heltec_v4_bench::diagnostic_sensor_display(snapshot);
}

bool run_companion_codec_self_check() {
    using namespace opentrail::companion;

    const CompanionProtocolInfo info{
        CompanionDeviceRole::screenless_client,
        kCompanionKnownCapabilityMask,
        static_cast<std::uint16_t>(kCompanionMaxFragmentPayloadBytes),
        kCompanionMinimumAttMtu,
        static_cast<std::uint8_t>(kCompanionMaxFragmentCount),
        1,
    };
    constexpr std::array<std::uint8_t, kCompanionProtocolInfoBytes>
        kExpectedInfo{
            0x4F, 0x54, 0x42, 0x30, 0x00, 0x00, 0x01, 0x2F,
            0x80, 0x00, 0x97, 0x00, 0x10, 0x01, 0x00, 0x00,
        };
    std::array<std::uint8_t, kCompanionProtocolInfoBytes> encoded_info{};
    const auto info_result = encode_companion_protocol_info(
        info, {encoded_info.data(), encoded_info.size()});
    if (!info_result.encoded() || encoded_info != kExpectedInfo ||
        !decode_companion_protocol_info(
             {encoded_info.data(), encoded_info.size()}).decoded()) {
        return false;
    }

    const CompanionActionRequest action{
        CompanionActionKind::quick_status,
        opentrail::protocol::QuickStatusKind::available_to_help,
        0,
    };
    constexpr std::array<std::uint8_t, kCompanionActionRequestBytes>
        kExpectedAction{
            0x4F, 0x54, 0x41, 0x30, 0x00, 0x00, 0x01, 0x04,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00,
        };
    CompanionFragment fragment{};
    fragment.kind = CompanionFrameKind::action_request;
    fragment.session_nonce = 1;
    fragment.exchange_id = 1;
    const auto action_result = encode_companion_action_request(
        action, {fragment.payload.data(), fragment.payload.size()});
    if (!action_result.encoded() ||
        action_result.encoded_bytes != kCompanionActionRequestBytes) {
        return false;
    }
    fragment.payload_bytes =
        static_cast<std::uint16_t>(action_result.encoded_bytes);
    for (std::size_t index = 0; index < kExpectedAction.size(); ++index) {
        if (fragment.payload[index] != kExpectedAction[index]) {
            return false;
        }
    }

    std::array<std::uint8_t, kCompanionMaxFragmentBytes> encoded_fragment{};
    const auto fragment_result = encode_companion_fragment(
        fragment, {encoded_fragment.data(), encoded_fragment.size()});
    constexpr std::array<
        std::uint8_t,
        kCompanionFragmentHeaderBytes + kCompanionActionRequestBytes>
        kExpectedFragment{
            0x4F, 0x54, 0x43, 0x30, 0x00, 0x00, 0x02, 0x00,
            0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x00, 0x01, 0x14, 0x00,
            0x4F, 0x54, 0x41, 0x30, 0x00, 0x00, 0x01, 0x04,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00,
        };
    if (!fragment_result.encoded() ||
        fragment_result.encoded_bytes != kExpectedFragment.size()) {
        return false;
    }
    for (std::size_t index = 0; index < kExpectedFragment.size(); ++index) {
        if (encoded_fragment[index] != kExpectedFragment[index]) {
            return false;
        }
    }
    const auto decoded_fragment = decode_companion_fragment(
        {encoded_fragment.data(), fragment_result.encoded_bytes});
    if (!decoded_fragment.decoded() ||
        validate_companion_semantic_fragment(decoded_fragment.fragment) !=
            CompanionSemanticCodecError::none) {
        return false;
    }
    const auto decoded_action = decode_companion_action_request(
        {decoded_fragment.fragment.payload.data(),
         decoded_fragment.fragment.payload_bytes});
    return decoded_action.decoded() &&
           decoded_action.value.kind == CompanionActionKind::quick_status &&
           decoded_action.value.quick_status ==
               opentrail::protocol::QuickStatusKind::available_to_help &&
           decoded_action.value.critical_alert_id == 0;
}

[[noreturn]] void contain_self_check_failure() {
    observe_display_result(
        g_startup_display.show(StartupDisplayFrame::self_check_failed));
    ESP_LOGE(kLogTag, "companion boot self-check FAIL");
    while (true) {
        vTaskSuspend(nullptr);
    }
}

[[noreturn]] void contain_runtime_failure(const char* site, unsigned code) {
#if OPENTRAIL_RADIO_RUNTIME
    g_group_join.close();
    g_group_messages.close();
    opentrail::target::heltec_v4_bench::direct_radio().close();
    g_board_messaging.close();
    g_board_pairing.close();
    g_lora.stop();
#endif
    // I-020: name the failing site and its error code before containment, so a
    // failure stop can be diagnosed from the serial log alone.
    ESP_LOGE(kLogTag,
             "companion runtime FAIL site=%s code=%u runtime_phase=%u "
             "pairing_phase=%u reset_reason=%u",
             site, code,
             static_cast<unsigned>(companion_nimble_runtime_status().phase),
             static_cast<unsigned>(opentrail::target::heltec_v4_bench::
                                       companion_pairing_window_status().phase),
             static_cast<unsigned>(esp_reset_reason()));
    (void)opentrail::target::heltec_v4_bench::
        fault_companion_pairing_window();
    const bool ble_containment_verified =
        opentrail::target::heltec_v4_bench::
            contain_companion_nimble_runtime_for_recovery();
    observe_display_result(
        g_startup_display.show(StartupDisplayFrame::ble_error));
    ESP_LOGE(kLogTag, "companion runtime FAIL");
#if OPENTRAIL_CONFIRMATION_EVALUATION
    (void)ble_containment_verified;
#endif
    while (true) {
#if !OPENTRAIL_CONFIRMATION_EVALUATION
        if (!ble_containment_verified) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        const auto reset_event = g_factory_reset_input.poll();
        const auto reset_generation = g_factory_reset_input.generation();
        if (reset_event ==
            CompanionFactoryResetGestureEvent::prompt_requested) {
            if (!g_startup_display.show_factory_reset_confirmation()) {
                (void)g_factory_reset_input.cancel(reset_generation);
            }
        } else if (reset_event ==
                   CompanionFactoryResetGestureEvent::prompt_cancelled) {
            observe_display_result(
                g_startup_display.clear_factory_reset_confirmation());
        } else if (reset_event ==
                   CompanionFactoryResetGestureEvent::commit_requested) {
            const auto reset_result =
                opentrail::target::heltec_v4_bench::
                    begin_contained_companion_factory_reset_recovery();
            ESP_LOGI(kLogTag, "factory_reset contained commit error=%u phase=%u",
                     static_cast<unsigned>(reset_result.error),
                     static_cast<unsigned>(reset_result.phase));
            const bool verified_intent =
                reset_result.accepted() &&
                reset_result.phase ==
                    opentrail::companion::DeviceFactoryResetPhase::
                        cleanup_required;
            const bool reconciliation_required =
                reset_result.phase ==
                opentrail::companion::DeviceFactoryResetPhase::
                    reconciliation_required;
            if (verified_intent) {
                (void)g_startup_display.show_factory_reset_in_progress();
            }
            if (verified_intent || reconciliation_required) {
                vTaskDelay(pdMS_TO_TICKS(50));
                esp_restart();
            }
            // A known noncommit or invalid request never leaves containment
            // and never boots the old state. Restore BLE:E and require the
            // complete physical gesture again.
            observe_display_result(
                g_startup_display.clear_factory_reset_confirmation());
            (void)g_factory_reset_input.rearm_after_noncommit(reset_generation);
        }
#endif
        // No BLE, GNSS, battery, heartbeat, pairing, or normal command
        // service runs in this containment loop.
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

}  // namespace

opentrail::target::heltec_v4_bench::CompanionGroupInputs
opentrail::target::heltec_v4_bench::companion_group_inputs() {
    CompanionGroupInputs inputs{g_pairing_random};
#if OPENTRAIL_RADIO_RUNTIME
    inputs.pairing = &g_board_pairing;
    inputs.messaging = &g_board_messaging;
#endif
    return inputs;
}

extern "C" void app_main() {
#if OPENTRAIL_BOARD_THINKNODE_G3
    // OT-0693: first of all, so a fault in anything below leaves a way in.
    opentrail::target::heltec_v4_bench::start_serial_download_mode();
#endif
    // D-371: on a V4.3 build, the radio-off hold again first (the bootloader
    // hook applied it already); nothing on a V4.2 build.
    opentrail::target::heltec_v4_bench::apply_board_radio_hold();
    prepare_firmware_line();
#if OPENTRAIL_USB_UPDATE
    // A11 step 3: the signed USB update reader, and this boot's trial state.
    opentrail::target::heltec_v4_bench::start_usb_update();
#endif
    // D-388: no enrollment review pages on a V1 production board's screen.
    g_startup_display.set_quiet_enrollment_review(opentrail::target::heltec_v4_bench::kQuietPairingScreens);
    observe_display_result(g_startup_display.start());
    // D-088: the logo dwell counts from when the logo is on screen (start() draws it
    // after the OLED power-settle and I2C setup), not from app entry.
    const auto logo_shown_at_ms =
        static_cast<std::uint64_t>(esp_timer_get_time() / 1000);

    if (!run_companion_codec_self_check() ||
        !opentrail::target::heltec_v4_bench::
             run_companion_request_coordinator_self_check() ||
        !opentrail::target::heltec_v4_bench::
             run_companion_gatt_session_self_check() ||
        !opentrail::target::heltec_v4_bench::
             run_companion_gatt_authorization_self_check() ||
        !opentrail::target::heltec_v4_bench::
             run_companion_gatt_authorization_adapter_self_check() ||
        !opentrail::target::heltec_v4_bench::
             run_ordinary_storage_self_check() ||
        !opentrail::target::heltec_v4_bench::
             run_companion_ble_runtime_owner_self_check() ||
        !opentrail::target::heltec_v4_bench::
             companion_nimble_gatt_definition_self_check()) {
#if OPENTRAIL_USB_UPDATE
        // A trial image that fails its self-check returns to the previous image.
        opentrail::target::heltec_v4_bench::usb_update_self_check(false);
        opentrail::target::heltec_v4_bench::usb_update_tick(0);
#endif
        contain_self_check_failure();
    }
    ESP_LOGI(kLogTag, "companion boot self-check PASS");
#if OPENTRAIL_USB_UPDATE
    opentrail::target::heltec_v4_bench::usb_update_self_check(true);
#endif
    const auto firmware = prepare_release_line();
    ESP_LOGI(kLogTag, "lu_ident %s self_check=PASS", g_release_line);
    const auto reset_reason = esp_reset_reason();
    ESP_LOGI(kLogTag, "boot reset_reason=%u", static_cast<unsigned>(reset_reason));
    const auto started_at_ms =
        static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
    // The app task owns both acquisition and the collector's boot-local sequence.
    static parameters::Inputs parameter_inputs{};
    static parameters::Collector parameter_collector{};
    parameter_inputs.reset = {true, started_at_ms, map_reset_reason(reset_reason)};
    if (parameters::valid_firmware(firmware)) {
        parameter_inputs.firmware = {true, started_at_ms, firmware};
    }
#if !OPENTRAIL_CONFIRMATION_EVALUATION
    if (!g_factory_reset_input.initialize()) {
        contain_runtime_failure("reset_input_init", 0);
    }
#endif
    g_pairing_random.set_entropy_state(
        opentrail::security::EntropyState::ready);
#if OPENTRAIL_RADIO_RUNTIME
    g_board_pairing_random.set_entropy_state(
        opentrail::security::EntropyState::ready);
    // F12 B12 bench image only; an empty function in every other Link Test build.
    opentrail::target::heltec_v4_bench::install_f12_cut_hold();
#endif
#if OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST
    opentrail::target::heltec_v4_bench::install_companion_phone_text_backend(g_phone_text);
#endif
    const auto runtime_start_result =
        opentrail::target::heltec_v4_bench::start_companion_nimble_runtime(
            started_at_ms, g_pairing_window, g_pairing_random,
            g_startup_display);
    if (runtime_start_result !=
        opentrail::companion::CompanionBleRuntimeError::none) {
        ESP_LOGE(kLogTag, "companion runtime start error=%u",
                 static_cast<unsigned>(runtime_start_result));
        ESP_LOGE(kLogTag, "companion security stage=%u",
                 static_cast<unsigned>(
                     opentrail::target::heltec_v4_bench::
                         companion_nimble_security_failure_stage()));
        ESP_LOGE(kLogTag, "companion security detail=%u",
                 static_cast<unsigned>(
                     opentrail::target::heltec_v4_bench::
                         companion_nimble_security_failure_detail()));
        contain_runtime_failure("runtime_start",
                                static_cast<unsigned>(runtime_start_result));
    }
    ESP_LOGI(kLogTag, "companion runtime started");

    if (!g_gnss.initialize()) {
        ESP_LOGW(kLogTag, "GNSS unavailable; GPS status is unavailable");
    }
    const auto gnss_started_ms =
        static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
    opentrail::target::heltec_v4_bench::publish_companion_gnss_observation(
        g_gnss.initialized(),
        g_gnss.fix(gnss_started_ms, kGnssFreshForMs), gnss_started_ms);
    if (!opentrail::heltec_v4::battery_init()) {
        ESP_LOGW(kLogTag, "battery ADC unavailable; battery status remains unknown");
    }

#if OPENTRAIL_CONNECTION_DIAGNOSTICS
    namespace diag = opentrail::target::heltec_v4_bench::connection_diagnostics;
    ESP_LOGI(kLogTag, "conn_diag boot reset=%u sensor_display=%u",
             static_cast<unsigned>(esp_reset_reason()),
             static_cast<unsigned>(OPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY));
    std::uint32_t display_calls = 0, display_failures = 0, display_max_us = 0;
    std::uint64_t next_connection_diagnostic_ms = started_at_ms;
#endif
#if OPENTRAIL_RADIO_RUNTIME
    link_test::Beaconer beaconer{lora_link_test_tag()};
    g_lora.set_transmit_permission(&lora_transmit_permitted, nullptr);
    // D-286 to D-288: sharing kept by the board, from its own GNSS fix first.
    if (auto* location = opentrail::target::heltec_v4_bench::companion_location_owner_started()) {
        location->bind_sharing(&opentrail::targets::heltec_v4_bench::companion_location_sharing_storage(),
                               &g_board_fix);
        // D-288: Request location in chats.
        location->bind_requests(&opentrail::target::heltec_v4_bench::direct_location_requests());
    }
    g_group_join.attach(&g_board_pairing, &g_board_messaging);
    // F9: a conversation's pairing runs in the board pairing runtime (D-232).
    opentrail::target::heltec_v4_bench::attach_direct_runtime(g_board_pairing, g_board_messaging, g_lora,
                                                              g_board_pairing_random);
#if OPENTRAIL_GROUPS_NEARBY
    opentrail::target::heltec_v4_bench::attach_group_nearby(g_board_pairing_random);
#endif
    opentrail::target::heltec_v4_bench::register_group_message_handler(&group_message_command, nullptr);
    // I-199: Create and Join first ask whether the message records have room.
    opentrail::target::heltec_v4_bench::register_group_records_room_handler(
        [](void*, const opentrail::identity::roster::GroupName* groups, std::size_t count,
           const opentrail::identity::roster::Fingerprint& local) {
            return g_group_messages.records_room(groups, count, local);
        },
        nullptr);
    // I-160: Clear frees the group's message records.
    opentrail::target::heltec_v4_bench::register_group_forget_records_handler(
        [](void*, const opentrail::identity::roster::GroupName& group,
           const opentrail::identity::roster::Fingerprint& local, bool numbers) {
            return g_group_messages.forget_records(group, local, numbers);
        },
        nullptr);
    // D-371: the radio runs only on the board this image is built for.
    const auto board_check = opentrail::target::heltec_v4_bench::run_board_check();
    ESP_LOGI(kLogTag, "board_check built=%s probe=%d/%d -> %s radio=%s",
             opentrail::target::heltec_v4_bench::board_name(opentrail::target::heltec_v4_bench::kBuiltBoard),
             board_check.probe.csd_with_vfem_off_pull_up, board_check.probe.csd_with_vfem_on_pull_down,
             board_check.identity == opentrail::target::heltec_v43::BoardIdentity::heltec_v43
                 ? "heltec-v4.3" : "not-heltec-v4.3",
             board_check.radio_allowed ? "allowed" : "refused");
    // D-396: the G3's check is its memory (8 MB flash, 8 MB PSRAM), not the probe.
    if constexpr (opentrail::target::heltec_v4_bench::kBuiltBoard ==
                  opentrail::target::heltec_v4_bench::HeltecBoard::thinknode_g3) {
        ESP_LOGI(kLogTag, "board_check g3 flash_bytes=%lu psram_bytes=%lu -> %s",
                 static_cast<unsigned long>(board_check.flash_bytes),
                 static_cast<unsigned long>(board_check.psram_bytes), board_check.g3_memory ? "g3" : "not-g3");
        ESP_LOGI(kLogTag, "no screen for a pairing PIN: Bluetooth pairing stays closed");
        // kept, created, unreadable, missing or failed; never the key itself.
        ESP_LOGI(kLogTag, "board identity: %s",
                 opentrail::target::heltec_v4_bench::companion_first_identity_result());
        // kept, stored, not-set, no-identity, unreadable or failed.
        ESP_LOGI(kLogTag, "saved region: %s",
                 opentrail::target::heltec_v4_bench::companion_first_region_result());
    }
    g_lora.set_board_check(board_check.identity, board_check.g3_memory);
    g_lora.measure_noise(kMeasureRadio);
    if constexpr (OPENTRAIL_LINK_TEST_QUIET)
        ESP_LOGI(kLogTag, "lora_link quiet: no beacons, %s", kMeasureRadio ? "noise measured" : "no noise measuring");
    const bool lora_started = g_lora.start();
    if (lora_started) {
        ESP_LOGI(kLogTag, "lora_link start ok tag=%08lx period_ms=%llu",
                 static_cast<unsigned long>(beaconer.self()),
                 static_cast<unsigned long long>(link_test::period_ms(beaconer.self())));
    } else {
        ESP_LOGE(kLogTag, "lora_link start FAIL error=%u",
                 static_cast<unsigned>(g_lora.status().last_error));
    }
    bool lora_fault_logged = false;
    int lora_tx_allowed_logged = -1;
#endif
    std::uint64_t next_heartbeat_ms = started_at_ms;
#if OPENTRAIL_USB_UPDATE
    // The Bluetooth runtime (and the radio, in builds that have one) started.
    opentrail::target::heltec_v4_bench::usb_update_runtime_started();
#endif
    std::uint64_t next_battery_sample_ms = started_at_ms;
    std::uint64_t next_gnss_diagnostic_ms = started_at_ms + 30'000;
    std::uint64_t next_parameters_ms = started_at_ms;
    // I-335: the longest main-loop pass and the longest chat radio pass since
    // the last heartbeat. A DATA and its ACK need a pass on each board to go
    // and to be read, so the passes bound how late an ACK can be.
#if OPENTRAIL_RADIO_RUNTIME
    std::int64_t loop_pass_max_us = 0, chat_pass_max_us = 0;
    auto lora_before_pause = g_lora.counters();
    bool lora_ran_before_pause = false;
    // I-418 (bench 2026-12-18): board A still had passes of about 1 s outside
    // the chat. Each part of the pass is timed; the longest of each is logged
    // with the heartbeat when the longest pass reached 200 ms.
    struct LoopSections {
        enum : std::size_t { phone, radio, pairing, join, group, chat, nearby, gnss, display, rest, count };
        std::int64_t at{0};
        std::array<std::int64_t, count> most{};
        void begin() { at = esp_timer_get_time(); }
        void mark(std::size_t part) {
            const auto now = esp_timer_get_time();
            most[part] = std::max<std::int64_t>(most[part], now - at);
            at = now;
        }
    } sections;
    // I-396: and where the chat pass spends it, step by step.
    opentrail::target::heltec_v4_bench::direct_radio().set_step_clock(
        +[]() -> std::int64_t { return esp_timer_get_time(); });
#endif
#if OPENTRAIL_GATEWAY
    // D-374: Wi-Fi and the dev-0 link to Trail-Server.
    opentrail::target::heltec_v4_bench::start_gateway_link();
#endif
    while (true) {
#if OPENTRAIL_RADIO_RUNTIME
        const auto pass_started_us = esp_timer_get_time();
        sections.begin();
#endif
#if OPENTRAIL_CONNECTION_DIAGNOSTICS
        const auto observed_ms =
            static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        // Bounded drain, before service locks. No callback performs serial I/O.
        diag::Event event;
        for (unsigned count = 0; count < 8 && diag::events.pop(event); ++count) {
            ESP_LOGI(kLogTag, "conn_diag event k=%u t=%u a=%u b=%u",
                     static_cast<unsigned>(event.kind), event.uptime_ms,
                     event.first, event.second);
        }
        if (observed_ms >= next_connection_diagnostic_ms) {
            std::uint32_t host_free = 0;
            const bool host_observed = opentrail::target::heltec_v4_bench::
                companion_nimble_host_stack_minimum_free_bytes(host_free);
            ESP_LOGI(kLogTag,
                "conn_diag sample t=%u host_valid=%u host_free=%u calls=%u renders=%u failures=%u max_us=%u dropped=%u",
                static_cast<unsigned>(observed_ms), static_cast<unsigned>(host_observed),
                host_free, display_calls, g_startup_display.status().render_count,
                display_failures, display_max_us, diag::events.dropped());
            next_connection_diagnostic_ms = observed_ms + 1000;
        }
#endif
        const auto elapsed_ms =
            static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
#if OPENTRAIL_USB_UPDATE
        opentrail::target::heltec_v4_bench::usb_update_tick(elapsed_ms);
#endif
#if OPENTRAIL_GATEWAY
        // D-374: hand new group texts and positions to the dev-0 link.
        opentrail::target::heltec_v4_bench::service_gateway_link(elapsed_ms, g_group_messages);
#endif
        const auto runtime_result =
            opentrail::target::heltec_v4_bench::
                service_companion_nimble_runtime(elapsed_ms);
        if (runtime_result !=
            opentrail::companion::CompanionBleRuntimeError::none) {
            contain_runtime_failure("runtime_service",
                                    static_cast<unsigned>(runtime_result));
        }
        const auto runtime_status = companion_nimble_runtime_status();
        const auto configured_name = opentrail::target::heltec_v4_bench::companion_configuration_name();
        g_oled_port.set_configuration(
            {reinterpret_cast<const char*>(configured_name.name.data()), configured_name.name_bytes},
            opentrail::target::heltec_v4_bench::companion_configuration_clock(),
            opentrail::target::heltec_v4_bench::companion_configuration_region().selection_id,
            opentrail::target::heltec_v4_bench::companion_nimble_unowned_setup_code());
        opentrail::target::heltec_v4_bench::companion_nimble_request_bluetooth_name(
            opentrail::ui::bluetooth_device_name(
                reinterpret_cast<const char*>(configured_name.name.data()), configured_name.name_bytes,
                opentrail::target::heltec_v4_bench::companion_nimble_boot_setup_code()));
        const auto pairing_service =
            opentrail::target::heltec_v4_bench::
                service_companion_pairing_window(elapsed_ms);
        if (pairing_service !=
                opentrail::companion::CompanionPairingWindowError::none &&
            pairing_service !=
                opentrail::companion::CompanionPairingWindowError::
                    window_expired) {
            contain_runtime_failure("pairing_window_service",
                                    static_cast<unsigned>(pairing_service));
        }
#if !OPENTRAIL_CONFIRMATION_EVALUATION
        const auto reset_event = g_factory_reset_input.poll();
        const auto reset_generation = g_factory_reset_input.generation();
        if (reset_event ==
            CompanionFactoryResetGestureEvent::prompt_requested) {
            if (!g_startup_display.show_factory_reset_confirmation()) {
                (void)g_factory_reset_input.cancel(reset_generation);
            }
        } else if (reset_event ==
                   CompanionFactoryResetGestureEvent::prompt_cancelled) {
            observe_display_result(
                g_startup_display.clear_factory_reset_confirmation());
        } else if (reset_event ==
                   CompanionFactoryResetGestureEvent::commit_requested) {
            // BLE is fully contained before reset intent is committed. Every
            // result reboots: verified intent resumes cleanup, uncertain
            // intent is reconciled, and known no-change restores old state.
#if OPENTRAIL_RADIO_RUNTIME
            g_group_join.close();
            g_group_messages.close();
            opentrail::target::heltec_v4_bench::direct_radio().close();
            g_board_messaging.close();
            g_board_pairing.close();
#endif
            const auto reset_result =
                opentrail::target::heltec_v4_bench::
                    begin_companion_factory_reset();
            ESP_LOGI(kLogTag, "factory_reset commit error=%u phase=%u",
                     static_cast<unsigned>(reset_result.error),
                     static_cast<unsigned>(reset_result.phase));
            if (reset_result.accepted() &&
                reset_result.phase ==
                    opentrail::companion::DeviceFactoryResetPhase::
                        cleanup_required) {
                (void)g_startup_display.show_factory_reset_in_progress();
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            esp_restart();
        }
#endif
#if OPENTRAIL_RADIO_RUNTIME
        sections.mark(LoopSections::phone);
        // D-271 checkpoint 2: people nearby checks its phone once per tick,
        // whatever the radio is doing, so a disconnect or another phone session
        // is seen at once (and on every other use too).
        opentrail::target::heltec_v4_bench::direct_discovery_tick(elapsed_ms);
#if OPENTRAIL_GROUPS_NEARBY
        opentrail::target::heltec_v4_bench::group_nearby_tick(elapsed_ms);
#endif
        // The radio is also read during the pause (OT-0765). What it did there
        // counts for this pass, a fault too: its queued frame must be given back.
        if (g_lora.running() || lora_ran_before_pause) {
            const auto before = lora_before_pause;
            g_lora.service(elapsed_ms);
            if (g_lora.counters().tx_completed != before.tx_completed) {
                g_lora_activity = opentrail::ui::compact_status_footer::Direction::tx;
                g_lora_activity_at_ms = elapsed_ms;
            }
            const auto region_id = opentrail::target::heltec_v4_bench::
                companion_configuration_region().selection_id;
            const bool tx_allowed = link_test::transmit_allowed(region_id);
            if (static_cast<int>(tx_allowed) != lora_tx_allowed_logged) {
                ESP_LOGI(kLogTag, "lora_link transmit %s region=%u",
                         tx_allowed ? "allowed" : "held", static_cast<unsigned>(region_id));
                lora_tx_allowed_logged = static_cast<int>(tx_allowed);
            }
            if (tx_allowed && !g_board_pairing.active()) {
                using Messaging = opentrail::target::heltec_v4_bench::BoardMessagingRuntime;
                using Pairing = opentrail::target::heltec_v4_bench::BoardPairingRuntime;
                // D-383: no retained board pair (and so no paired link) in V1
                // production firmware; it never starts there.
                if (!opentrail::target::heltec_v4_bench::kBoardPairAvailable) {
                } else if (g_board_messaging.phase() == Messaging::Phase::not_started) {
                    g_board_messaging.begin(elapsed_ms);
                } else if (g_board_messaging.phase() == Messaging::Phase::absent &&
                           g_board_pairing.phase() == Pairing::Phase::paired &&
                           !g_pairing_frame_queued && g_lora.status().transmit_queue_depth == 0 &&
                           g_lora.status().state != opentrail::radio::RadioState::transmitting) {
                    // The inactive successful owner drains before its single
                    // storage mount is released. No copied private authority.
                    g_board_pairing.close();
                    g_board_messaging.begin_after_pairing(elapsed_ms);
                }
            }
            // Received frames reach pairing before it is asked for a frame to send, so
            // its quiet-after-receive rule sees them on this tick (review of I-057).
            std::array<std::uint8_t, opentrail::target::heltec_v4_bench::HeltecV4Lora::kMtu> rx{};
            const auto got = g_lora.receive({rx.data(), rx.size()});
            if (got.has_frame()) {
                const auto frame_started_us = esp_timer_get_time();
                g_lora_activity = opentrail::ui::compact_status_footer::Direction::rx;
                g_lora_activity_at_ms = got.metadata.received_at_ms;
                if (got.metadata.rssi_valid && got.metadata.snr_valid && got.metadata.frequency_valid) {
                    parameter_inputs.packet = {
                        true, got.metadata.received_at_ms,
                        {got.metadata.rssi_dbm, got.metadata.snr_db_quarter, got.metadata.frequency_hz}};
                }
                if (kLinkTestBeacons) {
                    // Range walks: every frame's levels. rssi is all power in
                    // the channel, signal the packet's own level.
                    const auto raw = g_lora.last_packet_status();
                    const auto family = opentrail::protocol::air::classify(rx.data(), got.received_bytes).family;
                    ESP_LOGI(kLogTag, "lora_link frame bytes=%u family=%s rssi=%d snr_q=%d signal=%d type=%u",
                             static_cast<unsigned>(got.received_bytes), opentrail::protocol::air::name(family),
                             static_cast<int>(got.metadata.rssi_dbm), static_cast<int>(got.metadata.snr_db_quarter),
                             -static_cast<int>(raw[2]) / 2,
                             static_cast<unsigned>(opentrail::protocol::air::frame_type(rx.data(), got.received_bytes)));
                }
                link_test::Beacon incoming{};
                if (kLinkTestBeacons && link_test::decode(rx.data(), got.received_bytes, incoming) &&
                    beaconer.heard(incoming)) {
                    const auto raw = g_lora.last_packet_status();
                    ESP_LOGI(kLogTag, "lora_link pkt_status raw=%02x %02x %02x",
                             raw[0], raw[1], raw[2]);
                    ESP_LOGI(kLogTag,
                             "lora_link rx from=%08lx seq=%lu they_heard=%08lx/%lu rssi=%d snr_q=%d heard_total=%lu",
                             static_cast<unsigned long>(incoming.sender),
                             static_cast<unsigned long>(incoming.sequence),
                             static_cast<unsigned long>(incoming.heard_from),
                             static_cast<unsigned long>(incoming.heard_sequence),
                             static_cast<int>(got.metadata.rssi_dbm),
                             static_cast<int>(got.metadata.snr_db_quarter),
                             static_cast<unsigned long>(beaconer.heard_count()));
                } else if (g_air_newer.observe(rx.data(), got.received_bytes)) {
                    const auto newer = opentrail::protocol::air::classify(rx.data(), got.received_bytes);
                    if (g_air_newer_logged_ms == 0 || elapsed_ms - g_air_newer_logged_ms >= 10000) {
                        g_air_newer_logged_ms = elapsed_ms;
                        ESP_LOGI(kLogTag, "air newer family=%u version=%u total=%lu",
                                 static_cast<unsigned>(newer.family), static_cast<unsigned>(newer.version),
                                 static_cast<unsigned long>(g_air_newer.total));
                    }
#if OPENTRAIL_GROUPS_NEARBY
                } else if (opentrail::target::heltec_v4_bench::group_nearby_on_frame(
                               rx.data(), got.received_bytes, elapsed_ms)) {
                    // Groups nearby or a request to join, consumed.
#endif
                } else if (opentrail::target::heltec_v4_bench::direct_discovery_on_frame(
                               rx.data(), got.received_bytes, elapsed_ms)) {
                    // D-271 checkpoint 2: a people-nearby frame ('O' 'D'), consumed.
                } else if (!g_group_join.on_receive(rx.data(), got.received_bytes, elapsed_ms) &&
                           !g_group_messages.on_receive(rx.data(), got.received_bytes, elapsed_ms) &&
                           !opentrail::target::heltec_v4_bench::direct_radio().on_receive(
                               rx.data(), got.received_bytes)) {
                    if (g_board_messaging.owns_radio()) {
                        g_board_messaging.on_receive(rx.data(), got.received_bytes, elapsed_ms);
                    } else {
                        g_board_pairing.on_receive(rx.data(), got.received_bytes);
                    }
                    ESP_LOGI(kLogTag, "lora_link rx other bytes=%u",
                             static_cast<unsigned>(got.received_bytes));
                }
                // I-524: the phone's commands wait while a frame is handled.
                if (const auto took_ms = (esp_timer_get_time() - frame_started_us) / 1000; took_ms >= 200) {
                    ESP_LOGI(kLogTag, "radio_rx slow bytes=%u family=%s ms=%lu",
                             static_cast<unsigned>(got.received_bytes),
                             opentrail::protocol::air::name(
                                 opentrail::protocol::air::classify(rx.data(), got.received_bytes).family),
                             static_cast<unsigned long>(took_ms));
                }
            }
            sections.mark(LoopSections::radio);
            opentrail::protocol::pairing::FrameBuffer pairing_out{};
            std::size_t pairing_size = 0;
            if (g_board_messaging.owns_radio()) {
                g_board_messaging.service(elapsed_ms, tx_allowed && g_lora.running());
            } else {
                g_board_pairing.service(elapsed_ms, tx_allowed && g_lora.running(), pairing_out, pairing_size);
            }
            sections.mark(LoopSections::pairing);
            if (g_pairing_frame_queued && !g_board_pairing.active()) g_lora.discard_queued();
            // Give any received frame the poll to itself. Launch previously
            // queued work only after pairing has serviced the receive phase.
            if (g_group_messages.urgent_waiting() ||
                opentrail::target::heltec_v4_bench::direct_radio().urgent_waiting())
                g_lora.raise_queued(opentrail::radio::AirPriority::urgent, elapsed_ms);
            if (!got.has_frame()) g_lora.launch_queued(elapsed_ms);
            const bool pairing_dropped = g_pairing_frame_queued &&
                g_lora.counters().tx_prelaunch_dropped != before.tx_prelaunch_dropped;
            if (pairing_dropped) g_board_pairing.unsent();
            // I-112: a join copy dropped before launch is offered again.
            const bool join_dropped = g_join_frame_queued &&
                g_lora.counters().tx_prelaunch_dropped != before.tx_prelaunch_dropped;
            if (join_dropped) g_group_join.unsent();
            else if (g_join_frame_queued && g_lora.status().transmit_queue_depth == 0) g_group_join.launched();
            auto& direct = opentrail::target::heltec_v4_bench::direct_radio();
            // I-633: a frame given up on a busy channel was no attempt. One
            // refused before launch (sharing ended, say) was.
            if (g_lora.counters().tx_busy_dropped != before.tx_busy_dropped) {
                if (direct.frame_queued()) direct.launch_busy();
                g_group_messages.frame_unsent(elapsed_ms);
            }
            if (direct.frame_queued() && g_lora.counters().tx_prelaunch_dropped != before.tx_prelaunch_dropped)
                direct.launch_dropped();
            if (g_lora.status().transmit_queue_depth == 0) {
                g_pairing_frame_queued = false;
                g_join_frame_queued = false;
                g_discovery_frame_queued = false;
#if OPENTRAIL_GROUPS_NEARBY
                g_group_nearby_frame_queued = false;
#endif
                g_group_messages.queue_drained();
                direct.queue_drained();
            }
            if (pairing_size != 0) {
                // A drop changes the send count. Recompute any offer on the
                // next poll so its first-send or retry floor is checked again.
                const bool accepted = !pairing_dropped && tx_allowed &&
                    g_lora.send({pairing_out.data(), pairing_size}, elapsed_ms).accepted();
                g_board_pairing.sent(accepted, elapsed_ms);
                if (accepted) g_pairing_frame_queued = true;
                ESP_LOGI(kLogTag, "pairing tx type=%u bytes=%u accepted=%u",
                         static_cast<unsigned>(pairing_out[2] & 0x0f),
                         static_cast<unsigned>(pairing_size),
                         static_cast<unsigned>(accepted));
            }
            // The QR group join sends only into an empty queue, never during
            // first pairing (which also holds the board identity).
            g_group_join.service(elapsed_ms);
            if (pairing_size == 0 && tx_allowed && !g_board_pairing.active() && !g_pairing_frame_queued &&
                g_lora.status().transmit_queue_depth == 0 &&
                g_lora.status().state != opentrail::radio::RadioState::transmitting) {
                opentrail::identity::roster::qr::RadioFrame join_frame{};
                if (g_group_join.next(join_frame)) {
                    const bool accepted =
                        g_lora.send({join_frame.bytes.data(), join_frame.size}, elapsed_ms).accepted();
                    g_group_join.sent(accepted);
                    if (accepted) {
                        g_join_frame_queued = true;
                        // I-550: it goes now, not a whole pass later. The radio
                        // still listens first and keeps a frame that came in.
                        const auto dropped = g_lora.counters().tx_prelaunch_dropped;
                        g_lora.launch_queued(static_cast<std::uint64_t>(esp_timer_get_time() / 1000));
                        if (g_lora.status().transmit_queue_depth == 0) {
                            if (g_lora.counters().tx_prelaunch_dropped != dropped) g_group_join.unsent();
                            else g_group_join.launched();
                            g_join_frame_queued = false;
                        }
                    }
                    ESP_LOGI(kLogTag, "group_join tx bytes=%u accepted=%u",
                             static_cast<unsigned>(join_frame.size), static_cast<unsigned>(accepted));
                }
            }
            // F8 member messages: one frame at a time into an empty queue,
            // never during a QR join's exchange, and during a pairing only while its
            // exchange stands still (I-463: nobody answered, or a person has
            // yet to approve it).
            const bool group_may_send = pairing_size == 0 && tx_allowed &&
                (!g_board_pairing.active() || g_board_pairing.leaves_room(elapsed_ms)) &&
                !g_pairing_frame_queued && !g_group_join.holds_group_messages(elapsed_ms) && !g_join_frame_queued &&
                g_lora.status().transmit_queue_depth == 0 &&
                g_lora.status().state != opentrail::radio::RadioState::transmitting;
            sections.mark(LoopSections::join);
            // I-550: its slow passes (rosters read again, up to seconds) wait
            // while join frames come and go; nothing may be sent then anyway.
            if (g_group_join.exchanging(elapsed_ms)) g_group_messages.skip_pass(elapsed_ms);
            else g_group_messages.service(elapsed_ms, group_may_send);
            sections.mark(LoopSections::group);
            // F9 direct chats (D-232): only on a board with no board pair and
            // no pairing attempt; frames as F8, after group messages.
            {
                using Messaging = opentrail::target::heltec_v4_bench::BoardMessagingRuntime;
                using Pairing = opentrail::target::heltec_v4_bench::BoardPairingRuntime;
                const auto pairing_phase = g_board_pairing.phase();
                // D-383: in production there is never a board pair, so the
                // messaging runtime never starts (its phase stays not_started).
                const bool chats_allowed = g_lora.running() &&
                    (!opentrail::target::heltec_v4_bench::kBoardPairAvailable ||
                     g_board_messaging.phase() == Messaging::Phase::absent) &&
                    !g_board_pairing.active() &&
                    !g_board_pairing.ended_in_last_service() &&
                    pairing_phase != Pairing::Phase::running && pairing_phase != Pairing::Phase::paired &&
                    pairing_phase != Pairing::Phase::closed;
                const bool direct_may_send = chats_allowed && pairing_size == 0 && tx_allowed &&
                    !g_pairing_frame_queued && !g_group_join.active() && !g_join_frame_queued &&
                    !g_group_messages.frame_queued() && g_lora.status().transmit_queue_depth == 0 &&
                    g_lora.status().state != opentrail::radio::RadioState::transmitting;
                // I-288: each chat renewal step is one pass; log its stall for the bench.
                const auto renewal_steps = direct.activation_steps();
                const auto direct_started_us = esp_timer_get_time();
                direct.service(chats_allowed, direct_may_send);
                chat_pass_max_us = std::max<std::int64_t>(chat_pass_max_us, esp_timer_get_time() - direct_started_us);
                if (direct.activation_steps() != renewal_steps) {
                    ESP_LOGI(kLogTag, "chat renewal step=%lu took=%lu ms",
                             static_cast<unsigned long>(direct.activation_steps()),
                             static_cast<unsigned long>((esp_timer_get_time() - direct_started_us) / 1000));
                }
                opentrail::target::heltec_v4_bench::log_direct_location();
            }
            sections.mark(LoopSections::chat);
            // D-271 checkpoint 2: people nearby. One frame at a time into an
            // empty queue, never during a QR join or a board pair, and never
            // ahead of another owner's waiting frame or work (a chat or group
            // message between its retries). During a pairing only a waiting
            // answer goes (D-306, bench 2026-12-15): a request to start again
            // starts this board's pairing at once, and if the asker did not
            // hear the answer, its copies must still get it, or nothing starts
            // until the pairing's request ends five minutes later.
            bool discovery_sent = false;
            const bool discovery_answers_only = g_board_pairing.active();
            // I-419: a chat that only repeats an unanswered START leaves room
            // for people-nearby frames and beacons between its copies.
            const bool direct_idle = !direct.has_work() || direct.only_unanswered_start();
            if (pairing_size == 0 && tx_allowed && !g_board_messaging.owns_radio() &&
                !g_pairing_frame_queued && !g_group_join.active() && !g_join_frame_queued &&
                !g_group_messages.frame_queued() && !g_group_messages.has_work() &&
                !direct.frame_queued() && direct_idle &&
                g_lora.status().transmit_queue_depth == 0 &&
                g_lora.status().state != opentrail::radio::RadioState::transmitting) {
                std::array<std::uint8_t, opentrail::protocol::discovery::kMaxFrameBytes> discovery_out{};
                std::size_t discovery_size = 0;
                if (opentrail::target::heltec_v4_bench::direct_discovery_next_frame(
                        elapsed_ms, discovery_out.data(), discovery_size, discovery_answers_only)) {
                    const bool accepted = g_lora.send_as({discovery_out.data(), discovery_size}, elapsed_ms,
                                                          opentrail::radio::AirPriority::background).accepted();
                    discovery_sent = accepted;
                    if (accepted) g_discovery_frame_queued = true;
                    ESP_LOGI(kLogTag, "people_nearby tx type=%u bytes=%u accepted=%u",
                             static_cast<unsigned>(discovery_out[2] & 0x0f), static_cast<unsigned>(discovery_size),
                             static_cast<unsigned>(accepted));
                }
            }
#if OPENTRAIL_GROUPS_NEARBY
            // Groups nearby: as people nearby and after it, never during a pairing.
            if (pairing_size == 0 && tx_allowed && !g_board_pairing.active() && !g_board_messaging.owns_radio() &&
                !g_pairing_frame_queued && !g_group_join.active() && !g_join_frame_queued &&
                !g_group_messages.frame_queued() && !g_group_messages.has_work() &&
                !direct.frame_queued() && direct_idle && !discovery_sent &&
                g_lora.status().transmit_queue_depth == 0 &&
                g_lora.status().state != opentrail::radio::RadioState::transmitting) {
                std::uint8_t nearby_out[opentrail::target::heltec_v4_bench::kGroupNearbyFrameBytes]{};
                std::size_t nearby_size = 0;
                if (opentrail::target::heltec_v4_bench::group_nearby_next_frame(elapsed_ms, nearby_out, nearby_size)) {
                    const bool accepted = g_lora.send_as({nearby_out, nearby_size}, elapsed_ms,
                                                          opentrail::radio::AirPriority::background).accepted();
                    discovery_sent = accepted;
                    if (accepted) g_group_nearby_frame_queued = true;
                    ESP_LOGI(kLogTag, "groups_nearby tx type=%u bytes=%u accepted=%u",
                             static_cast<unsigned>(nearby_out[2] & 0x0f), static_cast<unsigned>(nearby_size),
                             static_cast<unsigned>(accepted));
                }
            }
#endif
            if (pairing_size == 0 && tx_allowed && !g_board_pairing.active() && !g_board_messaging.owns_radio() &&
                !g_group_join.active() && !g_join_frame_queued && !g_group_messages.frame_queued() &&
                !g_group_messages.has_work() && !direct.frame_queued() && direct_idle && !discovery_sent &&
                kLinkTestBeacons) {
                link_test::Beacon outgoing{};
                if (beaconer.due(elapsed_ms, outgoing)) {
                    const auto frame = link_test::encode(outgoing);
                    const auto sent = g_lora.send_as({frame.data(), frame.size()}, elapsed_ms,
                                                     opentrail::radio::AirPriority::background);
                    ESP_LOGI(kLogTag, "lora_link tx seq=%lu heard_from=%08lx heard_seq=%lu queued=%u",
                             static_cast<unsigned long>(outgoing.sequence),
                             static_cast<unsigned long>(outgoing.heard_from),
                             static_cast<unsigned long>(outgoing.heard_sequence),
                             static_cast<unsigned>(sent.accepted()));
                }
            }
        } else if (!lora_fault_logged) {
            g_group_join.close();
            g_group_messages.close();
            opentrail::target::heltec_v4_bench::direct_radio().close();
            g_board_messaging.close();
            g_board_pairing.radio_lost();
            ESP_LOGE(kLogTag, "lora_link stopped state=%u error=%u",
                     static_cast<unsigned>(g_lora.status().state),
                     static_cast<unsigned>(g_lora.status().last_error));
            lora_fault_logged = true;
        }
        using PairingPhase = opentrail::target::heltec_v4_bench::BoardPairingRuntime::Phase;
        using PairingLine = opentrail::ui::oled_presentation::BoardPairing;
        const auto pairing_phase = g_board_pairing.phase();
        // D-388: no pairing status row on a V1 production board.
        g_oled_port.set_board_pairing(
            opentrail::target::heltec_v4_bench::kQuietPairingScreens ? PairingLine::none :
            pairing_phase == PairingPhase::running ? PairingLine::in_progress :
            pairing_phase == PairingPhase::paired ? PairingLine::paired_here :
            pairing_phase == PairingPhase::failed ? PairingLine::failed : PairingLine::none);
        sections.mark(LoopSections::nearby);
#endif
#if OPENTRAIL_GATEWAY
        // I-514: the signal of the frame a group member sent in this pass, if any.
        opentrail::target::heltec_v4_bench::note_gateway_signal(
            elapsed_ms, g_group_messages, g_lora.last_packet_status());
#endif
        g_gnss.service(elapsed_ms);
        opentrail::target::heltec_v4_bench::publish_companion_gnss_observation(
            g_gnss.initialized(),
            g_gnss.fix(elapsed_ms, kGnssFreshForMs), elapsed_ms);
#if OPENTRAIL_RADIO_RUNTIME
        // I-422: the radio's real state for the phone's status read.
        opentrail::target::heltec_v4_bench::publish_companion_radio_state(
            g_lora.status().state,
            link_test::transmit_allowed(
                opentrail::target::heltec_v4_bench::companion_configuration_region().selection_id));
        service_location_sharing(elapsed_ms);
#endif
        if (elapsed_ms >= next_gnss_diagnostic_ms) {
            const auto counts = g_gnss.diagnostics();
            ESP_LOGI(kLogTag,
                     "gnss_diag bytes=%llu accepted=%llu rejected=%llu uart_errors=%llu",
                     static_cast<unsigned long long>(counts.bytes_received),
                     static_cast<unsigned long long>(counts.accepted_sentences),
                     static_cast<unsigned long long>(counts.rejected_sentences),
                     static_cast<unsigned long long>(counts.uart_read_errors));
            next_gnss_diagnostic_ms = elapsed_ms + 30'000;
        }
#if OPENTRAIL_RADIO_RUNTIME
        sections.mark(LoopSections::gnss);
#endif
        if (elapsed_ms >= next_battery_sample_ms) {
            const auto reading = opentrail::heltec_v4::battery_read();
            const auto sampled_at_ms =
                static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
            g_battery_percent = reading.valid
                ? opentrail::ui::compact_status_footer::Metric{
                      opentrail::ui::compact_status_footer::ObservationState::valid,
                      reading.percent,
                      sampled_at_ms}
                : opentrail::ui::compact_status_footer::Metric{
                      opentrail::ui::compact_status_footer::ObservationState::invalid,
                      0,
                      sampled_at_ms};
            if (reading.valid) {
                parameter_inputs.battery = {
                    true, sampled_at_ms, {reading.millivolts, reading.percent}};
            }
            next_battery_sample_ms = sampled_at_ms + kBatterySamplePeriodMs;
        }
        const auto render_now_ms =
            static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        if (render_now_ms - logo_shown_at_ms >= kMinimumLogoPeriodMs) {
#if OPENTRAIL_CONNECTION_DIAGNOSTICS
            const auto display_started_us = esp_timer_get_time();
#endif
            const bool display_succeeded = g_startup_display.show_compact_status(
                startup_display_frame_for_ble_phase(
                    runtime_status.phase),
                compact_status_snapshot(render_now_ms));
            observe_display_result(display_succeeded);
#if OPENTRAIL_CONNECTION_DIAGNOSTICS
            ++display_calls;
            if (!display_succeeded) ++display_failures;
            const auto duration = esp_timer_get_time() - display_started_us;
            const auto bounded = duration < 0 ? UINT32_MAX :
                duration > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(duration);
            if (bounded > display_max_us) display_max_us = bounded;
#endif
        }
#if OPENTRAIL_RADIO_RUNTIME
        sections.mark(LoopSections::display);
#endif
        if (elapsed_ms >= next_heartbeat_ms) {
            ESP_LOGI(kLogTag, "heartbeat elapsed_ms=%llu",
                     static_cast<unsigned long long>(elapsed_ms));
            ESP_LOGI(kLogTag, "lu_ident %s self_check=PASS", g_release_line);
#if OPENTRAIL_RADIO_RUNTIME
            {
                const auto served = opentrail::target::heltec_v4_bench::snapshot_served_diagnostic();
                ESP_LOGI(kLogTag, "status_diag served=%lu refused=%lu last_gnss=%u last_revision=%lu",
                         static_cast<unsigned long>(served.served),
                         static_cast<unsigned long>(served.refused),
                         static_cast<unsigned>(served.last_gnss),
                         static_cast<unsigned long>(served.last_revision));
                const auto c = g_lora.counters();
                ESP_LOGI(kLogTag, "lora_link counters tx=%lu/%lu refused=%lu rx=%lu rx_err=%lu dropped=%lu heard=%lu cad_dropped=%lu prelaunch_dropped=%lu spi_failed=%lu",
                         static_cast<unsigned long>(c.tx_completed),
                         static_cast<unsigned long>(c.tx_attempts),
                         static_cast<unsigned long>(c.tx_refused),
                         static_cast<unsigned long>(c.rx_frames),
                         static_cast<unsigned long>(c.rx_errors),
                         static_cast<unsigned long>(c.rx_dropped),
                         static_cast<unsigned long>(beaconer.heard_count()),
                         static_cast<unsigned long>(c.tx_busy_dropped),
                         static_cast<unsigned long>(c.tx_prelaunch_dropped),
                         static_cast<unsigned long>(g_lora.spi_failures()));
                // OT-0765, bench builds: frames lost inside the radio. More chip_received than
                // rx + rx_err + dropped: overwritten there. restarts_busy: probably cut off.
                if (opentrail::target::heltec_v4_bench::ChipPacketCounts chip{};
                    kMeasureRadio && g_lora.read_chip_counts(chip))
                    ESP_LOGI(kLogTag,
                             "lora_link lost chip_received=%u chip_crc_err=%u chip_header_err=%u restarts_busy=%lu",
                             static_cast<unsigned>(chip.received), static_cast<unsigned>(chip.crc_errors),
                             static_cast<unsigned>(chip.header_errors),
                             static_cast<unsigned long>(c.rx_restarts_busy));
                // I-512: the channel between packets; a high level means noise around the board.
                if (const auto noise = g_lora.take_noise(); noise.count != 0)
                    ESP_LOGI(kLogTag, "lora_link idle_rssi median=%d lowest=%d readings=%u",
                             noise.median_dbm, noise.lowest_dbm, static_cast<unsigned>(noise.count));
                ESP_LOGI(kLogTag, "loop_timing pass_max_ms=%lu chat_max_ms=%lu",
                         static_cast<unsigned long>(loop_pass_max_us / 1000),
                         static_cast<unsigned long>(chat_pass_max_us / 1000));
                // I-396: the longest time of each chat step in one pass (ms), only when a pass took 20 ms or more.
                const auto steps = opentrail::target::heltec_v4_bench::direct_radio().take_step_times();
                if (chat_pass_max_us >= 20000) {
                    ESP_LOGI(kLogTag,
                             "chat_steps_ms owner=%lu pick=%lu rekey=%lu text_setup=%lu renew=%lu offer=%lu "
                             "text_frames=%lu text_session=%lu location=%lu open_identity=%lu open_trust=%lu "
                             "open_rekey=%lu",
                             static_cast<unsigned long>(steps[0] / 1000), static_cast<unsigned long>(steps[1] / 1000),
                             static_cast<unsigned long>(steps[2] / 1000), static_cast<unsigned long>(steps[3] / 1000),
                             static_cast<unsigned long>(steps[4] / 1000), static_cast<unsigned long>(steps[5] / 1000),
                             static_cast<unsigned long>(steps[6] / 1000), static_cast<unsigned long>(steps[7] / 1000),
                             static_cast<unsigned long>(steps[8] / 1000), static_cast<unsigned long>(steps[9] / 1000),
                             static_cast<unsigned long>(steps[10] / 1000), static_cast<unsigned long>(steps[11] / 1000));
                }
                if (loop_pass_max_us >= 200000) {
                    const auto ms = [&](std::size_t part) {
                        return static_cast<unsigned long>(sections.most[part] / 1000);
                    };
                    ESP_LOGI(kLogTag,
                             "loop_sections_ms phone=%lu radio=%lu pairing=%lu join=%lu group=%lu chat=%lu "
                             "nearby=%lu gnss=%lu display=%lu rest=%lu",
                             ms(LoopSections::phone), ms(LoopSections::radio), ms(LoopSections::pairing),
                             ms(LoopSections::join), ms(LoopSections::group), ms(LoopSections::chat),
                             ms(LoopSections::nearby), ms(LoopSections::gnss), ms(LoopSections::display),
                             ms(LoopSections::rest));
                }
                // I-418 (bench 2026-12-19): and where a long group part went.
                const auto group_steps = g_group_messages.take_step_times();
                if (sections.most[LoopSections::group] >= 200000) {
                    using GroupStep = opentrail::target::heltec_v4_bench::BoardGroupMessagesRuntime::Step;
                    const auto at = [&](GroupStep step) {
                        return static_cast<unsigned long>(group_steps[static_cast<std::size_t>(step)] / 1000);
                    };
                    ESP_LOGI(kLogTag,
                             "group_steps_ms introduced=%lu messenger=%lu local=%lu pairs=%lu owns=%lu views=%lu "
                             "rosters=%lu positions=%lu links=%lu",
                             at(GroupStep::introduced), at(GroupStep::messenger), at(GroupStep::local),
                             at(GroupStep::pairs), at(GroupStep::owns), at(GroupStep::views), at(GroupStep::rosters),
                             at(GroupStep::positions), at(GroupStep::links));
                }
                sections.most = {};
                loop_pass_max_us = 0;
                chat_pass_max_us = 0;
            }
#endif
            // Pinned ESP-IDF task.h defines both stack results in bytes.
            const auto main_stack = static_cast<std::uint32_t>(uxTaskGetStackHighWaterMark(nullptr));
            ESP_LOGI(kLogTag, "app_stack minimum_free_bytes=%u", static_cast<unsigned>(main_stack));
            // I-347: internal RAM in bytes, counts only. DMA-capable is the
            // part the radio SPI and BLE need; the minimum is since boot.
            ESP_LOGI(kLogTag, "heap internal_free=%u dma_free=%u dma_largest=%u internal_minimum=%u",
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
                     static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
            const auto free_heap = esp_get_free_heap_size();
            const auto minimum_heap = std::min(free_heap, esp_get_minimum_free_heap_size());
            const auto sampled_at_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
            parameter_inputs.heap = {true, sampled_at_ms, {free_heap, minimum_heap}};
            parameter_inputs.main_stack = {true, sampled_at_ms, {main_stack}};
#if OPENTRAIL_CONFIRMATION_EVALUATION || OPENTRAIL_CONNECTION_DIAGNOSTICS
            std::uint32_t ble_host_stack_bytes = 0;
            const bool ble_stack_observed = opentrail::target::heltec_v4_bench::
                companion_nimble_host_stack_minimum_free_bytes(ble_host_stack_bytes);
#if OPENTRAIL_CONFIRMATION_EVALUATION
            if (ble_stack_observed) {
                ESP_LOGI(kLogTag, "ble_host_stack minimum_free_bytes=%u",
                         static_cast<unsigned>(ble_host_stack_bytes));
            }
#endif
            parameter_inputs.ble_stack = {ble_stack_observed, sampled_at_ms, {ble_host_stack_bytes}};
#endif
            next_heartbeat_ms = elapsed_ms + kHeartbeatPeriodMs;
        }
        const auto collection_started_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        if (collection_started_ms >= next_parameters_ms) {
            parameter_inputs.gnss = read_gnss_parameters(collection_started_ms, gnss_started_ms);
#if OPENTRAIL_RADIO_RUNTIME
            if (lora_started) {
                const auto counters = g_lora.counters();
                parameter_inputs.radio = {
                    true, collection_started_ms,
                    {counters.tx_attempts, counters.tx_completed, counters.rx_frames,
                     counters.rx_errors, counters.rx_dropped, counters.tx_refused,
                     counters.tx_busy_dropped, counters.tx_prelaunch_dropped}};
                parameter_inputs.backoffs = {true, collection_started_ms, {counters.cad_backoffs_scheduled}};
            }
            const auto storage = opentrail::target::heltec_v4_bench::pairing_nvs_entry_usage();
            if (storage) {
                parameter_inputs.storage = {
                    true, storage->observed_at_ms,
                    {storage->used_entries, storage->free_entries, storage->total_entries}};
            } else {
                parameter_inputs.storage = {};
            }
#endif
            const auto collected_at_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
            parameters::Snapshot snapshot{};
            if (parameter_collector.collect(parameter_inputs, collected_at_ms, snapshot) ==
                parameters::Error::none) {
                opentrail::target::heltec_v4_bench::publish_companion_device_parameters(snapshot);
            }
            next_parameters_ms = collected_at_ms + kParameterCollectionPeriodMs;
        }
#if OPENTRAIL_RADIO_RUNTIME
        sections.mark(LoopSections::rest);
        loop_pass_max_us = std::max<std::int64_t>(loop_pass_max_us, esp_timer_get_time() - pass_started_us);
        lora_before_pause = g_lora.counters();
        lora_ran_before_pause = g_lora.running();
        opentrail::target::heltec_v4_bench::pause_reading_radio(
            g_lora, pdMS_TO_TICKS(100), [] { vTaskDelay(1); },
            [] { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); });
        continue;  // that was the pause
#endif
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
