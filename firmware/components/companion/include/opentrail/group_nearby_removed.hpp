#pragma once
// The devices this board's admin removed from each of its groups, the last 8
// per group, so that a later request can say "You removed this device before"
// (D-400). Only removals by the admin: a member's own Leave is never told to
// this list. App task only; the caller supplies the storage.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/discovery_owner.hpp"

namespace opentrail::companion::discovery {

inline constexpr std::size_t kRemovedGroups = 4;
inline constexpr std::size_t kRemovedPerGroup = 8;
// One record per group: 'O' 'T' 'G' 'R', version 1, count, two zero bytes, the
// group ID, `count` keys (the oldest first), CRC-32 over the rest.
inline constexpr std::size_t kRemovedRecordMaxBytes = 4 + 1 + 1 + 2 + 8 + kRemovedPerGroup * sizeof(IdentityKey) + 4;
using RemovedRecord = std::array<std::uint8_t, kRemovedRecordMaxBytes>;

class RemovedDevicesStore {
public:
    enum class Load : std::uint8_t { absent, kept, failed };
    virtual ~RemovedDevicesStore() = default;
    // Record `place` (0 to kRemovedGroups - 1) and its size.
    [[nodiscard]] virtual Load load_removed(std::size_t place, RemovedRecord& out, std::size_t& size) = 0;
    // Size 0 erases the record.
    [[nodiscard]] virtual bool save_removed(std::size_t place, const RemovedRecord&, std::size_t size) = 0;
};

class RemovedDevices {
public:
    explicit RemovedDevices(RemovedDevicesStore& store) : store_(store) {}
    RemovedDevices(const RemovedDevices&) = delete;
    RemovedDevices& operator=(const RemovedDevices&) = delete;

    // The admin removed that device just now. Counts at once, also when it
    // cannot be stored yet.
    void remember(std::uint64_t group, const IdentityKey& key);
    [[nodiscard]] bool contains(std::uint64_t group, const wire::ProbeId&, const wire::Salt&, const wire::Token&) const;
    // The group with a list at `place`, 0 for none.
    [[nodiscard]] std::uint64_t group_at(std::size_t place) const { return lists_[place].group; }
    // The group ended, was forgotten or is not this board's any more.
    void forget_group(std::uint64_t group);
    // Reads what is stored, once, and writes what changed. A failure is tried
    // again after a while. True once the stored lists are read.
    bool service(std::uint64_t now_ms);

private:
    static constexpr std::uint64_t kReadRetryMs = 5000;
    static constexpr std::uint64_t kWriteRetryMs = 60000;  // storage may be full
    struct List {
        std::uint64_t group{0};
        std::uint8_t count{0};
        bool unsaved{false};
        std::array<IdentityKey, kRemovedPerGroup> keys{};  // the oldest first
    };
    struct Waiting {
        std::uint64_t group{0};
        IdentityKey key{};
    };
    void add(std::uint64_t group, const IdentityKey& key);
    [[nodiscard]] static std::size_t encode(const List&, RemovedRecord& out);
    [[nodiscard]] static bool decode(const RemovedRecord&, std::size_t size, List& out);

    RemovedDevicesStore& store_;
    std::array<List, kRemovedGroups> lists_{};
    std::array<Waiting, kRemovedPerGroup> waiting_{};  // removed before the stored lists were read
    RemovedRecord record_{};  // off the app task's stack
    bool loaded_{false};
    std::uint64_t next_ms_{0};
};

}  // namespace opentrail::companion::discovery
