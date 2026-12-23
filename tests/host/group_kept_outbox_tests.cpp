// Host tests for the kept sent group texts (D-377 part 2):
// firmware/components/delivery/src/group_kept_outbox.cpp.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "opentrail/group_kept_outbox.hpp"

using opentrail::delivery::GroupKeptOutbox;
using opentrail::delivery::GroupKeptOutboxError;
using KvError = opentrail::persistence::PersistentKvBackendError;

namespace {
int failures = 0;
#define EXPECT(condition)                                                  \
    do {                                                                   \
        if (!(condition)) {                                                \
            ++failures;                                                    \
            std::cerr << "FAIL line " << __LINE__ << ": " #condition "\n"; \
        }                                                                  \
    } while (false)

class Kv final : public opentrail::persistence::PersistentKvBackend {
public:
    std::map<std::string, std::vector<std::uint8_t>> committed, staged;
    std::map<std::string, bool> erased;
    bool fail_write{false}, fail_read{false};
    unsigned writes{0};

    KvError read_blob(const char*, const char* ns, const char* key, std::uint8_t* out, std::size_t capacity,
                      std::size_t& actual) override {
        if (fail_read) return KvError::io_failure;
        const auto it = committed.find(std::string(ns) + "/" + key);
        if (it == committed.end()) return KvError::not_found;
        actual = it->second.size();
        if (actual > capacity) return KvError::invalid_argument;
        std::memcpy(out, it->second.data(), actual);
        return KvError::none;
    }
    KvError write_blob(const char*, const char* ns, const char* key, const std::uint8_t* data,
                       std::size_t size) override {
        if (fail_write) return KvError::io_failure;
        ++writes;
        staged[std::string(ns) + "/" + key] = {data, data + size};
        return KvError::none;
    }
    KvError erase_key(const char*, const char* ns, const char* key) override {
        erased[std::string(ns) + "/" + key] = true;
        return KvError::none;
    }
    KvError commit(const char*, const char*) override {
        for (auto& [k, v] : staged) committed[k] = v;
        staged.clear();
        for (auto& [k, e] : erased)
            if (e) committed.erase(k);
        erased.clear();
        return KvError::none;
    }
};

GroupKeptOutbox::Entry text(std::uint64_t group, std::uint32_t number, std::uint8_t recipients) {
    GroupKeptOutbox::Entry e{};
    e.group = group;
    e.number = number;
    e.order = number;
    e.age_ms = 1000 * number;
    e.no_pair = 1;
    e.size = 20;
    for (std::uint8_t i = 0; i < e.size; ++i) e.plain[i] = static_cast<std::uint8_t>(number + i);
    e.count = recipients;
    for (std::uint8_t r = 0; r < recipients; ++r) {
        e.recipients[r].position = static_cast<std::uint8_t>(10 + r);
        e.recipients[r].peer.fill(static_cast<std::uint8_t>(0x40 + r));
    }
    return e;
}

bool same(const GroupKeptOutbox::Entry& a, const GroupKeptOutbox::Entry& b) {
    if (a.group != b.group || a.number != b.number || a.order != b.order || a.age_ms != b.age_ms ||
        a.no_pair != b.no_pair || a.size != b.size || a.count != b.count ||
        !std::equal(a.plain.begin(), a.plain.begin() + a.size, b.plain.begin()))
        return false;
    for (std::size_t r = 0; r < a.count; ++r)
        if (a.recipients[r].position != b.recipients[r].position || a.recipients[r].peer != b.recipients[r].peer ||
            a.recipients[r].state != b.recipients[r].state)
            return false;
    return true;
}

void test_save_survives_restart() {
    Kv kv;
    auto a = text(7, 1, 5), b = text(9, 2, 1);
    a.recipients[1].state = GroupKeptOutbox::Delivery::delivered;
    a.recipients[4].state = GroupKeptOutbox::Delivery::failed;
    {
        GroupKeptOutbox out{kv};
        EXPECT(out.load() == GroupKeptOutboxError::none && out.loaded() && !out.used(0));
        EXPECT(out.save(0, a) == GroupKeptOutboxError::none && out.save(23, b) == GroupKeptOutboxError::none);
        EXPECT(out.used(0) && out.used(23) && !out.used(1) && same(out.entry(0), a));
    }
    GroupKeptOutbox again{kv};
    EXPECT(again.load() == GroupKeptOutboxError::none && again.used(0) && again.used(23));
    EXPECT(same(again.entry(0), a) && same(again.entry(23), b) && again.dropped() == 0);
    // A later save of the same slot replaces it (a recipient answered).
    a.recipients[0].state = GroupKeptOutbox::Delivery::delivered;
    EXPECT(again.save(0, a) == GroupKeptOutboxError::none);
    GroupKeptOutbox third{kv};
    EXPECT(third.load() == GroupKeptOutboxError::none && same(third.entry(0), a));
    EXPECT(third.erase(0) == GroupKeptOutboxError::none && !third.used(0));
    GroupKeptOutbox fourth{kv};
    EXPECT(fourth.load() == GroupKeptOutboxError::none && !fourth.used(0) && fourth.used(23));
}

// I-499: which members took an ended group's roster survives a restart, beside
// the kept texts, and goes when the group is forgotten.
void test_ended_progress() {
    Kv kv;
    {
        GroupKeptOutbox out{kv};
        EXPECT(out.add_ended_reached(7, 3, 1) == GroupKeptOutboxError::not_loaded);
        EXPECT(out.load() == GroupKeptOutboxError::none && out.ended_reached(7, 3) == 0);
        EXPECT(out.add_ended_reached(0, 3, 1) == GroupKeptOutboxError::invalid);
        EXPECT(out.add_ended_reached(7, 3, 8) == GroupKeptOutboxError::invalid);
        EXPECT(out.save(23, text(7, 1, 1)) == GroupKeptOutboxError::none);
        EXPECT(out.add_ended_reached(7, 3, 1) == GroupKeptOutboxError::none);
        EXPECT(out.add_ended_reached(7, 3, 4) == GroupKeptOutboxError::none);
        EXPECT(out.add_ended_reached(9, 2, 2) == GroupKeptOutboxError::none);
    }
    GroupKeptOutbox again{kv};
    EXPECT(again.load() == GroupKeptOutboxError::none && again.used(23) && again.dropped() == 0);
    EXPECT(again.ended_reached(7, 3) == 0x12 && again.ended_reached(9, 2) == 0x04 && again.ended_reached(7, 4) == 0);
    // A member already recorded writes nothing (a write would fail here).
    kv.fail_write = true;
    EXPECT(again.add_ended_reached(7, 3, 1) == GroupKeptOutboxError::none && again.loaded());
    kv.fail_write = false;
    EXPECT(again.forget_ended(7) == GroupKeptOutboxError::none && again.ended_reached(7, 3) == 0);
    GroupKeptOutbox third{kv};
    EXPECT(third.load() == GroupKeptOutboxError::none && third.ended_reached(7, 3) == 0 &&
           third.ended_reached(9, 2) == 0x04);
    // Four other groups still fit once the old ones are gone; a fifth takes a place.
    for (std::uint64_t g = 20; g < 24; ++g) EXPECT(third.add_ended_reached(g, 1, 0) == GroupKeptOutboxError::none);
    EXPECT(third.ended_reached(23, 1) == 1);
    // Damaged: the count is lost, the texts and the outbox are not.
    kv.committed.rbegin()->second[6] ^= 0x01;  // o24 is the last key
    GroupKeptOutbox damaged{kv};
    EXPECT(damaged.load() == GroupKeptOutboxError::none && damaged.used(23) && damaged.dropped() == 1 &&
           damaged.ended_reached(23, 1) == 0);
    EXPECT(damaged.add_ended_reached(23, 1, 0) == GroupKeptOutboxError::none && damaged.ended_reached(23, 1) == 1);
}

void test_invalid_refused() {
    Kv kv;
    GroupKeptOutbox out{kv};
    EXPECT(out.save(0, text(1, 1, 1)) == GroupKeptOutboxError::not_loaded);
    EXPECT(out.load() == GroupKeptOutboxError::none);
    EXPECT(out.save(GroupKeptOutbox::kSlots, text(1, 1, 1)) == GroupKeptOutboxError::invalid);
    auto none = text(0, 1, 1);
    EXPECT(out.save(0, none) == GroupKeptOutboxError::invalid);
    auto many = text(1, 1, 1);
    many.count = GroupKeptOutbox::kRecipients + 1;
    EXPECT(out.save(0, many) == GroupKeptOutboxError::invalid);
    auto big = text(1, 1, 1);
    big.size = GroupKeptOutbox::kPlainBytes + 1;
    EXPECT(out.save(0, big) == GroupKeptOutboxError::invalid);
    EXPECT(kv.writes == 0);
}

void test_damage_and_failures() {
    Kv kv;
    {
        GroupKeptOutbox out{kv};
        EXPECT(out.load() == GroupKeptOutboxError::none);
        EXPECT(out.save(0, text(1, 1, 2)) == GroupKeptOutboxError::none);
        EXPECT(out.save(1, text(1, 2, 2)) == GroupKeptOutboxError::none);
    }
    // A damaged record is erased at load and counted; the other stays.
    kv.committed["ot_group_out/o00"][30] ^= 0xFF;
    kv.committed["ot_group_out/o05"] = {1, 2, 3};
    GroupKeptOutbox again{kv};
    EXPECT(again.load() == GroupKeptOutboxError::none && !again.used(0) && again.used(1) && !again.used(5));
    EXPECT(again.dropped() == 2 && kv.committed.count("ot_group_out/o00") == 0);
    // A write that fails stops the outbox.
    kv.fail_write = true;
    EXPECT(again.save(2, text(1, 3, 1)) == GroupKeptOutboxError::storage_failure && !again.loaded());
    kv.fail_write = false;
    EXPECT(again.save(2, text(1, 3, 1)) == GroupKeptOutboxError::not_loaded);
    kv.fail_read = true;
    GroupKeptOutbox unreadable{kv};
    EXPECT(unreadable.load() == GroupKeptOutboxError::storage_failure && !unreadable.loaded());
}

}  // namespace

int main() {
    test_save_survives_restart();
    test_ended_progress();
    test_invalid_refused();
    test_damage_and_failures();
    if (failures != 0) {
        std::cerr << failures << " kept group outbox assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS: 4 kept group outbox scenario groups\n";
    return EXIT_SUCCESS;
}
