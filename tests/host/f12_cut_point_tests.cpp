// F12 B12: the bench power-cut hook (OPENTRAIL_F12_CUT_TEST=1 for this suite).
//
// Drives the real QR group pair lanes, the real send counter lease store and
// the real receive floor store over an in-memory NVS. At every hook point it
// copies the committed store, as a power cut at that moment would leave it,
// then reopens each copy and checks the B12 pass rule:
// - a send counter is never issued twice (the next counter is above every
//   counter issued before the cut);
// - a receive floor never goes below a counter already accepted and released;
// - "body" leaves the previous record in force, "committed" keeps the new one.
// Scope: the QR group pair lanes, the only lanes whose keys are kept across a
// restart (D-179). Packet lanes (paired-device link, direct chats) and
// introduced pair lanes are bound to a key epoch that renews after every
// restart, so a cut there is followed by new lanes; the bench checks that.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "opentrail/evaluation_replay_store.hpp"
#include "opentrail/f12_cut_point.hpp"
#include "opentrail/group_qr_pair_lanes.hpp"
#include "opentrail/outbound_counter_lease_store.hpp"

#if !OPENTRAIL_F12_CUT_TEST
#error "build this suite with -DOPENTRAIL_F12_CUT_TEST=1"
#endif

using namespace opentrail;
namespace p = opentrail::persistence;
using Lanes = p::GroupQrPairLanes;
using Lane = p::GroupPairLane;

namespace {

int g_failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

class MemoryKv final : public p::PersistentKvBackend {
public:
    using Map = std::map<std::string, std::vector<std::uint8_t>>;
    Map committed;

    p::PersistentKvBackendError read_blob(const char*, const char* ns, const char* key, std::uint8_t* out,
                                          std::size_t capacity, std::size_t& size) override {
        const auto found = committed.find(name(ns, key));
        if (found == committed.end()) return p::PersistentKvBackendError::not_found;
        size = found->second.size();
        if (size > capacity) return p::PersistentKvBackendError::invalid_argument;
        std::copy(found->second.begin(), found->second.end(), out);
        return p::PersistentKvBackendError::none;
    }
    p::PersistentKvBackendError write_blob(const char*, const char* ns, const char* key, const std::uint8_t* data,
                                           std::size_t size) override {
        staged_key_ = name(ns, key);
        staged_.assign(data, data + size);
        return p::PersistentKvBackendError::none;
    }
    p::PersistentKvBackendError erase_key(const char*, const char* ns, const char* key) override {
        committed.erase(name(ns, key));
        return p::PersistentKvBackendError::none;
    }
    p::PersistentKvBackendError commit(const char*, const char*) override {
        committed[staged_key_] = staged_;
        return p::PersistentKvBackendError::none;
    }

private:
    static std::string name(const char* ns, const char* key) { return std::string(ns) + "/" + key; }
    std::string staged_key_;
    std::vector<std::uint8_t> staged_;
};

identity::roster::PublicKey key_of(std::uint8_t seed) {
    identity::roster::PublicKey key{};
    for (std::size_t i = 0; i < key.size(); ++i) key[i] = static_cast<std::uint8_t>(seed + i * 5 + 1);
    return key;
}

Lanes::Binding binding() {
    Lanes::Binding b{key_of(1), key_of(2), 0x0102030405060708ULL, {}, 2, 1};
    for (std::size_t i = 0; i < b.transaction.size(); ++i) b.transaction[i] = static_cast<std::uint8_t>(0x40 + i);
    return b;
}

p::OutboundCounterLeaseRequest request(unsigned lane) {
    p::OutboundCounterLeaseRequest r{{}, 1, 16};
    r.domain_id[0] = static_cast<std::uint8_t>(lane + 1);
    return r;
}

security_eval::EvaluationReplayStore::Context context(unsigned lane) {
    security_eval::EvaluationReplayStore::Context c{};
    c[0] = static_cast<std::uint8_t>(lane + 1);
    return c;
}

// What the board had issued or released when the hook fired.
struct Event {
    p::CutPoint point;
    MemoryKv::Map store;
    std::uint64_t issued;    // highest send counter handed out on data_tx
    std::uint64_t released;  // highest counter accepted and released on data_rx
};

MemoryKv* g_kv = nullptr;
std::vector<Event> g_events;
std::uint64_t g_issued = 0, g_released = 0;

void record(const p::CutPoint& point) { g_events.push_back({point, g_kv->committed, g_issued, g_released}); }

void test_classify() {
    std::uint8_t bytes[p::kPersistentSlotBytes];
    std::fill(std::begin(bytes), std::end(bytes), 0xff);
    p::CutKind kind{};
    p::CutStep step{};
    std::uint64_t value = 0;
    expect(!p::classify_cut_slot(bytes, kind, step, value), "blank slot is not reported");
    bytes[0] = 'X';
    expect(!p::classify_cut_slot(bytes, kind, step, value), "unknown record is not reported");
    bytes[0] = 'O'; bytes[1] = 'T'; bytes[2] = 'C'; bytes[3] = 'N';
    bytes[60] = 1; bytes[61] = 2; bytes[62] = 3; bytes[63] = 4;
    expect(!p::classify_cut_slot(bytes, kind, step, value), "wrong marker is not reported");
    std::fprintf(stderr, "  classify: ok\n");
}

void test_hook_points_and_cuts() {
    MemoryKv kv;
    g_kv = &kv;
    g_events.clear();
    g_issued = g_released = 0;
    p::set_f12_cut_handler(&record);
    const auto b = binding();
    {
        Lanes lanes(kv, b);
        expect(lanes.open() && lanes.fresh(), "lanes open fresh");
        // Start the four lanes in order, as GroupPairChannel::open does.
        for (unsigned i = 0; i < 2; ++i) {
            p::OutboundCounterLeaseStore store(*lanes.lane(static_cast<Lane>(i)));
            p::OutboundCounterAllocator counter(store);
            expect(counter.start(request(i)) == p::OutboundCounterError::none, "send lane starts");
        }
        for (unsigned i = 2; i < 4; ++i) {
            security_eval::EvaluationReplayStore replay(*lanes.lane(static_cast<Lane>(i)));
            expect(replay.start(context(i), true) == security_eval::ReplayError::none, "receive lane starts");
        }
    }
    const auto started = g_events.size();
    expect(started == 8, "four lane starts give eight hook points");
    {
        Lanes lanes(kv, b);
        expect(lanes.open(), "lanes reopen");
        p::OutboundCounterLeaseStore store(*lanes.lane(Lane::data_tx));
        p::OutboundCounterAllocator counter(store);
        expect(counter.start(request(0)) == p::OutboundCounterError::none, "data_tx resumes");
        for (int i = 0; i < 20; ++i) {  // crosses one more lease boundary
            const auto next = counter.next();
            expect(next.allocated(), "counter allocated");
            g_issued = next.counter;
        }
        security_eval::EvaluationReplayStore replay(*lanes.lane(Lane::data_rx));
        expect(replay.start(context(2), false) == security_eval::ReplayError::none, "data_rx resumes");
        for (std::uint64_t c : {5ULL, 9ULL, 12ULL}) {
            expect(replay.accept_authenticated(c) == security_eval::ReplayError::none, "accepted");
            g_released = c;
        }
        expect(replay.accept_authenticated(9) == security_eval::ReplayError::replay, "old counter refused");
    }
    p::set_f12_cut_handler(nullptr);

    // Every write gives exactly two hook points: body, then committed, same value.
    expect(g_events.size() % 2 == 0, "hook points come in pairs");
    unsigned counters = 0, floors = 0;
    for (std::size_t i = 0; i + 1 < g_events.size(); i += 2) {
        const auto& a = g_events[i].point;
        const auto& c = g_events[i + 1].point;
        expect(a.step == p::CutStep::body && c.step == p::CutStep::committed, "body then committed");
        expect(a.value == c.value && a.kind == c.kind && a.lane == c.lane && a.slot == c.slot,
               "one record per pair");
        expect(a.path == p::CutPath::group_qr_pair, "path is the QR group pair");
        expect((a.kind == p::CutKind::send_counter) == (a.lane < 2), "lane decides kind");
        (a.kind == p::CutKind::send_counter ? counters : floors)++;
    }
    // Resume of data_tx reserves 17..32 then 33..48; data_rx writes 5, 9, 12.
    expect(counters == 2 + 2 && floors == 2 + 3, "expected number of writes");

    // The cut at each hook point.
    std::size_t checked = 0;
    for (std::size_t i = started; i < g_events.size(); ++i) {
        const auto& e = g_events[i];
        MemoryKv copy;
        copy.committed = e.store;
        Lanes lanes(copy, b);
        expect(lanes.open() && !lanes.lost(), "a cut at a hook point reopens");
        if (e.point.lane == 0) {
            p::OutboundCounterLeaseStore store(*lanes.lane(Lane::data_tx));
            p::OutboundCounterAllocator counter(store);
            expect(counter.start(request(0)) == p::OutboundCounterError::none, "counter restarts after the cut");
            const auto next = counter.next();
            expect(next.allocated() && next.counter > e.issued, "no send counter is issued twice");
            if (e.point.step == p::CutStep::committed)
                expect(next.counter == e.point.value + 1, "committed lease is kept");
            else
                expect(next.counter <= e.point.value - 15, "body-only lease is not in force");
            ++checked;
        } else if (e.point.lane == 2) {
            security_eval::EvaluationReplayStore replay(*lanes.lane(Lane::data_rx));
            expect(replay.start(context(2), false) == security_eval::ReplayError::none,
                   "receive floor restarts after the cut");
            expect(replay.high_water() >= e.released, "no released counter is accepted again");
            if (e.point.step == p::CutStep::committed)
                expect(replay.high_water() == e.point.value, "committed floor is kept");
            else
                expect(replay.high_water() < e.point.value, "body-only floor is not in force");
            ++checked;
        }
    }
    expect(checked == g_events.size() - started, "every hook point checked");
    std::fprintf(stderr, "  hook points and cuts: ok (%zu cut copies)\n", checked);
}

void test_no_handler() {
    MemoryKv kv;
    g_kv = &kv;
    g_events.clear();
    p::set_f12_cut_handler(nullptr);
    Lanes lanes(kv, binding());
    expect(lanes.open(), "open");
    p::OutboundCounterLeaseStore store(*lanes.lane(Lane::data_tx));
    p::OutboundCounterAllocator counter(store);
    expect(counter.start(request(0)) == p::OutboundCounterError::none, "starts");
    expect(g_events.empty(), "no handler, no report");
    std::fprintf(stderr, "  no handler: ok\n");
}

}  // namespace

int main() {
    test_classify();
    test_hook_points_and_cuts();
    test_no_handler();
    if (g_failures) {
        std::fprintf(stderr, "f12_cut_point_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("PASS f12_cut_point_tests (3 groups)\n");
    return 0;
}
