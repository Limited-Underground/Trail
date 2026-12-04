// MeshTrail Firmware, Heltec WiFi LoRa 32 V4.3, radio-off build-only target.
// Build-only: never upload from this project. The LoRa radio and its front
// end are held off (heltec_v43_board.h), Bluetooth and Wi-Fi are never
// started, nothing transmits. USB serial carries a boot line, a self-check and
// a heartbeat; the OLED shows the same.

#include <array>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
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
#include "opentrail/companion_device_name_codec.hpp"
#include "opentrail/oled_presentation.hpp"

namespace {

namespace companion = opentrail::companion;
namespace oled = opentrail::ui::oled_presentation;

constexpr char kBootLine[] = "MeshTrail Firmware: Heltec V4.3 radio-off build-only image. Radio held off.";
constexpr std::uint32_t kHeartbeatMs = 10'000;
constexpr std::uint8_t kOledAddress = 0x3C;
constexpr std::uint32_t kOledClockHz = 400'000;
constexpr int kVextOnLevel = 0;

struct SelfCheck {
    bool shared_code{false};
    bool radio_held{false};
    bool chip{false};
    bool flash{false};
    bool psram{false};
    std::uint32_t flash_bytes{0};
    std::size_t psram_bytes{0};
    [[nodiscard]] bool passed() const { return shared_code && radio_held && chip && flash && psram; }
};

// Runs shared MeshTrail code (the companion device-name codec, unchanged)
// once on the target, as the Wio radio-off target does.
bool shared_code_self_check()
{
    companion::DeviceNamePayload original{};
    original.kind = companion::DeviceNameKind::snapshot;
    original.revision = 1;
    constexpr char kName[] = "Heltec V4.3";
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

unsigned radio_hold_faults()
{
    return hv43_radio_hold_faults(&HV43_ESP_GPIO_PORT, nullptr);
}

SelfCheck run_self_check()
{
    SelfCheck check{};
    check.shared_code = shared_code_self_check();
    check.radio_held = radio_hold_faults() == 0;
    esp_chip_info_t chip{};
    esp_chip_info(&chip);
    check.chip = chip.model == CHIP_ESP32S3;
    check.flash = esp_flash_get_physical_size(nullptr, &check.flash_bytes) == ESP_OK &&
                  check.flash_bytes == HV43_FLASH_BYTES;
    check.psram_bytes = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
    check.psram = check.psram_bytes == HV43_PSRAM_BYTES;
    return check;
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

    void show(const SelfCheck& check, unsigned hold_faults, std::uint64_t uptime_s)
    {
        if (!ready_) return;
        std::array<std::uint8_t, oled::kWidth * oled::kHeight / 8> pixels{};
        char line[48]{};  // draw_text_row clips to one row
        oled::draw_text_row(pixels, 0, "MESHTRAIL");
        oled::draw_text_row(pixels, 1, "HELTEC V4.3 TEST");
        oled::draw_text_row(pixels, 2, hold_faults == 0 ? "RADIO OFF" : "RADIO HOLD FAULT");
        oled::draw_text_row(pixels, 3, check.passed() ? "SELF-CHECK PASS" : "SELF-CHECK FAIL");
        std::snprintf(line, sizeof(line), "FLASH %" PRIu32 "M PSRAM %uM", check.flash_bytes >> 20,
                      static_cast<unsigned>(check.psram_bytes >> 20));
        oled::draw_text_row(pixels, 4, line);
        std::snprintf(line, sizeof(line), "UP %" PRIu64 " S", uptime_s);
        oled::draw_text_row(pixels, 5, line);
        oled::draw_text_row(pixels, 7, "BUILD ONLY");
        if (esp_lcd_panel_draw_bitmap(panel_, 0, 0, oled::kWidth, oled::kHeight, pixels.data()) != ESP_OK) {
            std::printf("display: draw failed\n");
        }
    }

    [[nodiscard]] bool ready() const { return ready_; }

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

} // namespace

extern "C" void app_main(void)
{
    // The bootloader hook already holds the radio off; apply the hold again
    // before anything else, in case another bootloader started this app.
    hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);

    const SelfCheck check = run_self_check();
    const esp_app_desc_t* app = esp_app_get_description();
    char elf_sha[17]{};
    esp_app_get_elf_sha256(elf_sha, sizeof(elf_sha));
    std::array<std::uint8_t, 6> mac{};
    const bool mac_ok = esp_efuse_mac_get_default(mac.data()) == ESP_OK;

    std::printf("%s\n", kBootLine);
    std::printf("build %s %s elf %s idf %s\n", app->project_name, app->version, elf_sha, app->idf_ver);
    if (mac_ok) {
        std::printf("unit mac %02x:%02x:%02x:%02x:%02x:%02x\n", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    print_radio_hold(radio_hold_faults());
    std::printf("self-check shared_code=%s radio_held=%s chip=%s flash=%" PRIu32 " (%s) psram=%u (%s)\n",
                check.shared_code ? "PASS" : "FAIL", check.radio_held ? "PASS" : "FAIL",
                check.chip ? "PASS" : "FAIL", check.flash_bytes, check.flash ? "PASS" : "FAIL",
                static_cast<unsigned>(check.psram_bytes), check.psram ? "PASS" : "FAIL");
    std::printf("self-check %s\n", check.passed() ? "PASS" : "FAIL");

    Oled display;
    const bool display_ok = display.start();
    std::printf("display %s\n", display_ok ? "on" : "FAIL");

    std::uint32_t beat = 0;
    while (true) {
        unsigned faults = radio_hold_faults();
        if (faults != 0) {
            // Should never happen: report it, drive the hold again, read again.
            std::printf("RADIO HOLD FAULT mask=0x%x, applying the hold again\n", faults);
            print_radio_hold(faults);
            hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);
            faults = radio_hold_faults();
        }
        const std::uint64_t uptime_s = static_cast<std::uint64_t>(esp_timer_get_time()) / 1'000'000U;
        std::printf("heartbeat n=%" PRIu32 " up_s=%" PRIu64 " radio_hold=%s self_check=%s stack_free_min=%u heap_free=%u\n",
                    beat++, uptime_s, faults == 0 ? "held" : "FAULT", check.passed() ? "PASS" : "FAIL",
                    static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DEFAULT)));
        display.show(check, faults, uptime_s);
        vTaskDelay(pdMS_TO_TICKS(kHeartbeatMs));
    }
}
