#include "usb_update_runtime.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string_view>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "heltec_board_selection.hpp"
#include "nvs.h"
#include "opentrail/usb_update.hpp"
#include "sodium.h"

#ifndef OPENTRAIL_RELEASE_GENERATION
#error "OPENTRAIL_RELEASE_GENERATION must be defined"
#endif

namespace opentrail::target::heltec_v4_bench {
namespace {

namespace usb = opentrail::update::usb;
constexpr const char* kTag = "usb_update";
constexpr const char* kFloorNamespace = "ot_update";
constexpr const char* kFloorKey = "floor";

// The image's generation descriptor (usb_update.hpp): right after the app
// description, so an update can read it before the image is ever booted.
struct GenerationDescriptor {
    std::uint8_t bytes[usb::kGenerationDescBytes];
};
constexpr GenerationDescriptor make_descriptor() {
    GenerationDescriptor d{};
    d.bytes[0] = 'L';
    d.bytes[1] = 'U';
    d.bytes[2] = 'G';
    d.bytes[3] = 'N';
    d.bytes[4] = usb::kGenerationFormat;
    d.bytes[5] = static_cast<std::uint8_t>(kBuiltBoard);
    const auto g = static_cast<std::uint32_t>(OPENTRAIL_RELEASE_GENERATION);
    for (unsigned i = 0; i < 4; ++i) d.bytes[8 + i] = static_cast<std::uint8_t>(g >> (8 * i));
    return d;
}
extern "C" __attribute__((section(".rodata_custom_desc"), used))
const GenerationDescriptor lu_generation_descriptor = make_descriptor();

std::uint32_t read_floor() {
    nvs_handle_t handle = 0;
    std::uint32_t floor = 0;
    if (nvs_open(kFloorNamespace, NVS_READONLY, &handle) == ESP_OK) {
        (void)nvs_get_u32(handle, kFloorKey, &floor);
        nvs_close(handle);
    }
    return floor;
}

class OtaSlot final : public usb::UpdateSlotPort {
public:
    std::uint32_t capacity() override {
        const auto* p = esp_ota_get_next_update_partition(nullptr);
        return p == nullptr ? 0 : static_cast<std::uint32_t>(p->size);
    }
    bool begin(std::uint32_t size) override {
        partition_ = esp_ota_get_next_update_partition(nullptr);
        if (partition_ == nullptr || partition_ == esp_ota_get_running_partition()) return false;
        handle_ = 0;
        open_ = esp_ota_begin(partition_, size, &handle_) == ESP_OK;
        return open_;
    }
    bool write(const std::uint8_t* data, std::size_t size) override {
        return open_ && esp_ota_write(handle_, data, size) == ESP_OK;
    }
    bool finish() override {
        if (!open_) return false;
        open_ = false;
        // ESP-IDF validates the image here, and its signature
        // (CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT): it must be signed
        // with a key of the running image.
        const auto status = esp_ota_end(handle_);
        if (status != ESP_OK) ESP_LOGW(kTag, "image refused: %s", esp_err_to_name(status));
        return status == ESP_OK;
    }
    bool slot_sha256(std::uint32_t size, std::array<std::uint8_t, 32>& out) override {
        if (partition_ == nullptr || size > partition_->size) return false;
        crypto_hash_sha256_state state;
        if (crypto_hash_sha256_init(&state) != 0) return false;
        std::array<std::uint8_t, 512> chunk{};
        for (std::uint32_t offset = 0; offset < size; offset += chunk.size()) {
            const auto n = std::min<std::uint32_t>(chunk.size(), size - offset);
            if (esp_partition_read(partition_, offset, chunk.data(), n) != ESP_OK) return false;
            crypto_hash_sha256_update(&state, chunk.data(), n);
        }
        return crypto_hash_sha256_final(&state, out.data()) == 0;
    }
    bool activate() override {
        return partition_ != nullptr && esp_ota_set_boot_partition(partition_) == ESP_OK;
    }
    void abort() override {
        if (open_) (void)esp_ota_abort(handle_);
        open_ = false;
    }

private:
    const esp_partition_t* partition_{nullptr};
    esp_ota_handle_t handle_{0};
    bool open_{false};
};

class OtaTrialPort final : public usb::TrialBootPort {
public:
    bool mark_valid() override { return esp_ota_mark_app_valid_cancel_rollback() == ESP_OK; }
    bool raise_floor(std::uint32_t generation) override {
        if (generation <= read_floor()) return true;
        nvs_handle_t handle = 0;
        if (nvs_open(kFloorNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        const bool ok = nvs_set_u32(handle, kFloorKey, generation) == ESP_OK && nvs_commit(handle) == ESP_OK;
        nvs_close(handle);
        return ok;
    }
    void rollback_and_restart() override {
        ESP_LOGE(kTag, "trial image failed; returning to the previous image");
        (void)esp_ota_mark_app_invalid_rollback_and_reboot();
    }
};

OtaTrialPort g_trial_port;
std::optional<usb::TrialBoot> g_trial;

usb::BootImageState running_state() {
    esp_ota_img_states_t state{};
    const auto* running = esp_ota_get_running_partition();
    if (running != nullptr && esp_ota_get_state_partition(running, &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY) {
        return usb::BootImageState::pending_verify;
    }
    return usb::BootImageState::confirmed;
}

void reply(const usb::Reply& r) {
    char line[96];
    const auto n = usb::format_reply(r, line, sizeof line);
    std::printf("%.*s\n", static_cast<int>(n), line);
    std::fflush(stdout);
}

void reader_task(void*) {
    OtaSlot slot;
    const usb::SessionPolicy policy{static_cast<std::uint32_t>(OPENTRAIL_RELEASE_GENERATION), read_floor(),
                                    static_cast<std::uint8_t>(kBuiltBoard), 30'000};
    usb::UpdateSession session{slot, policy};
    static std::array<char, usb::kMaxLineBytes + 1> line{};
    std::size_t length = 0;
    bool overlong = false;
    static usb::Command command{};
    for (;;) {
        std::uint8_t byte = 0;
        const int got = usb_serial_jtag_read_bytes(&byte, 1, pdMS_TO_TICKS(500));
        const auto now_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        if (session.tick(now_ms)) reply({false, usb::UpdateError::timed_out, usb::CommandKind::none, 0, false});
        if (got <= 0) continue;
        if (byte == '\r') continue;
        if (byte != '\n') {
            if (length < usb::kMaxLineBytes) line[length++] = static_cast<char>(byte);
            else overlong = true;
            continue;
        }
        const std::string_view text{line.data(), length};
        const bool was_overlong = overlong;
        length = 0;
        overlong = false;
        if (was_overlong) {
            if (text.substr(0, usb::kPrefix.size()) == usb::kPrefix)
                reply({false, usb::UpdateError::malformed, usb::CommandKind::none, 0, false});
            continue;
        }
        const auto parsed = usb::parse_line(text, command);
        if (parsed == usb::ParseResult::not_update) continue;
        if (parsed == usb::ParseResult::malformed) {
            reply({false, usb::UpdateError::malformed, usb::CommandKind::none, 0, false});
            continue;
        }
        const auto result = session.handle(command, now_ms);
        reply(result);
        if (result.reboot) {
            ESP_LOGW(kTag, "update to generation %lu accepted; restarting into it on trial",
                     static_cast<unsigned long>(result.value));
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
    }
}

}  // namespace

void start_usb_update() {
    // Read the descriptor back from flash: the image carries what an update
    // will be checked against (and the read keeps the linker from dropping it).
    usb::ImageGeneration own{};
    std::array<std::uint8_t, usb::kImageHeadBytes> head{};
    const auto* running = esp_ota_get_running_partition();
    if (running == nullptr || esp_partition_read(running, 0, head.data(), head.size()) != ESP_OK ||
        !usb::parse_image_generation(head.data(), head.size(), own) ||
        own.generation != static_cast<std::uint32_t>(OPENTRAIL_RELEASE_GENERATION) ||
        own.board != static_cast<std::uint8_t>(kBuiltBoard) ||
        std::memcmp(lu_generation_descriptor.bytes, head.data() + usb::kGenerationDescOffset,
                    usb::kGenerationDescBytes) != 0) {
        ESP_LOGE(kTag, "this image's generation descriptor is missing or wrong; USB update off this boot");
        return;
    }
    const auto state = running_state();
    g_trial.emplace(g_trial_port, state, static_cast<std::uint32_t>(OPENTRAIL_RELEASE_GENERATION));
    ESP_LOGI(kTag, "generation=%lu floor=%lu board=%s trial=%u",
             static_cast<unsigned long>(OPENTRAIL_RELEASE_GENERATION), static_cast<unsigned long>(read_floor()),
             board_name(kBuiltBoard), state == usb::BootImageState::pending_verify ? 1U : 0U);
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    config.rx_buffer_size = 1024;
    if (usb_serial_jtag_driver_install(&config) != ESP_OK) {
        ESP_LOGE(kTag, "console driver unavailable; USB update off this boot");
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    if (xTaskCreatePinnedToCore(reader_task, "usb_update", 6144, nullptr, 3, nullptr, 0) != pdPASS) {
        ESP_LOGE(kTag, "reader task not started; USB update off this boot");
    }
}

void usb_update_self_check(bool passed) {
    if (g_trial) g_trial->self_check(passed);
}

void usb_update_runtime_started() {
    if (g_trial) g_trial->runtime_started();
}

void usb_update_tick(std::uint64_t uptime_ms) {
    if (!g_trial) return;
    const auto before = g_trial->outcome();
    const auto after = g_trial->tick(uptime_ms);
    if (after != before && after == usb::TrialOutcome::confirmed) {
        ESP_LOGI(kTag, "trial image confirmed; floor=%lu", static_cast<unsigned long>(read_floor()));
    } else if (after != before && after == usb::TrialOutcome::confirm_failed) {
        ESP_LOGE(kTag, "trial image could not be confirmed");
    }
}

}  // namespace opentrail::target::heltec_v4_bench
