#include "direct_trust_storage.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

#include "nvs.h"
#include "opentrail/direct_trust.hpp"

namespace opentrail::targets::heltec_v4_bench {
namespace {

using Load = companion::DirectTrustStorage::Load;
using Trust = companion::DirectTrust;

// I-373 (bench 2026-12-14): the record no longer goes as one blob. Default
// NVS is three 4 KB pages (one kept free) shared with the PHY calibration and
// the BLE bonds; one 2.4 KB blob fit once, but NVS writes a blob's new copy
// before it drops the old one, so every later write of the whole record
// failed for lack of room (the halves of the contact secret were never kept).
// Now the 16-byte header and each used 76-byte entry have a key of their own
// (`hdr`, `e00`..`e31`; an absent entry key is an empty entry), and a save
// writes only what changed: one entry, or the header and one entry. The
// header goes first, so a power cut between the two leaves a record that is
// still valid (an entry's order is never above the header's next order).
constexpr char kHeaderKey[] = "hdr";
// The single-blob record of the earlier builds: read once, then replaced.
// While it is there, a save writes every entry key first and the header key
// last, and erases the blob only after that: a power cut at any point leaves
// either the blob (no header yet) or the whole new record, never a valid
// record with entries missing. No room: the save fails and the blob stays.
constexpr char kLegacyKey[] = "record_v1";

void entry_key(std::size_t index, char (&key)[4]) {
    key[0] = 'e';
    key[1] = static_cast<char>('0' + index / 10);
    key[2] = static_cast<char>('0' + index % 10);
    key[3] = 0;
}

bool zero(const std::uint8_t* bytes, std::size_t size) {
    return std::all_of(bytes, bytes + size, [](std::uint8_t v) { return v == 0; });
}

// ESP_OK with exactly size bytes, ESP_ERR_NVS_NOT_FOUND, or another error
// (another length counts as ESP_ERR_NVS_INVALID_LENGTH).
esp_err_t read_exact(nvs_handle_t handle, const char* key, std::uint8_t* out, std::size_t size) {
    std::size_t stored = 0;
    const auto queried = nvs_get_blob(handle, key, nullptr, &stored);
    if (queried != ESP_OK) return queried;
    if (stored != size) return ESP_ERR_NVS_INVALID_LENGTH;
    return nvs_get_blob(handle, key, out, &stored);
}

class TrustStorage final : public companion::DirectTrustStorage {
public:
    Load load(std::uint8_t* out, std::size_t size) override {
        if (out == nullptr || size != Trust::kRecordBytes) return Load::failed;
        std::fill(out, out + size, std::uint8_t{0});
        nvs_handle_t handle = 0;
        const auto opened = nvs_open(kDirectTrustNvsNamespace, NVS_READONLY, &handle);
        if (opened == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        if (opened != ESP_OK) return Load::failed;
        const auto result = read(handle, out, size);
        nvs_close(handle);
        return result;
    }

    bool save(const std::uint8_t* bytes, std::size_t size) override {
        if (bytes == nullptr || size != Trust::kRecordBytes) return false;
        nvs_handle_t handle = 0;
        if (nvs_open(kDirectTrustNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        bool ok = false;
        if (legacy_present(handle) && !header_present(handle)) {
            ok = migrate(handle, bytes);
        } else {
            // The new record is already there (an earlier carry-over whose
            // blob erase failed): an ordinary save, then the blob goes.
            ok = write(handle, bytes);
            if (ok && legacy_present(handle)) ok = nvs_erase_key(handle, kLegacyKey) == ESP_OK;
        }
        ok = nvs_commit(handle) == ESP_OK && ok;
        nvs_close(handle);
        return ok;
    }

private:
    static bool header_present(nvs_handle_t handle) {
        std::size_t stored = 0;
        return nvs_get_blob(handle, kHeaderKey, nullptr, &stored) == ESP_OK;
    }

    static bool legacy_present(nvs_handle_t handle) {
        std::size_t stored = 0;
        return nvs_get_blob(handle, kLegacyKey, nullptr, &stored) == ESP_OK;
    }

    static Load read(nvs_handle_t handle, std::uint8_t* out, std::size_t size) {
        const auto header = read_exact(handle, kHeaderKey, out, Trust::kHeaderBytes);
        if (header == ESP_ERR_NVS_NOT_FOUND) {
            // An earlier build's single blob of the same layout is taken as it
            // is (the record checks it); any other is not this board's.
            const auto legacy = read_exact(handle, kLegacyKey, out, size);
            if (legacy == ESP_OK) return Load::present;
            if (legacy == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
            std::fill(out, out + size, std::uint8_t{0});
            return legacy == ESP_ERR_NVS_INVALID_LENGTH || legacy == ESP_ERR_NVS_TYPE_MISMATCH ? Load::corrupt
                                                                                               : Load::failed;
        }
        if (header == ESP_ERR_NVS_INVALID_LENGTH || header == ESP_ERR_NVS_TYPE_MISMATCH) return Load::corrupt;
        if (header != ESP_OK) return Load::failed;
        for (std::size_t i = 0; i < Trust::kTrusted; ++i) {
            char key[4];
            entry_key(i, key);
            auto* entry = out + Trust::kHeaderBytes + i * Trust::kEntryBytes;
            const auto got = read_exact(handle, key, entry, Trust::kEntryBytes);
            if (got == ESP_ERR_NVS_NOT_FOUND) continue;  // an empty entry
            if (got == ESP_ERR_NVS_INVALID_LENGTH || got == ESP_ERR_NVS_TYPE_MISMATCH) return Load::corrupt;
            if (got != ESP_OK) return Load::failed;
            // A stored all-zero entry is not one this board writes.
            if (zero(entry, Trust::kEntryBytes)) return Load::corrupt;
        }
        return Load::present;
    }

    // Writes only the keys whose bytes differ from what is stored.
    static bool put(nvs_handle_t handle, const char* key, const std::uint8_t* bytes, std::size_t size,
                    bool empty) {
        std::array<std::uint8_t, Trust::kEntryBytes> stored{};
        const auto got = read_exact(handle, key, stored.data(), size);
        if (empty) return got == ESP_ERR_NVS_NOT_FOUND || nvs_erase_key(handle, key) == ESP_OK;
        if (got == ESP_OK && std::equal(bytes, bytes + size, stored.begin())) return true;
        return nvs_set_blob(handle, key, bytes, size) == ESP_OK;
    }

    // Beside the earlier blob: entries first, the header last, then the blob
    // goes. A failure removes what this save wrote, so the blob stays whole
    // and alone (it is still the record: there is no header key).
    static bool migrate(nvs_handle_t handle, const std::uint8_t* bytes) {
        bool written[Trust::kTrusted]{};
        bool ok = true;
        for (std::size_t i = 0; ok && i < Trust::kTrusted; ++i) {
            char key[4];
            entry_key(i, key);
            const auto* entry = bytes + Trust::kHeaderBytes + i * Trust::kEntryBytes;
            if (zero(entry, Trust::kEntryBytes)) {
                ok = put(handle, key, entry, Trust::kEntryBytes, true);
                continue;
            }
            ok = put(handle, key, entry, Trust::kEntryBytes, false);
            written[i] = ok;
        }
        if (ok) ok = put(handle, kHeaderKey, bytes, Trust::kHeaderBytes, false);
        if (!ok) {
            for (std::size_t i = 0; i < Trust::kTrusted; ++i) {
                if (!written[i]) continue;
                char key[4];
                entry_key(i, key);
                (void)nvs_erase_key(handle, key);
            }
            return false;
        }
        // The new record is whole; now the blob goes (a failure here only
        // leaves it beside the new keys, which are read first).
        return nvs_erase_key(handle, kLegacyKey) == ESP_OK;
    }

    static bool write(nvs_handle_t handle, const std::uint8_t* bytes) {
        if (!put(handle, kHeaderKey, bytes, Trust::kHeaderBytes, false)) return false;
        for (std::size_t i = 0; i < Trust::kTrusted; ++i) {
            char key[4];
            entry_key(i, key);
            const auto* entry = bytes + Trust::kHeaderBytes + i * Trust::kEntryBytes;
            if (!put(handle, key, entry, Trust::kEntryBytes, zero(entry, Trust::kEntryBytes))) return false;
        }
        return true;
    }
};

}  // namespace

companion::DirectTrustStorage& direct_trust_storage() noexcept {
    static TrustStorage storage;
    return storage;
}

}  // namespace opentrail::targets::heltec_v4_bench
