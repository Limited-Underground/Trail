// MeshTrail Firmware, Heltec WiFi LoRa 32 V4.3, radio check image (board C).
// Build-only from this project: a bench write happens in an owner-present
// session with a recorded go-ahead (D-255).
//
// The radio stays held off at boot. Only typed USB serial commands turn it on
// (receive) or transmit, and every transmit power passes the per-board,
// per-profile cap in hv43_radio.hpp: -9 dBm first, then up 1 dB at a time
// after a completed transmit, at most -4 dBm on the D-135 bench profile. The
// radio profile is the D-135 bench profile of boards A and B (925.1 MHz,
// 500 kHz, SF7, CR 4/5, sync word 0x12), and the frames are the V4.2 Link
// Test beacons, so boards A and B hear board C and board C hears them. No
// Bluetooth, no Wi-Fi, nothing transmitted without a command.

#include <array>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_err.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"
#include "esp_mac.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "heltec_v43_board.h"
#include "heltec_v43_radio_hold_esp.h"
#include "hv43_radio.hpp"
#include "hv43_radio_esp.hpp"
#include "opentrail/oled_presentation.hpp"
#include "opentrail/radio_profile.hpp"
// The V4.2 bench image's Link Test beacon and packet-status decoder, header
// only and unchanged, so the frames and RSSI figures match boards A and B.
#include "../../heltec_v4_bench/main/lora_link_test.hpp"
#include "../../heltec_v4_bench/main/lora_packet_status.hpp"

namespace {

namespace hv43 = opentrail::target::heltec_v43;
namespace link_test = opentrail::target::heltec_v4_bench::lora_link_test;
namespace oled = opentrail::ui::oled_presentation;

constexpr char kBootLine[] =
    "MeshTrail Firmware: Heltec V4.3 radio check image. Radio held off until a command.";
constexpr std::uint32_t kHeartbeatMs = 10'000;
constexpr std::uint32_t kBurstSpacingMs = 1'000;
constexpr unsigned kMaximumBurst = 20;
constexpr std::uint8_t kOledAddress = 0x3C;
constexpr std::uint32_t kOledClockHz = 400'000;
constexpr int kVextOnLevel = 0;
constexpr auto kProfileId = opentrail::radio::RadioProfileId::bench_us915_v2;

struct SelfCheck {
    bool chip{false};
    bool flash{false};
    bool psram{false};
    std::uint32_t flash_bytes{0};
    std::size_t psram_bytes{0};
    [[nodiscard]] bool passed() const { return chip && flash && psram; }
};

SelfCheck run_self_check()
{
    SelfCheck check{};
    esp_chip_info_t chip{};
    esp_chip_info(&chip);
    check.chip = chip.model == CHIP_ESP32S3;
    check.flash = esp_flash_get_physical_size(nullptr, &check.flash_bytes) == ESP_OK &&
                  check.flash_bytes == HV43_FLASH_BYTES;
    check.psram_bytes = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
    check.psram = check.psram_bytes == HV43_PSRAM_BYTES;
    return check;
}

unsigned radio_hold_faults()
{
    return hv43_radio_hold_faults(&HV43_ESP_GPIO_PORT, nullptr);
}

void print_radio_hold(unsigned faults)
{
    std::printf("radio hold:");
    for (unsigned i = 0; i < HV43_RADIO_HOLD_COUNT; ++i) {
        const auto& step = HV43_RADIO_HOLD[i];
        std::printf(" %s(GPIO%d)=%s", step.net, step.gpio, (faults & (1U << i)) ? "FAULT" : "low");
    }
    std::printf("\n");
}

class Oled {
public:
    bool start()
    {
        gpio_config_t vext{};
        vext.pin_bit_mask = 1ULL << HV43_GPIO_VEXT_CTRL;
        vext.mode = GPIO_MODE_OUTPUT;
        if (gpio_config(&vext) != ESP_OK ||
            gpio_set_level(static_cast<gpio_num_t>(HV43_GPIO_VEXT_CTRL), kVextOnLevel) != ESP_OK) {
            return fail("vext");
        }
        vTaskDelay(pdMS_TO_TICKS(20));

        i2c_master_bus_config_t bus_config{};
        bus_config.i2c_port = -1;
        bus_config.sda_io_num = static_cast<gpio_num_t>(HV43_GPIO_OLED_SDA);
        bus_config.scl_io_num = static_cast<gpio_num_t>(HV43_GPIO_OLED_SCL);
        bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
        bus_config.glitch_ignore_cnt = 7;
        bus_config.flags.enable_internal_pullup = true;
        if (i2c_new_master_bus(&bus_config, &bus_) != ESP_OK) return fail("i2c-bus");

        esp_lcd_panel_io_i2c_config_t io_config{};
        io_config.dev_addr = kOledAddress;
        io_config.scl_speed_hz = kOledClockHz;
        io_config.control_phase_bytes = 1;
        io_config.dc_bit_offset = 6;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        if (esp_lcd_new_panel_io_i2c(bus_, &io_config, &io_) != ESP_OK) return fail("panel-io");

        esp_lcd_panel_ssd1306_config_t vendor_config{};
        vendor_config.height = oled::kHeight;
        esp_lcd_panel_dev_config_t panel_config{};
        panel_config.bits_per_pixel = 1;
        panel_config.reset_gpio_num = static_cast<gpio_num_t>(HV43_GPIO_OLED_RST);
        panel_config.vendor_config = &vendor_config;
        panel_config.flags.reset_active_high = false;
        if (esp_lcd_new_panel_ssd1306(io_, &panel_config, &panel_) != ESP_OK) return fail("panel-create");
        if (esp_lcd_panel_reset(panel_) != ESP_OK) return fail("panel-reset");
        if (esp_lcd_panel_init(panel_) != ESP_OK) return fail("panel-init");
        if (esp_lcd_panel_mirror(panel_, true, true) != ESP_OK) return fail("panel-orientation");
        if (esp_lcd_panel_disp_on_off(panel_, true) != ESP_OK) return fail("panel-on");
        ready_ = true;
        return true;
    }

    void show(const std::array<const char*, 8>& rows)
    {
        if (!ready_) return;
        std::array<std::uint8_t, oled::kWidth * oled::kHeight / 8> pixels{};
        for (unsigned row = 0; row < rows.size(); ++row) {
            if (rows[row] != nullptr) oled::draw_text_row(pixels, row, rows[row]);
        }
        if (esp_lcd_panel_draw_bitmap(panel_, 0, 0, oled::kWidth, oled::kHeight, pixels.data()) != ESP_OK) {
            std::printf("display: draw failed\n");
        }
    }

private:
    bool fail(const char* step)
    {
        std::printf("display: %s failed\n", step);
        return false;
    }

    i2c_master_bus_handle_t bus_{nullptr};
    esp_lcd_panel_io_handle_t io_{nullptr};
    esp_lcd_panel_handle_t panel_{nullptr};
    bool ready_{false};
};

// Board tag for the beacons: the low four bytes of the factory MAC, the same
// rule as the V4.2 Link Test build.
std::uint32_t beacon_tag(const std::array<std::uint8_t, 6>& mac)
{
    const std::uint32_t tag = (static_cast<std::uint32_t>(mac[2]) << 24) |
                              (static_cast<std::uint32_t>(mac[3]) << 16) |
                              (static_cast<std::uint32_t>(mac[4]) << 8) | mac[5];
    return tag == 0 ? 1 : tag;
}

struct Bench {
    hv43::BoardIdentity board{hv43::BoardIdentity::unidentified};
    hv43::IdentityProbe probe{};
    const opentrail::radio::RadioProfile* profile{nullptr};
    hv43::TxPowerGovernor* governor{nullptr};
    hv43::Hv43Radio* radio{nullptr};
    std::uint32_t tag{1};
    std::uint32_t sequence{0};
    std::uint32_t heard_from{0};
    std::uint32_t heard_sequence{0};
    unsigned burst_left{0};
    std::uint64_t next_burst_ms{0};
    std::uint32_t tx_started{0};
    std::uint32_t tx_done{0};
    std::uint32_t tx_timeouts{0};
    std::uint32_t rx_frames{0};
    std::uint32_t rx_errors{0};
    int last_rssi{0};
    bool have_rssi{false};
};

const char* radio_state_text(const Bench& bench)
{
    switch (bench.radio->state()) {
    case hv43::RadioState::off: return "off";
    case hv43::RadioState::receiving: return bench.radio->lna() ? "rx-lna" : "rx-bypass";
    case hv43::RadioState::transmitting: return "tx";
    case hv43::RadioState::fault: return "FAULT";
    }
    return "?";
}

void print_status(const Bench& bench)
{
    const auto& cap = bench.governor->cap();
    std::printf("status board=%s probe=%d/%d radio=%s error=%s ctx=%d profile=%u frequency_hz=%" PRIu32
                " bandwidth_hz=%" PRIu32 " sf=%u cr=4/%u sync=0x%02x power_dbm=%d cap_dbm=%d cap_basis=\"%s\""
                " highest_done_dbm=%s%d tx=%" PRIu32 "/%" PRIu32 " tx_timeouts=%" PRIu32 " rx=%" PRIu32
                " rx_errors=%" PRIu32 " chip_status=0x%02x device_errors=0x%04x\n",
                bench.board == hv43::BoardIdentity::heltec_v43 ? "heltec-v4.3" : "NOT-IDENTIFIED",
                bench.probe.csd_with_vfem_off_pull_up, bench.probe.csd_with_vfem_on_pull_down,
                radio_state_text(bench), hv43::radio_error_text(bench.radio->error()), bench.radio->ctx_level(),
                static_cast<unsigned>(bench.profile->id), bench.profile->first_channel_hz,
                bench.profile->bandwidth_hz, static_cast<unsigned>(bench.profile->spreading_factor),
                static_cast<unsigned>(bench.profile->coding_rate_denominator),
                static_cast<unsigned>(bench.profile->sync_word), static_cast<int>(bench.governor->level()),
                cap.transmit_allowed ? static_cast<int>(cap.maximum_dbm) : 0,
                cap.transmit_allowed ? cap.basis : "no transmit",
                bench.governor->any_completed() ? "" : "none ",
                bench.governor->any_completed() ? static_cast<int>(bench.governor->highest_completed()) : 0,
                bench.tx_done, bench.tx_started, bench.tx_timeouts, bench.rx_frames, bench.rx_errors,
                static_cast<unsigned>(bench.radio->last_status()),
                static_cast<unsigned>(bench.radio->last_device_errors()));
}

void radio_fault(Bench& bench)
{
    std::printf("RADIO FAULT error=%s chip_status=0x%02x device_errors=0x%04x; front end off, SX1262 in reset\n",
                hv43::radio_error_text(bench.radio->error()), static_cast<unsigned>(bench.radio->last_status()),
                static_cast<unsigned>(bench.radio->last_device_errors()));
    bench.burst_left = 0;
    hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);
}

bool send_beacon(Bench& bench)
{
    link_test::Beacon beacon{bench.tag, bench.sequence + 1, bench.heard_from, bench.heard_sequence};
    const auto frame = link_test::encode(beacon);
    std::int8_t setting = 0;
    if (!bench.governor->launch_setting(setting)) {
        std::printf("tx refused: no transmit power for this board and profile\n");
        return false;
    }
    if (!bench.radio->transmit(frame.data(), frame.size(), *bench.governor)) {
        std::printf("tx refused: %s\n", hv43::radio_error_text(bench.radio->error()));
        if (bench.radio->state() == hv43::RadioState::fault) radio_fault(bench);
        return false;
    }
    ++bench.sequence;
    ++bench.tx_started;
    std::printf("tx start seq=%" PRIu32 " setting_dbm=%d bytes=%u\n", bench.sequence, static_cast<int>(setting),
                static_cast<unsigned>(frame.size()));
    return true;
}

void handle_command(Bench& bench, char* line, std::uint64_t now_ms)
{
    char* word = std::strtok(line, " \t");
    if (word == nullptr) return;
    char* argument = std::strtok(nullptr, " \t");
    if (std::strcmp(word, "help") == 0) {
        std::printf("commands: status | rx [lna] | lna on|off | power <dBm> | tx [count 1..%u] | off\n",
                    kMaximumBurst);
    } else if (std::strcmp(word, "status") == 0) {
        print_status(bench);
    } else if (std::strcmp(word, "rx") == 0) {
        const bool lna = argument != nullptr && std::strcmp(argument, "lna") == 0;
        if (bench.board != hv43::BoardIdentity::heltec_v43) {
            std::printf("rx refused: board not identified as Heltec V4.3 (probe %d/%d)\n",
                        bench.probe.csd_with_vfem_off_pull_up, bench.probe.csd_with_vfem_on_pull_down);
        } else if (bench.radio->state() != hv43::RadioState::off) {
            std::printf("rx refused: radio is %s (use off first)\n", radio_state_text(bench));
        } else if (bench.radio->start(bench.board, *bench.profile, lna)) {
            std::printf("rx on fe=%s ctx=%d chip_status=0x%02x\n", lna ? "lna" : "bypass",
                        bench.radio->ctx_level(), static_cast<unsigned>(bench.radio->last_status()));
        } else {
            std::printf("rx start failed: %s\n", hv43::radio_error_text(bench.radio->error()));
            radio_fault(bench);
        }
    } else if (std::strcmp(word, "lna") == 0 && argument != nullptr &&
               (std::strcmp(argument, "on") == 0 || std::strcmp(argument, "off") == 0)) {
        const bool lna = std::strcmp(argument, "on") == 0;
        if (bench.radio->set_lna(lna)) {
            std::printf("fe=%s ctx=%d\n", lna ? "lna" : "bypass", bench.radio->ctx_level());
        } else {
            std::printf("lna refused: %s\n", hv43::radio_error_text(bench.radio->error()));
            if (bench.radio->state() == hv43::RadioState::fault) radio_fault(bench);
        }
    } else if (std::strcmp(word, "power") == 0 && argument != nullptr) {
        char* end = nullptr;
        const long value = std::strtol(argument, &end, 10);
        if (end == argument || *end != '\0' || value < -128 || value > 127) {
            std::printf("power refused: not a whole number of dBm\n");
        } else {
            const auto result = bench.governor->request(static_cast<int>(value));
            std::printf("power %ld %s; setting_dbm=%d cap_dbm=%d\n", value, hv43::power_request_text(result),
                        static_cast<int>(bench.governor->level()),
                        static_cast<int>(bench.governor->cap().maximum_dbm));
        }
    } else if (std::strcmp(word, "tx") == 0) {
        long count = 1;
        if (argument != nullptr) {
            char* end = nullptr;
            count = std::strtol(argument, &end, 10);
            if (end == argument || *end != '\0') count = 0;
        }
        if (count < 1 || count > static_cast<long>(kMaximumBurst)) {
            std::printf("tx refused: count 1..%u\n", kMaximumBurst);
        } else if (bench.radio->state() != hv43::RadioState::receiving || bench.burst_left != 0) {
            std::printf("tx refused: radio is %s%s\n", radio_state_text(bench),
                        bench.burst_left != 0 ? " (a burst is running)" : " (use rx first)");
        } else {
            bench.burst_left = static_cast<unsigned>(count);
            bench.next_burst_ms = now_ms;
        }
    } else if (std::strcmp(word, "off") == 0) {
        bench.burst_left = 0;
        bench.radio->stop();
        hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);
        std::printf("radio off; hold faults=0x%x\n", radio_hold_faults());
    } else {
        std::printf("unknown command; type help\n");
    }
}

void handle_service(Bench& bench, const hv43::ServiceEvent& event)
{
    using Kind = hv43::ServiceEvent::Kind;
    switch (event.kind) {
    case Kind::none: return;
    case Kind::tx_done:
        bench.governor->completed(event.tx_dbm);
        ++bench.tx_done;
        std::printf("tx done seq=%" PRIu32 " setting_dbm=%d done_after_us=%" PRIu32 "\n", bench.sequence,
                    static_cast<int>(event.tx_dbm), event.tx_airtime_us);
        return;
    case Kind::tx_timeout:
        ++bench.tx_timeouts;
        bench.burst_left = 0;
        std::printf("tx TIMEOUT seq=%" PRIu32 " setting_dbm=%d; burst stopped\n", bench.sequence,
                    static_cast<int>(event.tx_dbm));
        return;
    case Kind::rx_error:
        ++bench.rx_errors;
        std::printf("rx error (crc or header)\n");
        return;
    case Kind::fault:
        radio_fault(bench);
        return;
    case Kind::rx_frame: break;
    }
    ++bench.rx_frames;
    const auto& frame = bench.radio->rx_frame();
    opentrail::radio::LinkMetadata metadata{};
    opentrail::target::heltec_v4_bench::decode_lora_packet_status(frame.packet_status, metadata);
    bench.last_rssi = metadata.rssi_dbm;
    bench.have_rssi = true;
    const int signal_rssi = -static_cast<int>(frame.packet_status[2]) / 2;
    link_test::Beacon incoming{};
    if (link_test::decode(bench.radio->rx_data(), frame.bytes, incoming)) {
        if (incoming.sender != bench.tag) {
            bench.heard_from = incoming.sender;
            bench.heard_sequence = incoming.sequence;
        }
        std::printf("rx beacon from=%08" PRIx32 " seq=%" PRIu32 " they_heard=%08" PRIx32 "/%" PRIu32
                    " rssi=%d snr_q=%d signal_rssi=%d raw=%02x %02x %02x fe=%s\n",
                    incoming.sender, incoming.sequence, incoming.heard_from, incoming.heard_sequence,
                    static_cast<int>(metadata.rssi_dbm), static_cast<int>(metadata.snr_db_quarter), signal_rssi,
                    frame.packet_status[0], frame.packet_status[1], frame.packet_status[2],
                    frame.lna ? "lna" : "bypass");
    } else {
        std::printf("rx other bytes=%u rssi=%d snr_q=%d signal_rssi=%d raw=%02x %02x %02x fe=%s\n",
                    static_cast<unsigned>(frame.bytes), static_cast<int>(metadata.rssi_dbm),
                    static_cast<int>(metadata.snr_db_quarter), signal_rssi, frame.packet_status[0],
                    frame.packet_status[1], frame.packet_status[2], frame.lna ? "lna" : "bypass");
    }
}

void show(Oled& display, const Bench& bench, const SelfCheck& check, std::uint64_t uptime_s)
{
    char power[32]{};
    char rssi[32]{};
    char up[32]{};
    std::snprintf(power, sizeof(power), "PWR %d CAP %d", static_cast<int>(bench.governor->level()),
                  static_cast<int>(bench.governor->cap().maximum_dbm));
    if (bench.have_rssi) {
        std::snprintf(rssi, sizeof(rssi), "RSSI %d RX %" PRIu32, bench.last_rssi, bench.rx_frames);
    } else {
        std::snprintf(rssi, sizeof(rssi), "RX %" PRIu32, bench.rx_frames);
    }
    std::snprintf(up, sizeof(up), "TX %" PRIu32 " UP %" PRIu64, bench.tx_done, uptime_s);
    const char* radio = "RADIO OFF";
    switch (bench.radio->state()) {
    case hv43::RadioState::off: break;
    case hv43::RadioState::receiving: radio = bench.radio->lna() ? "RX LNA" : "RX BYPASS"; break;
    case hv43::RadioState::transmitting: radio = "TX"; break;
    case hv43::RadioState::fault: radio = "RADIO FAULT"; break;
    }
    display.show({"MESHTRAIL", "V4.3 RADIO CHECK",
                  bench.board == hv43::BoardIdentity::heltec_v43 ? "BOARD V4.3" : "NOT V4.3: NO RADIO",
                  check.passed() ? radio : "SELF-CHECK FAIL", power, rssi, up, "925.1 MHZ 500K"});
}

} // namespace

extern "C" void app_main(void)
{
    // The bootloader hook already holds the radio off; apply the hold again
    // before anything else, in case another bootloader started this app.
    hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);

    static Bench bench{};
    static hv43::EspProbePort probe_port;
    bench.probe = hv43::probe_board(probe_port);
    bench.board = hv43::identify_board(bench.probe);
    bench.profile = opentrail::radio::radio_profile(kProfileId);
    const SelfCheck check = run_self_check();
    static hv43::EspRadioPort radio_port;
    const bool spi_ok = radio_port.begin();
    // The cap needs all three: the V4.3 resistor signature, a passing
    // self-check and a working SPI bus. Otherwise no receive and no transmit.
    const hv43::BoardIdentity probed = bench.board;
    if (!spi_ok || !check.passed()) bench.board = hv43::BoardIdentity::unidentified;
    static hv43::TxPowerGovernor governor{hv43::power_cap(bench.board, *bench.profile)};
    static hv43::Hv43Radio radio{radio_port};
    bench.governor = &governor;
    bench.radio = &radio;

    const esp_app_desc_t* app = esp_app_get_description();
    char elf_sha[17]{};
    esp_app_get_elf_sha256(elf_sha, sizeof(elf_sha));
    std::array<std::uint8_t, 6> mac{};
    const bool mac_ok = esp_efuse_mac_get_default(mac.data()) == ESP_OK;
    if (mac_ok) bench.tag = beacon_tag(mac);

    std::printf("%s\n", kBootLine);
    std::printf("build %s %s elf %s idf %s\n", app->project_name, app->version, elf_sha, app->idf_ver);
    if (mac_ok) {
        std::printf("unit mac %02x:%02x:%02x:%02x:%02x:%02x beacon_tag=%08" PRIx32 "\n", mac[0], mac[1], mac[2],
                    mac[3], mac[4], mac[5], bench.tag);
    }
    std::printf("board probe csd_vfem_off_pull_up=%d csd_vfem_on_pull_down=%d -> %s\n",
                bench.probe.csd_with_vfem_off_pull_up, bench.probe.csd_with_vfem_on_pull_down,
                probed == hv43::BoardIdentity::heltec_v43 ? "heltec-v4.3"
                                                          : "NOT IDENTIFIED: radio and transmit refused");
    print_radio_hold(radio_hold_faults());
    std::printf("self-check chip=%s flash=%" PRIu32 " (%s) psram=%u (%s) -> %s\n", check.chip ? "PASS" : "FAIL",
                check.flash_bytes, check.flash ? "PASS" : "FAIL", static_cast<unsigned>(check.psram_bytes),
                check.psram ? "PASS" : "FAIL", check.passed() ? "PASS" : "FAIL");
    const auto& cap = governor.cap();
    std::printf("profile bench_us915_v2 frequency_hz=%" PRIu32 " bandwidth_hz=%" PRIu32 " sf=%u cr=4/%u "
                "sync=0x%02x first_tx_dbm=%d cap_dbm=%d (%s)\n",
                bench.profile->first_channel_hz, bench.profile->bandwidth_hz,
                static_cast<unsigned>(bench.profile->spreading_factor),
                static_cast<unsigned>(bench.profile->coding_rate_denominator),
                static_cast<unsigned>(bench.profile->sync_word), hv43::kFirstTransmitDbm,
                cap.transmit_allowed ? static_cast<int>(cap.maximum_dbm) : 0,
                cap.transmit_allowed ? cap.basis : "no transmit");

    std::printf("spi %s\n", spi_ok ? "ready" : "FAIL (radio refused)");
    std::printf("radio %s\n", bench.board == hv43::BoardIdentity::heltec_v43
                                  ? "allowed on command (rx); held off now"
                                  : "REFUSED: needs the V4.3 probe, self-check PASS and SPI");

    Oled display;
    const bool display_ok = display.start();
    std::printf("display %s\n", display_ok ? "on" : "FAIL");
    std::printf("commands: status | rx [lna] | lna on|off | power <dBm> | tx [count 1..%u] | off\n", kMaximumBurst);

    std::array<char, 64> line{};
    std::size_t line_bytes = 0;
    std::uint32_t beat = 0;
    std::uint64_t next_beat_ms = 0;
    while (true) {
        const std::uint64_t now_ms = static_cast<std::uint64_t>(esp_timer_get_time()) / 1000U;
        for (int c = std::fgetc(stdin); c != EOF; c = std::fgetc(stdin)) {
            if (c == '\r' || c == '\n') {
                line[line_bytes] = '\0';
                if (line_bytes != 0) handle_command(bench, line.data(), now_ms);
                line_bytes = 0;
            } else if (line_bytes + 1 < line.size()) {
                line[line_bytes++] = static_cast<char>(c);
            }
        }
        clearerr(stdin);

        handle_service(bench, radio.service());
        if (bench.burst_left != 0 && radio.state() == hv43::RadioState::receiving && now_ms >= bench.next_burst_ms) {
            --bench.burst_left;
            bench.next_burst_ms = now_ms + kBurstSpacingMs;
            if (!send_beacon(bench)) bench.burst_left = 0;
        }

        if (now_ms >= next_beat_ms) {
            next_beat_ms = now_ms + kHeartbeatMs;
            unsigned faults = 0;
            if (radio.state() == hv43::RadioState::off || radio.state() == hv43::RadioState::fault) {
                faults = radio_hold_faults();
                if (faults != 0) {
                    std::printf("RADIO HOLD FAULT mask=0x%x, applying the hold again\n", faults);
                    print_radio_hold(faults);
                    hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);
                    faults = radio_hold_faults();
                }
            }
            const std::uint64_t uptime_s = now_ms / 1000U;
            std::printf("heartbeat n=%" PRIu32 " up_s=%" PRIu64 " radio=%s hold=%s power_dbm=%d tx=%" PRIu32
                        " rx=%" PRIu32 " stack_free_min=%u heap_free=%u\n",
                        beat++, uptime_s, radio_state_text(bench),
                        radio.state() == hv43::RadioState::receiving || radio.state() == hv43::RadioState::transmitting
                            ? "released"
                            : (faults == 0 ? "held" : "FAULT"),
                        static_cast<int>(governor.level()), bench.tx_done, bench.rx_frames,
                        static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                        static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DEFAULT)));
            show(display, bench, check, uptime_s);
        }
        vTaskDelay(1);  // one tick (10 ms at the default 100 Hz)
    }
}
