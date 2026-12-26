#include "serial_download_mode.hpp"

#include "board_kind.hpp"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "soc/rtc_cntl_reg.h"

#if !OPENTRAIL_BOARD_THINKNODE_G3
#error "The serial download command is for the ThinkNode G3 only"
#endif

namespace opentrail::target::heltec_v4_bench {
namespace {

constexpr char kTag[] = "serial_dl";
constexpr auto kConsole = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
// Above the application (1), below Wi-Fi and Bluetooth: a main loop that never
// yields does not stop it. It sleeps until a byte arrives.
constexpr UBaseType_t kPriority = 15;

volatile bool g_requested = false;

// Runs last in esp_restart(). GPIO45 feeds the radio's RF switch, and at reset
// it also selects the flash voltage (high = 1.8 V, this flash needs 3.3 V). A
// CPU reset leaves the pin as it is, so it must be low before download mode:
// the reset that later ends download mode may read it again.
void before_restart() {
    if (g_requested) (void)gpio_set_level(static_cast<gpio_num_t>(kG3RfSwitchSupplyGpio), 0);
}

[[noreturn]] void restart_into_download_mode() {
    g_requested = true;
    // The ROM's printf takes no lock, so a task stuck in the log cannot hold it up.
    esp_rom_printf("\n%s: restarting into download mode; RESET or power off and on starts the app again\n", kTag);
    // ESP32-S3 manual, "Boot Mode Control": with this bit set, a CPU reset
    // (esp_restart) goes to Joint Download Boot, which serves UART0. Set before
    // esp_restart, so a crash on the way down ends in download mode too.
    REG_SET_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    esp_restart();
}

void reader_task(void*) {
    SerialDownloadCommand command;
    for (;;) {
        std::uint8_t byte = 0;
        if (uart_read_bytes(kConsole, &byte, 1, portMAX_DELAY) == 1 && command.push(byte)) {
            restart_into_download_mode();
        }
    }
}

bool started_after_trouble() {
    switch (esp_reset_reason()) {
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
        case ESP_RST_BROWNOUT:
        case ESP_RST_CPU_LOCKUP: return true;
        default: return false;
    }
}

}  // namespace

void start_serial_download_mode() {
    // The app is running, so no download mode is wanted any more. RESET and a
    // power cycle clear the bit in hardware; this covers every other way here.
    REG_CLR_BIT(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    if (esp_efuse_read_field_bit(ESP_EFUSE_DIS_FORCE_DOWNLOAD) ||
        esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE)) {
        ESP_LOGE(kTag, "download mode: blocked by this chip's eFuses");
        return;
    }
    // Registered first, so esp_restart() runs it last.
    if (esp_register_shutdown_handler(&before_restart) != ESP_OK ||
        uart_driver_install(kConsole, 256, 0, 0, nullptr, 0) != ESP_OK ||
        xTaskCreate(reader_task, "serial_dl", 3072, nullptr, kPriority, nullptr) != pdPASS) {
        ESP_LOGE(kTag, "download mode: no serial command this start");
        return;
    }
    ESP_LOGI(kTag, "download mode: serial command ready");
    if (started_after_trouble()) {
        ESP_LOGW(kTag, "last start ended in a crash or watchdog reset; waiting %lu ms for the serial command",
                 static_cast<unsigned long>(kSerialDownloadTroubleWaitMs));
        vTaskDelay(pdMS_TO_TICKS(kSerialDownloadTroubleWaitMs));
    }
}

}  // namespace opentrail::target::heltec_v4_bench
