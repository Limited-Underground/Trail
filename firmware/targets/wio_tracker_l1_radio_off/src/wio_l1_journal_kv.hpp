#pragma once

// The shared key/value seam (persistence::PersistentKvBackend, the one the
// Heltec target serves from ESP-IDF NVS) served from the Wio flash journal.
// A key is stored as "partition/namespace/key". write_blob() and erase_key()
// stage exactly one mutation; commit() makes it durable through the journal
// (programmed and read back) before it reports success.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/persistent_storage_kv.hpp"
#include "wio_l1_flash_journal.hpp"

namespace opentrail::wio_l1::storage {

// NVS name limits, kept so the same names fit both targets.
inline constexpr std::size_t kMaxNameBytes = 15;

class JournalKvBackend final : public persistence::PersistentKvBackend {
public:
    explicit JournalKvBackend(FlashJournal& journal);

    [[nodiscard]] persistence::PersistentKvBackendError read_blob(const char* partition_label,
                                                                  const char* namespace_name, const char* key,
                                                                  std::uint8_t* output, std::size_t capacity,
                                                                  std::size_t& actual_size) override;
    [[nodiscard]] persistence::PersistentKvBackendError write_blob(const char* partition_label,
                                                                   const char* namespace_name, const char* key,
                                                                   const std::uint8_t* data,
                                                                   std::size_t size) override;
    [[nodiscard]] persistence::PersistentKvBackendError erase_key(const char* partition_label,
                                                                  const char* namespace_name,
                                                                  const char* key) override;
    [[nodiscard]] persistence::PersistentKvBackendError commit(const char* partition_label,
                                                               const char* namespace_name) override;

    [[nodiscard]] bool pending() const { return pending_ != Pending::none; }
    // Builds "partition/namespace/key"; false when a name is empty, too long or
    // uses a character other than a-z, 0-9 and '_'.
    [[nodiscard]] static bool compose_key(const char* partition_label, const char* namespace_name, const char* key,
                                          std::array<char, kMaxKeyBytes + 1>& out);

private:
    enum class Pending : std::uint8_t { none, write, erase };

    FlashJournal& journal_;
    Pending pending_{Pending::none};
    std::array<char, kMaxKeyBytes + 1> pending_key_{};
    std::array<char, kMaxNameBytes + 1> pending_partition_{};
    std::array<char, kMaxNameBytes + 1> pending_namespace_{};
    std::array<std::uint8_t, kMaxValueBytes> pending_value_{};
    std::size_t pending_size_{0};
};

}  // namespace opentrail::wio_l1::storage
