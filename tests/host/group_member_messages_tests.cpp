// F8 member messages on the host: real libsodium, real Packet-v1 engine,
// real kept pair keys, lanes, message numbers and receive histories over an
// in-memory store. Two or three boards exchange frames through a test "air".

#include <sodium/crypto_hash_sha256.h>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include <string_view>

#include "group_test_fixtures.hpp"
#include "opentrail/group_member_messenger.hpp"

using namespace opentrail;
using group_test::Air;
using group_test::expect;
using group_test::MemoryKv;
namespace roster = identity::roster;
using Messenger = companion::GroupMemberMessenger;

namespace {

// Deterministic test bytes (the host libsodium build has no random source).
std::uint64_t g_seed = 0x9e3779b97f4a7c15ULL;
void randombytes_buf(void* out, std::size_t size) {
    auto* bytes = static_cast<std::uint8_t*>(out);
    for (std::size_t i = 0; i < size; ++i) {
        g_seed ^= g_seed << 13;
        g_seed ^= g_seed >> 7;
        g_seed ^= g_seed << 17;
        bytes[i] = static_cast<std::uint8_t>(g_seed);
    }
}

constexpr std::uint64_t kGroup = 0x1122334455667788ULL;

roster::PublicKey key_of(std::uint8_t seed) {
    roster::PublicKey key{};
    for (std::size_t i = 0; i < key.size(); ++i) key[i] = static_cast<std::uint8_t>(seed + i * 7 + 1);
    return key;
}

roster::Digest random_digest() {
    roster::Digest d{};
    randombytes_buf(d.data(), d.size());
    return d;
}

roster::Roster make_roster(std::uint32_t version, const std::vector<roster::PublicKey>& members) {
    roster::Roster r{};
    r.group_id = kGroup;
    r.version = version;
    r.previous.fill(0x5a);
    r.location_rule = roster::LocationRule::off;
    r.member_count = static_cast<std::uint8_t>(members.size());
    for (std::size_t i = 0; i < members.size(); ++i) {
        auto& m = r.members[i];
        m.role = i == 0 ? roster::Role::admin : roster::Role::member;
        m.added_in = static_cast<std::uint32_t>(i == 0 ? 1 : i + 1);
        m.key = members[i];
        const std::string alias = i == 0 ? "Admin" : "Member " + std::to_string(i + 1);
        std::copy(alias.begin(), alias.end(), m.alias.begin());
        m.alias_bytes = static_cast<std::uint8_t>(alias.size());
    }
    r.signature.fill(0x33);
    return r;
}

// The port of one simulated board. Rosters are kept as plain encoded bytes;
// the board's real roster owner (signature, chain) is tested elsewhere.
class Port final : public companion::GroupMessengerPort {
public:
    Port(MemoryKv& kv, const roster::PublicKey& self) : kv_(kv), self_(self), keys_(kv, self) {
        expect(keys_.reopen() == persistence::GroupQrPairKeyError::missing ||
                   keys_.reopen() == persistence::GroupQrPairKeyError::none,
               "pair keys open");
    }
    bool admin{false};
    bool held{false};
    std::vector<std::uint8_t> roster_bytes;
    unsigned offers{0};
    bool refuse_offers{false};

    void hold(const roster::Roster& r) {
        roster_bytes.assign(roster::kMaximumRosterBytes, 0);
        const auto n = roster::encode(r, roster_bytes.data(), roster_bytes.size());
        expect(n != 0, "roster encodes");
        roster_bytes.resize(n);
        held = true;
    }
    void keep_pair(const roster::PublicKey& peer, const roster::Digest& transaction,
                   const persistence::GroupQrPairKeys::Key& tx, const persistence::GroupQrPairKeys::Key& rx) {
        persistence::GroupQrPairKeys::Entry e{};
        e.peer = peer;
        e.epoch = 1;
        e.transaction = transaction;
        e.transmit = tx;
        e.receive = rx;
        expect(keys_.store(kGroup, e) == persistence::GroupQrPairKeyError::none, "pair keys kept");
    }
    void wipe_pairs() { expect(keys_.wipe_group(kGroup) == persistence::GroupQrPairKeyError::none, "wipe"); }

    bool local(roster::PublicKey& out) override {
        out = self_;
        return true;
    }
    bool fingerprint(const roster::PublicKey& key, roster::Fingerprint& out) override {
        return crypto_hash_sha256(out.data(), key.data(), key.size()) == 0;
    }
    bool pair_at(std::size_t g, std::size_t p, std::uint64_t& group, persistence::GroupQrPairKeys::Entry& out) override {
        return keys_.at(g, p, group, out);
    }
    bool owns_group(std::uint64_t group) override { return admin && group == kGroup; }
    bool view(std::uint64_t group, companion::GroupMemberView& out) override {
        if (!held || group != kGroup) return false;
        roster::Roster r{};
        if (roster::decode(roster_bytes.data(), roster_bytes.size(), r) != roster::FormatError::none) return false;
        out = {};
        out.admin = r.members[0].key;
        out.version = r.version;
        crypto_hash_sha256(out.digest.data(), roster_bytes.data(), roster_bytes.size());
        out.rule = r.location_rule;
        out.member_count = r.member_count;
        for (std::size_t i = 0; i < r.member_count; ++i) out.members[i] = r.members[i].key;
        return true;
    }
    std::size_t signed_roster(std::uint64_t group, std::uint8_t* out, std::size_t capacity) override {
        if (!admin || !held || group != kGroup || capacity < roster_bytes.size()) return 0;
        std::copy(roster_bytes.begin(), roster_bytes.end(), out);
        return roster_bytes.size();
    }
    bool offer_roster(std::uint64_t group, const roster::PublicKey& from, const std::uint8_t* bytes,
                      std::size_t size) override {
        ++offers;
        roster::Roster r{};
        if (refuse_offers || group != kGroup ||
            roster::decode(bytes, size, r) != roster::FormatError::none || r.members[0].key != from)
            return false;
        roster_bytes.assign(bytes, bytes + size);
        held = true;
        return true;
    }
    persistence::PersistentKvBackend& lane_storage() override { return kv_; }
    persistence::PersistentKvBackend& number_storage() override { return kv_; }
    persistence::PersistentKvBackend& receive_storage() override { return kv_; }

private:
    MemoryKv& kv_;
    roster::PublicKey self_;
    persistence::GroupQrPairKeys keys_;
};

struct Board {
    explicit Board(std::uint8_t seed) : key(key_of(seed)) { restart(); }
    void restart() {
        messenger.reset();
        port.reset();
        port = std::make_unique<Port>(kv, key);
        if (saved_bytes.size()) {
            port->roster_bytes = saved_bytes;
            port->held = true;
        }
        port->admin = admin;
        messenger = std::make_unique<Messenger>(*port, air);
    }
    void save() {
        saved_bytes = port->roster_bytes;
        admin = port->admin;
    }
    roster::PublicKey key;
    MemoryKv kv;
    Air air;
    std::unique_ptr<Port> port;
    std::unique_ptr<Messenger> messenger;
    std::vector<std::uint8_t> saved_bytes;
    bool admin{false};
};

struct World {
    std::vector<Board*> boards;
    std::uint64_t now{1000};
    unsigned delivered_frames{0};
    bool drop_to_second{false};
    // One poll on every board, then each frame goes to every other board.
    void step() {
        now += 100;
        for (auto* b : boards) b->messenger->service(now);
        for (std::size_t i = 0; i < boards.size(); ++i) {
            for (auto& frame : boards[i]->air.take()) {
                for (std::size_t j = 0; j < boards.size(); ++j) {
                    if (i == j || (drop_to_second && j == 1)) continue;
                    if (boards[j]->messenger->on_receive(frame.data(), frame.size(), now)) ++delivered_frames;
                }
            }
        }
    }
    void run(unsigned steps) {
        for (unsigned i = 0; i < steps; ++i) step();
    }
};

void pair_up(Board& admin, Board& member, const roster::Digest& transaction) {
    persistence::GroupQrPairKeys::Key a{}, b{};
    randombytes_buf(a.data(), a.size());
    randombytes_buf(b.data(), b.size());
    admin.port->keep_pair(member.key, transaction, a, b);
    member.port->keep_pair(admin.key, transaction, b, a);
}

bool inbox_has(Board& b, std::string_view text, std::uint32_t after = 0) {
    Messenger::Inbound in{};
    while (b.messenger->next_inbound(after, in)) {
        if (std::string_view(reinterpret_cast<const char*>(in.text.data()), in.size) == text) return true;
        after = in.serial;
    }
    return false;
}

unsigned inbox_count(Board& b) {
    unsigned n = 0;
    Messenger::Inbound in{};
    std::uint32_t after = 0;
    while (b.messenger->next_inbound(after, in)) {
        ++n;
        after = in.serial;
    }
    return n;
}

Messenger::SendResult say(Board& b, std::string_view text, std::uint64_t now) {
    return b.messenger->send_text(kGroup, reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), now);
}

// Admin A and joiner B: the roster reaches B, then texts go both ways.
void test_roster_then_texts() {
    Board a(10), b(20);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};

    // B has no roster yet: it cannot send.
    expect(say(b, "early", w.now).status == Messenger::Status::missing, "member without roster cannot send");
    w.run(40);
    expect(b.port->held && b.port->offers == 1, "roster delivered and offered once");
    expect(a.messenger->counters().rosters_sent == 1, "admin counted the roster");
    expect(b.port->roster_bytes == a.port->roster_bytes, "member holds the exact signed bytes");

    const auto sent = say(a, "hello group", w.now);
    expect(sent.status == Messenger::Status::ok && sent.number == 1 && sent.recipients == 1 && sent.no_pair == 0,
           "admin text queued for one member");
    w.run(20);
    expect(inbox_has(b, "hello group"), "member shows the admin text");
    Messenger::Inbound in{};
    expect(b.messenger->next_inbound(0, in) && in.sender == a.key && in.number == 1 && !in.conflict &&
               in.group == kGroup,
           "inbound names sender, number and group");
    auto d = a.messenger->delivery(kGroup, 1);
    expect(d && d->delivered == 1 && d->total == 1 && d->failed == 0, "delivered to 1 of 1");

    const auto back = say(b, "hi admin", w.now);
    expect(back.status == Messenger::Status::ok && back.recipients == 1, "member text to the admin");
    w.run(20);
    expect(inbox_has(a, "hi admin"), "admin shows the member text");
    d = b.messenger->delivery(kGroup, back.number);
    expect(d && d->delivered == 1, "member sees its text delivered");
    std::fprintf(stderr, "  roster then texts: ok\n");
}

// Exact replay of a delivered DATA frame, before and after a restart.
void test_replay() {
    Board a(11), b(21);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->held, "roster first");
    expect(say(a, "once", w.now).status == Messenger::Status::ok, "queued");
    // Capture A's DATA frame by hand.
    std::vector<std::uint8_t> data;
    for (unsigned i = 0; i < 10 && data.empty(); ++i) {
        w.now += 100;
        a.messenger->service(w.now);
        for (auto& f : a.air.take())
            if (f[3] == 1) data = f;
    }
    expect(!data.empty(), "captured a DATA frame");
    expect(b.messenger->on_receive(data.data(), data.size(), w.now), "first copy taken");
    expect(inbox_count(b) == 1, "shown once");
    expect(b.messenger->on_receive(data.data(), data.size(), w.now), "second copy answered from the ACK cache");
    expect(inbox_count(b) == 1, "duplicate not shown again");
    b.save();
    b.restart();
    expect(!b.messenger->on_receive(data.data(), data.size(), w.now), "replay after restart refused");
    expect(inbox_count(b) == 0, "nothing shown after restart");
    // Tampered copy: not taken.
    auto tampered = data;
    tampered[tampered.size() - 1] ^= 1;
    expect(!b.messenger->on_receive(tampered.data(), tampered.size(), w.now), "tampered frame refused");
    std::fprintf(stderr, "  replay and tamper: ok\n");
}

// Restarts keep counters ahead: after the sender restarts, its next frame is
// still above the receiver's floor; after the receiver restarts, it still
// takes new frames.
void test_restarts() {
    Board a(12), b(22);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(say(a, "one", w.now).status == Messenger::Status::ok, "one");
    w.run(20);
    a.save();
    a.restart();
    // The admin resends the roster once per boot; the member takes it as a duplicate.
    expect(say(a, "two", w.now).status == Messenger::Status::ok, "two");
    w.run(40);
    expect(inbox_has(b, "one") && inbox_has(b, "two"), "texts across an admin restart");
    Messenger::Inbound in{};
    std::uint32_t after = 0, last = 0;
    while (b.messenger->next_inbound(after, in)) {
        last = in.number;
        after = in.serial;
    }
    expect(last == 33, "message numbers skip the rest of the reserved batch after a restart");
    b.save();
    b.restart();
    expect(say(a, "three", w.now).status == Messenger::Status::ok, "three");
    w.run(20);
    expect(inbox_has(b, "three"), "member restart keeps receiving");
    expect(say(b, "back", w.now).status == Messenger::Status::ok, "member sends after restart");
    w.run(20);
    expect(inbox_has(a, "back"), "admin receives after member restart");
    std::fprintf(stderr, "  restarts: ok\n");
}

// A newer roster on the admin is delivered before the next text.
void test_roster_update_first() {
    Board a(13), b(23), c(33);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b, &c}};
    w.run(40);
    expect(b.port->offers == 1, "first roster");
    // C joins: roster 3, and its pair with the admin.
    a.port->hold(make_roster(3, {a.key, b.key, c.key}));
    pair_up(a, c, random_digest());
    a.messenger->invalidate();
    const auto sent = say(a, "welcome", w.now);
    expect(sent.status == Messenger::Status::ok && sent.recipients == 2, "text to two members");
    w.run(80);
    expect(b.port->offers == 2 && c.port->offers == 1, "roster 3 reached both members");
    expect(inbox_has(b, "welcome") && inbox_has(c, "welcome"), "both members show the text");
    // B to the group: only the admin has a pair with B (no introduced pairs yet).
    const auto from_b = say(b, "from b", w.now);
    expect(from_b.status == Messenger::Status::ok && from_b.recipients == 1 && from_b.no_pair == 1,
           "member text: one recipient, one member without a pair");
    w.run(20);
    expect(inbox_has(a, "from b") && !inbox_has(c, "from b"), "no relaying through the admin");
    const auto d = b.messenger->delivery(kGroup, from_b.number);
    expect(d && d->delivered == 1 && d->total == 1 && d->no_pair == 1, "delivery names the member without a pair");
    std::fprintf(stderr, "  roster update and three boards: ok\n");
}

// A member that refuses the roster never shows texts naming it; the admin
// gets no ACK and reports the text as failed after the retries.
void test_refused_roster_and_failure() {
    Board a(14), b(24);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    b.port->refuse_offers = true;
    World w{{&a, &b}};
    w.run(40);
    expect(!b.port->held && b.port->offers >= 1, "member refused the roster");
    const auto sent = say(a, "unseen", w.now);
    expect(sent.status == Messenger::Status::ok, "queued");
    w.run(600);  // 60 s: past every retry
    expect(!inbox_has(b, "unseen"), "no roster: text not shown");
    const auto d = a.messenger->delivery(kGroup, sent.number);
    expect(d && d->failed == 1 && d->delivered == 0, "admin reports the failure");
    // The failed text made the admin send the roster again; B refused that
    // copy too. Once B accepts, the next failed text brings the roster back.
    b.port->refuse_offers = false;
    const auto nudge = say(a, "nudge", w.now);
    w.run(800);
    expect(b.port->held, "roster accepted on retry");
    const auto dn = a.messenger->delivery(kGroup, nudge.number);
    expect(dn && dn->failed == 1, "the nudge itself failed (no roster yet)");
    // Radio silence to B: the next text fails too, and recovers once B is back.
    w.drop_to_second = true;
    const auto lost = say(a, "lost", w.now);
    w.run(600);
    const auto d2 = a.messenger->delivery(kGroup, lost.number);
    expect(d2 && d2->failed == 1, "silent member: failed");
    w.drop_to_second = false;
    const auto again = say(a, "again", w.now);
    w.run(60);
    expect(inbox_has(b, "again"), "link reopened after a failure");
    const auto d3 = a.messenger->delivery(kGroup, again.number);
    expect(d3 && d3->delivered == 1, "delivered after recovery");
    std::fprintf(stderr, "  refused roster and failures: ok\n");
}

// Frames from a pair with other keys, or from a board not on the roster.
void test_strangers() {
    Board a(15), b(25);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    persistence::GroupQrPairKeys::Key k1{}, k2{};
    randombytes_buf(k1.data(), k1.size());
    randombytes_buf(k2.data(), k2.size());
    // Same keys, different transaction on each side: nothing authenticates.
    a.port->keep_pair(b.key, random_digest(), k1, k2);
    b.port->keep_pair(a.key, random_digest(), k2, k1);
    World w{{&a, &b}};
    w.run(100);
    expect(!b.port->held && w.delivered_frames == 0, "other transaction: nothing taken");

    // A member not on the admin's roster: its texts are refused.
    Board c(16), d(26);
    c.port->admin = true;
    c.port->hold(make_roster(2, {c.key, key_of(99)}));
    pair_up(c, d, random_digest());
    d.port->hold(make_roster(2, {c.key, d.key}));  // d believes it is listed
    World w2{{&c, &d}};
    expect(say(d, "let me in", w2.now).status == Messenger::Status::ok, "queued on d");
    w2.run(100);
    expect(!inbox_has(c, "let me in") && c.messenger->counters().refused > 0, "unlisted sender refused");
    std::fprintf(stderr, "  strangers: ok\n");
}

// Bad input from the phone.
void test_send_checks() {
    Board a(17), b(27);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    const std::uint8_t bad_utf8[] = {0xc3, 0x28};
    expect(a.messenger->send_text(kGroup, bad_utf8, sizeof bad_utf8, 1).status == Messenger::Status::refused,
           "bad UTF-8 refused");
    const std::string long_text(81, 'x');
    expect(say(a, long_text, 1).status == Messenger::Status::refused, "81 bytes refused");
    expect(say(a, std::string(80, 'y'), 1).status == Messenger::Status::ok, "80 bytes accepted");
    const std::uint8_t ok_text[] = {'h', 'i'};
    expect(a.messenger->send_text(kGroup + 1, ok_text, sizeof ok_text, 1).status == Messenger::Status::missing,
           "unknown group");
    std::fprintf(stderr, "  send checks: ok\n");
}

// The lane records: binding, rebinding by a new join, damage.
void test_lanes() {
    using Lanes = persistence::GroupQrPairLanes;
    using Lane = persistence::GroupPairLane;
    MemoryKv kv;
    Lanes::Binding binding{key_of(1), key_of(2), kGroup, random_digest(), 1, 3};
    {
        Lanes lanes(kv, binding);
        expect(lanes.open() && lanes.fresh(), "first open is fresh");
        persistence::OutboundCounterLeaseStore store(*lanes.lane(Lane::data_tx));
        persistence::OutboundCounterAllocator counter(store);
        expect(counter.start({{1}, 1, 16}) == persistence::OutboundCounterError::none, "counter starts");
        expect(counter.next().counter == 1, "first counter");
    }
    expect(kv.count(Lanes::kNamespace) == 1, "one lane record written");
    {
        Lanes lanes(kv, binding);
        expect(lanes.open() && !lanes.fresh() && !lanes.blank(Lane::data_tx) && lanes.blank(Lane::ack_tx),
               "kept lane reopens");
        persistence::OutboundCounterLeaseStore store(*lanes.lane(Lane::data_tx));
        persistence::OutboundCounterAllocator counter(store);
        expect(counter.start({{1}, 1, 16}) == persistence::OutboundCounterError::none, "counter resumes");
        expect(counter.next().counter == 17, "next lease after a restart");
    }
    {
        auto rebound = binding;
        rebound.transaction = random_digest();
        Lanes lanes(kv, rebound);
        expect(lanes.open() && lanes.fresh(), "a new join at the same position starts blank");
    }
    {
        Lanes::Key name{};
        expect(Lanes::key(1, 3, Lane::data_tx, name), "key");
        auto& bytes = kv.committed[MemoryKv::name(Lanes::kNamespace, name.data())];
        bytes[50] ^= 1;
        Lanes lanes(kv, binding);
        expect(!lanes.open(), "damaged record refused, never reset");
        bytes[50] ^= 1;
    }
    {
        kv.fail_reads = true;
        Lanes lanes(kv, binding);
        expect(!lanes.open(), "read failure refused");
        kv.fail_reads = false;
    }
    {
        Lanes lanes(kv, binding);
        expect(lanes.open(), "reopen");
        kv.fail_writes = true;
        persistence::OutboundCounterLeaseStore store(*lanes.lane(Lane::data_tx));
        persistence::OutboundCounterAllocator counter(store);
        expect(counter.start({{1}, 1, 16}) != persistence::OutboundCounterError::none, "write failure fails");
        expect(lanes.faulted() && lanes.lane(Lane::data_tx) == nullptr, "faulted lanes give nothing");
        kv.fail_writes = false;
    }
    Lanes::Key name{};
    expect(!Lanes::key(10, 0, Lane::data_tx, name), "slot out of range");
    expect(!Lanes(kv, Lanes::Binding{}).open(), "empty binding refused");
    std::fprintf(stderr, "  lanes: ok\n");
}

// Stop Trust wipes the pair keys: the link ends and nothing more is sent.
void test_wipe_ends_pair() {
    Board a(18), b(28);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    a.port->wipe_pairs();
    a.messenger->invalidate();
    const auto sent = say(a, "after wipe", w.now);
    expect(sent.status == Messenger::Status::ok && sent.recipients == 0 && sent.no_pair == 1,
           "no pair after the wipe");
    w.run(40);
    expect(!inbox_has(b, "after wipe"), "nothing sent");
    std::fprintf(stderr, "  wipe ends the pair: ok\n");
}

}  // namespace

int main() {
    test_lanes();
    test_roster_then_texts();
    test_replay();
    test_restarts();
    test_roster_update_first();
    test_refused_roster_and_failure();
    test_strangers();
    test_send_checks();
    test_wipe_ends_pair();
    std::printf("PASS 9 F8 member message groups\n");
    return 0;
}
