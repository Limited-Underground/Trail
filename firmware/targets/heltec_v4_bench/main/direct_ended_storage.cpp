#include "direct_ended_storage.hpp"

#include "nvs.h"
#include "opentrail/direct_ended_chats.hpp"

namespace opentrail::targets::heltec_v4_bench {
namespace {

using Load = companion::DirectEndedChatsStorage::Load;

class EndedStorage final : public companion::DirectEndedChatsStorage {
public:
    Load load(std::uint8_t* out, std::size_t size) override {
        if (out == nullptr || size != companion::DirectEndedChats::kRecordBytes) return Load::failed;
        nvs_handle_t handle = 0;
        const auto opened = nvs_open(kDirectEndedNvsNamespace, NVS_READONLY, &handle);
        if (opened == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        if (opened != ESP_OK) return Load::failed;
        std::size_t stored = size;
        const auto read = nvs_get_blob(handle, kDirectEndedNvsKey, out, &stored);
        nvs_close(handle);
        if (read == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        // A blob of another length (or another type) is not one this board wrote.
        if (read == ESP_ERR_NVS_INVALID_LENGTH || read == ESP_ERR_NVS_TYPE_MISMATCH ||
            (read == ESP_OK && stored != size))
            return Load::corrupt;
        return read == ESP_OK ? Load::present : Load::failed;
    }

    bool save(const std::uint8_t* bytes, std::size_t size) override {
        if (bytes == nullptr || size != companion::DirectEndedChats::kRecordBytes) return false;
        nvs_handle_t handle = 0;
        if (nvs_open(kDirectEndedNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        // NVS keeps the previous blob until the new one is complete.
        const auto written = nvs_set_blob(handle, kDirectEndedNvsKey, bytes, size);
        const auto committed = written == ESP_OK ? nvs_commit(handle) : written;
        nvs_close(handle);
        return written == ESP_OK && committed == ESP_OK;
    }
};

}  // namespace

companion::DirectEndedChatsStorage& direct_ended_storage() noexcept {
    static EndedStorage storage;
    return storage;
}

}  // namespace opentrail::targets::heltec_v4_bench
