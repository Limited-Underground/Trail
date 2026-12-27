// F8 step 2d-3 (D-179): the QR-joined pair keys kept on the board.
#include "opentrail/group_qr_pair_keys.hpp"
#include "opentrail/group_qr_pair_key_room.hpp"
#include "opentrail/configuration_store.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {
namespace p = opentrail::persistence;
namespace r = opentrail::identity::roster;
using Error = p::GroupQrPairKeyError;
using KvError = p::PersistentKvBackendError;
using Keys = p::GroupQrPairKeys;

void check(bool value, const char* expression, int line) {
    if (value) return;
    std::cerr << "FAIL " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

class MemoryKv final : public p::PersistentKvBackend {
public:
    enum class Cut { none, before_commit, after_commit, bad_readback };
    Cut cut{Cut::none};
    unsigned commits{};
    std::map<std::string, std::vector<std::uint8_t>> records;
    KvError read_blob(const char* partition, const char* ns, const char* key, std::uint8_t* out,
                      std::size_t capacity, std::size_t& size) override {
        CHECK(std::string(partition) == "ot_state" && std::string(ns) == "ot_group_pair");
        const auto found = records.find(key);
        if (found == records.end()) return KvError::not_found;
        size = found->second.size();
        if (size > capacity) return KvError::invalid_argument;
        std::copy(found->second.begin(), found->second.end(), out);
        if (corrupt_next_read) { out[size - 1] ^= 1; corrupt_next_read = false; }
        return KvError::none;
    }
    KvError write_blob(const char*, const char*, const char* key, const std::uint8_t* bytes,
                       std::size_t size) override {
        staged_key_ = key;
        staged_.assign(bytes, bytes + size);
        return KvError::none;
    }
    KvError erase_key(const char*, const char*, const char*) override { return KvError::invalid_argument; }
    KvError commit(const char*, const char*) override {
        ++commits;
        const auto fault = cut;
        cut = Cut::none;
        if (fault == Cut::before_commit) { staged_.clear(); return KvError::io_failure; }
        records[staged_key_] = staged_;
        staged_.clear();
        if (fault == Cut::bad_readback) corrupt_next_read = true;
        return fault == Cut::after_commit ? KvError::io_failure : KvError::none;
    }
    bool corrupt_next_read{false};
private:
    std::string staged_key_;
    std::vector<std::uint8_t> staged_;
};

r::PublicKey key(std::uint8_t b) { r::PublicKey k{}; k.fill(b); return k; }
const auto kLocal = key(0xa1);

Keys::Entry entry(std::uint8_t peer, std::uint8_t salt = 0) {
    Keys::Entry e{};
    e.peer = key(peer);
    e.epoch = 1;
    e.transaction.fill(static_cast<std::uint8_t>(0x70 + peer));
    e.transmit.fill(static_cast<std::uint8_t>(0x10 + peer + salt));
    e.receive.fill(static_cast<std::uint8_t>(0x20 + peer + salt));
    return e;
}

bool same(const Keys::Entry& a, const Keys::Entry& b) {
    return a.peer == b.peer && a.epoch == b.epoch && a.transaction == b.transaction && a.transmit == b.transmit &&
           a.receive == b.receive;
}

void store_find_reopen() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.store(7, entry(2)) == Error::storage_failure);  // fails closed until opened
    CHECK(keys.reopen() == Error::missing);
    CHECK(keys.store(7, entry(2)) == Error::none && kv.commits == 1);
    CHECK(keys.store(7, entry(2)) == Error::none && kv.commits == 1);  // same entry: no write
    CHECK(keys.store(7, entry(2, 5)) == Error::refused);               // other keys for that pair
    CHECK(keys.store(7, entry(3)) == Error::none && keys.count(7) == 2);
    CHECK(keys.store(9, entry(2)) == Error::none && keys.count(9) == 1);  // same peer, other group
    Keys::Entry found{};
    CHECK(keys.find(7, key(3), found) && same(found, entry(3)));
    CHECK(!keys.find(7, key(4), found) && !keys.find(8, key(2), found));

    Keys reopened{kv, kLocal};
    CHECK(reopened.reopen() == Error::none);
    CHECK(reopened.find(7, key(2), found) && same(found, entry(2)) && reopened.count(9) == 1);
    // The record never holds another board's keys.
    Keys foreign{kv, key(0xb2)};
    CHECK(foreign.reopen() == Error::invalid_record && !foreign.find(7, key(2), found));
}

void limits_and_bad_entries() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    for (std::uint8_t peer = 2; peer < 2 + Keys::kPeers; ++peer) CHECK(keys.store(1, entry(peer)) == Error::none);
    CHECK(keys.store(1, entry(20)) == Error::refused);  // five peers per group
    for (std::uint64_t g = 2; g <= Keys::kGroups; ++g) CHECK(keys.store(g, entry(2)) == Error::none);
    CHECK(keys.store(99, entry(2)) == Error::refused);  // four groups
    auto bad = entry(30);
    bad.peer = kLocal;
    CHECK(keys.store(2, bad) == Error::invalid);
    bad = entry(30);
    bad.epoch = 0;
    CHECK(keys.store(2, bad) == Error::invalid);
    bad = entry(30);
    bad.receive = bad.transmit;
    CHECK(keys.store(2, bad) == Error::invalid);
    bad = entry(30);
    bad.transmit = {};
    CHECK(keys.store(2, bad) == Error::invalid);
    CHECK(keys.store(0, entry(30)) == Error::invalid);
    CHECK(Keys::kRecordBytes == 717);
}

void stop_trust_overwrites_the_group() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    CHECK(keys.store(7, entry(2)) == Error::none && keys.store(7, entry(3)) == Error::none);
    CHECK(keys.store(9, entry(4)) == Error::none);
    const auto record = kv.records.at("qk0");
    CHECK(keys.wipe_group(7) == Error::none);
    Keys::Entry found{};
    CHECK(!keys.find(7, key(2), found) && keys.count(7) == 0 && keys.find(9, key(4), found));
    // The bytes on storage no longer hold any of the group's keys.
    const auto& wiped = kv.records.at("qk0");
    CHECK(wiped.size() == record.size() && wiped != record);
    const auto tx = entry(2).transmit;
    CHECK(std::search(wiped.begin(), wiped.end(), tx.begin(), tx.end()) == wiped.end());
    Keys reopened{kv, kLocal};
    CHECK(reopened.reopen() == Error::none && reopened.count(7) == 0 && reopened.count(9) == 1);
    CHECK(keys.wipe_group(7) == Error::none && keys.wipe_group(123) == Error::none);
    // The freed record is reused by the next group.
    CHECK(keys.store(11, entry(5)) == Error::none && keys.count(11) == 1);
}

void interrupted_writes_drop_the_cache() {
    for (const auto cut : {MemoryKv::Cut::before_commit, MemoryKv::Cut::after_commit, MemoryKv::Cut::bad_readback}) {
        MemoryKv kv;
        Keys keys{kv, kLocal};
        CHECK(keys.reopen() == Error::missing);
        CHECK(keys.store(7, entry(2)) == Error::none);
        kv.cut = cut;
        CHECK(keys.store(7, entry(3)) == Error::storage_failure);
        Keys::Entry found{};
        CHECK(!keys.find(7, key(2), found) && keys.store(7, entry(4)) == Error::storage_failure);
        const auto opened = keys.reopen();
        CHECK(opened == Error::none);
        CHECK(keys.find(7, key(2), found));
        CHECK(keys.find(7, key(3), found) == (cut != MemoryKv::Cut::before_commit));
    }
    // A damaged record is refused, never partly used.
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing && keys.store(7, entry(2)) == Error::none);
    kv.records.at("qk0")[40] ^= 1;
    Keys::Entry found{};
    CHECK(keys.reopen() == Error::invalid_record && !keys.find(7, key(2), found));
}

// F12: the "lanes started" mark is kept in the same record as the keys.
void lanes_started_mark() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    CHECK(keys.store(7, entry(2)) == Error::none && keys.store(7, entry(3)) == Error::none);
    std::uint64_t group = 0;
    Keys::Entry found{};
    CHECK(keys.at(0, 1, group, found) && group == 7 && !found.lanes_started);
    const auto record = kv.records.at("qk0");
    CHECK(keys.mark_lanes_started(0, 1, entry(2).transaction) == Error::invalid);  // another pair's join
    CHECK(keys.mark_lanes_started(0, 4, entry(3).transaction) == Error::invalid);  // empty position
    CHECK(keys.mark_lanes_started(4, 0, entry(2).transaction) == Error::invalid);
    CHECK(kv.records.at("qk0") == record);
    const auto commits = kv.commits;
    CHECK(keys.mark_lanes_started(0, 1, entry(3).transaction) == Error::none && kv.commits == commits + 1);
    CHECK(keys.mark_lanes_started(0, 1, entry(3).transaction) == Error::none && kv.commits == commits + 1);
    CHECK(keys.at(0, 1, group, found) && found.lanes_started);
    CHECK(keys.at(0, 0, group, found) && !found.lanes_started);
    // Same size; only the entry's flag byte and the CRC changed.
    const auto& marked = kv.records.at("qk0");
    std::size_t differ = 0;
    for (std::size_t i = 0; i < marked.size(); ++i) differ += marked[i] != record[i];
    CHECK(marked.size() == record.size() && differ >= 1 && differ <= 5);
    // Kept across a restart; storing the same keys again keeps the mark.
    Keys reopened{kv, kLocal};
    CHECK(reopened.reopen() == Error::none && reopened.at(0, 1, group, found) && found.lanes_started);
    CHECK(reopened.store(7, entry(3)) == Error::none && reopened.at(0, 1, group, found) && found.lanes_started);
    // A cut write leaves the old record, never a third state.
    kv.cut = MemoryKv::Cut::before_commit;
    CHECK(reopened.mark_lanes_started(0, 0, entry(2).transaction) == Error::storage_failure);
    CHECK(reopened.reopen() == Error::none && reopened.at(0, 0, group, found) && !found.lanes_started);
    // An unknown flag value is a damaged record, even with a matching CRC.
    const auto good = kv.records.at("qk0");
    auto& flagged = kv.records.at("qk0");
    flagged[8 + 32 + 8 + 133] = 3;
    const auto crc = p::configuration_crc32({flagged.data(), flagged.size() - 4});
    for (std::size_t i = 0; i < 4; ++i) flagged[flagged.size() - 4 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    CHECK(reopened.reopen() == Error::invalid_record);
    flagged[8 + 32 + 8 + 133] = 2;
    const auto crc2 = p::configuration_crc32({flagged.data(), flagged.size() - 4});
    for (std::size_t i = 0; i < 4; ++i) flagged[flagged.size() - 4 + i] = static_cast<std::uint8_t>(crc2 >> (8 * i));
    CHECK(flagged == good);  // the CRC rewrite reproduces the real record
    kv.records.at("qk0") = good;
    // Stop Trust takes the mark with the keys; a new join starts unmarked.
    CHECK(reopened.reopen() == Error::none && reopened.wipe_group(7) == Error::none);
    CHECK(!reopened.at(0, 1, group, found));
    CHECK(reopened.store(8, entry(3)) == Error::none && reopened.at(0, 0, group, found) && !found.lanes_started);
}

// D-338 (I-427), #546 review: a join's keys are staged before this board's
// prepared receipt and promoted after its committed receipt (and again at a
// start). A newer join of the same two boards takes the pair's place with
// new keys (lanes not started); only the staged transaction is promoted; a
// promote repeated after a cut changes nothing; keys that will not fit are
// refused at stage(), before any commit; a cut write keeps the old state.
void stage_and_promote() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    std::uint64_t group = 0;
    Keys::Entry found{};
    CHECK(!keys.staged(group, found));
    // A new pair: staged, then promoted into place.
    CHECK(keys.can_take(7, key(2)) && keys.stage(7, entry(2)) == Error::none);
    CHECK(keys.staged(group, found) && group == 7 && same(found, entry(2)) && keys.count(7) == 0);
    Keys reopened{kv, kLocal};  // kept across a restart
    CHECK(reopened.reopen() == Error::none && reopened.staged(group, found) && same(found, entry(2)));
    CHECK(keys.promote(entry(3).transaction) == Error::invalid);  // not the staged join
    CHECK(keys.promote(entry(2).transaction) == Error::none && keys.count(7) == 1 && !keys.staged(group, found));
    const auto commits = kv.commits;
    CHECK(keys.promote(entry(2).transaction) == Error::none && kv.commits == commits);  // a repeat: nothing
    CHECK(keys.store(7, entry(3)) == Error::none);
    CHECK(keys.mark_lanes_started(0, 0, entry(2).transaction) == Error::none);

    // The same peer joins again (it lost the group): its place takes the new keys.
    auto again = entry(2, 5);
    again.transaction.fill(0x5a);
    CHECK(keys.store(7, again) == Error::refused);  // store() never replaces
    CHECK(keys.stage(7, entry(2, 9)) == Error::refused);  // other keys under the kept transaction
    kv.cut = MemoryKv::Cut::before_commit;
    CHECK(keys.stage(7, again) == Error::storage_failure);
    Keys after_cut{kv, kLocal};
    CHECK(after_cut.reopen() == Error::none && !after_cut.staged(group, found));
    CHECK(after_cut.stage(7, again) == Error::none);
    kv.cut = MemoryKv::Cut::before_commit;
    CHECK(after_cut.promote(again.transaction) == Error::storage_failure);
    Keys restarted{kv, kLocal};  // the start promotes again from the stage
    CHECK(restarted.reopen() == Error::none && restarted.at(0, 0, group, found) && same(found, entry(2)) &&
          found.lanes_started && restarted.staged(group, found));
    CHECK(restarted.promote(again.transaction) == Error::none);
    CHECK(restarted.at(0, 0, group, found) && group == 7 && same(found, again) && !found.lanes_started);
    CHECK(restarted.at(0, 1, group, found) && same(found, entry(3)) && restarted.count(7) == 2);
    CHECK(!restarted.staged(group, found));

    // Room: a fifth group, or a sixth peer in a full group, never fits.
    for (std::uint64_t g = 8; g <= 10; ++g) CHECK(restarted.store(g, entry(4)) == Error::none);
    CHECK(!restarted.can_take(11, key(4)) && restarted.stage(11, entry(4)) == Error::refused);
    CHECK(!restarted.staged(group, found));
    for (std::uint8_t p = 5; p <= 7; ++p) CHECK(restarted.store(7, entry(p)) == Error::none);
    CHECK(restarted.count(7) == 5 && !restarted.can_take(7, key(8)) && restarted.can_take(7, key(3)));
    CHECK(restarted.stage(7, entry(8)) == Error::refused);
    // An aborted join drops its stage.
    CHECK(restarted.stage(8, entry(9)) == Error::none && restarted.drop_staged() == Error::none);
    CHECK(!restarted.staged(group, found) && restarted.count(8) == 1);
    // #546 review: Stop Trust of a group drops a join of that group still staged
    // (no key bytes left to promote); another group's stage stays.
    CHECK(restarted.stage(8, entry(10)) == Error::none && restarted.wipe_group(9) == Error::none);
    CHECK(restarted.staged(group, found) && group == 8);
    CHECK(restarted.wipe_group(8) == Error::none && !restarted.staged(group, found) && restarted.count(8) == 0);
    CHECK(restarted.promote(entry(10).transaction) == Error::invalid);
}

// I-424 (bench 2026-12-21): four places held, one by a group the board no
// longer holds; a new group's join found no room and aborted. Freeing the
// places of groups not held makes room, keeps the held ones and the stage.
void reclaim_places_of_groups_not_held() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    for (std::uint64_t g = 7; g <= 10; ++g) CHECK(keys.store(g, entry(static_cast<std::uint8_t>(g - 5))) == Error::none);
    CHECK(keys.store(8, entry(9)) == Error::none);  // a second pair in a held group
    CHECK(!keys.can_take(11, key(4)));
    std::size_t dropped = 9;
    CHECK(keys.reclaim_unheld(nullptr, 1, dropped) == Error::invalid);
    const std::uint64_t held[] = {8, 9, 10, 11};
    CHECK(keys.reclaim_unheld(held, 4, dropped) == Error::none && dropped == 1);
    CHECK(keys.count(7) == 0 && keys.count(8) == 2 && keys.count(9) == 1 && keys.count(10) == 1);
    CHECK(keys.can_take(11, key(4)) && keys.stage(11, entry(4)) == Error::none);
    // Again: nothing more to free, and the staged join of 11 is untouched even
    // when 11 is not named.
    CHECK(keys.reclaim_unheld(held, 3, dropped) == Error::none && dropped == 0);
    std::uint64_t group = 0;
    Keys::Entry found{};
    CHECK(keys.staged(group, found) && group == 11);
    Keys reopened{kv, kLocal};  // kept across a restart
    CHECK(reopened.reopen() == Error::none && reopened.count(7) == 0 && reopened.count(8) == 2);
    // Nothing held at all: every place is freed.
    CHECK(reopened.reclaim_unheld(nullptr, 0, dropped) == Error::none && dropped == 3);
    CHECK(reopened.count(8) == 0 && reopened.staged(group, found) && group == 11);
    // A failed write stops and says so.
    CHECK(reopened.store(8, entry(9)) == Error::none);
    kv.cut = MemoryKv::Cut::before_commit;
    CHECK(reopened.reclaim_unheld(held, 0, dropped) == Error::storage_failure && dropped == 0);
}

// #568 review: the exact bench state and what a join may never free.
// A (admin) holds rosters for 7, 8 and 9; place 4 holds keys of 10, a group
// it joined whose roster never came. Group 11 (req5) is created and joined.
void join_room_bench_state_and_protections() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    for (std::uint64_t g = 7; g <= 10; ++g) CHECK(keys.store(g, entry(static_cast<std::uint8_t>(g - 5))) == Error::none);
    CHECK(!keys.can_take(11, key(4)) && keys.stage(11, entry(4)) == Error::refused);  // the bench abort
    const std::uint64_t held[] = {7, 8, 9};
    std::size_t dropped = 9;
    p::GroupQrPairKeyRoom room{};
    room.held = held;
    room.held_count = 3;
    room.joining = 11;
    // Unreadable: the held groups, or the kept leave: nothing is freed.
    room.held_known = false;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::refused && dropped == 0 && keys.count(10) == 1);
    room.held_known = true;
    room.leave = -1;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::refused && dropped == 0 && keys.count(10) == 1);
    // A waiting leave of 10 (D-340): its keys stay.
    room.leave = 1;
    room.leave_group = 10;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::none && dropped == 0 && keys.count(10) == 1);
    // 10 joined since this board started (its roster may still come): kept.
    room.leave = 0;
    const std::uint64_t fresh[] = {10};
    room.fresh = fresh;
    room.fresh_count = 1;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::none && dropped == 0 && keys.count(10) == 1);
    // Being joined right now (a rejoin of 10 after its roster was lost): kept.
    room.fresh_count = 0;
    room.joining = 10;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::none && dropped == 0 && keys.count(10) == 1);
    // Bad inputs free nothing.
    room.joining = 0;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::invalid && keys.count(10) == 1);
    room.joining = 11;
    room.fresh = nullptr;
    room.fresh_count = 1;
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::invalid && keys.count(10) == 1);
    room.fresh_count = 0;
    // A staged join of a group with no roster slot here (a member board before
    // its roster arrives) is never freed: plant one for 12, unheld.
    {
        MemoryKv kv2;
        Keys other{kv2, kLocal};
        CHECK(other.reopen() == Error::missing);
        for (std::uint64_t g = 7; g <= 9; ++g) CHECK(other.store(g, entry(static_cast<std::uint8_t>(g - 5))) == Error::none);
        CHECK(other.stage(12, entry(9)) == Error::none);
        CHECK(other.store(10, entry(5)) == Error::none);
        p::GroupQrPairKeyRoom r2 = room;
        CHECK(p::free_pair_key_room(other, r2, dropped) == Error::none && dropped == 1);
        std::uint64_t group = 0;
        Keys::Entry found{};
        CHECK(other.staged(group, found) && group == 12 && same(found, entry(9)));
        CHECK(other.promote(entry(9).transaction) == Error::none && other.count(12) == 1);
    }
    // The bench case: only the orphan goes, and the join then stages.
    CHECK(p::free_pair_key_room(keys, room, dropped) == Error::none && dropped == 1);
    CHECK(keys.count(10) == 0 && keys.count(7) == 1 && keys.count(8) == 1 && keys.count(9) == 1);
    CHECK(keys.can_take(11, key(4)) && keys.stage(11, entry(4)) == Error::none);
    CHECK(keys.promote(entry(4).transaction) == Error::none && keys.count(11) == 1);
}

// I-562: a removed member's pair keeps its place, because the removal itself
// goes to that member over it. After five people had joined one group, a sixth
// was refused although the roster had room.
void sixth_person_takes_a_removed_members_place() {
    MemoryKv kv;
    Keys keys{kv, kLocal};
    CHECK(keys.reopen() == Error::missing);
    for (std::uint8_t peer = 2; peer <= 6; ++peer) CHECK(keys.store(7, entry(peer)) == Error::none);
    CHECK(keys.store(8, entry(2)) == Error::none);
    // 3 and 5 were removed since; the group is held, so I-424 frees nothing.
    std::size_t dropped = 9;
    const std::uint64_t held[] = {7, 8};
    p::GroupQrPairKeyRoom groups{};
    groups.held_known = true;
    groups.held = held;
    groups.held_count = 2;
    groups.joining = 7;
    CHECK(!keys.can_take(7, key(9)));
    CHECK(p::free_pair_key_room(keys, groups, dropped) == Error::none && dropped == 0);
    CHECK(keys.stage(7, entry(9)) == Error::refused);  // the defect

    const r::PublicKey keep[] = {kLocal, key(2), key(4), key(6)};
    const r::PublicKey told[] = {key(5)};
    p::GroupQrPairPlaceRoom room{};
    room.group = 7;
    // Without the roster nothing is freed.
    CHECK(p::free_pair_place(keys, room, dropped) == Error::refused && dropped == 0 && keys.count(7) == 5);
    room.keep = keep;
    room.keep_count = 4;
    room.told = told;
    room.told_count = 1;
    // A failed write frees nothing.
    kv.cut = MemoryKv::Cut::before_commit;
    CHECK(p::free_pair_place(keys, room, dropped) == Error::storage_failure && dropped == 0);
    CHECK(keys.reopen() == Error::none && keys.count(7) == 5);
    // The one that has taken its removal goes first, and only one goes.
    Keys::Entry found{};
    CHECK(p::free_pair_place(keys, room, dropped) == Error::none && dropped == 1 && keys.count(7) == 4);
    CHECK(!keys.find(7, key(5), found) && keys.find(7, key(3), found) && keys.find(8, key(2), found));
    // There is a free place now: nothing more goes.
    CHECK(p::free_pair_place(keys, room, dropped) == Error::none && dropped == 0 && keys.count(7) == 4);
    CHECK(keys.stage(7, entry(9)) == Error::none && keys.promote(entry(9).transaction) == Error::none);
    CHECK(keys.find(7, key(9), found) && !found.lanes_started && keys.count(7) == 5);
    // The next one takes 3's place, although 3 has not heard of its removal.
    const r::PublicKey keep2[] = {kLocal, key(2), key(4), key(6), key(9)};
    room.keep = keep2;
    room.keep_count = 5;
    CHECK(p::free_pair_place(keys, room, dropped) == Error::none && dropped == 1 && !keys.find(7, key(3), found));
    CHECK(keys.store(7, entry(10)) == Error::none);
    // Everyone is kept: nothing to free, also when named as told.
    const r::PublicKey keep3[] = {kLocal, key(2), key(4), key(6), key(9), key(10)};
    const r::PublicKey wrong[] = {key(4)};
    room.keep = keep3;
    room.keep_count = 6;
    room.told = wrong;
    CHECK(p::free_pair_place(keys, room, dropped) == Error::none && dropped == 0 && keys.count(7) == 5);
    Keys reopened{kv, kLocal};
    CHECK(reopened.reopen() == Error::none && reopened.count(7) == 5 && reopened.find(7, key(10), found));
}

}  // namespace

int main() {
    store_find_reopen();
    limits_and_bad_entries();
    stop_trust_overwrites_the_group();
    interrupted_writes_drop_the_cache();
    lanes_started_mark();
    stage_and_promote();
    reclaim_places_of_groups_not_held();
    join_room_bench_state_and_protections();
    sixth_person_takes_a_removed_members_place();
    std::cout << "PASS: 9 QR pair key groups\n";
    return EXIT_SUCCESS;
}
