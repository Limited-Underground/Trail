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

// Namespaces holding keys, secrets, owner and pairing records (the Heltec
// target's names). A replaced or erased value there is scrubbed from flash
// before commit() succeeds (Retention::scrub): a compaction per commit, which
// erases the old page (and the ring's next page first if a cut left it dirty).
// Other namespaces keep older values until the page next compacts, as NVS
// keeps them until its page is erased.
inline constexpr const char* kScrubbedNamespaces[] = {
    "ot_secret", "ot_owner", "ot_v1_owner", "ot_identity_v1", "ot_pair", "ot_direct", "ot_group_ipr", "ot_group_ipl",
};

[[nodiscard]] bool scrubbed_namespace(const char* namespace_name);

class JournalKvBackend final : public persistence::PersistentKvBackend {
public:
    explicit JournalKvBackend(FlashJournal& journal);
    ~JournalKvBackend() override;
    JournalKvBackend(const JournalKvBackend&) = delete;
    JournalKvBackend& operator=(const JournalKvBackend&) = delete;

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
    // Test hook: no staged key or value bytes are left in memory.
    [[nodiscard]] bool pending_clear() const;
    // Builds "partition/namespace/key"; false when a name is empty, too long or
    // uses a character other than a-z, 0-9 and '_'.
    [[nodiscard]] static bool compose_key(const char* partition_label, const char* namespace_name, const char* key,
                                          std::array<char, kMaxKeyBytes + 1>& out);

private:
    enum class Pending : std::uint8_t { none, write, erase };

    void clear_pending();

    FlashJournal& journal_;
    Pending pending_{Pending::none};
    std::array<char, kMaxKeyBytes + 1> pending_key_{};
    std::array<char, kMaxNameBytes + 1> pending_partition_{};
    std::array<char, kMaxNameBytes + 1> pending_namespace_{};
    std::array<std::uint8_t, kMaxValueBytes> pending_value_{};
    std::size_t pending_size_{0};
};

}  // namespace opentrail::wio_l1::storage
