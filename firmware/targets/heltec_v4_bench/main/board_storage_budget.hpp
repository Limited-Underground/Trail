#pragma once

#include <cstddef>

#include "opentrail/durable_group_roster.hpp"
#include "opentrail/group_join_claims.hpp"
#include "opentrail/group_kept_inbox.hpp"
#include "opentrail/group_kept_outbox.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/group_pair_records.hpp"
#include "opentrail/group_qr_pair_lanes.hpp"
#include "opentrail/group_receive_state.hpp"
#include "opentrail/group_qr_pair_keys.hpp"
#include "opentrail/group_qr_receipts.hpp"
#include "opentrail/persistent_storage.hpp"
#include "opentrail/server_direct_areas.hpp"

namespace opentrail::target::heltec_v4_bench::board_storage_budget {

[[nodiscard]] constexpr std::size_t blob_entries(std::size_t bytes) {
    return 3 + bytes / 32 + (bytes % 32 != 0);
}

inline constexpr std::size_t kLimit = 16'128;
inline constexpr std::size_t kTupleBytes = persistence::kPersistentSlotBytes;
inline constexpr std::size_t kFormatSealBytes = 64;
inline constexpr std::size_t kFormatSealEntries = blob_entries(kFormatSealBytes);
inline constexpr std::size_t kPairingAttemptSlots = 32;
inline constexpr std::size_t kPhysicalPacketSlots = 32;
inline constexpr std::size_t kD112FixedTuples = 47;
inline constexpr std::size_t kD112TuplesPerAttempt = 17;
inline constexpr std::size_t kF5JournalTuples = 20;
inline constexpr std::size_t kPacketLaneCount = 4;
inline constexpr std::size_t kPacketTuplesPerSlot =
    1 + kPacketLaneCount * persistence::kPersistentSlotCount;
inline constexpr std::size_t kD112TupleCount =
    kD112FixedTuples + kD112TuplesPerAttempt * kPairingAttemptSlots;
inline constexpr std::size_t kPairingTupleCount =
    kD112TupleCount + kF5JournalTuples + kPhysicalPacketSlots * kPacketTuplesPerSlot;
inline constexpr std::size_t kPairingEntries = kPairingTupleCount * blob_entries(kTupleBytes);

inline constexpr std::size_t kRosterEntries = persistence::GroupPairIndex::kMaximumGroups *
    blob_entries(identity::roster::DurableGroupRoster::kStorageRecordBytes);
inline constexpr std::size_t kCatalogEntries =
    blob_entries(persistence::GroupPairIndex::kMaximumSerializedBytes);
// F8 live Join: one fixed claim record (newest eight invite IDs) in its own namespace.
inline constexpr std::size_t kJoinClaimEntries = blob_entries(persistence::GroupJoinClaims::kRecordBytes);
inline constexpr std::size_t kActiveNamespaceEntries = 4;
inline constexpr std::size_t kActiveEntries = kPairingEntries + kRosterEntries + kCatalogEntries +
    kJoinClaimEntries + kActiveNamespaceEntries + kFormatSealEntries;

// Planned stores reserve capacity in the model. Only the active scopes may
// create records until the direct format is admitted.
// I-159: the group pair reserve now holds what it was planned for, the
// introduced pair records (GroupPairRecords): one record and four lanes per
// pair index slot, in two namespaces (ot_group_ipr, ot_group_ipl).
inline constexpr std::size_t kGroupPairHistoryBytes = persistence::GroupPairRecords::kRecordBytes;
inline constexpr std::size_t kGroupPairLaneBytes = persistence::GroupPairRecords::kLaneRecordBytes;
static_assert(kGroupPairHistoryBytes == 606 && kGroupPairLaneBytes == 262);
inline constexpr std::size_t kIntroducedRecordEntries =
    persistence::GroupPairIndex::kMaximumPairs * blob_entries(kGroupPairHistoryBytes);
inline constexpr std::size_t kIntroducedLaneEntries =
    persistence::GroupPairIndex::kMaximumPairs * kPacketLaneCount * blob_entries(kGroupPairLaneBytes);
inline constexpr std::size_t kGroupPairEntries =
    kIntroducedRecordEntries + kIntroducedLaneEntries + 2;  // The two namespaces.
static_assert(kIntroducedRecordEntries == 440 && kIntroducedLaneEntries == 960);

inline constexpr std::size_t kDirectConversations = 8;
inline constexpr std::size_t kDirectBlockRecords = 16;
inline constexpr std::size_t kDirectCatalogBytes =
    16 + 81 * (kDirectConversations + kDirectBlockRecords);
inline constexpr std::size_t kDirectTupleCount =
    kDirectConversations * (kD112FixedTuples + kF5JournalTuples) +
    kD112TuplesPerAttempt * kPairingAttemptSlots;
inline constexpr std::size_t kDirectEntries =
    kDirectTupleCount * blob_entries(kTupleBytes) + blob_entries(kDirectCatalogBytes) +
    1;  // Direct catalog namespace.

inline constexpr std::size_t kReceiptBytes = 168;
inline constexpr std::size_t kReceiptEntries =
    persistence::GroupPairIndex::kMaximumPairs * 2 * blob_entries(kReceiptBytes);
// F8 step 2b: the retained QR decisions (one fixed record and its namespace)
// live inside this reserve, so the planning total does not grow.
inline constexpr std::size_t kQrReceiptEntries = blob_entries(persistence::GroupQrReceipts::kRecordBytes);
static_assert(kQrReceiptEntries == 47 && kQrReceiptEntries + 1 <= kReceiptEntries);
// D-179: QR-joined pair keys, one record per group in the group pair namespace
// (ot_group_pair). I-159: counted on their own now that the introduced pair
// records fill the group pair reserve (the model counts both kinds for every
// pair slot, though a pair is only ever one of them).
// #546 review: and the stage record of the QR join in progress (+26).
inline constexpr std::size_t kQrPairKeyEntries =
    (persistence::GroupQrPairKeys::kGroups + 1) * blob_entries(persistence::GroupQrPairKeys::kRecordBytes);
static_assert(kQrPairKeyEntries == 130);
inline constexpr std::size_t kQrPairKeyNamespaceEntries = 1;
// F8 member messages.
// - The four counter and replay lanes of each QR-joined pair (ot_group_lane).
//   I-159: counted on their own too (they were modeled inside the group pair
//   reserve, which the introduced pair records now fill).
inline constexpr std::size_t kQrLaneEntries = persistence::GroupPairIndex::kMaximumPairs *
    persistence::GroupQrPairLanes::kLanes * blob_entries(persistence::GroupQrPairLanes::kRecordBytes);
static_assert(kQrLaneEntries == 880);
inline constexpr std::size_t kQrLaneNamespaceEntries = 1;
inline constexpr std::size_t kQrPairEntries = kQrPairKeyEntries + kQrPairKeyNamespaceEntries + kQrLaneEntries;
// - Each group's sender number reservation (ot_group_num) and each retained
//   sender's receive history (ot_group_rx), designed in OT-0305 step 3a and
//   counted in the model from here on.
inline constexpr std::size_t kGroupNumberEntries =
    delivery::GroupMessageNumbers::kRecords * blob_entries(delivery::GroupMessageNumbers::kRecordBytes) + 1;
inline constexpr std::size_t kGroupReceiveEntries =
    delivery::GroupReceiveState::kRetainedSenders * blob_entries(delivery::GroupReceiveState::kStorageRecordBytes) + 1;
// I-199 (D-307): 8 number records and 40 receive histories (were 4 and 20): +324.
static_assert(kGroupNumberEntries == 49 && kGroupReceiveEntries == 601);
// D-377 (I-465): 16 received texts kept until the phone collects them (ot_group_in).
inline constexpr std::size_t kGroupInboxEntries =
    delivery::GroupKeptInbox::kSlots * blob_entries(delivery::GroupKeptInbox::kRecordBytes) + 1;
static_assert(kGroupInboxEntries == 129);
// D-377 part 2: 24 sent texts kept until every recipient confirmed them (ot_group_out).
inline constexpr std::size_t kGroupOutboxEntries =
    delivery::GroupKeptOutbox::kSlots * blob_entries(delivery::GroupKeptOutbox::kRecordBytes) + 1;
static_assert(kGroupOutboxEntries == 217);
// OT-0712: the areas of direct messages between a server's board and one
// member, in every build (server_direct_areas.hpp): three namespaces.
inline constexpr std::size_t kServerDirectInboxEntries =
    delivery::kServerDirectInbox.records * blob_entries(delivery::kServerDirectInbox.record_bytes);
inline constexpr std::size_t kServerDirectOutboxEntries =
    delivery::kServerDirectOutbox.records * blob_entries(delivery::kServerDirectOutbox.record_bytes);
inline constexpr std::size_t kServerDirectStateEntries =
    delivery::kServerDirectState.records * blob_entries(delivery::kServerDirectState.record_bytes);
inline constexpr std::size_t kServerDirectEntries =
    kServerDirectInboxEntries + kServerDirectOutboxEntries + kServerDirectStateEntries + 3;
static_assert(kServerDirectEntries == 385);
inline constexpr std::size_t kMessagingEntries = kQrLaneNamespaceEntries + kGroupNumberEntries +
    kGroupReceiveEntries + kGroupInboxEntries + kGroupOutboxEntries + kServerDirectEntries;
inline constexpr std::size_t kStagingEntries = 512;
inline constexpr std::size_t kResidentEntries = kActiveEntries - kFormatSealEntries + kGroupPairEntries +
    kQrPairEntries + kDirectEntries + kMessagingEntries;
inline constexpr std::size_t kPlanningEntries = kResidentEntries + kReceiptEntries + kStagingEntries;

static_assert(kPairingTupleCount == 899 && kPairingEntries == 4'495);
// I-158: roster format 2 records (1,123 bytes) add 5 entries per group, 20 in all.
static_assert(kJoinClaimEntries == 19 && kActiveEntries == 4'727);
static_assert(kMessagingEntries == 1'382);
// I-159: introduced pair records in two namespaces (+1) and the QR pair keys
// and lanes counted on their own (+985): +986.
// #546 review: the pair key stage record: +26.
static_assert(kQrPairEntries == 1'011);
// D-377 (I-465): the kept received texts: +129. D-377 part 2: the kept sent texts: +217.
// OT-0712: the direct message areas: +385.
static_assert(kResidentEntries == 13'983 && kPlanningEntries == 14'855);
static_assert(kFormatSealEntries <= kStagingEntries && kPlanningEntries < kLimit);

// used and available are validated native partition statistics. A replacement
// adds zero net entries but may require a full new blob before the old one is
// retired. Namespace creation costs one live and available entry as well.
[[nodiscard]] constexpr bool can_write(std::size_t used, std::size_t available,
                                       std::size_t new_namespace_entries, std::size_t net_entries,
                                       std::size_t transient_entries) {
    return used < kLimit &&
           new_namespace_entries < kLimit - used &&
           net_entries < kLimit - used - new_namespace_entries &&
           new_namespace_entries <= available &&
           transient_entries <= available - new_namespace_entries;
}

}  // namespace opentrail::target::heltec_v4_bench::board_storage_budget
