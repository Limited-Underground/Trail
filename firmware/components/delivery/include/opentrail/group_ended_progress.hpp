#pragma once

// I-499 (D-231): which members' boards took an ended group's roster, kept
// across a restart of the administrator's board. It changes only the number
// the phone shows; the roster still goes again after a restart.
//
// One record in default NVS, not in ot_state: an older image refuses the whole
// ot_state partition when it finds a record it does not know, and so would lose
// its groups after going back to it. The caller serializes every call.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/configuration_store.hpp"
#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::delivery {

inline constexpr char kGroupEndedNvsPartition[] = "nvs";
inline constexpr char kGroupEndedNvsNamespace[] = "ot_grpend_v1";
inline constexpr char kGroupEndedNvsKey[] = "record_v1";

class GroupEndedProgress {
public:
    static constexpr std::size_t kGroups = 4;  // a board holds at most four
    static constexpr std::size_t kGroupBytes = 8 + 4 + 1;
    static constexpr std::size_t kCrc = 4 + kGroups * kGroupBytes;
    static constexpr std::size_t kRecordBytes = kCrc + 4;

    explicit GroupEndedProgress(persistence::PersistentKvBackend& backend) : backend_(backend) {}

    // The members (bit = position in that signed roster) whose boards took the
    // "group ended" roster of this version. 0 when none is known.
    [[nodiscard]] std::uint8_t reached(std::uint64_t group, std::uint32_t version) {
        if (group == 0 || !load()) return 0;
        for (const auto& e : groups_)
            if (e.group == group && e.version == version) return e.reached;
        return 0;
    }

    // One more member. True once stored; nothing is written when already there.
    [[nodiscard]] bool add(std::uint64_t group, std::uint32_t version, std::size_t member) {
        if (group == 0 || version == 0 || member >= 8 || !load()) return false;
        const auto bit = static_cast<std::uint8_t>(1U << member);
        if ((reached(group, version) & bit) != 0) return true;
        auto next = groups_;
        // This group's place, else a free one, else the first: a full record
        // has a group this board no longer holds.
        auto at = std::find_if(next.begin(), next.end(), [&](const Entry& e) { return e.group == group; });
        if (at == next.end()) at = std::find_if(next.begin(), next.end(), [](const Entry& e) { return e.group == 0; });
        if (at == next.end()) at = next.begin();
        if (at->group != group || at->version != version) *at = {group, version, 0};
        at->reached = static_cast<std::uint8_t>(at->reached | bit);
        return save(next);
    }

    [[nodiscard]] bool forget(std::uint64_t group) {
        if (!load()) return false;
        auto next = groups_;
        const auto at = std::find_if(next.begin(), next.end(), [&](const Entry& e) { return e.group == group; });
        if (group == 0 || at == next.end()) return true;
        *at = {};
        return save(next);
    }

private:
    struct Entry {
        std::uint64_t group{0};  // 0: free
        std::uint32_t version{0};
        std::uint8_t reached{0};
    };
    using Groups = std::array<Entry, kGroups>;
    using Record = std::array<std::uint8_t, kRecordBytes>;
    using KvError = persistence::PersistentKvBackendError;

    static void put(std::uint8_t* out, std::size_t size, std::uint64_t value) {
        for (std::size_t i = size; i > 0; --i, value >>= 8U) out[i - 1] = static_cast<std::uint8_t>(value);
    }
    static std::uint64_t get(const std::uint8_t* in, std::size_t size) {
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < size; ++i) value = (value << 8U) | in[i];
        return value;
    }
    static Record encode(const Groups& groups) {
        Record r{{'O', 'T', 'E', 1}};
        for (std::size_t i = 0; i < kGroups; ++i) {
            auto* at = r.data() + 4 + i * kGroupBytes;
            put(at, 8, groups[i].group);
            put(at + 8, 4, groups[i].version);
            at[12] = groups[i].reached;
        }
        put(r.data() + kCrc, 4, persistence::configuration_crc32({r.data(), kCrc}));
        return r;
    }
    // Read once; a failed read is tried again at the next use. A damaged record
    // loses only the count.
    bool load() {
        if (loaded_) return true;
        Record r{};
        std::size_t size = 0;
        const auto read = backend_.read_blob(kGroupEndedNvsPartition, kGroupEndedNvsNamespace, kGroupEndedNvsKey,
                                             r.data(), r.size(), size);
        if (read != KvError::none && read != KvError::not_found) return false;
        groups_ = {};
        if (read == KvError::none && size == r.size() && r[0] == 'O' && r[1] == 'T' && r[2] == 'E' && r[3] == 1 &&
            get(r.data() + kCrc, 4) == persistence::configuration_crc32({r.data(), kCrc}))
            for (std::size_t i = 0; i < kGroups; ++i) {
                const auto* at = r.data() + 4 + i * kGroupBytes;
                groups_[i] = {get(at, 8), static_cast<std::uint32_t>(get(at + 8, 4)), at[12]};
            }
        loaded_ = true;
        return true;
    }
    bool save(const Groups& next) {
        const auto r = encode(next);
        if (backend_.write_blob(kGroupEndedNvsPartition, kGroupEndedNvsNamespace, kGroupEndedNvsKey, r.data(),
                                r.size()) != KvError::none ||
            backend_.commit(kGroupEndedNvsPartition, kGroupEndedNvsNamespace) != KvError::none) {
            loaded_ = false;  // read what is there before the next use
            return false;
        }
        groups_ = next;
        return true;
    }

    persistence::PersistentKvBackend& backend_;
    Groups groups_{};
    bool loaded_{false};
};

}  // namespace opentrail::delivery
