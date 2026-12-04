/*
 * ESP32-S3 register port for the Heltec V4.3 radio-off hold.
 *
 * Register writes only (ROM GPIO helpers and soc register macros), no driver
 * and no heap, so the same code runs in the second-stage bootloader hook
 * before bootloader init and in the application. Only the four hold pins are
 * supported; any other pin number is refused (it is never written).
 */
#ifndef HELTEC_V43_RADIO_HOLD_ESP_H
#define HELTEC_V43_RADIO_HOLD_ESP_H

#include <stdint.h>

#include "esp_rom_gpio.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/io_mux_reg.h"
#include "soc/soc.h"

#include "heltec_v43_board.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline uint32_t hv43_esp_io_mux_reg(int gpio)
{
    switch (gpio) {
    case HV43_GPIO_PA_CSD: return PERIPHS_IO_MUX_GPIO2_U;
    case HV43_GPIO_PA_CTX: return PERIPHS_IO_MUX_GPIO5_U;
    case HV43_GPIO_VFEM_CTRL: return PERIPHS_IO_MUX_GPIO7_U;
    case HV43_GPIO_LORA_RST: return PERIPHS_IO_MUX_GPIO12_U;
    default: return 0;
    }
}

static inline void hv43_esp_set_latch(void *ctx, int gpio, int level)
{
    (void)ctx;
    if (hv43_esp_io_mux_reg(gpio) == 0) return;
    REG_WRITE(level ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, 1UL << gpio);
}

static inline void hv43_esp_enable_output(void *ctx, int gpio)
{
    const uint32_t mux = hv43_esp_io_mux_reg(gpio);
    (void)ctx;
    if (mux == 0) return;
    esp_rom_gpio_pad_select_gpio((uint32_t)gpio);
    esp_rom_gpio_connect_out_signal((uint32_t)gpio, SIG_GPIO_OUT_IDX, false, false);
    /* No pad pulls on these lines (the board has its own resistors); input
     * stays enabled for the readback. */
    CLEAR_PERI_REG_MASK(mux, FUN_PU | FUN_PD);
    SET_PERI_REG_MASK(mux, FUN_IE);
    REG_WRITE(GPIO_ENABLE_W1TS_REG, 1UL << gpio);
}

static inline int hv43_esp_output_enabled(void *ctx, int gpio)
{
    (void)ctx;
    if (hv43_esp_io_mux_reg(gpio) == 0) return 0;
    return (REG_READ(GPIO_ENABLE_REG) >> gpio) & 1U;
}

static inline int hv43_esp_latch_level(void *ctx, int gpio)
{
    (void)ctx;
    if (hv43_esp_io_mux_reg(gpio) == 0) return -1;
    return (REG_READ(GPIO_OUT_REG) >> gpio) & 1U;
}

static inline int hv43_esp_pad_level(void *ctx, int gpio)
{
    (void)ctx;
    if (hv43_esp_io_mux_reg(gpio) == 0) return -1;
    return (REG_READ(GPIO_IN_REG) >> gpio) & 1U;
}

static const hv43_gpio_port HV43_ESP_GPIO_PORT HV43_MAYBE_UNUSED = {
    hv43_esp_set_latch, hv43_esp_enable_output, hv43_esp_output_enabled,
    hv43_esp_latch_level, hv43_esp_pad_level,
};

#ifdef __cplusplus
}
#endif

#endif /* HELTEC_V43_RADIO_HOLD_ESP_H */
