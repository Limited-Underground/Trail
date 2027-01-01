// F8 member messages on the host: real libsodium, real Packet-v1 engine,
// real kept pair keys, lanes, message numbers and receive histories over an
// in-memory store. Two or three boards exchange frames through a test "air".

#include <sodium/crypto_hash_sha256.h>

#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <string_view>

#include "group_test_fixtures.hpp"
#if OPENTRAIL_SERVER_DIRECT
#include "opentrail/gateway_direct.hpp"
#include "opentrail/server_direct_phone.hpp"
#endif
#include "opentrail/configuration_store.hpp"
#include "opentrail/evaluation_replay_store.hpp"
#include "opentrail/group_member_messenger.hpp"
#include "opentrail/group_qr_pair_key_room.hpp"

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

roster::Roster make_roster(std::uint32_t version, const std::vector<roster::PublicKey>& members,
                           roster::LocationRule rule = roster::LocationRule::off) {
    roster::Roster r{};
    r.group_id = kGroup;
    r.version = version;
    r.previous.fill(0x5a);
    r.location_rule = rule;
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
    unsigned owns_calls{0};  // I-418: how often the messenger asks
    bool held{false};
    std::vector<std::uint8_t> roster_bytes;
    unsigned offers{0};
    bool refuse_offers{false};
    bool lose_view{false};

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
    bool free_place(const persistence::GroupQrPairPlaceRoom& room, std::size_t& dropped) {
        return persistence::free_pair_place(keys_, room, dropped) == persistence::GroupQrPairKeyError::none;
    }
    bool refuse_mark{false};
    // F12: the kept pair at (g, p) says its lanes have started.
    bool started(std::size_t g, std::size_t p) {
        std::uint64_t group = 0;
        persistence::GroupQrPairKeys::Entry e{};
        return keys_.at(g, p, group, e) && e.lanes_started;
    }
    void wipe_pairs() { expect(keys_.wipe_group(kGroup) == persistence::GroupQrPairKeyError::none, "wipe"); }

    bool lose_local{false};  // I-518: a pairing holds the identity
    bool local(roster::PublicKey& out) override {
        out = lose_local ? roster::PublicKey{} : self_;
        return !lose_local;
    }
    bool fingerprint(const roster::PublicKey& key, roster::Fingerprint& out) override {
        return key != lose_name && crypto_hash_sha256(out.data(), key.data(), key.size()) == 0;
    }
    roster::PublicKey lose_name{};  // its fingerprint cannot be read
    bool hide_pairs{false};  // D-377 part 3 test: the kept pairs read as absent
    bool pair_at(std::size_t g, std::size_t p, std::uint64_t& group, persistence::GroupQrPairKeys::Entry& out) override {
        if (hide_pairs || unreadable) return false;
        return keys_.at(g, p, group, out);
    }
    bool unreadable{false};  // I-518: the kept pairs cannot be read now
    bool pairs_readable() override { return !unreadable; }
    std::vector<TextDrop> drops;
    void text_dropped(std::uint64_t, std::uint32_t, unsigned, TextDrop reason) override { drops.push_back(reason); }
    bool mark_lanes_started(std::size_t g, std::size_t p, const roster::Digest& transaction) override {
        if (refuse_mark) return false;
        if (keys_.mark_lanes_started(g, p, transaction) == persistence::GroupQrPairKeyError::none) return true;
        expect(keys_.reopen() == persistence::GroupQrPairKeyError::none, "pair keys reopen");
        return false;
    }
    bool owns_group(std::uint64_t group) override {
        ++owns_calls;
        return admin && !lose_owner && group == kGroup;
    }
    bool lose_owner{false};  // the group records cannot be read now
    bool view(std::uint64_t group, companion::GroupMemberView& out) override {
        if (!held || lose_view || group != kGroup) return false;
        roster::Roster r{};
        if (roster::decode(roster_bytes.data(), roster_bytes.size(), r) != roster::FormatError::none) return false;
        out = {};
        out.admin = r.members[0].key;
        out.version = r.version;
        crypto_hash_sha256(out.digest.data(), roster_bytes.data(), roster_bytes.size());
        out.rule = r.location_rule;
        out.member_count = r.member_count;
        for (std::size_t i = 0; i < r.member_count; ++i) {
            out.members[i] = r.members[i].key;
            out.added_in[i] = r.members[i].added_in;
        }
        out.ended = (r.flags & roster::kFlagEnded) != 0;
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
    // D-337 (I-425): a stand-in signature (SHA-256 of key | body, twice), so a
    // leave names who signed it; the board's real Ed25519 path is tested with
    // the identity owner.
    static roster::Signature fake_signature(const roster::PublicKey& key, const std::uint8_t* body,
                                            std::size_t size) {
        std::vector<std::uint8_t> in(key.begin(), key.end());
        in.insert(in.end(), body, body + size);
        roster::Signature out{};
        crypto_hash_sha256(out.data(), in.data(), in.size());
        crypto_hash_sha256(out.data() + 32, out.data(), 32);
        return out;
    }
    bool forge_leave{false};
    unsigned removals{0};
    bool sign_leave(const std::uint8_t* body, std::size_t size, roster::Signature& out) override {
        out = fake_signature(self_, body, size);
        if (forge_leave) out[5] ^= 1;
        return companion::group_member_wire::leave_signing_input(body, size);
    }
    bool verify_leave(const roster::PublicKey& member, const std::uint8_t* body, std::size_t size,
                      const roster::Signature& signature) override {
        return signature == fake_signature(member, body, size);
    }
    // #549 review: the kept leave lives in the board's storage (survives restart).
    bool refuse_keep{false};
    bool keep_leave(std::uint64_t group, std::uint32_t version) override {
        if (refuse_keep) return false;
        std::vector<std::uint8_t> bytes(12);
        for (int i = 0; i < 8; ++i) bytes[i] = static_cast<std::uint8_t>(group >> (8 * i));
        for (int i = 0; i < 4; ++i) bytes[8 + i] = static_cast<std::uint8_t>(version >> (8 * i));
        kv_.committed["test_leave"] = bytes;
        return true;
    }
    bool unreadable_leave{false};
    KeptLeave kept_leave(std::uint64_t& group, std::uint32_t& version) override {
        if (unreadable_leave) return KeptLeave::unavailable;
        const auto found = kv_.committed.find("test_leave");
        if (found == kv_.committed.end() || found->second.size() != 12) return KeptLeave::none;
        group = 0;
        version = 0;
        for (int i = 7; i >= 0; --i) group = (group << 8) | found->second[i];
        for (int i = 3; i >= 0; --i) version = (version << 8) | found->second[8 + i];
        return KeptLeave::kept;
    }
    unsigned leaves_done{0}, leaves_dropped{0};
    void leave_done(std::uint64_t) override {
        ++leaves_done;
        kv_.committed.erase("test_leave");
    }
    // I-314: the member's pair keys of an ended group go once the admin is quiet.
    unsigned ended_wipes{0};
    std::uint64_t ended_wiped_group{0};
    bool wipe_ended_group_keys(std::uint64_t group) override {
        ++ended_wipes;
        ended_wiped_group = group;
        return keys_.wipe_group(group) == persistence::GroupQrPairKeyError::none;
    }
    // #549 review: the record goes, kept pair keys stay.
    void leave_dropped(std::uint64_t) override {
        ++leaves_dropped;
        kv_.committed.erase("test_leave");
    }
    bool refuse_remove{false};
    bool remove_member(std::uint64_t group, const roster::PublicKey& member) override {
        roster::Roster r{};
        if (refuse_remove || !admin || !held || group != kGroup ||
            roster::decode(roster_bytes.data(), roster_bytes.size(), r) != roster::FormatError::none)
            return false;
        roster::Roster next = r;
        next.member_count = 0;
        for (std::size_t i = 0; i < r.member_count; ++i)
            if (r.members[i].key != member) next.members[next.member_count++] = r.members[i];
        if (next.member_count == r.member_count) return true;
        next.version = r.version + 1;
        hold(next);
        ++removals;
        return true;
    }
    persistence::PersistentKvBackend& lane_storage() override { return kv_; }
    persistence::PersistentKvBackend& number_storage() override { return kv_; }
    persistence::PersistentKvBackend& receive_storage() override { return kv_; }
    // D-377 (I-465): with keep_texts, received texts are kept in storage.
    bool keep_texts{false};
    persistence::PersistentKvBackend* inbox_storage() override { return keep_texts ? &kv_ : nullptr; }
    // I-504: each kept text is reported (for the board's log).
    std::size_t kept_reports{0};
    std::uint32_t kept_number{0}, kept_serial{0};
    roster::PublicKey kept_sender{};
    void text_kept(std::uint64_t group, const roster::PublicKey& sender, std::uint32_t number,
                   std::uint32_t serial) override {
        if (group != kGroup) return;
        ++kept_reports;
        kept_sender = sender;
        kept_number = number;
        kept_serial = serial;
    }
    // D-377 part 2: with keep_sent, sent texts are kept in storage.
    bool keep_sent{false};
    persistence::PersistentKvBackend* outbox_storage() override { return keep_sent ? &kv_ : nullptr; }
    persistence::PersistentKvBackend* ended_storage() override { return keep_sent ? &kv_ : nullptr; }
    // I-212: the board's sharing lease, as the location owner reports it.
    // D-286: sharing_on with no frame is a kept choice with no fresh fix.
    std::optional<location::v1::Frame> sharing;
    bool sharing_on{false};
    bool sharing_known{true};  // I-537: false while the kept choices cannot be read
    unsigned position_reads{0};
    location::v1::Share position(std::uint64_t group, std::uint64_t) override {
        ++position_reads;
        if (group != kGroup) return {};
        return {sharing.has_value() || sharing_on, sharing, location::v1::Source::board, sharing_known};
    }
    // The frame this board's phone would share under its current roster.
    location::v1::Frame frame_here(std::int32_t lat, std::int32_t lon, std::uint32_t age_ms = 1000) {
        companion::GroupMemberView v{};
        expect(view(kGroup, v), "view for a position");
        return {{location::v1::ScopeKind::group, kGroup, v.version, v.digest}, location::v1::Event::position,
                {lat, lon}, age_ms};
    }

#if OPENTRAIL_SERVER_DIRECT
    bool direct_on{false}, gateway{false};
    bool direct_parts(DirectParts& out) override {
        out = {&kv_, &kv_, &kv_, gateway};
        return direct_on;
    }
    bool direct_random(std::uint8_t* out, std::size_t size) override {
        randombytes_buf(out, size);
        return true;
    }
#endif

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
        port->keep_texts = keep_texts;
        port->keep_sent = keep_sent;
#if OPENTRAIL_SERVER_DIRECT
        port->direct_on = direct_on;
        port->gateway = gateway;
#endif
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
    bool keep_texts{false};
    bool keep_sent{false};
    bool direct_on{false}, gateway{false};
};

struct World {
    std::vector<Board*> boards;
    std::uint64_t now{1000};
    unsigned delivered_frames{0};
    unsigned first_sent{0};  // frames the first board put on the air
    bool drop_to_second{false};
    bool drop_to_first{false};
    // Out of range of each other: every board runs, nothing is heard.
    bool apart{false};
    // One poll on every board, then each frame goes to every other board.
    void step() {
        now += 100;
        for (auto* b : boards) b->messenger->service(now);
        for (std::size_t i = 0; i < boards.size(); ++i) {
            for (auto& frame : boards[i]->air.take()) {
                if (i == 0) ++first_sent;
                for (std::size_t j = 0; j < boards.size(); ++j) {
                    if (apart || i == j || (drop_to_second && j == 1) || (drop_to_first && j == 0)) continue;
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

// I-550 (bench 2026-12-26): right after a join the radio is still taken for a
// poll or two. The first roster piece goes as soon as it is free, not 5 s later.
void test_first_roster_after_a_busy_radio() {
    Board a(11), b(21);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    a.air.busy = true;
    w.run(8);
    expect(w.first_sent == 0 && !b.port->held, "nothing goes while the radio is busy");
    a.air.busy = false;
    w.run(4);
    expect(w.first_sent != 0, "the first piece goes within 0.4 s of a free radio");
    w.run(10);
    expect(b.port->held && b.port->roster_bytes == a.port->roster_bytes, "the member holds the roster a second later");
    std::fprintf(stderr, "  first roster after a busy radio: ok\n");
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
    // Gateway build (I-514): whose frame this moment's was.
    roster::PublicKey from{};
    expect(b.messenger->heard_from(w.now, from) && from == a.key, "the frame was A's");
    expect(!b.messenger->heard_from(w.now + 1, from), "no frame at another moment");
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
    expect(!b.messenger->heard_from(w.now, from), "a refused frame is no member's");
    std::fprintf(stderr, "  replay and tamper: ok\n");
}

// I-524 (bench 2026-12-23): a direct chat frame has the same sender and
// recipient as the group frames of two boards that share groups. Closed links
// do not open for it, nor for an ACK; one opens for its own DATA.
void test_foreign_frame_opens_no_link() {
    Board a(11), b(21);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->held && b.messenger->counters().links_opened == 1, "one link opened for the roster");
    expect(say(a, "hello", w.now).status == Messenger::Status::ok, "queued");
    std::vector<std::uint8_t> data, ack;
    for (unsigned i = 0; i < 20 && ack.empty(); ++i) {
        w.now += 100;
        a.messenger->service(w.now);
        for (auto& f : a.air.take())
            if (f[3] == 1) {
                data = f;
                expect(b.messenger->on_receive(f.data(), f.size(), w.now), "taken");
            }
        b.messenger->service(w.now);
        for (auto& f : b.air.take())
            if (f[3] == 2) ack = f;
    }
    expect(!data.empty() && !ack.empty(), "captured a DATA and its ACK");
    // Another text the restarted board has not seen.
    a.messenger->on_receive(ack.data(), ack.size(), w.now);
    expect(say(a, "again", w.now).status == Messenger::Status::ok, "queued");
    std::vector<std::uint8_t> next;
    for (unsigned i = 0; i < 20 && next.empty(); ++i) {
        w.now += 100;
        a.messenger->service(w.now);
        for (auto& f : a.air.take())
            if (f[3] == 1 && f != data) next = f;
    }
    expect(!next.empty(), "captured the next DATA");
    b.save();
    b.restart();
    a.save();
    a.restart();
    auto foreign = next;  // the same header under other keys
    foreign[foreign.size() - 1] ^= 1;
    const auto stored = b.kv.committed;
    for (unsigned i = 0; i < 5; ++i)
        expect(!b.messenger->on_receive(foreign.data(), foreign.size(), w.now), "no pair's frame");
    expect(b.messenger->counters().links_opened == 0 && b.kv.committed == stored, "no link opened, nothing written");
    expect(!a.messenger->on_receive(ack.data(), ack.size(), w.now) && a.messenger->counters().links_opened == 0,
           "an ACK opens no link");
    expect(b.messenger->on_receive(next.data(), next.size(), w.now) && b.messenger->counters().links_opened == 1,
           "its own DATA opens the link and is taken");
    expect(inbox_has(b, "again"), "and the text is there");
    std::fprintf(stderr, "  I-524 a foreign frame opens no link: ok\n");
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
    std::uint32_t after = 0, last = 0, missing = 0xff;
    while (b.messenger->next_inbound(after, in)) {
        last = in.number;
        missing = in.missing_before;
        after = in.serial;
    }
    // I-211: a restart continues right after the last number, so the
    // receiver reports no lost texts.
    expect(last == 2 && missing == 0, "message numbers continue after a restart with no gap");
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

// D-377 part 1 (I-465): a text the board acknowledged is kept in storage
// until the phone collects it, across a restart before the phone read it.
void test_kept_texts_survive_a_restart() {
    Board a(14), b(24);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    b.keep_texts = true;
    b.port->keep_texts = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    const auto sent = say(a, "kept one", w.now);
    w.run(20);
    auto d = a.messenger->delivery(kGroup, sent.number);
    expect(d && d->delivered == 1, "the member acknowledged the text");
    // I-504: the kept text was reported once, with its sender, number and serial.
    {
        Messenger::Inbound first{};
        expect(b.port->kept_reports == 1 && b.port->kept_sender == a.key && b.port->kept_number == sent.number &&
                   b.messenger->next_inbound(0, first) && b.port->kept_serial == first.serial,
               "the kept text is reported with its serial");
    }
    // The member restarts before its phone read anything.
    b.save();
    b.restart();
    b.messenger->collect_inbound(0);  // the phone's first read after the restart
    expect(inbox_has(b, "kept one"), "the acknowledged text survived the restart");
    // The phone collects it (reads after its serial): it leaves storage.
    Messenger::Inbound in{};
    expect(b.messenger->next_inbound(0, in), "kept text readable");
    b.messenger->collect_inbound(in.serial);
    expect(!b.messenger->next_inbound(0, in), "a collected text is gone");
    b.save();
    b.restart();
    b.messenger->collect_inbound(0);
    expect(!b.messenger->next_inbound(0, in), "and stays gone after another restart");
    // Serials go on above the collected one.
    const auto second = say(a, "kept two", w.now);
    w.run(20);
    expect(b.messenger->next_inbound(0, in) && in.serial > 1 && in.number == second.number,
           "a later text gets a higher serial");
    std::fprintf(stderr, "  kept texts survive a restart: ok\n");
}

// D-377 (I-465): with every kept slot holding an uncollected text, the next
// text is refused (no ACK); once the phone collects, texts get through again.
void test_kept_texts_full_refuses() {
    Board a(15), b(25);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    b.keep_texts = true;
    b.port->keep_texts = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    for (std::size_t i = 0; i < delivery::GroupKeptInbox::kSlots; ++i) {
        expect(say(a, "fill " + std::to_string(i), w.now).status == Messenger::Status::ok, "fill");
        w.run(20);
    }
    expect(inbox_count(b) == delivery::GroupKeptInbox::kSlots, "every slot holds a text");
    const auto over = say(a, "one too many", w.now);
    w.run(20);
    expect(b.messenger->counters().inbox_full >= 1 && !inbox_has(b, "one too many"),
           "the text over the limit is refused, not shown");
    auto d = a.messenger->delivery(kGroup, over.number);
    expect(d && d->delivered == 0, "and not acknowledged");
    // The phone collects everything; the next text is kept again.
    Messenger::Inbound in{};
    std::uint32_t last = 0;
    while (b.messenger->next_inbound(last, in)) last = in.serial;
    b.messenger->collect_inbound(last);
    expect(say(a, "after collecting", w.now).status == Messenger::Status::ok, "send after collect");
    w.run(40);
    expect(inbox_has(b, "after collecting"), "texts get through once the phone collected");
    std::fprintf(stderr, "  kept texts full refuses: ok\n");
}

// D-377 part 2: a sent text is kept in storage before its first copy goes.
// The sender restarts while the member is out of range; once the member is
// back (heard), the kept text arrives. A text kept 24 h of running time is
// given up for the members still waiting.
void test_kept_sent_texts_survive_a_restart() {
    Board a(16), b(26);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    a.keep_sent = true;
    a.port->keep_sent = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    w.drop_to_second = true;
    const auto sent = say(a, "while away", w.now);
    expect(sent.status == Messenger::Status::ok, "kept and queued");
    w.run(600);
    auto d = a.messenger->delivery(kGroup, sent.number);
    expect(d && d->delivered == 0 && d->failed == 0, "waiting while the member is away");
    // The sender restarts: the kept text comes back, still waiting.
    a.save();
    a.restart();
    w.run(5);
    d = a.messenger->delivery(kGroup, sent.number);
    expect(a.messenger->counters().texts_restored == 1 && d && d->total == 1 && d->delivered == 0,
           "the kept text came back after the restart");
    w.drop_to_second = false;
    w.run(200);
    d = a.messenger->delivery(kGroup, sent.number);
    expect(inbox_has(b, "while away") && d && d->delivered == 1, "it arrives once the member is reachable");
    // Delivered state is kept too.
    a.save();
    a.restart();
    w.run(5);
    d = a.messenger->delivery(kGroup, sent.number);
    expect(d && d->delivered == 1, "delivered stays delivered after another restart");
    // A text that has waited almost 24 h of running time (as saved) is given
    // up within the next refresh.
    w.drop_to_second = true;
    const auto old = say(a, "too old", w.now);
    w.run(20);
    {
        delivery::GroupKeptOutbox out{a.kv};
        expect(out.load() == delivery::GroupKeptOutboxError::none, "outbox readable");
        for (std::size_t i = 0; i < delivery::GroupKeptOutbox::kSlots; ++i)
            if (out.used(i) && out.entry(i).number == old.number) {
                auto e = out.entry(i);
                e.age_ms = Messenger::kSentLifetimeMs - 1000;
                expect(out.save(i, e) == delivery::GroupKeptOutboxError::none, "aged");
            }
    }
    a.save();
    a.restart();
    w.run(40);
    d = a.messenger->delivery(kGroup, old.number);
    expect(d && d->failed == 1 && d->delivered == 0 && a.messenger->counters().texts_expired == 1,
           "given up after 24 h of running time");
    // Clear drops the group's kept sent texts.
    expect(a.messenger->forget_outbound(kGroup) && !a.messenger->delivery(kGroup, sent.number), "Clear drops them");
    a.save();
    a.restart();
    w.run(5);
    expect(a.messenger->counters().texts_restored == 0, "and they stay gone after a restart");
    std::fprintf(stderr, "  kept sent texts survive a restart: ok\n");
}

// I-533: a member that has nothing to send is never heard, so a text it missed
// goes again on a timer. `b` (a member, so no roster work) writes to the admin.
struct QuietPair {
    Board a, b;
    World w;
    explicit QuietPair(std::uint8_t seed) : a(seed), b(static_cast<std::uint8_t>(seed + 10)), w{{&a, &b}} {
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}));
        a.admin = true;
        b.keep_sent = b.port->keep_sent = true;
        pair_up(a, b, random_digest());
        w.run(40);
        expect(b.port->held, "roster first");
    }
    bool arrived(std::uint32_t number) const {
        const auto d = b.messenger->delivery(kGroup, number);
        return d && d->delivered == 1;
    }
};

void test_timed_tries_member_never_answers() {
    QuietPair q(60);
    q.w.boards = {&q.b};  // the admin is gone; first_sent counts b's frames
    q.w.first_sent = 0;
    for (const char* text : {"one", "two", "three"})
        expect(say(q.b, text, q.w.now).status == Messenger::Status::ok, "kept");
    std::vector<std::uint64_t> failed_at;
    std::uint64_t working = 0;
    const auto began = q.w.now;
    while (q.w.now < began + 4 * 3600000ULL) {
        const auto before = q.b.messenger->counters().text_waits;
        q.w.step();
        if (q.b.messenger->has_work()) working += 100;
        if (q.b.messenger->counters().text_waits != before) failed_at.push_back(q.w.now);
    }
    // Waits between rounds: 1, 2 and 5 minutes, one of 10 while the member was
    // heard less than 10 minutes ago, else 30.
    const std::vector<std::uint64_t> waits{60000, 120000, 300000};
    expect(failed_at.size() >= 10 && failed_at.size() <= 13, "about one round per 30 minutes after the first tries");
    std::uint64_t round = failed_at[0] - began;
    for (std::size_t i = 1; i < failed_at.size(); ++i) {
        const auto gap = failed_at[i] - failed_at[i - 1];
        const auto wait = i <= waits.size() ? waits[i - 1]
                          : i == waits.size() + 1 && gap < Messenger::kSilentCheckInMs ? Messenger::kTextTryMs
                                                                                       : Messenger::kSilentCheckInMs;
        expect(gap >= wait && gap <= wait + round + 1000, "the waits grow to the slow rate");
    }
    expect(q.w.first_sent <= failed_at.size() * 4, "one text per round, at most four frames");
    expect(working <= failed_at.size() * (round + 1000), "waiting between rounds is not work");
    const auto d = q.b.messenger->delivery(kGroup, 1);
    expect(d && d->delivered == 0 && d->failed == 0, "still waiting, not failed");
    // A new text is a try at once and starts the short waits again.
    const auto waits_before = q.b.messenger->counters().text_waits;
    expect(say(q.b, "four", q.w.now).status == Messenger::Status::ok, "a fourth text");
    q.w.run(1200);  // two minutes
    expect(q.b.messenger->counters().text_waits == waits_before + 2, "at once, and again after a minute");
    std::fprintf(stderr, "  timed tries to a member that never answers: ok (%zu rounds, %u frames in 4 h)\n",
                 failed_at.size(), q.w.first_sent);
}

void test_timed_tries_member_back_quietly() {
    // Missed once while near: it arrives by the first timed try.
    {
        QuietPair q(62);
        q.w.drop_to_first = true;
        const auto sent = say(q.b, "missed", q.w.now);
        q.w.run(400);
        expect(q.b.messenger->counters().text_waits == 1 && !q.arrived(sent.number), "one round unanswered");
        q.w.drop_to_first = false;
        const auto heard = q.b.messenger->counters().received + q.b.messenger->counters().rosters_received;
        q.w.run(700);
        expect(q.arrived(sent.number) && inbox_has(q.a, "missed"), "arrives though the member sent nothing");
        expect(q.b.messenger->counters().received + q.b.messenger->counters().rosters_received == heard,
               "nothing but its ACK was heard");
    }
    // Away for 90 minutes with three texts waiting, then back without a word.
    QuietPair q(64);
    q.w.apart = true;
    std::uint32_t last = 0;
    for (const char* text : {"first", "second", "third"}) last = say(q.b, text, q.w.now).number;
    q.w.run(54000);
    q.w.apart = false;
    unsigned steps = 0;
    while (!q.arrived(last) && steps < 20000) {
        q.w.step();
        ++steps;
    }
    expect(q.arrived(last) && steps <= 18600, "all of them within 31 minutes of coming back");
    expect(inbox_count(q.a) == 3 && inbox_has(q.a, "first") && inbox_has(q.a, "second") && inbox_has(q.a, "third"),
           "each shown once");
    q.w.run(600);
    expect(!q.b.messenger->has_work(), "nothing left to do");
    std::fprintf(stderr, "  timed tries reach a member back quietly: ok\n");
}

void test_timed_tries_after_a_restart() {
    for (const bool sender : {true, false}) {
        QuietPair q(sender ? 66 : 68);
        q.w.apart = true;
        const auto sent = say(q.b, "over a restart", q.w.now);
        q.w.run(6000);  // ten minutes: past the short waits
        auto& board = sender ? q.b : q.a;
        board.save();
        board.restart();
        q.w.run(400);  // a restarted sender tries once at once, and misses again
        if (sender) expect(q.b.messenger->counters().texts_restored == 1 &&
                               q.b.messenger->counters().text_waits == 1, "kept, and one try after the restart");
        expect(!q.arrived(sent.number), "still waiting");
        q.w.apart = false;
        q.w.run(sender ? 700 : 18600);
        expect(q.arrived(sent.number) && inbox_count(q.a) == 1, "it arrives by a timed try, once");
    }
    std::fprintf(stderr, "  timed tries after a restart: ok\n");
}

// Four members away and one near: the tries to the four stay one at a time and
// few, and the near one gets its texts as before.
void test_timed_tries_several_members() {
    Board a(70);
    std::vector<std::unique_ptr<Board>> members;
    std::vector<roster::PublicKey> keys{a.key};
    for (std::uint8_t i = 0; i < 5; ++i) {
        members.push_back(std::make_unique<Board>(static_cast<std::uint8_t>(80 + 10 * i)));
        keys.push_back(members.back()->key);
    }
    a.port->admin = true;
    a.port->hold(make_roster(6, keys));
    World w{{&a}};
    for (auto& m : members) {
        pair_up(a, *m, random_digest());
        w.boards.push_back(m.get());
    }
    w.run(600);
    for (auto& m : members) expect(m->port->held, "every member has the roster");
    w.boards = {&a, members[4].get()};  // the near one has the last pair
    for (const char* text : {"t1", "t2", "t3"}) expect(say(a, text, w.now).recipients == 5, "to five");
    w.run(1200);
    expect(inbox_count(*members[4]) == 3, "the near member has all three within two minutes");
    w.run(7200);  // past the first 10 minutes, when the roster goes often too
    const auto frames = w.first_sent;
    const auto rounds = a.messenger->counters().text_waits;
    std::uint64_t ended = 0;
    for (unsigned i = 0; i < 36000; ++i) {  // one hour
        const auto before = a.messenger->counters().text_waits;
        w.step();
        const auto now_ended = a.messenger->counters().text_waits - before;
        if (now_ended == 0) continue;
        expect(now_ended == 1 && (ended == 0 || w.now - ended >= Messenger::kTextTryGapMs + 15000),
               "one timed round at a time, with a pause after it");
        ended = w.now;
    }
    const auto hour_rounds = a.messenger->counters().text_waits - rounds;
    const auto hour_frames = w.first_sent - frames;
    expect(hour_rounds >= 4 && hour_rounds <= 4 * 3, "at most three text rounds per silent member in an hour");
    expect(hour_frames <= 4 * 3 * 2 * 4, "texts and rosters together stay bounded");
    const auto sent_at = w.now;
    const auto sent = say(a, "now", w.now);
    while (!inbox_has(*members[4], "now") && w.now < sent_at + 60000) w.step();
    expect(sent.status == Messenger::Status::ok && w.now < sent_at + 30000, "the near member is not kept waiting");
    std::fprintf(stderr, "  timed tries to several members: ok (%u text rounds, %u frames in an hour, %llu ms)\n",
                 static_cast<unsigned>(hour_rounds), hour_frames, static_cast<unsigned long long>(w.now - sent_at));
}

// D-377 part 2: at most kSentPerGroup texts of one group are kept; the next
// one replaces the oldest whose recipients all answered, else the oldest.
// I-518: a text waits for a member while this board's identity (a pairing
// holds it) or its pair records cannot be read for minutes. Neither ends the
// pair, so the text stays, and arrives once the member is reachable.
void test_waiting_text_outlives_unreadable_records() {
    for (const bool identity : {true, false}) {
        Board a(16), b(26);
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}));
        a.keep_sent = true;
        a.port->keep_sent = true;
        pair_up(a, b, random_digest());
        World w{{&a, &b}};
        w.run(40);
        w.drop_to_second = true;
        const auto sent = say(a, "still waiting", w.now);
        w.run(300);
        (identity ? a.port->lose_local : a.port->unreadable) = true;
        w.run(3000);  // 5 minutes
        auto d = a.messenger->delivery(kGroup, sent.number);
        expect(d && d->total == 1 && d->failed == 0 && d->delivered == 0, "still waiting while unreadable");
        (identity ? a.port->lose_local : a.port->unreadable) = false;
        w.drop_to_second = false;
        w.run(3200);  // the next timed try (I-533): at most five minutes
        d = a.messenger->delivery(kGroup, sent.number);
        expect(inbox_has(b, "still waiting") && d && d->delivered == 1 && d->failed == 0, "it arrives afterwards");
        expect(a.port->drops.empty(), "nothing dropped");
        // The limit: a text that waited 24 h is given up even while unreadable.
        w.drop_to_second = true;
        const auto old = say(a, "too old", w.now);
        w.run(20);
        (identity ? a.port->lose_local : a.port->unreadable) = true;
        w.now += Messenger::kSentLifetimeMs;
        w.run(40);
        d = a.messenger->delivery(kGroup, old.number);
        expect(d && d->failed == 1 && a.port->drops == std::vector{Port::TextDrop::expired_unreadable},
               "given up after 24 h, with the reason");
        // A pair confirmed gone still ends its waiting texts.
        (identity ? a.port->lose_local : a.port->unreadable) = false;
        w.run(40);
        const auto last = say(a, "pair ends", w.now);
        w.run(20);
        a.port->wipe_pairs();
        a.messenger->invalidate();
        w.run(40);
        d = a.messenger->delivery(kGroup, last.number);
        expect(d && d->failed == 1 && a.port->drops.size() == 2 && a.port->drops.back() == Port::TextDrop::pair_ended,
               "an ended pair drops its text, with the reason");
    }
    std::fprintf(stderr, "  a waiting text outlives unreadable records: ok\n");
}

// I-518: the sending board restarts while a text waits, and its identity
// cannot be read for the first minutes after the start. The text still arrives.
void test_waiting_text_outlives_a_restart_without_identity() {
    Board a(16), b(26);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    a.keep_sent = true;
    a.port->keep_sent = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    w.drop_to_second = true;
    const auto sent = say(a, "before the restart", w.now);
    w.run(300);
    a.port->lose_local = true;
    w.run(100);
    a.save();
    a.restart();
    a.port->lose_local = true;
    w.run(3000);
    auto d = a.messenger->delivery(kGroup, sent.number);
    expect(a.messenger->counters().texts_restored == 1 && d && d->total == 1 && d->failed == 0 && d->delivered == 0,
           "read back and still waiting");
    a.port->lose_local = false;
    w.drop_to_second = false;
    w.run(300);
    d = a.messenger->delivery(kGroup, sent.number);
    expect(inbox_has(b, "before the restart") && d && d->delivered == 1 && a.port->drops.empty(), "then it arrives");
    std::fprintf(stderr, "  a waiting text outlives a restart without the identity: ok\n");
}

// I-518: a text waits no longer for a member the admin removed, nor in a group
// the admin ended, although the admin's pair with that member stays. Nothing
// more goes out for it, also once that board is back in range.
void test_waiting_text_ends_with_membership() {
    for (const bool end_group : {true, false}) {
        Board a(16), b(26);
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}));
        pair_up(a, b, random_digest());
        World w{{&a, &b}};
        w.run(40);
        w.drop_to_second = true;
        const auto sent = say(a, "not for you any more", w.now);
        w.run(300);
        if (end_group) {
            auto ended = make_roster(3, {a.key, b.key});
            ended.flags = roster::kFlagEnded;
            a.port->hold(ended);
        } else {
            expect(a.port->remove_member(kGroup, b.key), "removed");
        }
        a.messenger->invalidate();
        w.run(40);
        const auto d = a.messenger->delivery(kGroup, sent.number);
        expect(d && d->failed == 1 && d->delivered == 0 &&
                   a.port->drops == std::vector{end_group ? Port::TextDrop::group_ended : Port::TextDrop::left_group},
               "waited for no longer, with the reason");
        w.drop_to_second = false;
        w.run(600);
        expect(!inbox_has(b, "not for you any more") && a.messenger->counters().delivered == 0, "and never sent again");
    }
    std::fprintf(stderr, "  a waiting text ends with the membership: ok\n");
}

void test_kept_sent_texts_per_group_limit() {
    Board a(17), b(27);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    const auto first = say(a, "answered", w.now);
    w.run(20);
    w.drop_to_second = true;
    std::vector<std::uint32_t> numbers;
    for (std::size_t i = 1; i < Messenger::kSentPerGroup; ++i) {
        numbers.push_back(say(a, "waiting " + std::to_string(i), w.now).number);
        w.run(5);
    }
    // Full: the answered text goes first.
    const auto ninth = say(a, "ninth", w.now);
    expect(ninth.status == Messenger::Status::ok && !a.messenger->delivery(kGroup, first.number) &&
           a.messenger->counters().texts_evicted == 0, "the answered text made room");
    // Full of waiting texts: the oldest waiting one goes.
    const auto tenth = say(a, "tenth", w.now);
    expect(tenth.status == Messenger::Status::ok && !a.messenger->delivery(kGroup, numbers.front()) &&
           a.messenger->counters().texts_evicted == 1, "the oldest waiting text was evicted");
    expect(a.port->drops == std::vector{Port::TextDrop::evicted}, "with the reason");
    w.drop_to_second = false;
    w.run(400);
    // ("waiting 1" was the copy in flight when it was evicted; that copy's
    // own retries may still reach the member.)
    expect(inbox_has(b, "tenth") && inbox_has(b, "ninth") && inbox_has(b, "waiting 2") && inbox_has(b, "waiting 7"),
           "the kept ones arrive once the member is back");
    std::fprintf(stderr, "  kept sent texts per group limit: ok\n");
}

// D-377 part 3: a receiver that sees a gap asks for the missing number. A
// text the sender still keeps goes again; one it no longer keeps is answered
// "gone" and stops counting as coming.
void test_gap_check_want_and_gone() {
    Board a(18), b(28);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    a.keep_sent = true;
    a.port->keep_sent = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(say(a, "one", w.now).status == Messenger::Status::ok, "first text");
    w.run(40);
    expect(inbox_has(b, "one"), "first text arrived");
    // "two" waits for B; then A's pair with B reads as gone for a while
    // (ended), which ends its recipients (failed), and comes back.
    w.drop_to_second = true;
    const auto two = say(a, "two", w.now);
    w.run(300);
    a.port->hide_pairs = true;
    a.messenger->invalidate();
    w.run(40);
    a.port->hide_pairs = false;
    a.messenger->invalidate();
    w.run(40);
    auto d = a.messenger->delivery(kGroup, two.number);
    expect(d && d->failed == 1, "the old pair's recipient stopped counting");
    // "three" goes on the pair: B sees "two" missing and asks for it; A
    // still keeps it for the same member and sends it again.
    w.drop_to_second = false;
    expect(say(a, "three", w.now).status == Messenger::Status::ok, "third text");
    w.run(300);
    d = a.messenger->delivery(kGroup, two.number);
    expect(inbox_has(b, "three") && inbox_has(b, "two") && d && d->delivered == 1 && d->failed == 0,
           "the missing text was asked for and arrived");
    expect(b.messenger->counters().wants_sent == 1 && a.messenger->counters().wants_received == 1 &&
           a.messenger->counters().resent_on_want == 1, "one ask, one resend");
    expect(b.messenger->coming(kGroup, a.key) == std::optional<std::uint32_t>{0}, "nothing more coming");
    // "four" waits for B; A then loses it (its kept record goes, as an
    // evicted or given-up text would) and restarts.
    w.drop_to_second = true;
    const auto four = say(a, "four", w.now);
    w.run(300);
    {
        delivery::GroupKeptOutbox out{a.kv};
        expect(out.load() == delivery::GroupKeptOutboxError::none, "outbox readable");
        for (std::size_t i = 0; i < delivery::GroupKeptOutbox::kSlots; ++i)
            if (out.used(i) && out.entry(i).number == four.number)
                expect(out.erase(i) == delivery::GroupKeptOutboxError::none, "four forgotten");
    }
    a.save();
    a.restart();
    w.drop_to_second = false;
    w.run(40);
    expect(say(a, "five", w.now).status == Messenger::Status::ok, "fifth text");
    w.run(300);
    expect(inbox_has(b, "five") && !inbox_has(b, "four"), "five arrived, four never");
    expect(b.messenger->counters().wants_sent == 2 && a.messenger->counters().gone_sent == 1 &&
           b.messenger->counters().gone_received == 1, "asked once, answered gone");
    expect(b.messenger->coming(kGroup, a.key) == std::optional<std::uint32_t>{0}, "a gone number is not coming");
    // Answered "gone": never asked again, even after the ask interval.
    w.run(static_cast<unsigned>(Messenger::kAskIntervalMs / 100) + 100);
    expect(b.messenger->counters().wants_sent == 2, "no ask after gone");
    std::fprintf(stderr, "  gap check want and gone: ok\n");
}

// D-377 part 3: an unanswered ask goes again only after kAskIntervalMs, and
// only to a member heard within kSilentMs; the number counts as coming.
void test_gap_check_ask_limits() {
    Board a(19), b(29);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    a.keep_sent = true;
    a.port->keep_sent = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    // (A window starts at the first number seen: earlier ones never count.)
    expect(say(a, "start", w.now).status == Messenger::Status::ok, "first text");
    w.run(40);
    w.drop_to_second = true;
    const auto lost = say(a, "lost", w.now);
    w.run(300);
    {
        delivery::GroupKeptOutbox out{a.kv};
        expect(out.load() == delivery::GroupKeptOutboxError::none, "outbox readable");
        for (std::size_t i = 0; i < delivery::GroupKeptOutbox::kSlots; ++i)
            if (out.used(i) && out.entry(i).number == lost.number)
                expect(out.erase(i) == delivery::GroupKeptOutboxError::none, "lost forgotten");
    }
    a.save();
    a.restart();
    w.drop_to_second = false;
    w.run(40);
    // From now on A hears nothing from B: B's asks go unanswered.
    w.drop_to_first = true;
    expect(say(a, "after", w.now).status == Messenger::Status::ok, "next text");
    w.run(100);
    expect(inbox_has(b, "after") && b.messenger->coming(kGroup, a.key) == std::optional<std::uint32_t>{1},
           "one number is coming");
    const auto asked = b.messenger->counters().wants_sent;
    expect(asked == 1, "asked once");
    // A keeps sending (its roster again, as to a member not answering): B
    // hears it, but asks again only after the ask interval.
    w.run(static_cast<unsigned>(Messenger::kAskIntervalMs / 100) - 600);
    expect(b.messenger->counters().wants_sent == asked, "not again within the ask interval");
    w.run(1200);
    const auto again = b.messenger->counters().wants_sent;
    expect(again == asked + 1, "asked again after the interval while A is heard");
    // Out of range: once A has not been heard for kSilentMs, no more asks.
    w.apart = true;
    // (I-533: A's timed text tries were heard until now, so one ask may still
    // fall due within that time.)
    w.run(static_cast<unsigned>(Messenger::kSilentMs / 100));
    const auto last = b.messenger->counters().wants_sent;
    expect(last <= again + 1, "at most one more while A counts as heard");
    w.run(static_cast<unsigned>(2 * Messenger::kAskIntervalMs / 100));
    expect(b.messenger->counters().wants_sent == last, "not asked while it cannot be heard");
    expect(b.messenger->coming(kGroup, a.key) == std::optional<std::uint32_t>{1}, "still coming");
    std::fprintf(stderr, "  gap check ask limits: ok\n");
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
// gets no ACK. D-377 part 2: the text waits (not failed) and goes again each
// time the member is heard, so it arrives once the member holds the roster.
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
    expect(d && d->failed == 0 && d->delivered == 0, "admin shows the text as waiting, not failed");
    expect(a.messenger->counters().text_waits >= 1, "an unanswered round was counted");
    // The unanswered text made the admin send the roster again; B refused
    // that copy too. Once B accepts, the waiting texts arrive.
    b.port->refuse_offers = false;
    const auto nudge = say(a, "nudge", w.now);
    w.run(800);
    expect(b.port->held, "roster accepted on retry");
    const auto dn = a.messenger->delivery(kGroup, nudge.number);
    const auto du = a.messenger->delivery(kGroup, sent.number);
    expect(dn && dn->delivered == 1 && du && du->delivered == 1 && inbox_has(b, "unseen") && inbox_has(b, "nudge"),
           "both waiting texts arrived once the member held the roster");
    // Radio silence to B: the next text waits, and arrives once B is back.
    w.drop_to_second = true;
    const auto lost = say(a, "lost", w.now);
    w.run(600);
    const auto d2 = a.messenger->delivery(kGroup, lost.number);
    expect(d2 && d2->failed == 0 && d2->delivered == 0, "silent member: waiting");
    w.drop_to_second = false;
    const auto again = say(a, "again", w.now);
    w.run(120);
    expect(inbox_has(b, "again") && inbox_has(b, "lost"), "both arrive once the member is back");
    const auto d3 = a.messenger->delivery(kGroup, again.number);
    const auto d4 = a.messenger->delivery(kGroup, lost.number);
    expect(d3 && d3->delivered == 1 && d4 && d4->delivered == 1, "delivered after recovery");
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

// Starts lanes [first, last) as GroupPairChannel::open does: the two send
// counters, then the two replay floors (fresh only while the lane is blank).
// `first_counter` receives the first counter of the last send lane started.
bool start_lanes(persistence::GroupQrPairLanes& lanes, std::size_t first, std::size_t last,
                 std::uint64_t* first_counter = nullptr) {
    for (std::size_t i = first; i < last; ++i) {
        const auto lane = static_cast<persistence::GroupPairLane>(i);
        auto* storage = lanes.lane(lane);
        if (!storage) return false;
        if (i < 2) {
            persistence::OutboundCounterLeaseStore store(*storage);
            persistence::OutboundCounterAllocator counter(store);
            persistence::OutboundCounterLeaseRequest request{{}, 1, 16};
            request.domain_id[0] = static_cast<std::uint8_t>(i + 1);
            if (counter.start(request) != persistence::OutboundCounterError::none) return false;
            if (first_counter) *first_counter = counter.next().counter;
        } else {
            security_eval::EvaluationReplayStore replay(*storage);
            security_eval::EvaluationReplayStore::Context context{};
            context[0] = static_cast<std::uint8_t>(i + 1);
            if (replay.start(context, lanes.blank(lane)) != security_eval::ReplayError::none) return false;
        }
    }
    return true;
}

std::string lane_name(const persistence::GroupQrPairLanes::Binding& binding, std::size_t lane) {
    persistence::GroupQrPairLanes::Key key{};
    expect(persistence::GroupQrPairLanes::key(binding.group_slot, binding.peer_slot,
                                              static_cast<persistence::GroupPairLane>(lane), key),
           "lane key");
    return MemoryKv::name(persistence::GroupQrPairLanes::kNamespace, key.data());
}

// F12: a lane record lost while the pair keys are kept is refused at open, so
// a send counter never restarts at 1 and a replay floor never restarts at 0
// under the same keys. A new pair, cut first starts and cut writes resume.
void test_lost_lanes() {
    using Lanes = persistence::GroupQrPairLanes;
    using Lane = persistence::GroupPairLane;
    Lanes::Binding binding{key_of(3), key_of(4), kGroup, random_digest(), 2, 1};
    {
        MemoryKv kv;
        Lanes lanes(kv, binding);
        expect(lanes.open() && lanes.fresh() && !lanes.lost(), "a new pair opens fresh");
    }
    for (std::size_t done = 1; done < Lanes::kLanes; ++done) {
        MemoryKv kv;
        {
            Lanes lanes(kv, binding);
            expect(lanes.open() && start_lanes(lanes, 0, done), "first start cut part way");
        }
        Lanes lanes(kv, binding);
        expect(lanes.open() && !lanes.lost() && !lanes.fresh(), "a cut first start reopens");
        for (std::size_t i = 0; i < Lanes::kLanes; ++i)
            expect(lanes.blank(static_cast<Lane>(i)) == (i >= done), "started lanes are a prefix");
        expect(start_lanes(lanes, done, Lanes::kLanes), "the rest start");
    }

    MemoryKv full;
    {
        Lanes lanes(full, binding);
        expect(lanes.open() && lanes.fresh() && start_lanes(lanes, 0, Lanes::kLanes), "all four start");
    }
    auto marked = binding;
    marked.lanes_started = true;
    {
        MemoryKv kv;
        kv.committed = full.committed;
        Lanes lanes(kv, marked);
        std::uint64_t next = 0;
        expect(lanes.open() && !lanes.fresh() && start_lanes(lanes, 0, Lanes::kLanes, &next), "all four resume");
        expect(next == 17, "the send counter resumes after its lease");
    }
    // Before the key record is marked, the start order still refuses a lost
    // earlier lane.
    for (std::size_t lost = 0; lost + 1 < Lanes::kLanes; ++lost) {
        MemoryKv kv;
        kv.committed = full.committed;
        kv.committed.erase(lane_name(binding, lost));
        Lanes lanes(kv, binding);
        expect(!lanes.open() && lanes.lost(), "unmarked: a lost earlier lane is refused");
    }
    // Once marked, every lane must have its record: any one lost, or all four.
    for (std::size_t lost = 0; lost <= Lanes::kLanes; ++lost) {
        MemoryKv kv;
        kv.committed = full.committed;
        for (std::size_t i = 0; i < Lanes::kLanes; ++i)
            if (i == lost || lost == Lanes::kLanes) expect(kv.committed.erase(lane_name(binding, i)) == 1, "removed");
        Lanes lanes(kv, marked);
        expect(!lanes.open() && lanes.lost() && lanes.faulted(), "marked: a lost lane record is refused");
        for (std::size_t i = 0; i < Lanes::kLanes; ++i)
            expect(lanes.lane(static_cast<Lane>(i)) == nullptr, "refused lanes give no storage");
    }

    // A first reservation cut after its erase, or between its two syncs (no
    // commit marker), never issued or accepted anything: the lane is blank.
    for (unsigned through = 1; through <= 2; ++through) {
        for (std::size_t lane = 0; lane < Lanes::kLanes; ++lane) {
            MemoryKv kv;
            {
                Lanes lanes(kv, binding);
                expect(lanes.open() && start_lanes(lanes, 0, lane), "earlier lanes start");
                kv.fail_after_writes = kv.writes + through;
                expect(!start_lanes(lanes, lane, lane + 1) && lanes.faulted(), "first reservation cut");
                kv.fail_after_writes = ~0U;
            }
            expect(kv.count(Lanes::kNamespace) == lane + 1, "the cut record was kept");
            Lanes lanes(kv, binding);
            expect(lanes.open() && lanes.blank(static_cast<Lane>(lane)) && !lanes.lost(), "cut lane is blank");
            std::uint64_t next = 0;
            expect(start_lanes(lanes, lane, Lanes::kLanes, &next), "it starts fresh");
            if (lane < 2) expect(next == 1, "a fresh send lane starts at 1");
        }
    }
    // A later reservation cut between its two syncs: the committed lease stays
    // current, and the next lease follows it; nothing it covered was issued.
    {
        MemoryKv kv;
        kv.committed = full.committed;
        {
            Lanes lanes(kv, marked);
            expect(lanes.open(), "reopen");
            kv.fail_after_writes = kv.writes + 2;
            expect(!start_lanes(lanes, 0, 1), "second reservation cut between its syncs");
            kv.fail_after_writes = ~0U;
        }
        Lanes lanes(kv, marked);
        std::uint64_t next = 0;
        expect(lanes.open() && !lanes.blank(Lane::data_tx), "lane still started");
        expect(start_lanes(lanes, 0, 1, &next) && next == 17, "next lease follows the committed one");
    }
    std::fprintf(stderr, "  lost lanes: ok\n");
}

// Steps the two boards like World::step, counting the frames each board sends.
unsigned run_counting(World& w, Board& from, unsigned steps) {
    unsigned sent = 0;
    for (unsigned s = 0; s < steps; ++s) {
        w.now += 100;
        for (auto* b : w.boards) b->messenger->service(w.now);
        for (auto* b : w.boards) {
            for (auto& frame : b->air.take()) {
                if (b == &from) ++sent;
                for (auto* other : w.boards)
                    if (other != b) other->messenger->on_receive(frame.data(), frame.size(), w.now);
            }
        }
    }
    return sent;
}

// The key record says the lanes have started after the first open; then a
// lost lane record stops that pair and nothing is sent. Only the mark can
// tell: the last lane (ack_rx) alone, or all four.
void test_lost_lane_stops_pair() {
    for (const bool all : {false, true}) {
        Board a(14), b(24);
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}));
        pair_up(a, b, random_digest());
        World w{{&a, &b}};
        w.run(40);
        expect(say(a, "before", w.now).status == Messenger::Status::ok, "before");
        w.run(40);
        expect(inbox_has(b, "before"), "delivered before the loss");
        expect(a.port->started(0, 0) && b.port->started(0, 0), "both key records say the lanes started");
        std::size_t removed = 0;
        const std::string prefix = std::string(persistence::GroupQrPairLanes::kNamespace) + "/q";
        for (auto it = a.kv.committed.begin(); it != a.kv.committed.end();) {
            if (it->first.compare(0, prefix.size(), prefix) == 0 && (all || it->first.back() == '3')) {
                it = a.kv.committed.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
        expect(removed == (all ? 4U : 1U), "admin lane records removed");
        a.save();
        a.restart();
        say(a, "after", w.now);
        expect(run_counting(w, a, 40) == 0, "the admin sends nothing over the lost lanes");
        expect(!inbox_has(b, "after"), "nothing arrives");
        expect(a.messenger->counters().storage_errors > 0, "counted as a storage error");
    }
    std::fprintf(stderr, "  lost lane stops the pair: ok\n");
}

// Nothing is sent before the key record says the lanes have started; a pair
// kept before F12 (lanes started, no mark) is marked at its next open.
void test_lanes_mark() {
    Board a(15), b(25);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    a.port->refuse_mark = true;
    expect(say(a, "held", w.now).status == Messenger::Status::ok, "queued");
    expect(run_counting(w, a, 30) == 0, "nothing sent while the mark cannot be kept");
    expect(!a.port->started(0, 0) && a.messenger->counters().storage_errors > 0, "no mark, storage error");
    a.port->refuse_mark = false;
    w.run(250);  // the pair is retried after kRetryMs
    expect(a.port->started(0, 0) && inbox_has(b, "held"), "sent once the mark is kept");

    // Pre-F12 record: rewrite the admin's entry flag 2 -> 1 (CRC included).
    auto& bytes = a.kv.committed[MemoryKv::name(persistence::GroupQrPairKeys::kNamespace, "qk0")];
    constexpr std::size_t entries = 8 + 32 + 8, crc_at = persistence::GroupQrPairKeys::kRecordBytes - 4;
    expect(bytes.size() == persistence::GroupQrPairKeys::kRecordBytes && bytes[entries] == 2, "marked entry");
    bytes[entries] = 1;
    const auto crc = persistence::configuration_crc32({bytes.data(), crc_at});
    for (std::size_t i = 0; i < 4; ++i) bytes[crc_at + i] = static_cast<std::uint8_t>(crc >> (8 * i));
    a.save();
    a.restart();
    expect(!a.port->started(0, 0), "old record has no mark");
    expect(say(a, "again", w.now).status == Messenger::Status::ok, "again");
    w.run(40);
    expect(a.port->started(0, 0) && inbox_has(b, "again"), "old pair resumes and is marked");
    std::fprintf(stderr, "  lanes mark: ok\n");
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

// ---- I-212: group positions over the pair links ----

std::size_t pins(Board& b, std::uint64_t now) { return b.messenger->pin_count(kGroup, now); }

// The 2026-12-03 bench case: a group with location sharing, the admin's phone
// shares. The member board must receive it and hold it for its app.
void test_position_reaches_member() {
    Board a(30), b(40);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->held, "roster first");
    expect(pins(b, w.now) == 0 && a.messenger->counters().positions_sent == 0, "nothing before sharing");

    a.port->sharing = a.port->frame_here(334512, -1120740, 2000);
    w.run(20);
    expect(a.messenger->counters().positions_sent == 1, "one position sent at once");
    expect(b.messenger->counters().positions_received == 1, "member received it");
    expect(pins(b, w.now) == 1, "member holds one position");
    Messenger::Pin pin{};
    expect(b.messenger->pin_at(kGroup, 0, w.now, pin), "pin read");
    expect(pin.member == a.key && pin.position.latitude_e4 == 334512 && pin.position.longitude_e4 == -1120740 &&
               !pin.stale && pin.age_ms >= 2000 && pin.age_ms < 5000,
           "pin names the admin with its coordinates and age");
    expect(!b.messenger->pin_at(kGroup, 1, w.now, pin), "only one");

    // Not again before the interval; again after it.
    w.run(100);
    expect(a.messenger->counters().positions_sent == 1, "no repeat inside the interval");
    w.now += Messenger::kPositionIntervalMs;
    a.port->sharing = a.port->frame_here(334600, -1120700, 500);
    w.run(20);
    expect(a.messenger->counters().positions_sent == 2, "next position after the interval");
    expect(b.messenger->pin_at(kGroup, 0, w.now, pin) && pin.position.latitude_e4 == 334600 && pin.age_ms < 5000,
           "member holds the newer position");

    // And the member's own position reaches the admin.
    b.port->sharing = b.port->frame_here(334400, -1120800);
    w.run(20);
    expect(pins(a, w.now) == 1 && a.messenger->pin_at(kGroup, 0, w.now, pin) && pin.member == b.key &&
               pin.position.latitude_e4 == 334400,
           "admin holds the member position");

    // I-418 (bench 2026-12-19): whether the board administers the group is
    // asked once per view reading (10 s), not on every 2 s refresh.
    const auto asked = a.port->owns_calls;
    w.run(600);  // 60 s
    std::fprintf(stderr, "  I-418 admin asked %u times in 60 s\n", a.port->owns_calls - asked);
    expect(a.port->owns_calls - asked <= 7, "the admin question follows the view readings");
    std::fprintf(stderr, "  position reaches member: ok\n");
}

void test_position_stop_and_age() {
    Board a(31), b(41);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::preferred));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    a.port->sharing = a.port->frame_here(100, 200);
    w.run(20);
    expect(pins(b, w.now) == 1, "shared");
    // D-414: what the gateway build tells the server.
    Messenger::Pin held{};
    Messenger::Stop stop{};
    expect(b.messenger->any_pin_at(0, w.now, held) && held.group == kGroup && held.heard_at != 0 &&
               held.heard_at <= w.now && w.now - held.heard_at < 2000,
           "the pin says when it was heard");
    expect(!b.messenger->any_stop_at(0, w.now, stop), "no stop yet");
    // Sharing ends: one "stopped" clears it on the member.
    a.port->sharing.reset();
    w.run(20);
    expect(a.messenger->counters().positions_sent == 2, "stop sent once");
    expect(pins(b, w.now) == 0, "member dropped the position");
    expect(b.messenger->any_stop_at(0, w.now, stop) && stop.group == kGroup && stop.member == a.key &&
               stop.heard_at > held.heard_at && stop.heard_at <= w.now && !b.messenger->any_stop_at(1, w.now, stop),
           "its last word is a stop");
    const auto stopped_at = stop.heard_at;
    w.run(400);
    expect(a.messenger->counters().positions_sent == 2, "no more frames after the stop");
    expect(b.messenger->any_stop_at(0, w.now, stop) && stop.heard_at == stopped_at, "the stop stays, with its time");

    // A position that stops arriving turns stale, then goes.
    a.port->sharing = a.port->frame_here(100, 200);
    w.run(20);
    expect(pins(b, w.now) == 1, "shared again at once");
    expect(!b.messenger->any_stop_at(0, w.now, stop), "sharing again ends the stop");
    a.port->sharing.reset();
    w.drop_to_second = true;  // the stop never arrives
    w.run(400);
    Messenger::Pin pin{};
    expect(b.messenger->pin_at(kGroup, 0, w.now + Messenger::kStalePinMs, pin) && pin.stale, "stale later");
    expect(pins(b, w.now + Messenger::kRemovePinMs) == 0, "removed after the limit");
    expect(!b.messenger->any_stop_at(0, w.now + Messenger::kRemovePinMs, stop), "getting old is not a stop");
    std::fprintf(stderr, "  position stop and age: ok\n");
}

void test_position_refusals() {
    // Rule off: the board never sends one, and refuses one.
    {
        Board a(32), b(42);
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::off));
        pair_up(a, b, random_digest());
        World w{{&a, &b}};
        w.run(40);
        a.port->sharing = a.port->frame_here(100, 200);
        w.run(40);
        expect(a.messenger->counters().positions_sent == 0 && pins(b, w.now) == 0, "rule off: nothing sent");
    }
    // A position consented under an older roster is not sent under a new one.
    {
        Board a(33), b(43);
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
        pair_up(a, b, random_digest());
        World w{{&a, &b}};
        w.run(40);
        const auto old = a.port->frame_here(100, 200);
        a.port->hold(make_roster(3, {a.key, b.key}, roster::LocationRule::required));
        a.messenger->invalidate();
        a.port->sharing = old;
        w.run(60);
        expect(a.messenger->counters().positions_sent == 0, "old roster position not sent");
        expect(b.port->held && pins(b, w.now) == 0, "member holds none");
    }
    // D-059 part 3 as amended by D-313 (I-338): a member silent for 10
    // minutes gets one position per 30 minutes; the full rate is back as soon
    // as it is heard.
    {
        Board a(34), b(44);
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
        pair_up(a, b, random_digest());
        World w{{&a, &b}};
        w.run(40);
        w.boards = {&a};
        w.now += Messenger::kSilentMs;
        a.port->sharing = a.port->frame_here(100, 200);
        w.run(20);
        expect(a.messenger->counters().positions_sent == 1, "the first check-in goes at once");
        w.run(17400);  // 29 minutes, nobody answers
        expect(a.messenger->counters().positions_sent == 1, "no more inside 30 minutes");
        w.run(1200);
        expect(a.messenger->counters().positions_sent == 2, "the next check-in after 30 minutes");
        // B is back and sends a text: A hears it, and its position goes at once.
        w.boards = {&a, &b};
        expect(say(b, "back", w.now).status == Messenger::Status::ok, "b sends");
        w.run(200);
        expect(a.messenger->counters().positions_sent >= 3 && pins(b, w.now) == 1, "heard again: position goes");
        // Full rate again: the next one an interval later, not 30 minutes.
        const auto heard = a.messenger->counters().positions_sent;
        w.run(static_cast<unsigned>(Messenger::kPositionIntervalMs / 100) + 200);
        expect(a.messenger->counters().positions_sent > heard, "full rate once heard");
    }
    std::fprintf(stderr, "  position refusals: ok\n");
}

// D-313 (I-338): both people walk out of range of each other while sharing
// and come back. Neither sends a text; positions resume by themselves within
// 30 minutes, then at the full rate.
void test_position_mutual_silence_recovers() {
    Board a(36), b(46);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->held, "roster first");
    a.port->sharing = a.port->frame_here(100, 200);
    b.port->sharing = b.port->frame_here(300, 400);
    w.run(40);
    expect(pins(a, w.now) == 1 && pins(b, w.now) == 1, "each holds the other's position");
    w.apart = true;
    w.run(12000);  // 20 minutes apart: both now silent to each other
    const auto a20 = a.messenger->counters().positions_sent;
    const auto b20 = b.messenger->counters().positions_sent;
    w.run(12000);  // 20 more minutes apart
    expect(a.messenger->counters().positions_sent <= a20 + 1 && b.messenger->counters().positions_sent <= b20 + 1,
           "while apart, at most one check-in per 30 minutes each");
    expect(pins(a, w.now) == 0 && pins(b, w.now) == 0, "old pins removed");
    a.port->sharing = a.port->frame_here(110, 210);
    b.port->sharing = b.port->frame_here(310, 410);
    w.apart = false;
    w.run(18600);  // back in range: within 31 minutes, no text from anyone
    expect(pins(a, w.now) == 1 && pins(b, w.now) == 1, "back in range: sharing resumes by itself");
    const auto a_back = a.messenger->counters().positions_sent;
    const auto b_back = b.messenger->counters().positions_sent;
    w.run(static_cast<unsigned>(Messenger::kPositionIntervalMs / 100) + 200);
    expect(a.messenger->counters().positions_sent > a_back && b.messenger->counters().positions_sent > b_back,
           "full rate once heard");
    std::fprintf(stderr, "  mutual silence recovers: ok\n");
}

// D-313 (I-338): a new member that takes the roster and then never answers
// again is not treated as silent in its first 10 minutes; only after that
// does the 30-minute rate apply. (Positions wait for the roster.)
void test_position_new_member_first_minutes() {
    Board a(37), b(47);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->held, "the new member has the roster");
    w.boards = {&a};  // then it never answers
    a.port->sharing = a.port->frame_here(100, 200);
    w.run(20);
    expect(a.messenger->counters().positions_sent == 1, "first position at once");
    w.run(5400);  // 9 minutes
    expect(a.messenger->counters().positions_sent > 2, "tries again inside its first 10 minutes");
    w.run(1200);  // past 10 minutes
    const auto at11 = a.messenger->counters().positions_sent;
    w.run(16800);  // to 39 minutes
    expect(a.messenger->counters().positions_sent <= at11 + 1, "then at most one per 30 minutes");
    std::fprintf(stderr, "  new member first minutes: ok\n");
}

// I-158 (D-231): the admin ends the group. Its board delivers the ended
// roster to the member; after that neither board sends or takes a text or a
// position, and the member's pin of the admin clears.
void test_end_group_reaches_the_member() {
    Board a(15), b(25);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->offers == 1, "first roster");
    a.port->sharing = a.port->frame_here(100, 200);
    w.run(40);
    expect(pins(b, w.now) == 1, "member holds the admin's position");
    auto ended = make_roster(3, {a.key, b.key}, roster::LocationRule::required);
    ended.flags = roster::kFlagEnded;
    a.port->hold(ended);
    a.messenger->invalidate();
    // I-158: the admin's end progress, before the member took the roster.
    {
        const auto before = a.messenger->end_progress(kGroup);
        expect(before && before->total == 1 && before->delivered == 0 && before->no_pair == 0, "reached 0 of 1");
    }
    w.run(80);
    expect(b.port->offers == 2, "the ended roster reached the member");
    {
        const auto after = a.messenger->end_progress(kGroup);
        expect(after && after->total == 1 && after->delivered == 1, "reached 1 of 1");
        expect(!b.messenger->end_progress(kGroup), "a member board has no end progress");
    }
    companion::GroupMemberView view{};
    expect(b.port->view(kGroup, view) && view.ended, "the member holds it as ended");
    b.messenger->invalidate();
    w.run(40);
    expect(pins(b, w.now) == 0, "the admin's pin is gone");
    const auto sent_before = a.messenger->counters().positions_sent;
    w.run(static_cast<unsigned>(Messenger::kPositionIntervalMs / 100) + 200);
    expect(a.messenger->counters().positions_sent == sent_before, "no position into an ended group");
    expect(say(a, "after end", w.now).status == Messenger::Status::refused, "admin: no text");
    expect(say(b, "after end", w.now).status == Messenger::Status::refused, "member: no text");
    w.run(40);
    expect(b.port->offers == 2, "the roster is not sent again once taken");
    std::fprintf(stderr, "  end group reaches the member: ok\n");
}

// I-499: the record on its own: four groups, a roster version each, damage.
void test_ended_progress_record() {
    MemoryKv kv;
    using Progress = delivery::GroupEndedProgress;
    {
        Progress p{kv};
        expect(p.reached(7, 3) == 0 && !p.add(0, 3, 1) && !p.add(7, 0, 1) && !p.add(7, 3, 8), "empty; bad input refused");
        expect(p.add(7, 3, 1) && p.add(7, 3, 4) && p.add(9, 2, 2), "stored");
    }
    Progress again{kv};
    expect(again.reached(7, 3) == 0x12 && again.reached(9, 2) == 0x04 && again.reached(7, 4) == 0, "read back");
    expect(again.forget(7) && again.reached(7, 3) == 0 && again.forget(7), "forgotten");
    for (std::uint64_t g = 20; g < 24; ++g) expect(again.add(g, 1, 0), "a full record takes one more");
    expect(Progress{kv}.reached(23, 1) == 1, "the newest is there");
    std::array<std::uint8_t, Progress::kRecordBytes> bytes{};
    std::size_t size = 0;
    using persistence::PersistentKvBackendError;
    expect(kv.read_blob(delivery::kGroupEndedNvsPartition, delivery::kGroupEndedNvsNamespace,
                        delivery::kGroupEndedNvsKey, bytes.data(), bytes.size(), size) ==
                   PersistentKvBackendError::none && size == bytes.size(), "one record");
    bytes[6] ^= 1;
    expect(kv.write_blob(delivery::kGroupEndedNvsPartition, delivery::kGroupEndedNvsNamespace,
                         delivery::kGroupEndedNvsKey, bytes.data(), size) == PersistentKvBackendError::none &&
               kv.commit(delivery::kGroupEndedNvsPartition, delivery::kGroupEndedNvsNamespace) ==
                   PersistentKvBackendError::none, "damaged");
    Progress damaged{kv};
    expect(damaged.reached(23, 1) == 0 && damaged.add(23, 1, 0) && damaged.reached(23, 1) == 1,
           "damage loses only the count");
    std::fprintf(stderr, "  ended progress record: ok\n");
}

// I-499 (D-231): the admin's board restarts after its member took the ended
// roster; the end progress still counts that member, although it is not heard
// again. Forgetting the group clears it.
void test_end_progress_survives_a_restart() {
    Board a(17), b(27);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    a.keep_sent = true;
    a.port->keep_sent = true;
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    auto ended = make_roster(3, {a.key, b.key}, roster::LocationRule::off);
    ended.flags = roster::kFlagEnded;
    a.port->hold(ended);
    a.messenger->invalidate();
    w.run(80);
    auto progress = a.messenger->end_progress(kGroup);
    expect(progress && progress->total == 1 && progress->delivered == 1, "reached 1 of 1");
    w.drop_to_second = true;  // the member is out of range from here on
    a.save();
    a.restart();
    w.run(5);
    progress = a.messenger->end_progress(kGroup);
    expect(progress && progress->total == 1 && progress->delivered == 1, "still 1 of 1 after the restart");
    // Clear erases the group's roster first, then its records. The member back
    // in range afterwards must not bring the record back.
    a.port->held = false;
    expect(a.messenger->forget_outbound(kGroup), "the group is forgotten");
    w.drop_to_second = false;
    w.run(80);
    w.drop_to_second = true;
    a.port->hold(ended);
    a.save();
    a.restart();
    w.run(5);
    progress = a.messenger->end_progress(kGroup);
    expect(progress && progress->delivered == 0, "nothing kept for a forgotten group");
    std::fprintf(stderr, "  end progress survives a restart: ok\n");
}

// I-314: a member board keeps an ended group's pair keys only while the admin
// may still need its ACK: they go once nothing has come from the admin on that
// pair for kEndedQuietMs after the end was seen; the admin's keys stay.
void test_member_wipes_ended_group_keys_once_quiet() {
    Board a(16), b(26);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::off));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->offers == 1 && b.messenger->paired(kGroup, a.key), "first roster, paired");
    auto ended = make_roster(3, {a.key, b.key}, roster::LocationRule::off);
    ended.flags = roster::kFlagEnded;
    a.port->hold(ended);
    a.messenger->invalidate();
    w.run(80);
    expect(b.port->offers == 2, "the ended roster reached the member");
    b.messenger->invalidate();
    w.run(static_cast<unsigned>(Messenger::kEndedQuietMs / 100 / 2));
    expect(b.port->ended_wipes == 0 && b.messenger->paired(kGroup, a.key), "not before the admin is quiet");
    w.run(static_cast<unsigned>(Messenger::kEndedQuietMs / 100) + 20);
    expect(b.port->ended_wipes == 1 && b.port->ended_wiped_group == kGroup, "wiped once");
    b.messenger->invalidate();
    w.run(10);
    expect(!b.messenger->paired(kGroup, a.key), "the member's pair with the admin is gone");
    expect(a.port->ended_wipes == 0 && a.messenger->paired(kGroup, b.key), "the admin keeps its keys (Stop Trust ends them)");
    std::fprintf(stderr, "  member wipes ended group keys once quiet: ok\n");
}

// #485 review: the admin ends the group while a member is gone (it cleared the
// group, so its pair keys are wiped, or it is away). Its board answers
// nothing; the admin's board keeps the ended roster for it, but after 10
// minutes without a word from it, tries only once per 30 minutes. Once the
// member is heard again, the roster goes at once.
void test_ended_roster_to_a_silent_member_slows_down() {
    Board a(16), b(26);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::off));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->offers == 1, "first roster");
    w.apart = true;
    auto ended = make_roster(3, {a.key, b.key}, roster::LocationRule::off);
    ended.flags = roster::kFlagEnded;
    a.port->hold(ended);
    a.messenger->invalidate();
    const auto steps = [](std::uint64_t ms) { return static_cast<unsigned>(ms / 100); };
    w.run(steps(Messenger::kSilentMs));
    const auto early = w.first_sent;
    expect(early >= 20, "while the member was heard lately, the roster goes again and again");
    w.first_sent = 0;
    w.run(steps(2 * Messenger::kSilentCheckInMs));
    const auto late = w.first_sent;
    expect(late > 0 && late * 8 < early, "silent: about one try per 30 minutes");
    expect(b.port->offers == 1, "nothing reached the member");
    // The member is back and heard: the ended roster goes at once.
    w.apart = false;
    expect(say(b, "back", w.now).status == Messenger::Status::ok, "member sends");
    w.run(120);
    expect(b.port->offers == 2, "the ended roster reaches the member once it is heard");
    std::fprintf(stderr, "  ended roster to a silent member: ok (frames %u in 10 min, %u in the next 60 min)\n",
                 early, late);
}

// ---- D-286 to D-288: sharing kept by the board ----

// Sharing on but no fresh fix: nothing goes, not even a "stopped"; the
// member's pin only ages. A fix again: the next position goes.
void test_position_no_fix_sends_no_stop() {
    Board a(37), b(47);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    a.port->sharing = a.port->frame_here(100, 200);
    w.run(20);
    expect(pins(b, w.now) == 1 && a.messenger->counters().positions_sent == 1, "shared");
    a.port->sharing.reset();
    a.port->sharing_on = true;  // the GNSS lost its fix; sharing is still on
    w.now += Messenger::kPositionIntervalMs;
    w.run(40);
    expect(a.messenger->counters().positions_sent == 1, "nothing sent without a fix");
    expect(pins(b, w.now) == 1, "no stop: the member still shows the last position");
    a.port->sharing = a.port->frame_here(300, 400);
    w.run(20);
    Messenger::Pin pin{};
    expect(a.messenger->counters().positions_sent == 2 && b.messenger->pin_at(kGroup, 0, w.now, pin) &&
               pin.position.latitude_e4 == 300,
           "a fix again: the next position goes");
    std::fprintf(stderr, "  no fix, no stop: ok\n");
}

// A kept choice names no roster: each position goes under the roster the
// board holds then, so sharing carries on through roster updates.
void test_position_kept_choice_follows_the_roster() {
    Board a(38), b(48);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::preferred));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    location::v1::Frame kept{{location::v1::ScopeKind::group, kGroup}, location::v1::Event::position, {500, 600}, 900};
    a.port->sharing = kept;
    w.run(20);
    expect(a.messenger->counters().positions_sent == 1 && pins(b, w.now) == 1, "sent under roster 2");
    a.port->hold(make_roster(3, {a.key, b.key}, roster::LocationRule::preferred));
    a.messenger->invalidate();
    w.run(60);  // the member takes roster 3 first
    w.now += Messenger::kPositionIntervalMs;
    w.run(40);
    expect(a.messenger->counters().positions_sent == 2, "still sharing under roster 3");
    Messenger::Pin pin{};
    expect(b.messenger->pin_at(kGroup, 0, w.now, pin) && pin.position.latitude_e4 == 500, "member holds it");
    // The rule goes Off: nothing more, one "stopped".
    a.port->hold(make_roster(4, {a.key, b.key}, roster::LocationRule::off));
    a.messenger->invalidate();
    w.run(60);
    w.now += Messenger::kPositionIntervalMs;
    w.run(40);
    expect(pins(b, w.now) == 0, "rule off: the member's pin is cleared");
    std::fprintf(stderr, "  kept choice follows the roster: ok\n");
}

// I-537 (bench 2026-12-26): board A shared, restarted, and its sharing is (or
// is then turned) off: the member still showed A's last position until its age
// limit. What a member may hold from before the restart gets one "stopped".
void test_stop_after_a_restart() {
    const auto shared = [](Board& a, Board& b, World& w, bool a_is_admin) {
        auto& admin = a_is_admin ? a : b;
        auto& member = a_is_admin ? b : a;
        admin.port->admin = true;
        admin.port->hold(make_roster(2, {admin.key, member.key}, roster::LocationRule::preferred));
        pair_up(admin, member, random_digest());
        w.run(40);
        a.port->sharing = a.port->frame_here(100, 200);
        w.run(20);
        expect(pins(b, w.now) == 1, "shared before the restart");
        a.save();
    };
    for (const bool a_is_admin : {true, false}) {
        // Off already when the board starts (the stop had not gone yet, or the
        // kept choice went with the group's rule).
        Board a(130), b(140);
        World w{{&a, &b}};
        shared(a, b, w, a_is_admin);
        a.restart();
        w.run(60);
        expect(pins(b, w.now) == 0, "off at the start: the member is told");
        const auto frames = w.first_sent;
        w.run(600);
        expect(w.first_sent == frames, "once");
        // Sharing afterwards still starts at once.
        a.port->sharing = a.port->frame_here(300, 400);
        w.run(20);
        expect(pins(b, w.now) == 1, "sharing again goes at once");
    }
    {
        // The bench case: still on at the start, no fix yet, then turned off.
        Board a(131), b(141);
        World w{{&a, &b}};
        shared(a, b, w, true);
        a.restart();
        a.port->sharing_on = true;
        w.run(60);
        expect(pins(b, w.now) == 1, "sharing on without a fix: no stop");
        a.port->sharing_on = false;
        w.run(20);
        expect(pins(b, w.now) == 0, "turned off after the restart: the member is told");
    }
    {
        // The kept choices cannot be read yet: that is not an off.
        Board a(132), b(142);
        World w{{&a, &b}};
        shared(a, b, w, true);
        a.restart();
        a.port->sharing_known = false;
        w.run(60);
        expect(pins(b, w.now) == 1, "choices not read yet: no stop");
        a.port->sharing_known = true;
        w.run(20);
        expect(pins(b, w.now) == 0, "read, and off: the member is told");
    }
    {
        // Older than any position a member can still show: nothing goes.
        Board a(133), b(143);
        World w{{&a, &b}};
        shared(a, b, w, true);
        a.restart();
        a.port->sharing_on = true;
        w.run(60);
        w.now += Messenger::kRemovePinMs;
        w.run(60);
        const auto frames = w.first_sent;
        a.port->sharing_on = false;
        w.run(60);
        expect(w.first_sent == frames, "past the age limit: no stop");
    }
    {
        // Several members: one link is opened at a time, and each is told.
        Board a(135), b(145), c(155);
        World w{{&a, &b, &c}};
        a.port->admin = true;
        a.port->hold(make_roster(3, {a.key, b.key, c.key}, roster::LocationRule::preferred));
        pair_up(a, b, random_digest());
        pair_up(a, c, random_digest());
        w.run(80);
        a.port->sharing = a.port->frame_here(100, 200);
        w.run(40);
        expect(pins(b, w.now) == 1 && pins(c, w.now) == 1, "shared with both");
        a.save();
        a.restart();
        a.port->sharing_on = true;
        w.run(100);
        a.port->sharing_on = false;
        w.step();
        expect(a.messenger->counters().restart_stops == 1, "one at a time");
        w.run(60);
        expect(a.messenger->counters().restart_stops == 2 && pins(b, w.now) == 0 && pins(c, w.now) == 0,
               "both are told");
    }
    {
        // A pair made on this boot holds nothing from before it.
        Board a(134), b(144);
        World w{{&a, &b}};
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::preferred));
        w.run(40);
        pair_up(a, b, random_digest());
        w.run(80);
        expect(b.port->held && a.messenger->counters().restart_stops == 0, "a new pair gets no stop");
    }
    std::fprintf(stderr, "  one stop after a restart: ok\n");
}

// Stop wins at launch: a position handed to the link before sharing ended is
// refused at the last check before the radio sends it.
void test_position_stop_wins_at_launch() {
    Board a(39), b(49);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    a.air.on_send = [](void* m, const std::uint8_t* frame, std::size_t size) {
        static_cast<Messenger*>(m)->frame_taken(
            size > 3 && frame[3] == static_cast<std::uint8_t>(protocol::v1::Type::data));
    };
    a.air.on_send_context = a.messenger.get();
    a.port->sharing = a.port->frame_here(100, 200);
    for (int i = 0; i < 50 && a.air.sent.empty(); ++i) {
        w.now += 100;
        a.messenger->service(w.now);
    }
    expect(a.messenger->counters().positions_sent == 1 && a.air.sent.size() == 1, "position handed to the radio");
    expect(a.messenger->launch_allowed(), "still shared: it may go");
    a.port->sharing.reset();  // the person turned sharing off
    expect(!a.messenger->launch_allowed() && a.messenger->counters().positions_dropped_at_launch == 1,
           "off: refused at launch");
    a.air.take();  // the radio dropped it
    a.messenger->queue_drained();
    expect(a.messenger->launch_allowed(), "nothing queued: no refusal");
    // A minute on, with each of A's frames passing the board's transmit guard
    // first: the link's retries of that position are refused the same way,
    // while the ACK A owes for B's text still goes.
    expect(say(b, "still there?", w.now).status == Messenger::Status::ok, "B's text queued");
    for (int i = 0; i < 600; ++i) {
        w.now += 100;
        a.messenger->service(w.now);
        b.messenger->service(w.now);
        for (auto& frame : a.air.take()) {
            if (a.messenger->launch_allowed()) (void)b.messenger->on_receive(frame.data(), frame.size(), w.now);
            a.messenger->queue_drained();
        }
        for (auto& frame : b.air.take()) (void)a.messenger->on_receive(frame.data(), frame.size(), w.now);
    }
    expect(a.messenger->counters().positions_dropped_at_launch >= 2, "each retry refused");
    expect(b.messenger->counters().delivered == 1 && a.messenger->counters().received >= 1,
           "B's text delivered: A's ACK was not held back");
    expect(pins(b, w.now) == 0 && b.messenger->counters().positions_received == 0, "the member never had it");
    // Sharing again; a position waits in the radio when its pair goes (this
    // board leaves, Stop Trust, the radio stops): it is refused too.
    a.port->sharing = a.port->frame_here(300, 400);
    const auto before = a.messenger->counters().positions_sent;
    a.air.take();
    // The link hands the new DATA to the radio on the pass after it takes it.
    for (int i = 0; i < 400 && !(a.messenger->counters().positions_sent > before && !a.air.sent.empty()); ++i) {
        if (a.messenger->counters().positions_sent == before) {
            a.air.take();
            a.messenger->queue_drained();
        }
        w.now += 100;
        a.messenger->service(w.now);
    }
    expect(a.messenger->counters().positions_sent == before + 1 && !a.air.sent.empty(), "position waits");
    expect(a.messenger->launch_allowed(), "shared: it may go");
    a.messenger->reset();
    const auto dropped = a.messenger->counters().positions_dropped_at_launch;
    expect(!a.messenger->launch_allowed(), "its pair gone: refused");
    a.air.take();
    a.messenger->queue_drained();
    expect(a.messenger->launch_allowed() && a.messenger->counters().positions_dropped_at_launch == dropped + 1,
           "nothing queued: no refusal");
    a.air.on_send = nullptr;
    std::fprintf(stderr, "  stop wins at launch: ok\n");
}

// Positions never block texts: a text waits for no position, and positions
// resume after it.
void test_position_with_texts() {
    Board a(35), b(45);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}, roster::LocationRule::required));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    a.port->sharing = a.port->frame_here(100, 200);
    expect(say(a, "with location", w.now).status == Messenger::Status::ok, "text queued");
    w.run(40);
    expect(inbox_has(b, "with location"), "text delivered");
    expect(pins(b, w.now) == 1, "position delivered too");
    auto d = a.messenger->delivery(kGroup, 1);
    expect(d && d->delivered == 1, "text counted delivered");
    std::fprintf(stderr, "  position with texts: ok\n");
}

}  // namespace

// D-337 (I-425): member B leaves. Its signed leave goes to the admin's pair;
// A takes B off its roster once (a forged leave changes nothing), and roster
// N+1 reaches B, which no longer lists itself. The admin cannot leave.
void test_member_leave() {
    Board a(70), b(80);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.port->held, "B holds the roster");
    expect(!a.messenger->request_leave(kGroup), "the admin ends, it does not leave");
    expect(!b.messenger->request_leave(kGroup + 1), "no such group");

    b.port->forge_leave = true;
    expect(b.messenger->request_leave(kGroup), "B's leave waits");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::waiting, "waiting");
    const auto refused = a.messenger->counters().refused;
    w.run(30);
    expect(a.port->removals == 0 && a.messenger->counters().refused > refused, "a forged leave is refused, no ACK");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::waiting, "still waiting");

    b.port->forge_leave = false;
    w.run(400);  // the next try, after kRetryMs
    expect(a.port->removals == 1 && a.messenger->counters().leaves_taken == 1, "A took B off its roster once");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::acknowledged, "B's leave acknowledged");
    expect(b.messenger->counters().leaves_acknowledged == 1, "counted");
    companion::GroupMemberView view{};
    expect(a.port->view(kGroup, view) && view.version == 3 && view.member_count == 1, "A's roster 3: the admin only");
    w.run(100);
    expect(b.port->view(kGroup, view) && view.version == 3 && view.member_count == 1 && view.members[0] == a.key,
           "roster 3 reached B: B is no longer listed");
    std::uint64_t kept_group = 0;
    std::uint32_t kept_version = 0;
    expect(b.port->leaves_done == 1 && b.port->kept_leave(kept_group, kept_version) == Port::KeptLeave::none,
           "the kept leave went with the ACK");
    std::fprintf(stderr, "  member leave: ok\n");
}

// #549 review: a leave signed before a removal and a rejoin is refused (it is
// older than the member's current membership); the member's own leave is
// cleared when a roster lists it again.
void test_member_leave_replay_after_rejoin() {
    Board a(71), b(81);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.messenger->request_leave(kGroup), "B leaves at roster 2");
    w.run(100);
    expect(a.port->removals == 1, "removed: roster 3");
    w.run(100);
    // A lets B back in (roster 4, B added in 4); B's leave is over.
    auto back = make_roster(4, {a.key, b.key});
    back.members[1].added_in = 4;
    a.port->hold(back);
    a.messenger->invalidate();
    w.run(100);
    companion::GroupMemberView view{};
    expect(b.port->view(kGroup, view) && view.version == 4 && view.member_count == 2, "B holds roster 4");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::none, "the rejoin cleared B's leave");
    // The old leave (signed at roster 2) comes back after a restart (kept on
    // B's board). B is listed again in a newer membership, so the leave is
    // over: dropped, its record erased, nothing sent.
    expect(b.port->keep_leave(kGroup, 2), "old leave kept");
    b.save();
    b.restart();
    w.boards = {&a, &b};
    const auto sent = b.messenger->counters().leaves_sent;
    w.run(300);
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::none && b.port->leaves_dropped >= 1,
           "the stale leave is dropped and its record erased (keys kept)");
    expect(b.messenger->counters().leaves_sent == sent && a.port->removals == 1, "nothing more went");
    expect(a.port->view(kGroup, view) && view.member_count == 2, "B is still listed");
    // Sent anyway (an old copy on the air), A refuses it by version: no ACK,
    // no removal. The membership check itself is in the admission code; a
    // forged replay is covered in test_member_leave.
    std::fprintf(stderr, "  leave replay after rejoin refused: ok\n");
}

// #549 review: B's leave reaches A but the ACK is lost, A removes B (roster 3)
// and B never sees it, then A lets B back in (roster 4, B added in 4). B's
// waiting leave ends there (record erased), and its texts reach A again.
void test_member_leave_unseen_removal_then_readded() {
    Board a(73), b(83);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    expect(b.messenger->request_leave(kGroup), "B leaves at roster 2");
    w.drop_to_second = true;  // nothing from A reaches B: no ACK, no roster 3
    w.run(200);
    expect(a.port->removals == 1, "A removed B (roster 3)");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::waiting, "B never heard");
    auto back = make_roster(4, {a.key, b.key});
    back.members[1].added_in = 4;
    a.port->hold(back);
    a.messenger->invalidate();
    // B still holds roster 2 (nothing from A reaches it yet) and keeps sending
    // its leave signed at 2: A refuses it by version (2 < B added in 4).
    const auto refused = a.messenger->counters().refused;
    w.run(300);
    expect(a.port->removals == 1 && a.messenger->counters().refused > refused, "the old leave is refused by version");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::waiting, "B still waits");
    w.drop_to_second = false;
    w.run(300);
    companion::GroupMemberView view{};
    expect(b.port->view(kGroup, view) && view.version == 4, "B holds roster 4");
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::none && b.port->leaves_dropped == 1 &&
               b.port->leaves_done == 0,
           "the leave is over and its record erased, keys kept");
    std::uint64_t g = 0;
    std::uint32_t v = 0;
    expect(b.port->kept_leave(g, v) == Port::KeptLeave::none, "no kept leave");
    expect(a.port->removals == 1, "no second removal");
    const auto said = say(b, "back again", w.now);
    expect(said.status == Messenger::Status::ok, "B's text queued");
    w.run(600);
    std::fprintf(stderr, "  back again: delivered=%u failed=%u refused(A)=%u\n", b.messenger->counters().delivered,
                 b.messenger->counters().failed, a.messenger->counters().refused);
    expect(inbox_has(a, "back again"), "and it reaches A");
    std::fprintf(stderr, "  unseen removal then re-added: ok\n");
}

// Bench 2026-12-21: a removal that fails on the admin gets no ACK; the leave
// goes again and is taken once the removal works. An unreadable store is read
// again later.
void test_member_leave_removal_fails_then_works() {
    Board a(74), b(84);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    a.port->refuse_remove = true;
    expect(b.messenger->request_leave(kGroup), "B leaves");
    w.run(100);
    expect(a.port->removals == 0 && b.messenger->leave_state(kGroup) == Messenger::LeaveState::waiting,
           "no removal, no ACK");
    a.port->refuse_remove = false;
    w.run(300);
    expect(a.port->removals == 1 && b.messenger->leave_state(kGroup) == Messenger::LeaveState::acknowledged,
           "taken once the removal works");
    // A kept leave that cannot be read at first is read again.
    Board c(75), d(85);
    c.port->admin = true;
    c.port->hold(make_roster(2, {c.key, d.key}));
    pair_up(c, d, random_digest());
    expect(d.port->keep_leave(kGroup, 2), "kept");
    d.port->unreadable_leave = true;
    World w2{{&c, &d}};
    w2.run(30);
    expect(d.messenger->leave_state(kGroup) == Messenger::LeaveState::none, "not read yet");
    d.port->unreadable_leave = false;
    w2.run(300);
    expect(c.port->removals == 1, "read later and sent");
    std::fprintf(stderr, "  removal fails then works; store read again: ok\n");
}

// #549 review: a waiting leave survives a restart of the member's board, and
// (D-340) goes on without the roster view (after a Stop Trust there).
void test_member_leave_restart_and_stop_trust() {
    Board a(72), b(82);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    w.apart = true;  // the admin is out of range
    b.port->refuse_keep = true;
    expect(!b.messenger->request_leave(kGroup), "a leave that cannot be kept is refused");
    b.port->refuse_keep = false;
    expect(b.messenger->request_leave(kGroup), "B's leave waits");
    w.run(100);
    expect(a.port->removals == 0, "nothing reached A");
    b.save();
    b.restart();
    b.port->held = false;  // Stop Trust there: no roster view
    w.boards = {&a, &b};
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::none, "not read until the first poll");
    w.run(1);
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::waiting, "the kept leave is back");
    w.apart = false;
    w.run(400);
    expect(a.port->removals == 1 && b.port->leaves_done == 1, "delivered after the restart, without B's view");
    std::fprintf(stderr, "  leave across restart and Stop Trust: ok\n");
}

// #549 review: a rejoin by re-admission keeps B's added_in, so the roster
// cannot end B's waiting leave; B's own completed QR join does (record only),
// and the admin never removes B for it.
void test_member_leave_ends_on_own_rejoin() {
    Board a(76), b(86);
    a.port->admin = true;
    a.port->hold(make_roster(2, {a.key, b.key}));
    pair_up(a, b, random_digest());
    World w{{&a, &b}};
    w.run(40);
    w.apart = true;
    expect(b.messenger->request_leave(kGroup), "B's leave waits (A away)");
    w.run(50);
    // B lost the group and joined again: A re-admitted it (roster 3, same
    // members, B still added in 2), and B's board completed the join.
    a.port->hold(make_roster(3, {a.key, b.key}));
    a.messenger->invalidate();
    b.messenger->join_completed(kGroup);
    expect(b.messenger->leave_state(kGroup) == Messenger::LeaveState::none, "the leave is over");
    expect(b.port->leaves_dropped == 1 && b.port->leaves_done == 0, "record erased, keys kept");
    w.apart = false;
    w.run(300);
    expect(a.port->removals == 0, "A never removes B for the old leave");
    b.messenger->join_completed(kGroup + 1);  // another group: nothing
    expect(b.port->leaves_dropped == 1, "unchanged");
    std::fprintf(stderr, "  leave ends on own rejoin: ok\n");
}

// I-562: five members, two removed. The one in range takes its removal, the
// other does not. A new member gets the place of the first, with its own keys
// on that place's counter records, and texts go both ways.
void test_new_member_takes_a_removed_members_place() {
    Board a(77), b(87), c(97), d(107), e(117), f(127), g(137);
    a.port->admin = true;
    a.port->hold(make_roster(6, {a.key, b.key, c.key, d.key, e.key, f.key}));
    for (auto* member : {&b, &c, &d, &e, &f}) pair_up(a, *member, random_digest());
    World w{{&a, &b, &c, &d, &e, &f}};
    w.run(400);
    expect(say(a, "to all five", w.now).recipients == 5, "five members");
    w.run(200);
    expect(inbox_has(c, "to all five") && !a.messenger->removal_taken(kGroup, c.key), "a member is not removed");
    // D is off; C is in range.
    w.boards = {&a, &b, &c, &e, &f};
    expect(a.port->remove_member(kGroup, c.key) && a.port->remove_member(kGroup, d.key), "two removed");
    a.messenger->invalidate();
    w.run(400);
    expect(a.messenger->removal_taken(kGroup, c.key), "C's board took its removal");
    expect(!a.messenger->removal_taken(kGroup, d.key), "D's board did not");
    expect(!a.messenger->removal_taken(kGroup, b.key), "B is still a member");
    const std::array<roster::PublicKey, 4> keep{a.key, b.key, e.key, f.key};
    const std::array<roster::PublicKey, 1> told{c.key};
    persistence::GroupQrPairPlaceRoom room{};
    room.group = kGroup;
    room.keep = keep.data();
    room.keep_count = keep.size();
    room.told = told.data();
    room.told_count = told.size();
    std::size_t dropped = 0;
    expect(a.port->free_place(room, dropped) && dropped == 1, "one place freed");
    pair_up(a, g, random_digest());
    a.port->hold(make_roster(9, {a.key, b.key, e.key, f.key, g.key}));
    a.messenger->invalidate();
    w.boards = {&a, &b, &c, &e, &f, &g};
    w.run(400);
    expect(!a.messenger->removal_taken(kGroup, g.key), "the new member starts clean");
    const auto sent = say(a, "welcome g", w.now);
    expect(sent.status == Messenger::Status::ok && sent.recipients == 4, "four members now");
    w.run(300);
    const auto done = a.messenger->delivery(kGroup, sent.number);
    expect(done && done->delivered == 4 && done->failed == 0, "all four confirmed");
    expect(inbox_has(g, "welcome g") && !inbox_has(c, "welcome g"), "the new member has it, the removed one not");
    expect(say(g, "hello from g", w.now).status == Messenger::Status::ok, "the new member writes");
    w.run(200);
    expect(inbox_has(a, "hello from g"), "and is heard");
    std::fprintf(stderr, "  a new member takes a removed member's place: ok\n");
}

#if OPENTRAIL_SERVER_DIRECT
// ---- Direct messages with a server (SERVER_DIRECT_MESSAGES_V1.md) ----
// Their rules, losses and power cuts are in server_direct_tests; here they run
// over the real pairs, links and group messages.

using Direct = companion::ServerDirect;
using DirectStatus = Direct::Status;

struct Served {  // a gateway A and the members B and C
    Board a{11}, b{21}, c{31};
    World w{{&a, &b, &c}};
    explicit Served(bool b_has_it = true, bool settle = true) {
        for (auto* x : {&a, &b, &c}) x->direct_on = x->keep_texts = x->keep_sent = true;
        a.gateway = a.admin = true;
        b.direct_on = b_has_it;
        for (auto* x : {&a, &b, &c}) x->restart();
        a.port->hold(make_roster(3, {a.key, b.key, c.key}));
        pair_up(a, b, random_digest());
        pair_up(a, c, random_digest());
        expect(a.messenger->direct(w.now) && a.messenger->direct(w.now)->set_server(true), "a server is on");
        for (auto* x : {&b, &c})
            if (x->direct_on)
                expect(x->messenger->direct(w.now) && x->messenger->direct(w.now)->set_app(true), "the app can");
        if (!settle) return;
        w.run(1800);
        expect(!b_has_it || ready(b), "B answered");
        expect(ready(c), "C answered");
    }
    Direct::Chat chat(Board& member, bool at_admin) {
        const auto found = at_admin ? a.messenger->direct_with(kGroup, &member.key)
                                    : member.messenger->direct_with(kGroup, nullptr);
        expect(found.has_value(), "the pair is there");
        return *found;
    }
    bool ready(Board& member) {
        const auto info = a.messenger->direct(w.now)->info(chat(member, true));
        return info && info->on && info->answer == Direct::AnswerState::ready;
    }
    Direct::Sent say_to(Board& member, std::string_view text) {
        return a.messenger->direct(w.now)->send(chat(member, true), 0, reinterpret_cast<const std::uint8_t*>(text.data()),
                                                text.size(), w.now);
    }
    Direct::Sent say_from(Board& member, std::string_view text) {
        return member.messenger->direct(w.now)->send(
            chat(member, false), 0, reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), w.now);
    }
    static unsigned got(Board& x, std::string_view text, const Board* from = nullptr) {
        unsigned n = 0;
        std::uint32_t after = 0;
        const auto* d = x.messenger->direct(0);
        while (const auto* t = d ? d->next_received(after) : nullptr) {
            after = t->serial;
            if (std::string_view(reinterpret_cast<const char*>(t->text.data()), t->size) == text &&
                (!from || std::equal(from->key.begin(), from->key.end(), t->chat.peer.begin())))
                ++n;
        }
        return n;
    }
};

void test_direct_texts() {
    Served s;
    auto &a = s.a, &b = s.b, &c = s.c;
    const auto to_b = s.say_to(b, "only for B"), from_b = s.say_from(b, "only for the server");
    expect(to_b.status == DirectStatus::ok && to_b.number == 1 && from_b.status == DirectStatus::ok, "both accepted");
    s.w.run(100);
    expect(Served::got(b, "only for B", &a) == 1 && Served::got(a, "only for the server", &b) == 1, "both arrived once");
    expect(a.messenger->direct(s.w.now)->sent(s.chat(b, true), to_b.tag, 1)->state ==
               delivery::ServerDirectText::State::delivered, "delivered");
    // Row 1 and 8: nobody else has it, and it is no group text anywhere.
    expect(Served::got(c, "only for B") == 0, "C has nothing");
    for (auto* x : {&a, &b, &c}) expect(inbox_count(*x) == 0 && x->port->kept_reports == 0, "no group text");
    // The group's numbers do not tell that a private text was sent.
    const auto group = say(a, "for all", s.w.now);
    expect(group.number == 1 && group.recipients == 2, "the group's first number");
    s.w.run(100);
    expect(inbox_has(b, "for all") && inbox_has(c, "for all"), "the group text reached both");
    s.w.run(300);
    expect(b.messenger->counters().wants_sent == 0 && c.messenger->counters().wants_sent == 0, "no gap seen");
    expect(Served::got(b, "for all") == 0 && Served::got(c, "for all") == 0, "a group text is no private one");
    // Waiting through a restart of either board.
    s.w.apart = true;
    expect(s.say_to(b, "later").status == DirectStatus::ok && s.say_from(c, "late too").status == DirectStatus::ok, "kept");
    s.w.run(300);
    for (auto* x : {&a, &b, &c}) x->save();
    a.restart();
    c.restart();
    s.w.apart = false;
    s.w.run(3000);
    expect(Served::got(b, "later", &a) == 1 && Served::got(a, "late too", &c) == 1, "sent after the restarts");
    std::fprintf(stderr, "  direct texts: ok\n");
}

// Its confirmation never counts for the group text with the same number.
void test_direct_is_not_the_group_text() {
    Served s;
    const auto sent = s.say_to(s.b, "private one");
    s.w.drop_to_second = true;  // on its way, not heard yet
    s.w.run(3);
    expect(s.a.messenger->direct(s.w.now)->counters().sent == 1, "private text 1 is on its way");
    expect(say(s.a, "group one", s.w.now).number == 1 && sent.number == 1, "group text 1 waits its turn");
    s.w.drop_to_second = false;
    const auto done = [&] {
        return s.a.messenger->direct(s.w.now)->sent(s.chat(s.b, true), sent.tag, 1)->state ==
               delivery::ServerDirectText::State::delivered;
    };
    unsigned steps = 0;
    while (!done() && ++steps < 300) s.w.step();
    expect(done() && !inbox_has(s.b, "group one"), "only the private one arrived at B");
    const auto to_c = inbox_has(s.c, "group one") ? 1U : 0U;
    auto d = s.a.messenger->delivery(kGroup, 1);
    expect(d && d->delivered <= to_c && d->total == 2, "the group text does not count as delivered to B");
    s.w.run(200);
    d = s.a.messenger->delivery(kGroup, 1);
    expect(d && d->delivered == 2 && inbox_has(s.b, "group one") && inbox_has(s.c, "group one"), "it goes next");
    std::fprintf(stderr, "  direct is not the group text: ok\n");
}

// B's board does not have the feature.
void test_direct_older_member() {
    Served s(false);
    expect(!s.b.messenger->direct(s.w.now) && !s.ready(s.b) && s.ready(s.c), "only C answers");
    const auto rosters = s.a.messenger->counters().rosters_sent;
    const auto refused = s.b.messenger->counters().refused;
    expect(rosters == 2, "each roster once");
    unsigned delivered = 0;
    for (int i = 0; i < 12; ++i) {
        const auto text = "group " + std::to_string(i);
        expect(say(s.a, text, s.w.now).recipients == 2, "to both");
        s.w.run(100);
        delivered += inbox_has(s.b, text) && inbox_has(s.c, text);
        s.b.messenger->collect_inbound(0xffff);
        s.c.messenger->collect_inbound(0xffff);
        s.w.run(500);
    }
    expect(delivered == 12, "group texts are as quick as before");
    expect(s.a.messenger->counters().rosters_sent == rosters && s.b.messenger->counters().refused == refused,
           "a refused notice sends no roster again");
    expect(s.a.messenger->delivery(kGroup, 12)->delivered == 2, "delivered to both");
    expect(s.say_to(s.b, "x").status == DirectStatus::refused, "nothing private to B");
    std::fprintf(stderr, "  direct with an older member: ok\n");
}

// Rosters and group texts go before a notice, on every pair.
void test_direct_gives_way() {
    Served s(true, false);
    expect(say(s.a, "first", s.w.now).recipients == 2, "a group text before anything else");
    unsigned steps = 0;
    while (!(inbox_has(s.b, "first") && inbox_has(s.c, "first")) && ++steps < 2000) s.w.step();
    expect(steps < 2000, "the group text arrived");
    for (auto* x : {&s.b, &s.c}) {
        const auto info = x->messenger->direct(s.w.now)->info(s.chat(*x, false));
        expect(!info, "no notice before it");
    }
    s.w.run(1800);
    expect(s.ready(s.b) && s.ready(s.c), "then the notices");
    // To the same member: the group text first, whichever was written first.
    expect(s.say_to(s.b, "private").status == DirectStatus::ok, "a private text");
    expect(say(s.a, "for all", s.w.now).recipients == 2, "then a group text");
    steps = 0;
    while (Served::got(s.b, "private") == 0 && ++steps < 600) s.w.step();
    expect(steps < 600 && inbox_has(s.b, "for all"), "the group text went first");

    // Four members, three links: no notice while one still waits for a text.
    Board d{41}, e{51};
    for (auto* x : {&d, &e}) {
        x->direct_on = x->keep_texts = x->keep_sent = true;
        x->restart();
        pair_up(s.a, *x, random_digest());
    }
    s.a.port->hold(make_roster(5, {s.a.key, s.b.key, s.c.key, d.key, e.key}));
    s.a.messenger->invalidate();
    World all{{&s.a, &s.b, &s.c, &d, &e}};
    all.now = s.w.now;
    for (auto* x : {&d, &e}) expect(x->messenger->direct(all.now)->set_app(true), "the app can");
    all.run(3000);
    for (auto* x : {&s.b, &s.c, &d, &e})
        expect(s.a.messenger->direct(all.now)->check(s.chat(*x, true), all.now) == DirectStatus::ok, "ask each again");
    const auto sent = s.a.messenger->direct(all.now)->counters().words;
    expect(say(s.a, "to four", all.now).recipients == 4, "a group text to four");
    const auto everyone = [&] {
        return inbox_has(s.b, "to four") && inbox_has(s.c, "to four") && inbox_has(d, "to four") && inbox_has(e, "to four");
    };
    steps = 0;
    while (!everyone() && ++steps < 1000) {
        expect(s.a.messenger->direct(all.now)->counters().words == sent, "no notice yet");
        all.step();
    }
    expect(steps < 1000, "all four have it");
    all.run(3000);  // one at a time, 30 s apart
    expect(s.a.messenger->direct(all.now)->counters().words >= sent + 4, "then the notices");
    std::fprintf(stderr, "  direct gives way: ok\n");
}

// Whether this board administers the group is read from flash, and "no" is also
// the answer when that read fails. It must not end a chat.
void test_direct_owner_not_read() {
    for (const bool roster_too : {false, true}) {
        Served s;
        const auto first = s.say_to(s.b, "first");
        s.w.run(100);
        expect(Served::got(s.b, "first") == 1, "the chat is in use");
        s.w.apart = true;
        const auto waiting = s.say_to(s.b, "still waiting");
        const auto chat = s.chat(s.b, true);
        expect(waiting.status == DirectStatus::ok && waiting.tag == first.tag, "a text waits");
        s.a.port->lose_owner = true;
        s.a.port->lose_view = roster_too;
        s.a.messenger->invalidate();
        s.w.run(60);
        s.a.port->lose_owner = s.a.port->lose_view = false;
        s.a.messenger->invalidate();
        s.w.run(5);
        const auto* text = s.a.messenger->direct(s.w.now)->sent(chat, waiting.tag, waiting.number);
        expect(text && text->state == delivery::ServerDirectText::State::waiting, "it still waits");
        const auto info = s.a.messenger->direct(s.w.now)->info(chat);
        expect(info && info->tag == first.tag, "the same chat");
        s.w.apart = false;
        s.w.run(3000);
        expect(Served::got(s.b, "still waiting") == 1, "and arrives");
    }
    std::fprintf(stderr, "  direct with the owner not read: ok\n");
}

// The phone commands (group operations 29 to 33) on a member's board.
void test_direct_phone() {
    using namespace companion;
    using Op = ServerDirectOperation;
    using St = ServerDirectStatus;
    Served s(true, false);
    ServerDirectPhone phone{false};
    std::uint32_t boot = 0x1111;
    const auto ask = [&](ServerDirectCommand c) { return phone.execute(s.b.messenger.get(), c, boot, s.w.now); };
    const auto command = [](Op op, std::uint32_t tag = 0, std::uint32_t number = 0) {
        ServerDirectCommand c{op, kGroup, tag, number};
        return c;
    };
    const auto write = [&](std::uint32_t tag, std::string_view words) {
        auto c = command(Op::send, tag);
        c.text.size = static_cast<std::uint8_t>(words.size());
        std::copy(words.begin(), words.end(), c.text.bytes.begin());
        return ask(c);
    };
    expect(phone.execute(nullptr, command(Op::state), boot, 1).status == St::unavailable, "no messenger yet");
    expect(ask(command(Op::state)).status == St::missing, "no notice, no chat");
    s.w.run(1800);
    auto state = ask(command(Op::state));
    expect(state.status == St::ok && state.group == kGroup && state.tag != 0 && state.server && state.on &&
               state.can_send && !state.turned_off && state.waiting == 0 && state.number == 0, "a chat with the server");
    auto other = command(Op::state);
    other.group = kGroup + 1;
    expect(ask(other).status == St::missing, "not of another group");
    // Send, then its delivery.
    expect(write(state.tag + 1, "old chat").status == St::stale, "a text written in an older chat");
    const auto sent = write(state.tag, "hello server");
    expect(sent.status == St::ok && sent.number == 1 && sent.tag == state.tag, "sent");
    expect(ask(command(Op::delivery, state.tag, 1)).delivery == ServerDirectDelivery::waiting, "waiting");
    expect(ask(command(Op::delivery, state.tag, 2)).status == St::missing, "no such number");
    state = ask(command(Op::state));
    expect(state.waiting == 1 && state.number == 1, "the last number sent, for an answer that got lost");
    expect(s.say_to(s.b, "hello Bob").status == DirectStatus::ok, "the server writes");
    expect(say(s.a, "for the group", s.w.now).recipients == 2, "and to the group");
    s.w.run(200);
    const auto done = ask(command(Op::delivery, state.tag, 1));
    expect(done.delivery == ServerDirectDelivery::delivered && done.reason == ServerDirectReason::none, "delivered");
    expect(s.b.messenger->direct(s.w.now)->sent(s.chat(s.b, false), state.tag, 1)->reported, "its place is free");
    // Read, and collect with the next read. Neither side shows the other's.
    ServerDirectCommand read{Op::read};
    const auto got = ask(read);
    expect(got.status == St::ok && got.group == kGroup && got.tag == state.tag && got.number == 1 && got.skipped == 0 &&
               std::string_view(reinterpret_cast<const char*>(got.text.bytes.data()), got.text.size) == "hello Bob",
           "the private text");
    expect(ask(read).serial == got.serial && got.boot == boot, "again until collected");
    expect(inbox_has(s.b, "for the group") && !inbox_has(s.b, "hello Bob"), "the group chat has only its own");
    // A serial from another start of the board says nothing about these texts,
    // also when it is one this board has given out: nothing leaves.
    for (const std::uint32_t after : {got.serial, got.serial + 40}) {
        read.boot = 0x2222;
        read.after = after;
        const auto answer = ask(read);
        expect(answer.status == St::ok && answer.serial == got.serial && server_direct_result_matches(read, answer),
               "the oldest, and the dispatcher lets it through");
    }
    read.boot = boot;
    read.after = got.serial + 40;
    expect(ask(read).status == St::stale && Served::got(s.b, "hello Bob") == 1, "never given out in this start");
    // The board restarts: what it held is read again and then collected.
    s.b.save();
    s.b.restart();
    s.w.run(20);
    boot = 0x3333;
    read.after = got.serial;
    expect(ask(read).serial == got.serial && Served::got(s.b, "hello Bob") == 1, "read again after a restart");
    read.boot = boot;
    read.after = got.serial;
    expect(ask(read).status == St::missing && Served::got(s.b, "hello Bob") == 0, "collected");
    // Four wait, a fifth does not.
    s.w.apart = true;
    for (int i = 0; i < 4; ++i) expect(write(state.tag, "more").status == St::ok, "waits");
    expect(write(state.tag, "one too many").status == St::full, "full");
    // Off, and on.
    auto turn = command(Op::turn);
    expect(ask(turn).status == St::ok && ask(command(Op::state)).turned_off, "turned off");
    expect(write(state.tag, "x").status == St::refused, "nothing more goes");
    const auto ended = ask(command(Op::delivery, state.tag, 3));
    expect(ended.delivery == ServerDirectDelivery::failed && ended.reason == ServerDirectReason::off, "ended");
    turn.on = true;
    expect(ask(turn).on && !ask(command(Op::state)).turned_off, "on again");
    s.w.apart = false;
    s.w.run(9000);
    expect(ask(command(Op::state)).can_send && write(state.tag, "last").status == St::ok, "works again");
    const auto last = ask(command(Op::state)).number;
    // After leaving, the results are still there; the chat is not.
    expect(s.b.messenger->request_leave(kGroup), "leave");
    s.b.port->wipe_pairs();
    s.b.messenger->invalidate();
    s.w.run(20);
    expect(ask(command(Op::state)).status == St::missing && write(state.tag, "x").status == St::missing, "no chat");
    expect(ask(command(Op::delivery, state.tag, last)).reason == ServerDirectReason::removed, "but the last result");

    // The app's word, kept until the board can save it.
    phone.app_shows(false);
    phone.service(nullptr, s.w.now);
    expect(phone.pending(), "not saved yet");
    phone.service(s.b.messenger.get(), s.w.now);
    expect(!phone.pending() && !s.b.messenger->direct(s.w.now)->store().board().app_can, "saved");
    // A phone at the gateway's board gets nothing.
    ServerDirectPhone at_gateway{true};
    for (const auto op : {Op::state, Op::turn, Op::send, Op::read, Op::delivery})
        expect(at_gateway.execute(s.a.messenger.get(), command(op, state.tag, 1), boot, s.w.now).status == St::refused,
               "refused at the gateway");
    std::fprintf(stderr, "  direct phone commands: ok\n");
}

void test_direct_ends() {
    using Reason = delivery::ServerDirectText::Reason;
    // Removed, and not told: the keys are there, the roster decides (row 15).
    {
        Served s;
        s.w.drop_to_second = true;
        const auto tag = s.say_to(s.b, "never arrives").tag;
        const auto chat = s.chat(s.b, true);
        s.a.port->hold(make_roster(4, {s.a.key, s.c.key, key_of(99), key_of(98)}));
        s.a.messenger->invalidate();
        const auto still = s.say_from(s.b, "still here");
        expect(still.status == DirectStatus::ok, "B does not know yet");
        s.w.run(600);
        expect(Served::got(s.a, "still here") == 0, "the gateway takes nothing from it");
        const auto* text = s.a.messenger->direct(s.w.now)->sent(chat, tag, 1);
        expect(text && text->reason == Reason::removed && text->size == 0, "its text is gone");
        expect(s.say_to(s.b, "x").status == DirectStatus::missing, "and no new one");
        s.w.drop_to_second = false;
        s.w.run(600);
        expect(s.b.messenger->direct(s.w.now)->sent(s.chat(s.b, false), still.tag, 1)->reason == Reason::removed,
               "B stops with the roster");
    }
    // Leave: B stops at once, the gateway when it takes the leave.
    {
        Served s;
        s.w.apart = true;
        const auto waiting = s.say_from(s.b, "before leaving");
        const auto chat = s.chat(s.b, false);
        expect(s.b.messenger->request_leave(kGroup), "leave");
        const auto frames = s.b.messenger->direct(s.w.now)->counters().sent;
        s.w.step();
        expect(s.b.messenger->direct(s.w.now)->sent(chat, waiting.tag, 1)->reason == Reason::removed, "dropped at the tap");
        expect(s.b.messenger->direct(s.w.now)->counters().sent == frames, "and never sent");
        const auto to_b = s.say_to(s.b, "to one who left");
        expect(to_b.status == DirectStatus::ok, "the gateway does not know");
        s.w.apart = false;
        s.w.run(900);
        expect(s.a.port->removals == 1 && Served::got(s.b, "to one who left") == 0, "B takes nothing more");
        expect(s.say_to(s.b, "x").status == DirectStatus::missing, "the gateway stopped");
    }
    // The group ended: both stop.
    {
        Served s;
        s.w.apart = true;
        const auto to_b = s.say_to(s.b, "too late"), from_b = s.say_from(s.b, "too late as well");
        const auto here = s.chat(s.b, true), there = s.chat(s.b, false);
        auto ended = make_roster(4, {s.a.key, s.b.key, s.c.key});
        ended.flags = roster::kFlagEnded;
        s.a.port->hold(ended);
        s.a.messenger->invalidate();
        s.w.step();
        expect(s.a.messenger->direct(s.w.now)->sent(here, to_b.tag, 1)->reason == Reason::ended, "ended at the gateway");
        s.w.apart = false;
        s.w.run(600);
        expect(s.b.messenger->direct(s.w.now)->sent(there, from_b.tag, 1)->reason == Reason::ended &&
                   Served::got(s.a, "too late as well") == 0, "and at the member");
        // Forgotten: every record of the chats goes.
        expect(s.a.messenger->forget_direct(kGroup) == true, "cleared");
        expect(s.a.kv.count("ot_group_dout") == 0 && s.a.kv.count("ot_group_din") == 0 &&
                   s.a.kv.count("ot_group_dst") == 1, "only the board's own record is left");
    }
    // Trust stopped: no roster, then no keys.
    {
        Served s;
        const auto waiting = s.say_from(s.b, "unsaid");
        const auto chat = s.chat(s.b, false);
        s.b.port->held = false;
        s.b.messenger->invalidate();
        s.w.run(100);
        expect(Served::got(s.a, "unsaid") == 0, "nothing goes without a roster");
        s.b.port->wipe_pairs();
        s.b.messenger->invalidate();
        s.w.run(30);
        expect(s.b.messenger->direct(s.w.now)->sent(chat, waiting.tag, 1)->reason == Reason::removed, "ended with the keys");
    }
    // Joined again: a new chat, nothing carried over.
    {
        Served s;
        s.w.apart = true;
        const auto old = s.say_to(s.b, "for the old one");
        for (auto* x : {&s.a, &s.b, &s.c}) x->port->wipe_pairs();
        pair_up(s.a, s.b, random_digest());
        pair_up(s.a, s.c, random_digest());
        s.a.messenger->invalidate();
        s.b.messenger->invalidate();
        s.w.apart = false;
        s.w.run(1800);
        const auto fresh = s.say_to(s.b, "for the new one");
        expect(fresh.status == DirectStatus::ok && fresh.number == 1 && fresh.tag != old.tag, "a new chat from 1");
        s.w.run(100);
        expect(Served::got(s.b, "for the new one") == 1 && Served::got(s.b, "for the old one") == 0, "and only the new");
    }
    // The peer of the QR pair is not the administrator the roster names.
    {
        Served s;
        auto other = make_roster(9, {key_of(77), s.a.key, s.b.key});
        s.b.port->hold(other);
        s.b.messenger->invalidate();
        const auto refused = s.b.messenger->direct(s.w.now)->counters().refused;
        (void)s.say_to(s.b, "not from the administrator");
        s.w.run(100);
        expect(Served::got(s.b, "not from the administrator") == 0 &&
                   s.b.messenger->direct(s.w.now)->counters().refused > refused, "refused");
    }
    std::fprintf(stderr, "  direct ends: ok\n");
}

// The server's side of a gateway (OT-0719): what the link would carry.
struct ServerLink final : gateway::DirectService::Names {
    using Outbox = gateway::DirectOutbox;
    using Entry = Outbox::Entry;
    explicit ServerLink(Served& served) : s(served) { restart(); }
    std::size_t shown(std::uint64_t, const gateway::MemberKey&, std::uint64_t,
                      std::array<char, gateway::kNameBytes>& out) override {
        if (no_name) return 0;
        out[0] = 'N';
        return 1;
    }
    // The board starts again: only its records are left.
    void restart() {
        out = std::make_unique<Outbox>();
        service = std::make_unique<gateway::DirectService>(*this, ++boot);
    }
    void welcome(bool direct) {
        out->link_lost();
        service->welcomed(direct);
        look();
    }
    void look() {
        service->at(s.a.messenger.get(), s.w.now);
        service->service(*out);
    }
    void run(unsigned steps) {
        for (unsigned i = 0; i < steps; ++i) {
            s.w.step();
            look();
        }
    }
    // Everything due on the link now, as it is sent.
    std::vector<std::string> sent() {
        std::vector<std::string> all;
        while (auto* e = out->due(s.w.now)) {
            all.emplace_back(e->json.data(), e->size);
            out->mark_sent(*e, s.w.now);
        }
        return all;
    }
    static std::string id_of(const std::string& json) {
        const auto at = json.find("\"id\":\"") + 6;
        return json.substr(at, json.find('"', at) - at);
    }
    bool answer(const std::string& json, bool error = false) {
        const bool known = out->answered(id_of(json), error);
        look();
        return known;
    }
    Served& s;
    std::uint32_t boot{0};
    bool no_name{false};
    std::unique_ptr<Outbox> out;
    std::unique_ptr<gateway::DirectService> service;
};
bool has(const std::string& json, std::string_view part) { return json.find(part) != std::string::npos; }

void test_direct_gateway_texts() {
    Served s;
    ServerLink link{s};
    // Before the first welcome nothing goes, and the board's last word stays.
    expect(s.say_from(s.b, "B one").status == DirectStatus::ok && s.say_from(s.b, "B two").status == DirectStatus::ok, "B");
    s.w.run(200);
    expect(s.say_from(s.c, "C one").status == DirectStatus::ok, "C");
    link.run(200);
    expect(!link.service->available() && link.sent().empty() && s.a.messenger->direct(s.w.now)->store().board().server_on,
           "no server yet");
    // A name still to be read keeps the texts back.
    link.no_name = true;
    link.welcome(true);
    expect(link.service->available() && link.sent().empty(), "no name yet");
    link.no_name = false;
    link.look();
    // One for each member at a time.
    auto first = link.sent();
    expect(first.size() == 2 && has(first[0], "\"text\":\"B one\"") && has(first[1], "\"text\":\"C one\"") &&
               has(first[0], "\"type\":\"direct_text\",\"id\":\"d-") && has(first[0], "\"name\":\"N\"") &&
               has(first[0], "\"number\":\"1\",\"missing\":0"), "the first of each");
    // Unanswered: again after 10 s, at once on the next link, always the same.
    link.run(99);
    expect(link.sent().empty(), "not yet");
    link.run(1);
    expect(link.sent() == first, "after 10 s");
    link.welcome(true);
    expect(link.sent() == first, "on the next link");
    // C's is acknowledged before B's older one: only C's leaves the board.
    expect(link.answer(first[1]) && !link.answer(first[1]), "acknowledged once");
    expect(Served::got(s.a, "C one") == 0 && Served::got(s.a, "B one") == 1 && Served::got(s.a, "B two") == 1,
           "B's older texts stay");
    expect(link.sent().empty(), "B's second waits for the first");
    // The ack got lost with a restart of the board: the same id again.
    s.a.save();
    s.a.restart();
    link.restart();
    link.welcome(true);
    auto again = link.sent();
    expect(again.size() == 1 && again[0] == first[0], "the same text and id");
    // An error is no ack: it stays, and nothing of that member passes it.
    expect(link.answer(again[0], true) && Served::got(s.a, "B one") == 1 && link.sent().empty(), "kept after an error");
    expect(s.say_from(s.c, "C two").status == DirectStatus::ok, "C goes on");
    link.run(100);
    auto other = link.sent();
    expect(other.size() == 1 && has(other[0], "C two") && link.answer(other[0]), "others are not held up");
    link.run(5800);
    expect(link.sent().empty(), "not before 10 minutes");
    link.run(200);
    again = link.sent();
    expect(again.size() == 1 && again[0] == first[0], "again after 10 minutes");
    expect(link.answer(again[0], true) && link.sent().empty(), "refused again");
    link.welcome(true);
    again = link.sent();
    expect(again.size() == 1 && again[0] == first[0], "or on the next connection");
    // An error and then an ack of an earlier sending: the ack counts.
    expect(link.out->answered(ServerLink::id_of(again[0]), false) && link.out->answered(ServerLink::id_of(again[0]), true),
           "both answers");
    link.look();
    auto next = link.sent();
    expect(Served::got(s.a, "B one") == 0 && next.size() == 1 && has(next[0], "B two") && has(next[0], "\"number\":\"2\""),
           "then the second");
    expect(link.answer(next[0]), "the second");
    // Power goes while one is taken off the board: it comes again.
    expect(s.say_from(s.b, "B three").status == DirectStatus::ok, "a third");
    link.run(100);
    next = link.sent();
    expect(next.size() == 1 && has(next[0], "B three"), "offered");
    s.a.kv.fail_writes = true;
    expect(link.answer(next[0]), "acknowledged");
    expect(!s.a.messenger->direct(s.w.now) || !s.a.messenger->direct(s.w.now)->ready(), "not saved");
    s.a.kv.fail_writes = false;
    s.a.kv.staged.clear();
    s.a.save();
    s.a.restart();
    link.restart();
    link.welcome(true);
    again = link.sent();
    expect(again.size() == 1 && again[0] == next[0] && link.answer(again[0]) && Served::got(s.a, "B three") == 0,
           "the same id once more, then gone");
    // A write that failed once: taken off as soon as the records are back,
    // without asking the server again.
    expect(s.say_from(s.b, "B four").status == DirectStatus::ok, "a fourth");
    link.run(100);
    next = link.sent();
    s.a.kv.fail_writes = true;
    expect(next.size() == 1 && link.answer(next[0]), "acknowledged");
    s.a.kv.fail_writes = false;
    s.a.kv.staged.clear();
    link.run(400);
    expect(s.a.messenger->direct(s.w.now) && Served::got(s.a, "B four") == 0 && link.sent().empty(), "gone without a repeat");
    std::fprintf(stderr, "  direct gateway texts: ok\n");
}

void test_direct_gateway_events() {
    Served s;
    ServerLink link{s};
    using gateway::Code;
    using gateway::DirectDelivery;
    using gateway::DirectState;
    link.welcome(true);
    link.run(20);
    expect(link.sent().empty(), "the first look tells nothing");
    const auto chat = s.a.messenger->direct(s.w.now)->info(s.chat(s.b, true))->tag;
    std::uint32_t number = 0;
    expect(link.service->send(kGroup, s.b.key, chat, "for B", number) == Code::ok && number == 1, "sent");
    link.run(100);
    auto events = link.sent();
    expect(events.size() == 1 && has(events[0], "\"event\":\"direct.delivery\"") && has(events[0], "\"state\":\"delivered\"") &&
               has(events[0], "\"number\":\"1\""), "delivered");
    // Not answered before a restart: once more, under another id.
    s.a.save();
    s.a.restart();
    link.restart();
    link.welcome(true);
    auto again = link.sent();
    expect(again.size() == 1 && has(again[0], "\"state\":\"delivered\"") &&
               ServerLink::id_of(again[0]) != ServerLink::id_of(events[0]), "told again");
    expect(link.answer(again[0]) && s.a.messenger->direct(s.w.now)->sent_to(kGroup, s.b.key, chat, 1)->reported, "answered");
    link.run(20);
    expect(link.sent().empty(), "and never again");
    // An error is the last word on an event.
    s.w.apart = true;
    expect(link.service->send(kGroup, s.b.key, chat, "taken back", number) == Code::ok && number == 2, "another");
    DirectDelivery d{};
    expect(link.service->cancel(kGroup, s.b.key, chat, 2, d) == Code::ok && d.state == DirectDelivery::State::failed &&
               d.reason == gateway::DirectReason::cancelled, "cancelled");
    link.look();
    events = link.sent();
    expect(events.size() == 1 && has(events[0], "\"reason\":\"cancelled\"") && link.answer(events[0], true), "told");
    link.run(20);
    expect(link.sent().empty() && s.a.messenger->direct(s.w.now)->sent_to(kGroup, s.b.key, chat, 2)->reported, "not repeated");
    s.w.apart = false;
    // The person turns it off, and on again before the server answered.
    auto* member = s.b.messenger->direct(s.w.now);
    expect(member->turn(s.chat(s.b, false), true) == DirectStatus::ok, "B turns it off");
    link.run(700);
    events = link.sent();
    expect(events.size() == 1 && has(events[0], "\"event\":\"direct.changed\"") && has(events[0], "\"direct\":\"off\""), "off");
    expect(link.service->state_of(kGroup, s.b.key) == DirectState::off &&
               link.service->state_of(kGroup, s.c.key) == DirectState::ready, "the roster says the same");
    expect(member->turn(s.chat(s.b, false), false) == DirectStatus::ok, "and on");
    link.run(700);
    expect(link.service->state_of(kGroup, s.b.key) == DirectState::ready, "on again");
    for (const auto& json : link.sent()) expect(json == events[0], "one at a time");
    expect(link.answer(events[0]), "answered");
    link.run(20);
    events = link.sent();
    expect(events.size() == 1 && has(events[0], "\"direct\":\"ready\"") && link.answer(events[0]), "then the present state");
    std::fprintf(stderr, "  direct gateway events: ok\n");
}

void test_direct_gateway_commands() {
    using gateway::Code;
    using gateway::DirectDelivery;
    using gateway::DirectState;
    using gateway::DirectStatus;
    Served s;
    ServerLink link{s};
    auto& service = *link.service;
    std::uint32_t number = 0;
    DirectDelivery d{};
    DirectStatus status{};
    DirectState state{};
    // No messenger: nothing can be told.
    expect(service.send(kGroup, s.b.key, 1, "x", number) == Code::unavailable &&
               service.delivery(kGroup, s.b.key, 1, 1, d) == Code::unavailable &&
               service.cancel(kGroup, s.b.key, 1, 1, d) == Code::unavailable &&
               service.status(kGroup, s.b.key, status) == Code::unavailable &&
               service.check(kGroup, s.b.key, state) == Code::unavailable &&
               service.may_forget(kGroup) == Code::unavailable, "not started");
    expect(!service.state_of(kGroup, s.b.key), "no direct messages, no state");
    link.welcome(true);
    s.w.apart = true;
    expect(service.status(kGroup, s.b.key, status) == Code::ok && status.direct == DirectState::ready && status.chat != 0 &&
               status.last_sent == 0 && status.waiting == 0, "ready");
    const auto chat = status.chat;
    expect(service.send(kGroup, s.b.key, chat ^ 1, "x", number) == Code::refused &&
               service.send(kGroup, s.b.key, 0, "x", number) == Code::refused &&
               service.send(kGroup, key_of(99), chat, "x", number) == Code::refused, "only the present chat");
    for (std::uint32_t i = 1; i <= 4; ++i)
        expect(service.send(kGroup, s.b.key, chat, "waits", number) == Code::ok && number == i, "4 wait");
    expect(service.send(kGroup, s.b.key, chat, "x", number) == Code::full, "a fifth does not");
    expect(service.status(kGroup, s.b.key, status) == Code::ok && status.last_sent == 4 && status.waiting == 4, "4 waiting");
    expect(service.delivery(kGroup, s.b.key, chat, 2, d) == Code::ok && d.state == DirectDelivery::State::waiting, "waiting");
    expect(service.delivery(kGroup, s.b.key, chat, 5, d) == Code::not_found &&
               service.delivery(kGroup, s.b.key, chat ^ 1, 2, d) == Code::not_found &&
               service.delivery(kGroup, s.c.key, chat, 2, d) == Code::not_found &&
               service.delivery(kGroup + 1, s.b.key, chat, 2, d) == Code::not_found &&
               service.cancel(kGroup, s.b.key, chat, 5, d) == Code::not_found, "no such text");
    expect(service.check(kGroup, s.b.key, state) == Code::ok && state == DirectState::ready &&
               service.check(kGroup, s.b.key, state) == Code::busy, "asked once");
    expect(service.check(kGroup, key_of(99), state) == Code::unavailable && state == DirectState::unknown, "no keys");
    expect(service.status(kGroup, key_of(99), status) == Code::ok && status.chat == 0 && status.last_sent == 0 &&
               status.direct == DirectState::unknown, "no chat");
    // B is taken out: its texts can still be asked about, no new one goes.
    s.a.port->hold(make_roster(4, {s.a.key, s.c.key, key_of(97), key_of(98)}));
    s.a.messenger->invalidate();
    link.run(20);
    expect(service.delivery(kGroup, s.b.key, chat, 2, d) == Code::ok && d.state == DirectDelivery::State::failed &&
               d.reason == gateway::DirectReason::removed, "removed");
    expect(service.cancel(kGroup, s.b.key, chat, 2, d) == Code::ok && d.reason == gateway::DirectReason::removed, "stays as it is");
    expect(service.send(kGroup, s.b.key, chat, "x", number) == Code::refused, "no new one");
    unsigned told = 0;
    const auto last = link.sent();
    for (const auto& json : last) told += has(json, "\"reason\":\"removed\"");
    expect(told == 4 && last.size() == 4, "the server hears of each, and of no changed state");
    // This server takes none: the members are told, nothing more goes out.
    link.welcome(false);
    expect(!service.available() && !service.state_of(kGroup, s.c.key) && link.sent().empty(), "off");
    expect(!s.a.messenger->direct(s.w.now)->store().board().server_on, "the board's record says so");
    link.run(20);
    expect(link.sent().empty(), "nothing is offered");
    std::fprintf(stderr, "  direct gateway commands: ok\n");
}

void test_direct_gateway_forget() {
    using gateway::Code;
    Served s;
    ServerLink link{s};
    link.welcome(true);
    expect(link.service->may_forget(kGroup) == Code::ok, "nothing held");
    expect(s.say_from(s.b, "last words").status == DirectStatus::ok, "B writes");
    link.run(100);
    auto ended = make_roster(4, {s.a.key, s.b.key, s.c.key});
    ended.flags = roster::kFlagEnded;
    s.a.port->hold(ended);
    s.a.messenger->invalidate();
    link.run(20);
    expect(link.service->may_forget(kGroup) == Code::busy && link.service->may_forget(kGroup + 1) == Code::ok, "held");
    // Also after a restart, while no server is there.
    s.a.save();
    s.a.restart();
    link.restart();
    link.look();
    expect(link.service->may_forget(kGroup) == Code::busy, "still held");
    link.welcome(true);
    const auto texts = link.sent();
    expect(texts.size() == 1 && has(texts[0], "last words"), "an ended group's text still goes");
    expect(link.answer(texts[0]) && link.service->may_forget(kGroup) == Code::ok, "then the group can go");
    // A server that takes none will never fetch them.
    Served other;
    ServerLink off{other};
    off.welcome(true);
    expect(other.say_from(other.b, "nobody comes").status == DirectStatus::ok, "B writes");
    off.run(100);
    expect(off.service->may_forget(kGroup) == Code::busy, "held");
    off.welcome(false);
    expect(off.service->may_forget(kGroup) == Code::ok, "not held for an older server");
    std::fprintf(stderr, "  direct gateway forget: ok\n");
}
#endif

// ---- D-481 (I-564): "Need assistance" goes first ----

constexpr const char* kUrgent = "Need assistance";

// Admin A with kept sent texts and member B with kept received ones, their
// roster and one text ("start") through. B is out of reach until back().
struct UrgentPair {
    Board a, b;
    World w;
    UrgentPair() : a(61), b(62), w{{&a, &b}} {
        a.port->admin = true;
        a.port->hold(make_roster(2, {a.key, b.key}));
        a.keep_sent = a.port->keep_sent = true;
        b.keep_texts = b.port->keep_texts = true;
        pair_up(a, b, random_digest());
        w.run(40);
        expect(say(a, "start", w.now).number == 1, "first text");
        w.run(40);
        expect(inbox_has(b, "start"), "first text arrived");
        w.apart = true;
    }
    std::uint32_t write(std::string_view text) {
        const auto sent = say(a, text, w.now);
        expect(sent.status == Messenger::Status::ok, "text taken");
        w.run(5);
        return sent.number;
    }
    void restart(Board& board) {
        board.save();
        board.restart();
    }
    // The rounds in flight end unanswered before B is in reach again.
    void back() {
        w.run(300);
        w.apart = false;
    }
    void lose(std::uint32_t number) {  // A no longer keeps it
        w.run(300);
        delivery::GroupKeptOutbox out{a.kv};
        expect(out.load() == delivery::GroupKeptOutboxError::none, "outbox readable");
        for (std::size_t i = 0; i < delivery::GroupKeptOutbox::kSlots; ++i)
            if (out.used(i) && out.entry(i).number == number)
                expect(out.erase(i) == delivery::GroupKeptOutboxError::none, "text forgotten");
        restart(a);
    }
    void until_arrived(std::uint32_t number) {
        for (unsigned i = 0; i < 2000; ++i) {
            for (const auto& [n, missing] : arrived())
                if (n == number) return;
            w.step();
        }
        expect(false, "text arrived");
    }
    // What B's phone reads: number and "earlier messages missing", in order.
    std::vector<std::pair<unsigned, unsigned>> arrived() {
        std::vector<std::pair<unsigned, unsigned>> out;
        Messenger::Inbound in{};
        std::uint32_t after = 0;
        b.messenger->collect_inbound(0);
        while (b.messenger->next_inbound(after, in)) {
            out.emplace_back(in.number, in.missing_before);
            expect(!in.conflict, "no conflict");
            after = in.serial;
        }
        return out;
    }
};
using Arrived = std::vector<std::pair<unsigned, unsigned>>;

// It passes three older texts; all four arrive once and none says a text is
// missing. The same after a restart of either board, and nothing is asked for.
void test_urgent_goes_first() {
    for (const int restarts : {0, 1, 2}) {
        UrgentPair p;
        p.write("two");
        p.write("three");
        p.write("four");
        p.write(kUrgent);
        if (restarts == 1) p.restart(p.a);  // the sender, with all four waiting
        p.back();
        if (restarts == 1) expect(say(p.a, "six", p.w.now).status == Messenger::Status::ok, "one more");
        p.until_arrived(5);
        expect(p.arrived().size() == 2, "the urgent text came before the older ones");
        expect(p.b.messenger->coming(kGroup, p.a.key) == std::optional<std::uint32_t>{3}, "three still coming");
        if (restarts == 2) p.restart(p.b);  // the receiver, between the urgent text and the older ones
        p.w.run(600);
        Arrived wanted{{1, 0}, {5, 0}, {2, 0}, {3, 0}, {4, 0}};
        if (restarts == 1) wanted.emplace_back(6, 0);
        expect(p.arrived() == wanted, "each once, urgent first, no false count");
        expect(p.b.messenger->coming(kGroup, p.a.key) == std::optional<std::uint32_t>{0}, "nothing more coming");
        if (restarts != 2) expect(p.b.messenger->counters().wants_sent == 0, "nothing asked for");
        const auto d = p.a.messenger->delivery(kGroup, 5);
        expect(d && d->delivered == 1 && d->failed == 0, "delivered");
    }
    std::fprintf(stderr, "  D-481 urgent goes first: ok\n");
}

// A regular text is really lost: the next regular one tells it, with an
// urgent text after it, before it, or both; also when B restarts in between.
void test_urgent_and_a_lost_text() {
    for (const bool restart : {false, true}) {
        {   // lost, urgent, then a regular text
            UrgentPair p;
            const auto lost = p.write("lost");
            p.write(kUrgent);
            p.write("next");
            p.lose(lost);
            p.back();
            expect(say(p.a, "last", p.w.now).number == 5, "one more");
            p.until_arrived(3);
            if (restart) p.restart(p.b);
            p.w.run(600);
            expect(p.arrived() == Arrived{{1, 0}, {3, 0}, {4, 1}, {5, 0}}, "the next regular text tells one, once");
        }
        {   // urgent, lost, then a regular text
            UrgentPair p;
            p.write(kUrgent);
            const auto lost = p.write("lost");
            p.write("next");
            p.lose(lost);
            p.back();
            expect(say(p.a, "last", p.w.now).number == 5, "one more");
            p.until_arrived(2);
            if (restart) p.restart(p.b);
            p.w.run(600);
            expect(p.arrived() == Arrived{{1, 0}, {2, 0}, {4, 1}, {5, 0}}, "told by the next regular text");
        }
    }
    {   // No regular text follows: the loss is not told on any text, and it stops counting as coming.
        UrgentPair p;
        const auto lost = p.write("lost");
        p.write(kUrgent);
        p.lose(lost);
        p.back();
        p.until_arrived(3);
        expect(p.b.messenger->coming(kGroup, p.a.key) == std::optional<std::uint32_t>{1}, "counts as coming at first");
        p.w.run(static_cast<unsigned>(Messenger::kPassedTextsMs / 100) - 100);
        expect(p.b.messenger->counters().wants_sent == 0, "not asked for yet");
        p.w.run(300);
        expect(p.b.messenger->counters().wants_sent == 1 && p.b.messenger->counters().gone_received == 1 &&
                   p.b.messenger->coming(kGroup, p.a.key) == std::optional<std::uint32_t>{0},
               "asked once, answered gone, no longer coming");
        expect(p.arrived() == Arrived{{1, 0}, {3, 0}}, "no text tells it");
    }
    std::fprintf(stderr, "  D-481 a lost text beside an urgent one: ok\n");
}

// B misses more than a window of texts. The kept ones arrive, urgent first,
// and the numbers told add up to those that never come.
void test_urgent_after_a_long_absence() {
    for (const unsigned at : {5U, 44U}) {  // the urgent text's number: an old one, or the newest but one
        UrgentPair p;
        for (unsigned n = 2; n <= 45; ++n) p.write(n == at ? std::string(kUrgent) : "text " + std::to_string(n));
        p.back();
        expect(say(p.a, "text 46", p.w.now).number == 46, "one more");
        p.w.run(3000);
        const auto got = p.arrived();
        expect(got.size() == 9 && got[1].first == at, "eight kept texts arrived, urgent first");
        unsigned told = 0;
        for (const auto& [number, missing] : got) told += missing;
        expect(told == 46 - 9, "every lost text is told once");
        if (at == 5) expect(got[1].second == 0 && got[2] == std::pair<unsigned, unsigned>(40, 37), "by the next regular");
        // Number 44 puts 2 to 12 out of the window: they can never be shown, so it tells them itself.
        if (at == 44) expect(got[1].second == 11 && got[2] == std::pair<unsigned, unsigned>(39, 26), "in two parts");
        for (std::size_t i = 3; i < got.size(); ++i) expect(got[i].second == 0, "and not again");
    }
    std::fprintf(stderr, "  D-481 more than a window missed: ok\n");
}

// The receiver takes nothing older than its window, so an urgent text waits
// for an older one it would leave that far behind. (The kept record gets the
// far number here: the board itself rarely comes to it.)
void test_urgent_stays_within_the_window() {
    for (const std::uint32_t far : {33U, 34U}) {
        UrgentPair p;
        p.write("two");
        p.write(kUrgent);
        p.w.run(300);
        {
            delivery::GroupKeptOutbox out{p.a.kv};
            expect(out.load() == delivery::GroupKeptOutboxError::none, "outbox readable");
            for (std::size_t i = 0; i < delivery::GroupKeptOutbox::kSlots; ++i) {
                if (!out.used(i) || out.entry(i).number != 3) continue;
                auto e = out.entry(i);
                e.number = far;
                e.plain[14] = static_cast<std::uint8_t>(far);
                expect(out.save(i, e) == delivery::GroupKeptOutboxError::none, "number changed");
            }
        }
        p.restart(p.a);
        p.back();
        p.until_arrived(2);
        p.until_arrived(far);
        const auto got = p.arrived();
        expect(got.size() == 3 && got[far == 33 ? 1 : 2].first == far, "both arrive: urgent first only within the window");
    }
    std::fprintf(stderr, "  D-481 urgent stays within the window: ok\n");
}

// Eight urgent texts wait: a regular one finds no place, nothing kept is
// lost and no number is used; a new urgent one takes the oldest one's place.
void test_urgent_places_full() {
    UrgentPair p;
    p.write("regular");
    for (std::size_t i = 0; i < Messenger::kSentPerGroup - 1; ++i) p.write(kUrgent);
    // Numbers 2 (regular) and 3 to 9 (urgent) wait. A regular text takes the regular one's place.
    expect(p.write("regular too") == 10 && !p.a.messenger->delivery(kGroup, 2), "regular pushes out regular");
    expect(p.write(kUrgent) == 11 && !p.a.messenger->delivery(kGroup, 10) && p.a.messenger->delivery(kGroup, 3),
           "urgent pushes out the regular one first");
    const auto evicted = p.a.messenger->counters().texts_evicted;
    const auto refused = say(p.a, "no place", p.w.now);
    expect(refused.status == Messenger::Status::not_taken && refused.number == 0 &&
               p.a.messenger->counters().texts_no_place == 1 && p.a.messenger->counters().texts_evicted == evicted,
           "a regular text is not taken");
    for (std::uint32_t n : {3, 4, 5, 6, 7, 8, 9, 11})
        expect(p.a.messenger->delivery(kGroup, n).has_value(), "every urgent text is kept");
    p.restart(p.a);
    p.w.step();
    expect(say(p.a, "no place", p.w.now).status == Messenger::Status::not_taken, "nor after a restart");
    expect(p.write(kUrgent) == 12 && !p.a.messenger->delivery(kGroup, 3) && p.a.messenger->delivery(kGroup, 4),
           "the oldest urgent one makes room, and the refused texts used no number");
    p.back();
    expect(say(p.a, kUrgent, p.w.now).number == 13, "one more");
    p.w.run(2000);
    // 5 to 9 and 11 to 13 arrived. Answered ones make room again.
    expect(p.arrived().size() == 9, "all kept texts arrived");
    expect(say(p.a, "room again", p.w.now).number == 14, "a regular text goes again");
    p.w.run(100);
    // 2, 3, 4 and 10 never came.
    expect(p.arrived().back() == std::pair<unsigned, unsigned>(14, 4), "and tells the four that were pushed out");
    std::fprintf(stderr, "  D-481 all places urgent: ok\n");
}

// I-564: what a phone may send again. "not_taken" is never sent later, also
// after a restart; "uncertain" may be. (No place: test_urgent_places_full.)
// ---- I-633: who goes first, frames that never left, the member list ----

// Frames the admin sends in ten minutes for one text to a member who is away,
// and how the member gets it once back.
void test_member_list_not_after_every_text() {
    {
        QuietPair q(90);
        expect(say(q.a, "one", q.w.now).status == Messenger::Status::ok, "a first text");
        q.w.run(40);
        expect(inbox_has(q.b, "one"), "it arrived");
        const auto lists = q.a.messenger->counters().rosters_sent;
        q.w.apart = true;
        q.w.first_sent = 0;
        expect(say(q.a, "two", q.w.now).status == Messenger::Status::ok, "a text to a member away");
        q.w.run(300);
        expect(q.w.first_sent == 4, "its four frames and no member list");
        q.w.run(5700);
        std::fprintf(stderr, "  ten minutes away: %u frames for one text\n", q.w.first_sent);
        expect(q.w.first_sent <= 24, "few frames while it is away");
        q.w.apart = false;
        q.w.run(18600);  // silent for long: one try in 30 minutes, as before (I-533)
        expect(inbox_has(q.b, "two") && q.a.messenger->counters().rosters_sent <= lists + 1, "arrived");
    }
    {   // "Need assistance" to a member away for five minutes: within a minute of its return.
        QuietPair q(100);
        q.w.apart = true;
        say(q.a, kUrgent, q.w.now);
        q.w.run(3000);
        q.w.apart = false;
        const auto began = q.w.now;
        while (!inbox_has(q.b, kUrgent) && q.w.now < began + 300000) q.w.step();
        std::fprintf(stderr, "  need assistance, back after five minutes: shown after %llu s\n",
                     static_cast<unsigned long long>((q.w.now - began) / 1000));
        expect(q.w.now < began + 60000, "need assistance soon after the return");
    }
    for (const bool proven : {false, true}) {
        // The member really lost the list. It gets it again within a minute
        // when it is heard, and then shows the text.
        QuietPair q(proven ? 92 : 94);
        if (proven) {
            expect(say(q.a, "before", q.w.now).status == Messenger::Status::ok, "a text");
            q.w.run(40);
            expect(inbox_has(q.b, "before"), "confirmed under this list");
        }
        q.b.port->held = false;
        q.b.messenger->invalidate();
        const auto sent = say(q.a, "after", q.w.now);
        const auto began = q.w.now;
        while (!inbox_has(q.b, "after") && q.w.now < began + 300000) q.w.step();
        const auto d = q.a.messenger->delivery(kGroup, sent.number);
        std::fprintf(stderr, "  member list lost%s: text shown after %llu s\n", proven ? " after a confirmed text" : "",
                     static_cast<unsigned long long>((q.w.now - began) / 1000));
        expect(q.b.port->held && inbox_has(q.b, "after"), "the list came again, and the text");
        q.w.run(20);
        expect(q.a.messenger->delivery(kGroup, sent.number)->delivered == 1 && d, "delivered");
        expect(q.w.now < began + (proven ? 130000 : 60000), "soon");
    }
    std::fprintf(stderr, "  I-633 the member list goes only when needed: ok\n");
}

struct Asked {
    Messenger* messenger{};
    std::vector<radio::AirPriority> data, answers;
    std::vector<std::size_t> sizes;
};

void test_air_priorities() {
    QuietPair q(96);
    Asked asked{q.a.messenger.get(), {}, {}, {}};
    q.a.air.on_send_context = &asked;
    q.a.air.on_send = [](void* context, const std::uint8_t* frame, std::size_t) {
        auto& a = *static_cast<Asked*>(context);
        const bool data = frame[3] == static_cast<std::uint8_t>(protocol::v1::Type::data);
        (data ? a.data : a.answers).push_back(a.messenger->air_priority(data));
        a.messenger->frame_taken(data);
    };
    using P = radio::AirPriority;
    say(q.a, "routine", q.w.now);
    q.w.run(20);
    expect(asked.data == std::vector{P::normal}, "a routine text");
    say(q.a, kUrgent, q.w.now);
    expect(!q.a.messenger->urgent_waiting() || q.a.air.sent.empty(), "nothing on the air yet");
    q.w.run(20);
    expect(asked.data == (std::vector{P::normal, P::urgent}), "need assistance");
    expect(!q.a.messenger->urgent_waiting(), "nothing urgent waits once confirmed");
    say(q.b, "back", q.w.now);
    q.w.run(20);
    expect(asked.answers == std::vector{P::prompt}, "a confirmation");

    // The radio is taken: "Need assistance" waits, and says so. Then it goes
    // before a routine text that was written first.
    q.a.air.busy = true;
    say(q.a, "routine two", q.w.now);
    say(q.a, kUrgent, q.w.now);
    q.w.step();
    expect(q.a.messenger->urgent_waiting(), "it waits for the radio");
    q.a.air.busy = false;
    asked.data.clear();
    q.w.run(40);
    expect(asked.data == (std::vector{P::urgent, P::normal}), "need assistance first");
    q.a.air.on_send = nullptr;
    std::fprintf(stderr, "  I-633 how soon each frame may go: ok\n");
}

// A frame the radio gave up on a busy channel costs no attempt: ten times, and
// the text still has its four attempts.
void test_frame_that_never_left() {
    QuietPair q(98);
    auto& a = *q.a.messenger;
    Asked asked{&a, {}, {}, {}};
    q.a.air.on_send_context = &asked;
    q.a.air.on_send = [](void* context, const std::uint8_t* frame, std::size_t) {
        static_cast<Asked*>(context)->messenger->frame_taken(
            frame[3] == static_cast<std::uint8_t>(protocol::v1::Type::data));
    };
    const auto sent = say(q.a, "in a crowd", q.w.now);
    unsigned never_left = 0;
    for (int i = 0; i < 100 && never_left < 10; ++i) {
        q.w.now += 100;
        a.service(q.w.now);
        if (q.a.air.take().empty()) continue;
        ++never_left;
        a.frame_unsent(q.w.now);
        a.queue_drained();
    }
    expect(never_left == 10, "offered again each time, at once");
    unsigned left = 0;
    for (int i = 0; i < 250 && left < 3; ++i) {
        q.w.now += 100;
        a.service(q.w.now);
        left += static_cast<unsigned>(q.a.air.take().size());
        a.queue_drained();
    }
    expect(left == 3, "three attempts lost on the air");
    q.w.run(60);
    expect(inbox_has(q.b, "in a crowd") && a.delivery(kGroup, sent.number)->delivered == 1, "the fourth arrives");
    expect(a.counters().text_waits == 0, "within one round");
    q.a.air.on_send = nullptr;
    std::fprintf(stderr, "  I-633 a frame that never left is no attempt: ok\n");
}

void test_send_answers() {
    const auto outbox = [](UrgentPair& p) { return p.a.kv.count("ot_group_out"); };
    // The board starts again and B is in reach: does "x" arrive?
    const auto comes = [](UrgentPair& p) {
        p.restart(p.a);
        p.back();
        p.w.run(600);
        return inbox_has(p.b, "x");
    };
    {   // The group's name cannot be read.
        UrgentPair p;
        p.restart(p.b);
        const auto kept = outbox(p);
        const auto writes = p.b.kv.writes;
        p.b.port->lose_name = p.a.key;
        expect(say(p.b, "x", p.w.now).status == Messenger::Status::not_taken && p.b.kv.writes == writes,
               "no name: not taken, nothing written");
        p.b.port->lose_name = {};
        expect(say(p.b, "y", p.w.now).number == 1 && outbox(p) == kept, "and no number used");
    }
    {   // No number: the write fails.
        UrgentPair p;
        const auto kept = outbox(p);
        p.a.kv.fail_after_writes = p.a.kv.writes;
        expect(say(p.a, "x", p.w.now).status == Messenger::Status::not_taken && outbox(p) == kept,
               "no number: not taken, nothing kept");
        p.a.kv.fail_after_writes = ~0U;
        expect(say(p.a, "y", p.w.now).number == 2, "and no number used");
        expect(!comes(p) && inbox_has(p.b, "y"), "it never comes");
    }
    {   // No number: the write lands but its answer is lost. The number is
        // skipped, the text still never goes.
        UrgentPair p;
        const auto kept = outbox(p);
        p.a.kv.lose_commit_answer = "ot_group_num";
        expect(say(p.a, "x", p.w.now).status == Messenger::Status::not_taken && outbox(p) == kept,
               "number answer lost: not taken, nothing kept");
        p.a.kv.lose_commit_answer.clear();
        expect(say(p.a, "y", p.w.now).number == 3, "the number is skipped");
        expect(!comes(p) && inbox_has(p.b, "y"), "it never comes either");
    }
    {   // Storing the text lands but its answer is lost: it goes after a restart.
        UrgentPair p;
        const auto kept = outbox(p);
        p.a.kv.lose_commit_answer = "ot_group_out";
        expect(say(p.a, "x", p.w.now).status == Messenger::Status::uncertain && outbox(p) == kept + 1,
               "text answer lost: uncertain, and it is kept");
        p.a.kv.lose_commit_answer.clear();
        expect(comes(p), "so it can still come");
    }
    std::fprintf(stderr, "  I-564 what each answer means: ok\n");
}

int main() {
    test_new_member_takes_a_removed_members_place();
    test_lanes();
    test_lost_lanes();
    test_lost_lane_stops_pair();
    test_lanes_mark();
    test_roster_then_texts();
    test_first_roster_after_a_busy_radio();
    test_replay();
    test_foreign_frame_opens_no_link();
    test_restarts();
    test_kept_texts_survive_a_restart();
    test_kept_texts_full_refuses();
    test_kept_sent_texts_survive_a_restart();
    test_waiting_text_outlives_unreadable_records();
    test_waiting_text_outlives_a_restart_without_identity();
    test_waiting_text_ends_with_membership();
    test_kept_sent_texts_per_group_limit();
    test_timed_tries_member_never_answers();
    test_timed_tries_member_back_quietly();
    test_timed_tries_after_a_restart();
    test_timed_tries_several_members();
    test_gap_check_want_and_gone();
    test_gap_check_ask_limits();
    test_urgent_goes_first();
    test_urgent_and_a_lost_text();
    test_urgent_after_a_long_absence();
    test_urgent_stays_within_the_window();
    test_urgent_places_full();
    test_send_answers();
    test_member_list_not_after_every_text();
    test_air_priorities();
    test_frame_that_never_left();
    test_roster_update_first();
    test_end_group_reaches_the_member();
    test_ended_progress_record();
    test_end_progress_survives_a_restart();
    test_member_wipes_ended_group_keys_once_quiet();
    test_ended_roster_to_a_silent_member_slows_down();
    test_refused_roster_and_failure();
    test_strangers();
    test_send_checks();
    test_wipe_ends_pair();
    test_position_reaches_member();
    test_position_stop_and_age();
    test_position_refusals();
    test_position_mutual_silence_recovers();
    test_position_new_member_first_minutes();
    test_position_no_fix_sends_no_stop();
    test_position_kept_choice_follows_the_roster();
    test_position_stop_wins_at_launch();
    test_position_with_texts();
    test_stop_after_a_restart();
    test_member_leave();
    test_member_leave_replay_after_rejoin();
    test_member_leave_restart_and_stop_trust();
    test_member_leave_unseen_removal_then_readded();
    test_member_leave_removal_fails_then_works();
    test_member_leave_ends_on_own_rejoin();
#if OPENTRAIL_SERVER_DIRECT
    test_direct_texts();
    test_direct_is_not_the_group_text();
    test_direct_older_member();
    test_direct_gives_way();
    test_direct_ends();
    test_direct_phone();
    test_direct_owner_not_read();
    test_direct_gateway_texts();
    test_direct_gateway_events();
    test_direct_gateway_commands();
    test_direct_gateway_forget();
    std::printf("PASS 11 direct message groups over real pairs\n");
#endif
    std::printf("PASS 58 F8 member message groups\n");
    return 0;
}
