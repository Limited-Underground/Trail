// The real first-start identity code, identity store, NVS adapter and reset
// boot check; only ESP-IDF storage is simulated. A power cut freezes the disk:
// from that moment every storage call fails and changes nothing, so what the
// next start finds is what had reached the disk.
#define OPENTRAIL_IDENTITY_NVS_FIXTURE_ONLY
#define nvs_open fixture_nvs_open
#define nvs_set_blob fixture_nvs_set_blob
#define nvs_commit fixture_nvs_commit
#include "enrollment_identity_nvs_tests.cpp"
#undef nvs_open
#undef nvs_set_blob
#undef nvs_commit
#include "first_enrollment_identity.hpp"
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
void start() { reset(); cut_at = points = 0; dead = false; }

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

int main() {
    using Phase = companion::DeviceFactoryResetPhase;
    unsigned groups = 0;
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
    assert(handles.empty());
    std::cout << "PASS " << groups << " first-start identity groups\n";
}
