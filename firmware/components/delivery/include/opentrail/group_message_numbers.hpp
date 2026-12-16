#pragma once

#include <cstdint>

#include "opentrail/group_roster.hpp"
#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::delivery {

enum class GroupMessageNumberError : std::uint8_t {
    none,
    invalid_scope,
    missing,
    capacity,
    scope_mismatch,
    invalid_record,
    storage_failure,
    exhausted,
};

struct GroupMessageNumberResult {
    GroupMessageNumberError error;
    std::uint32_t number{0};
};

// One sender and qualified group own a sequence across roster versions, rekeys
// and restarts. The caller serializes catalog operations and keeps only one
// live allocator per scope. Give each allocator an exclusive backend handle.
// The backend must replace a committed blob atomically and return committed
// bytes on read. Discard the handle after any uncertain write or commit.
class GroupMessageNumbers {
public:
    // One number per durable reservation (I-211). With batches of 32 a
    // restart skipped the rest of the batch, and the receiver reported the
    // skipped numbers as lost texts ("30 earlier messages ... didn't
    // arrive"). Texts are typed by people, so one commit per text is cheap.
    // A power cut between the commit and the send still skips one number.
    static constexpr std::uint32_t kLeaseSize = 1;
    // One record per group in ot_group_num (keys g0 to g7). I-199 (D-307): a
    // cleared group keeps its record (a rejoin continues its numbers), so the
    // board holds records for twice the four group places.
    static constexpr std::size_t kRecords = 8;
    static constexpr std::size_t kRecordBytes = 4 + identity::roster::kFingerprintBytes + 8 +
        identity::roster::kFingerprintBytes + 4 + 4;
    static_assert(kRecordBytes == 84);

    GroupMessageNumbers(persistence::PersistentKvBackend& backend,
                        const identity::roster::GroupName& group, const identity::roster::Fingerprint& sender);

    GroupMessageNumbers(const GroupMessageNumbers&) = delete;
    GroupMessageNumbers& operator=(const GroupMessageNumbers&) = delete;

    // Use during durable group creation only. Repeating initialization for an
    // existing scope preserves its high-water mark. Retain the record while
    // the same sender identity can send again under the same group name.
    [[nodiscard]] GroupMessageNumberError initialize();
    [[nodiscard]] GroupMessageNumberResult next();
    // I-199: read only. For `count` groups (the board's live groups and the
    // one about to be made), how many of them have no record for `sender` yet
    // (`missing`) and how many records are free (`free`). Records are claimed
    // on a group's first send, so Create and Join need free >= missing:
    // otherwise a live group that has not sent yet could find none left.
    [[nodiscard]] static GroupMessageNumberError census(persistence::PersistentKvBackend& backend,
                                                        const identity::roster::Fingerprint& sender,
                                                        const identity::roster::GroupName* groups, std::size_t count,
                                                        std::size_t& free, std::size_t& missing);
    // I-160: frees `sender`'s record for `group`, erased and read back absent.
    // Only for a group `sender` can never send in again under that name (it
    // ended, or this board administered it and cleared it): a rejoin must
    // continue its numbers (I-199). No record is not an error.
    [[nodiscard]] static GroupMessageNumberError forget(persistence::PersistentKvBackend& backend,
                                                        const identity::roster::Fingerprint& sender,
                                                        const identity::roster::GroupName& group);

private:
    [[nodiscard]] GroupMessageNumberError locate(const char*& key, std::uint32_t& through);
    [[nodiscard]] GroupMessageNumberError save(const char* key, std::uint32_t through);

    persistence::PersistentKvBackend& backend_;
    const identity::roster::GroupName group_;
    const identity::roster::Fingerprint sender_;
    std::uint32_t next_{0};
    std::uint32_t lease_end_{0};
    bool faulted_{false};
};

}  // namespace opentrail::delivery
