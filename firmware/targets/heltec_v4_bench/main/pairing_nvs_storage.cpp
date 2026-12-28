#include "pairing_nvs_storage.hpp"
#include "direct_nvs_storage.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs_flash.h"
#include "production_storage_policy.hpp"
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif
#include "opentrail/durable_group_roster.hpp"
#include "opentrail/f12_cut_point.hpp"
#include "opentrail/group_join_claims.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/group_pair_records.hpp"
#include "opentrail/group_qr_pair_lanes.hpp"
#include "opentrail/group_receive_state.hpp"
#include "opentrail/group_qr_pair_keys.hpp"
#include "opentrail/group_qr_receipts.hpp"
#include "opentrail/group_kept_inbox.hpp"
#include "opentrail/group_kept_outbox.hpp"
#include "opentrail/server_direct_areas.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr std::size_t kPairingScope = 0, kRosterScope = 1, kCatalogScope = 2, kJoinScope = 3;
constexpr std::size_t kQrReceiptScope = 4, kQrPairKeyScope = 5, kDirectScope = 6;
constexpr std::size_t kQrLaneScope = 7, kNumberScope = 8, kReceiveScope = 9;
// I-159: introduced pair records and their lanes.
constexpr std::size_t kPairRecordScope = 10, kPairLaneScope = 11;
// D-377 (I-465): received group texts kept until the phone collects them.
constexpr std::size_t kInboxScope = 12;
// D-377 part 2: sent group texts kept until every recipient confirmed them.
constexpr std::size_t kOutboxScope = 13;
// OT-0712: direct messages with a server; the order of kServerDirectAreas.
constexpr std::size_t kServerDirectScope = 14, kServerDirectScopes = 3;
constexpr std::size_t kScopeCount = kServerDirectScope + kServerDirectScopes;
constexpr auto& kPartition = PairingNvsStorage::kPartition;
using Catalog = persistence::GroupPairIndex;
using Roster = identity::roster::DurableGroupRoster;
using JoinClaims = persistence::GroupJoinClaims;
using QrReceipts = persistence::GroupQrReceipts;
using QrPairKeys = persistence::GroupQrPairKeys;
using QrLanes = persistence::GroupQrPairLanes;
using Numbers = delivery::GroupMessageNumbers;
using Receive = delivery::GroupReceiveState;
using PairRecords = persistence::GroupPairRecords;

namespace budget = board_storage_budget;
static_assert(Catalog::kMaximumGroups <= 10);
static_assert(Roster::kStorageRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(Catalog::kMaximumSerializedBytes <= 2048);
static_assert(JoinClaims::kRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(QrReceipts::kRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(QrPairKeys::kRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(QrLanes::kRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(Numbers::kRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(Receive::kStorageRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(PairRecords::kRecordBytes <= Catalog::kMaximumSerializedBytes);
static_assert(static_cast<unsigned>(PairingNvsStorage::Domain::outbound_counter_state) ==
              pairing_key::kPacketLaneDomain);

constexpr char kSealKey[] = "f0000000017d0s0";
constexpr std::array<std::uint8_t, budget::kFormatSealBytes> kSeal{'O', 'T', 'S', '1'};
static_assert(pairing_key::slot(kSealKey, PairingNvsStorage::kCapacity) <
              pairing_key::table_size(PairingNvsStorage::kCapacity));

struct Scope {
    const char* name;
    std::size_t record_bytes;
    std::size_t budget;
};
constexpr std::array<Scope, kScopeCount> kScopes{{
    {PairingNvsStorage::kNamespace, persistence::kPersistentSlotBytes,
        budget::kPairingEntries + budget::kFormatSealEntries},
    {"ot_group_rost", Roster::kStorageRecordBytes, budget::kRosterEntries},
    {"ot_group_idx", Catalog::kMaximumSerializedBytes, budget::kCatalogEntries},
    {JoinClaims::kNamespace, JoinClaims::kRecordBytes, budget::kJoinClaimEntries},
    // F8 QR join decisions, inside the D-163 receipt reserve.
    {QrReceipts::kNamespace, QrReceipts::kRecordBytes, budget::kQrReceiptEntries},
    // D-179 QR-joined pair keys, inside the group pair reserve.
    {QrPairKeys::kNamespace, QrPairKeys::kRecordBytes, budget::kQrPairKeyEntries},
    {DirectNvsStorage::kNamespace, 0, budget::kDirectEntries - 1},
    // F8 member messages.
    {QrLanes::kNamespace, QrLanes::kRecordBytes, budget::kQrLaneEntries},
    {"ot_group_num", Numbers::kRecordBytes, budget::kGroupNumberEntries - 1},
    {"ot_group_rx", Receive::kStorageRecordBytes, budget::kGroupReceiveEntries - 1},
    // I-159 introduced pairs, the group pair reserve.
    {persistence::kGroupPairRecordsNamespace, PairRecords::kRecordBytes, budget::kIntroducedRecordEntries},
    {persistence::kGroupPairLanesNamespace, PairRecords::kLaneRecordBytes, budget::kIntroducedLaneEntries},
    {delivery::GroupKeptInbox::kNamespace, delivery::GroupKeptInbox::kRecordBytes, budget::kGroupInboxEntries - 1},
    {delivery::GroupKeptOutbox::kNamespace, delivery::GroupKeptOutbox::kRecordBytes, budget::kGroupOutboxEntries - 1},
    {delivery::kServerDirectInbox.name, delivery::kServerDirectInbox.record_bytes, budget::kServerDirectInboxEntries},
    {delivery::kServerDirectOutbox.name, delivery::kServerDirectOutbox.record_bytes,
        budget::kServerDirectOutboxEntries},
    {delivery::kServerDirectState.name, delivery::kServerDirectState.record_bytes, budget::kServerDirectStateEntries},
}};

// A roster record written by an image before I-158 (OTR1) is smaller. It is
// admitted and read so DurableGroupRoster can expand it; writes use the new size.
constexpr bool admitted_size(std::size_t scope, std::size_t size) {
    return size == kScopes[scope].record_bytes ||
           (scope == kRosterScope && size == Roster::kLegacyStorageRecordBytes);
}

// The existing storage lock protects this registry, the partition mount, and
// each namespace handle. The pairing pointer covers construction through
// retirement, including the interval before register_pairing_storage().
PairingNvsStorage* g_pairing_owner = nullptr;
bool g_pairing_registered = false;
// Group owners: roster, catalog, join claims, QR join decisions and pair keys.
// Indexed by scope; the pairing and direct scopes stay empty.
std::array<GroupNvsStorage*, kScopeCount> g_group_owners{};
DirectNvsStorage* g_direct_owner = nullptr;
std::array<bool, kScopeCount> g_namespaces{};
// Roster keys g0 to g3, then the catalog, the join claims, the QR receipts,
// the pair key records qk0 to qk3, the QR pair lanes q<g><p><lane>, the
// sender numbers g0 to g7, the receive histories r00 to r39, and (I-159)
// the introduced pair records p00 to p19 and their lanes p00l0 to p19l3.
constexpr std::size_t kQrLaneKeys = QrPairKeys::kGroups * QrPairKeys::kPeers * QrLanes::kLanes;
constexpr std::size_t kLaneKeyBase = Catalog::kMaximumGroups + 3 + QrPairKeys::kGroups;
constexpr std::size_t kNumberKeyBase = kLaneKeyBase + kQrLaneKeys;
constexpr std::size_t kReceiveKeyBase = kNumberKeyBase + Numbers::kRecords;
constexpr std::size_t kPairRecordKeyBase = kReceiveKeyBase + Receive::kRetainedSenders;
constexpr std::size_t kPairLaneKeyBase = kPairRecordKeyBase + Catalog::kMaximumPairs;
// #546 review: the QR pair keys' stage record (qks), last.
constexpr std::size_t kStagedPairKeyIndex = kPairLaneKeyBase + Catalog::kMaximumPairs * QrLanes::kLanes;
// D-377 (I-465): the kept received texts i00 to i15, after the stage record.
constexpr std::size_t kInboxKeyBase = kStagedPairKeyIndex + 1;
// D-377 part 2: the kept sent texts o00 to o23, after them.
constexpr std::size_t kOutboxKeyBase = kInboxKeyBase + delivery::GroupKeptInbox::kSlots;
// OT-0712: the direct message records, area after area, last.
constexpr std::size_t kServerDirectKeyBase = kOutboxKeyBase + delivery::GroupKeptOutbox::kSlots;
constexpr std::size_t kGroupKeys = kServerDirectKeyBase + delivery::kServerDirectInbox.records +
    delivery::kServerDirectOutbox.records + delivery::kServerDirectState.records;
static_assert(sizeof(delivery::kServerDirectAreas) / sizeof(delivery::kServerDirectAreas[0]) == kServerDirectScopes);
// I-199: 8 sender number records and 40 receive histories (were 4 and 20).
static_assert(kQrLaneKeys == 80 && kGroupKeys == 333);
std::array<bool, kGroupKeys> g_group_records{};
std::size_t g_mount_users = 0;
bool g_reset_retired = false;
bool g_unmount_uncertain = false;
bool g_media_uncertain = false;
bool g_sealed = false;
std::size_t g_pairing_tuples = 0;
std::size_t g_d112_tuples = 0;
constexpr unsigned kLegacyLaneFirst = static_cast<unsigned>(PairingNvsStorage::Store::packet_data_tx);
constexpr unsigned kLaneCount = 4;
std::optional<PairingNvsEntryUsage> g_entry_usage;

constexpr unsigned kDirectStoreCount = 18;
constexpr unsigned kDirectCoordinates = kDirectStoreCount * pairing_key::kDomains * pairing_key::kSlots;
constexpr unsigned kDirectAttemptSlots = budget::kPairingAttemptSlots;
static_assert(kDirectAttemptSlots <= 0xff && DirectNvsStorage::kScopeCount <= 0xf);

struct DirectKey {
    unsigned scope, physical, generation, store, domain, slot;

    bool valid() const {
        if (scope >= DirectNvsStorage::kScopeCount || physical > kDirectAttemptSlots ||
            generation > kDirectAttemptSlots || domain >= pairing_key::kDomains ||
            slot >= pairing_key::kSlots || (physical == 0) != (generation == 0)) return false;
        if (generation) return store < 5 || store == 11;
        // Generation 0 holds the live D-112 records of the conversation's
        // pairing, its completion record (11) included, within the fixed cap.
        return store < 7 || (store >= 8 && store <= 11) || journal();
    }

    bool journal() const { return store == 12 || store == 17; }
    std::size_t index() const { return (store * pairing_key::kDomains + domain) * pairing_key::kSlots + slot; }

    bool format(pairing_key::Key& key) const {
        return valid() && std::snprintf(key, sizeof(key), "d%x%02x%02x%02x%x%x",
            scope, physical, generation, store, domain, slot) == 10;
    }

    static std::optional<DirectKey> parse(const char* key) {
        if (std::strlen(key) != 10 || key[0] != 'd') return std::nullopt;
        unsigned hex[9]{};
        for (std::size_t i = 0; i < 9; ++i) {
            const auto digit = pairing_key::hex_digit(key[i + 1]);
            if (digit < 0) return std::nullopt;
            hex[i] = static_cast<unsigned>(digit);
        }
        const DirectKey parsed{hex[0], hex[1] * 16 + hex[2], hex[3] * 16 + hex[4],
                               hex[5] * 16 + hex[6], hex[7], hex[8]};
        return parsed.valid() ? std::optional{parsed} : std::nullopt;
    }
};

using DirectCoordinates = std::bitset<kDirectCoordinates>;
struct DirectFixed {
    DirectCoordinates known;
    std::size_t d112{};
};
struct DirectAttempt {
    DirectCoordinates known;
    unsigned scope{}, generation{};
};

std::array<DirectFixed, DirectNvsStorage::kScopeCount> g_direct_fixed{};
std::array<DirectAttempt, kDirectAttemptSlots> g_direct_attempts{};
bool g_direct_catalog = false;
// I-255: the direct namespace's NVS entries. nvs_get_used_entry_count reads
// every item header of the 1 MiB partition from flash, and each durable write
// checked the budget with it twice (76 scans per direct-chat commit, slower as
// the partition fills; part of the 2026-12-09 main-task stalls).
// One scan sets this count; each later write under the storage lock adds the
// exact change of the partition's used entries (RAM counters), which only that
// write can cause. Cleared on unmount, a fault and each attempt's recount.
std::optional<std::size_t> g_direct_entries;
std::uint32_t g_direct_scans = 0;
std::uint64_t g_direct_scan_us = 0;
// I-418 (bench 2026-12-17 PM): the same for the pairing namespace. Each
// pairing attempt made about 200 budget checks, each a full scan (about
// 11.7 ms, 2.3 s per attempt). One scan sets this count; each own mutation
// (pairing_mutation) adds the partition's used-entry change around exactly
// that call. Each attempt's end compares it with a fresh scan
// (audit_pairing_entries); a difference fails closed.
std::optional<std::size_t> g_pairing_entries;
std::uint32_t g_pairing_scans = 0;

// A physical attempt is shared across all scopes, while each D-112 ledger
// numbers its own generations. The key pins both values on retained media.
unsigned direct_attempt_slot(unsigned scope, unsigned generation) {
    for (unsigned i = 0; i < g_direct_attempts.size(); ++i) {
        const auto& attempt = g_direct_attempts[i];
        if (attempt.generation == generation && attempt.scope == scope) return i + 1;
    }
    return 0;
}

unsigned direct_free_attempt() {
    for (unsigned i = 0; i < g_direct_attempts.size(); ++i)
        if (!g_direct_attempts[i].generation) return i + 1;
    return 0;
}

bool direct_tuple_known(const DirectKey& key) {
    return key.generation ? g_direct_attempts[key.physical - 1].known[key.index()]
                          : g_direct_fixed[key.scope].known[key.index()];
}

bool direct_admits_tuple(const DirectKey& key) {
    if (key.generation) {
        const auto& attempt = g_direct_attempts[key.physical - 1];
        return (!attempt.generation || (attempt.scope == key.scope && attempt.generation == key.generation)) &&
               attempt.known.count() < budget::kD112TuplesPerAttempt &&
               (direct_attempt_slot(key.scope, key.generation) == 0 ||
                direct_attempt_slot(key.scope, key.generation) == key.physical);
    }
    return key.journal() || g_direct_fixed[key.scope].d112 < budget::kD112FixedTuples;
}

void direct_record_tuple(const DirectKey& key, bool present) {
    if (key.generation) {
        auto& attempt = g_direct_attempts[key.physical - 1];
        attempt.known.set(key.index(), present);
        attempt.scope = key.scope;
        attempt.generation = attempt.known.any() ? key.generation : 0;
        return;
    }
    auto& fixed = g_direct_fixed[key.scope];
    fixed.known.set(key.index(), present);
    if (!key.journal()) {
        if (present) ++fixed.d112;
        else --fixed.d112;
    }
}

bool direct_inventory_entry(const char* key, std::size_t bytes) {
    if (std::strcmp(key, DirectNvsStorage::kCatalogKey) == 0) {
        if (g_direct_catalog || bytes != DirectNvsStorage::kCatalogBytes) return false;
        g_direct_catalog = true;
        return true;
    }
    const auto tuple = DirectKey::parse(key);
    if (!tuple || bytes != budget::kTupleBytes || direct_tuple_known(*tuple) || !direct_admits_tuple(*tuple))
        return false;
    direct_record_tuple(*tuple, true);
    return true;
}

std::optional<DirectKey> direct_key(unsigned scope, std::uint64_t generation, unsigned store,
                                   DirectNvsStorage::Domain domain, std::size_t slot,
                                   bool allocate = false) {
    if (generation > kDirectAttemptSlots || slot >= pairing_key::kSlots) return std::nullopt;
    const auto logical = static_cast<unsigned>(generation);
    auto physical = logical ? direct_attempt_slot(scope, logical) : 0;
    if (logical && !physical) physical = allocate ? direct_free_attempt() : 1;
    const DirectKey key{scope, physical, logical, store, static_cast<unsigned>(domain), static_cast<unsigned>(slot)};
    return key.valid() ? std::optional{key} : std::nullopt;
}

void wipe_direct_bytes(volatile std::uint8_t* data, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) data[i] = 0;
}

bool direct_catalog_address(const char* partition_label, const char* namespace_name) {
    return partition_label != nullptr && namespace_name != nullptr &&
           std::strcmp(partition_label, kPartition) == 0 &&
           std::strcmp(namespace_name, DirectNvsStorage::kNamespace) == 0;
}

// One recursive lock serializes every storage operation with retire() and the
// factory-reset hook, which may run on another task (review R2A-6): reset waits
// for an in-flight write, and every later write fails.
SemaphoreHandle_t storage_lock() {
    static StaticSemaphore_t buffer;
    static SemaphoreHandle_t handle = xSemaphoreCreateRecursiveMutexStatic(&buffer);
    return handle;
}
struct Guard {
    Guard() { xSemaphoreTakeRecursive(storage_lock(), portMAX_DELAY); }
    ~Guard() { xSemaphoreGiveRecursive(storage_lock()); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
};

const esp_partition_t* partition() {
    const auto* p = esp_partition_find_first(static_cast<esp_partition_type_t>(0x40),
                                             static_cast<esp_partition_subtype_t>(0x00), kPartition);
    if (p == nullptr || std::strcmp(p->label, kPartition) != 0 ||
        p->address != PairingNvsStorage::kPartitionAddress || p->size != PairingNvsStorage::kPartitionBytes ||
        p->encrypted || p->readonly) {
        return nullptr;
    }
    return p;
}

std::size_t scope_named(const char* name) {
    if (name != nullptr) {
        for (std::size_t i = 0; i < kScopes.size(); ++i)
            if (std::strcmp(name, kScopes[i].name) == 0) return i;
    }
    return kScopeCount;
}

bool pairing_key_valid(const pairing_key::Key& key) {
    return pairing_key::slot(key, PairingNvsStorage::kCapacity) < pairing_key::table_size(PairingNvsStorage::kCapacity);
}

// The group stores a Forget or Clear may erase one record of (I-199, I-160).
constexpr bool erasable(std::size_t scope) {
    return scope == kRosterScope || scope == kNumberScope || scope == kReceiveScope || scope == kInboxScope ||
           scope == kOutboxScope || scope >= kServerDirectScope;
}

std::size_t group_record_slot(std::size_t scope, const char* key) {
    if (key == nullptr) return kGroupKeys;
    if (scope == kCatalogScope)
        return std::strcmp(key, "catalog") == 0 ? Catalog::kMaximumGroups : kGroupKeys;
    if (scope == kJoinScope)
        return std::strcmp(key, JoinClaims::kKey) == 0 ? Catalog::kMaximumGroups + 1 : kGroupKeys;
    if (scope == kQrReceiptScope)
        return std::strcmp(key, QrReceipts::kKey) == 0 ? Catalog::kMaximumGroups + 2 : kGroupKeys;
    if (scope == kQrPairKeyScope) {
        for (std::size_t i = 0; i < QrPairKeys::kGroups; ++i)
            if (std::strcmp(key, QrPairKeys::kKeys[i]) == 0) return Catalog::kMaximumGroups + 3 + i;
        return std::strcmp(key, QrPairKeys::kStageKey) == 0 ? kStagedPairKeyIndex : kGroupKeys;
    }
    if (scope == kQrLaneScope) {
        // q<g><p><lane>: exactly one digit each, inside the kept pair positions.
        if (key[0] != 'q' || std::strlen(key) != 4) return kGroupKeys;
        const auto g = static_cast<unsigned>(key[1] - '0'), p = static_cast<unsigned>(key[2] - '0'),
                   l = static_cast<unsigned>(key[3] - '0');
        if (g >= QrPairKeys::kGroups || p >= QrPairKeys::kPeers || l >= QrLanes::kLanes) return kGroupKeys;
        return kLaneKeyBase + (g * QrPairKeys::kPeers + p) * QrLanes::kLanes + l;
    }
    if (scope == kNumberScope) {
        if (key[0] != 'g' || std::strlen(key) != 2) return kGroupKeys;
        const auto n = static_cast<unsigned>(key[1] - '0');
        return n < Numbers::kRecords ? kNumberKeyBase + n : kGroupKeys;
    }
    if (scope == kReceiveScope) {
        if (key[0] != 'r' || std::strlen(key) != 3) return kGroupKeys;
        const auto tens = static_cast<unsigned>(key[1] - '0'), ones = static_cast<unsigned>(key[2] - '0');
        if (tens > 9 || ones > 9) return kGroupKeys;
        const auto n = tens * 10 + ones;
        return n < Receive::kRetainedSenders ? kReceiveKeyBase + n : kGroupKeys;
    }
    if (scope == kInboxScope) {
        if (key[0] != 'i' || std::strlen(key) != 3) return kGroupKeys;
        const auto tens = static_cast<unsigned>(key[1] - '0'), ones = static_cast<unsigned>(key[2] - '0');
        if (tens > 9 || ones > 9) return kGroupKeys;
        const auto n = tens * 10 + ones;
        return n < delivery::GroupKeptInbox::kSlots ? kInboxKeyBase + n : kGroupKeys;
    }
    if (scope == kOutboxScope) {
        if (key[0] != 'o' || std::strlen(key) != 3) return kGroupKeys;
        const auto tens = static_cast<unsigned>(key[1] - '0'), ones = static_cast<unsigned>(key[2] - '0');
        if (tens > 9 || ones > 9) return kGroupKeys;
        const auto n = tens * 10 + ones;
        return n < delivery::GroupKeptOutbox::kSlots ? kOutboxKeyBase + n : kGroupKeys;
    }
    if (scope >= kServerDirectScope && scope < kScopeCount) {
        auto base = kServerDirectKeyBase;
        for (auto before = kServerDirectScope; before < scope; ++before)
            base += delivery::kServerDirectAreas[before - kServerDirectScope]->records;
        const auto& area = *delivery::kServerDirectAreas[scope - kServerDirectScope];
        const auto index = delivery::server_direct_key_index(area, key);
        return index < area.records ? base + index : kGroupKeys;
    }
    if (scope == kPairRecordScope || scope == kPairLaneScope) {
        // p<two digits> (GroupPairIndex slot), and l<lane> for a lane.
        const auto length = std::strlen(key);
        if (key[0] != 'p' || length != (scope == kPairRecordScope ? 3U : 5U)) return kGroupKeys;
        const auto tens = static_cast<unsigned>(key[1] - '0'), ones = static_cast<unsigned>(key[2] - '0');
        if (tens > 9 || ones > 9) return kGroupKeys;
        const auto pair = tens * 10 + ones;
        if (pair >= Catalog::kMaximumPairs) return kGroupKeys;
        if (scope == kPairRecordScope) return kPairRecordKeyBase + pair;
        const auto lane = static_cast<unsigned>(key[4] - '0');
        if (key[3] != 'l' || lane >= QrLanes::kLanes) return kGroupKeys;
        return kPairLaneKeyBase + pair * QrLanes::kLanes + lane;
    }
    if (scope == kRosterScope && key[0] == 'g' && key[1] >= '0' &&
        key[1] < '0' + static_cast<int>(Catalog::kMaximumGroups) && key[2] == '\0')
        return static_cast<std::size_t>(key[1] - '0');
    return kGroupKeys;
}

bool partition_stats(nvs_stats_t& stats) {
    return nvs_get_stats(kPartition, &stats) == ESP_OK &&
           stats.total_entries == PairingNvsStorage::kTotalEntries &&
           stats.used_entries < budget::kLimit &&
           stats.namespace_count == static_cast<std::size_t>(std::count(g_namespaces.begin(), g_namespaces.end(), true));
}

// I-418: one NVS mutation of the pairing namespace (a set or an erase). The
// kept count moves by the change of the partition's used entries around this
// call alone. Only this file writes `ot_state` (the authorization store has
// its own partition, contacts, location choices and Bluetooth bonds are in
// default NVS; a factory reset erases it only after the storages retire), and
// every one of its writers (Pairing, Group and Direct NvsStorage) holds the
// recursive storage lock (Guard) for each write, as this does: no other write
// can fall between the two readings. If either reading fails, or the change
// cannot be the namespace's, the count is dropped and the next check scans.
template <class Mutation>
esp_err_t pairing_mutation(Mutation mutation) {
    Guard guard;
    nvs_stats_t before{};
    const bool measured = g_pairing_entries && nvs_get_stats(kPartition, &before) == ESP_OK;
    const auto status = mutation();
    nvs_stats_t after{};
    if (!measured || nvs_get_stats(kPartition, &after) != ESP_OK) {
        g_pairing_entries.reset();
        return status;
    }
    const auto grown = after.used_entries >= before.used_entries;
    const auto change = grown ? after.used_entries - before.used_entries : before.used_entries - after.used_entries;
    if (!grown && change > *g_pairing_entries) g_pairing_entries.reset();
    else g_pairing_entries = grown ? *g_pairing_entries + change : *g_pairing_entries - change;
    return status;
}

bool within_budget(std::size_t scope, nvs_handle_t handle, const nvs_stats_t& stats) {
    std::size_t own = 0;
    if (scope == kPairingScope && handle != 0) {
        if (g_media_uncertain) g_pairing_entries.reset();
        if (!g_pairing_entries) {
            ++g_pairing_scans;
            if (nvs_get_used_entry_count(handle, &own) != ESP_OK) return false;
            g_pairing_entries = own;
        }
        own = *g_pairing_entries;
    } else if (scope == kDirectScope) {
        if (g_media_uncertain) g_direct_entries.reset();
        if (!g_direct_entries) {
            const auto started_us = esp_timer_get_time();
            ++g_direct_scans;
            if (handle != 0 && nvs_get_used_entry_count(handle, &own) != ESP_OK) return false;
            g_direct_scan_us += static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
            g_direct_entries = own;
        }
        own = *g_direct_entries;
    } else if (handle != 0 && nvs_get_used_entry_count(handle, &own) != ESP_OK) {
        return false;
    }
    return own <= kScopes[scope].budget && own <= stats.used_entries;
}

struct ReadOnlyHandles {
    std::array<nvs_handle_t, kScopeCount> values{};
    ~ReadOnlyHandles() {
        for (const auto handle : values) if (handle != 0) nvs_close(handle);
    }
};

bool valid_entry(const nvs_entry_info_t& info, const ReadOnlyHandles& handles) {
    if (info.type != NVS_TYPE_BLOB ||
        std::memchr(info.namespace_name, '\0', sizeof(info.namespace_name)) == nullptr ||
        std::memchr(info.key, '\0', sizeof(info.key)) == nullptr) return false;
    const auto scope = scope_named(info.namespace_name);
    if (scope == kScopeCount || handles.values[scope] == 0) return false;
    std::size_t size = 0;
    if (nvs_get_blob(handles.values[scope], info.key, nullptr, &size) != ESP_OK) return false;
    if (scope == kDirectScope) return direct_inventory_entry(info.key, size);
    if (!admitted_size(scope, size)) return false;
    if (scope == kPairingScope) return pairing_key_valid(info.key);
    const auto slot = group_record_slot(scope, info.key);
    if (slot == kGroupKeys || g_group_records[slot]) return false;
    g_group_records[slot] = true;
    return true;
}

// A11 step 2: a V1 production image opens ot_state with NVS encryption, the
// keys derived from the default (HMAC) scheme, the same as the default `nvs`
// partition (production_storage_policy.hpp). Every other image opens it plain.
#if CONFIG_NVS_ENCRYPTION
void wipe_keys(nvs_sec_cfg_t& keys) {
    auto* bytes = reinterpret_cast<volatile std::uint8_t*>(&keys);
    for (std::size_t i = 0; i < sizeof(keys); ++i) bytes[i] = 0;
}
#endif

bool init_partition(const esp_partition_t* p) {
    if constexpr (kNvsEncrypted) {
#if CONFIG_NVS_ENCRYPTION
        auto* scheme = nvs_flash_get_default_security_scheme();
        nvs_sec_cfg_t keys{};
        if (scheme == nullptr || nvs_flash_read_security_cfg_v2(scheme, &keys) != ESP_OK) {
            wipe_keys(keys);
            return false;
        }
        const auto status = nvs_flash_secure_init_partition(p->label, &keys);
        wipe_keys(keys);
        return status == ESP_OK;
#else
        return false;
#endif
    } else {
        return nvs_flash_init_partition_ptr(p) == ESP_OK;
    }
}

void unmount_partition() {
    const auto status = nvs_flash_deinit_partition(kPartition);
    g_unmount_uncertain = status != ESP_OK && status != ESP_ERR_NVS_NOT_INITIALIZED;
    g_namespaces.fill(false);
    g_group_records.fill(false);
    g_direct_fixed.fill({});
    g_direct_attempts.fill({});
    g_direct_catalog = false;
    g_direct_entries.reset();
    g_pairing_entries.reset();
    g_media_uncertain = false;
    g_sealed = false;
    g_pairing_tuples = 0;
    g_d112_tuples = 0;
}

bool admits_tuple(const pairing_key::Key& key) {
    return g_pairing_tuples < budget::kPairingTupleCount &&
           (key[0] != 'g' || g_d112_tuples < budget::kD112TupleCount);
}

void record_tuple_change(const pairing_key::Key& key, bool adds) {
    if (adds) {
        ++g_pairing_tuples;
        if (key[0] == 'g') ++g_d112_tuples;
    } else {
        --g_pairing_tuples;
        if (key[0] == 'g') --g_d112_tuples;
    }
}

void release_partition() {
    if (--g_mount_users == 0) unmount_partition();
}

bool open_writable(std::size_t scope, nvs_handle_t& handle) {
    nvs_stats_t stats{};
    if (!partition_stats(stats)) {
        g_media_uncertain = true;
        return false;
    }
    if (!budget::can_write(stats.used_entries, stats.available_entries, !g_namespaces[scope], 0, 0))
        return false;
    if (nvs_open_from_partition(kPartition, kScopes[scope].name, NVS_READWRITE, &handle) != ESP_OK) {
        g_media_uncertain = true;
        return false;
    }
    g_namespaces[scope] = true;
    return true;
}

bool seal_readback(nvs_handle_t handle) {
    std::array<std::uint8_t, kSeal.size()> actual{};
    std::size_t size = actual.size();
    return nvs_get_blob(handle, kSealKey, actual.data(), &size) == ESP_OK && size == actual.size() &&
           actual == kSeal;
}

// Read-only admission audits all prior records. Persist the new schema
// before the first mutation, with both the seal and requested write budgeted.
bool authorize_write(std::size_t scope, nvs_handle_t handle, std::size_t bytes, bool grows) {
    if (g_media_uncertain) return false;
    nvs_stats_t stats{};
    if (!partition_stats(stats) || !within_budget(scope, handle, stats)) {
        g_media_uncertain = true;
        return false;
    }
    const std::size_t namespaces = static_cast<std::size_t>(!g_namespaces[scope]) +
        static_cast<std::size_t>(!g_sealed && scope != kPairingScope && !g_namespaces[kPairingScope]);
    const auto seal_entries = g_sealed ? 0 : budget::kFormatSealEntries;
    const auto payload_entries = bytes ? budget::blob_entries(bytes) : 0;
    if (!budget::can_write(stats.used_entries, stats.available_entries, namespaces,
                           seal_entries + (grows ? payload_entries : 0), seal_entries + payload_entries))
        return false;
    if (g_sealed) return true;

    const bool borrow = scope == kPairingScope && handle != 0;
    nvs_handle_t seal_handle = borrow ? handle : 0;
    if (!borrow && !open_writable(kPairingScope, seal_handle)) return false;
    std::size_t size = 0;
    const bool sealed =
        nvs_get_blob(seal_handle, kSealKey, nullptr, &size) == ESP_ERR_NVS_NOT_FOUND &&
        pairing_mutation([&] { return nvs_set_blob(seal_handle, kSealKey, kSeal.data(), kSeal.size()); }) == ESP_OK &&
        nvs_commit(seal_handle) == ESP_OK && seal_readback(seal_handle) &&
        partition_stats(stats) && within_budget(kPairingScope, seal_handle, stats) &&
        budget::can_write(stats.used_entries, stats.available_entries, !g_namespaces[scope],
                          grows ? payload_entries : 0, payload_entries);
    if (!borrow) nvs_close(seal_handle);
    if (!sealed) {
        g_media_uncertain = true;
        return false;
    }
    g_sealed = true;
    return true;
}

std::size_t group_scope(GroupNvsStorage::Store store) {
    switch (store) {
    case GroupNvsStorage::Store::roster: return kRosterScope;
    case GroupNvsStorage::Store::catalog: return kCatalogScope;
    case GroupNvsStorage::Store::join: return kJoinScope;
    case GroupNvsStorage::Store::qr_receipts: return kQrReceiptScope;
    case GroupNvsStorage::Store::qr_pair_keys: return kQrPairKeyScope;
    case GroupNvsStorage::Store::qr_lanes: return kQrLaneScope;
    case GroupNvsStorage::Store::numbers: return kNumberScope;
    case GroupNvsStorage::Store::receive: return kReceiveScope;
    case GroupNvsStorage::Store::pair_records: return kPairRecordScope;
    case GroupNvsStorage::Store::pair_lanes: return kPairLaneScope;
    case GroupNvsStorage::Store::inbox: return kInboxScope;
    case GroupNvsStorage::Store::outbox: return kOutboxScope;
    case GroupNvsStorage::Store::direct_inbox: return kServerDirectScope;
    case GroupNvsStorage::Store::direct_outbox: return kServerDirectScope + 1;
    case GroupNvsStorage::Store::direct_state: return kServerDirectScope + 2;
    }
    return kScopeCount;
}

bool group_address(std::size_t scope, const char* partition_label, const char* namespace_name) {
    return scope < kScopeCount && partition_label != nullptr && std::strcmp(partition_label, kPartition) == 0 &&
           scope_named(namespace_name) == scope;
}
}  // namespace

std::array<PairingNvsStorage::PacketRecord, PairingNvsStorage::kCapacity> PairingNvsStorage::packet_records_{};
std::uint8_t PairingNvsStorage::legacy_floor_{};
std::optional<PairingNvsStorage::ClaimInProgress> PairingNvsStorage::claim_step_{};
std::bitset<pairing_key::table_size(PairingNvsStorage::kCapacity) + 1> PairingNvsStorage::known_{};

bool PairingNvsStorage::admit_partition() {
    known_.reset();
    packet_records_.fill({});
    legacy_floor_ = 0;
    claim_step_.reset();  // a remount (restart) forgets any stepped claim in progress
    ReadOnlyHandles handles;
    for (std::size_t scope = 0; scope < kScopes.size(); ++scope) {
        const auto status = nvs_open_from_partition(kPartition, kScopes[scope].name, NVS_READONLY,
                                                    &handles.values[scope]);
        if (status != ESP_OK && status != ESP_ERR_NVS_NOT_FOUND) return false;
        g_namespaces[scope] = status == ESP_OK;
    }
    // The iterator cannot see unknown empty namespaces. Exact readonly
    // namespace handles and the partition count account for them.
    nvs_stats_t stats{};
    if (!partition_stats(stats)) return false;
    for (std::size_t scope = 0; scope < kScopes.size(); ++scope)
        if (!within_budget(scope, handles.values[scope], stats)) return false;

    nvs_iterator_t iterator = nullptr;
    auto status = nvs_entry_find(kPartition, nullptr, NVS_TYPE_ANY, &iterator);
    while (status == ESP_OK) {
        nvs_entry_info_t info{};
        if (nvs_entry_info(iterator, &info) != ESP_OK || !valid_entry(info, handles)) break;
        if (scope_named(info.namespace_name) == kPairingScope) {
            const auto entry = pairing_key::slot(info.key, kCapacity);
            if (known_[entry]) break;
            known_[entry] = true;
            if (std::strcmp(info.key, kSealKey) == 0) {
                if (!seal_readback(handles.values[kPairingScope])) break;
                g_sealed = true;
            } else {
                if (!admits_tuple(info.key)) break;
                record_tuple_change(info.key, true);
            }
        }
        status = nvs_entry_next(&iterator);
    }
    nvs_release_iterator(iterator);
    return status == ESP_ERR_NVS_NOT_FOUND && inventory_packets(handles.values[kPairingScope]);
}

bool PairingNvsStorage::acquire_partition() {
    if (g_reset_retired || g_unmount_uncertain || g_media_uncertain) return false;
    if (g_mount_users == 0) {
        const auto* p = partition();
        if (p == nullptr || !init_partition(p)) return false;
        if (!admit_partition()) {
            unmount_partition();
            return false;
        }
    }
    ++g_mount_users;
    return true;
}

std::optional<PairingNvsEntryUsage> pairing_nvs_entry_usage() {
    Guard guard;
    return g_entry_usage;
}

PairingNvsStorage::PairingNvsStorage()
    : views_{{{*this, Store::identity}, {*this, Store::journal},
              {*this, Store::binding}, {*this, Store::boot}, {*this, Store::completion},
              {*this, Store::f5_state}, {*this, Store::f5_state_tail}}} {
    Guard guard;
    if (g_pairing_owner != nullptr || !acquire_partition()) return;
    mounted_ = true;
    g_pairing_owner = this;
    good_ = open_writable(kPairingScope, handle_);
    if (good_ && !budget_ok()) good_ = false;
}

PairingNvsStorage::~PairingNvsStorage() { retire(); }

bool PairingNvsStorage::ready() const { Guard guard; return good_ && !g_media_uncertain; }

void PairingNvsStorage::retire() {
    Guard guard;
    good_ = false;
    if (pending_) g_media_uncertain = true;
    cache_.clear();
    wipe(pending_bytes_);
    if (handle_ != 0) { nvs_close(handle_); handle_ = 0; }
    if (mounted_) { release_partition(); mounted_ = false; }
    if (g_pairing_owner == this) {
        g_pairing_owner = nullptr;
        g_pairing_registered = false;
    }
}

bool register_pairing_storage(PairingNvsStorage* storage) {
    Guard guard;
    if (g_reset_retired || storage == nullptr || storage != g_pairing_owner ||
        g_pairing_registered || !storage->ready()) return false;
    g_pairing_registered = true;
    return true;
}

bool retire_pairing_storage_for_reset() {
    Guard guard;
    g_reset_retired = true;
    g_entry_usage.reset();
    if (g_pairing_owner != nullptr) g_pairing_owner->retire();
    for (auto* owner : g_group_owners) if (owner != nullptr) owner->retire();
    if (g_direct_owner != nullptr) g_direct_owner->retire();
    return g_mount_users == 0 && !g_unmount_uncertain;
}

bool PairingNvsStorage::f5_packet_footprint_absent() {
    Guard guard;
    if (!good_ || g_media_uncertain) return false;
    for (unsigned slot = 1; slot <= kCapacity; ++slot) {
        if (packet_records_[slot - 1].state != PacketState::absent ||
            has_packet_lanes(slot, kLegacyLaneFirst)) return false;
    }
    return true;
}

bool PairingNvsStorage::packet_owner_absent(const PacketOwner& owner) {
    Guard guard;
    if (!good_ || g_media_uncertain || owner == PacketOwner{}) return false;
    for (unsigned slot = 1; slot <= kCapacity; ++slot) {
        const auto& record = packet_records_[slot - 1];
        if (record.state != PacketState::absent && record.owner == owner) return false;
    }
    return true;
}

bool PairingNvsStorage::legacy_lanes_absent() {
    for (unsigned slot = 1; slot <= kCapacity; ++slot) {
        if (has_packet_lanes(slot, kLegacyLaneFirst)) return false;
    }
    return true;
}

bool PairingNvsStorage::board_pair_history_absent() {
    Guard guard;
    if (!good_ || g_media_uncertain) return false;
    std::array<std::uint8_t, persistence::kPersistentSlotBytes> bytes{};
    for (const auto store : {Store::f5_state, Store::f5_state_tail}) {
        for (unsigned d = 0; d < persistence::kStorageDomainCount; ++d) {
            for (unsigned slot = 0; slot < persistence::kPersistentSlotCount; ++slot) {
                const auto r = external(store).read_slot(static_cast<Domain>(d), slot, {bytes.data(), bytes.size()});
                if (!r.read() || r.bytes_read != bytes.size()) return false;
                for (const auto byte : bytes) if (byte != 0xff) return false;
            }
        }
    }
    return legacy_lanes_absent();
}

bool PairingNvsStorage::board_pair_seed_allowed(const PacketOwner& owner) {
    Guard guard;
    return packet_owner_absent(owner) && legacy_lanes_absent();
}

PairingNvsStorage::Bytes PairingNvsStorage::encode_packet_record(unsigned slot, const PacketRecord& record) {
    Bytes bytes{};
    std::memcpy(bytes.data(), "OTP1", 4);
    bytes[4] = static_cast<std::uint8_t>(record.state);
    bytes[5] = static_cast<std::uint8_t>(slot);
    bytes[6] = record.legacy_floor;
    for (unsigned i = 0; i < 8; ++i) {
        bytes[15 - i] = static_cast<std::uint8_t>(record.generation >> (8 * i));
    }
    std::copy(record.owner.begin(), record.owner.end(), bytes.begin() + 16);
    return bytes;
}

bool PairingNvsStorage::decode_packet_record(unsigned slot, const Bytes& bytes, PacketRecord& record) {
    PacketRecord decoded{};
    decoded.state = static_cast<PacketState>(bytes[4]);
    decoded.legacy_floor = bytes[6];
    for (unsigned i = 8; i < 16; ++i) decoded.generation = (decoded.generation << 8) | bytes[i];
    std::copy_n(bytes.begin() + 16, decoded.owner.size(), decoded.owner.begin());
    if (decoded.state < PacketState::preparing || decoded.state > PacketState::retired ||
        !decoded.generation || decoded.generation > std::numeric_limits<std::uint32_t>::max() ||
        decoded.owner == PacketOwner{} || decoded.legacy_floor > kCapacity ||
        bytes != encode_packet_record(slot, decoded)) return false;
    record = decoded;
    return true;
}

bool PairingNvsStorage::has_packet_lanes(unsigned slot, unsigned first_namespace) {
    for (unsigned lane = first_namespace; lane < first_namespace + kLaneCount; ++lane) {
        for (unsigned bank = 0; bank < pairing_key::kSlots; ++bank) {
            pairing_key::Key key{};
            if (!key_for(slot, lane, Domain::outbound_counter_state, bank, key) ||
                known_[pairing_key::slot(key, kCapacity)]) return true;
        }
    }
    return false;
}

bool PairingNvsStorage::inventory_packets(nvs_handle_t handle) {
    for (unsigned slot = 1; slot <= kCapacity; ++slot) {
        pairing_key::Key key{};
        if (!key_for(slot, pairing_key::kPacketClaim, static_cast<Domain>(0), 0, key)) return false;
        auto& record = packet_records_[slot - 1];
        if (known_[pairing_key::slot(key, kCapacity)]) {
            Bytes bytes{};
            std::size_t size = bytes.size();
            if (nvs_get_blob(handle, key, bytes.data(), &size) != ESP_OK || size != bytes.size() ||
                !decode_packet_record(slot, bytes, record)) return false;
            legacy_floor_ = std::max(legacy_floor_, record.legacy_floor);
            for (unsigned prior = 0; prior < slot - 1; ++prior) {
                if (packet_records_[prior].owner == record.owner) return false;
            }
        }
        const bool legacy = has_packet_lanes(slot, kLegacyLaneFirst);
        const bool reclaimed = has_packet_lanes(slot, pairing_key::kReclaimedLaneFirst);
        if ((reclaimed && record.state == PacketState::absent) ||
            (legacy && (reclaimed || record.state == PacketState::ready || record.state == PacketState::retired)))
            return false;
    }
    return true;
}

bool PairingNvsStorage::save_packet_record(unsigned slot, const PacketRecord& record) {
    if (!good_ || g_media_uncertain) return false;
    if (pending_) { (void)fault(); return false; }
    pairing_key::Key key{};
    if (!key_for(slot, pairing_key::kPacketClaim, static_cast<Domain>(0), 0, key)) return false;

    const auto& previous = packet_records_[slot - 1];
    Bytes actual{};
    std::size_t size = actual.size();
    const auto status = nvs_get_blob(handle_, key, actual.data(), &size);
    const bool adds = previous.state == PacketState::absent;
    if (adds) {
        if (status != ESP_ERR_NVS_NOT_FOUND) { (void)fault(); return false; }
        if (!admits_tuple(key)) return false;
    } else if (status != ESP_OK || size != actual.size() || actual != encode_packet_record(slot, previous)) {
        (void)fault();
        return false;
    }

    const auto bytes = encode_packet_record(slot, record);
    if (!authorize_mutation(bytes.size(), adds)) return false;
    size = actual.size();
    if (pairing_mutation([&] { return nvs_set_blob(handle_, key, bytes.data(), bytes.size()); }) != ESP_OK ||
        nvs_commit(handle_) != ESP_OK ||
        nvs_get_blob(handle_, key, actual.data(), &size) != ESP_OK ||
        size != actual.size() || actual != bytes || !budget_ok()) {
        (void)fault();
        return false;
    }
    known_[index(key)] = true;
    if (adds) record_tuple_change(key, true);
    packet_records_[slot - 1] = record;
    legacy_floor_ = std::max(legacy_floor_, record.legacy_floor);
    return true;
}

// One leftover lane key of this slot (lanes, then banks, in order), erased
// and checked: one erase and commit per call, or none left.
PairingNvsStorage::LaneErase PairingNvsStorage::erase_one_packet_lane(unsigned slot, unsigned first_namespace) {
    for (unsigned lane = first_namespace; lane < first_namespace + kLaneCount; ++lane) {
        for (unsigned bank = 0; bank < pairing_key::kSlots; ++bank) {
            pairing_key::Key key{};
            if (!key_for(slot, lane, Domain::outbound_counter_state, bank, key)) return LaneErase::failed;
            const auto entry = index(key);
            std::size_t size = 0;
            const auto status = nvs_get_blob(handle_, key, nullptr, &size);
            if (!known_[entry] && status == ESP_ERR_NVS_NOT_FOUND) continue;
            if (!known_[entry] || status != ESP_OK || size != persistence::kPersistentSlotBytes ||
                pairing_mutation([&] { return nvs_erase_key(handle_, key); }) != ESP_OK ||
                nvs_commit(handle_) != ESP_OK ||
                nvs_get_blob(handle_, key, nullptr, &size) != ESP_ERR_NVS_NOT_FOUND) {
                (void)fault();
                return LaneErase::failed;
            }
            cache_.drop(key);
            known_[entry] = false;
            record_tuple_change(key, false);
            return LaneErase::erased;
        }
    }
    return LaneErase::none;
}

std::optional<PairingNvsStorage::PacketClaim> PairingNvsStorage::claim_packets(
    const PacketOwner& owner, std::uint64_t generation, std::uint64_t legacy_floor) {
    Guard guard;  // recursive: held across every step, as before
    claim_step_.reset();
    std::optional<PacketClaim> claimed;
    for (;;) {
        const auto step = claim_packets_step(owner, generation, legacy_floor, claimed);
        if (step == PacketClaimStep::pending) continue;
        return step == PacketClaimStep::done ? claimed : std::nullopt;
    }
}

PairingNvsStorage::PacketClaimStep PairingNvsStorage::claim_packets_step(
    const PacketOwner& owner, std::uint64_t generation, std::uint64_t legacy_floor,
    std::optional<PacketClaim>& claimed) {
    Guard guard;
    claimed.reset();
    if (!good_ || g_media_uncertain || owner == PacketOwner{} || !generation || generation > std::numeric_limits<std::uint32_t>::max() ||
        legacy_floor > kCapacity || legacy_floor >= generation) {
        claim_step_.reset();
        return PacketClaimStep::failed;
    }
    // Another claim starts: the earlier one stays preparing for its owner to retire.
    if (claim_step_ && (claim_step_->owner != owner || claim_step_->generation != generation)) claim_step_.reset();
    if (claim_step_) {
        const auto slot = claim_step_->slot;
        auto next = packet_records_[slot - 1];
        if (next.owner != owner || next.generation != generation) {
            claim_step_.reset();
            return PacketClaimStep::failed;
        }
        if (claim_step_->ready) {
            claim_step_.reset();
            if (next.state != PacketState::ready) return PacketClaimStep::failed;
            claimed.emplace(PacketClaim(owner, generation, slot));
            return PacketClaimStep::done;
        }
        if (next.state != PacketState::preparing) {
            claim_step_.reset();
            return PacketClaimStep::failed;
        }
        for (const unsigned first : {kLegacyLaneFirst, pairing_key::kReclaimedLaneFirst}) {
            const auto erased = erase_one_packet_lane(slot, first);
            if (erased == LaneErase::erased) return PacketClaimStep::pending;
            if (erased == LaneErase::failed) {
                claim_step_.reset();
                return PacketClaimStep::failed;
            }
        }
        next.state = PacketState::ready;
        if (!save_packet_record(slot, next)) {
            claim_step_.reset();
            return PacketClaimStep::failed;
        }
        claim_step_->ready = true;
        return PacketClaimStep::pending;
    }
    const auto certified_floor = std::max(legacy_floor_, static_cast<std::uint8_t>(legacy_floor));
    unsigned owned = 0, legacy = 0, free = 0;
    for (unsigned slot = 1; slot <= kCapacity; ++slot) {
        const auto& previous = packet_records_[slot - 1];
        if (previous.owner == owner) {
            if (previous.generation >= generation) return PacketClaimStep::failed;
            owned = slot;
        } else if (previous.state == PacketState::absent && has_packet_lanes(slot, kLegacyLaneFirst)) {
            if (!legacy && slot <= certified_floor) legacy = slot;
        } else if (!free && (previous.state == PacketState::absent || previous.state == PacketState::retired)) {
            free = slot;
        }
    }
    const unsigned available = legacy && legacy_floor ? legacy : free;
    const unsigned slot = owned ? owned : (available ? available : legacy);
    if (!slot) return PacketClaimStep::failed;

    // Keep the claim durable across every erase. A restart needs a new
    // reservation, and only the same owner can finish its interrupted cleanup.
    const PacketRecord next{owner, generation, PacketState::preparing, certified_floor};
    if (!save_packet_record(slot, next)) return PacketClaimStep::failed;
    claim_step_ = ClaimInProgress{owner, generation, slot, false};
    return PacketClaimStep::pending;
}

bool PairingNvsStorage::owns_packet_claim(const PacketClaim& claim) const {
    if (!good_ || g_media_uncertain || !claim.slot_ || claim.slot_ > kCapacity) return false;
    const auto& current = packet_records_[claim.slot_ - 1];
    return current.state == PacketState::ready && current.generation == claim.generation_ &&
           current.owner == claim.owner_;
}

bool PairingNvsStorage::retire_packets(const PacketClaim& claim) {
    Guard guard;
    if (claim_step_ && claim_step_->owner == claim.owner_) claim_step_.reset();
    if (!owns_packet_claim(claim)) return false;
    auto record = packet_records_[claim.slot_ - 1];
    record.state = PacketState::retired;
    return save_packet_record(claim.slot_, record);
}

bool PairingNvsStorage::retire_packets(const PacketOwner& owner, std::uint64_t generation) {
    Guard guard;
    if (claim_step_ && claim_step_->owner == owner) claim_step_.reset();
    if (!good_ || owner == PacketOwner{} || !generation ||
        generation > std::numeric_limits<std::uint32_t>::max()) return false;
    for (unsigned slot = 1; slot <= kCapacity; ++slot) {
        auto record = packet_records_[slot - 1];
        if (record.owner != owner) continue;
        if (record.state == PacketState::retired) return true;
        if (record.generation != generation) return false;
        record.state = PacketState::retired;
        return save_packet_record(slot, record);
    }
    return true;
}

unsigned PairingNvsStorage::PacketView::lane_namespace() const {
    const auto lane = static_cast<unsigned>(store_);
    if (lane < kLegacyLaneFirst || lane >= kLegacyLaneFirst + kLaneCount ||
        !owner_.owns_packet_claim(claim_)) return 0;
    return pairing_key::kReclaimedLaneFirst + lane - kLegacyLaneFirst;
}

persistence::StorageReadResult PairingNvsStorage::PacketView::read_slot(
    Domain domain, std::size_t bank, persistence::MutableStorageByteView out) {
    Guard guard;
    const auto lane = lane_namespace();
    if (!lane) return {Error::invalid_argument, 0};
    return owner_.read_tuple(claim_.slot_, lane, domain, bank, out);
}

PairingNvsStorage::Error PairingNvsStorage::PacketView::erase_slot(Domain domain, std::size_t bank) {
    Guard guard;
    const auto lane = lane_namespace();
    if (!lane) return Error::invalid_argument;
    return owner_.erase_tuple(claim_.slot_, lane, domain, bank);
}

PairingNvsStorage::Error PairingNvsStorage::PacketView::write_slot(
    Domain domain, std::size_t bank, std::size_t offset, persistence::StorageByteView in) {
    Guard guard;
    const auto lane = lane_namespace();
    if (!lane) return Error::invalid_argument;
    return owner_.write_tuple(claim_.slot_, lane, domain, bank, offset, in);
}

#if defined(OPENTRAIL_F12_CUT_TEST) && OPENTRAIL_F12_CUT_TEST
// F12 B12 (Link Test only): report the synced slot after the storage lock is
// released, so a bench hold at this point blocks no other storage user.
PairingNvsStorage::Error PairingNvsStorage::PacketView::sync_slot(Domain domain, std::size_t bank) {
    Error result = Error::invalid_argument;
    {
        Guard guard;
        const auto lane = lane_namespace();
        if (lane) result = owner_.sync_tuple(claim_.slot_, lane, domain, bank);
    }
    if (result == Error::none)
        persistence::f12_cut_point(*this, domain, persistence::CutPath::packet_lane,
                                   static_cast<unsigned>(store_), bank, static_cast<unsigned>(claim_.slot_));
    return result;
}
#else
PairingNvsStorage::Error PairingNvsStorage::PacketView::sync_slot(Domain domain, std::size_t bank) {
    Guard guard;
    const auto lane = lane_namespace();
    if (!lane) return Error::invalid_argument;
    return owner_.sync_tuple(claim_.slot_, lane, domain, bank);
}
#endif

bool PairingNvsStorage::audit_entries() {
    Guard guard;
    if (!good_ || g_media_uncertain || handle_ == 0) return false;
    if (!g_pairing_entries) return true;  // nothing kept: the next check scans
    std::size_t fresh = 0;
    ++g_pairing_scans;
    if (nvs_get_used_entry_count(handle_, &fresh) != ESP_OK) {
        (void)fault();
        return false;
    }
    if (fresh != *g_pairing_entries) {
        // The kept count drifted (no known cause: see pairing_mutation). It is
        // not evidence against the pairing data, which the reads verify: the
        // count is dropped and the next check scans again; nothing closes.
        g_pairing_entries.reset();
        return false;
    }
    return true;
}

std::uint32_t PairingNvsStorage::entry_scans() { return g_pairing_scans; }

bool PairingNvsStorage::budget_ok() {
    Guard guard;
    if (!good_ || g_media_uncertain) return false;
    nvs_stats_t stats{};
    const auto started_us = esp_timer_get_time();
    const bool read_ok = partition_stats(stats) && within_budget(kPairingScope, handle_, stats);
    ++budget_checks_;
    const auto observed_us = esp_timer_get_time();
    budget_us_ += static_cast<std::uint64_t>(observed_us - started_us);
    if (!read_ok) {
        (void)fault();
        return false;
    }
    if (stats.free_entries == stats.total_entries - stats.used_entries) {
        g_entry_usage = PairingNvsEntryUsage{
            static_cast<std::uint64_t>(observed_us / 1000),
            static_cast<std::uint32_t>(stats.used_entries),
            static_cast<std::uint32_t>(stats.free_entries),
            static_cast<std::uint32_t>(stats.total_entries)};
    }
    return true;
}

bool PairingNvsStorage::authorize_mutation(std::size_t bytes, bool grows) {
    const auto started_us = esp_timer_get_time();
    const bool authorized = authorize_write(kPairingScope, handle_, bytes, grows);
    ++budget_checks_;
    budget_us_ += static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
    return authorized;
}

persistence::StorageReadResult PairingNvsStorage::read(std::uint64_t g, Namespace n, Domain d, std::size_t s,
                                                       persistence::MutableStorageByteView out) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return {Error::invalid_argument, 0};
    return read_tuple(g, static_cast<unsigned>(n), d, s, out);
}
PairingNvsStorage::Error PairingNvsStorage::erase(std::uint64_t g, Namespace n, Domain d, std::size_t s) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return Error::invalid_argument;
    return erase_tuple(g, static_cast<unsigned>(n), d, s);
}
PairingNvsStorage::Error PairingNvsStorage::write(std::uint64_t g, Namespace n, Domain d, std::size_t s,
                                                  std::size_t o, persistence::StorageByteView in) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return Error::invalid_argument;
    return write_tuple(g, static_cast<unsigned>(n), d, s, o, in);
}
PairingNvsStorage::Error PairingNvsStorage::sync(std::uint64_t g, Namespace n, Domain d, std::size_t s) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return Error::invalid_argument;
    return sync_tuple(g, static_cast<unsigned>(n), d, s);
}

void PairingNvsStorage::wipe(Bytes& bytes) {
    for (volatile auto& b : bytes) b = 0;
}

bool PairingNvsStorage::key_for(std::uint64_t g, unsigned n, Domain d, std::size_t s, char (&key)[16]) {
    if (s >= pairing_key::kSlots) return false;
    return pairing_key::format(g, n, static_cast<unsigned>(d), static_cast<unsigned>(s), kCapacity, key);
}

static_assert(persistence::kStorageDomainCount == pairing_key::kDomains);
static_assert(persistence::kPersistentSlotCount == pairing_key::kSlots);
static_assert(sizeof(nvs_entry_info_t{}.key) == pairing_key::kKeyBytes);

std::size_t PairingNvsStorage::index(const pairing_key::Key& key) {
    const auto i = pairing_key::slot(key, kCapacity);
    if (i >= pairing_key::table_size(kCapacity)) {
        (void)fault();
        return known_.size() - 1;  // guard slot
    }
    return i;
}

bool PairingNvsStorage::load(const pairing_key::Key& key, Bytes& out) {
    if (!good_ || g_media_uncertain) return false;
    if (pending_ && std::strcmp(key, pending_key_.data()) == 0) { out = pending_bytes_; return true; }
    if (cache_.get(key, out)) return true;  // I-066
    const auto started_us = esp_timer_get_time();
    ++nvs_reads_;
    std::size_t size = 0;
    const auto status = nvs_get_blob(handle_, key, nullptr, &size);
    if (status == ESP_ERR_NVS_NOT_FOUND) {
        if (known_[index(key)]) { (void)fault(); return false; }
        out.fill(0xff);
        cache_.put(key, out);
        nvs_read_us_ += static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
        return true;
    }
    if (status != ESP_OK || !known_[index(key)] || size != out.size()) { (void)fault(); return false; }
    if (nvs_get_blob(handle_, key, out.data(), &size) != ESP_OK || size != out.size()) {
        (void)fault();
        return false;
    }
    cache_.put(key, out);
    nvs_read_us_ += static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
    return true;
}

persistence::StorageReadResult PairingNvsStorage::read_tuple(std::uint64_t g, unsigned n, Domain d, std::size_t s,
                                                             persistence::MutableStorageByteView out) {
    Guard guard;
    char key[16]{};
    if (!key_for(g, n, d, s, key) || !out.data || out.size != 64) return {Error::invalid_argument, 0};
    Bytes bytes{};
    const bool ok = load(key, bytes);
    if (ok) std::copy(bytes.begin(), bytes.end(), out.data);
    wipe(bytes);
    return {ok ? Error::none : Error::io_failure, ok ? 64U : 0U};
}

bool PairingNvsStorage::start_mutation(const pairing_key::Key& key) {
    if (!good_ || g_media_uncertain) return false;
    if (pending_ && std::strcmp(key, pending_key_.data()) != 0) { (void)fault(); return false; }
    return true;
}

PairingNvsStorage::Error PairingNvsStorage::erase_tuple(std::uint64_t g, unsigned n, Domain d, std::size_t s) {
    Guard guard;
    char key[16]{};
    if (!key_for(g, n, d, s, key)) return Error::invalid_argument;
    if (!start_mutation(key) || !authorize_mutation(0, false)) return Error::io_failure;
    cache_.drop(key);
    const auto status = pairing_mutation([&] { return nvs_erase_key(handle_, key); });
    if (status != ESP_OK && status != ESP_ERR_NVS_NOT_FOUND) return fault();
    if (status == ESP_ERR_NVS_NOT_FOUND && known_[index(key)] && !(pending_ && pending_erased_)) return fault();
    std::copy(key, key + 16, pending_key_.begin());
    pending_bytes_.fill(0xff);
    pending_ = true;
    pending_erased_ = true;
    return Error::none;
}

PairingNvsStorage::Error PairingNvsStorage::write_tuple(std::uint64_t g, unsigned n, Domain d, std::size_t s,
                                                        std::size_t offset, persistence::StorageByteView in) {
    Guard guard;
    char key[16]{};
    if (!key_for(g, n, d, s, key) || !in.data || !in.size || offset > 64 || in.size > 64 - offset) {
        return Error::invalid_argument;
    }
    if (!start_mutation(key)) return Error::io_failure;
    cache_.drop(key);
    Bytes bytes{};
    if (!load(key, bytes)) return Error::io_failure;
    const bool formerly_present = known_[index(key)];
    const bool expect_present = pending_ ? !pending_erased_ : formerly_present;
    std::size_t size = 0;
    const auto status = nvs_get_blob(handle_, key, nullptr, &size);
    if (expect_present ? (status != ESP_OK || size != bytes.size()) : status != ESP_ERR_NVS_NOT_FOUND) {
        wipe(bytes);
        return fault();
    }
    if (!formerly_present && !admits_tuple(key)) {
        wipe(bytes);
        return Error::io_failure;
    }
    for (std::size_t i = 0; i < in.size; ++i) {
        if ((bytes[offset + i] & in.data[i]) != in.data[i]) { wipe(bytes); return Error::write_requires_erase; }
    }
    if (!authorize_mutation(bytes.size(), !expect_present)) {
        wipe(bytes);
        return Error::io_failure;
    }
    std::copy(in.data, in.data + in.size, bytes.begin() + offset);
    cache_.drop(key);  // flash changes now; the verified bytes return at sync
    if (pairing_mutation([&] { return nvs_set_blob(handle_, key, bytes.data(), bytes.size()); }) != ESP_OK) {
        wipe(bytes);
        return fault();
    }
    std::copy(key, key + 16, pending_key_.begin());
    pending_bytes_ = bytes;
    wipe(bytes);
    pending_ = true;
    pending_erased_ = false;
    return Error::none;
}

PairingNvsStorage::Error PairingNvsStorage::sync_tuple(std::uint64_t g, unsigned n, Domain d, std::size_t s) {
    Guard guard;
    char key[16]{};
    if (!key_for(g, n, d, s, key)) return Error::invalid_argument;
    if (!good_ || g_media_uncertain) return Error::io_failure;
    if (!pending_) return Error::none;
    if (std::strcmp(key, pending_key_.data()) != 0 || nvs_commit(handle_) != ESP_OK) return fault();
    pending_ = false;
    Bytes actual{};
    const auto entry = index(key);
    const bool formerly_present = known_[entry];
    std::size_t size = actual.size();
    const auto status = nvs_get_blob(handle_, key, actual.data(), &size);
    const bool observed = pending_erased_
        ? status == ESP_ERR_NVS_NOT_FOUND
        : status == ESP_OK && size == actual.size();
    if (pending_erased_) actual.fill(0xff);
    const bool ok = observed && actual == pending_bytes_ && budget_ok();
    if (ok) {
        if (formerly_present == pending_erased_) record_tuple_change(key, !pending_erased_);
        known_[entry] = !pending_erased_;
        cache_.put(key, actual);
    }
    wipe(actual);
    wipe(pending_bytes_);
    return ok ? Error::none : fault();
}

PairingNvsStorage::Error PairingNvsStorage::fault() {
    g_media_uncertain = true;
    g_pairing_entries.reset();
    good_ = false;
    cache_.clear();
    wipe(pending_bytes_);
    return Error::io_failure;
}

GroupNvsStorage::~GroupNvsStorage() { retire(); }

bool GroupNvsStorage::ready() {
    Guard guard;
    if (retired_ || g_reset_retired || g_media_uncertain) return false;
    if (mounted_) return good_;
    const auto scope = group_scope(store_);
    if (scope == kScopeCount) return false;
    auto& owner = g_group_owners[scope];
    if (owner != nullptr || !PairingNvsStorage::acquire_partition()) return false;
    mounted_ = true;
    owner = this;
    const auto status = nvs_open_from_partition(kPartition, kScopes[scope].name, NVS_READONLY, &handle_);
    good_ = status == (g_namespaces[scope] ? ESP_OK : ESP_ERR_NVS_NOT_FOUND);
    return good_;
}

void GroupNvsStorage::retire() {
    Guard guard;
    good_ = false;
    retired_ = true;
    staged_erase_ = false;
    staged_size_ = 0;
    staged_.fill(0);
    staged_key_.fill(0);
    if (handle_ != 0) { nvs_close(handle_); handle_ = 0; }
    if (mounted_) {
        g_group_owners[group_scope(store_)] = nullptr;
        release_partition();
        mounted_ = false;
    }
}

GroupNvsStorage::Error GroupNvsStorage::read_blob(const char* partition_label, const char* namespace_name,
    const char* key, std::uint8_t* data, std::size_t capacity, std::size_t& actual) {
    Guard guard;
    actual = 0;
    const auto scope = group_scope(store_);
    const auto slot = group_record_slot(scope, key);
    if (!group_address(scope, partition_label, namespace_name) || slot == kGroupKeys ||
        data == nullptr || capacity < kScopes[scope].record_bytes) return Error::invalid_argument;
    if (!good_ || g_media_uncertain) return Error::io_failure;
    if (handle_ == 0) return Error::not_found;
    std::size_t size = 0;
    const auto status = nvs_get_blob(handle_, key, nullptr, &size);
    if (status == ESP_ERR_NVS_NOT_FOUND && !g_group_records[slot]) return Error::not_found;
    if (status != ESP_OK || !g_group_records[slot] || !admitted_size(scope, size) ||
        nvs_get_blob(handle_, key, data, &size) != ESP_OK || !admitted_size(scope, size)) return fault();
    actual = size;
    return Error::none;
}

GroupNvsStorage::Error GroupNvsStorage::write_blob(const char* partition_label, const char* namespace_name,
    const char* key, const std::uint8_t* data, std::size_t size) {
    Guard guard;
    const auto scope = group_scope(store_);
    if (!group_address(scope, partition_label, namespace_name) || group_record_slot(scope, key) == kGroupKeys ||
        data == nullptr || size != kScopes[scope].record_bytes) return Error::invalid_argument;
    if (!good_ || g_media_uncertain) return Error::io_failure;
    if (staged_size_ != 0 || staged_erase_) return fault();
    std::copy_n(data, size, staged_.begin());
    std::copy_n(key, std::strlen(key) + 1, staged_key_.begin());
    staged_size_ = size;
    return Error::none;
}

GroupNvsStorage::Error GroupNvsStorage::erase_key(const char* partition_label, const char* namespace_name,
    const char* key) {
    // Distrust is durable group state. Group metadata is erased only by the
    // existing factory-reset owner after retiring every partition handle, with
    // two exceptions for a group already gone from this board: Forget erases
    // its roster record (g0 to g3; I-199, D-307), and Clear frees its message
    // records (I-160): receive histories (r00 to r19) and sender numbers (g0
    // to g3). Keys, lanes and the catalog are never erased here.
    Guard guard;
    const auto scope = group_scope(store_);
    if (!erasable(scope) || !group_address(scope, partition_label, namespace_name) ||
        group_record_slot(scope, key) == kGroupKeys) return Error::invalid_argument;
    if (!good_ || g_media_uncertain) return Error::io_failure;
    if (staged_size_ != 0 || staged_erase_) return fault();
    std::copy_n(key, std::strlen(key) + 1, staged_key_.begin());
    staged_erase_ = true;
    return Error::none;
}

// I-199, I-160: commits the staged record erase and reads the key back absent.
GroupNvsStorage::Error GroupNvsStorage::commit_erase(std::size_t scope) {
    const auto slot = group_record_slot(scope, staged_key_.data());
    if (!erasable(scope) || slot == kGroupKeys || !g_group_records[slot] || handle_ == 0) return fault();
    std::size_t prior_size = 0;
    if (nvs_get_blob(handle_, staged_key_.data(), nullptr, &prior_size) != ESP_OK ||
        !admitted_size(scope, prior_size)) return fault();
    if (!writable_) {
        nvs_handle_t writable{};
        if (!open_writable(scope, writable)) return fault();
        nvs_close(handle_);
        handle_ = writable;
        writable_ = true;
    }
    std::size_t size = 0;
    if (nvs_erase_key(handle_, staged_key_.data()) != ESP_OK || nvs_commit(handle_) != ESP_OK ||
        nvs_get_blob(handle_, staged_key_.data(), nullptr, &size) != ESP_ERR_NVS_NOT_FOUND) return fault();
    nvs_stats_t stats{};
    if (!partition_stats(stats)) {
        g_media_uncertain = true;
        return fault();
    }
    if (!within_budget(scope, handle_, stats)) return fault();
    g_group_records[slot] = false;
    staged_erase_ = false;
    staged_key_.fill(0);
    return Error::none;
}

GroupNvsStorage::Error GroupNvsStorage::commit(const char* partition_label, const char* namespace_name) {
    Guard guard;
    const auto scope = group_scope(store_);
    if (!group_address(scope, partition_label, namespace_name)) return Error::invalid_argument;
    if (!good_ || g_media_uncertain) return Error::io_failure;
    if (staged_erase_) return commit_erase(scope);
    if (staged_size_ == 0) return Error::invalid_argument;

    const auto slot = group_record_slot(scope, staged_key_.data());
    if (slot == kGroupKeys) return fault();
    std::size_t prior_size = 0;
    const auto prior = handle_ == 0 ? ESP_ERR_NVS_NOT_FOUND
        : nvs_get_blob(handle_, staged_key_.data(), nullptr, &prior_size);
    // write_blob() stages only the current size; the prior record may be an older,
    // smaller roster record (I-158), and replacing it grows the namespace.
    if (g_group_records[slot] ? (prior != ESP_OK || !admitted_size(scope, prior_size))
                              : prior != ESP_ERR_NVS_NOT_FOUND) return fault();
    const bool grows = !g_group_records[slot] || prior_size != staged_size_;

    if (!authorize_write(scope, handle_, staged_size_, grows)) {
        staged_size_ = 0;
        staged_.fill(0);
        staged_key_.fill(0);
        return Error::io_failure;
    }
    if (!writable_) {
        nvs_handle_t writable{};
        if (!open_writable(scope, writable)) return fault();
        if (handle_ != 0) nvs_close(handle_);
        handle_ = writable;
        writable_ = true;
    }
    nvs_stats_t stats{};
    // I-149: one readback buffer outside the app-task stack, used only under the storage
    // lock (Guard above), so the four group stores share it.
    static std::array<std::uint8_t, Catalog::kMaximumSerializedBytes> actual;
    actual.fill(0);
    std::size_t size = actual.size();
    if (nvs_set_blob(handle_, staged_key_.data(), staged_.data(), staged_size_) != ESP_OK ||
        nvs_commit(handle_) != ESP_OK ||
        nvs_get_blob(handle_, staged_key_.data(), actual.data(), &size) != ESP_OK || size != staged_size_ ||
        !std::equal(actual.begin(), actual.begin() + size, staged_.begin())) return fault();
    if (!partition_stats(stats)) {
        g_media_uncertain = true;
        return fault();
    }
    if (!within_budget(scope, handle_, stats)) return fault();
    g_group_records[slot] = true;
    staged_size_ = 0;
    return Error::none;
}

GroupNvsStorage::Error GroupNvsStorage::fault() {
    good_ = false;
    staged_erase_ = false;
    staged_size_ = 0;
    staged_.fill(0);
    staged_key_.fill(0);
    return Error::io_failure;
}


DirectNvsStorage::DirectNvsStorage()
    : scopes_{{{*this, 0}, {*this, 1}, {*this, 2}, {*this, 3},
               {*this, 4}, {*this, 5}, {*this, 6}, {*this, 7}}} {
    static_assert(kScopeCount == 8);
}

DirectNvsStorage::~DirectNvsStorage() { retire(); }

bool DirectNvsStorage::ready() {
    Guard guard;
    if (retired_ || g_reset_retired || g_media_uncertain) return false;
    if (mounted_) return good_;
    if (g_direct_owner != nullptr || !PairingNvsStorage::acquire_partition()) return false;
    mounted_ = true;
    g_direct_owner = this;
    const auto status = nvs_open_from_partition(kPartition, kNamespace, NVS_READONLY, &handle_);
    good_ = status == (g_namespaces[kDirectScope] ? ESP_OK : ESP_ERR_NVS_NOT_FOUND);
    if (!good_) (void)fault();
    return good_;
}

void DirectNvsStorage::retire() {
    Guard guard;
    retired_ = true;
    good_ = false;
    clear_stage();
    cache_.clear();
    if (handle_ != 0) { nvs_close(handle_); handle_ = 0; }
    if (mounted_) {
        g_direct_owner = nullptr;
        release_partition();
        mounted_ = false;
    }
}

void DirectNvsStorage::clear_stage() {
    wipe_direct_bytes(staged_.data(), staged_size_);
    staged_size_ = 0;
    staged_key_.fill(0);
    erase_staged_ = false;
}

DirectNvsStorage::KvError DirectNvsStorage::fault() {
    g_media_uncertain = true;
    g_direct_entries.reset();
    good_ = false;
    clear_stage();
    cache_.clear();
    return KvError::io_failure;
}

DirectNvsStorage::Stats DirectNvsStorage::stats() const {
    return {cache_.hits() - hits_at_reset_, nvs_reads_, static_cast<std::uint32_t>(nvs_read_us_ / 1000),
            writes_, static_cast<std::uint32_t>(write_us_ / 1000), g_direct_scans - scans_at_reset_,
            static_cast<std::uint32_t>((g_direct_scan_us - scan_us_at_reset_) / 1000)};
}

std::optional<std::size_t> DirectNvsStorage::tracked_entries() const {
    Guard guard;
    return g_direct_entries;
}

void DirectNvsStorage::reset_stats() {
    Guard guard;
    hits_at_reset_ = cache_.hits();
    nvs_reads_ = 0;
    nvs_read_us_ = 0;
    writes_ = 0;
    write_us_ = 0;
    // Each attempt starts from one fresh scan of the namespace.
    g_direct_entries.reset();
    scans_at_reset_ = g_direct_scans;
    scan_us_at_reset_ = g_direct_scan_us;
}

DirectNvsStorage::KvError DirectNvsStorage::read_record(const char* key, bool known,
    std::uint8_t* output, std::size_t bytes) {
    std::size_t size = 0;
    const auto status = handle_ != 0 ? nvs_get_blob(handle_, key, nullptr, &size) : ESP_ERR_NVS_NOT_FOUND;
    if (status == ESP_ERR_NVS_NOT_FOUND && !known) return KvError::not_found;
    if (status != ESP_OK || !known || size != bytes ||
        nvs_get_blob(handle_, key, output, &size) != ESP_OK || size != bytes) return fault();
    return KvError::none;
}

bool DirectNvsStorage::commit_record(const char* key, bool known, const std::uint8_t* data,
                                     std::size_t bytes, bool erase) {
    const auto prior = read_record(key, known, verify_.data(), bytes);
    wipe_direct_bytes(verify_.data(), bytes);
    if (prior != (known ? KvError::none : KvError::not_found)) return false;
    if (!known && erase) return true;
    if (!authorize_write(kDirectScope, handle_, erase ? 0 : bytes, !known)) return false;
    if (!writable_) {
        nvs_handle_t writable = 0;
        if (!open_writable(kDirectScope, writable)) return false;
        if (handle_ != 0) nvs_close(handle_);
        handle_ = writable;
        writable_ = true;
    }

    // I-255: the used entries just before the write; nothing else can change
    // them until the check below, so their change is this write's alone.
    nvs_stats_t before{};
    if (!partition_stats(before)) { (void)fault(); return false; }
    const auto started_us = esp_timer_get_time();
    const auto status = erase ? nvs_erase_key(handle_, key) : nvs_set_blob(handle_, key, data, bytes);
    if (status != ESP_OK || nvs_commit(handle_) != ESP_OK) { (void)fault(); return false; }
    ++writes_;
    write_us_ += static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
    const auto observed = read_record(key, !erase, verify_.data(), bytes);
    const bool verified = erase ? observed == KvError::not_found
                                : observed == KvError::none && std::equal(data, data + bytes, verify_.begin());
    wipe_direct_bytes(verify_.data(), bytes);
    nvs_stats_t stats{};
    if (!verified || !partition_stats(stats)) { (void)fault(); return false; }
    if (g_direct_entries) {
        const auto grown = stats.used_entries >= before.used_entries;
        const auto change = grown ? stats.used_entries - before.used_entries : before.used_entries - stats.used_entries;
        if (!grown && change > *g_direct_entries) { (void)fault(); return false; }
        g_direct_entries = grown ? *g_direct_entries + change : *g_direct_entries - change;
    }
    if (!within_budget(kDirectScope, handle_, stats)) { (void)fault(); return false; }
    return true;
}

DirectNvsStorage::KvError DirectNvsStorage::read_blob(const char* partition_label, const char* namespace_name,
    const char* key, std::uint8_t* data, std::size_t capacity, std::size_t& actual) {
    Guard guard;
    actual = 0;
    if (!direct_catalog_address(partition_label, namespace_name) || key == nullptr ||
        std::strcmp(key, kCatalogKey) != 0 || data == nullptr || capacity < kCatalogBytes)
        return KvError::invalid_argument;
    if (!ready()) return KvError::io_failure;
    const auto result = read_record(key, g_direct_catalog, verify_.data(), kCatalogBytes);
    if (result == KvError::none) {
        std::copy_n(verify_.begin(), kCatalogBytes, data);
        actual = kCatalogBytes;
    }
    wipe_direct_bytes(verify_.data(), kCatalogBytes);
    return result;
}

DirectNvsStorage::KvError DirectNvsStorage::write_blob(const char* partition_label, const char* namespace_name,
    const char* key, const std::uint8_t* data, std::size_t size) {
    Guard guard;
    if (!direct_catalog_address(partition_label, namespace_name) || key == nullptr ||
        std::strcmp(key, kCatalogKey) != 0 || data == nullptr || size != kCatalogBytes)
        return KvError::invalid_argument;
    if (!ready()) return KvError::io_failure;
    if (staged_size_) return fault();
    std::copy_n(data, size, staged_.begin());
    staged_size_ = size;
    return KvError::none;
}

DirectNvsStorage::KvError DirectNvsStorage::erase_key(const char*, const char*, const char*) {
    return KvError::invalid_argument;
}

DirectNvsStorage::KvError DirectNvsStorage::commit(const char* partition_label, const char* namespace_name) {
    Guard guard;
    if (!direct_catalog_address(partition_label, namespace_name)) return KvError::invalid_argument;
    if (!ready()) return KvError::io_failure;
    if (!staged_size_) return KvError::none;
    if (staged_size_ != kCatalogBytes) return fault();
    const bool ok = commit_record(kCatalogKey, g_direct_catalog, staged_.data(), kCatalogBytes, false);
    clear_stage();
    if (ok) g_direct_catalog = true;
    return ok ? KvError::none : KvError::io_failure;
}

persistence::StorageReadResult DirectNvsStorage::read_tuple(Coordinate c,
    persistence::MutableStorageByteView out) {
    Guard guard;
    const auto tuple = direct_key(c.scope, c.generation, c.store, c.domain, c.slot);
    if (!tuple || !out.data || out.size != budget::kTupleBytes) return {Error::invalid_argument, 0};
    if (!ready()) return {Error::io_failure, 0};
    pairing_key::Key key{};
    if (!tuple->format(key)) return {Error::invalid_argument, 0};
    const auto staged_tuple = staged_size_ == out.size ? DirectKey::parse(staged_key_.data()) : std::nullopt;
    if (staged_tuple && staged_tuple->scope == c.scope && staged_tuple->generation == c.generation &&
        staged_tuple->index() == tuple->index()) {
        std::copy_n(staged_.begin(), out.size, out.data);
        return {Error::none, out.size};
    }
    // I-255 (as I-066): a verified copy of the slot, kept until this owner
    // stages, writes or erases it, and dropped on any fault or scope clear.
    CachedTuple cached{};
    if (cache_.get(key, cached)) {
        std::copy_n(cached.begin(), out.size, out.data);
        wipe_direct_bytes(cached.data(), cached.size());
        return {Error::none, out.size};
    }
    const auto started_us = esp_timer_get_time();
    ++nvs_reads_;
    const bool mapped = !c.generation || direct_attempt_slot(c.scope, tuple->generation);
    const auto status = read_record(key, mapped && direct_tuple_known(*tuple), verify_.data(), out.size);
    if (status == KvError::none) std::copy_n(verify_.begin(), out.size, out.data);
    if (status == KvError::not_found) std::fill_n(out.data, out.size, 0xff);
    wipe_direct_bytes(verify_.data(), out.size);
    nvs_read_us_ += static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
    if (status == KvError::io_failure) return {Error::io_failure, 0};
    std::copy_n(out.data, out.size, cached.begin());
    cache_.put(key, cached);
    wipe_direct_bytes(cached.data(), cached.size());
    return {Error::none, out.size};
}

bool DirectNvsStorage::stage_tuple(Coordinate c) {
    const auto tuple = direct_key(c.scope, c.generation, c.store, c.domain, c.slot, true);
    pairing_key::Key key{};
    if (!tuple || !tuple->format(key)) return false;
    cache_.drop(key);
    if (staged_size_) {
        if (staged_size_ == budget::kTupleBytes && std::strcmp(key, staged_key_.data()) == 0) return true;
        (void)fault();
        return false;
    }
    const auto status = read_record(key, direct_tuple_known(*tuple), staged_.data(), budget::kTupleBytes);
    if (status == KvError::io_failure) {
        wipe_direct_bytes(staged_.data(), budget::kTupleBytes);
        return false;
    }
    if (status == KvError::not_found) std::fill_n(staged_.begin(), budget::kTupleBytes, 0xff);
    std::copy_n(key, sizeof(key), staged_key_.begin());
    staged_size_ = budget::kTupleBytes;
    return true;
}

DirectNvsStorage::Error DirectNvsStorage::erase_tuple(Coordinate c) {
    Guard guard;
    if (!direct_key(c.scope, c.generation, c.store, c.domain, c.slot)) return Error::invalid_argument;
    if (!ready() || !stage_tuple(c)) return Error::io_failure;
    std::fill_n(staged_.begin(), staged_size_, 0xff);
    erase_staged_ = true;
    return Error::none;
}

DirectNvsStorage::Error DirectNvsStorage::write_tuple(Coordinate c, std::size_t offset,
                                                       persistence::StorageByteView in) {
    Guard guard;
    if (!direct_key(c.scope, c.generation, c.store, c.domain, c.slot) ||
        !in.data || in.size == 0 || offset > budget::kTupleBytes || in.size > budget::kTupleBytes - offset)
        return Error::invalid_argument;
    const bool had_stage = staged_size_ != 0;
    if (!ready() || !stage_tuple(c)) return Error::io_failure;
    for (std::size_t i = 0; i < in.size; ++i)
        if ((staged_[offset + i] & in.data[i]) != in.data[i]) {
            if (!had_stage) clear_stage();
            return Error::write_requires_erase;
        }
    std::copy_n(in.data, in.size, staged_.begin() + offset);
    erase_staged_ = false;
    return Error::none;
}

DirectNvsStorage::Error DirectNvsStorage::sync_tuple(Coordinate c) {
    Guard guard;
    if (!direct_key(c.scope, c.generation, c.store, c.domain, c.slot)) return Error::invalid_argument;
    if (!ready()) return Error::io_failure;
    if (!staged_size_) return Error::none;
    const auto tuple = direct_key(c.scope, c.generation, c.store, c.domain, c.slot, true);
    pairing_key::Key key{};
    if (!tuple || !tuple->format(key) || staged_size_ != budget::kTupleBytes ||
        std::strcmp(key, staged_key_.data()) != 0) {
        (void)fault();
        return Error::io_failure;
    }
    const bool known = direct_tuple_known(*tuple);
    const bool erase = erase_staged_;
    cache_.drop(key);
    const bool ok = (known || erase || direct_admits_tuple(*tuple)) &&
        commit_record(key, known, staged_.data(), staged_size_, erase);
    if (ok) {
        // commit_record read these bytes back from flash (an erase reads as 0xff).
        CachedTuple verified{};
        std::copy_n(staged_.begin(), verified.size(), verified.begin());
        cache_.put(key, verified);
        wipe_direct_bytes(verified.data(), verified.size());
    }
    clear_stage();
    if (ok && known == erase) direct_record_tuple(*tuple, !erase);
    return ok ? Error::none : Error::io_failure;
}

bool DirectNvsStorage::clear_scope(std::size_t slot) {
    Guard guard;
    if (slot >= scopes_.size() || !ready() || staged_size_) return false;
    cache_.clear();
    const auto scope = static_cast<unsigned>(slot);
    const auto clear = [this, scope](unsigned physical, unsigned generation, const DirectCoordinates& known) {
        for (unsigned i = 0; i < known.size(); ++i) {
            if (!known[i]) continue;
            constexpr unsigned domains = pairing_key::kDomains;
            constexpr unsigned slots = pairing_key::kSlots;
            const DirectKey tuple{scope, physical, generation, i / (domains * slots), (i / slots) % domains,
                                  i % slots};
            pairing_key::Key key{};
            if (!tuple.format(key) || !commit_record(key, true, nullptr, budget::kTupleBytes, true)) return false;
            direct_record_tuple(tuple, false);
        }
        return true;
    };
    if (!clear(0, 0, g_direct_fixed[slot].known)) return false;
    for (unsigned i = 0; i < g_direct_attempts.size(); ++i) {
        const auto& attempt = g_direct_attempts[i];
        if (attempt.generation && attempt.scope == scope && !clear(i + 1, attempt.generation, attempt.known))
            return false;
    }
    return true;
}

DirectNvsStorage::Scope::Scope(DirectNvsStorage& owner, unsigned slot)
    : owner_(owner), slot_(slot), denied_(*this, kDirectStoreCount),
      external_{{{*this, static_cast<unsigned>(Store::journal)}, {*this, static_cast<unsigned>(Store::binding)},
                  {*this, static_cast<unsigned>(Store::boot)}, {*this, static_cast<unsigned>(Store::f5_state)},
                  {*this, static_cast<unsigned>(Store::f5_state_tail)},
                  {*this, static_cast<unsigned>(Store::completion)}}} {}

persistence::PersistentStorage& DirectNvsStorage::Scope::external(Store store) {
    switch (store) {
    case Store::journal: return external_[0];
    case Store::binding: return external_[1];
    case Store::boot: return external_[2];
    case Store::f5_state: return external_[3];
    case Store::f5_state_tail: return external_[4];
    case Store::completion: return external_[5];
    default: return denied_;
    }
}

persistence::PersistentStorage* DirectNvsStorage::Scope::archive_storage(std::uint64_t generation) {
    Guard guard;
    if (generation == 0 || generation > archives_.size() || !owner_.ready()) return nullptr;
    auto& view = archives_[static_cast<std::size_t>(generation - 1)];
    if (!view) view.emplace(*this, static_cast<unsigned>(Store::completion), generation);
    return &*view;
}

persistence::StorageReadResult DirectNvsStorage::Scope::read(std::uint64_t g, Namespace n, Domain d,
    std::size_t s, persistence::MutableStorageByteView out) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return {Error::invalid_argument, 0};
    return owner_.read_tuple({slot_, g, static_cast<unsigned>(n), d, s}, out);
}

DirectNvsStorage::Error DirectNvsStorage::Scope::erase(std::uint64_t g, Namespace n, Domain d, std::size_t s) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return Error::invalid_argument;
    return owner_.erase_tuple({slot_, g, static_cast<unsigned>(n), d, s});
}

DirectNvsStorage::Error DirectNvsStorage::Scope::write(std::uint64_t g, Namespace n, Domain d,
    std::size_t s, std::size_t offset, persistence::StorageByteView in) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return Error::invalid_argument;
    return owner_.write_tuple({slot_, g, static_cast<unsigned>(n), d, s}, offset, in);
}

DirectNvsStorage::Error DirectNvsStorage::Scope::sync(std::uint64_t g, Namespace n, Domain d, std::size_t s) {
    if (static_cast<unsigned>(n) >= static_cast<unsigned>(Namespace::count)) return Error::invalid_argument;
    return owner_.sync_tuple({slot_, g, static_cast<unsigned>(n), d, s});
}

persistence::StorageReadResult DirectNvsStorage::Scope::View::read_slot(Domain d, std::size_t s,
    persistence::MutableStorageByteView out) {
    return scope_.owner_.read_tuple({scope_.slot_, generation_, store_, d, s}, out);
}

DirectNvsStorage::Error DirectNvsStorage::Scope::View::erase_slot(Domain d, std::size_t s) {
    return scope_.owner_.erase_tuple({scope_.slot_, generation_, store_, d, s});
}

DirectNvsStorage::Error DirectNvsStorage::Scope::View::write_slot(Domain d, std::size_t s, std::size_t offset,
    persistence::StorageByteView in) {
    return scope_.owner_.write_tuple({scope_.slot_, generation_, store_, d, s}, offset, in);
}

DirectNvsStorage::Error DirectNvsStorage::Scope::View::sync_slot(Domain d, std::size_t s) {
#if defined(OPENTRAIL_F12_CUT_TEST) && OPENTRAIL_F12_CUT_TEST
    const auto result = scope_.owner_.sync_tuple({scope_.slot_, generation_, store_, d, s});
    if (result == Error::none) persistence::f12_cut_point(*this, d, persistence::CutPath::direct_chat, store_, s,
                                                         scope_.slot_ * 1000U + static_cast<unsigned>(generation_));
    return result;
#else
    return scope_.owner_.sync_tuple({scope_.slot_, generation_, store_, d, s});
#endif
}
}  // namespace opentrail::target::heltec_v4_bench
