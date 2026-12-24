#include "heltec_board_check.hpp"

#include "driver/gpio.h"
#include "esp_rom_sys.h"
#if OPENTRAIL_BOARD_THINKNODE_G3
#include "esp_flash.h"
#include "esp_psram.h"
#endif
#include "../../heltec_v43_radio_off/board/heltec_v43_radio_hold_esp.h"

namespace opentrail::target::heltec_v4_bench {
namespace {

// V4.2 build: the same two reads as the V4.3 probe, through the GPIO driver,
// on GPIO2 (CSD) and GPIO7 (front-end supply enable) only. On a V4.2 the
// GC1109 CSD pull-down (R4) makes both reads 0: front end off throughout.
class V42ProbePort final : public heltec_v43::ProbePort {
public:
    void csd_input(int pull) override {
        (void)gpio_set_direction(GPIO_NUM_2, GPIO_MODE_INPUT);
        (void)gpio_set_pull_mode(GPIO_NUM_2, pull > 0 ? GPIO_PULLUP_ONLY : GPIO_PULLDOWN_ONLY);
    }
    int read_csd() override { return gpio_get_level(GPIO_NUM_2); }
    void set_vfem(int level) override {
        (void)gpio_set_level(GPIO_NUM_7, level);
        (void)gpio_set_direction(GPIO_NUM_7, GPIO_MODE_OUTPUT);
    }
    void delay_us(std::uint32_t us) override { esp_rom_delay_us(us); }
    void apply_hold() override {
        (void)gpio_set_level(GPIO_NUM_2, 0);
        (void)gpio_set_pull_mode(GPIO_NUM_2, GPIO_FLOATING);
        (void)gpio_set_direction(GPIO_NUM_2, GPIO_MODE_OUTPUT);
        (void)gpio_set_level(GPIO_NUM_7, 0);
        (void)gpio_set_direction(GPIO_NUM_7, GPIO_MODE_OUTPUT);
    }
};

// V4.3 build: the radio check image's probe port (heltec_v43_radio_check/
// board/hv43_radio_esp.hpp, EspProbePort), the same register writes. Kept here
// so this file needs no SPI driver: it builds in every profile.
class V43ProbePort final : public heltec_v43::ProbePort {
public:
    void csd_input(int pull) override {
        REG_WRITE(GPIO_ENABLE_W1TC_REG, 1UL << HV43_GPIO_PA_CSD);
        if (pull > 0) {
            CLEAR_PERI_REG_MASK(PERIPHS_IO_MUX_GPIO2_U, FUN_PD);
            SET_PERI_REG_MASK(PERIPHS_IO_MUX_GPIO2_U, FUN_PU | FUN_IE);
        } else {
            CLEAR_PERI_REG_MASK(PERIPHS_IO_MUX_GPIO2_U, FUN_PU);
            SET_PERI_REG_MASK(PERIPHS_IO_MUX_GPIO2_U, FUN_PD | FUN_IE);
        }
    }
    int read_csd() override { return static_cast<int>((REG_READ(GPIO_IN_REG) >> HV43_GPIO_PA_CSD) & 1U); }
    void set_vfem(int level) override { hv43_esp_set_latch(nullptr, HV43_GPIO_VFEM_CTRL, level); }
    void delay_us(std::uint32_t us) override { esp_rom_delay_us(us); }
    // The hold enables CSD as an output again and clears the pad pulls.
    void apply_hold() override { hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr); }
};

}  // namespace

void apply_board_radio_hold() {
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, nullptr);
    }
#if OPENTRAIL_BOARD_THINKNODE_G3
    // RF switch supply off until the driver turns it on for receive.
    (void)gpio_set_level(static_cast<gpio_num_t>(kG3RfSwitchSupplyGpio), 0);
    (void)gpio_set_direction(static_cast<gpio_num_t>(kG3RfSwitchSupplyGpio), GPIO_MODE_OUTPUT);
#endif
}

BoardCheck run_board_check() {
    BoardCheck check{};
#if OPENTRAIL_BOARD_THINKNODE_G3
    // No Heltec probe: GPIO2 and GPIO7 are unknown nets on the G3. A G3
    // image on a Heltec V4 (16 MB flash, 2 MB quad PSRAM) finds other sizes.
    std::uint32_t flash_bytes = 0;
    if (esp_flash_get_physical_size(nullptr, &flash_bytes) != ESP_OK) flash_bytes = 0;
    check.flash_bytes = flash_bytes;
    check.psram_bytes = static_cast<std::uint32_t>(esp_psram_get_size());
    check.g3_memory = g3_memory_matches(check.flash_bytes, check.psram_bytes);
    check.identity = heltec_v43::BoardIdentity::unidentified;
    check.radio_allowed = radio_allowed(kBuiltBoard, check.identity, check.g3_memory);
    return check;
#endif
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        V43ProbePort port;
        check.probe = heltec_v43::probe_board(port);
    } else {
        V42ProbePort port;
        check.probe = heltec_v43::probe_board(port);
    }
    check.identity = heltec_v43::identify_board(check.probe);
    check.radio_allowed = radio_allowed(kBuiltBoard, check.identity);
    return check;
}

}  // namespace opentrail::target::heltec_v4_bench
