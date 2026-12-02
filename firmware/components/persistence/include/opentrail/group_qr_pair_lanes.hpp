#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/group_pair_records.hpp"
#include "opentrail/group_roster.hpp"
#include "opentrail/persistent_storage.hpp"
#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::persistence {

// F8 member messages: the four Packet-v1 counter and replay lanes of one
// QR-joined group pair (data_tx, ack_tx, data_rx, ack_rx), kept on the board.
//
// The pair's keys are kept across restarts (D-179), so its counters and
// replay floors must be kept too: a transmit counter is never used twice
// under the same key, and a received counter is never accepted twice.
// - Each lane is one record in `ot_group_lane`, at the pair's fixed position
//   in GroupQrPairKeys (record g, peer p): key "q<g><p><lane>".
// - Each record is bound to this board's identity, the group, the peer and
//   the committed QR join transaction that made the keys. A record bound to
//   anything else belongs to an earlier pair at that position, whose keys are
//   gone; it reads as blank and is replaced on the first write. New keys
//   therefore always start new lanes, and old lanes never carry over.
// - A record that is unreadable, or bound correctly but damaged, fails the
//   open; nothing is ever reset silently under the same keys.
// - F12: a lane that should have a record but reads blank fails the open
//   (lost()), so a send counter never restarts at 1 and a replay floor never
//   restarts at 0 under kept keys. A lane should have a record when a later
//   lane has one (the first open starts them in order: data_tx, ack_tx,
//   data_rx, ack_rx), and every lane should once the pair's key record says
//   its lanes have started (Binding::lanes_started, GroupQrPairKeys). That
//   mark sits in the same NVS record as the keys, so the keys and the mark
//   are kept or lost together.
// - A slot whose commit marker (its last 4 bytes) was never written holds a
//   write cut between its two syncs: nothing was issued or accepted from it,
//   so it reads as erased. A lane with no committed slot reads as blank.
// - Lanes are never retired here: retiring would end the pair for good. Stop
//   Trust wipes the keys, which is what ends the pair.
// The caller owns one live instance per pair and an exclusive KV handle.
class GroupQrPairLanes final {
public:
    static constexpr const char* kNamespace = "ot_group_lane";
    static constexpr std::size_t kLanes = 4;
    static constexpr std::size_t kImageBytes = kPersistentSlotCount * kPersistentSlotBytes;
    static constexpr std::size_t kRecordBytes = 4 + identity::roster::kPublicKeyBytes + 8 +
        identity::roster::kPublicKeyBytes + identity::roster::kDigestBytes + 1 + kImageBytes + 4;
    static_assert(kImageBytes == 128 && kRecordBytes == 241);

    struct Binding {
        identity::roster::PublicKey local{}, peer{};
        std::uint64_t group{0};
        identity::roster::Digest transaction{};
        std::uint8_t group_slot{0}, peer_slot{0};
        // The pair's key record says all four lanes have started.
        bool lanes_started{false};
    };

    GroupQrPairLanes(PersistentKvBackend& backend, const Binding& binding);
    GroupQrPairLanes(const GroupQrPairLanes&) = delete;
    GroupQrPairLanes& operator=(const GroupQrPairLanes&) = delete;

    // Reads all four lanes. False on a bad binding, a read failure or a
    // damaged record; the instance is then unusable.
    [[nodiscard]] bool open();
    // True when every lane started blank: the first use of these keys.
    [[nodiscard]] bool fresh() const { return opened_ && fresh_; }
    // True when this lane started blank (no record of these keys yet). An open
    // interrupted part way leaves some lanes started and others blank.
    [[nodiscard]] bool blank(GroupPairLane lane) const {
        const auto index = static_cast<std::size_t>(lane);
        return opened_ && index < kLanes && blank_[index];
    }
    // Slot storage (outbound_counter_state, slots 0 and 1) for one lane;
    // null unless open and not faulted.
    [[nodiscard]] PersistentStorage* lane(GroupPairLane lane);
    [[nodiscard]] bool faulted() const { return faulted_; }
    // True when the open was refused because a lane that should have a
    // record reads blank under the same keys.
    [[nodiscard]] bool lost() const { return lost_; }

    using Key = std::array<char, 8>;
    [[nodiscard]] static bool key(std::uint8_t group_slot, std::uint8_t peer_slot, GroupPairLane lane, Key& out);

private:
    using Image = std::array<std::uint8_t, kImageBytes>;
    static constexpr std::uint8_t kAll = (1U << kLanes) - 1U;

    class LaneStorage final : public PersistentStorage {
    public:
        LaneStorage(GroupQrPairLanes& owner, std::size_t lane) : owner_(owner), lane_(lane) {}
        StorageReadResult read_slot(StorageDomain domain, std::size_t slot,
                                    MutableStorageByteView destination) override;
        StorageError erase_slot(StorageDomain domain, std::size_t slot) override;
        StorageError write_slot(StorageDomain domain, std::size_t slot, std::size_t offset,
                                StorageByteView source) override;
        StorageError sync_slot(StorageDomain domain, std::size_t slot) override;

    private:
        struct Working {
            std::array<std::uint8_t, kPersistentSlotBytes> bytes{};
            bool erased{false}, dirty{false};
        };
        [[nodiscard]] bool usable(StorageDomain domain, std::size_t slot) const;
        GroupQrPairLanes& owner_;
        const std::size_t lane_;
        std::array<Working, kPersistentSlotCount> working_{};
    };

    [[nodiscard]] bool valid_binding() const;
    [[nodiscard]] bool load(std::size_t lane, Image& image, bool& blank);
    [[nodiscard]] bool save(std::size_t lane, const Image& image);

    PersistentKvBackend& backend_;
    const Binding binding_;
    std::array<Image, kLanes> images_{};
    std::array<bool, kLanes> blank_{};
    std::array<LaneStorage, kLanes> lanes_;
    std::uint8_t started_{0};  // lanes with a committed record when opened, one bit each
    bool opened_{false}, fresh_{false}, faulted_{false}, lost_{false};
};

}  // namespace opentrail::persistence
