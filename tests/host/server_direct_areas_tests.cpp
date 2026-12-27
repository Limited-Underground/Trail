// The storage areas of direct messages, as every build knows them: the fixed
// names, keys and sizes, and erasing a group's records without the feature.

#include "opentrail/server_direct_areas.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace opentrail;
using namespace opentrail::delivery;
using KvError = persistence::PersistentKvBackendError;

namespace {

#define EXPECT(condition)                                                    \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); \
            std::exit(1);                                                    \
        }                                                                    \
    } while (false)

class MemoryKv final : public persistence::PersistentKvBackend {
public:
    KvError read_blob(const char*, const char* space, const char* key, std::uint8_t* data, std::size_t capacity,
                      std::size_t& size) override {
        size = 0;
        if (fail_read) return KvError::io_failure;
        const auto found = committed.find(name(space, key));
        if (found == committed.end()) return KvError::not_found;
        EXPECT(capacity >= found->second.size());
        size = found->second.size();
        std::memcpy(data, found->second.data(), size);
        return KvError::none;
    }
    KvError write_blob(const char*, const char*, const char*, const std::uint8_t*, std::size_t) override {
        ++writes;
        return KvError::io_failure;
    }
    KvError erase_key(const char*, const char* space, const char* key) override {
        staged = name(space, key);
        return KvError::none;
    }
    KvError commit(const char*, const char*) override {
        if (commits_left == 0) return KvError::io_failure;
        --commits_left;
        committed.erase(staged);
        return KvError::none;
    }
    static std::string name(const char* space, const char* key) { return std::string(space) + "/" + key; }

    std::map<std::string, std::vector<std::uint8_t>> committed;
    std::string staged;
    std::size_t writes{0};
    std::size_t commits_left{1000};
    bool fail_read{false};
};

void put(MemoryKv& kv, const ServerDirectArea& area, std::size_t index, std::uint64_t group, std::uint8_t version = 1) {
    std::vector<std::uint8_t> record(area.record_bytes, 0x5a);
    server_direct_seal(area, version, group, record.data());
    ServerDirectKey key{};
    server_direct_key(area, index, key);
    kv.committed[MemoryKv::name(area.name, key)] = record;
}

// A change here breaks going back to an older build.
void fixed_shape() {
    EXPECT(std::strcmp(kServerDirectInbox.name, "ot_group_din") == 0 && kServerDirectInbox.records == 16 &&
           kServerDirectInbox.record_bytes == 160);
    EXPECT(std::strcmp(kServerDirectOutbox.name, "ot_group_dout") == 0 && kServerDirectOutbox.records == 16 &&
           kServerDirectOutbox.record_bytes == 160);
    EXPECT(std::strcmp(kServerDirectState.name, "ot_group_dst") == 0 && kServerDirectState.records == 21 &&
           kServerDirectState.record_bytes == 96);
    for (const auto* area : kServerDirectAreas) {
        EXPECT(std::strlen(area->name) <= 15);  // NVS
        for (std::size_t i = 0; i < area->records; ++i) {
            ServerDirectKey key{};
            server_direct_key(*area, i, key);
            EXPECT(server_direct_key_index(*area, key) == i);
        }
        ServerDirectKey past{};
        server_direct_key(*area, area->records, past);
        EXPECT(server_direct_key_index(*area, past) == area->records);
        for (const char* other : {"", "x00", "00", "i0", "o000", "s0a", "i:0", "s/9"})
            EXPECT(server_direct_key_index(*area, other) == area->records);
        EXPECT(server_direct_key_index(*area, nullptr) == area->records);
    }
    // The fixed bytes of one state record.
    std::array<std::uint8_t, 96> record{};
    server_direct_seal(kServerDirectState, 1, 0x0102030405060708ULL, record.data());
    const std::array<std::uint8_t, 12> head{'O', 'T', 's', 1, 1, 2, 3, 4, 5, 6, 7, 8};
    EXPECT(std::equal(head.begin(), head.end(), record.begin()));
    const std::array<std::uint8_t, 4> crc{0x96, 0xd6, 0xb2, 0x4c};
    EXPECT(std::equal(crc.begin(), crc.end(), record.end() - 4));
}

void checks_a_record() {
    for (const auto* area : kServerDirectAreas) {
        std::vector<std::uint8_t> record(area->record_bytes, 0x11);
        server_direct_seal(*area, 9, 77, record.data());
        std::uint64_t group = 0;
        EXPECT(server_direct_check(*area, record.data(), record.size(), group) && group == 77);
        EXPECT(!server_direct_check(*area, record.data(), record.size() - 1, group) && group == 0);
        for (std::size_t i = 0; i < record.size(); ++i) {
            auto damaged = record;
            damaged[i] ^= 0x20;
            EXPECT(!server_direct_check(*area, damaged.data(), damaged.size(), group));
        }
    }
    // A record of another area of the same size is not taken.
    std::vector<std::uint8_t> sent(160, 0);
    server_direct_seal(kServerDirectOutbox, 1, 77, sent.data());
    std::uint64_t group = 0;
    EXPECT(!server_direct_check(kServerDirectInbox, sent.data(), sent.size(), group));
}

void forgets_one_group() {
    for (const auto* area : kServerDirectAreas) {
        MemoryKv kv;
        put(kv, *area, 0, 7);
        put(kv, *area, 3, 8);
        put(kv, *area, 9, 7, 200);  // a later layout: erased all the same
        put(kv, *area, area->records - 1, 0);  // the board's own
        kv.committed[MemoryKv::name(area->name, area == &kServerDirectInbox ? "i05"
                                                : area == &kServerDirectOutbox ? "o05" : "s05")] = {1, 2, 3};
        EXPECT(forget_server_direct(kv, *area, 7));
        EXPECT(kv.committed.size() == 2 && kv.writes == 0);
        EXPECT(forget_server_direct(kv, *area, 7) && kv.committed.size() == 2);
        EXPECT(!forget_server_direct(kv, *area, 0) && kv.committed.size() == 2);
    }
    MemoryKv empty;
    EXPECT(forget_server_direct(empty, kServerDirectInbox, 7) && empty.writes == 0);
}

// Every cut leaves a state from which calling it again finishes.
void goes_on_after_a_cut() {
    for (std::size_t cut = 0; cut < 16; ++cut) {
        MemoryKv kv;
        for (std::size_t i = 0; i < 16; ++i) put(kv, kServerDirectOutbox, i, 7);
        kv.commits_left = cut;
        EXPECT(!forget_server_direct(kv, kServerDirectOutbox, 7) && kv.committed.size() == 16 - cut);
        kv.commits_left = 100;
        EXPECT(forget_server_direct(kv, kServerDirectOutbox, 7) && kv.committed.empty());
    }
    MemoryKv kv;
    put(kv, kServerDirectInbox, 0, 7);
    kv.fail_read = true;
    EXPECT(!forget_server_direct(kv, kServerDirectInbox, 7) && kv.committed.size() == 1);
}

}  // namespace

int main() {
    fixed_shape();
    checks_a_record();
    forgets_one_group();
    goes_on_after_a_cut();
    std::puts("PASS: 4 direct message storage area groups");
}
