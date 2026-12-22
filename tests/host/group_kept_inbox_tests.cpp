// Host tests for the kept received group texts (D-377 part 1, I-465):
// firmware/components/delivery/src/group_kept_inbox.cpp.

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include "opentrail/group_kept_inbox.hpp"

using opentrail::delivery::GroupKeptInbox;
using opentrail::delivery::GroupKeptInboxError;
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
    bool holds_text(const std::string& text) const {
        for (const auto& [k, v] : committed)
            if (std::search(v.begin(), v.end(), text.begin(), text.end()) != v.end()) return true;
        return false;
    }
};

GroupKeptInbox::Entry text(std::uint64_t group, std::uint32_t number, const std::string& body) {
    GroupKeptInbox::Entry e{};
    e.group = group;
    e.sender.fill(static_cast<std::uint8_t>(number));
    e.number = number;
    e.size = static_cast<std::uint8_t>(body.size());
    std::memcpy(e.text.data(), body.data(), body.size());
    return e;
}

std::string body_of(const GroupKeptInbox::Entry& e) { return {reinterpret_cast<const char*>(e.text.data()), e.size}; }

void test_keep_survives_restart() {
    Kv kv;
    {
        GroupKeptInbox inbox{kv};
        EXPECT(inbox.load() == GroupKeptInboxError::none && inbox.kept() == 0 && inbox.has_room());
        auto a = text(7, 1, "hello"), b = text(7, 2, "world");
        EXPECT(inbox.keep(a) == GroupKeptInboxError::none && a.serial == 1);
        EXPECT(inbox.keep(b) == GroupKeptInboxError::none && b.serial == 2);
    }
    // A restart before the phone read anything: both are still there, in order.
    GroupKeptInbox again{kv};
    EXPECT(again.load() == GroupKeptInboxError::none && again.kept() == 2);
    GroupKeptInbox::Entry out{};
    EXPECT(again.next(0, out) && out.serial == 1 && body_of(out) == "hello" && out.number == 1 && out.group == 7);
    EXPECT(again.next(1, out) && out.serial == 2 && body_of(out) == "world");
    EXPECT(!again.next(2, out));
}

void test_collect_and_serials_never_repeat() {
    Kv kv;
    GroupKeptInbox inbox{kv};
    EXPECT(inbox.load() == GroupKeptInboxError::none);
    for (std::uint32_t i = 1; i <= 3; ++i) {
        auto e = text(9, i, "t" + std::to_string(i));
        EXPECT(inbox.keep(e) == GroupKeptInboxError::none && e.serial == i);
    }
    // The phone holds up to 2: those go, 3 stays.
    EXPECT(inbox.collect(2) == GroupKeptInboxError::none && inbox.kept() == 1);
    EXPECT(!kv.holds_text("t1") && !kv.holds_text("t2") && kv.holds_text("t3"));
    // Everything collected: no text stays, but the highest serial does.
    EXPECT(inbox.collect(3) == GroupKeptInboxError::none && inbox.kept() == 0 && !kv.holds_text("t3"));
    GroupKeptInbox again{kv};
    EXPECT(again.load() == GroupKeptInboxError::none && again.kept() == 0);
    auto next = text(9, 4, "t4");
    EXPECT(again.keep(next) == GroupKeptInboxError::none && next.serial == 4);
    GroupKeptInbox::Entry out{};
    EXPECT(again.next(0, out) && out.serial == 4);
    // Collecting below every kept serial changes nothing.
    EXPECT(again.collect(1) == GroupKeptInboxError::none && again.kept() == 1);
}

void test_full_refuses_until_collected() {
    Kv kv;
    GroupKeptInbox inbox{kv};
    EXPECT(inbox.load() == GroupKeptInboxError::none);
    for (std::uint32_t i = 1; i <= GroupKeptInbox::kSlots; ++i) {
        auto e = text(1, i, "m");
        EXPECT(inbox.keep(e) == GroupKeptInboxError::none);
    }
    EXPECT(!inbox.has_room());
    auto more = text(1, 99, "more");
    EXPECT(inbox.keep(more) == GroupKeptInboxError::full);
    EXPECT(inbox.collect(1) == GroupKeptInboxError::none && inbox.has_room());
    EXPECT(inbox.keep(more) == GroupKeptInboxError::none && more.serial == GroupKeptInbox::kSlots + 1);
    // All collected, then 16 new ones fit again (the marker's slot is reused).
    EXPECT(inbox.collect(more.serial) == GroupKeptInboxError::none && inbox.kept() == 0);
    for (std::uint32_t i = 0; i < GroupKeptInbox::kSlots; ++i) {
        auto e = text(1, 200 + i, "n");
        EXPECT(inbox.keep(e) == GroupKeptInboxError::none);
    }
    EXPECT(!inbox.has_room());
}

void test_forget_group() {
    Kv kv;
    GroupKeptInbox inbox{kv};
    EXPECT(inbox.load() == GroupKeptInboxError::none);
    auto a = text(1, 1, "keep-a"), b = text(2, 1, "drop-b"), c = text(1, 2, "keep-c");
    EXPECT(inbox.keep(a) == GroupKeptInboxError::none && inbox.keep(b) == GroupKeptInboxError::none &&
           inbox.keep(c) == GroupKeptInboxError::none);
    EXPECT(inbox.forget_group(2) == GroupKeptInboxError::none && inbox.kept() == 2 && !kv.holds_text("drop-b"));
    GroupKeptInbox::Entry out{};
    EXPECT(inbox.next(0, out) && body_of(out) == "keep-a" && inbox.next(out.serial, out) && body_of(out) == "keep-c");
}

void test_damage_and_failures() {
    Kv kv;
    {
        GroupKeptInbox inbox{kv};
        EXPECT(inbox.load() == GroupKeptInboxError::none);
        auto a = text(1, 1, "a"), b = text(1, 2, "b");
        EXPECT(inbox.keep(a) == GroupKeptInboxError::none && inbox.keep(b) == GroupKeptInboxError::none);
    }
    // A damaged record is dropped and frees its slot; the other stays.
    kv.committed["ot_group_in/i00"][20] ^= 1;
    GroupKeptInbox again{kv};
    EXPECT(again.load() == GroupKeptInboxError::none && again.kept() == 1 && again.dropped() == 1);
    EXPECT(kv.committed.count("ot_group_in/i00") == 0);
    // A write that fails stops the inbox; nothing is reported kept.
    kv.fail_write = true;
    auto c = text(1, 3, "c");
    EXPECT(again.keep(c) == GroupKeptInboxError::storage_failure && !again.loaded() && !again.has_room());
    kv.fail_write = false;
    EXPECT(again.keep(c) == GroupKeptInboxError::not_loaded);
    // A read that fails at load leaves it unloaded.
    kv.fail_read = true;
    GroupKeptInbox unreadable{kv};
    EXPECT(unreadable.load() == GroupKeptInboxError::storage_failure && !unreadable.loaded());
}

}  // namespace

int main() {
    test_keep_survives_restart();
    test_collect_and_serials_never_repeat();
    test_full_refuses_until_collected();
    test_forget_group();
    test_damage_and_failures();
    if (failures != 0) {
        std::cerr << failures << " kept group inbox assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS: 5 kept group inbox scenario groups\n";
    return EXIT_SUCCESS;
}
