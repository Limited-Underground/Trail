// Groups nearby and request to join (docs/security/GROUPS_NEARBY_V1.md): two
// simulated boards that exchange real encoded frames, a third that attacks,
// and the existing group join run with the invite an approval sends. Real
// pinned libsodium; vectors from an independent implementation.
#include "opentrail/group_nearby.hpp"
#include "opentrail/group_qr_join_conversation.hpp"

#include <sodium/crypto_core_ed25519.h>
#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace opentrail::companion::discovery;
namespace w = opentrail::protocol::discovery;
namespace r = opentrail::identity::roster;
namespace sec = opentrail::security;
using opentrail::security_evaluation::GroupQrJoinConversation;
using opentrail::security_evaluation::GroupQrJoinIdentity;
using opentrail::security_evaluation::GroupQrNoiseBinding;

const char* scenario = "setup";
unsigned groups_passed = 0;
void check(bool ok, const char* expression, int line) {
    if (ok) return;
    std::cerr << "FAIL " << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

constexpr GroupId kHike = 0x1020304050607080ULL;
constexpr GroupId kCamp = 0x1020304050607081ULL;
constexpr std::string_view kHikeName = "Hike group";

struct Random final : sec::SecureRandomSource {
    std::uint64_t s;
    std::vector<std::array<std::uint8_t, 32>> keys;  // every 32-byte draw: the one-time secrets
    explicit Random(std::uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ULL + 7) {}
    sec::EntropyState state() const override { return sec::EntropyState::ready; }
    sec::RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        for (std::size_t i = 0; i < size; ++i) {
            s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
            out[i] = static_cast<std::uint8_t>((s * 0x2545f4914f6cdd1dULL) >> 56);
        }
        if (size == 32) { keys.emplace_back(); std::copy_n(out, 32, keys.back().begin()); }
        return {sec::RandomFillError::none, size};
    }
};

struct Crypto final : r::RosterCrypto {
    bool verify(const r::Signature& sig, const std::uint8_t* p, std::size_t n, const r::PublicKey& key) const override {
        return crypto_core_ed25519_is_valid_point(key.data()) == 1 &&
               crypto_sign_verify_detached(sig.data(), p, n, key.data()) == 0;
    }
    bool digest(const std::uint8_t* p, std::size_t n, r::Digest& out) const override {
        return crypto_hash_sha256(out.data(), p, n) == 0;
    }
    bool fingerprint(const r::PublicKey& key, r::Fingerprint& out) const override {
        if (crypto_core_ed25519_is_valid_point(key.data()) != 1) return false;
        out = key;
        return true;
    }
};
const Crypto crypto;

struct Identity final : r::RosterSigner, GroupQrJoinIdentity {
    r::PublicKey key{};
    std::array<std::uint8_t, 64> secret{};
    explicit Identity(std::uint8_t tag) {
        std::array<std::uint8_t, 32> seed{};
        for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<std::uint8_t>(tag + i * 17 + 1);
        CHECK(crypto_sign_seed_keypair(key.data(), secret.data(), seed.data()) == 0);
    }
    const r::PublicKey& public_key() const override { return key; }
    bool sign(const std::uint8_t* p, std::size_t n, r::Signature& sig) const override {
        return crypto_sign_detached(sig.data(), nullptr, p, n, secret.data()) == 0;
    }
    bool begin_noise(GroupQrNoiseBinding& binding, qr::Side side, const r::PublicKey& peer,
                     const ot_noise_xk_keypair& ephemeral, const r::Digest& scope) override {
        ot_noise_xk_keypair local{};
        const bool ok = GroupQrNoiseBinding::x25519_static(secret, local) &&
                        binding.begin(side, local, peer, ephemeral, scope);
        sodium_memzero(&local, sizeof local);
        return ok;
    }
};

struct Policy final : NearbyPolicy {
    std::vector<IdentityKey> blocks, removed;
    static bool any(const std::vector<IdentityKey>& keys, const w::ProbeId& p, const w::Salt& s, const w::Token& t) {
        return std::any_of(keys.begin(), keys.end(), [&](const IdentityKey& k) { return token_matches(k, p, s, t); });
    }
    bool blocked(const w::ProbeId& p, const w::Salt& s, const w::Token& t) override { return any(blocks, p, s, t); }
    bool blocked_key(const IdentityKey& k) override {
        return std::find(blocks.begin(), blocks.end(), k) != blocks.end();
    }
    bool removed_before(GroupId, const w::ProbeId& p, const w::Salt& s, const w::Token& t) override {
        return any(removed, p, s, t);
    }
};

// The board's invite signer, over the real store of live invites.
struct Issuer final : JoinInviteIssuer {
    const Identity& admin;
    qr::IssuedInvites store{};
    std::string label{kHikeName};
    r::LocationRule rule{r::LocationRule::required};
    ApproveStatus refuse{ApproveStatus::ok};
    unsigned issued{0}, withdrawn{0};
    qr::DescriptorBytes last{};
    std::function<void()> meanwhile;  // what the board does during the call
    explicit Issuer(const Identity& a) : admin(a) {}
    qr::Descriptor describe(GroupId group, qr::Route route) const {
        qr::Descriptor d{};
        r::Roster roster{};
        CHECK(r::create_first(group, admin.key, "Admin", rule, roster) && r::sign(roster, admin));
        d.admin = admin.key;
        d.group = group;
        d.roster_version = roster.version;
        CHECK(r::roster_digest(roster, crypto, d.roster_digest));
        d.invite_id.fill(static_cast<std::uint8_t>(0x40 + issued));
        d.rule = rule;
        const auto fit = w::fitted_name_size(reinterpret_cast<const std::uint8_t*>(label.data()), label.size(),
                                             kInviteLabelMaxBytes);
        std::copy_n(label.begin(), fit, d.label.begin());
        d.label_bytes = static_cast<std::uint8_t>(fit);
        d.route = route;
        return d;
    }
    ApproveStatus issue(GroupId group, const qr::ApprovedJoiner& joiner, std::uint64_t now,
                        qr::DescriptorBytes& out) override {
        if (refuse != ApproveStatus::ok) return refuse;
        ++issued;
        if (!store.issue(describe(group, qr::Route::approved), {now, now}, now, crypto, admin, out, &joiner))
            return ApproveStatus::busy;
        last = out;
        if (meanwhile) meanwhile();
        return ApproveStatus::ok;
    }
    void withdraw(GroupId) override {
        ++withdrawn;
        (void)store.revoke(last);
    }
};

struct Admin {
    Identity id;
    Random random;
    Policy policy;
    GroupResponder responder;
    Issuer issuer;
    GroupJoinDesk desk;
    explicit Admin(std::uint8_t tag = 21)
        : id(tag), random(tag), responder(random, id.key, policy), issuer(id),
          desk(random, responder, policy, issuer) {
        CHECK(share(kHike, kHikeName));
    }
    bool share(GroupId group, std::string_view name, std::uint8_t rule = 2) {
        return desk.set_group(group, reinterpret_cast<const std::uint8_t*>(name.data()), name.size(), rule);
    }
};
struct Joiner {
    Identity id;
    Random random;
    Policy policy;
    DiscoveryProber prober;
    GroupSearch search;
    GroupJoinAsker asker;
    explicit Joiner(std::uint8_t tag = 81)
        : id(tag), random(tag), prober(random), search(prober), asker(random, id.key, policy, crypto) {}
    bool ask(const w::GroupReply& group, std::string_view name, std::uint64_t now) {
        return asker.ask(group, reinterpret_cast<const std::uint8_t*>(name.data()), name.size(), now);
    }
};

// Every frame travels encoded, as over the radio.
template <class T>
w::GroupFrame air(const T& frame) {
    w::AnswerBuffer bytes{};
    const auto size = w::encode(frame, bytes.data(), bytes.size());
    CHECK(size != 0);
    w::GroupFrame out{};
    CHECK(w::decode(bytes.data(), size, out) == w::DecodeResult::ok);
    // A V1 board does not know these types.
    w::Frame old{};
    CHECK(w::decode(bytes.data(), size, old) != w::DecodeResult::ok);
    return out;
}
std::optional<w::Request> request_of(const SentFrame& sent) {
    w::Frame f{};
    if (w::decode(sent.bytes.data(), sent.size, f) != w::DecodeResult::ok || f.type != w::FrameType::request) return {};
    return f.request;
}
std::optional<w::JoinReveal> reveal_of(const SentFrame& sent) {
    w::GroupFrame f{};
    if (w::decode(sent.bytes.data(), sent.size, f) != w::DecodeResult::ok || f.type != w::kJoinRevealType) return {};
    return f.reveal;
}

// One exchange, step by step.
w::GroupReply find(Joiner& j, Admin& a, std::uint64_t now) {
    CHECK(j.search.start());
    const auto probe = j.search.next_probe(now);
    CHECK(probe);
    const auto replies = a.responder.on_probe(*probe, now);
    CHECK(replies.count >= 1);
    for (std::size_t i = 0; i < replies.count; ++i) CHECK(j.search.on_reply(air(replies.at[i].frame).reply));
    return j.search.heard_group(0);
}
w::Request ask(Joiner& j, const w::GroupReply& group, std::uint64_t now, std::string_view name = "Eve") {
    CHECK(j.ask(group, name, now));
    SentFrame out{};
    CHECK(j.asker.next_frame(now, out));
    const auto request = request_of(out);
    CHECK(request);
    return *request;
}
w::JoinReveal reveal(Joiner& j, const w::JoinCheck& c, std::uint64_t now) {
    j.asker.on_check(air(c).check, now);
    CHECK(j.asker.status(now) == AskStatus::code_ready);
    SentFrame out{};
    CHECK(j.asker.next_frame(now, out));
    const auto frame = reveal_of(out);
    CHECK(frame);
    return *frame;
}
// Up to the admin's card; returns its number.
JoinRequestId card(Joiner& j, Admin& a, std::uint64_t now, std::string_view name = "Eve") {
    const auto request = ask(j, find(j, a, now), now, name);
    const auto c = a.desk.on_request(request, now);
    CHECK(c);
    const auto id = a.desk.on_reveal(reveal(j, *c, now), now);
    CHECK(id);
    return *id;
}
std::string code_of(const JoinCode& c) { return c.data(); }

std::vector<std::uint8_t> unhex(const std::string& s) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
    return out;
}
template <std::size_t N>
std::array<std::uint8_t, N> fixed(const std::vector<std::uint8_t>& v) {
    CHECK(v.size() == N);
    std::array<std::uint8_t, N> out{};
    std::copy(v.begin(), v.end(), out.begin());
    return out;
}
SentFrame sent(const std::vector<std::uint8_t>& v) {
    SentFrame out{};
    CHECK(v.size() <= out.bytes.size());
    out.size = static_cast<std::uint8_t>(v.size());
    std::copy(v.begin(), v.end(), out.bytes.begin());
    return out;
}
template <class T>
std::vector<std::uint8_t> bytes_of(const T& frame) {
    w::AnswerBuffer b{};
    const auto size = w::encode(frame, b.data(), b.size());
    return {b.begin(), b.begin() + size};
}

void vectors() {
    scenario = "independent vectors";
    std::ifstream file(GROUP_NEARBY_VECTORS);
    CHECK(file);
    std::map<int, std::map<std::string, std::vector<std::uint8_t>>> cases;
    for (std::string line; std::getline(file, line);) {
        if (line.empty() || line[0] == '#') continue;
        const auto a = line.find('\t'), b = line.find('\t', a + 1);
        cases[std::stoi(line.substr(0, a))][line.substr(a + 1, b - a - 1)] = unhex(line.substr(b + 1));
    }
    CHECK(cases.size() == 3);
    for (auto& [number, v] : cases) {
        (void)number;
        w::GroupFrame reply{}, check_frame{}, reveal_frame{}, answer{};
        w::Frame request{};
        CHECK(w::decode(v["reply"].data(), v["reply"].size(), reply) == w::DecodeResult::ok);
        CHECK(w::decode(v["request"].data(), v["request"].size(), request) == w::DecodeResult::ok);
        CHECK(w::decode(v["check"].data(), v["check"].size(), check_frame) == w::DecodeResult::ok);
        CHECK(w::decode(v["reveal"].data(), v["reveal"].size(), reveal_frame) == w::DecodeResult::ok);
        CHECK(w::decode(v["invite"].data(), v["invite"].size(), answer) == w::DecodeResult::ok);
        CHECK(bytes_of(reply.reply) == v["reply"] && bytes_of(request.request) == v["request"] &&
              bytes_of(check_frame.check) == v["check"] && bytes_of(reveal_frame.reveal) == v["reveal"] &&
              bytes_of(answer.answer) == v["invite"]);
        const auto probe = fixed<4>(v["probe"]);
        CHECK(group_token(fixed<32>(v["admin"]), probe, fixed<8>(v["salt"]), fixed<8>(v["hidden"])) == reply.reply.token);
        CHECK(reply_token(fixed<32>(v["joiner"]), probe, fixed<8>(v["own_salt"])) == request.request.own);
        const qr::ApprovedJoiner bound{probe, request.request.own_salt, request.request.own};
        CHECK(qr::approved_joiner_matches(bound, fixed<32>(v["joiner"]), crypto) &&
              !qr::approved_joiner_matches(bound, fixed<32>(v["admin"]), crypto));
        CHECK(join_commitment(reply.reply.token, request.request.own, request.request.own_salt, reveal_frame.reveal.key) ==
              request.request.nonce);
        CHECK(request_hash(sent(v["request"])) == check_frame.check.request_hash);
        const auto t = join_transcript(sent(v["reply"]), sent(v["request"]), sent(v["check"]), sent(v["reveal"]));
        CHECK(t == fixed<32>(v["transcript"]));
        CHECK(code_of(join_code(t)) == std::string(v["code"].begin(), v["code"].end()));
        w::JoinKey ea{}, ej{};
        CHECK(join_public_key(fixed<32>(v["sa"]), ea) && ea == check_frame.check.key);
        CHECK(join_public_key(fixed<32>(v["sj"]), ej) && ej == reveal_frame.reveal.key);
        AnswerKey ka{}, kj{};
        CHECK(join_answer_key(fixed<32>(v["sa"]), ej, t, ka) && join_answer_key(fixed<32>(v["sj"]), ea, t, kj));
        CHECK(ka == kj && ka == fixed<32>(v["key"]));
        w::JoinAnswer made{};
        CHECK(seal_answer(ka, JoinVerdict::invite, request.request.own, v["body"].data(), v["body"].size(), made) &&
              bytes_of(made) == v["invite"]);
        CHECK(seal_answer(ka, JoinVerdict::not_approved, request.request.own, nullptr, 0, made) &&
              bytes_of(made) == v["denied"]);
        std::array<std::uint8_t, w::kJoinBodyMaxBytes> body{};
        std::size_t size = 0;
        CHECK(open_answer(ka, JoinVerdict::invite, answer.answer, body, size) && size == v["body"].size() &&
              std::equal(v["body"].begin(), v["body"].end(), body.begin()));
        CHECK(!open_answer(ka, JoinVerdict::not_approved, answer.answer, body, size) && size == 0);
        auto bent = answer.answer;
        bent.joiner[0] ^= 1;  // the token is authenticated
        CHECK(!open_answer(ka, JoinVerdict::invite, bent, body, size));
    }
    CHECK(cases[2]["invite"].size() == 235 && cases[2]["request"].size() == 54);
    ++groups_passed;
}

void frames() {
    scenario = "frame rules";
    w::GroupReply g{};
    g.name.size = 1;
    g.name.bytes[0] = 'A';
    auto b = bytes_of(g);
    w::GroupFrame out{};
    const auto decode = [&](const std::vector<std::uint8_t>& v) { return w::decode(v.data(), v.size(), out); };
    CHECK(decode(b) == w::DecodeResult::ok && out.reply.mode == w::JoinMode::approved && !out.reply.accepts_devices);
    constexpr std::size_t kFlags = 3 + 4 + 8 + 10;
    for (unsigned value = 0; value < 256; ++value) {
        b[kFlags] = static_cast<std::uint8_t>(value);
        const bool good = (value & 3U) >= 2 && ((value >> 2U) & 3U) <= 2 && (value & 0xe0U) == 0;
        CHECK((decode(b) == w::DecodeResult::ok) == good);
    }
    b = bytes_of(g);
    b.push_back(0);
    CHECK(decode(b) == w::DecodeResult::bad_length);
    // Only the answer may be longer than 54 bytes.
    for (const auto type : {w::kGroupReplyType, w::kJoinCheckType, w::kJoinRevealType}) {
        std::vector<std::uint8_t> longer(60, 1);
        longer[0] = 'O'; longer[1] = 'D'; longer[2] = static_cast<std::uint8_t>(0x10U | type);
        CHECK(decode(longer) == w::DecodeResult::bad_length);
    }
    for (std::size_t size = 0; size < 260; ++size) {
        std::vector<std::uint8_t> answer(size + 3, 1);
        answer[0] = 'O'; answer[1] = 'D'; answer[2] = 0x1b;
        CHECK((decode(answer) == w::DecodeResult::ok) == (answer.size() >= 29 && answer.size() <= 235));
    }
    ++groups_passed;
}

// The board side of the existing join, as in group_qr_join_conversation_tests.
struct Port final : qr::Authority {
    const std::uint64_t& clock;
    qr::Side side;
    const qr::IssuedInvites* issuer;
    r::PublicKey joiner{}, peer{};
    std::optional<qr::Retained> durable;
    Port(const std::uint64_t& c, qr::Side s, const qr::IssuedInvites* i, const r::PublicKey& j, const r::PublicKey& p)
        : clock(c), side(s), issuer(i), joiner(j), peer(p) {}
    std::uint64_t now() const override { return clock; }
    qr::LocalInvites issued_invites() const override { return issuer != nullptr ? issuer->view() : qr::LocalInvites{}; }
    bool fresh_unclaimed(const qr::Nonce& id) const override { return !durable || durable->state.invite_id != id; }
    bool current(const qr::Descriptor& d, const r::PublicKey& j, std::uint32_t epoch) const override {
        return d.group == kHike && epoch == 7 && j == joiner;
    }
    bool approve(qr::Review, qr::Side s, const qr::Descriptor&, const r::PublicKey& p, const r::Digest&) const override {
        return s == side && p == peer;
    }
    bool verified_handshake(const r::Digest&, const r::Digest&, const r::Digest&, r::Digest&) const override {
        return false;
    }
    bool persist(const qr::Retained& value, std::uint64_t) override { durable = value; return true; }
    bool readback(const qr::Retained& value) const override {
        return durable && durable->decision.transaction == value.decision.transaction &&
               durable->decision.kind == value.decision.kind;
    }
    bool successor_readback(const std::uint8_t*, std::size_t) const override { return false; }
};
r::BootToken boot(std::uint8_t tag) {
    r::BootToken out{};
    out.fill(tag);
    return out;
}

void approve_and_join() {
    scenario = "approve and join";
    Admin a;
    Joiner j;
    std::uint64_t now = 1000;
    const auto id = card(j, a, now);
    const auto shown = a.desk.waiting(0, now);
    CHECK(shown && shown->id == id && shown->group == kHike && !shown->removed_before && shown->remaining_ms == 300000);
    CHECK(std::string(shown->name.bytes.begin(), shown->name.bytes.begin() + shown->name.size) == "Eve");
    CHECK(code_of(shown->code) == code_of(j.asker.code()) && code_of(shown->code).size() == 4);
    CHECK(!a.desk.waiting(1, now) && !a.desk.next_answer(now));
    now += 60000;
    CHECK(a.desk.approve(id, now) == ApproveStatus::ok && a.desk.approve(id, now) == ApproveStatus::not_found);
    CHECK(!a.desk.waiting(0, now));
    const auto answer = a.desk.next_answer(now);
    CHECK(answer);
    j.asker.on_answer(air(*answer).answer, now);
    CHECK(j.asker.status(now) == AskStatus::approved && code_of(j.asker.code()).empty());
    qr::DescriptorBytes invite{};
    CHECK(j.asker.take_invite(1000, invite) && !j.asker.take_invite(1000, invite) && j.asker.status(now) == AskStatus::none);
    qr::Descriptor d{};
    CHECK(qr::verify_descriptor(invite, crypto, d, qr::Route::approved) && d.group == kHike && d.admin == a.id.key);
    // Scanned or pasted, the same invite is refused.
    CHECK(!qr::verify_descriptor(invite, crypto, d));

    Port ap{now, qr::Side::admin, &a.issuer.store, j.id.key, j.id.key};
    Port jp{now, qr::Side::joiner, nullptr, j.id.key, a.id.key};
    GroupQrJoinConversation admin_side{qr::Side::admin, crypto, a.id, ap, a.id, a.random, boot(3)};
    GroupQrJoinConversation joiner_side{qr::Side::joiner, crypto, j.id, jp, j.id, j.random, boot(4)};
    {
        GroupQrJoinConversation wrong{qr::Side::joiner, crypto, j.id, jp, j.id, j.random, boot(5)};
        CHECK(!wrong.open(invite, {now, now}, 7));  // the QR way in
    }
    CHECK(joiner_side.open(invite, {now, now}, 7, qr::Route::approved));
    const auto end = now + 120000;
    using Phase = GroupQrJoinConversation::Phase;
    while (now < end && !(admin_side.phase() == Phase::committed && joiner_side.phase() == Phase::committed)) {
        for (auto* from : {&joiner_side, &admin_side}) {
            from->service();
            qr::RadioFrame f{};
            if (!from->next(f)) continue;
            from->sent(true);
            CHECK((from == &joiner_side ? admin_side : joiner_side).receive(f.bytes.data(), f.size));
        }
        now += 100;
    }
    CHECK(admin_side.phase() == Phase::committed && joiner_side.phase() == Phase::committed);
    CHECK(admin_side.route() == qr::Route::approved && admin_side.peer() == j.id.key);
    // The Start arrived: no more answers, whatever the joiner repeats.
    a.desk.join_started(kHike);
    CHECK(!a.desk.next_answer(now + 5000));
    ++groups_passed;
}

void invite_for_one_device() {
    scenario = "the invite works for the approved device only";
    Admin a;
    Joiner j;
    CHECK(a.desk.approve(card(j, a, 1000), 2000) == ApproveStatus::ok);
    const auto start_of = [&](const Identity& who) {
        qr::Start start{};
        start.epoch = 7;
        start.joiner = who.key;
        start.fresh.ephemeral.fill(1); start.fresh.challenge.fill(2); start.fresh.boot.fill(3);
        CHECK(qr::scope_digest(a.issuer.last, who.key, crypto, start.scope, qr::Route::approved));
        qr::RadioFrame f{};
        CHECK(qr::sign_start(start, crypto, who, f));
        return f;
    };
    const Identity stranger(137);
    const auto invites = a.issuer.store.view();
    std::size_t slot = 99;
    // Someone else read the invite and signs a perfectly good Start with it.
    CHECK(!qr::resolve_start(start_of(stranger), invites, a.id.key, 3000, crypto, slot) && slot == 99);
    CHECK(qr::resolve_start(start_of(j.id), invites, a.id.key, 3000, crypto, slot) && slot == 0);
    // An approved invite that lost its device is refused, not opened to all.
    auto unbound = invites;
    unbound[0].joiner = nullptr;
    CHECK(!qr::resolve_start(start_of(j.id), unbound, a.id.key, 3000, crypto, slot));
    // The store takes a device with an approved invite and only with one.
    qr::IssuedInvites store;
    qr::DescriptorBytes out{};
    const qr::ApprovedJoiner bound = *invites[0].joiner;
    CHECK(!store.issue(a.issuer.describe(kHike, qr::Route::approved), {10, 10}, 10, crypto, a.id, out));
    CHECK(!store.issue(a.issuer.describe(kHike, qr::Route::qr), {10, 10}, 10, crypto, a.id, out, &bound));
    CHECK(store.issue(a.issuer.describe(kHike, qr::Route::qr), {10, 10}, 10, crypto, a.id, out));
    qr::Descriptor d{};
    CHECK(qr::verify_descriptor(out, crypto, d) && !qr::verify_descriptor(out, crypto, d, qr::Route::approved));
    // The invite signer is not the radio signer.
    std::vector<std::uint8_t> input;
    for (const char c : std::string_view("OpenTrail QR Descriptor Signature v1")) input.push_back(static_cast<std::uint8_t>(c));
    input.insert(input.end(), a.issuer.last.bytes.begin(), a.issuer.last.bytes.begin() + a.issuer.last.size - 64);
    CHECK(!qr::frame_signing_input(input.data(), input.size()));
    ++groups_passed;
}

void deny_and_expiry() {
    scenario = "deny";
    Admin a;
    Joiner j;
    const auto id = card(j, a, 1000);
    CHECK(a.desk.deny(id, 2000) && !a.desk.deny(id, 2000) && a.desk.approve(id, 2000) == ApproveStatus::not_found);
    CHECK(a.issuer.issued == 0 && !a.desk.waiting(0, 2000));
    const auto answer = a.desk.next_answer(2000);
    CHECK(answer && bytes_of(*answer).size() == 29);
    j.asker.on_answer(*answer, 2000);
    CHECK(j.asker.status(2000) == AskStatus::not_approved);
    // Four copies, then only for a reveal, at most one a second.
    unsigned copies = 1;
    for (std::uint64_t t = 2100; t < 60000; t += 100) if (a.desk.next_answer(t)) ++copies;
    CHECK(copies == 4);

    scenario = "no answer in 5 minutes";
    Admin b;
    Joiner k;
    const auto request = ask(k, find(k, b, 1000), 1000);
    const auto c = b.desk.on_request(request, 1000);
    CHECK(c);
    const auto rev = reveal(k, *c, 1500);
    CHECK(b.desk.on_reveal(rev, 1500));
    CHECK(b.desk.waiting(0, 300999) && !b.desk.waiting(0, 301000));
    CHECK(k.asker.status(301000) == AskStatus::code_ready && k.asker.status(316500) == AskStatus::no_answer);
    CHECK(!b.desk.on_request(request, 301000) && !b.desk.on_reveal(rev, 301000));

    scenario = "an approval at the last moment still has its 3 minutes";
    Admin e;
    Joiner m;
    const auto late = card(m, e, 1000);
    CHECK(e.desk.approve(late, 300900) == ApproveStatus::ok);
    CHECK(e.issuer.store.view()[0].timing.invitation_issued == 300900 &&
          e.issuer.store.view()[0].timing.request_started == 300900);
    const auto invite = e.desk.next_answer(301000);
    CHECK(invite);
    m.asker.on_answer(*invite, 301000);
    CHECK(m.asker.status(301000) == AskStatus::approved);
    ++groups_passed;
}

void repeats_and_loss() {
    scenario = "repeats and loss";
    Admin a;
    Joiner j;
    const auto group = find(j, a, 1000);
    CHECK(j.ask(group, "Eve", 1000) && !j.ask(group, "Eve", 1000));  // one request at a time
    SentFrame out{};
    std::vector<std::uint64_t> at;
    for (std::uint64_t t = 1000; t < 11000; t += 100) if (j.asker.next_frame(t, out)) at.push_back(t);
    CHECK(at == std::vector<std::uint64_t>({1000, 4000, 7000, 10000}));
    const auto request = *request_of(out);
    const auto first = a.desk.on_request(request, 10000);
    CHECK(first && !a.desk.on_request(request, 10500));  // at most one copy a second
    const auto second = a.desk.on_request(request, 13000);
    CHECK(second && bytes_of(*first) == bytes_of(*second));  // the same check, never a new key
    // Later than 10 seconds: it gave up its place, and still finishes.
    j.asker.on_check(*second, 25000);
    at.clear();
    std::optional<w::JoinReveal> rev;
    for (std::uint64_t t = 25000; t < 100000; t += 100)
        if (j.asker.next_frame(t, out)) { at.push_back(t); rev = reveal_of(out); CHECK(rev); }
    CHECK(at == std::vector<std::uint64_t>({25000, 28000, 31000, 34000, 64000, 94000}));
    const auto id = a.desk.on_reveal(*rev, 94000);
    CHECK(id && !a.desk.on_reveal(*rev, 94100));
    CHECK(a.desk.approve(*id, 95000) == ApproveStatus::ok);
    unsigned copies = 0;
    std::optional<w::JoinAnswer> answer, last;
    for (std::uint64_t t = 95000; t < 130000; t += 100) if ((answer = a.desk.next_answer(t))) { ++copies; last = answer; }
    CHECK(copies == 4);
    CHECK(!a.desk.on_reveal(*rev, 140000));  // the joiner still has no answer
    answer = a.desk.next_answer(140000);
    CHECK(answer && bytes_of(*answer) == bytes_of(*last) && !a.desk.next_answer(140100));
    (void)a.desk.on_reveal(*rev, 140500);
    CHECK(!a.desk.next_answer(140500));
    // After the invite ran out nothing is sent any more.
    (void)a.desk.on_reveal(*rev, 95000 + qr::kInviteMs);
    CHECK(!a.desk.next_answer(95000 + qr::kInviteMs));
    ++groups_passed;
}

void commitment() {
    scenario = "a reveal must open the commitment";
    Admin a;
    Joiner j;
    const auto request = ask(j, find(j, a, 1000), 1000);
    const auto c = a.desk.on_request(request, 1000);
    CHECK(c);
    auto rev = reveal(j, *c, 1000);
    // The attacker saw the check and now tries a key of its own choosing.
    auto forged = rev;
    Random guess(5);
    std::array<std::uint8_t, 32> secret{};
    CHECK(guess.fill(secret.data(), secret.size()).ok() && join_public_key(secret, forged.key));
    CHECK(!a.desk.on_reveal(forged, 1100) && !a.desk.waiting(0, 1100));
    // The real one is still taken.
    CHECK(a.desk.on_reveal(rev, 1200) && a.desk.waiting(0, 1200));
    // And its card does not change when others arrive.
    const auto code = code_of(a.desk.waiting(0, 1200)->code);
    CHECK(!a.desk.on_reveal(forged, 1300) && code_of(a.desk.waiting(0, 1300)->code) == code);
    ++groups_passed;
}

void one_check() {
    scenario = "a joiner takes one check";
    Admin a;
    Joiner j;
    const auto request = ask(j, find(j, a, 1000), 1000);
    const auto c = a.desk.on_request(request, 1000);
    CHECK(c);
    auto other = *c;
    Random guess(6);
    std::array<std::uint8_t, 32> secret{};
    CHECK(guess.fill(secret.data(), secret.size()).ok() && join_public_key(secret, other.key));
    // Not for this request (another name, say): ignored, and the first real one still counts.
    auto unrelated = other;
    unrelated.request_hash[0] ^= 1;
    j.asker.on_check(unrelated, 1000);
    CHECK(j.asker.status(1000) == AskStatus::asking);
    const auto rev = reveal(j, *c, 1000);
    const auto code = code_of(j.asker.code());
    for (int i = 0; i < 50; ++i) {
        CHECK(guess.fill(secret.data(), secret.size()).ok() && join_public_key(secret, other.key));
        j.asker.on_check(other, 1000);
        CHECK(code_of(j.asker.code()) == code);
    }
    SentFrame out{};
    CHECK(j.asker.next_frame(4000, out) && bytes_of(*reveal_of(out)) == bytes_of(rev));
    CHECK(a.desk.on_reveal(rev, 4000) && code_of(a.desk.waiting(0, 4000)->code) == code);
    ++groups_passed;
}

void in_the_middle() {
    scenario = "someone in between, passing on changed frames";
    unsigned same = 0;
    for (std::uint8_t round = 0; round < 40; ++round) {
        Admin a(static_cast<std::uint8_t>(21 + round));
        Joiner eve(static_cast<std::uint8_t>(81 + round)), mallory(static_cast<std::uint8_t>(150 + round));
        const auto group = find(eve, a, 1000);
        const auto real = ask(eve, group, 1000);
        // Mallory asks the admin itself, as "Eve", and plays the admin to Eve.
        const auto id = [&] {
            CHECK(mallory.ask(group, "Eve", 1000));
            SentFrame out{};
            CHECK(mallory.asker.next_frame(1000, out));
            const auto c = a.desk.on_request(*request_of(out), 1000);
            CHECK(c);
            return a.desk.on_reveal(reveal(mallory, *c, 1000), 1000);
        }();
        CHECK(id);
        w::JoinCheck fake{};
        fake.joiner = real.own;
        SentFrame request{};
        CHECK(as_sent(real, request));
        fake.request_hash = request_hash(request);
        std::array<std::uint8_t, 32> secret{};
        CHECK(mallory.random.fill(secret.data(), secret.size()).ok() && join_public_key(secret, fake.key));
        (void)reveal(eve, fake, 1000);
        if (code_of(eve.asker.code()) == code_of(a.desk.waiting(0, 1000)->code)) ++same;
    }
    CHECK(same == 0);

    scenario = "a fake admin's own invite";
    // Mallory wins the race for the check, seals a perfectly signed invite to
    // its own group with the same name, and Eve's board refuses it.
    Admin a, fake_admin(99);
    Joiner eve;
    const auto group = find(eve, a, 1000);
    const auto attack = [&](Issuer& issuer, const HiddenValue& hidden) {
        Joiner victim;
        CHECK(victim.ask(group, "Eve", 1000));
        SentFrame request{}, reply_sent{}, check_sent{}, reveal_sent{};
        CHECK(victim.asker.next_frame(1000, request));
        const auto real = *request_of(request);
        w::JoinCheck c{};
        c.joiner = real.own;
        c.request_hash = request_hash(request);
        std::array<std::uint8_t, 32> secret{};
        CHECK(fake_admin.random.fill(secret.data(), secret.size()).ok() && join_public_key(secret, c.key));
        const auto rev = reveal(victim, c, 1000);
        CHECK(as_sent(group, reply_sent) && as_sent(c, check_sent) && as_sent(rev, reveal_sent));
        const auto t = join_transcript(reply_sent, request, check_sent, reveal_sent);
        AnswerKey key{};
        CHECK(join_answer_key(secret, rev.key, t, key));
        qr::DescriptorBytes invite{};
        CHECK(qr::issue_descriptor(issuer.describe(kHike, qr::Route::approved), crypto, issuer.admin, invite));
        std::vector<std::uint8_t> body(hidden.begin(), hidden.end());
        body.insert(body.end(), invite.bytes.begin() + 8, invite.bytes.begin() + invite.size);
        w::JoinAnswer answer{};
        CHECK(seal_answer(key, JoinVerdict::invite, real.own, body.data(), body.size(), answer));
        victim.asker.on_answer(answer, 1000);
        return victim.asker.status(1000);
    };
    const auto reply = a.responder.recent(group.token, 1000);
    CHECK(reply);
    const auto hidden = reply->hidden;
    CHECK(attack(fake_admin.issuer, hidden) == AskStatus::failed);
    CHECK(attack(a.issuer, HiddenValue{}) == AskStatus::failed);
    // The real admin, with another name or another rule than the person saw.
    a.issuer.label = "Hike group 2";
    CHECK(attack(a.issuer, hidden) == AskStatus::failed);
    a.issuer.label = kHikeName;
    a.issuer.rule = r::LocationRule::off;
    CHECK(attack(a.issuer, hidden) == AskStatus::failed);
    a.issuer.rule = r::LocationRule::required;
    CHECK(attack(a.issuer, hidden) == AskStatus::approved);  // the control: only those differences mattered
    ++groups_passed;
}

void limits() {
    scenario = "tries count when the check is sent";
    Admin a;
    // Requests that never reveal: a stranger dropping the codes that do not
    // match, all through 10 minutes, each after the last gave up its place.
    unsigned checks = 0;
    for (unsigned i = 0; i < 20; ++i) {
        Joiner s(static_cast<std::uint8_t>(30 + i));
        const auto now = 1000 + i * 29000ULL;
        if (a.desk.on_request(ask(s, find(s, a, now), now), now)) ++checks;
        CHECK(checks == std::min(i + 1, 6U));
    }

    // A reset does not give them back.
    a.desk.reset();
    CHECK(a.share(kHike, kHikeName));
    Joiner late(99);
    CHECK(!a.desk.on_request(ask(late, find(late, a, 598000), 598000), 598000));

    scenario = "the window slides";
    Admin z;
    Joiner searcher;
    const auto group = find(searcher, z, 1000);
    for (unsigned i = 0; i < 6; ++i) {
        Joiner s(static_cast<std::uint8_t>(30 + i));
        CHECK(z.desk.on_request(ask(s, group, 1000 + i * 11000ULL), 1000 + i * 11000ULL));
    }
    Joiner again, more(33);
    const auto later = find(again, z, 601000);
    CHECK(z.desk.on_request(ask(again, later, 601000), 601000));
    CHECK(!z.desk.on_request(ask(more, later, 601000), 601000));

    scenario = "a lost check can be asked for again after its reply ran out";
    Admin y;
    Joiner slow, other(34);
    const auto old = find(slow, y, 1000);
    const auto request = ask(slow, old, 296000);
    const auto checked_ = y.desk.on_request(request, 296000);
    const auto again_check = y.desk.on_request(request, 302000);
    CHECK(checked_ && again_check && bytes_of(*checked_) == bytes_of(*again_check));
    CHECK(!y.desk.on_request(ask(other, old, 302000), 302000));

    scenario = "two unrevealed per group, three waiting";
    Admin b;
    CHECK(b.share(kCamp, "Camp"));
    Joiner one(41), two(42), three(43), four(44), five(45);
    CHECK(one.search.start());
    const auto replies = b.responder.on_probe(*one.search.next_probe(1000), 1000);
    CHECK(replies.count == 2);
    const auto hike = replies.at[0].frame, camp = replies.at[1].frame;
    const auto c1 = b.desk.on_request(ask(one, hike, 1000), 1000);
    CHECK(c1 && b.desk.on_request(ask(two, hike, 1000), 1000));
    CHECK(!b.desk.on_request(ask(three, hike, 1000), 1000));
    CHECK(b.desk.on_request(ask(four, camp, 1000), 1000));
    CHECK(!b.desk.on_request(ask(five, camp, 1000), 1000));
    CHECK(b.desk.on_reveal(reveal(one, *c1, 1000), 1000));
    CHECK(b.desk.waiting(0, 1000) && !b.desk.waiting(1, 1000));
    ++groups_passed;
}

void full_cards() {
    scenario = "a fourth card waits for room";
    Admin a;
    Joiner s;
    const auto group = find(s, a, 1000);
    std::vector<w::JoinReveal> reveals;
    std::uint64_t now = 1000;
    for (std::uint8_t i = 0; i < 4; ++i) {
        Joiner j(static_cast<std::uint8_t>(50 + i));
        const auto request = ask(j, group, now);
        const auto c = a.desk.on_request(request, now);
        CHECK(c);
        reveals.push_back(reveal(j, *c, now));
        now += 11000;
    }
    std::vector<JoinRequestId> ids;
    for (int i = 0; i < 3; ++i) { const auto id = a.desk.on_reveal(reveals[i], now); CHECK(id); ids.push_back(*id); }
    CHECK(!a.desk.on_reveal(reveals[3], now) && !a.desk.waiting(3, now));
    CHECK(a.desk.waiting(0, now)->id == ids[0] && a.desk.waiting(2, now)->id == ids[2]);
    // One approval at a time in a group.
    CHECK(a.desk.approve(ids[1], now) == ApproveStatus::ok && a.desk.approve(ids[0], now) == ApproveStatus::busy);
    CHECK(a.desk.waiting(0, now)->id == ids[0]);  // still there
    CHECK(a.desk.on_reveal(reveals[3], now) && a.issuer.issued == 1);
    a.desk.join_started(kHike);
    (void)a.issuer.store.revoke(a.issuer.last);
    a.issuer.refuse = ApproveStatus::full;
    CHECK(a.desk.approve(ids[0], now) == ApproveStatus::full && a.desk.waiting(0, now)->id == ids[0]);
    ++groups_passed;
}

void one_answer_only() {
    scenario = "secrets are gone once used";
    Admin a;
    Joiner j;
    const auto request = ask(j, find(j, a, 1000), 1000);
    const auto c = a.desk.on_request(request, 1000);
    CHECK(c);
    const auto admin_secret = a.random.keys.back();
    const auto joiner_secret = j.random.keys.back();
    w::JoinKey control{};
    CHECK(join_public_key(admin_secret, control) && control == c->key);
    const auto holds = [](const auto& object, const std::array<std::uint8_t, 32>& value) {
        const auto* p = reinterpret_cast<const std::uint8_t*>(&object);
        return std::search(p, p + sizeof object, value.begin(), value.end()) != p + sizeof object;
    };
    CHECK(holds(a.desk, admin_secret) && holds(j.asker, joiner_secret));  // the scan works
    const auto rev = reveal(j, *c, 1000);
    SentFrame reply{}, asked{}, checked{}, revealed{};
    CHECK(as_sent(a.responder.recent(request.target, 1000)->frame, reply) && as_sent(request, asked) &&
          as_sent(*c, checked) && as_sent(rev, revealed));
    AnswerKey key{};
    CHECK(join_answer_key(joiner_secret, c->key, join_transcript(reply, asked, checked, revealed), key));
    CHECK(!holds(j.asker, joiner_secret) && holds(j.asker, key));
    const auto id = a.desk.on_reveal(rev, 1000);
    CHECK(id && !holds(a.desk, admin_secret) && holds(a.desk, key));
    CHECK(a.desk.approve(*id, 1000) == ApproveStatus::ok && !holds(a.desk, key));
    const auto answer = a.desk.next_answer(1000);
    CHECK(answer);

    scenario = "an answer that does not open is ignored";
    auto bad = *answer;
    bad.sealed[3] ^= 1;
    j.asker.on_answer(bad, 1000);
    w::JoinAnswer noise{};
    noise.joiner = request.own;
    noise.sealed_size = w::kJoinTagBytes;  // a stranger's "not approved"
    j.asker.on_answer(noise, 1000);
    CHECK(j.asker.status(1000) == AskStatus::code_ready);
    j.asker.on_answer(*answer, 1000);
    CHECK(j.asker.status(1000) == AskStatus::approved && !holds(j.asker, key));

    scenario = "an answer after cancel is ignored";
    Admin b;
    Joiner k;
    const auto other = card(k, b, 1000);
    CHECK(b.desk.approve(other, 1000) == ApproveStatus::ok);
    k.asker.cancel();
    k.asker.on_answer(*b.desk.next_answer(1000), 1000);
    CHECK(k.asker.status(1000) == AskStatus::none);

    scenario = "a blocked device's key is wiped";
    {
        Admin g;
        Joiner u;
        const auto asking = ask(u, find(u, g, 1000), 1000);
        const auto checked_ = g.desk.on_request(asking, 1000);
        CHECK(checked_);
        const auto secret = u.random.keys.back();
        const auto shown = reveal(u, *checked_, 1000);
        SentFrame s1{}, s2{}, s3{}, s4{};
        CHECK(as_sent(g.responder.recent(asking.target, 1000)->frame, s1) && as_sent(asking, s2) &&
              as_sent(*checked_, s3) && as_sent(shown, s4));
        AnswerKey k1{};
        CHECK(join_answer_key(secret, checked_->key, join_transcript(s1, s2, s3, s4), k1));
        CHECK(g.desk.on_reveal(shown, 1000) && holds(g.desk, k1));
        g.policy.blocks.push_back(u.id.key);
        g.desk.blocked_changed();
        CHECK(!holds(g.desk, k1));
    }

    scenario = "an invite nobody took runs out";
    {
        Admin g;
        Joiner u;
        CHECK(g.desk.approve(card(u, g, 1000), 1000) == ApproveStatus::ok);
        u.asker.on_answer(*g.desk.next_answer(1000), 1000);
        qr::DescriptorBytes none{};
        CHECK(u.asker.status(180999) == AskStatus::approved && !u.asker.take_invite(181000, none) &&
              u.asker.status(181000) == AskStatus::failed);
    }

    scenario = "a joiner's clock that steps back";
    {
        Admin g;
        Joiner u;
        CHECK(u.ask(find(u, g, 200000), "Eve", 200000));
        SentFrame out{};
        CHECK(u.asker.next_frame(1000, out) && u.asker.status(500000) == AskStatus::no_answer);
    }

    scenario = "asking for one's own group";
    {
        Admin g;
        Joiner self(21);
        CHECK(self.id.key == g.id.key && g.desk.approve(card(self, g, 1000), 1000) == ApproveStatus::ok);
        self.asker.on_answer(*g.desk.next_answer(1000), 1000);
        CHECK(self.asker.status(1000) == AskStatus::failed);
    }

    scenario = "expiry wipes";
    Admin d;
    Joiner m;
    CHECK(d.desk.on_request(ask(m, find(m, d, 1000), 1000), 1000));
    const auto unused = d.random.keys.back();
    CHECK(holds(d.desk, unused) && !d.desk.waiting(0, 301000) && !holds(d.desk, unused));
    ++groups_passed;
}

void kept_out() {
    scenario = "blocked devices";
    Admin a;
    Joiner j;
    a.policy.blocks.push_back(j.id.key);
    CHECK(j.search.start());
    auto probe = *j.search.next_probe(1000);
    probe.has_asker = true;
    probe.asker_salt = {1, 2, 3, 4, 5, 6, 7, 8};
    probe.asker = reply_token(j.id.key, probe.id, probe.asker_salt);
    CHECK(a.responder.on_probe(probe, 1000).count == 0);
    probe.has_asker = false;  // changed firmware hides its token, and is still refused when it asks
    const auto replies = a.responder.on_probe(probe, 1000);
    CHECK(replies.count == 1);
    CHECK(!a.desk.on_request(ask(j, replies.at[0].frame, 1000), 1000));

    scenario = "blocked after asking, before and after approval";
    Admin b;
    Joiner k;
    const auto id = card(k, b, 1000);
    b.policy.blocks.push_back(k.id.key);
    CHECK(b.desk.approve(id, 1000) == ApproveStatus::not_found && b.issuer.issued == 0);
    Admin c;
    Joiner m;
    CHECK(c.desk.approve(card(m, c, 1000), 1000) == ApproveStatus::ok);
    c.policy.blocks.push_back(m.id.key);
    c.desk.blocked_changed();
    CHECK(c.issuer.withdrawn == 1 && !c.desk.next_answer(1000));

    scenario = "the joiner blocked the admin";
    Admin d;
    Joiner n;
    CHECK(d.desk.approve(card(n, d, 1000), 1000) == ApproveStatus::ok);
    n.policy.blocks.push_back(d.id.key);
    n.asker.on_answer(*d.desk.next_answer(1000), 1000);
    qr::DescriptorBytes none{};
    CHECK(n.asker.status(1000) == AskStatus::failed && !n.asker.take_invite(1000, none));

    scenario = "Discoverable off";
    Admin e;
    Joiner o, q(82), s(83);
    const auto group = find(o, e, 1000);
    const auto request = ask(o, group, 1000);
    const auto first = e.desk.on_request(request, 1000);
    CHECK(first && e.desk.on_reveal(reveal(o, *first, 1000), 1000));
    CHECK(e.desk.approve(e.desk.waiting(0, 1000)->id, 1000) == ApproveStatus::ok);
    const auto second = e.desk.on_request(ask(q, group, 1000), 1000);
    CHECK(second && e.desk.on_reveal(reveal(q, *second, 1000), 1000));
    e.desk.group_off(kHike);
    CHECK(e.issuer.withdrawn == 1 && !e.desk.waiting(0, 1000) && !e.desk.next_answer(1000));
    CHECK(!e.issuer.store.view()[0].issued && !e.desk.on_request(ask(s, group, 1000), 1000));
    CHECK(s.search.start() && e.responder.on_probe(*s.search.next_probe(60000), 60000).count == 0);

    scenario = "a new name or rule ends the requests";
    for (const bool rename : {false, true}) {
        Admin g;
        Joiner u, v(84);
        CHECK(g.desk.approve(card(u, g, 1000), 1000) == ApproveStatus::ok);
        CHECK(g.share(kHike, kHikeName) && g.issuer.withdrawn == 0);  // nothing changed
        const auto later = card(v, g, 20000);
        CHECK(rename ? g.share(kHike, "Another name") : g.share(kHike, kHikeName, 1));
        CHECK(g.issuer.withdrawn == 1 && !g.desk.next_answer(20000) && !g.desk.waiting(0, 20000));
        CHECK(g.desk.approve(later, 20000) == ApproveStatus::not_found && g.issuer.issued == 1);
    }
    {
        Admin g;
        Joiner u;
        CHECK(g.desk.approve(card(u, g, 1000), 1000) == ApproveStatus::ok);
        CHECK(!g.share(kHike, " Hike") && g.issuer.withdrawn == 1 && !g.desk.next_answer(1000));
    }

    scenario = "the request ends while its invite is made";
    for (int how = 0; how < 3; ++how) {
        Admin g;
        Joiner u;
        const auto id_ = card(u, g, 1000);
        g.issuer.meanwhile = [&] {
            CHECK(g.desk.approve(id_, 1000) == ApproveStatus::not_found);  // no second one meanwhile
            if (how == 0) g.desk.group_off(kHike);
            if (how == 1) { g.policy.blocks.push_back(u.id.key); g.desk.blocked_changed(); }
            if (how == 2) g.desk.reset();
        };
        CHECK(g.desk.approve(id_, 1000) == ApproveStatus::not_found && !g.desk.next_answer(1000));
        CHECK(g.issuer.issued == 1 && g.issuer.withdrawn == 1 && !g.issuer.store.view()[0].issued);
    }

    scenario = "an answered request is still known";
    {
        Admin g;
        Joiner u;
        const auto asking = ask(u, find(u, g, 1000), 1000);
        const auto c1 = g.desk.on_request(asking, 1000);
        CHECK(c1);
        const auto shown = g.desk.on_reveal(reveal(u, *c1, 1000), 1000);
        CHECK(shown && g.desk.approve(*shown, 1000) == ApproveStatus::ok);
        g.desk.join_started(kHike);
        // A new check for it would be a second try at the code.
        CHECK(!g.desk.on_request(asking, 3000) && !g.desk.on_request(asking, 200000));
    }

    scenario = "one approval at a time on the board";
    {
        Admin g;
        CHECK(g.share(kCamp, "Camp"));
        Joiner u, v(85);
        CHECK(u.search.start());
        const auto both = g.responder.on_probe(*u.search.next_probe(1000), 1000);
        CHECK(both.count == 2);
        std::array<JoinRequestId, 2> ids{};
        for (std::size_t i = 0; i < 2; ++i) {
            auto& who = i == 0 ? u : v;
            const auto c1 = g.desk.on_request(ask(who, both.at[i].frame, 1000), 1000);
            CHECK(c1);
            const auto shown = g.desk.on_reveal(reveal(who, *c1, 1000), 1000);
            CHECK(shown);
            ids[i] = *shown;
        }
        CHECK(g.desk.approve(ids[0], 1000) == ApproveStatus::ok && g.desk.approve(ids[1], 1000) == ApproveStatus::busy);
        CHECK(g.issuer.issued == 1 && g.desk.waiting(0, 1000)->id == ids[1]);
    }

    scenario = "request numbers after a restart";
    {
        Admin g, h;
        Joiner u, v(86);
        std::array<std::uint8_t, 5> other_state{};  // the next boot draws other values
        CHECK(h.random.fill(other_state.data(), other_state.size()).ok());
        const auto before = card(u, g, 1000), after = card(v, h, 1000);
        CHECK(before != after && before > 0xffffffffULL && h.desk.approve(before, 1000) == ApproveStatus::not_found);
    }

    scenario = "removed before";
    Admin f;
    Joiner t;
    f.policy.removed.push_back(t.id.key);
    const auto marked = card(t, f, 1000);
    CHECK(f.desk.waiting(0, 1000)->removed_before && f.desk.approve(marked, 1000) == ApproveStatus::ok);
    ++groups_passed;
}

void search_rules() {
    scenario = "answers to a search";
    Admin a;
    CHECK(a.share(kCamp, "Camp", 0));
    Joiner j;
    CHECK(j.search.start());
    const auto probe = *j.search.next_probe(1000);
    CHECK(probe.ask == w::kAskGroups);
    const auto first = a.responder.on_probe(probe, 1000);
    CHECK(first.count == 2);
    // The other probe misses one of them: only that one answers, with the same bytes.
    CHECK(j.search.on_reply(first.at[0].frame) && !j.search.on_reply(first.at[0].frame));
    const auto second = a.responder.on_probe(*j.search.next_probe(4000), 4000);
    CHECK(second.count == 1 && bytes_of(second.at[0].frame) == bytes_of(first.at[1].frame));
    CHECK(j.search.on_reply(second.at[0].frame) && j.search.heard_count() == 2);
    // A new search: new tokens and salts, and not before 15 seconds.
    Joiner k(82);
    CHECK(k.search.start());
    CHECK(a.responder.on_probe(*k.search.next_probe(5000), 5000).count == 0);
    const auto third = a.responder.on_probe(*k.search.next_probe(16000), 16000);
    CHECK(third.count == 2);
    for (const auto& reply : {third.at[0].frame, third.at[1].frame})
        CHECK(reply.token != first.at[0].frame.token && reply.token != first.at[1].frame.token &&
              reply.salt != first.at[0].frame.salt && reply.salt != first.at[1].frame.salt);
    // Knowing the admin's key does not show whose answer it is.
    CHECK(!token_matches(a.id.key, probe.id, first.at[0].frame.salt, first.at[0].frame.token));
    CHECK(group_token(a.id.key, probe.id, first.at[0].frame.salt, HiddenValue{}) != first.at[0].frame.token);
    // A renamed group forgets what it sent under the old name.
    CHECK(a.responder.recent(third.at[0].frame.token, 16000) && a.responder.recent(third.at[1].frame.token, 16000));
    CHECK(a.share(kHike, kHikeName) && a.share(kCamp, "Camp 2", 0));
    CHECK(a.responder.recent(third.at[0].frame.token, 16000).has_value() !=
          a.responder.recent(third.at[1].frame.token, 16000).has_value());
    // A search for people gets no group.
    auto people = probe;
    people.ask = w::kAskPeople;
    people.id[0] ^= 1;
    CHECK(a.responder.on_probe(people, 60000).count == 0);

    scenario = "the hourly budget";
    Admin b;
    unsigned firsts = 0;
    for (unsigned i = 0; i < 200; ++i) {
        w::Probe p{};
        p.id = {1, 2, static_cast<std::uint8_t>(i), 4};
        p.ask = w::kAskGroups;
        firsts += static_cast<unsigned>(b.responder.on_probe(p, 1000 + i * 15000ULL).count);
    }
    CHECK(firsts == 30);  // 10 stay for repeats

    scenario = "names that cannot be shown";
    CHECK(!b.share(kHike, " Hike") && !b.responder.has_group(kHike));
    CHECK(!b.share(kHike, "Hi\xe2\x80\xaeke") && !b.share(kHike, ""));
    CHECK(b.share(kHike, "A name much longer than twenty-four bytes") && b.share(kCamp, "Camp") && b.share(3, "c") &&
          b.share(4, "d") && !b.share(5, "e"));

    scenario = "a long name still joins";
    Admin c;
    c.issuer.label = "A name much longer than twenty-four bytes";
    CHECK(c.share(kHike, c.issuer.label));
    Joiner m;
    CHECK(c.desk.approve(card(m, c, 1000), 1000) == ApproveStatus::ok);
    const auto answer = c.desk.next_answer(1000);
    CHECK(answer && bytes_of(*answer).size() == 235);
    m.asker.on_answer(*answer, 1000);
    CHECK(m.asker.status(1000) == AskStatus::approved);
    ++groups_passed;
}

void odd_input() {
    scenario = "a key that gives no secret";
    Admin a;
    Joiner j;
    const auto request = ask(j, find(j, a, 1000), 1000);
    const auto c = a.desk.on_request(request, 1000);
    CHECK(c);
    auto zero = *c;
    zero.key = {};
    j.asker.on_check(zero, 1000);
    CHECK(j.asker.status(1000) == AskStatus::failed && code_of(j.asker.code()).empty());

    scenario = "requests that are not for this";
    auto chat = request;
    chat.kind = w::RequestKind::chat;
    CHECK(!a.desk.on_request(chat, 2000));
    auto unknown = request;
    unknown.target[0] ^= 1;
    CHECK(!a.desk.on_request(unknown, 2000));
    Joiner k;
    auto pin = find(k, a, 20000);
    pin.mode = w::JoinMode::pin;
    CHECK(!k.ask(pin, "Eve", 20000));

    scenario = "a clock that steps back";
    Admin b;
    Joiner m;
    (void)card(m, b, 100000);
    CHECK(b.desk.waiting(0, 5)->remaining_ms == 300000);
    CHECK(!b.desk.waiting(0, 400000) && !b.desk.waiting(0, 100000));

    scenario = "a restart forgets";
    Admin d;
    Joiner n;
    const auto id = card(n, d, 1000);
    d.desk.reset();
    CHECK(!d.desk.waiting(0, 1000) && d.desk.approve(id, 1000) == ApproveStatus::not_found &&
          !d.responder.has_group(kHike));
    ++groups_passed;
}

}  // namespace

int main() {
    vectors();
    frames();
    approve_and_join();
    invite_for_one_device();
    deny_and_expiry();
    repeats_and_loss();
    commitment();
    one_check();
    in_the_middle();
    limits();
    full_cards();
    one_answer_only();
    kept_out();
    search_rules();
    odd_input();
    std::cout << "PASS " << groups_passed << " groups nearby scenario groups (RAM: responder "
              << sizeof(GroupResponder) << ", desk " << sizeof(GroupJoinDesk) << ", asker " << sizeof(GroupJoinAsker)
              << ", search " << sizeof(GroupSearch) << " bytes)\n";
}
