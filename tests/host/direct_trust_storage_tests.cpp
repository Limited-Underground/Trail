// I-373 (bench 2026-12-14): the board's trust record in default NVS, with a
// fake that keeps ESP-IDF NVS's space rules: 32-byte entries, a blob costs
// its index, a header and its data entries, and a new copy is written before
// the old one is dropped. Default NVS on the bench board is three 4 KB pages
// (one kept free for garbage collection) shared with the PHY calibration and
// the BLE bonds. One 2.4 KB blob of the whole record fit once; every later
// write failed, so the contact secret's halves were never kept.
#include "direct_trust_storage.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "nvs.h"
#include "opentrail/direct_trust.hpp"

using namespace opentrail;
using companion::DirectTrust;
using companion::DirectTrustHalf;
using companion::DirectTrustKey;

namespace {
const char* scenario = "setup";
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::cerr << "FAIL " << scenario << " at line " << line << ": " << what << '\n';
    std::exit(1);
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

// Two usable pages of 126 entries; the third is kept free for compaction.
constexpr std::size_t kUsableEntries = 2 * 126;
std::size_t others = 0;  // entries the PHY calibration, the bonds and the rest hold
std::map<std::string, std::vector<std::uint8_t>> keys;
unsigned sets = 0, erases = 0;
bool open_fails = false;
// A power cut: after this many more writes (sets or erases), nothing else
// reaches the flash (-1: never).
int cut_after = -1;
bool cut() {
    if (cut_after < 0) return false;
    if (cut_after == 0) return true;
    --cut_after;
    return false;
}

std::size_t cost(std::size_t bytes) { return 2 + (bytes + 31) / 32; }  // index, header, data
std::size_t used() {
    std::size_t total = others;
    for (const auto& [k, v] : keys) total += cost(v.size());
    return total;
}
void reset(std::size_t other_entries) {
    keys.clear();
    others = other_entries;
    sets = erases = 0;
    open_fails = false;
    cut_after = -1;
}

DirectTrustKey key(std::uint8_t n) {
    DirectTrustKey k{};
    k.fill(n);
    return k;
}
DirectTrustHalf half(std::uint8_t n) {
    DirectTrustHalf h{};
    h.fill(n);
    return h;
}
}  // namespace

esp_err_t nvs_open(const char* space, int, nvs_handle_t* handle) {
    CHECK(std::strcmp(space, targets::heltec_v4_bench::kDirectTrustNvsNamespace) == 0);
    if (open_fails) return ESP_FAIL;
    *handle = 7;
    return ESP_OK;
}
void nvs_close(nvs_handle_t handle) { CHECK(handle == 7); }
esp_err_t nvs_get_blob(nvs_handle_t, const char* key_name, void* out, std::size_t* size) {
    const auto found = keys.find(key_name);
    if (found == keys.end()) return ESP_ERR_NVS_NOT_FOUND;
    if (out == nullptr) {
        *size = found->second.size();
        return ESP_OK;
    }
    if (*size < found->second.size()) return ESP_ERR_NVS_INVALID_LENGTH;
    std::memcpy(out, found->second.data(), found->second.size());
    *size = found->second.size();
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t, const char* key_name, const void* data, std::size_t size) {
    ++sets;
    if (cut()) return ESP_FAIL;
    // The new copy is written whole before the old one goes.
    if (used() + cost(size) > kUsableEntries) return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    keys[key_name] = std::vector<std::uint8_t>(bytes, bytes + size);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char* key_name) {
    ++erases;
    if (cut()) return ESP_FAIL;
    return keys.erase(key_name) ? ESP_OK : ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }

namespace {
auto& storage() { return targets::heltec_v4_bench::direct_trust_storage(); }

// The bench board's default NVS: PHY calibration (1904 B, 62 entries), two
// bonds and the small records: about 150 entries already held.
constexpr std::size_t kBenchOthers = 150;

// What the old single-blob layout did on the same NVS: the first write fit,
// the next one could not (two copies of 78 entries).
void the_single_blob_needed_twice_the_room() {
    scenario = "the earlier single blob";
    reset(kBenchOthers);
    std::vector<std::uint8_t> record(DirectTrust::kRecordBytes, 1);
    CHECK(nvs_set_blob(7, "record_v1", record.data(), record.size()) == ESP_OK);
    CHECK(nvs_set_blob(7, "record_v1", record.data(), record.size()) == ESP_ERR_NVS_NOT_ENOUGH_SPACE);
}

// On that NVS the record now takes every change a chat makes, again and
// again, and reads back the same after a restart.
void every_change_is_kept_on_the_bench_nvs() {
    scenario = "changes on a small, shared NVS";
    reset(kBenchOthers);
    std::optional<DirectTrust> trust;
    trust.emplace(storage());
    CHECK(trust->load());
    CHECK(trust->add(key(1)) && trust->add(key(2)));
    for (std::uint8_t round = 1; round < 40; ++round) {
        CHECK(trust->set_mine(key(1), half(round)));
        CHECK(trust->set_theirs(key(1), half(static_cast<std::uint8_t>(round + 100))));
        CHECK(trust->next_sent(key(2)) == std::optional<std::uint32_t>{round});
        CHECK(trust->accept_seen(key(2), round));
        CHECK(trust->set_contacts_only(round % 2 == 0));
    }
    trust.emplace(storage());
    CHECK(trust->load() && trust->contains(key(1)) && trust->contains(key(2)));
    CHECK(trust->mine(key(1)) == half(39) && trust->theirs(key(1)) == half(139));
    CHECK(trust->sent(key(2)) == 39 && trust->seen(key(2)) == 39 && !trust->contacts_only());
    // Only the header and the used entries are stored.
    CHECK(keys.size() == 3 && keys.count("hdr") && keys.count("e00") && keys.count("e01"));
    // One change writes one key.
    sets = 0;
    CHECK(trust->set_mine(key(2), half(7)) && sets == 1);
    // A removed entry's key goes.
    CHECK(trust->remove(key(1)) && keys.count("e00") == 0 && keys.size() == 2);
    trust.emplace(storage());
    CHECK(trust->load() && !trust->contains(key(1)) && trust->contains(key(2)));
}

// The earlier builds' single blob: read as it is when it is of this layout,
// then replaced by the keys at the first save: entries first, the header
// last, the blob erased only after. A power cut at any point, or no room,
// leaves the blob as the record (never a valid record with entries missing).
std::vector<std::uint8_t> legacy_with(std::initializer_list<std::uint8_t> contacts, bool contacts_only) {
    reset(0);
    std::optional<DirectTrust> trust;
    trust.emplace(storage());
    CHECK(trust->load());
    for (const auto c : contacts) CHECK(trust->add(key(c)));
    CHECK(trust->set_contacts_only(contacts_only));
    std::vector<std::uint8_t> record(DirectTrust::kRecordBytes);
    CHECK(storage().load(record.data(), record.size()) == companion::DirectTrustStorage::Load::present);
    return record;
}

void the_earlier_blob_is_carried_over_once() {
    scenario = "carrying the earlier blob over";
    const auto record = legacy_with({3, 4, 5}, true);
    reset(kBenchOthers);
    keys["record_v1"] = record;
    std::optional<DirectTrust> trust;
    trust.emplace(storage());
    CHECK(trust->load() && trust->contains(key(3)) && trust->contacts_only());
    CHECK(trust->set_mine(key(3), half(9)));
    CHECK(keys.count("record_v1") == 0 && keys.count("hdr") && keys.count("e00") && keys.count("e02"));
    trust.emplace(storage());
    CHECK(trust->load() && trust->mine(key(3)) == half(9) && trust->contains(key(5)) && trust->contacts_only());
    // #458 review: the blob left beside a whole new record (its erase failed)
    // is only erased by the next save; the new keys are not touched.
    keys["record_v1"] = record;
    const auto stored = keys;
    CHECK(trust->set_theirs(key(3), half(8)));
    CHECK(keys.count("record_v1") == 0 && keys.at("e01") == stored.at("e01") && keys.at("e02") == stored.at("e02"));
    trust.emplace(storage());
    CHECK(trust->load() && trust->theirs(key(3)) == half(8) && trust->contains(key(4)) && trust->contains(key(5)));
    // A blob of another length (an earlier layout) is unreadable: fails closed.
    reset(kBenchOthers);
    keys["record_v1"] = std::vector<std::uint8_t>(2192, 1);
    trust.emplace(storage());
    CHECK(!trust->load() && trust->contacts_only());
    CHECK(trust->add(key(4)) && keys.count("record_v1") == 0);
}

// A power cut after each possible number of writes during the carry-over:
// what is read next is either the whole blob or the whole new record.
void a_power_cut_during_the_carry_over_never_loses_contacts() {
    scenario = "a power cut while carrying the blob over";
    const auto record = legacy_with({3, 4, 5}, true);
    for (int writes = 0; writes < 8; ++writes) {
        reset(kBenchOthers);
        keys["record_v1"] = record;
        std::optional<DirectTrust> trust;
        trust.emplace(storage());
        CHECK(trust->load());
        cut_after = writes;
        (void)trust->set_mine(key(4), half(7));
        cut_after = -1;
        trust.emplace(storage());
        CHECK(trust->load());
        CHECK(trust->contains(key(3)) && trust->contains(key(4)) && trust->contains(key(5)));
        CHECK(trust->contacts_only());  // never back to the default off
    }
}

// No room for the new keys beside the blob: the save fails, the blob stays
// the record, and a later save once there is room carries it over.
void no_room_keeps_the_blob() {
    scenario = "no room beside the earlier blob";
    const auto record = legacy_with({3, 4}, false);
    reset(kUsableEntries - 79 - 4);  // the blob fits, the new keys do not
    keys["record_v1"] = record;
    std::optional<DirectTrust> trust;
    trust.emplace(storage());
    CHECK(trust->load());
    CHECK(!trust->set_mine(key(3), half(2)));
    CHECK(keys.count("record_v1") == 1 && keys.count("hdr") == 0 && keys.count("e00") == 0 && keys.count("e01") == 0);
    trust.emplace(storage());
    CHECK(trust->load() && trust->contains(key(3)) && trust->contains(key(4)));
    // Tried again, still no room: the same.
    CHECK(!trust->set_mine(key(3), half(2)));
    trust.emplace(storage());
    CHECK(trust->load() && trust->contains(key(4)));
    // Room again (another owner freed some): carried over.
    others -= 20;
    CHECK(trust->set_mine(key(3), half(2)));
    CHECK(keys.count("record_v1") == 0 && keys.count("hdr"));
    trust.emplace(storage());
    CHECK(trust->load() && trust->mine(key(3)) == half(2) && trust->contains(key(4)));
}

// What the board never writes reads as unreadable.
void foreign_keys_are_refused() {
    scenario = "unreadable stored keys";
    std::vector<std::uint8_t> out(DirectTrust::kRecordBytes);
    reset(0);
    keys["hdr"] = std::vector<std::uint8_t>(15, 0);
    CHECK(storage().load(out.data(), out.size()) == companion::DirectTrustStorage::Load::corrupt);
    reset(0);
    keys["hdr"] = std::vector<std::uint8_t>(16, 0);
    keys["e05"] = std::vector<std::uint8_t>(DirectTrust::kEntryBytes, 0);  // an all-zero entry
    CHECK(storage().load(out.data(), out.size()) == companion::DirectTrustStorage::Load::corrupt);
    reset(0);
    keys["hdr"] = std::vector<std::uint8_t>(16, 0);
    keys["e05"] = std::vector<std::uint8_t>(10, 1);
    CHECK(storage().load(out.data(), out.size()) == companion::DirectTrustStorage::Load::corrupt);
    reset(0);
    CHECK(storage().load(out.data(), out.size()) == companion::DirectTrustStorage::Load::absent);
    open_fails = true;
    CHECK(storage().load(out.data(), out.size()) == companion::DirectTrustStorage::Load::failed);
    CHECK(!storage().save(out.data(), out.size()));
}

// Truly full: the save reports failure (the record then fails closed and is
// read again), nothing half-written is taken as the whole.
void a_full_nvs_reports_failure() {
    scenario = "a full NVS";
    reset(kUsableEntries - 4);
    std::optional<DirectTrust> trust;
    trust.emplace(storage());
    CHECK(trust->load());
    CHECK(!trust->add(key(5)));
    trust.emplace(storage());
    CHECK(!trust->contains(key(5)));
}
}  // namespace

int main() {
    the_single_blob_needed_twice_the_room();
    every_change_is_kept_on_the_bench_nvs();
    the_earlier_blob_is_carried_over_once();
    a_power_cut_during_the_carry_over_never_loses_contacts();
    no_room_keeps_the_blob();
    foreign_keys_are_refused();
    a_full_nvs_reports_failure();
    std::cout << "PASS 7 direct trust storage groups\n";
    return 0;
}
