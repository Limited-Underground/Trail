// The real first-start identity code, identity store, NVS adapter and reset
// boot check; only ESP-IDF storage is simulated. A power cut freezes the disk:
// from that moment every storage call fails and changes nothing, so what the
// next start finds is what had reached the disk.
#define OPENTRAIL_IDENTITY_NVS_FIXTURE_ONLY
#define nvs_open fixture_nvs_open
#define nvs_set_blob fixture_nvs_set_blob
#define nvs_commit fixture_nvs_commit
#define ble_store_iterate fixture_ble_store_iterate
#define ble_store_clear fixture_ble_store_clear
#include "enrollment_identity_nvs_tests.cpp"
#undef nvs_open
#undef nvs_set_blob
#undef nvs_commit
#undef ble_store_iterate
#undef ble_store_clear
#include "first_enrollment_identity.hpp"
#include "direct_trust_storage.hpp"
#include "direct_nvs_storage.hpp"
#include "pairing_nvs_storage.hpp"
#include "nvs_flash.h"
#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/enrollment_commit_coordinator.hpp"
#include "opentrail/group_kept_inbox.hpp"
#include "opentrail/group_kept_outbox.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/group_receive_state.hpp"
#include "opentrail/pairing_completion_journal.hpp"
#include <memory>
#include "heltec_enrollment_identity_owner.hpp"
#include "opentrail/device_factory_reset_executor.hpp"

int cut_at = 0;  // the point to cut at, from 1; 0: never
int points = 0;  // points passed: before and after each open, set and commit of a save
bool dead = false;
bool cut_here() {
    if (cut_at != 0 && ++points == cut_at) dead = true;
    return dead;
}

esp_err_t nvs_open(const char* name, int mode, nvs_handle_t* handle) {
    if (dead) return ESP_FAIL;
    if (mode != NVS_READWRITE) return fixture_nvs_open(name, mode, handle);
    if (cut_here()) return ESP_FAIL;
    const auto opened = fixture_nvs_open(name, mode, handle);  // makes the namespace
    if (opened == ESP_OK && cut_here()) {
        nvs_close(*handle);
        *handle = 0;
        return ESP_FAIL;
    }
    return opened;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* data, std::size_t size) {
    if (cut_here()) return ESP_FAIL;
    const auto set = fixture_nvs_set_blob(handle, key, data, size);
    if (set == ESP_OK && cut_here()) {
        // ESP-IDF may already have written the value at set, before the commit.
        disk[handles.at(handle).name] = handles.at(handle).staged;
        return ESP_FAIL;
    }
    return set;
}
esp_err_t nvs_commit(nvs_handle_t handle) {
    if (cut_here()) return ESP_FAIL;
    const auto committed = fixture_nvs_commit(handle);
    return cut_here() ? ESP_FAIL : committed;
}

// The phone's Bluetooth bond, and the records in the ot_state partition.
int bonds_stored = 0;
int ble_store_iterate(int type, int (*callback)(int, ble_store_value*, void*), void* cookie) {
    if (bonds_stored != 0) {
        ble_store_value value{};
        (void)callback(type, &value, cookie);
    }
    return 0;
}
int ble_store_clear() { bonds_stored = 0; return 0; }
// ot_state's namespaces are "ot_state/<name>" on the fixture's disk. As in
// ESP-IDF, the iterator finds entries; a namespace without one is not an entry.
const std::string kStatePrefix = "ot_state/";
constexpr char kState[] = "ot_state/ot_group_rost";
bool state_space(const std::string& name) { return name.compare(0, kStatePrefix.size(), kStatePrefix) == 0; }
int state_error = 0;
esp_err_t nvs_entry_find(const char* label, const char* space, nvs_type_t, nvs_iterator_t* entry) {
    assert(std::string(label) == "ot_state" && space == nullptr);
    *entry = nullptr;
    if (dead) return ESP_FAIL;
    if (state_error != 0) return state_error;
    for (auto& records : disk) {
        if (!state_space(records.first) || records.second.empty()) continue;
        *entry = new Iterator{records.first, records.second.begin()};
        return ESP_OK;
    }
    return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_open_from_partition(const char* label, const char* name, int mode, nvs_handle_t* handle) {
    assert(std::string(label) == "ot_state");
    return fixture_nvs_open((kStatePrefix + name).c_str(), mode, handle);
}
esp_err_t nvs_get_stats(const char* label, nvs_stats_t* out) {
    assert(std::string(label) == "ot_state");
    *out = {};
    for (const auto& records : disk) {
        if (!state_space(records.first)) continue;
        ++out->namespace_count;
        out->used_entries += 1 + records.second.size();
    }
    out->total_entries = target::heltec_v4_bench::PairingNvsStorage::kTotalEntries;
    out->free_entries = out->total_entries - out->used_entries;
    out->available_entries = out->free_entries - 126;
    return ESP_OK;
}
esp_err_t nvs_flash_init_partition_ptr(const esp_partition_t*) { return ESP_OK; }
esp_err_t nvs_flash_deinit_partition(const char*) { return ESP_OK; }
std::int64_t esp_timer_get_time() { static std::int64_t now = 0; return ++now; }

using Owner = HeltecEnrollmentIdentityOwner;
using Key = opentrail::identity::roster::PublicKey;

// A different seed every time it is asked, so a second identity is never equal.
struct Random final : security::SecureRandomSource {
    security::EntropyState ready = security::EntropyState::ready;
    bool fail = false;
    unsigned fills = 0;
    security::EntropyState state() const override { return ready; }
    security::RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        if (fail) return {security::RandomFillError::entropy_failed, 0};
        ++fills;
        for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(i * 7 + fills);
        return {security::RandomFillError::none, size};
    }
};

Bytes* record() {
    auto space = disk.find(kEnrollmentIdentityStorageNamespace);
    if (space == disk.end()) return nullptr;
    auto entry = space->second.find(kEnrollmentIdentityStorageKey);
    return entry == space->second.end() ? nullptr : &entry->second.bytes;
}
bool stored_key(Key& out) {
    Owner owner;
    return owner.load() == Owner::State::ready && owner.read_group_roster_key(out);
}
std::map<std::string, std::map<std::string, Bytes>> snapshot() {
    std::map<std::string, std::map<std::string, Bytes>> out;
    for (const auto& space : disk) {
        out[space.first];
        for (const auto& entry : space.second) out[space.first][entry.first] = entry.second.bytes;
    }
    return out;
}
void start() { reset(); cut_at = points = 0; dead = false; bonds_stored = state_error = 0; }

// A board its phone has paired with: the owner record, the bond and a region.
void start_owned() {
    start();
    disk["ot_v1_owner"]["owner"] = {Bytes(8, 0x31)};
    disk["ot_region_v1"]["region"] = {Bytes(8, 0x32)};
    bonds_stored = 1;
}
void owned_refused(FirstIdentity expected, bool held = false) {
    Random random;
    const auto before = snapshot();
    const auto written = sets;
    assert(ensure_owned_enrollment_identity(random, held) == expected);
    assert(random.fills == 0 && sets == written && erases == 0 && snapshot() == before);
}
void owned_created() {
    Random random;
    assert(ensure_owned_enrollment_identity(random, false) == FirstIdentity::created && random.fills == 1);
}

// A refusal: this result, no random asked for, nothing written.
void refused(FirstIdentity expected, bool blank = true) {
    Random random;
    const auto before = snapshot();
    const auto written = sets;
    assert(ensure_first_enrollment_identity(random, blank) == expected);
    assert(first_enrollment_identity_result() == expected);
    assert(random.fills == 0 && sets == written && erases == 0 && snapshot() == before);
}

struct Boot {
    HeltecV4FactoryResetMarkerStorage marker;
    HeltecV4FactoryResetUserDomainStorage user;
    HeltecV4FactoryResetNimbleBondStorage bonds;
    companion::DeviceFactoryResetExecutor executor;
    explicit Boot(bool server_run) : executor(marker, user, bonds, server_run) { bonds.set_store_access_ready(true); }
};

// The next start of a board with a screen: the strict check, with its phone.
void starts_with_its_phone() {
    Boot board(false);
    const auto restored = board.executor.restore();
    assert(restored.accepted() && restored.phase == companion::DeviceFactoryResetPhase::idle_old_state);
    assert(bonds_stored == 1 && !disk["ot_v1_owner"].empty());
}
bool use_static(void* used, const std::array<std::uint8_t, 32>&) { *static_cast<bool*>(used) = true; return true; }

// The chat owner's radio and pairing: nothing here may be asked to pair.
class NoPairing final : public companion::DirectPairingPort, public companion::DirectPacketPort {
public:
    bool begin(const companion::SelectedEnrollmentRequest&, std::size_t) override { return false; }
    std::optional<companion::DirectBinding> reviewed(const companion::SelectedEnrollmentRequest&) override { return {}; }
    bool commit_local_vote(const companion::SelectedEnrollmentRequest&, const companion::DirectBinding&) override { return false; }
    bool peer_committed(const companion::SelectedEnrollmentRequest&, const companion::DirectBinding&) override { return false; }
    bool failed(const companion::SelectedEnrollmentRequest&) override { return true; }
    void cancel(const companion::SelectedEnrollmentRequest&) override {}
    bool retire_scope(std::size_t, const companion::DirectBinding&) override { return false; }
    std::uint64_t ready_session(const companion::DirectBinding&) const override { return 0; }
    bool claim(const companion::DirectIdentity&, std::uint64_t) override { return false; }
    bool quiesce_and_retire(const companion::DirectIdentity&, std::uint64_t) override { return false; }
};

// One start of a board without an identity on its real ot_state storage: all
// that its start, a connected phone and refused group and chat commands use.
struct Session {
    using Pairing = target::heltec_v4_bench::PairingNvsStorage;
    using Direct = target::heltec_v4_bench::DirectNvsStorage;
    using Group = target::heltec_v4_bench::GroupNvsStorage;
    NoPairing ports;
    std::unique_ptr<Pairing> pairing;
    std::unique_ptr<Direct> direct;
    std::vector<std::unique_ptr<Group>> stores;

    Session() {
        {
            // BoardMessagingRuntime::begin(): no board pair, the mount goes back.
            const auto probe = std::make_unique<Pairing>();
            assert(probe->ready() && probe->board_pair_history_absent());
        }
        pairing = std::make_unique<Pairing>();
        assert(pairing->ready() && target::heltec_v4_bench::register_pairing_storage(pairing.get()));
        {
            // What a pairing opens before it makes the identity.
            PairingCompletionJournal votes(pairing->external(Pairing::Store::completion));
            assert(votes.initialize() && votes.snapshot().phase == PairingCompletionPhase::none);
            EnrollmentCommitCoordinator journal(pairing->external(Pairing::Store::journal));
            assert(journal.initialize() && journal.state() == EnrollmentJournalState::empty);
        }
        direct = std::make_unique<Direct>();
        assert(direct->ready());
        {
            companion::DirectConversationOwner chats(*direct, ports, ports);
            companion::DirectIdentity stranger{};
            stranger.fill(0x61);
            assert(chats.load() && chats.finish_pending_retirements());
            assert(chats.block_key(stranger) == companion::DirectResult::refused);
            assert(chats.unblock(stranger) == companion::DirectResult::stale);
        }
        for (std::size_t slot = 0; slot < Direct::kScopeCount; ++slot) assert(direct->clear_scope(slot));
        for (const auto store : {Group::Store::roster, Group::Store::catalog, Group::Store::join,
                                 Group::Store::qr_receipts, Group::Store::qr_pair_keys, Group::Store::qr_lanes,
                                 Group::Store::numbers, Group::Store::receive, Group::Store::pair_records,
                                 Group::Store::pair_lanes, Group::Store::inbox, Group::Store::outbox,
                                 Group::Store::direct_inbox, Group::Store::direct_outbox,
                                 Group::Store::direct_state}) {
            stores.push_back(std::make_unique<Group>(store));
            assert(stores.back()->ready());
        }
        identity::roster::GroupName group{};
        group.group_id = 7;
        group.admin.fill(0x31);
        identity::roster::Fingerprint local{};
        local.fill(0x41);
        std::size_t free = 0, missing = 0;
        assert(delivery::GroupMessageNumbers::census(*stores[6], local, &group, 1, free, missing) ==
               delivery::GroupMessageNumberError::none);
        assert(delivery::GroupReceiveState::census(*stores[7], local, &group, 1, free, missing) ==
               delivery::GroupReceiveStateError::none);
        delivery::GroupKeptInbox inbox(*stores[10]);
        delivery::GroupKeptOutbox outbox(*stores[11]);
        assert(inbox.load() == delivery::GroupKeptInboxError::none &&
               outbox.load() == delivery::GroupKeptOutboxError::none);
    }
};

// I-515: a new user's board. Several starts and an update pass before the phone
// first asks about groups; nothing of that may look like an earlier identity.
unsigned new_user_groups() {
    unsigned groups = 0;
    start_owned();
    // Before the start check has passed there is nothing to ask.
    owned_refused(FirstIdentity::unreadable);
    assert(load_retained_enrollment_identity() == Owner::State::absent);
    ++groups;
    for (int starts = 0; starts < 3; ++starts) {
        const Session session;
        assert(sets == 0 && commits == 0 && erases == 0);
        // The pairing storage makes its namespace at every start, no entry.
        assert(disk.count("ot_state/ot_pair") == 1 && disk["ot_state/ot_pair"].empty());
        starts_with_its_phone();
    }
    // A signed USB update keeps its generation in default NVS, not in ot_state.
    disk["ot_update"]["floor"] = {Bytes(4, 2)};
    {
        const Session updated;
        owned_created();
        Key key{};
        assert(read_retained_group_roster_key(key));
        owned_refused(FirstIdentity::kept);
        starts_with_its_phone();
    }
    { const Session next; owned_refused(FirstIdentity::kept); }
    ++groups;
    // The same board after one real record: an earlier identity was lost.
    start_owned();
    {
        const Session session;
        auto& votes = session.pairing->external(Session::Pairing::Store::completion);
        const std::uint8_t byte = 0x7f;
        assert(votes.write_slot(StorageDomain::protocol_state, 0, 0, {&byte, 1}) == StorageError::none &&
               votes.sync_slot(StorageDomain::protocol_state, 0) == StorageError::none);
        owned_refused(FirstIdentity::missing);
    }
    ++groups;
    return groups;
}

// I-515: a board with a screen, when its owner's phone asks about groups.
unsigned owned_board_groups() {
    unsigned groups = 0;
    Key key{}, again{};
    start_owned();
    // A group, an invite, a join on either side and people nearby all read the
    // key this way. Background reads find none and never make one.
    bool used = false;
    {
        const auto before = snapshot();
        for (int i = 0; i < 100; ++i)
            assert(!read_retained_group_roster_key(key) && !use_retained_group_join_static(use_static, &used));
        assert(snapshot() == before && sets == 0 && !used);
    }
    ++groups;
    // Held by a pairing or a chat: it cannot be read, which is not "none".
    owned_refused(FirstIdentity::busy, true);
    ++groups;
    // The phone asks: made once, and at once usable to create and to join.
    owned_created();
    assert(read_retained_group_roster_key(key) && stored_key(again) && again == key);
    assert(use_retained_group_join_static(use_static, &used) && used);
    owned_refused(FirstIdentity::kept);
    starts_with_its_phone();
    ++groups;
    // A later first pairing keeps it.
    {
        const auto made = *record();
        EnrollmentIdentityNvsStorage storage;
        Random random;
        EnrollmentIdentityStore pairing(storage, random);
        assert(pairing.initialize() && random.fills == 0 && *record() == made);
    }
    ++groups;
    // An update of a board that has one, with and without groups: unchanged.
    disk[kState]["roster"] = {Bytes(8, 1)};
    disk[kDirectTrustNvsNamespace]["e00"] = {Bytes(8, 1)};
    owned_refused(FirstIdentity::kept);
    owned_refused(FirstIdentity::busy, true);
    starts_with_its_phone();
    assert(read_retained_group_roster_key(again) && again == key);
    ++groups;

    // Something stored belongs to an identity that is gone: never a new one.
    start_owned();
    disk[kState]["roster"] = {Bytes(8, 1)};
    owned_refused(FirstIdentity::missing);
    for (const char* contact : {"e00", "e31", "record_v1"}) {
        start_owned();
        disk[kDirectTrustNvsNamespace]["hdr"] = {Bytes(16, 1)};
        disk[kDirectTrustNvsNamespace][contact] = {Bytes(8, 1)};
        owned_refused(FirstIdentity::missing);
    }
    ++groups;
    // The "contacts only" choice alone is not a contact.
    start_owned();
    disk[kDirectTrustNvsNamespace]["hdr"] = {Bytes(16, 1)};
    owned_created();
    ++groups;
    // Any of the three storages unreadable, or a damaged record: nothing written.
    for (int fault = 0; fault < 5; ++fault) {
        start_owned();
        disk[kDirectTrustNvsNamespace]["hdr"] = {Bytes(16, 1)};
        switch (fault) {
            case 0: state_error = ESP_FAIL; break;
            case 1: error_namespace = kDirectTrustNvsNamespace; open_error = ESP_FAIL; break;
            case 2: error_namespace = kEnrollmentIdentityStorageNamespace; open_error = ESP_FAIL; break;
            case 3: iteration_error = ESP_FAIL; break;
            case 4: disk[kEnrollmentIdentityStorageNamespace][kEnrollmentIdentityStorageKey] = {Bytes(64, 0x5a)}; break;
        }
        owned_refused(FirstIdentity::unreadable);
    }
    start_owned();
    disk[kHeltecV4FactoryResetMarkerNamespace]["record_v1"] = {Bytes(16, 1)};
    owned_refused(FirstIdentity::unreadable);
    ++groups;
    start_owned();
    {
        Random random;
        random.ready = security::EntropyState::not_ready;
        const auto before = snapshot();
        assert(ensure_owned_enrollment_identity(random, false) == FirstIdentity::failed && snapshot() == before);
    }
    owned_created();
    ++groups;

    // Factory reset, a phone pairs again, and its first act is a group.
    start_owned();
    owned_created();
    assert(stored_key(key));
    {
        Boot board(false);
        assert(board.executor.restore().accepted() && board.executor.begin().accepted());
        assert(board.executor.continue_cleanup().accepted());
        Boot next(false);
        assert(next.executor.restore().phase == companion::DeviceFactoryResetPhase::idle_unowned);
    }
    assert(record() == nullptr && !read_retained_group_roster_key(again));
    disk["ot_v1_owner"]["owner"] = {Bytes(8, 0x41)};
    bonds_stored = 1;
    {
        Random random;
        random.fills = 7;  // other random bytes than the first time
        assert(ensure_owned_enrollment_identity(random, false) == FirstIdentity::created);
    }
    assert(read_retained_group_roster_key(again) && again != key);
    starts_with_its_phone();
    ++groups;

    // Power cut before and after every storage call of the first save. The
    // board always starts and keeps its phone. Then it has the identity, makes
    // it when the phone asks again, or keeps groups off until a factory reset.
    unsigned created = 0, kept = 0, stopped = 0;
    int cuts = 0;
    for (;; ++cuts) {
        start_owned();
        Random random;
        cut_at = cuts + 1;
        (void)ensure_owned_enrollment_identity(random, false);
        if (!dead) break;
        cut_at = 0;
        dead = false;
        assert(handles.empty());
        starts_with_its_phone();
        const auto left = snapshot();
        const auto seeds = random.fills;
        const auto next = ensure_owned_enrollment_identity(random, false);
        starts_with_its_phone();
        if (next == FirstIdentity::created) {
            assert(seeds == 0 && random.fills == 1);
            ++created;
        } else if (next == FirstIdentity::kept) {
            assert(random.fills == seeds && snapshot() == left);
            ++kept;
        } else {
            assert(next == FirstIdentity::unreadable && random.fills == seeds && snapshot() == left);
            ++stopped;
            // What the person can do: a factory reset, then pair the phone again.
            Boot board(false);
            assert(board.executor.restore().accepted() && board.executor.begin().accepted());
            assert(board.executor.continue_cleanup().accepted());
            Boot fresh(false);
            assert(fresh.executor.restore().phase == companion::DeviceFactoryResetPhase::idle_unowned);
            disk["ot_v1_owner"]["owner"] = {Bytes(8, 0x41)};
            bonds_stored = 1;
            erases = 0;
            owned_created();
        }
    }
    std::cerr << "owned cuts=" << cuts << " created=" << created << " kept=" << kept << " stopped=" << stopped << '\n';
    // Made at the next question after cuts 1 to 3 (nothing written yet) and 5
    // (before the commit, the value not on the disk yet).
    assert(cuts == 18 && created == 4 && kept >= 1 && created + kept + stopped == 18U);
    ++groups;
    // A contained stack or a reset under way ends it for this start.
    start_owned();
    retire_retained_enrollment_identity();
    owned_refused(FirstIdentity::unreadable);
    ++groups;
    return groups;
}

int main() {
    using Phase = companion::DeviceFactoryResetPhase;
    // First: a factory reset ends the ot_state storage for this process.
    unsigned groups = new_user_groups();
    Key first{}, again{};

    // Never used: made once, read back, and usable by the retained owner.
    start();
    {
        Random random;
        assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::created && random.fills == 1);
        assert(stored_key(first));
    }
    ++groups;
    // Every later start keeps it, byte for byte, whatever the caller believes.
    for (const bool blank : {false, true}) refused(FirstIdentity::kept, blank);
    assert(stored_key(again) && again == first);
    ++groups;
    // The record is the one a pairing would have written with the same random.
    {
        const auto made = *record();
        start();
        EnrollmentIdentityNvsStorage storage;
        Random random;
        EnrollmentIdentityStore pairing(storage, random);
        assert(pairing.initialize() && *record() == made);
    }
    ++groups;

    // Not blank elsewhere (groups, region, a bond): the identity was lost, not absent.
    start();
    refused(FirstIdentity::missing, false);
    ++groups;
    // NVS drops a damaged entry: the namespace is there, its record is gone.
    start();
    disk[kEnrollmentIdentityStorageNamespace];
    refused(FirstIdentity::missing);
    ++groups;
    // Any read failure: open, inventory, get, short read.
    for (int fault = 0; fault < 4; ++fault) {
        for (const bool stored : {false, true}) {
            start();
            if (stored) { Random random; assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::created); }
            else disk[kEnrollmentIdentityStorageNamespace][kEnrollmentIdentityStorageKey] = {Bytes(64, 0xff)};
            error_namespace = kEnrollmentIdentityStorageNamespace;
            switch (fault) {
                case 0: open_error = ESP_FAIL; break;
                case 1: iteration_error = ESP_FAIL; break;
                case 2: get_error = ESP_FAIL; break;
                case 3: short_read = true; break;
            }
            refused(FirstIdentity::unreadable);
        }
    }
    // The same open failure on a store that was never used.
    start();
    error_namespace = kEnrollmentIdentityStorageNamespace;
    open_error = ESP_ERR_NVS_NOT_INITIALIZED;
    refused(FirstIdentity::unreadable);
    ++groups;
    // Every single damaged bit of a stored identity, a wrong size, a wrong type,
    // a stray entry beside it and a reset under way.
    start();
    {
        Random random;
        assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::created);
        const auto good = *record();
        for (std::size_t bit = 0; bit < good.size() * 8; ++bit) {
            *record() = good;
            (*record())[bit / 8] ^= static_cast<std::uint8_t>(1U << (bit % 8));
            refused(FirstIdentity::unreadable);
        }
        *record() = Bytes(63, 0xff);
        refused(FirstIdentity::unreadable);
        *record() = good;
        disk[kEnrollmentIdentityStorageNamespace][kEnrollmentIdentityStorageKey].type = 99;
        refused(FirstIdentity::unreadable);
        disk[kEnrollmentIdentityStorageNamespace][kEnrollmentIdentityStorageKey].type = NVS_TYPE_BLOB;
        disk[kEnrollmentIdentityStorageNamespace]["extra"] = {Bytes(1, 0)};
        refused(FirstIdentity::unreadable);
        disk[kEnrollmentIdentityStorageNamespace].erase("extra");
        disk[kHeltecV4FactoryResetMarkerNamespace]["record_v1"] = {Bytes(16, 1)};
        refused(FirstIdentity::unreadable);
        disk.erase(kHeltecV4FactoryResetMarkerNamespace);
        refused(FirstIdentity::kept);
    }
    ++groups;
    // No random source yet: nothing is written, so a later start can still do it.
    start();
    {
        Random random;
        random.ready = security::EntropyState::not_ready;
        assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::failed && disk.empty() && sets == 0);
        random.ready = security::EntropyState::ready;
        assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::created);
    }
    // The random source or the save fails part way: failed now, never retried.
    for (int fault = 0; fault < 3; ++fault) {
        start();
        Random random;
        random.fail = fault == 0;
        if (fault == 1) corrupt_commit = true;
        if (fault == 2) { set_error = ESP_FAIL; set_failure_applies = true; }
        assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::failed);
        corrupt_commit = false;
        set_error = 0;
        Key none{};
        assert(!stored_key(none));
        refused(FirstIdentity::unreadable);
    }
    ++groups;

    // Power cut before and after every storage call of the first save. The next start either still finds nothing at all and
    // makes the identity, keeps the finished one, or refuses for good. It never
    // makes a second identity over a first.
    unsigned created = 0, kept = 0, stopped = 0;
    int cuts = 0;
    for (;; ++cuts) {
        start();
        Random random;
        cut_at = cuts + 1;
        (void)ensure_first_enrollment_identity(random, true);
        if (!dead) break;
        cut_at = 0;
        dead = false;
        assert(handles.empty());
        const auto left = snapshot();
        const auto seeds = random.fills;
        const auto next = ensure_first_enrollment_identity(random, true);
        if (left.empty()) {
            assert(next == FirstIdentity::created && seeds == 0 && random.fills == 1);
            ++created;
        } else if (next == FirstIdentity::kept) {
            assert(random.fills == seeds && seeds == 1 && snapshot() == left);
            ++kept;
        } else {
            assert((next == FirstIdentity::missing || next == FirstIdentity::unreadable) &&
                   random.fills == seeds && snapshot() == left);
            Key none{};
            assert(!stored_key(none));
            refused(next);  // and so on every start after it
            ++stopped;
        }
    }
    // Three saves (mark, seed, finished), each an open, a set and a commit, cut on both sides.
    assert(cuts == 18 && created == 1 && kept >= 1 && stopped >= 1 && created + kept + stopped == 18U);
    ++groups;

    // The boot check: with its own identity and no Bluetooth bond, only a board
    // run by its server starts again; before that, both see a blank board.
    start();
    for (const bool server_run : {false, true}) {
        Boot boot(server_run);
        assert(boot.executor.restore().phase == Phase::idle_unowned);
    }
    {
        Random random;
        assert(ensure_first_enrollment_identity(random, true) == FirstIdentity::created);
        Boot phone_board(false);
        assert(!phone_board.executor.restore().accepted());
        Boot server_board(true);
        const auto restored = server_board.executor.restore();
        assert(restored.accepted() && restored.phase == Phase::idle_old_state);
        refused(FirstIdentity::kept, restored.phase == Phase::idle_unowned);
    }
    ++groups;
    // A factory reset removes it and leaves the emptied namespace: no new one by itself.
    {
        HeltecV4FactoryResetUserDomainStorage user;
        assert(user.erase_all_and_verify_absent().verified_absent);
        erases = 0;
        refused(FirstIdentity::missing);
    }
    ++groups;
    groups += owned_board_groups();
    assert(handles.empty());
    std::cout << "PASS " << groups << " first-start identity groups\n";
}
