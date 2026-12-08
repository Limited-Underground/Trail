#pragma once

// ESP32-S3 ports for the Heltec V4.3 radio layer (hv43_radio.hpp).
//  - EspProbePort: the board identification probe on GPIO2 (CSD) and GPIO7
//    (Vfem enable), register writes in the style of the radio-off hold.
//  - EspRadioPort: SPI2 to the SX1262 (SCK 9, MISO 11, MOSI 10, NSS 8),
//    BUSY 13 and DIO1 14 as inputs, and the four hold pins as outputs. The
//    four outputs are only ever written through the radio-off register port,
//    which refuses any other pin.

#include <cstdint>
#include <cstring>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "soc/soc_caps.h"

#include "heltec_v43_radio_hold_esp.h"
#include "hv43_radio.hpp"

namespace opentrail::target::heltec_v43 {

static_assert(kMaxTransferBytes <= SOC_SPI_MAXIMUM_BUFFER_SIZE,
              "an SPI frame must fit the non-DMA SPI host buffer");

class EspProbePort final : public ProbePort {
public:
    void csd_input(int pull) override
    {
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

class EspRadioPort final : public RadioPort {
public:
    static constexpr int kSpiClockHz = 2'000'000;  // the SX1262 allows up to 16 MHz

    bool begin()
    {
        if (device_ != nullptr) return true;
        gpio_config_t inputs{};
        inputs.pin_bit_mask = (1ULL << HV43_GPIO_LORA_BUSY) | (1ULL << HV43_GPIO_LORA_DIO1);
        inputs.mode = GPIO_MODE_INPUT;
        inputs.pull_up_en = GPIO_PULLUP_DISABLE;
        inputs.pull_down_en = GPIO_PULLDOWN_DISABLE;
        inputs.intr_type = GPIO_INTR_DISABLE;
        if (gpio_config(&inputs) != ESP_OK) return false;

        spi_bus_config_t bus{};
        bus.mosi_io_num = HV43_GPIO_LORA_MOSI;
        bus.miso_io_num = HV43_GPIO_LORA_MISO;
        bus.sclk_io_num = HV43_GPIO_LORA_SCK;
        bus.quadwp_io_num = -1;
        bus.quadhd_io_num = -1;
        // DMA stays off: without it the host moves at most
        // SOC_SPI_MAXIMUM_BUFFER_SIZE (64) bytes per transaction whatever
        // max_transfer_sz says, and the driver splits buffer access to fit.
        bus.max_transfer_sz = static_cast<int>(kMaxTransferBytes);
        if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED) != ESP_OK) return false;
        spi_device_interface_config_t device{};
        device.mode = 0;
        device.clock_speed_hz = kSpiClockHz;
        device.spics_io_num = HV43_GPIO_LORA_NSS;
        device.queue_size = 1;
        return spi_bus_add_device(SPI2_HOST, &device, &device_) == ESP_OK;
    }

    void write_pin(int gpio, int level) override
    {
        // Only the four hold pins have a register in the hold port; any other
        // pin number is not written.
        hv43_esp_set_latch(nullptr, gpio, level);
    }

    int read_pin(int gpio) override
    {
        if (gpio != HV43_GPIO_LORA_BUSY && gpio != HV43_GPIO_LORA_DIO1) return 1;
        return gpio_get_level(static_cast<gpio_num_t>(gpio));
    }

    bool transfer(const std::uint8_t* out, std::uint8_t* in, std::size_t bytes) override
    {
        // Refused here, before the SPI driver: a frame over 64 bytes would
        // only fail inside spi_master with a log line (W-010).
        if (device_ == nullptr || bytes == 0 || bytes > kMaxTransferBytes) return false;
        std::memcpy(out_, out, bytes);
        spi_transaction_t transaction{};
        transaction.length = bytes * 8U;
        transaction.tx_buffer = out_;
        transaction.rx_buffer = in_;
        if (spi_device_polling_transmit(device_, &transaction) != ESP_OK) return false;
        std::memcpy(in, in_, bytes);
        return true;
    }

    void delay_us(std::uint32_t us) override { esp_rom_delay_us(us); }
    std::uint64_t now_us() override { return static_cast<std::uint64_t>(esp_timer_get_time()); }

private:
    spi_device_handle_t device_{nullptr};
    std::uint8_t out_[kMaxTransferBytes]{};
    std::uint8_t in_[kMaxTransferBytes]{};
};

}  // namespace opentrail::target::heltec_v43
