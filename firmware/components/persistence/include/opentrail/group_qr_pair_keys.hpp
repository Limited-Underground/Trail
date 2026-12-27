#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/group_roster.hpp"
#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::persistence {

enum class GroupQrPairKeyError : std::uint8_t {
    none = 0,
    missing,          // reopen only: nothing kept yet
    refused,          // another key for this pair, a full group, or a bad entry
    invalid,          // the entry does not describe one pair
    invalid_record,   // kept bytes do not parse or belong to another identity
    storage_failure,  // read, write or commit failed; the outcome may be uncertain
};

// D-179: the keys of a QR-joined group pair, kept on the board (F8 step 2d-3,
// Link Test only for writing). One fixed record per group in the group pair
// namespace, up to five peers each, bound to this board's identity and
// protected by a CRC. The same at-rest protection as the F5 pairing keys
// (plain ot_state, no flash encryption).
// - A pair's keys are written once, by the caller only after the committed
//   QR receipt reads back. Writing the same entry again is a no-op; any
//   other entry for that pair is refused by store(). replace() (D-338) lets a
//   newer committed join of the same two boards take that pair's place.
// - Stop Trust overwrites the group's record with an empty one (group
//   storage never erases). Factory reset erases the whole partition.
// - After any failed write the cache is dropped; the caller must reopen.
// - F12: each kept pair also says whether its four counter and replay lanes
//   (GroupQrPairLanes) have started: entry flag 1 = keys only, 2 = keys and
//   started lanes. The mark is set once, after the lanes start and before any
//   frame is sent, in this same record, so it is kept or lost with the keys;
//   a pair marked started whose lane records are gone is refused, never
//   restarted. Firmware older than F12 refuses a record with the mark.
// The cache holds key bytes; it is wiped on drop and destruction.
class GroupQrPairKeys {
public:
    using Key = std::array<std::uint8_t, 32>;
    static constexpr std::size_t kGroups = 4;
    static constexpr std::size_t kPeers = identity::roster::kMaximumMembers - 1;
    static constexpr std::size_t kEntryBytes = 1 + 32 + 4 + 32 + 2 * 32;
    static constexpr std::size_t kRecordBytes = 8 + identity::roster::kFingerprintBytes + 8 + kPeers * kEntryBytes + 4;
    static_assert(kEntryBytes == 133 && kRecordBytes == 717);
    static constexpr const char* kNamespace = "ot_group_pair";
    static constexpr std::array<const char*, kGroups> kKeys{"qk0", "qk1", "qk2", "qk3"};
    // #546 review: the keys of the one QR join in progress, kept before this
    // board's prepared receipt (same record format, one entry).
    static constexpr const char* kStageKey = "qks";

    struct Entry {
        identity::roster::PublicKey peer{};
        std::uint32_t epoch{0};
        identity::roster::Digest transaction{};  // the committed QR receipt's transaction
        Key transmit{}, receive{};
        // F12: the pair's lanes have started. Not part of the pair's identity:
        // storing the same keys again leaves it as kept.
        bool lanes_started{false};
    };

    GroupQrPairKeys(PersistentKvBackend& backend, const identity::roster::PublicKey& local)
        : backend_(backend), local_(local) {}
    GroupQrPairKeys(const GroupQrPairKeys&) = delete;
    GroupQrPairKeys& operator=(const GroupQrPairKeys&) = delete;
    ~GroupQrPairKeys() { drop(); }

    [[nodiscard]] GroupQrPairKeyError reopen();
    [[nodiscard]] GroupQrPairKeyError store(std::uint64_t group, const Entry&);
    // #546 review (D-338, I-427): a QR join's keys are kept in two steps, so a
    // power cut can never leave one board with the new keys and the other with
    // none or the old ones.
    // - can_take(): whether the join's keys will fit (the group's record, or a
    //   free one, and the peer's place, or a free one). Checked by stage().
    // - stage(): before this board's prepared receipt, the keys go into the
    //   stage record. Refused when they would not fit: the join aborts then,
    //   before either board can commit.
    // - promote(): after this board's committed receipt reads back (and again
    //   at every start, from the kept committed receipt), the staged keys take
    //   their place: a new pair, or (a member let back in after its board lost
    //   the group) the same peer's place with its new keys, lanes not started.
    //   Only the staged transaction is ever promoted. Idempotent.
    // - drop_staged(): the join aborted.
    [[nodiscard]] bool can_take(std::uint64_t group, const identity::roster::PublicKey& peer) const;
    [[nodiscard]] GroupQrPairKeyError stage(std::uint64_t group, const Entry&);
    [[nodiscard]] bool staged(std::uint64_t& group, Entry& out) const;
    [[nodiscard]] GroupQrPairKeyError promote(const identity::roster::Digest& transaction);
    [[nodiscard]] GroupQrPairKeyError drop_staged();
    // The kept keys of one pair, in the loaded image.
    [[nodiscard]] bool find(std::uint64_t group, const identity::roster::PublicKey& peer, Entry& out) const;
    [[nodiscard]] std::size_t count(std::uint64_t group) const;
    // F8 member messages: the kept pair at a fixed record and peer position,
    // in the loaded image. The position names that pair's counter and replay
    // records (GroupQrPairLanes); a new join with new keys rebinds them.
    [[nodiscard]] bool at(std::size_t group_slot, std::size_t peer_slot, std::uint64_t& group, Entry& out) const;
    // F12: marks the pair at that position (named by its join transaction) as
    // having started lanes. A no-op when already marked.
    [[nodiscard]] GroupQrPairKeyError mark_lanes_started(std::size_t group_slot, std::size_t peer_slot,
                                                         const identity::roster::Digest& transaction);
    // Stop Trust: every key of that group is overwritten, a staged join of
    // that group included (#546 review).
    [[nodiscard]] GroupQrPairKeyError wipe_group(std::uint64_t group);
    // I-424 (bench 2026-12-21): a board uses no pair keys of a group it no
    // longer holds. Every record of a group not in `held` is overwritten,
    // which frees its place for a new group; a staged join is not touched.
    // `dropped` counts the records freed; stops at the first failed write.
    [[nodiscard]] GroupQrPairKeyError reclaim_unheld(const std::uint64_t* held, std::size_t count,
                                                     std::size_t& dropped);
    // I-562: when every place of that group is taken, overwrites one whose peer
    // is not in `keep`: one in `first` if there is one, otherwise the first
    // place. `dropped` is 1 when a place was freed.
    [[nodiscard]] GroupQrPairKeyError free_place(std::uint64_t group, const identity::roster::PublicKey* keep,
                                                 std::size_t keep_count, const identity::roster::PublicKey* first,
                                                 std::size_t first_count, std::size_t& dropped);

    // Whether the records are held in memory (a failed read or write drops
    // them; reopen() reads them again).
    [[nodiscard]] bool loaded() const { return loaded_; }

private:
    struct Slot {
        bool used{false};
        Entry entry{};
    };
    struct Group {
        bool present{false};  // a record exists under this key (possibly empty)
        std::uint64_t id{0};
        std::array<Slot, kPeers> peers{};
    };
    using Record = std::array<std::uint8_t, kRecordBytes>;
    using Groups = std::array<Group, kGroups>;
    void encode(const Group&, Record&) const;
    [[nodiscard]] bool decode(const Record&, Group&) const;
    [[nodiscard]] GroupQrPairKeyError write(std::size_t index, const Group&);
    [[nodiscard]] GroupQrPairKeyError write_key(const char* key, const Group&);
    // The same peer's place takes newer keys (from promote() only).
    [[nodiscard]] GroupQrPairKeyError replace(std::uint64_t group, const Entry&);
    void drop();

    PersistentKvBackend& backend_;
    const identity::roster::PublicKey local_;
    Groups groups_{};
    Group staged_{};
    bool loaded_{false};
};

} // namespace opentrail::persistence
