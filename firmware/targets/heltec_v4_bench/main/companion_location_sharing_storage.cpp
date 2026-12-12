#include "companion_location_sharing_storage.hpp"

#include "nvs.h"
#include "opentrail/companion_location_owner.hpp"

namespace opentrail::targets::heltec_v4_bench {
namespace {

using Load = companion::ConfigurationLocationSharingStorage::Load;

class LocationSharingStorage final : public companion::ConfigurationLocationSharingStorage {
public:
    Load load(std::uint8_t* out, std::size_t size) noexcept override {
        if (out == nullptr || size != location::v1::kSharingRecordBytes) return Load::failed;
        nvs_handle_t handle = 0;
        const auto opened = nvs_open(kCompanionLocationSharingNvsNamespace, NVS_READONLY, &handle);
        if (opened == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        if (opened != ESP_OK) return Load::failed;
        std::size_t stored = size;
        const auto read = nvs_get_blob(handle, kCompanionLocationSharingNvsKey, out, &stored);
        nvs_close(handle);
        if (read == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        // A blob of another length (or another type) is not one this board wrote.
        if (read == ESP_ERR_NVS_INVALID_LENGTH || read == ESP_ERR_NVS_TYPE_MISMATCH ||
            (read == ESP_OK && stored != size))
            return Load::corrupt;
        return read == ESP_OK ? Load::present : Load::failed;
    }

    bool clear() noexcept override {
        nvs_handle_t handle = 0;
        if (nvs_open(kCompanionLocationSharingNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        const auto erased = nvs_erase_key(handle, kCompanionLocationSharingNvsKey);
        const auto committed = erased == ESP_OK || erased == ESP_ERR_NVS_NOT_FOUND ? nvs_commit(handle) : erased;
        nvs_close(handle);
        return committed == ESP_OK;
    }

    bool save(const std::uint8_t* bytes, std::size_t size) noexcept override {
        if (bytes == nullptr || size != location::v1::kSharingRecordBytes) return false;
        nvs_handle_t handle = 0;
        if (nvs_open(kCompanionLocationSharingNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        // NVS keeps the previous blob until the new one is complete.
        const auto written = nvs_set_blob(handle, kCompanionLocationSharingNvsKey, bytes, size);
        const auto committed = written == ESP_OK ? nvs_commit(handle) : written;
        nvs_close(handle);
        return written == ESP_OK && committed == ESP_OK;
    }
};

}  // namespace

companion::ConfigurationLocationSharingStorage& companion_location_sharing_storage() noexcept {
    static LocationSharingStorage storage;
    return storage;
}

}  // namespace opentrail::targets::heltec_v4_bench
