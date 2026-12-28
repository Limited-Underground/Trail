// I-159 introduced pairs on the host: real libsodium (Ed25519 identities,
// X25519 ephemerals, HKDF), the real roster owner, pair index, pair records,
// handshake state, Packet-v1 engine and messenger, over in-memory stores.
// Admin A has a QR-joined pair with each member; members B and C set up an
// introduced pair over a test "air", then group texts fan out to everyone.

#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "group_test_fixtures.hpp"
#include "opentrail/air_frame_version.hpp"
#include "opentrail/durable_group_roster.hpp"
#include "opentrail/group_introduced_pairs.hpp"
#include "opentrail/group_member_messenger.hpp"
#include "opentrail/group_qr_pair_keys.hpp"

using namespace opentrail;
using group_test::Air;
using group_test::expect;
using group_test::MemoryKv;
namespace roster = identity::roster;
using Introducer = companion::GroupIntroducedPairs;
using Messenger = companion::GroupMemberMessenger;
using State = companion::IntroducedPairState;

namespace {

// Deterministic test bytes (the host libsodium build has no random source).
std::uint64_t g_seed = 0x2545f4914f6cdd1dULL;
}  // namespace
extern "C" void randombytes_buf(void* out, std::size_t size) {
    auto* bytes = static_cast<std::uint8_t*>(out);
    for (std::size_t i = 0; i < size; ++i) {
        g_seed ^= g_seed << 13;
        g_seed ^= g_seed >> 7;
        g_seed ^= g_seed << 17;
        bytes[i] = static_cast<std::uint8_t>(g_seed);
    }
}
namespace {

constexpr std::uint64_t kGroup = 0x0123456789abcdefULL;

// The board's crypto: Ed25519 signatures, SHA-256 digests, and the full public
// key as the fingerprint (as HeltecGroupRosterCrypto does).
class Crypto final : public roster::RosterCrypto {
public:
    bool verify(const roster::Signature& sig, const std::uint8_t* p, std::size_t n,
                const roster::PublicKey& key) const override {
        return crypto_sign_verify_detached(sig.data(), p, n, key.data()) == 0;
    }
    bool digest(const std::uint8_t* p, std::size_t n, roster::Digest& out) const override {
        return crypto_hash_sha256(out.data(), p, n) == 0;
    }
    bool fingerprint(const roster::PublicKey& key, roster::Fingerprint& out) const override {
        out = key;
        return true;
    }
};
const Crypto g_crypto;

class Identity final : public roster::RosterSigner {
public:
    explicit Identity(std::uint8_t seed_byte) {
        std::array<std::uint8_t, 32> seed{};
        seed.fill(seed_byte);
        expect(crypto_sign_seed_keypair(key_.data(), secret_.data(), seed.data()) == 0, "identity keypair");
    }
    const roster::PublicKey& public_key() const override { return key_; }
    bool sign(const std::uint8_t* p, std::size_t n, roster::Signature& sig) const override {
        ++signatures;
        return crypto_sign_detached(sig.data(), nullptr, p, n, secret_.data()) == 0;
    }
    mutable unsigned signatures{0};

private:
    roster::PublicKey key_{};
    std::array<std::uint8_t, 64> secret_{};
};

std::vector<std::uint8_t> encoded(const roster::Roster& r) {
    std::vector<std::uint8_t> bytes(roster::kMaximumRosterBytes);
    const auto n = roster::encode(r, bytes.data(), bytes.size());
    expect(n != 0, "roster encodes");
    bytes.resize(n);
    return bytes;
}

// One simulated board: its stores, identity, introducer and messenger.
struct Node final : public companion::IntroducedPairsPort, public companion::GroupMessengerPort {
    explicit Node(std::uint8_t seed) : id(seed), key(id.public_key()) { boot(); }
    ~Node() override {
        if (intro) intro->set_listener(nullptr, nullptr);
    }
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    Identity id;
    roster::PublicKey key;
    MemoryKv kv;
    Air air;
    bool admin{false};
    bool refuse_signer{false};
    std::vector<std::uint8_t> roster_bytes;
    std::optional<persistence::GroupQrPairKeys> qr;
    std::unique_ptr<Introducer> intro;
    std::unique_ptr<Messenger> messenger;

    // A restart: everything in memory is new, the stores stay.
    void boot() {
        if (intro) intro->set_listener(nullptr, nullptr);
        messenger.reset();
        intro.reset();
        qr.reset();
        auto& keys = qr.emplace(kv, key);
        const auto opened = keys.reopen();
        expect(opened == persistence::GroupQrPairKeyError::none || opened == persistence::GroupQrPairKeyError::missing,
               "qr keys open");
        intro = std::make_unique<Introducer>(static_cast<companion::IntroducedPairsPort&>(*this), air);
        messenger = std::make_unique<Messenger>(static_cast<companion::GroupMessengerPort&>(*this), air);
        intro->set_listener(
            [](void* context, std::size_t index) {
                auto& node = *static_cast<Node*>(context);
                if (node.messenger) node.messenger->introduced_ending(index);
            },
            this);
    }

    // The board's durable roster owner, as the group owner opens it per operation.
    struct Owner {
        persistence::GroupPairIndex index;
        roster::DurableGroupRoster roster;
        Owner(Node& n, const roster::PublicKey& admin_key, std::uint32_t minimum)
            : index(n.kv, n.key), roster(n.kv, index, g_crypto, admin_key, kGroup, n.key, minimum) {}
    };
    std::unique_ptr<Owner> owner(const roster::PublicKey& admin_key, std::uint32_t minimum, bool create) {
        auto o = std::make_unique<Owner>(*this, admin_key, minimum);
        const auto reopened = o->index.reopen();
        if (reopened == persistence::GroupPairIndexError::missing) {
            expect(o->index.initialize() == persistence::GroupPairIndexError::none, "index initialize");
        } else {
            expect(reopened == persistence::GroupPairIndexError::none, "index reopen");
        }
        if (create) {
            expect(o->roster.initialize() == roster::DurableRosterError::none, "roster initialize");
        } else {
            expect(o->roster.reopen() == roster::DurableRosterError::none, "roster reopen");
        }
        return o;
    }

    // IntroducedPairsPort
    bool local(roster::PublicKey& out) override {
        out = key;
        return true;
    }
    const roster::RosterCrypto& crypto() override { return g_crypto; }
    const roster::RosterSigner* signer() override { return refuse_signer ? nullptr : &id; }
    bool random(std::uint8_t* out, std::size_t size) override {
        randombytes_buf(out, size);
        return true;
    }
    persistence::PersistentKvBackend& rosters() override { return kv; }
    persistence::PersistentKvBackend& catalog() override { return kv; }
    persistence::PersistentKvBackend& pair_records() override { return kv; }

    // GroupMessengerPort
    bool fingerprint(const roster::PublicKey& k, roster::Fingerprint& out) override {
        return g_crypto.fingerprint(k, out);
    }
    bool pair_at(std::size_t g, std::size_t p, std::uint64_t& group, persistence::GroupQrPairKeys::Entry& out) override {
        return qr->at(g, p, group, out);
    }
    bool mark_lanes_started(std::size_t g, std::size_t p, const roster::Digest& t) override {
        return qr->mark_lanes_started(g, p, t) == persistence::GroupQrPairKeyError::none;
    }
    std::vector<TextDrop> drops;
    void text_dropped(std::uint64_t, std::uint32_t, unsigned, TextDrop reason) override { drops.push_back(reason); }
    bool owns_group(std::uint64_t group) override { return admin && group == kGroup; }
    bool view(std::uint64_t group, companion::GroupMemberView& out) override {
        roster::Roster r{};
        if (group != kGroup || roster_bytes.empty() ||
            roster::decode(roster_bytes.data(), roster_bytes.size(), r) != roster::FormatError::none)
            return false;
        out = {};
        out.admin = r.members[0].key;
        out.version = r.version;
        expect(g_crypto.digest(roster_bytes.data(), roster_bytes.size(), out.digest), "view digest");
        out.rule = r.location_rule;
        out.member_count = r.member_count;
        for (std::size_t i = 0; i < r.member_count; ++i) {
            out.members[i] = r.members[i].key;
            out.added_in[i] = r.members[i].added_in;
        }
        return true;
    }
    std::size_t signed_roster(std::uint64_t group, std::uint8_t* out, std::size_t capacity) override {
        if (!admin || group != kGroup || roster_bytes.empty() || capacity < roster_bytes.size()) return 0;
        std::copy(roster_bytes.begin(), roster_bytes.end(), out);
        return roster_bytes.size();
    }
    bool offer_roster(std::uint64_t, const roster::PublicKey&, const std::uint8_t*, std::size_t) override {
        return true;  // rosters are placed directly in these tests
    }
    persistence::PersistentKvBackend& lane_storage() override { return kv; }
    persistence::PersistentKvBackend& number_storage() override { return kv; }
    persistence::PersistentKvBackend& receive_storage() override { return kv; }
    bool introduced_at(std::size_t index, bool lanes, Introducer::Link& out) override {
        return intro->link(index, out, lanes);
    }
    void introduced_opened(std::size_t index, const roster::Digest& transaction) override {
        intro->link_opened(index, transaction);
    }
    bool sharing{false};
    bool sharing_known{true};  // I-537: false while the kept choices cannot be read
    location::v1::Share position(std::uint64_t group, std::uint64_t) override {
        companion::GroupMemberView held{};
        if (!sharing_known) return {false, std::nullopt, location::v1::Source::none, false};
        if (!sharing || !view(group, held)) return {};
        location::v1::Frame frame{};
        frame.scope.kind = location::v1::ScopeKind::group;
        frame.scope.id = group;
        frame.scope.roster_version = held.version;
        frame.scope.roster_digest = held.digest;
        frame.event = location::v1::Event::position;
        frame.position = {100000, 200000};
        frame.fix_age_ms = 1500;
        return {true, frame, location::v1::Source::board};
    }
    std::int64_t ticks{0};
    std::int64_t clock_us() override { return ++ticks; }
#if OPENTRAIL_SERVER_DIRECT
    bool direct_parts(DirectParts& out) override {
        out = {&kv, &kv, &kv, admin};
        return true;
    }
    bool direct_random(std::uint8_t* out, std::size_t size) override { return random(out, size); }
#endif
};

struct Group {
    Node& a;
    std::vector<Node*> members;
    roster::Roster current{};
    std::vector<std::uint8_t> bytes;

    explicit Group(Node& admin, roster::LocationRule rule = roster::LocationRule::off) : a(admin) {
        a.admin = true;
        expect(roster::create_first(kGroup, a.key, "Admin", rule, current), "first roster");
        expect(roster::sign(current, a.id), "sign first");
        bytes = encoded(current);
        a.roster_bytes = bytes;
    }

    void publish(const roster::Roster& next) {
        current = next;
        bytes = encoded(current);
        a.roster_bytes = bytes;
        // As on the board: the group owner's roster_stored looks again at once
        // (I-418: the 60 s view period is only a safety net).
        a.intro->invalidate();
        a.messenger->invalidate();
        for (auto* m : members) deliver(*m);
    }
    void deliver(Node& m) {
        auto o = m.owner(a.key, 2, false);
        const auto result = o->roster.offer(bytes.data(), bytes.size());
        expect(result.error == roster::DurableRosterError::none, "member stores the roster");
        m.roster_bytes = bytes;
        m.intro->invalidate();
        m.messenger->invalidate();
    }
    // Admin adds a member: roster N+1, the QR pair between them, delivery.
    void add(Node& m, std::string_view alias) {
        roster::Roster next{};
        expect(roster::add_member(current, g_crypto, m.key, alias, next), "add member");
        expect(roster::sign(next, a.id), "sign successor");
        // The joiner's member slot, as the group owner makes it (minimum version 2).
        (void)m.owner(a.key, 2, true);
        members.push_back(&m);
        persistence::GroupQrPairKeys::Entry e{};
        e.epoch = 1;
        randombytes_buf(e.transaction.data(), e.transaction.size());
        persistence::GroupQrPairKeys::Key k1{}, k2{};
        randombytes_buf(k1.data(), k1.size());
        randombytes_buf(k2.data(), k2.size());
        e.peer = m.key;
        e.transmit = k1;
        e.receive = k2;
        expect(a.qr->store(kGroup, e) == persistence::GroupQrPairKeyError::none, "admin keeps the QR pair");
        e.peer = a.key;
        e.transmit = k2;
        e.receive = k1;
        expect(m.qr->store(kGroup, e) == persistence::GroupQrPairKeyError::none, "member keeps the QR pair");
        publish(next);
    }
    void remove(Node& m) {
        roster::Roster next{};
        expect(roster::remove_member(current, g_crypto, m.key, next), "remove member");
        expect(roster::sign(next, a.id), "sign removal");
        publish(next);
    }
};

// A tap on `who`'s board accepting `newer` (the group owner's durable write).
void accept(Node& who, Node& newer, const roster::PublicKey& admin_key) {
    auto o = who.owner(admin_key, 2, false);
    expect(o->roster.accept_member(newer.key) == roster::DurableRosterError::none, "tap stored");
    // The board's member_accepted handler invalidates both.
    who.intro->invalidate();
    who.messenger->invalidate();
}

struct World {
    explicit World(std::vector<Node*> list) : nodes(std::move(list)) {}
    std::vector<Node*> nodes;
    std::uint64_t now{1000};
    // Return false to drop a frame from `from` to `to`.
    std::function<bool(std::size_t from, std::size_t to, const std::vector<std::uint8_t>&)> filter;

    void step() {
        now += 100;
        for (auto* n : nodes) {
            n->intro->service(now);
            n->messenger->service(now);
        }
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            for (auto& frame : nodes[i]->air.take()) {
                // #584 review: every real frame (OTGP, pair packets) is a known
                // family at the version this firmware speaks.
                const auto air_version = opentrail::protocol::air::classify(frame.data(), frame.size());
                expect((air_version.family == opentrail::protocol::air::Family::introduced_pairs ||
                        air_version.family == opentrail::protocol::air::Family::pair_packet) && !air_version.newer(),
                       "a real air frame is a known family, not newer");
                for (std::size_t j = 0; j < nodes.size(); ++j) {
                    if (i == j || (filter && !filter(i, j, frame))) continue;
                    if (!nodes[j]->intro->on_receive(frame.data(), frame.size(), now))
                        (void)nodes[j]->messenger->on_receive(frame.data(), frame.size(), now);
                }
            }
        }
    }
    void run(unsigned steps) {
        for (unsigned i = 0; i < steps; ++i) step();
    }
    bool run_until(unsigned steps, const std::function<bool()>& done) {
        for (unsigned i = 0; i < steps; ++i) {
            step();
            if (done()) return true;
        }
        return false;
    }
};

bool is_frame(const std::vector<std::uint8_t>& f, companion::introduced_wire::Kind kind) {
    return f.size() > 6 && f[0] == 'O' && f[1] == 'T' && f[2] == 'G' && f[3] == 'P' &&
           f[5] == static_cast<std::uint8_t>(kind);
}

Messenger::SendResult say(Node& n, std::string_view text, std::uint64_t now) {
    return n.messenger->send_text(kGroup, reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), now);
}

bool inbox_has(Node& n, std::string_view text) {
    Messenger::Inbound in{};
    std::uint32_t after = 0;
    while (n.messenger->next_inbound(after, in)) {
        if (std::string_view(reinterpret_cast<const char*>(in.text.data()), in.size) == text) return true;
        after = in.serial;
    }
    return false;
}

bool connected(Node& x, Node& y) {
    return x.intro->state(kGroup, y.key) == State::connected && y.intro->state(kGroup, x.key) == State::connected;
}

struct Three {
    Node a{1}, b{2}, c{3};
    Group group;
    World world{std::vector<Node*>{&a, &b, &c}};
    explicit Three(roster::LocationRule rule = roster::LocationRule::off) : group(a, rule) {
        group.add(b, "Bea");
        group.add(c, "Cal");
    }
};

// C joined after B, so C starts and B answers. D-375 (2026-12-22): no tap
// on either board; the admin-signed roster is the consent.
void test_consent_then_handshake() {
    Three t;
    // B and C out of range of each other at first (the admin hears both).
    const auto apart = [](std::size_t from, std::size_t to, const std::vector<std::uint8_t>&) {
        return !((from == 1 && to == 2) || (from == 2 && to == 1));
    };
    t.world.filter = apart;
    t.world.run(30);
    expect(t.b.intro->state(kGroup, t.c.key) != State::needs_your_ok, "B never asks its person about C");
    expect(t.c.intro->state(kGroup, t.b.key) == State::connecting ||
               t.c.intro->state(kGroup, t.b.key) == State::waiting,
           "C waits for B");
    expect(t.a.intro->state(kGroup, t.b.key) == State::none, "the admin has no introduced pairs");
    // B accepted the newer member by itself, durably.
    {
        auto o = t.b.owner(t.a.key, 2, false);
        expect(o->roster.accepted(t.c.key), "B's roster store holds C as accepted, with no tap");
    }
    t.world.run(300);
    expect(t.c.intro->counters().starts >= 1, "C started the introduce");
    expect(!connected(t.b, t.c), "no pair while out of range");
    // Before the pair: C's text reaches the admin only.
    const auto early = say(t.c, "before the pair", t.world.now);
    expect(early.status == Messenger::Status::ok && early.recipients == 1 && early.no_pair == 1,
           "C's text goes to the admin only, one member has no pair yet");
    t.world.run(100);
    expect(inbox_has(t.a, "before the pair") && !inbox_has(t.b, "before the pair"), "admin only");

    // In range: they pair by themselves.
    t.world.filter = nullptr;
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "B and C pair with no tap");
    expect(t.b.intro->counters().replies >= 1 && t.c.intro->counters().confirms >= 1 &&
               t.c.intro->counters().activations >= 1,
           "start, reply, confirm and activation all ran");
    Introducer::Link bl{}, cl{};
    expect(t.b.intro->link(0, bl) || t.b.intro->link(1, bl) || t.b.intro->link(2, bl) || t.b.intro->link(3, bl),
           "B holds the link");
    expect(t.c.intro->link(0, cl) || t.c.intro->link(1, cl) || t.c.intro->link(2, cl) || t.c.intro->link(3, cl),
           "C holds the link");
    expect(bl.epoch == 1 && cl.epoch == 1 && bl.transaction == cl.transaction, "same binding, epoch 1");
    expect(bl.transmit == cl.receive && bl.receive == cl.transmit && bl.transmit != bl.receive,
           "matching keys, one per direction");
    expect(cl.local_is_initiator && !bl.local_is_initiator, "C initiated (the newer member)");
    std::fprintf(stderr, "  consent then handshake: ok\n");
}

// Group texts reach every member once the pairs exist.
void test_fan_out() {
    Three t;
    accept(t.b, t.c, t.a.key);
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired");
    t.world.run(30);  // the messengers see the new link
    const auto from_c = say(t.c, "hello from C", t.world.now);
    expect(from_c.status == Messenger::Status::ok && from_c.recipients == 2 && from_c.no_pair == 0,
           "C's text goes to the admin and B, nobody without a pair");
    const auto from_b = say(t.b, "hello from B", t.world.now);
    expect(from_b.recipients == 2 && from_b.no_pair == 0, "B's text goes to two");
    const auto from_a = say(t.a, "hello from A", t.world.now);
    expect(from_a.recipients == 2, "the admin's text goes to two");
    t.world.run(300);
    expect(inbox_has(t.a, "hello from C") && inbox_has(t.b, "hello from C"), "C's text reached A and B");
    expect(inbox_has(t.a, "hello from B") && inbox_has(t.c, "hello from B"), "B's text reached A and C");
    expect(inbox_has(t.b, "hello from A") && inbox_has(t.c, "hello from A"), "A's text reached B and C");
    const auto d = t.c.messenger->delivery(kGroup, from_c.number);
    expect(d && d->delivered == 2 && d->total == 2 && d->failed == 0, "delivered to 2 of 2");
    expect(t.b.messenger->paired(kGroup, t.c.key) && t.c.messenger->paired(kGroup, t.b.key), "messenger pairs");
    std::fprintf(stderr, "  fan-out to every member: ok\n");
}

// A board that is not on the signed roster gets no answer.
void test_stranger_refused() {
    Three t;
    accept(t.b, t.c, t.a.key);
    // D holds a roster for the same group ID, signed by another admin (E),
    // that names B and D, and runs the handshake against B.
    Node d(9);
    {
        // D pretends to be a member of a group whose admin is someone else (E):
        // it holds a roster that B never accepted.
        Node e(10);
        roster::Roster e1{}, e2{}, e3{};
        expect(roster::create_first(kGroup, e.key, "E", roster::LocationRule::off, e1) && roster::sign(e1, e.id), "e1");
        expect(roster::add_member(e1, g_crypto, t.b.key, "Bea", e2) && roster::sign(e2, e.id), "e2");
        expect(roster::add_member(e2, g_crypto, d.key, "Dee", e3) && roster::sign(e3, e.id), "e3");
        auto o = d.owner(e.key, 2, true);
        const auto bytes = encoded(e3);
        expect(o->roster.offer(bytes.data(), bytes.size()).error == roster::DurableRosterError::none, "D holds E's");
        d.roster_bytes = bytes;
        d.intro->invalidate();
    }
    World w{std::vector<Node*>{&t.b, &d}};
    const auto refused_before = t.b.intro->counters().refused;
    w.run(800);
    expect(d.intro->counters().starts >= 1, "D tried");
    expect(t.b.intro->counters().replies == 0, "B never answered D");
    expect(t.b.intro->counters().refused > refused_before, "B counted D's starts as refused");
    expect(t.b.intro->state(kGroup, d.key) == State::none, "D is no member of B's group");

    // A start from C with one byte changed is refused too.
    World w2{std::vector<Node*>{&t.b, &t.c}};
    w2.filter = [](std::size_t, std::size_t, const std::vector<std::uint8_t>& f) {
        return !is_frame(f, companion::introduced_wire::Kind::start);
    };
    w2.run(40);
    std::vector<std::uint8_t> start;
    for (unsigned i = 0; i < 1000 && start.empty(); ++i) {
        w2.now += 100;
        t.c.intro->service(w2.now);
        for (auto& f : t.c.air.take())
            if (is_frame(f, companion::introduced_wire::Kind::start)) start = f;
    }
    expect(!start.empty(), "captured C's start");
    auto bad = start;
    bad[bad.size() - 1] ^= 0x01;  // signature
    const auto replies = t.b.intro->counters().replies;
    expect(t.b.intro->on_receive(bad.data(), bad.size(), w2.now), "taken as an introduced frame");
    t.b.intro->service(w2.now);
    expect(t.b.intro->counters().replies == replies && t.b.air.take().empty(), "tampered start: no reply");
    auto other = start;
    other[60] ^= 0x01;  // roster digest
    expect(t.b.intro->on_receive(other.data(), other.size(), w2.now), "taken");
    t.b.intro->service(w2.now);
    expect(t.b.intro->counters().replies == replies && t.b.air.take().empty(), "changed roster digest: no reply");
    std::fprintf(stderr, "  strangers and tampering refused: ok\n");
}

Introducer::Link link_of(Node& n) {
    for (std::size_t i = 0; i < Introducer::kLinks; ++i) {
        Introducer::Link l{};
        if (n.intro->link(i, l)) return l;
    }
    return {};
}

// D-059: after a restart the pair rekeys by itself (no tap), epoch + 1.
void test_rekey_after_restart() {
    Three t;
    accept(t.b, t.c, t.a.key);
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired");
    const auto first = link_of(t.b);
    expect(first.epoch == 1, "epoch 1");

    t.c.boot();  // C restarts: its keys are gone, its history is kept
    t.c.roster_bytes = t.group.bytes;
    expect(t.c.intro->state(kGroup, t.b.key) != State::connected, "no keys after the restart");
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "rekeyed after C's restart");
    const auto second = link_of(t.b);
    expect(second.epoch == 2 && second.transaction != first.transaction && second.transmit != first.transmit,
           "a new binding at epoch 2 with new keys");
    t.world.run(30);
    const auto sent = say(t.c, "after restart", t.world.now);
    expect(sent.recipients == 2, "texts go to both again");
    t.world.run(300);
    expect(inbox_has(t.b, "after restart"), "B shows C's text after the rekey");

    // Both restart at once: they still reach a fresh epoch.
    t.b.boot();
    t.c.boot();
    t.b.roster_bytes = t.c.roster_bytes = t.group.bytes;
    expect(t.world.run_until(2500, [&] { return connected(t.b, t.c); }), "rekeyed after both restarted");
    expect(link_of(t.c).epoch >= 3, "epoch moved on again");
    expect(t.b.id.signatures > 0, "signed with the board identity");
    std::fprintf(stderr, "  rekey after restart: ok\n");
}

// I-518: B's text waits for C; C's board restarts, so their pair goes away and
// is made again. The text still reaches C. A member removed from the group ends
// the wait, with the reason.
void test_waiting_text_outlives_a_rekey() {
    Three t;
    accept(t.b, t.c, t.a.key);
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired");
    t.world.run(100);
    const auto away = [](std::size_t from, std::size_t to, const std::vector<std::uint8_t>&) {
        return from != 2 && to != 2;  // C out of range
    };
    t.world.filter = away;
    const auto sent = say(t.b, "walk test 1", t.world.now);
    expect(sent.recipients == 2, "goes to the admin and C");
    t.world.run(600);
    auto d = t.b.messenger->delivery(kGroup, sent.number);
    expect(d && d->delivered == 1 && d->failed == 0, "the admin has it, C is waited for");
    const auto first = link_of(t.b);
    t.c.boot();
    t.c.roster_bytes = t.group.bytes;
    t.world.filter = nullptr;
    expect(t.world.run_until(3000, [&] { return connected(t.b, t.c) && link_of(t.b).epoch > first.epoch; }),
           "rekeyed after C's restart");
    t.world.run(600);
    d = t.b.messenger->delivery(kGroup, sent.number);
    expect(inbox_has(t.c, "walk test 1") && d && d->delivered == 2 && d->failed == 0, "C gets the text after all");
    expect(t.b.drops.empty(), "nothing dropped");

    t.world.filter = away;
    const auto last = say(t.b, "too late", t.world.now);
    t.world.run(600);
    t.group.members.pop_back();
    t.group.remove(t.c);
    t.world.run(50);
    d = t.b.messenger->delivery(kGroup, last.number);
    expect(d && d->delivered == 1 && d->failed == 1 &&
               t.b.drops == std::vector{companion::GroupMessengerPort::TextDrop::left_group},
           "a removed member is waited for no longer");
    std::fprintf(stderr, "  a waiting text outlives a rekey: ok\n");
}

// A lost confirm and a lost activation tag are repeated, never resumed wrongly.
void test_lost_messages() {
    Three t;
    accept(t.b, t.c, t.a.key);
    unsigned dropped_confirms = 0, dropped_tags = 0;
    t.world.filter = [&](std::size_t, std::size_t, const std::vector<std::uint8_t>& f) {
        if (is_frame(f, companion::introduced_wire::Kind::confirm) && dropped_confirms < 1) {
            ++dropped_confirms;
            return false;
        }
        if (is_frame(f, companion::introduced_wire::Kind::activated) && dropped_tags < 2) {
            ++dropped_tags;
            return false;
        }
        return true;
    };
    expect(t.world.run_until(2500, [&] { return connected(t.b, t.c); }), "paired despite losses");
    expect(dropped_confirms == 1 && dropped_tags == 2, "the losses happened");
    expect(link_of(t.b).transaction == link_of(t.c).transaction, "both hold the same binding");

    // Every tag lost: the initiator gives up after 60 s and rekeys; nothing
    // is resumed, and both end on the same fresh binding.
    t.c.boot();
    t.c.roster_bytes = t.group.bytes;
    unsigned lost = 0;
    t.world.filter = [&](std::size_t, std::size_t, const std::vector<std::uint8_t>& f) {
        if (is_frame(f, companion::introduced_wire::Kind::activated) && lost < 15) {
            ++lost;
            return false;
        }
        return true;
    };
    expect(t.world.run_until(4000, [&] { return connected(t.b, t.c); }), "paired after the initiator gave up");
    expect(link_of(t.b).transaction == link_of(t.c).transaction, "same binding after recovery");
    std::fprintf(stderr, "  lost confirm and tag: ok\n");
}

// The admin removes C: B's pair with C ends, B's texts no longer go to C.
void test_removal_ends_pair() {
    Three t;
    accept(t.b, t.c, t.a.key);
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired");
    t.world.run(30);
    t.group.members.pop_back();  // C no longer receives rosters
    t.group.remove(t.c);
    t.world.run(30);
    expect(t.b.intro->state(kGroup, t.c.key) == State::none, "B ended the pair with the removed member");
    Introducer::Link l{};
    bool any = false;
    for (std::size_t i = 0; i < Introducer::kLinks; ++i) any = any || t.b.intro->link(i, l);
    expect(!any, "B holds no introduced link");
    const auto sent = say(t.b, "after removal", t.world.now);
    expect(sent.recipients == 1 && sent.no_pair == 0, "B's text goes to the admin only");
    std::fprintf(stderr, "  removal ends the pair: ok\n");
}

// A third member joins later: the existing pair stays; the new member pairs
// with both, with no tap (D-375).
void test_new_member_keeps_existing_pair() {
    Three t;
    Node d(4);
    t.world.nodes.push_back(&d);
    accept(t.b, t.c, t.a.key);
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "B and C paired");
    const auto before = link_of(t.b);
    t.group.add(d, "Dee");
    t.world.run(50);
    expect(link_of(t.b).transaction == before.transaction, "the B-C binding survives the new roster");
    expect(t.b.intro->state(kGroup, d.key) != State::needs_your_ok &&
               t.c.intro->state(kGroup, d.key) != State::needs_your_ok,
           "neither B nor C asks its person about D");
    expect(t.world.run_until(1500, [&] { return connected(t.b, d); }), "B and D pair with no tap");
    expect(t.world.run_until(1500, [&] { return connected(t.c, d); }), "C and D pair with no tap");
    t.world.run(30);
    const auto sent = say(d, "hi all", t.world.now);
    expect(sent.recipients == 3 && sent.no_pair == 0, "D's text goes to all three");
    t.world.run(300);
    expect(inbox_has(t.a, "hi all") && inbox_has(t.b, "hi all") && inbox_has(t.c, "hi all"), "all three show it");
    std::fprintf(stderr, "  new member, existing pair kept: ok\n");
}

// Without the board identity (first pairing holds it) nothing is signed or sent.
void test_no_identity_no_handshake() {
    Three t;
    accept(t.b, t.c, t.a.key);
    t.c.refuse_signer = true;
    t.world.run(600);
    expect(t.c.intro->counters().starts == 0 && !connected(t.b, t.c), "no start without the identity");
    t.c.refuse_signer = false;
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired once the identity is back");
    std::fprintf(stderr, "  identity held elsewhere: ok\n");
}


// I-159 review: unanswered starts back off (20 s, 40 s, ... up to 10 min
// between rounds); a tap or roster change, or any frame heard from that
// member, brings the gap back to 20 s. The radio is free during the waits.
void test_start_backoff() {
    Three t;
    using companion::introduced_wire::Kind;
    // B is out of C's range: C's starts go unanswered. Record when each starts.
    t.world.filter = [](std::size_t from, std::size_t to, const std::vector<std::uint8_t>&) {
        return !((from == 1 && to == 2) || (from == 2 && to == 1));
    };
    std::vector<std::uint64_t> at;
    std::uint32_t seen = 0;
    bool idle_in_gap = false;
    for (unsigned i = 0; i < 12000 && at.size() < 6; ++i) {
        t.world.step();
        const auto starts = t.c.intro->counters().starts;
        if (starts != seen) {
            seen = starts;
            at.push_back(t.world.now);
        }
        // Between rounds nothing waits to be sent: the beacon is not held back.
        if (at.size() >= 1 && t.world.now > at.back() + roster::kPairLifetimeMs + 1000 && !t.c.intro->has_work())
            idle_in_gap = true;
    }
    expect(at.size() == 6, "six unanswered starts");
    const std::uint64_t life = roster::kPairLifetimeMs;
    const std::uint64_t gaps[] = {20000, 40000, 80000, 160000, 320000};
    for (std::size_t i = 0; i + 1 < at.size(); ++i) {
        const auto gap = at[i + 1] - at[i] - life;
        expect(gap >= gaps[i] && gap <= gaps[i] + 200, "each unanswered round doubles the gap");
    }
    expect(t.c.intro->start_gap(0) == Introducer::kMaximumStartGapMs, "the gap stops at 10 minutes");
    expect(idle_in_gap, "no work reported while only waiting");

    // A tap or stored roster on C (invalidate) brings the gap back to 20 s.
    t.c.intro->invalidate();
    t.world.step();
    expect(t.c.intro->start_gap(0) == Introducer::kStartGapMs, "invalidate resets the gap");

    // Let it grow again, then any frame heard from B resets it too.
    while (t.c.intro->start_gap(0) == Introducer::kStartGapMs) t.world.step();
    expect(t.c.intro->start_gap(0) > Introducer::kStartGapMs, "grew again");
    roster::Fingerprint fb{}, fc{};
    expect(g_crypto.fingerprint(t.b.key, fb) && g_crypto.fingerprint(t.c.key, fc), "fingerprints");
    std::vector<std::uint8_t> frame(companion::introduced_wire::kActivatedBytes, 0);
    std::copy(companion::introduced_wire::kMagic.begin(), companion::introduced_wire::kMagic.end(), frame.begin());
    frame[4] = companion::introduced_wire::kVersion;
    frame[5] = static_cast<std::uint8_t>(Kind::activated);
    for (int i = 0; i < 8; ++i) frame[6 + i] = static_cast<std::uint8_t>(kGroup >> (8 * (7 - i)));
    std::copy_n(fb.begin(), 8, frame.begin() + 14);
    std::copy_n(fc.begin(), 8, frame.begin() + 22);
    expect(t.c.intro->on_receive(frame.data(), frame.size(), t.world.now), "C takes B's frame");
    expect(t.c.intro->start_gap(0) == Introducer::kStartGapMs, "a frame heard from B resets the gap");

    // And once B is in range, the next start within the short gap pairs them.
    t.world.filter = nullptr;
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired once in range");
    std::fprintf(stderr, "  start backoff and reset: ok\n");
}

// Every handshake frame replayed after the commit changes nothing: the same
// binding stays, nothing commits again, and the text still flows.
void test_replay_after_commit() {
    Three t;
    accept(t.b, t.c, t.a.key);
    std::vector<std::pair<std::size_t, std::vector<std::uint8_t>>> heard;  // (receiver, frame)
    t.world.filter = [&](std::size_t, std::size_t to, const std::vector<std::uint8_t>& f) {
        if (f.size() > 4 && f[0] == 'O' && f[1] == 'T' && f[2] == 'G' && f[3] == 'P') heard.emplace_back(to, f);
        return true;
    };
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired");
    t.world.filter = nullptr;
    const auto bl = link_of(t.b), cl = link_of(t.c);
    const auto b_commits = t.b.intro->counters().committed, c_commits = t.c.intro->counters().committed;
    using companion::introduced_wire::Kind;
    bool kinds[5] = {};
    for (const auto& h : heard) kinds[h.second[5] & 7] = true;
    expect(kinds[1] && kinds[2] && kinds[3] && kinds[4], "start, reply, confirm and tag captured");
    auto replay = [&] {
        for (const auto& [to, f] : heard) (void)t.world.nodes[to]->intro->on_receive(f.data(), f.size(), t.world.now);
        t.world.run(50);
    };
    replay();  // at once
    t.world.run(700);
    replay();  // after the 60-second lifetime
    expect(connected(t.b, t.c), "still connected");
    expect(link_of(t.b).transaction == bl.transaction && link_of(t.c).transaction == cl.transaction,
           "the same binding");
    expect(t.b.intro->counters().committed == b_commits && t.c.intro->counters().committed == c_commits,
           "nothing committed again");
    t.world.run(30);
    const auto sent = say(t.c, "after replay", t.world.now);
    expect(sent.recipients == 2, "texts go to both");
    t.world.run(300);
    expect(inbox_has(t.b, "after replay"), "B shows it");
    std::fprintf(stderr, "  replay after commit refused: ok\n");
}

// ---- I-524: an introduced pair's full flash checks ----

std::uint64_t alias(const roster::PublicKey& key) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) value = (value << 8) | key[i];
    return value;
}

// Runs until `from` puts a pair packet of `type` (1 DATA, 2 ACK) for `to` on the
// air, and returns it. `to` hears none of `from`'s frames meanwhile.
std::vector<std::uint8_t> hold_back(World& w, std::size_t from, std::size_t to, std::uint8_t type) {
    std::vector<std::uint8_t> held;
    w.filter = [&](std::size_t f, std::size_t t, const std::vector<std::uint8_t>& frame) {
        if (f != from || t != to) return true;
        std::uint64_t recipient = 0;
        for (unsigned i = 0; frame.size() > 30 && i < 8; ++i) recipient = (recipient << 8) | frame[22 + i];
        if (held.empty() && frame.size() > 30 && frame[2] == 1 && frame[3] == type &&
            recipient == alias(w.nodes[to]->key))
            held = frame;
        return false;
    };
    expect(w.run_until(400, [&] { return !held.empty(); }), "the frame goes out");
    w.filter = nullptr;
    return held;
}

// One full check reads the pair record once, so its reads count the checks.
unsigned checks(const Node& n) {
    const auto found = n.kv.reads.find("ot_group_ipr");
    return found == n.kv.reads.end() ? 0 : found->second;
}

std::map<std::string, std::vector<std::uint8_t>> lanes_of(const Node& n) {
    std::map<std::string, std::vector<std::uint8_t>> out;
    for (const auto& [name, bytes] : n.kv.committed)
        if (name.rfind("ot_group_ipl/", 0) == 0) out[name] = bytes;
    return out;
}

void connect_and_settle(Three& t) {
    expect(t.world.run_until(1500, [&] { return connected(t.b, t.c); }), "paired");
    t.world.run(30);
    expect(say(t.c, "first", t.world.now).recipients == 2, "C's text goes to both");
    t.world.run(200);
    expect(inbox_has(t.b, "first"), "B has it");
}

void test_full_checks_per_frame() {
    Three t;
    connect_and_settle(t);
    // B's link is closed and its pair stays, as when another link took its place.
    // A new messenger would open it for its "stopped" after a start (I-537).
    t.b.sharing_known = false;
    t.b.messenger = std::make_unique<Messenger>(static_cast<companion::GroupMessengerPort&>(t.b), t.b.air);
    Messenger::FrameTimes times{};
    const auto receive = [&](std::string_view text) {
        expect(say(t.c, text, t.world.now).recipients == 2, "C sends");
        const auto frame = hold_back(t.world, 2, 1, 1);
        const auto before = checks(t.b);
        expect(t.b.messenger->on_receive(frame.data(), frame.size(), t.world.now), "B takes the frame");
        const auto used = checks(t.b) - before;
        times = t.b.messenger->frame_times();
        expect(inbox_has(t.b, text), "B has the text");
        t.world.run(200);
        return used;
    };
    const auto opening = receive("on a closed link");
    expect(times.lanes > 0 && times.opening.counters > 0 && times.opening.floors > 0 && times.receive > times.admit &&
               times.admit > 0,
           "the opening is timed step by step");
    const auto normal = receive("on an open link");
    std::fprintf(stderr, "  full checks: first frame %u, normal frame %u\n", opening, normal);
    expect(opening == 4, "first frame: the opening, two counters, one floor");
    expect(normal == 1, "normal frame: one floor");
    expect(times.lanes == 0 && times.opening.counters == 0 && times.receive > 0, "a normal frame opens nothing");
}

// The group owner writes a roster without C to B's flash. Nothing in memory
// has looked yet, and B's link with C is open.
void test_removed_member_with_link_open() {
    enum class Kind { text, position, ack };
    for (const auto kind : {Kind::text, Kind::position, Kind::ack}) {
        for (const bool view_told : {true, false}) {
            Three t(roster::LocationRule::preferred);
            connect_and_settle(t);
            std::uint32_t asked = 0;
            if (kind == Kind::text) (void)say(t.c, "after removal", t.world.now);
            if (kind == Kind::position) t.c.sharing = true;
            if (kind == Kind::ack) asked = say(t.b, "B asks", t.world.now).number;
            const auto frame = hold_back(t.world, 2, 1, kind == Kind::ack ? 2 : 1);

            roster::Roster next{};
            expect(roster::remove_member(t.group.current, g_crypto, t.c.key, next) && roster::sign(next, t.a.id),
                   "removal signed");
            const auto bytes = encoded(next);
            expect(t.b.owner(t.a.key, 2, false)->roster.offer(bytes.data(), bytes.size()).error ==
                       roster::DurableRosterError::none, "another owner stores it");
            if (view_told) {
                t.b.roster_bytes = bytes;
                t.b.messenger->invalidate();
            }
            (void)t.b.air.take();
            const auto lanes = lanes_of(t.b);
            const auto before = t.b.messenger->counters();
            const auto delivered = kind == Kind::ack ? t.b.messenger->delivery(kGroup, asked)->delivered : 0;
            (void)t.b.messenger->on_receive(frame.data(), frame.size(), t.world.now);
            const auto after = t.b.messenger->counters();
            expect(after.received == before.received && after.positions_received == before.positions_received &&
                       t.b.messenger->pin_count(kGroup, t.world.now) == 0,
                   "nothing is delivered from the removed member");
            expect(after.links_opened == before.links_opened, "no link opens for it");
            expect(lanes_of(t.b) == lanes, "no counter reserved and no floor written");
            t.b.messenger->service(t.world.now + 100);
            for (const auto& out : t.b.air.take())
                expect(out[3] != 2, "no ACK goes out");
            if (kind == Kind::ack)
                expect(t.b.messenger->delivery(kGroup, asked)->delivered == delivered, "its ACK does not count");
            // A text is kept at admission, before its floor is written. The group
            // owner tells the messenger of a new roster at once, and the text is
            // then refused there. Without that the lanes only withhold its ACK.
            if (kind == Kind::text && view_told)
                expect(!inbox_has(t.b, "after removal"), "its text is refused");
        }
    }
    std::fprintf(stderr, "  removed member, link still open: ok\n");
}

}  // namespace

#if OPENTRAIL_SERVER_DIRECT
// SERVER_DIRECT_MESSAGES_V1.md, row 2: a private text, a notice and an answer
// count only on the QR pair with the administrator. C changes its firmware and
// sends them to B over their own pair, with the right tag.
void test_direct_kinds_refused_between_members() {
    namespace wire = delivery::server_direct;
    Three t;
    connect_and_settle(t);
    expect(t.a.messenger->direct(t.world.now)->set_server(true) && t.b.messenger->direct(t.world.now)->set_app(true),
           "on");
    t.world.run(1800);
    const auto chat = t.b.messenger->direct_with(kGroup, nullptr);
    const auto before = chat ? t.b.messenger->direct(t.world.now)->info(*chat) : std::nullopt;
    expect(before && before->server && before->on, "B heard the server's notice from A");

    t.c.messenger->reset();
    std::optional<std::size_t> index;
    Introducer::Link link{};
    for (std::size_t i = 0; i < Introducer::kLinks && !index; ++i)
        if (t.c.intro->link(i, link, true) && link.peer == t.b.key) index = i;
    expect(index.has_value(), "C's pair with B");
    companion::GroupPairChannel::Keys keys{};
    keys.local = t.c.key;
    keys.peer = t.b.key;
    keys.group = kGroup;
    keys.epoch = link.epoch;
    keys.transaction = link.transaction;
    keys.transmit = link.transmit;
    keys.receive = link.receive;
    keys.local_is_admin = link.local_is_initiator;
    keys.introduced = true;
    const auto send = [&](std::uint32_t id, const std::uint8_t* plain, std::size_t size) {
        // A frame that stays unanswered ends its link: a new one each time.
        expect(t.c.intro->link(*index, link, true), "C's lanes");
        companion::GroupPairChannel channel(keys, link.lanes, t.c.air, [](void*, protocol::v1::View) { return true; },
                                            nullptr);
        expect(channel.open(), "C's own link");
        (void)t.c.air.take();
        t.world.now += 60000;
        expect(size != 0 && channel.send(id, {plain, size}, t.world.now), "C sends");
        channel.service(t.world.now);
        for (auto& frame : t.c.air.take())
            (void)t.b.messenger->on_receive(frame.data(), frame.size(), t.world.now);
        t.b.messenger->service(t.world.now);
        bool confirmed = false;
        for (auto& frame : t.b.air.take())
            confirmed = channel.receive({frame.data(), frame.size()}, t.world.now) ==
                            companion::GroupPairChannel::Received::acknowledged || confirmed;
        (void)t.c.air.take();
        return confirmed;
    };
    std::array<std::uint8_t, wire::kMostPlaintext> plain{};
    const std::uint8_t words[] = {'f', 'a', 'k', 'e'};
    // The link itself works: a question about a text is taken and confirmed.
    const std::uint8_t want[] = {companion::group_member_wire::kWant, 0, 0, 0, 9};
    expect(send(101, want, sizeof want), "an ordinary frame from C is confirmed");
    const auto text = wire::encode(wire::Text{before->tag, 1, words, 4}, plain.data(), plain.size());
    expect(!send(102, plain.data(), text), "a private text from C is not");
    const auto notice = wire::encode(wire::Notice{true, false, false, before->tag + 1}, plain.data(), plain.size());
    expect(!send(103, plain.data(), notice), "nor a notice");
    const auto answer = wire::encode(wire::Answer{wire::AnswerState::off, false, before->tag}, plain.data(), plain.size());
    expect(send(105, want, sizeof want), "an ordinary one still is");
    expect(!send(104, plain.data(), answer), "nor an answer");
    const auto after = t.b.messenger->direct(t.world.now)->info(*chat);
    expect(after && after->on && after->tag == before->tag &&
               t.b.messenger->direct(t.world.now)->next_received(0) == nullptr, "B's chat with the server is unchanged");
    std::fprintf(stderr, "  direct kinds refused between members: ok\n");
}
#endif

int main() {
    test_consent_then_handshake();
    test_fan_out();
    test_stranger_refused();
    test_rekey_after_restart();
    test_waiting_text_outlives_a_rekey();
    test_lost_messages();
    test_removal_ends_pair();
    test_new_member_keeps_existing_pair();
    test_no_identity_no_handshake();
    test_start_backoff();
    test_replay_after_commit();
    test_removed_member_with_link_open();
    test_full_checks_per_frame();
#if OPENTRAIL_SERVER_DIRECT
    test_direct_kinds_refused_between_members();
    std::printf("PASS 1 direct message group over introduced pairs\n");
#endif
    std::printf("PASS 13 I-159 introduced pair groups\n");
    return 0;
}
