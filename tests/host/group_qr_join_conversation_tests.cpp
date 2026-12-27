// F8 step 2c: one QR group join between two boards over a modeled radio link.
// Real libsodium (pinned 1.0.22) through tests/host/f5_rekey_status_ci.py --suite qr-join.
#include "opentrail/air_frame_version.hpp"
#include "opentrail/group_qr_join_board_authority.hpp"
#include "opentrail/group_qr_join_conversation.hpp"
#include "opentrail/group_qr_join_pace.hpp"
#include "opentrail/group_qr_join_review.hpp"
#include "opentrail/enrollment_review_layout.hpp"

#include <sodium/crypto_core_ed25519.h>
#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign.h>

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace {
using opentrail::security_evaluation::GroupQrJoinBoardAuthority;
using opentrail::security_evaluation::GroupQrJoinBoardState;
using opentrail::security_evaluation::GroupQrJoinConversation;
using opentrail::security_evaluation::GroupQrJoinReview;
using opentrail::security_evaluation::GroupQrJoinReviewDesk;
using opentrail::security_evaluation::GroupQrJoinReviewPorts;
namespace se = opentrail::security_evaluation;
using opentrail::security_evaluation::GroupQrJoinIdentity;
using opentrail::security_evaluation::GroupQrNoiseBinding;
namespace join = opentrail::security_evaluation::qr_join;
namespace r = opentrail::identity::roster;
namespace qr = r::qr;
namespace sec = opentrail::security;
namespace p = opentrail::persistence;
using Side = qr::Side;
using Kind = qr::Kind;
using Phase = GroupQrJoinConversation::Phase;

void check(bool value, const char* expression, int line) {
    if (value) return;
    std::cerr << "FAIL " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

template<std::size_t N>
std::array<std::uint8_t, N> bytes(std::uint8_t marker) {
    std::array<std::uint8_t, N> out{};
    for (std::size_t i = 0; i < N; ++i) out[i] = static_cast<std::uint8_t>(marker + i * 17 + 1);
    return out;
}

class Crypto final : public r::RosterCrypto {
public:
    mutable unsigned verifies{0};
    bool verify(const r::Signature& sig, const std::uint8_t* p, std::size_t n, const r::PublicKey& key) const override {
        ++verifies;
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

// One board identity: signs QR frames and begins Noise with its derived static.
class Identity final : public r::RosterSigner, public GroupQrJoinIdentity {
public:
    explicit Identity(std::uint8_t tag) {
        const auto seed = bytes<32>(tag);
        CHECK(crypto_sign_seed_keypair(key_.data(), secret_.data(), seed.data()) == 0);
    }
    const r::PublicKey& public_key() const override { return key_; }
    bool sign(const std::uint8_t* p, std::size_t n, r::Signature& sig) const override {
        // During a join the board signer is asked only for domain-labeled QR frames.
        CHECK(!qr_only || (n > 13 && std::string_view(reinterpret_cast<const char*>(p), 13) == "OpenTrail QR "));
        return crypto_sign_detached(sig.data(), nullptr, p, n, secret_.data()) == 0;
    }
    bool begin_noise(GroupQrNoiseBinding& binding, Side side, const r::PublicKey& peer,
                     const ot_noise_xk_keypair& ephemeral, const r::Digest& scope) override {
        ++noise_begins;
        ot_noise_xk_keypair local{};
        const bool ok = GroupQrNoiseBinding::x25519_static(secret_, local) &&
                        binding.begin(side, local, peer, ephemeral, scope);
        sodium_memzero(&local, sizeof local);
        return ok;
    }
    // #546 review: the pair keys staged before this board's prepared receipt.
    bool stage_pair_keys(const qr::DescriptorBytes&, const r::PublicKey&, std::uint32_t epoch,
                         const r::Digest& transaction, const GroupQrNoiseBinding::Key& transmit,
                         const GroupQrNoiseBinding::Key& receive) override {
        ++stages;
        staged_epoch = epoch;
        staged_transaction = transaction;
        staged_transmit = transmit;
        staged_receive = receive;
        return !refuse_stage;
    }
    unsigned stages{};
    bool refuse_stage{false};
    std::uint32_t staged_epoch{};
    r::Digest staged_transaction{};
    GroupQrNoiseBinding::Key staged_transmit{}, staged_receive{};
    unsigned noise_begins{};
    bool qr_only{false};
private:
    r::PublicKey key_{};
    std::array<std::uint8_t, 64> secret_{};
};

// Distinct deterministic bytes; the pinned recipe builds no system RNG.
class Random final : public sec::SecureRandomSource {
public:
    explicit Random(std::uint8_t lane) : lane_(lane) {}
    sec::EntropyState state() const override { return sec::EntropyState::ready; }
    sec::RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        if (broken) return {sec::RandomFillError::entropy_failed, 0};
        for (std::size_t i = 0; i < size; ++i)
            out[i] = static_cast<std::uint8_t>((counter_++ * 131u) ^ (lane_ * 29u) ^ (i * 7u) ^ 0x5au);
        return {sec::RandomFillError::none, size};
    }
    bool broken{false};
private:
    std::uint8_t lane_;
    unsigned counter_{1};
};

bool same_decision(const qr::Decision& a, const qr::Decision& b) {
    return a.scope == b.scope && a.transaction == b.transaction && a.manifest == b.manifest &&
           a.side == b.side && a.kind == b.kind;
}

// The board's trusted local ports, as a host model.
class Port final : public qr::Authority {
public:
    Port(const std::uint64_t& clock, Side side) : clock_(clock), side_(side) {}
    std::uint64_t now() const override { return clock_; }
    qr::LocalInvites issued_invites() const override { return issuer.view(); }
    bool fresh_unclaimed(const qr::Nonce& id) const override { return !durable || durable->state.invite_id != id; }
    bool current(const qr::Descriptor& d, const r::PublicKey& joiner, std::uint32_t proposal) const override {
        return admit && d.group == group && proposal == epoch && joiner == expected_joiner;
    }
    // D-353: this board's step, oldest partner step and features.
    qr::Compatibility compatibility{};
    qr::Compatibility local_compatibility() const override { return compatibility; }
    bool approve(qr::Review review, Side side, const qr::Descriptor& d, const r::PublicKey& remote,
                 const r::Digest& digest) const override {
        ++(review == qr::Review::fingerprints ? fingerprint_asks : transcript_asks);
        return side == side_ && d.group == group && remote == expected_peer && digest != r::Digest{} &&
               (review == qr::Review::fingerprints ? fingerprints_ok : transcript_ok);
    }
    bool verified_handshake(const r::Digest&, const r::Digest&, const r::Digest&, r::Digest&) const override {
        return false;  // The conversation supplies the Noise result.
    }
    bool persist(const qr::Retained& value, std::uint64_t deadline) override {
        if (clock_ >= deadline && value.decision.kind != Kind::aborted) return false;
        durable = value;
        kinds.push_back(value.decision.kind);
        return true;
    }
    bool readback(const qr::Retained& value) const override {
        return durable && same_decision(durable->decision, value.decision) && durable->local == value.local &&
               durable->peer == value.peer;
    }
    bool successor_readback(const std::uint8_t*, std::size_t) const override { return false; }

    qr::IssuedInvites issuer{};
    std::uint64_t group{};
    std::uint32_t epoch{7};
    r::PublicKey expected_joiner{}, expected_peer{};
    bool admit{true}, fingerprints_ok{true}, transcript_ok{true};
    mutable unsigned fingerprint_asks{}, transcript_asks{};
    std::optional<qr::Retained> durable;
    std::vector<Kind> kinds;
private:
    const std::uint64_t& clock_;
    Side side_;
};

const Identity outsider_id(137);

// A frame label for loss rules: QR kind, or 100 + Noise stage.
int label(const qr::RadioFrame& f) {
    return join::is_qr_frame(f.bytes.data(), f.size) ? f.bytes[5] : 100 + f.bytes[5];
}

struct Link {
    std::uint64_t clock{10000};
    Port a{clock, Side::admin}, j{clock, Side::joiner};
    Identity admin{21}, joiner{81};
    Random ar{1}, jr{2};
    GroupQrJoinConversation admin_side{Side::admin, crypto, admin, a, admin, ar, bytes<16>(3)};
    GroupQrJoinConversation joiner_side{Side::joiner, crypto, joiner, j, joiner, jr, bytes<16>(4)};
    qr::DescriptorBytes invite{};
    qr::Timing admin_timing{}, joiner_timing{};
    // (sender, label) -> copies seen; deliver() decides per copy.
    std::map<std::pair<Side, int>, unsigned> seen;
    std::function<bool(Side, const qr::RadioFrame&, unsigned)> deliver = [](Side, const qr::RadioFrame&, unsigned) {
        return true;
    };
    std::vector<std::pair<Side, int>> log;
    std::vector<std::uint64_t> log_at;  // the poll time of each log entry
    std::size_t largest{};
    // I-392: two frames sent in the same 100 ms poll collide and both are lost.
    bool collide{false};
    unsigned collisions{0};

    Link() {
        r::Roster current{};
        CHECK(r::create_first(0x1020304050607080ULL, admin.public_key(), "Admin", r::LocationRule::required, current));
        CHECK(r::sign(current, admin));
        qr::Descriptor d{};
        d.admin = admin.public_key();
        d.group = current.group_id;
        d.roster_version = current.version;
        CHECK(r::roster_digest(current, crypto, d.roster_digest));
        d.invite_id = bytes<16>(71);
        d.rule = current.location_rule;
        constexpr std::string_view name = "Ridge Team";
        std::copy(name.begin(), name.end(), d.label.begin());
        d.label_bytes = static_cast<std::uint8_t>(name.size());
        admin_timing = {clock, clock};
        CHECK(a.issuer.issue(d, admin_timing, clock, crypto, admin, invite));
        a.group = j.group = d.group;
        a.expected_joiner = j.expected_joiner = joiner.public_key();
        a.expected_peer = joiner.public_key();
        j.expected_peer = admin.public_key();
        clock += 2000;  // The joiner scans the code a little later.
        joiner_timing = {clock, clock};
        admin.qr_only = joiner.qr_only = true;
    }

    // The frame `from` sends this poll, if any, and whether it may arrive.
    std::optional<qr::RadioFrame> take(GroupQrJoinConversation& from, bool& arrives) {
        from.service();
        qr::RadioFrame frame{};
        if (!from.next(frame)) return std::nullopt;
        CHECK(frame.size <= qr::kRadioLimit);
        // #584 review: every real QR join frame (OTGJ, OTGN) is a known family
        // at the version this firmware speaks.
        const auto air_version = opentrail::protocol::air::classify(frame.bytes.data(), frame.size);
        CHECK((air_version.family == opentrail::protocol::air::Family::qr_join ||
               air_version.family == opentrail::protocol::air::Family::qr_noise) && !air_version.newer());
        largest = std::max(largest, frame.size);
        from.sent(true);
        const auto key = std::make_pair(from.side(), label(frame));
        const auto copy = seen[key]++;
        log.push_back(key);
        log_at.push_back(clock);
        arrives = deliver(from.side(), frame, copy);
        return frame;
    }
    void step(GroupQrJoinConversation& from, GroupQrJoinConversation& to) {
        bool arrives = false;
        const auto frame = take(from, arrives);
        if (frame && arrives) CHECK(to.receive(frame->bytes.data(), frame->size));
    }
    // Runs both boards in 100 ms polls until both finish or time runs out.
    void run(std::uint64_t for_ms = 400000) {
        const auto end = clock + for_ms;
        while (clock < end && !(finished(admin_side) && finished(joiner_side))) {
            if (!collide) {
                step(joiner_side, admin_side);
                step(admin_side, joiner_side);
            } else {
                bool j_arrives = false, a_arrives = false;
                const auto from_joiner = take(joiner_side, j_arrives);
                const auto from_admin = take(admin_side, a_arrives);
                if (from_joiner && from_admin) {
                    ++collisions;
                } else {
                    if (from_joiner && j_arrives) CHECK(admin_side.receive(from_joiner->bytes.data(), from_joiner->size));
                    if (from_admin && a_arrives) CHECK(joiner_side.receive(from_admin->bytes.data(), from_admin->size));
                }
            }
            clock += 100;
        }
    }
    static bool finished(const GroupQrJoinConversation& c) {
        return c.phase() == Phase::committed || c.phase() == Phase::aborted || c.phase() == Phase::failed;
    }
    bool open() { return joiner_side.open(invite, joiner_timing, 7); }
};

bool zero(const GroupQrJoinConversation::Key& key) {
    return std::all_of(key.begin(), key.end(), [](std::uint8_t b) { return b == 0; });
}

void clean_join() {
    Link link;
    CHECK(link.open());
    CHECK(link.joiner_side.phase() == Phase::handshake);
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
    CHECK(link.a.kinds == std::vector<Kind>({Kind::prepared, Kind::committed}));
    CHECK(link.j.kinds == std::vector<Kind>({Kind::prepared, Kind::committed}));
    CHECK(link.admin_side.scope() == link.joiner_side.scope());
    // Each board sent every one of its frames at least once.
    for (const auto side : {Side::joiner, Side::admin}) {
        for (const auto kind : {Kind::admission, Kind::confirmed, Kind::prepared, Kind::committed}) {
            CHECK(link.seen.count({side, static_cast<int>(kind)}) == 1);
        }
    }
    CHECK(link.largest == qr::kStartBytes && link.largest <= qr::kRadioLimit);
    // The exchange order on a clean link.
    const std::vector<std::pair<Side, int>> first{
        {Side::joiner, 1}, {Side::admin, 2}, {Side::joiner, 101}, {Side::admin, 102}, {Side::joiner, 103}};
    CHECK(std::equal(first.begin(), first.end(), link.log.begin()));
    GroupQrJoinConversation::Key atx{}, arx{}, jtx{}, jrx{};
    CHECK(link.admin_side.pair_keys(atx, arx) && link.joiner_side.pair_keys(jtx, jrx));
    CHECK(atx == jrx && arx == jtx && atx != arx && !zero(atx) && !zero(arx));
    CHECK(!link.admin_side.pair_keys(atx, arx));  // once
    CHECK(link.admin.noise_begins == 1 && link.joiner.noise_begins == 1);
    // #546 review: each board staged exactly these keys, once, before its prepared receipt.
    CHECK(link.admin.stages == 1 && link.joiner.stages == 1);
    CHECK(link.admin.staged_transmit == atx && link.admin.staged_receive == arx);
    CHECK(link.joiner.staged_transmit == jtx && link.joiner.staged_receive == jrx);
    CHECK(link.admin.staged_transaction == link.joiner.staged_transaction && !zero(link.admin.staged_transaction));
    CHECK(link.admin.staged_epoch != 0 && link.admin.staged_epoch == link.joiner.staged_epoch);
}

// #546 review: keys that cannot be kept (no room on that board) abort the join
// before that board's prepared receipt, so neither board commits.
void no_room_for_the_keys_aborts_before_any_commit() {
    for (const bool joiner_full : {true, false}) {
        Link link;
        (joiner_full ? link.joiner : link.admin).refuse_stage = true;
        CHECK(link.open());
        link.run();
        CHECK(link.admin_side.phase() != Phase::committed && link.joiner_side.phase() != Phase::committed);
        const auto& full = joiner_full ? link.j : link.a;
        CHECK(std::find(full.kinds.begin(), full.kinds.end(), Kind::prepared) == full.kinds.end());
        CHECK(std::find(link.a.kinds.begin(), link.a.kinds.end(), Kind::committed) == link.a.kinds.end());
        CHECK(std::find(link.j.kinds.begin(), link.j.kinds.end(), Kind::committed) == link.j.kinds.end());
    }
}

void lost_first_copy_of_every_frame() {
    Link link;
    link.deliver = [](Side, const qr::RadioFrame&, unsigned copy) { return copy != 0; };
    CHECK(link.open());
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
    GroupQrJoinConversation::Key atx{}, arx{}, jtx{}, jrx{};
    CHECK(link.admin_side.pair_keys(atx, arx) && link.joiner_side.pair_keys(jtx, jrx) && atx == jrx && arx == jtx);

    // The admin's last committed receipt is lost every time: the joiner's
    // repeats of its own committed receipt bring the admin's copies back.
    Link tail;
    tail.deliver = [](Side from, const qr::RadioFrame& f, unsigned copy) {
        return !(from == Side::admin && label(f) == static_cast<int>(Kind::committed) && copy < 3);
    };
    CHECK(tail.open());
    tail.run();
    CHECK(tail.admin_side.phase() == Phase::committed && tail.joiner_side.phase() == Phase::committed);
}

// I-392 (bench 2026-12-16): every quick copy of the admin's confirmation is
// lost (it went out while the joiner transmitted). Before, both boards stopped
// after four copies and the join failed at its deadline; now the slow copies
// carry on and the join finishes.
void lost_quick_copies_then_slow_repeats() {
    Link link;
    link.deliver = [](Side from, const qr::RadioFrame& f, unsigned copy) {
        return !(from == Side::admin && label(f) == static_cast<int>(Kind::confirmed) && copy < 4);
    };
    CHECK(link.open());
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
    CHECK((link.seen[{Side::admin, static_cast<int>(Kind::confirmed)}] >= 5));
    // Its quick copies are spread by the jitter: not every gap is the same.
    std::vector<std::uint64_t> sent;
    for (std::size_t i = 0; i < link.log.size(); ++i)
        if (link.log[i] == std::make_pair(Side::admin, static_cast<int>(Kind::confirmed))) sent.push_back(link.log_at[i]);
    std::vector<std::uint64_t> gaps;
    for (std::size_t i = 1; i < sent.size(); ++i) gaps.push_back(sent[i] - sent[i - 1]);
    CHECK(gaps.size() >= 4 && (gaps[1] != gaps[0] || gaps[2] != gaps[0]));
    // The joiner is heard, so the lost confirmation goes again soon (I-550).
    CHECK(gaps[0] >= 600 && gaps[0] < 3000);

    // Its quick and its sooner copies are all lost too: the slow ones carry on.
    Link slow;
    slow.deliver = [](Side from, const qr::RadioFrame& f, unsigned copy) {
        return !(from == Side::admin && label(f) == static_cast<int>(Kind::confirmed) && copy < 13);
    };
    CHECK(slow.open());
    slow.run();
    CHECK(slow.admin_side.phase() == Phase::committed && slow.joiner_side.phase() == Phase::committed);
    std::uint64_t before = 0, longest = 0;
    for (std::size_t i = 0; i < slow.log.size(); ++i) {
        if (slow.log[i] != std::make_pair(Side::admin, static_cast<int>(Kind::confirmed))) continue;
        if (before) longest = std::max(longest, slow.log_at[i] - before);
        before = slow.log_at[i];
    }
    CHECK(longest >= qr::kSlowCopyMs && longest < qr::kSlowCopyMs + qr::kCopyJitterMs + 200);
}

// I-392: frames sent in the same poll collide. With the random jitter on every
// repeat the two boards drift out of step and the join finishes.
void colliding_repeats_still_join() {
    for (std::uint8_t seed = 1; seed <= 8; ++seed) {
        Link link;
        link.collide = true;
        std::array<std::uint8_t, 8> skip{};
        for (std::uint8_t i = 0; i < seed; ++i) (void)link.ar.fill(skip.data(), skip.size());
        CHECK(link.open());
        link.run();
        CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
    }
}

void waits_for_both_approvals() {
    Link link;
    link.j.fingerprints_ok = false;
    link.a.transcript_ok = false;
    CHECK(link.open());
    link.run(30000);
    CHECK(link.joiner_side.phase() == Phase::admission);
    CHECK(link.j.fingerprint_asks > 0 && link.j.kinds.empty());
    CHECK(std::none_of(link.log.begin(), link.log.end(), [](const auto& e) {
        return e.first == Side::joiner && e.second == static_cast<int>(Kind::admission);
    }));
    link.j.fingerprints_ok = true;
    link.run(30000);
    CHECK(link.admin_side.phase() == Phase::confirmation && link.a.kinds.empty());
    CHECK(std::none_of(link.log.begin(), link.log.end(), [](const auto& e) {
        return e.first == Side::admin && e.second == static_cast<int>(Kind::confirmed);
    }));
    link.a.transcript_ok = true;
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
}

void noise_envelope() {
    std::array<std::uint8_t, 64> message{};
    message.fill(9);
    const auto scope = bytes<32>(5);
    qr::RadioFrame f{};
    CHECK(join::encode_noise(1, scope, message.data(), 48, f) && f.size == 88);
    CHECK(std::string_view(reinterpret_cast<const char*>(f.bytes.data()), 4) == "OTGN");
    CHECK(f.bytes[4] == 1 && f.bytes[5] == 1 && f.bytes[6] == static_cast<std::uint8_t>(Side::joiner) && f.bytes[7] == 0);
    join::NoiseFrame out{};
    CHECK(join::decode_noise(f.bytes.data(), f.size, out) && out.stage == 1 && out.scope == scope && out.size == 48);
    CHECK(join::encode_noise(2, scope, message.data(), 48, f) && f.size == 88 &&
          f.bytes[6] == static_cast<std::uint8_t>(Side::admin));
    CHECK(join::encode_noise(3, scope, message.data(), 64, f) && f.size == 104);
    CHECK(!join::encode_noise(3, scope, message.data(), 48, f) && !join::encode_noise(0, scope, message.data(), 48, f) &&
          !join::encode_noise(4, scope, message.data(), 48, f) && !join::encode_noise(1, scope, nullptr, 48, f));
    CHECK(join::encode_noise(3, scope, message.data(), 64, f));
    for (std::size_t i : {4u, 5u, 6u, 7u}) {
        auto bad = f;
        bad.bytes[i] ^= 1;
        CHECK(!join::decode_noise(bad.bytes.data(), bad.size, out));
    }
    CHECK(!join::decode_noise(f.bytes.data(), f.size - 1, out) && !join::decode_noise(f.bytes.data(), f.size + 1, out));
    CHECK(join::is_join_frame(f.bytes.data(), f.size));
    const std::array<std::uint8_t, 21> beacon{'O', 'T', 'L', 'T', 1};
    CHECK(!join::is_join_frame(beacon.data(), beacon.size()));
    const std::array<std::uint8_t, 8> pairing{'O', 'T', 0x10, 0x01};
    CHECK(!join::is_join_frame(pairing.data(), pairing.size()));

    // Frames that are not a QR join's go back to the caller untouched.
    Link link;
    CHECK(!link.admin_side.receive(beacon.data(), beacon.size()));
    CHECK(!link.joiner_side.receive(pairing.data(), pairing.size()));
}

void strangers_and_other_scopes_are_ignored() {
    Link link;
    CHECK(link.open());
    // A board with no invite of its own hears the joiner and stays idle.
    Port op{link.clock, Side::admin};
    Identity outsider{137};
    Random orand{9};
    GroupQrJoinConversation stranger{Side::admin, crypto, outsider, op, outsider, orand, bytes<16>(8)};
    bool hold_noise_two = true;
    link.deliver = [&](Side from, const qr::RadioFrame& f, unsigned) {
        if (from == Side::joiner) {
            CHECK(stranger.receive(f.bytes.data(), f.size));
            CHECK(stranger.phase() == Phase::idle);
        }
        return !(hold_noise_two && from == Side::admin && label(f) == 102);
    };
    // The joiner holds the verified Reply and waits for Noise 2. Noise 2 for
    // another scope is dropped without harm.
    link.run(2000);
    CHECK(link.joiner_side.phase() == Phase::handshake);
    std::array<std::uint8_t, 48> junk{};
    junk.fill(0x33);
    qr::RadioFrame other{};
    CHECK(join::encode_noise(2, bytes<32>(99), junk.data(), junk.size(), other));
    CHECK(link.joiner_side.receive(other.bytes.data(), other.size));
    CHECK(link.joiner_side.phase() == Phase::handshake);
    // So is a joiner-sent stage arriving back at the joiner.
    CHECK(join::encode_noise(1, link.joiner_side.scope(), junk.data(), junk.size(), other));
    CHECK(link.joiner_side.receive(other.bytes.data(), other.size));
    CHECK(link.joiner_side.phase() == Phase::handshake);
    hold_noise_two = false;
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
    CHECK(stranger.phase() == Phase::idle && outsider.noise_begins == 0);
}

void substituted_reply_is_refused() {
    Link link;
    std::optional<qr::RadioFrame> start;
    link.deliver = [&](Side from, const qr::RadioFrame& f, unsigned) {
        if (from == Side::joiner && label(f) == static_cast<int>(Kind::start)) start = f;
        return true;
    };
    CHECK(link.open());
    link.step(link.joiner_side, link.admin_side);
    CHECK(start.has_value());
    // The outsider signs a Reply to the real Start with fresh values.
    qr::Fresh fresh{bytes<32>(40), bytes<32>(41), bytes<16>(42)};
    qr::RadioFrame forged{};
    CHECK(qr::sign_reply(*start, fresh, crypto, outsider_id, forged));
    CHECK(link.joiner_side.receive(forged.bytes.data(), forged.size));
    CHECK(link.joiner_side.phase() == Phase::handshake);
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
}

void tampered_noise_ends_the_join_without_a_commit() {
    Link link;
    link.deliver = [](Side from, const qr::RadioFrame& f, unsigned) {
        return !(from == Side::admin && label(f) == 102);
    };
    CHECK(link.open());
    link.run(3000);
    // Hand the joiner a tampered Noise 2 for its live scope.
    std::array<std::uint8_t, 48> junk{};
    junk.fill(0x44);
    qr::RadioFrame bad{};
    CHECK(join::encode_noise(2, link.joiner_side.scope(), junk.data(), junk.size(), bad));
    CHECK(link.joiner_side.receive(bad.bytes.data(), bad.size));
    CHECK(link.joiner_side.phase() == Phase::failed);
    qr::RadioFrame none{};
    CHECK(!link.joiner_side.next(none));
    link.deliver = [](Side, const qr::RadioFrame&, unsigned) { return true; };
    link.run();
    CHECK(link.admin_side.phase() == Phase::failed && link.joiner_side.phase() == Phase::failed);
    CHECK(link.a.kinds.empty() && link.j.kinds.empty());
}

// D-353: a Noise frame of another version (or shape) is taken and dropped,
// never handed on to the QR frame parser; the join goes on.
void unreadable_noise_frame_is_dropped() {
    Link link;
    CHECK(link.open());
    link.run(2000);
    const auto before = link.admin_side.phase();
    CHECK(before != Phase::idle && before != Phase::failed);
    std::array<std::uint8_t, 60> newer{'O', 'T', 'G', 'N', 2};
    CHECK(link.admin_side.receive(newer.data(), newer.size()));
    std::array<std::uint8_t, 5> stub{'O', 'T', 'G', 'N', 1};
    CHECK(link.admin_side.receive(stub.data(), stub.size()));
    link.admin_side.service();
    CHECK(link.admin_side.phase() == before);
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
}

// D-353 (B2): a later admin (step 3, oldest 2) and a V1 joiner do not admit
// each other: both end the join at once, nothing is kept, and each says which
// board needs updating.
void out_of_window_join_ends_with_a_reason() {
    Link link;
    link.a.compatibility = {3, 2, 0};
    CHECK(link.open());
    link.run(60000);
    CHECK(link.admin_side.phase() == Phase::failed || link.admin_side.phase() == Phase::aborted);
    CHECK(link.joiner_side.phase() == Phase::failed || link.joiner_side.phase() == Phase::aborted);
    CHECK(link.admin_side.window() == qr::Window::partner_too_old);
    CHECK(link.joiner_side.window() == qr::Window::self_too_old);
    CHECK(link.joiner_side.peer_compatibility().step == 3);
    // #595 review: nothing durable at all: no receipt and no staged keys.
    CHECK(link.a.kinds.empty() && link.j.kinds.empty());
    CHECK(link.admin.stages == 0 && link.joiner.stages == 0);
    GroupQrJoinConversation::Key tx{}, rx{};
    CHECK(!link.admin_side.pair_keys(tx, rx) && !link.joiner_side.pair_keys(tx, rx));
    // Inside the window (a step-2 admin still serving step 1): the join commits.
    Link ok;
    ok.a.compatibility = {2, 1, 0x7fff};
    CHECK(ok.open());
    ok.run();
    CHECK(ok.admin_side.phase() == Phase::committed && ok.joiner_side.phase() == Phase::committed);
    CHECK(ok.joiner_side.peer_compatibility().features == 0x7fff && ok.admin_side.window() == qr::Window::ok);
}

void deadline_and_cancel() {
    // Silence after the handshake: both boards stop at the 3-minute invite
    // deadline with nothing durable.
    Link quiet;
    quiet.deliver = [](Side, const qr::RadioFrame& f, unsigned) { return label(f) > 100 || label(f) <= 2; };
    CHECK(quiet.open());
    quiet.run();
    CHECK(quiet.admin_side.phase() == Phase::failed && quiet.joiner_side.phase() == Phase::failed);
    CHECK(quiet.a.kinds.empty() && quiet.j.kinds.empty());
    CHECK(quiet.clock >= quiet.admin_timing.invitation_issued + qr::kInviteMs);

    // The joiner cancels during the transcript review: both boards keep an
    // aborted decision and nothing commits.
    Link cancel;
    cancel.j.transcript_ok = false;
    CHECK(cancel.open());
    cancel.run(30000);
    CHECK(cancel.joiner_side.phase() == Phase::confirmation);
    cancel.joiner_side.cancel();
    CHECK(cancel.joiner_side.phase() == Phase::aborted);
    cancel.run();
    CHECK(cancel.admin_side.phase() == Phase::aborted);
    CHECK(cancel.j.kinds == std::vector<Kind>({Kind::aborted}) && cancel.a.kinds == std::vector<Kind>({Kind::aborted}));
    GroupQrJoinConversation::Key tx{}, rx{};
    CHECK(!cancel.admin_side.pair_keys(tx, rx) && !cancel.joiner_side.pair_keys(tx, rx));
}

void replay_after_use_and_refusals() {
    Link link;
    std::optional<qr::RadioFrame> start;
    link.deliver = [&](Side from, const qr::RadioFrame& f, unsigned) {
        if (from == Side::joiner && label(f) == static_cast<int>(Kind::start) && !start) start = f;
        return true;
    };
    CHECK(link.open());
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && start.has_value());
    // The same Start replayed to a new admin conversation on the same board:
    // the invite is consumed, so nothing begins.
    Identity admin{21};
    Random again{5};
    GroupQrJoinConversation second{Side::admin, crypto, admin, link.a, admin, again, bytes<16>(6)};
    CHECK(second.receive(start->bytes.data(), start->size));
    CHECK(second.phase() == Phase::idle && admin.noise_begins == 0);

    // A roster that is no longer current refuses the Start too.
    Link stale;
    stale.a.admit = false;
    CHECK(stale.open());
    stale.run(20000);
    CHECK(stale.admin_side.phase() == Phase::idle && stale.joiner_side.phase() == Phase::handshake);

    // Opening refusals: wrong role, zero epoch, broken entropy, a second open.
    Link role;
    CHECK(!role.admin_side.open(role.invite, role.joiner_timing, 7) && role.admin_side.phase() == Phase::idle);
    Link epoch;
    CHECK(!epoch.joiner_side.open(epoch.invite, epoch.joiner_timing, 0) && epoch.joiner_side.phase() == Phase::failed);
    Link entropy;
    entropy.jr.broken = true;
    CHECK(!entropy.open() && entropy.joiner_side.phase() == Phase::failed && entropy.joiner.noise_begins == 0);
    Link twice;
    CHECK(twice.open() && !twice.open() && twice.joiner_side.phase() == Phase::handshake);
    // An admin board never joins its own invite.
    Port own{twice.clock, Side::joiner};
    Identity own_admin{21};
    Random r3{7};
    GroupQrJoinConversation self{Side::joiner, crypto, own_admin, own, own_admin, r3, bytes<16>(9)};
    CHECK(!self.open(twice.invite, twice.joiner_timing, 7) && own_admin.noise_begins == 0);
}

// ---- The board authority (step 2c part 2) over durable in-memory storage ----

class Kv final : public p::PersistentKvBackend {
public:
    using Error = p::PersistentKvBackendError;
    bool fail_next_commit{false};
    Error read_blob(const char*, const char* ns, const char* key, std::uint8_t* out, std::size_t capacity,
                    std::size_t& size) override {
        CHECK(std::string(ns) == "ot_group_qrr");
        const auto found = records_.find(key);
        if (found == records_.end()) return Error::not_found;
        size = found->second.size();
        if (size > capacity) return Error::invalid_argument;
        std::copy(found->second.begin(), found->second.end(), out);
        return Error::none;
    }
    Error write_blob(const char*, const char*, const char* key, const std::uint8_t* bytes, std::size_t size) override {
        staged_key_ = key;
        staged_.assign(bytes, bytes + size);
        return Error::none;
    }
    Error erase_key(const char*, const char*, const char*) override { return Error::invalid_argument; }
    Error commit(const char*, const char*) override {
        if (fail_next_commit) { fail_next_commit = false; staged_.clear(); return Error::io_failure; }
        records_[staged_key_] = staged_;
        staged_.clear();
        return Error::none;
    }
private:
    std::map<std::string, std::vector<std::uint8_t>> records_;
    std::string staged_key_;
    std::vector<std::uint8_t> staged_;
};

// The trusted display owner with its page approver (D-271: no button press).
// The approver answers for the page on screen `approve_after_ms` after it
// appears (the QR route's approver is automatic; a phone takes a moment).
class FakeReviewPort final : public se::EnrollmentSessionDevicePort {
public:
    explicit FakeReviewPort(const std::uint64_t& clock) : clock_(clock) {}
    std::uint64_t approve_after_ms{300};
    bool person{true};  // false: nothing is ever approved
    // An approval reported for the page before the one on screen (a stale
    // revision), or for another review context.
    bool stale_revision{false}, other_context{false};
    // I-201: like the board's input owner, a new review binds only after the
    // button has been up and settled for 40 ms since the last review let go.
    bool settle{false};
    bool refuse_code{false};  // the COMPARE CODE page is taken away (preempted): refused
    std::uint64_t button_held_until{0};  // a press held across the page change
    std::vector<se::FingerprintReviewFrame> frames;
    unsigned binds{}, releases{}, not_ready{};
    se::FingerprintReviewContext bound{};
    bool bind_context(const se::FingerprintReviewContext& c) override {
        if (bound.generation) return false;
        if (settle && (clock_ < released_at_ + 40 || clock_ < button_held_until + 40)) {
            ++not_ready;
            return false;
        }
        bound = c;
        ++binds;
        revision_ = 0;
        return true;
    }
    bool release_context(const se::FingerprintReviewContext& c) override {
        if (!(c == bound)) return false;
        bound = {};
        ++releases;
        released_at_ = clock_;
        return true;
    }
    se::FingerprintReviewSample sample() override {
        auto context = bound;
        if (other_context && approved()) ++context.request;
        const bool code = !frames.empty() &&
            frames.back().purpose == se::EnrollmentDisplayPurpose::transcript_confirmation;
        if (refuse_code && code && bound.generation && clock_ >= shown_at_ + 300)
            return {bound, clock_, revision_ + 1, false};  // the page is no longer the one on screen
        if (stale_revision && approved()) return {context, clock_, revision_ - 1, true};
        return {context, clock_, revision_, approved()};
    }
    bool show(const se::FingerprintReviewFrame& frame) override {
        se::EnrollmentReviewLayout layout{};
        CHECK(se::enrollment_review_layout(frame, layout) && se::enrollment_review_cells_valid(layout));
        frames.push_back(frame);
        revision_ = frame.revision;
        shown_at_ = clock_;
        return true;
    }
    std::string row(std::size_t frame, std::size_t r) const {
        se::EnrollmentReviewLayout layout{};
        CHECK(se::enrollment_review_layout(frames.at(frame), layout));
        return std::string(layout.text[r].data());
    }
private:
    // The approver answers only for the visible page, once it was shown.
    bool approved() const {
        if (!bound.generation || revision_ == 0) return false;
        return person && clock_ >= shown_at_ + approve_after_ms;
    }
    const std::uint64_t& clock_;
    std::uint64_t revision_{}, shown_at_{}, released_at_{};
};

class FakePorts final : public GroupQrJoinReviewPorts {
public:
    explicit FakePorts(FakeReviewPort& port) : port_(port) {}
    se::EnrollmentSessionDevicePort* open() override { ++opens; return &port_; }
    void close() override { ++closes; }
    unsigned opens{}, closes{};
private:
    FakeReviewPort& port_;
};

class BoardState final : public GroupQrJoinBoardState {
public:
    explicit BoardState(const std::uint64_t& clock) : clock_(clock) {}
    std::uint64_t now() const override { return clock_; }
    qr::LocalInvites issued_invites() const override { return issuer.view(); }
    const qr::DescriptorBytes* pending_join() const override { return pending ? &*pending : nullptr; }
    bool approve(qr::Review review, Side side, const qr::Descriptor& d, const r::PublicKey& peer,
                 const r::Digest& digest) const override {
        ++reviews;
        if (desk) return desk->approve({review, side, local, peer, digest, d.group, deadline});
        return review_ok;
    }
    bool successor_readback(const std::uint8_t* bytes, std::size_t size) const override {
        return !stored_successor.empty() && size == stored_successor.size() &&
               std::equal(bytes, bytes + size, stored_successor.begin());
    }
    std::vector<std::uint8_t> stored_successor;
    GroupQrJoinReviewDesk* desk{nullptr};
    r::PublicKey local{};
    std::uint64_t deadline{};
    qr::IssuedInvites issuer{};
    std::optional<qr::DescriptorBytes> pending;
    bool review_ok{true};
    mutable unsigned reviews{};
private:
    const std::uint64_t& clock_;
};

struct Boards {
    std::uint64_t clock{50000};
    Identity admin{21}, joiner{81};
    Random ar{11}, jr{12};
    Kv akv, jkv;
    BoardState as{clock}, js{clock};
    p::GroupQrReceipts arec{akv, admin.public_key()}, jrec{jkv, joiner.public_key()};
    GroupQrJoinBoardAuthority aa{Side::admin, admin.public_key(), crypto, as, arec};
    GroupQrJoinBoardAuthority ja{Side::joiner, joiner.public_key(), crypto, js, jrec};
    GroupQrJoinConversation admin_side{Side::admin, crypto, admin, aa, admin, ar, bytes<16>(13)};
    GroupQrJoinConversation joiner_side{Side::joiner, crypto, joiner, ja, joiner, jr, bytes<16>(14)};
    qr::DescriptorBytes invite{};
    qr::Descriptor issued{};
    qr::Timing joiner_timing{};
    r::Roster first{};

    Boards() {
        CHECK(arec.reopen() == p::GroupQrReceiptError::missing && jrec.reopen() == p::GroupQrReceiptError::missing);
        r::Roster current{};
        CHECK(r::create_first(0x0a0b0c0d01020304ULL, admin.public_key(), "Admin", r::LocationRule::off, current));
        CHECK(r::sign(current, admin));
        first = current;
        issued.admin = admin.public_key();
        issued.group = current.group_id;
        issued.roster_version = current.version;
        CHECK(r::roster_digest(current, crypto, issued.roster_digest));
        issued.invite_id = bytes<16>(91);
        issued.rule = current.location_rule;
        issued.label[0] = 'T';
        issued.label_bytes = 1;
        CHECK(as.issuer.issue(issued, {clock, clock}, clock, crypto, admin, invite));
        clock += 3000;
        js.pending = invite;  // the joiner board verified and claimed it
        joiner_timing = {clock, clock};
        admin.qr_only = joiner.qr_only = true;
    }
    static bool finished(const GroupQrJoinConversation& c) {
        return c.phase() == Phase::committed || c.phase() == Phase::aborted || c.phase() == Phase::failed;
    }
    static void exchange(GroupQrJoinConversation& from, GroupQrJoinConversation& to) {
        from.service();
        qr::RadioFrame f{};
        if (!from.next(f)) return;
        const auto air_version = opentrail::protocol::air::classify(f.bytes.data(), f.size);  // #584 review
        CHECK(air_version.family != opentrail::protocol::air::Family::unknown && !air_version.newer());
        from.sent(true);
        CHECK(to.receive(f.bytes.data(), f.size));
    }
    void run(std::uint64_t for_ms = 400000) {
        const auto end = clock + for_ms;
        while (clock < end && !(finished(admin_side) && finished(joiner_side))) {
            exchange(joiner_side, admin_side);
            exchange(admin_side, joiner_side);
            clock += 100;
        }
    }
    std::optional<qr::Retained> kept(Kv& kv, const Identity& id) {
        p::GroupQrReceipts fresh{kv, id.public_key()};
        const auto opened = fresh.reopen();
        CHECK(opened == p::GroupQrReceiptError::none || opened == p::GroupQrReceiptError::missing);
        return fresh.find(issued.invite_id);
    }
};

void board_join_commits_durably() {
    Boards b;
    CHECK(b.joiner_side.open(b.invite, b.joiner_timing, GroupQrJoinBoardAuthority::kFirstPairEpoch));
    b.run();
    CHECK(b.admin_side.phase() == Phase::committed && b.joiner_side.phase() == Phase::committed);
    CHECK(b.as.reviews >= 2 && b.js.reviews >= 2);
    const auto admin_kept = b.kept(b.akv, b.admin);
    const auto joiner_kept = b.kept(b.jkv, b.joiner);
    CHECK(admin_kept && admin_kept->decision.kind == Kind::committed && admin_kept->state.group == b.issued.group);
    CHECK(joiner_kept && joiner_kept->decision.kind == Kind::committed && joiner_kept->peer == b.admin.public_key());
    CHECK(!b.arec.fresh_unclaimed(b.issued.invite_id) && !b.jrec.fresh_unclaimed(b.issued.invite_id));

    // Roster N+1 on the admin board: the session shapes it, the board signs
    // and stores it, and membership holds only for the exact stored bytes.
    CHECK(b.admin_side.peer() == b.joiner.public_key() && b.joiner_side.peer() == b.admin.public_key());
    r::Roster next{};
    CHECK(!b.joiner_side.successor(b.first, "Member 2", next));
    CHECK(b.admin_side.successor(b.first, "Member 2", next) && next.version == 2 && next.member_count == 2);
    b.admin.qr_only = false;  // the board's typed roster signer, not the frame signer
    CHECK(r::sign(next, b.admin));
    std::array<std::uint8_t, r::kMaximumRosterBytes> wire{};
    const auto size = r::encode(next, wire.data(), wire.size());
    CHECK(size != 0);
    CHECK(!b.admin_side.membership(b.first, "Member 2", wire.data(), size));  // not stored yet
    b.as.stored_successor.assign(wire.begin(), wire.begin() + size);
    CHECK(!b.admin_side.membership(b.first, "Other", wire.data(), size));
    CHECK(b.admin_side.membership(b.first, "Member 2", wire.data(), size));
    CHECK(!b.admin_side.membership(b.first, "Member 2", wire.data(), size));  // once
}

void board_current_rules() {
    // Another pair epoch: the admin does not answer.
    Boards epoch;
    CHECK(epoch.joiner_side.open(epoch.invite, epoch.joiner_timing, 2));
    epoch.run(20000);
    CHECK(epoch.admin_side.phase() == Phase::idle && epoch.admin.noise_begins == 0);

    // The joiner's pending join ends (restart or timeout): its session cannot begin.
    Boards gone;
    CHECK(gone.joiner_side.open(gone.invite, gone.joiner_timing, 1));
    gone.js.pending.reset();
    gone.run(20000);
    CHECK(gone.joiner_side.phase() == Phase::handshake);
    CHECK(!gone.kept(gone.jkv, gone.joiner) && !gone.kept(gone.akv, gone.admin));

    // I-444 (bench 2026-12-21): the board opens the join in the same pass as
    // the phone's Join, with a clock reading 20 ms before the tap time its
    // timing names. The join opens and commits.
    Boards skew;
    skew.joiner_timing = {skew.clock + 20, skew.clock + 20};
    CHECK(skew.joiner_side.open(skew.invite, skew.joiner_timing, 1));
    skew.run();
    CHECK(skew.admin_side.phase() == Phase::committed && skew.joiner_side.phase() == Phase::committed);

    // The invite's 3 minutes are over before the Start arrives.
    Boards late;
    late.clock += qr::kInviteMs;
    CHECK(late.joiner_side.open(late.invite, {late.clock, late.clock}, 1));
    late.run(20000);
    CHECK(late.admin_side.phase() == Phase::idle);

    // Unit rules of the board authority.
    Boards u;
    CHECK(u.ja.issued_invites()[0].issued == nullptr && u.aa.issued_invites()[0].issued != nullptr);
    r::Digest out{};
    CHECK(!u.aa.verified_handshake(bytes<32>(1), bytes<32>(2), bytes<32>(3), out));
    CHECK(!u.aa.successor_readback(u.invite.bytes.data(), u.invite.size));
    CHECK(!u.aa.approve(qr::Review::fingerprints, Side::joiner, u.issued, u.joiner.public_key(), bytes<32>(4)));
    CHECK(u.aa.approve(qr::Review::fingerprints, Side::admin, u.issued, u.joiner.public_key(), bytes<32>(4)));
    CHECK(u.aa.current(u.issued, u.joiner.public_key(), 1));
    CHECK(!u.aa.current(u.issued, u.admin.public_key(), 1) && !u.aa.current(u.issued, u.joiner.public_key(), 2));
    CHECK(u.ja.current(u.issued, u.joiner.public_key(), 1) && !u.ja.current(u.issued, u.admin.public_key(), 1));
    auto changed = u.issued;
    changed.roster_version += 1;
    CHECK(!u.aa.current(changed, u.joiner.public_key(), 1) && !u.ja.current(changed, u.joiner.public_key(), 1));
    changed = u.issued;
    changed.invite_id[0] ^= 1;
    CHECK(!u.aa.current(changed, u.joiner.public_key(), 1) && !u.ja.current(changed, u.joiner.public_key(), 1));
    // A join that started inside the invite's window may finish after it
    // (bench 2026-12-21), up to kJoinMs past the invite's end; never later.
    u.clock += qr::kInviteMs;
    CHECK(u.aa.current(u.issued, u.joiner.public_key(), 1));
    u.clock += qr::kJoinMs;
    CHECK(!u.aa.current(u.issued, u.joiner.public_key(), 1));
}

// I-550: the board checks the running invite's signature once, not twice for
// every frame. Everything that can change is still read on every call.
void invite_signature_checked_once() {
    Boards b;
    const auto ask = [&](const GroupQrJoinBoardAuthority& board) {
        return board.current(b.issued, b.joiner.public_key(), 1);
    };
    auto before = crypto.verifies;
    for (int i = 0; i < 5; ++i) CHECK(ask(b.aa) && ask(b.ja));
    CHECK(crypto.verifies - before == 2);  // one on each board

    // Another byte, anywhere (the signature too) or another size is checked again and refused.
    const auto good = *b.js.pending;
    for (const std::size_t at : {std::size_t{12}, good.size - 1}) {
        b.js.pending = good;
        b.js.pending->bytes[at] ^= 1;
        CHECK(!ask(b.ja) && !ask(b.ja));
    }
    b.js.pending = good;
    b.js.pending->size -= 1;
    CHECK(!ask(b.ja));
    b.js.pending = good;
    CHECK(ask(b.ja));
    // Another group, joiner or epoch, and an invite no longer pending or
    // issued, are refused although its signature is known.
    auto other = b.issued;
    other.group ^= 1;
    CHECK(!b.ja.current(other, b.joiner.public_key(), 1) && !b.aa.current(other, b.joiner.public_key(), 1));
    CHECK(!b.ja.current(b.issued, b.admin.public_key(), 1) && !b.ja.current(b.issued, b.joiner.public_key(), 2));
    b.js.pending.reset();
    CHECK(!ask(b.ja));
    b.as.issuer = {};
    CHECK(!ask(b.aa));

    // A whole join: fewer checks than frames times three, and still committed.
    Boards whole;
    before = crypto.verifies;
    CHECK(whole.joiner_side.open(whole.invite, whole.joiner_timing, 1));
    whole.run();
    CHECK(whole.admin_side.phase() == Phase::committed && whole.joiner_side.phase() == Phase::committed);
    CHECK(crypto.verifies - before <= 40);
}

// I-550: Noise 3 goes once on a good link, and a lost one still comes back.
void noise_three_goes_again_only_when_needed() {
    Link link;
    CHECK(link.open());
    link.run();
    CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
    CHECK((link.seen[{Side::joiner, 103}] == 1));
    for (const unsigned lost : {1u, 2u, 3u}) {
        Link bad;
        bad.deliver = [lost](Side from, const qr::RadioFrame& f, unsigned copy) {
            return !(from == Side::joiner && label(f) == 103 && copy < lost);
        };
        const auto started = bad.clock;
        CHECK(bad.open());
        bad.run();
        CHECK(bad.admin_side.phase() == Phase::committed && bad.joiner_side.phase() == Phase::committed);
        const auto copies = bad.seen[{Side::joiner, 103}];
        CHECK(copies > lost && copies <= lost + 2);
        CHECK(bad.clock - started < 4000u * lost + 2000u);
    }
}

// I-550 (bench 2026-12-26): two boards with the times measured there. A pass
// takes time (phone commands, signatures, storage), a frame takes its airtime,
// a radio that sends or listens before sending hears nothing, and it holds one
// received frame until the next pass. The result is the time from the
// joiner's first frame until both boards have committed.
template<class AdminSide = GroupQrJoinConversation, class JoinerSide = GroupQrJoinConversation>
struct TimedJoin {
    Link link;  // its invite, ports and identities
    AdminSide admin{Side::admin, crypto, link.admin, link.a, link.admin, link.ar, bytes<16>(3)};
    JoinerSide joiner{Side::joiner, crypto, link.joiner, link.j, link.joiner, link.jr, bytes<16>(4)};
    // Loses a frame on the air: (sender, label, copy).
    std::function<bool(Side, int, unsigned)> lost = [](Side, int, unsigned) { return false; };
    std::uint32_t seed{1};
    unsigned frames{0}, missed{0};
    std::map<std::pair<Side, int>, unsigned> copies;
    std::string trace;

    struct Radio {
        std::uint64_t busy_until{0}, launch_at{0}, deaf_from{0}, deaf_until{0}, ends_at{0};
        std::optional<qr::RadioFrame> held, queued, air;
        se::GroupQrJoinPace pace;
    };
    Radio a, j;

    std::uint32_t random(std::uint32_t below) {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 16) % below;
    }
    static std::uint64_t receive_ms(const qr::RadioFrame& f) {
        return label(f) == 1 ? 1100 : label(f) == 2 ? 400 : label(f) > 100 ? 40 : 60;
    }
    template<class C>
    void poll(C& c, Radio& me, Radio& other) {
        const auto now = link.clock;
        if (me.air && now >= me.ends_at) {
            const auto frame = *me.air;
            me.air.reset();
            const auto key = std::make_pair(c.side(), label(frame));
            const bool deaf = other.deaf_until > me.deaf_from;  // it sent or listened meanwhile
            if (lost(c.side(), key.second, copies[key]++) || deaf || other.held) ++missed;
            else other.held = frame;
        }
        if (me.queued && now >= me.launch_at) {
            if (other.air && now > other.deaf_from) {  // the channel is busy: back off
                me.launch_at = now + 45 + random(220);
                me.deaf_until = now + 1;
                return;
            }
            me.air = me.queued;
            me.queued.reset();
            me.deaf_from = now;
            me.ends_at = me.deaf_until = now + 7 + me.air->size * 37 / 100;
            me.pace.launched(now);
            c.sent(true);
            ++frames;
            trace += (c.side() == Side::admin ? " A" : " J") + std::to_string(label(*me.air)) + "@" + std::to_string(now);
        }
        if (me.queued || me.air || now < me.busy_until) return;
        std::uint64_t cost = 25 + (random(100) < 45 ? 120 + random(120) : 0);  // a phone command
        if (me.held) {
            const auto frame = *me.held;
            me.held.reset();
            cost += receive_ms(frame);
            me.pace.received(now);
            CHECK(c.receive(frame.bytes.data(), frame.size));
        }
        const auto before = c.phase();
        c.service();
        if (c.phase() != before && c.phase() == decltype(before)::prepared) cost += 300;
        if (c.phase() != before && c.phase() == decltype(before)::committing) cost += 120;
        qr::RadioFrame out{};
        if (me.pace.may_launch(now) && c.next(out)) {
            me.queued = out;
            me.launch_at = now + cost;
        }
        me.busy_until = now + cost;
    }
    std::uint64_t run() {
        CHECK(joiner.open(link.invite, link.joiner_timing, 7));
        const auto started = link.clock;
        const auto done = [](const auto& c) { return c.phase() == std::decay_t<decltype(c.phase())>::committed; };
        while (!(done(admin) && done(joiner)) && link.clock - started < 60000) {
            poll(joiner, j, a);
            poll(admin, a, j);
            ++link.clock;
        }
        CHECK(done(admin) && done(joiner));
        return link.clock - started;
    }
};

struct Times { std::uint64_t mean, worst; };
template<class Join = TimedJoin<>>
Times timed(const std::function<bool(Side, int, unsigned)>& lost) {
    Times out{0, 0};
    constexpr std::uint32_t kRuns = 20;
    for (std::uint32_t seed = 1; seed <= kRuns; ++seed) {
        Join join;
        join.seed = seed * 7919u;
        std::array<std::uint8_t, 2> skip{};
        for (std::uint32_t i = 0; i < seed; ++i) (void)join.link.ar.fill(skip.data(), 2);
        join.lost = lost;
        const auto took = join.run();
        out.mean += took;
        out.worst = std::max(out.worst, took);
    }
    out.mean /= kRuns;
    return out;
}
const std::vector<std::pair<Side, int>> kEveryFrame{
    {Side::joiner, 1}, {Side::joiner, 101}, {Side::admin, 2}, {Side::admin, 102}, {Side::joiner, 103},
    {Side::joiner, 3}, {Side::admin, 3}, {Side::joiner, 4}, {Side::admin, 4}, {Side::joiner, 5}, {Side::admin, 5},
    {Side::joiner, 6}, {Side::admin, 6}};

// I-550: how long a join takes with the bench's times, without loss, with each
// frame lost once, and with the losses measured on 2026-12-26. Before, the
// same model took 17.5 s on average (21 s at most) for the joiner's lost
// admission; the boards took 16.8 s.
void one_lost_frame_costs_little() {
    const auto clean = timed<>([](Side, int, unsigned) { return false; });
    CHECK(clean.mean < 7500 && clean.worst < 9500);
    for (const auto& one : kEveryFrame) {
        const auto lost = timed<>([one](Side side, int kind, unsigned copy) {
            return side == one.first && kind == one.second && copy == 0;
        });
        CHECK(lost.mean < 12000 && lost.worst < 15000);
        // Once the handshake is over, a lost frame costs about 2 s.
        if (one.second >= 3 && one.second <= 6) CHECK(lost.mean < 9800 && lost.worst < 12500);
    }
    // Both admissions sent at the same moment, both lost.
    const auto both = timed<>([](Side, int kind, unsigned copy) { return kind == 3 && copy == 0; });
    CHECK(both.mean < 11000 && both.worst < 13500);
    // The boards take turns: each two-way frame goes from the joiner first, and
    // most joins then miss no frame at all.
    unsigned without_a_miss = 0;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        TimedJoin<> turns;
        turns.seed = seed * 7919u;
        (void)turns.run();
        if (turns.missed != 0) continue;
        ++without_a_miss;
        for (const int kind : {3, 4, 5, 6})
            CHECK(turns.trace.find(" J" + std::to_string(kind) + "@") <
                  turns.trace.find(" A" + std::to_string(kind) + "@"));
    }
    CHECK(without_a_miss >= 12);
}

// I-550: a frame that comes before the one this board misses is kept, asks for
// the missing one at once, and is used later through the same checks.
void early_frames_are_kept_and_checked() {
    const auto kind_of = [](Kind k) { return static_cast<int>(k); };
    for (const auto from : {Side::joiner, Side::admin}) {
        for (const auto missing : {Kind::admission, Kind::confirmed, Kind::prepared}) {
            const auto early = static_cast<Kind>(kind_of(missing) + 1);
            for (const bool forged : {false, true}) {
                Link link;
                auto& sender = from == Side::joiner ? link.joiner_side : link.admin_side;
                auto& reader = from == Side::joiner ? link.admin_side : link.joiner_side;
                auto& port = from == Side::joiner ? link.a : link.j;
                bool held_back = true;
                link.deliver = [&](Side side, const qr::RadioFrame& f, unsigned) {
                    return !(held_back && side == from && label(f) == kind_of(missing));
                };
                CHECK(link.open());
                while (!link.seen.count({from, kind_of(early)})) {
                    CHECK(link.clock < 60000);
                    if (forged) {
                        // The early frame itself is changed on the air.
                        bool arrives = false;
                        auto frame = link.take(sender, arrives);
                        if (frame && label(*frame) == kind_of(early)) frame->bytes[frame->size - 1] ^= 1;
                        if (frame && arrives) CHECK(reader.receive(frame->bytes.data(), frame->size));
                    } else {
                        link.step(sender, reader);
                    }
                    link.clock += 100;
                    if (link.seen.count({from, kind_of(early)})) break;
                    link.step(reader, sender);
                }
                // Nothing moved on: the reader waits where the missing frame is due.
                const auto waiting = reader.phase();
                const auto kept = port.kinds;
                reader.service();
                CHECK(reader.phase() == waiting && port.kinds == kept);
                CHECK(waiting == (missing == Kind::admission ? Phase::admission :
                                  missing == Kind::confirmed ? Phase::confirmation : Phase::prepared));
                // Its own frame goes again well before the usual 2.3 to 4 s.
                const auto own = std::make_pair(reader.side(), kind_of(missing));
                const auto sent_before = link.seen[own];
                const auto asked = link.clock;
                held_back = false;
                while (link.seen[own] == sent_before) {
                    CHECK(link.clock - asked <= 700);
                    link.clock += 100;
                    link.step(reader, sender);
                }
                link.run(30000);
                CHECK(link.admin_side.phase() == Phase::committed && link.joiner_side.phase() == Phase::committed);
                CHECK(link.clock - asked < (forged ? 8000u : 5000u));
                CHECK(link.a.kinds == std::vector<Kind>({Kind::prepared, Kind::committed}) && link.j.kinds == link.a.kinds);
                // A true early frame was used; a changed one was not and had to come again.
                if (forged) CHECK((link.seen[{from, kind_of(early)}] >= 2));
            }
        }
    }

    // False early frames alone never move the join on, and make the board send
    // no more than its bounded copies.
    Link flood;
    flood.deliver = [](Side side, const qr::RadioFrame& f, unsigned) {
        return !(side == Side::joiner && label(f) == static_cast<int>(Kind::admission));
    };
    CHECK(flood.open());
    while (flood.admin_side.phase() != Phase::admission) flood.run(100);
    for (const auto kind : {Kind::confirmed, Kind::prepared, Kind::committed}) {
        for (int i = 0; i < 200; ++i) {
            qr::RadioFrame f{};
            f.size = kind == Kind::confirmed ? 104 : 168;
            std::copy_n("OTGJ", 4, f.bytes.begin());
            f.bytes[4] = flood.invite.bytes[4];
            f.bytes[5] = static_cast<std::uint8_t>(kind);
            f.bytes[6] = static_cast<std::uint8_t>(Side::joiner);
            f.bytes[20] = static_cast<std::uint8_t>(i);
            CHECK(flood.admin_side.receive(f.bytes.data(), f.size));
            flood.admin_side.service();
            qr::RadioFrame out{};
            if (flood.admin_side.next(out)) {
                flood.admin_side.sent(true);
                ++flood.seen[{Side::admin, label(out)}];
            }
            flood.clock += 100;
        }
    }
    CHECK(flood.admin_side.phase() == Phase::admission && flood.a.kinds.empty() && flood.a.transcript_asks == 0);
    CHECK((flood.seen[{Side::admin, static_cast<int>(Kind::admission)}] <= 1 + 4 + qr::Copies::kSoonerCopies + 60 / 8));
}

// I-550: the spacing of join frames and what waits for a join.
void join_pace() {
    using Pace = se::GroupQrJoinPace;
    Pace pace;
    CHECK(pace.may_launch(0) && !pace.exchanging(0) && !pace.lets_groups_send(1000000));
    pace.received(1000);
    CHECK(pace.may_launch(1000) && pace.exchanging(1000));
    pace.launched(1200);
    CHECK(!pace.may_launch(1200) && !pace.may_launch(1200 + Pace::kFrameGapMs - 1));
    CHECK(pace.may_launch(1200 + Pace::kFrameGapMs));
    CHECK(!pace.may_launch(1100) && pace.exchanging(1100));  // an older clock reading
    CHECK(pace.exchanging(1200 + Pace::kExchangeMs - 1) && !pace.exchanging(1200 + Pace::kExchangeMs));
    CHECK(!pace.lets_groups_send(1000000));  // a join that stands still still holds group messages
    pace.launched(5000);
    pace.finished(5100);
    CHECK(!pace.exchanging(5100) && !pace.lets_groups_send(5100 + Pace::kQuietAfterMs - 1));
    CHECK(pace.lets_groups_send(5100 + Pace::kQuietAfterMs));
    pace.reset();
    CHECK(pace.may_launch(0) && !pace.lets_groups_send(1000000));

    // The work after a join waits for the last receipt, but not for long.
    CHECK(!pace.last_receipt_first(false, 100));
    CHECK(pace.last_receipt_first(true, 100) && pace.last_receipt_first(true, 100 + Pace::kLastReceiptMs - 1));
    CHECK(!pace.last_receipt_first(true, 100 + Pace::kLastReceiptMs) && !pace.last_receipt_first(false, 200));

    // As on the bench: the admin's committed receipt is still in its radio
    // queue when the joiner's arrives. The admin is done and owes that frame.
    Link link;
    CHECK(link.open());
    while (link.admin_side.phase() != Phase::committing) {
        CHECK(!link.admin_side.owes_last_receipt() && link.clock < 100000);
        link.step(link.joiner_side, link.admin_side);
        link.admin_side.service();
        if (link.admin_side.phase() == Phase::committing) break;
        link.step(link.admin_side, link.joiner_side);
        link.clock += 100;
    }
    qr::RadioFrame last{};
    for (int i = 0; i < 100 && link.admin_side.phase() != Phase::committed; ++i) {
        // Only its earlier frames go out; the committed receipt stays queued.
        link.admin_side.service();
        if (link.admin_side.next(last)) {
            const bool held = label(last) == static_cast<int>(Kind::committed);
            link.admin_side.sent(!held);
            if (!held) CHECK(link.joiner_side.receive(last.bytes.data(), last.size));
        }
        link.step(link.joiner_side, link.admin_side);
        link.clock += 100;
    }
    link.admin_side.service();
    CHECK(link.admin_side.phase() == Phase::committed && link.admin_side.owes_last_receipt());
    CHECK(link.joiner_side.phase() == Phase::committing);
    CHECK(link.admin_side.next(last) && label(last) == static_cast<int>(Kind::committed));
    link.admin_side.sent(true);
    CHECK(!link.admin_side.owes_last_receipt());
    CHECK(link.joiner_side.receive(last.bytes.data(), last.size));
    link.joiner_side.service();
    CHECK(link.joiner_side.phase() == Phase::committed);
}

// Bench 2026-12-21 (owner rule): the invite's 3 minutes bound only the start
// of a join. The person scanned late (10 s left) and each board's review took
// 20 s: the join passes the invite's end in confirmation and still commits.
void started_join_outlives_invite() {
    Boards b;
    const auto invite_end = b.clock - 3000 + qr::kInviteMs;  // the admin issued it 3 s before
    b.clock = invite_end - 10000;
    b.joiner_timing = {b.clock, b.clock};
    FakeReviewPort aport{b.clock}, jport{b.clock};
    aport.approve_after_ms = jport.approve_after_ms = 20000;
    FakePorts aports{aport}, jports{jport};
    GroupQrJoinReviewDesk adesk{aports, bytes<16>(25)}, jdesk{jports, bytes<16>(26)};
    b.as.desk = &adesk;
    b.js.desk = &jdesk;
    b.as.local = b.admin.public_key();
    b.js.local = b.joiner.public_key();
    b.as.deadline = b.js.deadline = b.clock + qr::kJoinMs;
    CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
    bool passed_in_confirmation = false;
    const auto end = b.clock + qr::kJoinMs + 10000;
    while (b.clock < end && !(Boards::finished(b.admin_side) && Boards::finished(b.joiner_side))) {
        adesk.poll();
        jdesk.poll();
        Boards::exchange(b.joiner_side, b.admin_side);
        Boards::exchange(b.admin_side, b.joiner_side);
        if (b.clock >= invite_end && b.admin_side.phase() == Phase::confirmation) passed_in_confirmation = true;
        b.clock += 100;
    }
    CHECK(passed_in_confirmation);
    CHECK(b.admin_side.phase() == Phase::committed && b.joiner_side.phase() == Phase::committed);
    CHECK(b.clock > invite_end && b.admin_side.deadline() > invite_end && b.joiner_side.deadline() > invite_end);
    const auto admin_kept = b.kept(b.akv, b.admin), joiner_kept = b.kept(b.jkv, b.joiner);
    CHECK(admin_kept && admin_kept->decision.kind == Kind::committed);
    CHECK(joiner_kept && joiner_kept->decision.kind == Kind::committed);

    // Its own limit still ends it: a joiner gone silent after the handshake
    // fails at kJoinMs past the start, not before and not never.
    Boards q;
    q.clock = invite_end - 10000;
    q.joiner_timing = {q.clock, q.clock};
    const auto opened = q.clock;
    CHECK(q.joiner_side.open(q.invite, q.joiner_timing, 1));
    // The Start and the admin's reply only; then the joiner is gone.
    for (int i = 0; i < 2; ++i) { Boards::exchange(q.joiner_side, q.admin_side); Boards::exchange(q.admin_side, q.joiner_side); q.clock += 100; }
    CHECK(q.admin_side.phase() == Phase::handshake);
    while (q.clock < opened + qr::kJoinMs + 5000 && q.admin_side.phase() != Phase::failed) {
        q.admin_side.service();
        q.clock += 100;
    }
    CHECK(q.admin_side.phase() == Phase::failed && q.clock >= invite_end && q.clock >= opened + qr::kJoinMs - 1000);
    CHECK(!q.kept(q.akv, q.admin));
}

// I-112: a copy the radio dropped before launch does not count; it is offered
// again at once, and a launched copy waits for the copy spacing.
void dropped_copy_is_offered_again() {
    Link link;
    CHECK(link.open());
    qr::RadioFrame first{}, again{}, later{};
    CHECK(link.joiner_side.next(first) && label(first) == static_cast<int>(Kind::start));
    link.joiner_side.sent(false);
    CHECK(link.joiner_side.next(again) && again.size == first.size &&
          std::equal(first.bytes.begin(), first.bytes.begin() + first.size, again.bytes.begin()));
    link.joiner_side.sent(true);
    CHECK(link.joiner_side.next(later) && label(later) == 101);  // Noise 1 follows the launched Start
    link.joiner_side.sent(true);
    CHECK(!link.joiner_side.next(later));  // the next Start copy waits 5 s
}

void review_screens_and_gestures() {
    std::uint64_t clock = 1000;
    FakeReviewPort port{clock};
    const auto local = bytes<32>(1), peer = bytes<32>(2);
    const auto value = bytes<32>(3);
    const se::FingerprintReviewContext context{bytes<16>(4), 1, 1};
    const GroupQrJoinReview::Request fingerprints{qr::Review::fingerprints, Side::admin, local, peer, value, 0x55, 60000};
    {
        GroupQrJoinReview review{port, context, fingerprints};
        CHECK(review.begin() && review.state() == GroupQrJoinReview::State::showing);
        CHECK(port.frames.size() == 1 && !port.frames[0].peer_page);
        CHECK(port.row(0, 0) == "MY ID         INVITER" && port.row(0, 7) == "NOTHING TO PRESS");
        CHECK(std::string(port.frames[0].digits[0].data(), 16) == "0213243546576879");  // this board's key
        for (int i = 0; i < 40 && port.frames.size() < 2; ++i) { clock += 100; review.poll(); }
        CHECK(port.frames.size() == 2 && port.frames[1].peer_page);
        CHECK(port.row(1, 0) == "PEER ID       INVITER" && port.row(1, 7) == "APPROVE ON PHONE");
        CHECK(std::string(port.frames[1].digits[0].data(), 16) == "031425364758697A");  // the other board's key
        CHECK(review.state() == GroupQrJoinReview::State::showing);
        for (int i = 0; i < 40 && review.state() == GroupQrJoinReview::State::showing; ++i) { clock += 100; review.poll(); }
        CHECK(review.state() == GroupQrJoinReview::State::approved && review.approves(fingerprints));
        auto other = fingerprints;
        other.value[0] ^= 1;
        CHECK(!review.approves(other));
        other = fingerprints;
        other.side = Side::joiner;
        CHECK(!review.approves(other));
    }
    CHECK(port.binds == 1 && port.releases == 1);

    // The transcript code: same 8 digits on both boards, MEMBER on the joiner.
    port.frames.clear();
    const GroupQrJoinReview::Request transcript{qr::Review::transcript, Side::joiner, peer, local, value, 0x55, 60000};
    {
        GroupQrJoinReview review{port, {bytes<16>(4), 2, 2}, transcript};
        CHECK(review.begin() && port.frames.size() == 1);
        CHECK(port.row(0, 0) == "COMPARE CODE   MEMBER" && port.row(0, 3) == "04152637");
        CHECK(std::string(GroupQrJoinReview::code(value).data(), 8) == "04152637");
        for (int i = 0; i < 40 && review.state() == GroupQrJoinReview::State::showing; ++i) { clock += 100; review.poll(); }
        CHECK(review.approves(transcript));
    }
    // D-271: no approval never approves; the page keeps waiting, whatever the
    // button does (it is not asked).
    port.person = false;
    {
        GroupQrJoinReview review{port, {bytes<16>(4), 9, 2}, transcript};
        CHECK(review.begin());
        port.button_held_until = clock + 1500;
        for (int i = 0; i < 30; ++i) { clock += 100; review.poll(); }
        CHECK(review.state() == GroupQrJoinReview::State::showing && !review.approves(transcript));
        port.button_held_until = 0;
    }
    port.person = true;
    // An approval already there when the page is drawn counts only from the
    // first poll after the page is visible, never at the draw itself.
    port.approve_after_ms = 0;
    {
        GroupQrJoinReview review{port, {bytes<16>(4), 3, 2}, transcript};
        CHECK(review.begin() && review.state() == GroupQrJoinReview::State::showing && !review.approves(transcript));
        clock += 100;
        review.poll();
        CHECK(review.state() == GroupQrJoinReview::State::approved && review.approves(transcript));
    }
    port.approve_after_ms = 300;
    // An approval reported for a stale page revision or another review
    // context refuses the review instead of approving it.
    for (const bool stale : {true, false}) {
        (stale ? port.stale_revision : port.other_context) = true;
        GroupQrJoinReview review{port, {bytes<16>(4), stale ? 4u : 5u, 2}, transcript};
        CHECK(review.begin());
        for (int i = 0; i < 10 && review.state() == GroupQrJoinReview::State::showing; ++i) { clock += 100; review.poll(); }
        CHECK(review.state() == GroupQrJoinReview::State::refused && !review.approves(transcript));
        port.stale_revision = port.other_context = false;
    }
    // The join's deadline ends the review, even with the approval arriving then.
    port.approve_after_ms = 500;
    {
        auto late = transcript;
        late.deadline_ms = clock + 500;
        GroupQrJoinReview review{port, {bytes<16>(4), 10, 2}, late};
        CHECK(review.begin());
        for (int i = 0; i < 30; ++i) { clock += 100; review.poll(); }
        CHECK(review.state() == GroupQrJoinReview::State::refused && !review.approves(late));
    }
    port.approve_after_ms = 300;
    // Bad requests never bind the display.
    const auto binds = port.binds;
    auto bad = transcript;
    bad.peer = bad.local;
    GroupQrJoinReview refused{port, {bytes<16>(4), 11, 2}, bad};
    CHECK(!refused.begin() && refused.state() == GroupQrJoinReview::State::refused && port.binds == binds);

    // The desk asks once, answers only from the review shown, and moves on.
    FakePorts ports{port};
    GroupQrJoinReviewDesk desk{ports, bytes<16>(5)};
    CHECK(!desk.approve(fingerprints) && ports.opens == 0);
    desk.poll();
    CHECK(ports.opens == 1 && desk.showing() && !desk.approve(fingerprints));
    for (int i = 0; i < 80 && !desk.approve(fingerprints); ++i) { clock += 100; desk.poll(); }
    CHECK(desk.approve(fingerprints) && !desk.approve(transcript));
    desk.poll();
    CHECK(ports.opens == 2 && ports.closes == 1);
    for (int i = 0; i < 80 && !desk.approve(transcript); ++i) { clock += 100; desk.poll(); }
    CHECK(desk.approve(transcript) && !desk.refused());
    desk.reset();
    CHECK(ports.closes == 2 && port.releases == port.binds);
}

void join_with_board_reviews() {
    Boards b;
    FakeReviewPort aport{b.clock}, jport{b.clock};
    FakePorts aports{aport}, jports{jport};
    GroupQrJoinReviewDesk adesk{aports, bytes<16>(21)}, jdesk{jports, bytes<16>(22)};
    b.as.desk = &adesk;
    b.js.desk = &jdesk;
    b.as.local = b.admin.public_key();
    b.js.local = b.joiner.public_key();
    b.as.deadline = b.clock - 3000 + qr::kInviteMs;  // the admin issued the invite 3 s earlier
    b.js.deadline = b.joiner_timing.invitation_issued + qr::kInviteMs;
    CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
    const auto end = b.clock + 200000;
    while (b.clock < end && !(Boards::finished(b.admin_side) && Boards::finished(b.joiner_side))) {
        adesk.poll();
        jdesk.poll();
        Boards::exchange(b.joiner_side, b.admin_side);
        Boards::exchange(b.admin_side, b.joiner_side);
        b.clock += 100;
    }
    CHECK(b.admin_side.phase() == Phase::committed && b.joiner_side.phase() == Phase::committed);
    // Each board showed MY ID, PEER ID and the code; the codes match.
    CHECK(aport.frames.size() == 3 && jport.frames.size() == 3);
    CHECK(aport.row(0, 0) == "MY ID         INVITER" && jport.row(0, 0) == "MY ID          MEMBER");
    CHECK(aport.frames[0].digits == jport.frames[1].digits && jport.frames[0].digits == aport.frames[1].digits);
    CHECK(aport.row(2, 3) == jport.row(2, 3) && aport.row(2, 0) == "COMPARE CODE  INVITER");
    CHECK(aport.frames[2].group == b.issued.group);

    // A person who never confirms: no frame past the handshake, nothing kept.
    Boards quiet;
    FakeReviewPort qport{quiet.clock}, rport{quiet.clock};
    qport.person = rport.person = false;
    FakePorts qports{qport}, rports{rport};
    GroupQrJoinReviewDesk qdesk{qports, bytes<16>(23)}, rdesk{rports, bytes<16>(24)};
    quiet.as.desk = &qdesk;
    quiet.js.desk = &rdesk;
    quiet.as.local = quiet.admin.public_key();
    quiet.js.local = quiet.joiner.public_key();
    quiet.as.deadline = quiet.js.deadline = quiet.clock + qr::kInviteMs;
    CHECK(quiet.joiner_side.open(quiet.invite, quiet.joiner_timing, 1));
    const auto stop = quiet.clock + 200000;
    while (quiet.clock < stop && !(Boards::finished(quiet.admin_side) && Boards::finished(quiet.joiner_side))) {
        qdesk.poll();
        rdesk.poll();
        Boards::exchange(quiet.joiner_side, quiet.admin_side);
        Boards::exchange(quiet.admin_side, quiet.joiner_side);
        quiet.clock += 100;
    }
    CHECK(quiet.admin_side.phase() == Phase::failed && quiet.joiner_side.phase() == Phase::failed);
    CHECK(qport.frames.size() == 1 && rport.frames.size() == 1);  // MY ID only
    CHECK(!quiet.kept(quiet.akv, quiet.admin) && !quiet.kept(quiet.jkv, quiet.joiner));
}

void board_review_and_storage_failures() {
    // Until the board review exists (step 2d) the port refuses: nothing is
    // signed past the handshake and nothing becomes durable.
    Boards refused;
    refused.as.review_ok = refused.js.review_ok = false;
    CHECK(refused.joiner_side.open(refused.invite, refused.joiner_timing, 1));
    refused.run();
    CHECK(refused.admin_side.phase() == Phase::failed && refused.joiner_side.phase() == Phase::failed);
    CHECK(!refused.kept(refused.akv, refused.admin) && !refused.kept(refused.jkv, refused.joiner));
    CHECK(refused.as.reviews > 0 && refused.js.reviews > 0);

    // The admin's prepared write fails: it keeps nothing, never sends a
    // prepared receipt, and neither board commits.
    Boards cut;
    cut.akv.fail_next_commit = true;
    CHECK(cut.joiner_side.open(cut.invite, cut.joiner_timing, 1));
    cut.run();
    CHECK(cut.admin_side.phase() == Phase::failed && cut.joiner_side.phase() == Phase::failed);
    CHECK(!cut.kept(cut.akv, cut.admin));
    const auto joiner_kept = cut.kept(cut.jkv, cut.joiner);
    CHECK(!joiner_kept || joiner_kept->decision.kind == Kind::prepared);  // never committed
}


// A display that never becomes available: every bind is refused (I-552).
class DeadDisplayPort final : public se::EnrollmentSessionDevicePort {
public:
    bool bind_context(const se::FingerprintReviewContext&) override { ++asks; return false; }
    bool release_context(const se::FingerprintReviewContext&) override { return true; }
    se::FingerprintReviewSample sample() override { return {}; }
    bool show(const se::FingerprintReviewFrame&) override { CHECK(false); return false; }
    unsigned asks{};
};
class DeadPorts final : public GroupQrJoinReviewPorts {
public:
    se::EnrollmentSessionDevicePort* open() override { return &port; }
    void close() override {}
    DeadDisplayPort port;
};
// As the board runtime on a board without a display: a fresh port per review.
class NoDisplayPorts final : public GroupQrJoinReviewPorts {
public:
    explicit NoDisplayPorts(const std::uint64_t& clock) : clock_(clock) {}
    se::EnrollmentSessionDevicePort* open() override { ++opens; return &port.emplace(clock_); }
    void close() override { ++closes; port.reset(); }
    std::optional<se::NoDisplayReviewPort> port;
    unsigned opens{}, closes{};
private:
    const std::uint64_t& clock_;
};
void run_reviewed(Boards&, std::uint64_t&, GroupQrJoinConversation&, GroupQrJoinConversation&,
                  GroupQrJoinReviewDesk&, GroupQrJoinReviewDesk&);
void attach_reviews(Boards&, GroupQrJoinReviewDesk&, GroupQrJoinReviewDesk&);

// I-552 (bench 2026-12-26): a whole join whose admin board has no display.
void join_on_a_board_without_a_display() {
    // What the bench saw: a review that waits for a display that never comes.
    // The admin stops after the handshake and only the invite's end ends it.
    {
        Boards b;
        std::uint64_t now = b.clock;
        FakeReviewPort jport{now};
        DeadPorts aports;
        FakePorts jports{jport};
        GroupQrJoinReviewDesk adesk{aports, bytes<16>(41)}, jdesk{jports, bytes<16>(42)};
        attach_reviews(b, adesk, jdesk);
        CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
        for (int i = 0; i < 300; ++i) {
            now = b.clock;
            adesk.poll();
            jdesk.poll();
            Boards::exchange(b.joiner_side, b.admin_side);
            Boards::exchange(b.admin_side, b.joiner_side);
            b.clock += 100;
        }
        CHECK(b.admin_side.phase() == Phase::admission && aports.port.asks > 100);
        CHECK(adesk.not_ready() && !adesk.refused());  // the board logs this wait
        adesk.reset();
        CHECK(!adesk.not_ready());
    }
    // Each side in turn without a display, then both.
    for (const int without : {1, 2, 3}) {
        Boards b;
        std::uint64_t now = b.clock;
        FakeReviewPort aport{now}, jport{now};
        aport.settle = jport.settle = true;
        FakePorts ashown{aport}, jshown{jport};
        NoDisplayPorts anone{now}, jnone{now};
        const bool a = without & 1, j = without & 2;
        GroupQrJoinReviewDesk adesk{a ? static_cast<GroupQrJoinReviewPorts&>(anone) : ashown, bytes<16>(43)};
        GroupQrJoinReviewDesk jdesk{j ? static_cast<GroupQrJoinReviewPorts&>(jnone) : jshown, bytes<16>(44)};
        attach_reviews(b, adesk, jdesk);
        CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
        run_reviewed(b, now, b.admin_side, b.joiner_side, adesk, jdesk);
        CHECK(b.admin_side.phase() == Phase::committed && b.joiner_side.phase() == Phase::committed);
        const auto admin_kept = b.kept(b.akv, b.admin);
        const auto joiner_kept = b.kept(b.jkv, b.joiner);
        CHECK(admin_kept && admin_kept->decision.kind == Kind::committed && admin_kept->peer == b.joiner.public_key());
        CHECK(joiner_kept && joiner_kept->decision.kind == Kind::committed && joiner_kept->peer == b.admin.public_key());
        // Both reviews ran (identities, then the code), and nothing was drawn.
        CHECK(!a || (anone.opens == 2 && anone.closes == 2 && aport.frames.empty()));
        CHECK(!j || (jnone.opens == 2 && jnone.closes == 2 && jport.frames.empty()));
        CHECK(a || aport.frames.size() == 3);
        CHECK(j || jport.frames.size() == 3);
    }
    // A joiner that refuses the code still ends the join on both boards.
    {
        Boards b;
        std::uint64_t now = b.clock;
        FakeReviewPort jport{now};
        jport.refuse_code = true;
        NoDisplayPorts aports{now};
        FakePorts jports{jport};
        GroupQrJoinReviewDesk adesk{aports, bytes<16>(45)}, jdesk{jports, bytes<16>(46)};
        attach_reviews(b, adesk, jdesk);
        CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
        run_reviewed(b, now, b.admin_side, b.joiner_side, adesk, jdesk);
        CHECK(b.admin_side.phase() == Phase::aborted && b.joiner_side.phase() == Phase::aborted);
    }
    // The pass covers exactly the request asked about, inside its deadline.
    std::uint64_t clock = 1000;
    NoDisplayPorts ports{clock};
    GroupQrJoinReviewDesk desk{ports, bytes<16>(47)};
    const GroupQrJoinReview::Request asked{qr::Review::fingerprints, Side::admin, bytes<32>(1), bytes<32>(2),
                                           bytes<32>(3), 0x55, 90000};
    CHECK(!desk.approve(asked));  // never before its review ran
    for (int i = 0; i < 5 && !desk.approve(asked); ++i) { clock += 100; desk.poll(); }
    CHECK(desk.approve(asked) && !desk.refused());
    for (int field = 0; field < 7; ++field) {
        auto other = asked;
        if (field == 0) other.review = qr::Review::transcript;
        if (field == 1) other.side = Side::joiner;
        if (field == 2) other.local = bytes<32>(9);
        if (field == 3) other.peer = bytes<32>(9);
        if (field == 4) other.value = bytes<32>(9);
        if (field == 5) other.group = 0x56;
        if (field == 6) other.deadline_ms = 90001;
        CHECK(!desk.approve(other));
    }
    desk.reset();
    auto late = asked;
    late.deadline_ms = clock;
    CHECK(!desk.approve(late));
    for (int i = 0; i < 5; ++i) { desk.poll(); CHECK(!desk.approve(late)); }
    CHECK(desk.refused());
    desk.reset();
    auto bad = asked;
    bad.peer = bad.local;
    CHECK(!desk.approve(bad));
    desk.poll();
    CHECK(desk.refused() && !desk.approve(bad));
    desk.reset();
    CHECK(ports.opens == ports.closes);
    // The port itself: one use, pages in order, nothing approved before a page.
    se::NoDisplayReviewPort port{clock};
    const se::FingerprintReviewContext context{bytes<16>(4), 1, 1};
    CHECK(!port.bind_context({}) && !port.show({}) && port.bind_context(context) && !port.sample().approved);
    CHECK(!port.show({}) && !port.release_context({bytes<16>(4), 2, 1}));
    CHECK(port.release_context(context) && !port.bind_context(context));
}

// I-201 (bench 2026-12-02): the board's input owner wants a settled button
// release after the PEER ID review lets go, so the COMPARE CODE review cannot
// bind in the same poll. That is not a refusal: the desk asks again, and a
// press held across the page change neither confirms nor cancels (D-271: the
// button only delays the next review; the approver confirms).
void code_page_waits_for_the_button_owner() {
    std::uint64_t clock = 1000;
    FakeReviewPort port{clock};
    port.settle = true;
    FakePorts ports{port};
    GroupQrJoinReviewDesk desk{ports, bytes<16>(6)};
    const auto local = bytes<32>(1), peer = bytes<32>(2), value = bytes<32>(3);
    const GroupQrJoinReview::Request fingerprints{qr::Review::fingerprints, Side::joiner, local, peer, value, 0x55, 90000};
    const GroupQrJoinReview::Request transcript{qr::Review::transcript, Side::joiner, local, peer, value, 0x55, 90000};
    for (const bool held : {false, true}) {
        port.frames.clear();
        CHECK(!desk.approve(fingerprints));
        desk.poll();
        for (int i = 0; i < 80 && !desk.approve(fingerprints); ++i) { clock += 100; desk.poll(); }
        CHECK(desk.approve(fingerprints) && port.frames.size() == 2);
        if (held) port.button_held_until = clock + 2000;  // pressed again as the page changes
        const auto waits = port.not_ready;
        CHECK(!desk.approve(transcript));
        desk.poll();  // the poll that gives PEER ID back: the owner is not ready yet
        CHECK(port.not_ready == waits + 1 && !desk.refused() && !desk.showing() && port.frames.size() == 2);
        for (int i = 0; i < 40 && !desk.showing(); ++i) {
            clock += 100;
            desk.poll();
            CHECK(!desk.refused());
        }
        CHECK(desk.showing() && desk.shown() == qr::Review::transcript && port.frames.size() == 3);
        CHECK(port.row(2, 0) == "COMPARE CODE   MEMBER");
        CHECK(!held || clock >= port.button_held_until + 40);  // shown only after the held press ended
        for (int i = 0; i < 80 && !desk.approve(transcript); ++i) { clock += 100; desk.poll(); }
        CHECK(desk.approve(transcript) && !desk.refused());
        desk.reset();
        clock += 1000;
    }
    CHECK(port.binds == port.releases && ports.opens == ports.closes);
    // A request that can never be shown is still refused at once.
    auto bad = transcript;
    bad.peer = bad.local;
    CHECK(!desk.approve(bad));
    desk.poll();
    CHECK(desk.refused() && !desk.showing());
    desk.reset();
    CHECK(!desk.refused());
}

// The board runtime's loop for one join: poll both desks, cancel a join whose
// review was refused, then let the radio carry each side's next frame.
void run_reviewed(Boards& b, std::uint64_t& now, GroupQrJoinConversation& admin, GroupQrJoinConversation& joiner,
                  GroupQrJoinReviewDesk& adesk, GroupQrJoinReviewDesk& jdesk) {
    const auto end = b.clock + 200000;
    while (b.clock < end && !(Boards::finished(admin) && Boards::finished(joiner))) {
        now = b.clock;
        adesk.poll();
        jdesk.poll();
        if (adesk.refused()) { adesk.reset(); admin.cancel(); }
        if (jdesk.refused()) { jdesk.reset(); joiner.cancel(); }
        Boards::exchange(joiner, admin);
        Boards::exchange(admin, joiner);
        b.clock += 100;
    }
    adesk.reset();  // a finished join gives the display back
    jdesk.reset();
    b.clock += 10000;  // the runtime lingers 10 s before the next join
    now = b.clock;
}

void attach_reviews(Boards& b, GroupQrJoinReviewDesk& adesk, GroupQrJoinReviewDesk& jdesk) {
    b.as.desk = &adesk;
    b.js.desk = &jdesk;
    b.as.local = b.admin.public_key();
    b.js.local = b.joiner.public_key();
    b.as.deadline = b.clock - 3000 + qr::kInviteMs;  // the admin issued the invite 3 s earlier
    b.js.deadline = b.joiner_timing.invitation_issued + qr::kInviteMs;
}

// I-201 end to end, with input owners that need a settled release between
// reviews (as on the Heltec board): the join reaches COMPARE CODE and commits.
// A COMPARE CODE page taken away before it is approved (D-271: the review
// is refused) cancels the join on both boards (intended), and a new join on
// the same boards, desks and display owners then commits.
void cancel_at_code_then_join_again() {
    {
        Boards b;
        std::uint64_t now = b.clock;
        FakeReviewPort aport{now}, jport{now};
        aport.settle = jport.settle = true;
        FakePorts aports{aport}, jports{jport};
        GroupQrJoinReviewDesk adesk{aports, bytes<16>(31)}, jdesk{jports, bytes<16>(32)};
        attach_reviews(b, adesk, jdesk);
        CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
        run_reviewed(b, now, b.admin_side, b.joiner_side, adesk, jdesk);
        CHECK(b.admin_side.phase() == Phase::committed && b.joiner_side.phase() == Phase::committed);
        CHECK(aport.frames.size() == 3 && jport.frames.size() == 3 && aport.row(2, 3) == jport.row(2, 3));
        CHECK(aport.not_ready > 0 && jport.not_ready > 0);  // the code page did wait for the owner
    }

    Boards b;
    std::uint64_t now = b.clock;
    FakeReviewPort aport{now}, jport{now};
    aport.settle = jport.settle = true;
    jport.refuse_code = true;
    FakePorts aports{aport}, jports{jport};
    GroupQrJoinReviewDesk adesk{aports, bytes<16>(33)}, jdesk{jports, bytes<16>(34)};
    attach_reviews(b, adesk, jdesk);
    CHECK(b.joiner_side.open(b.invite, b.joiner_timing, 1));
    run_reviewed(b, now, b.admin_side, b.joiner_side, adesk, jdesk);
    CHECK(b.joiner_side.phase() == Phase::aborted && b.admin_side.phase() == Phase::aborted);
    CHECK(jport.frames.size() == 3 && jport.row(2, 0) == "COMPARE CODE   MEMBER");  // refused on the code page
    const auto first_admin = b.kept(b.akv, b.admin);
    const auto first_joiner = b.kept(b.jkv, b.joiner);
    CHECK(first_admin && first_admin->decision.kind == Kind::aborted);
    CHECK(first_joiner && first_joiner->decision.kind == Kind::aborted);

    // Join again: a new invite and new sessions on the same board parts.
    jport.refuse_code = false;
    aport.frames.clear();
    jport.frames.clear();
    auto second = b.issued;
    second.invite_id = bytes<16>(92);
    qr::DescriptorBytes invite{};
    CHECK(b.as.issuer.revoke(b.invite));  // the admin's app asks for a new invitation
    b.admin.qr_only = false;               // the invitation signer, not the frame signer
    CHECK(b.as.issuer.issue(second, {b.clock, b.clock}, b.clock, crypto, b.admin, invite));
    b.admin.qr_only = true;
    b.as.deadline = b.clock + qr::kInviteMs;
    b.clock += 3000;
    now = b.clock;
    b.js.pending = invite;
    const qr::Timing timing{b.clock, b.clock};
    b.js.deadline = timing.invitation_issued + qr::kInviteMs;
    GroupQrJoinConversation admin{Side::admin, crypto, b.admin, b.aa, b.admin, b.ar, bytes<16>(13)};
    GroupQrJoinConversation joiner{Side::joiner, crypto, b.joiner, b.ja, b.joiner, b.jr, bytes<16>(14)};
    CHECK(joiner.open(invite, timing, 1));
    run_reviewed(b, now, admin, joiner, adesk, jdesk);
    CHECK(admin.phase() == Phase::committed && joiner.phase() == Phase::committed);
    CHECK(aport.frames.size() == 3 && jport.frames.size() == 3 && aport.row(2, 3) == jport.row(2, 3));
    p::GroupQrReceipts fresh{b.jkv, b.joiner.public_key()};
    CHECK(fresh.reopen() == p::GroupQrReceiptError::none);
    const auto kept = fresh.find(second.invite_id);
    CHECK(kept && kept->decision.kind == Kind::committed && kept->peer == b.admin.public_key());
    CHECK(aport.binds == aport.releases && jport.binds == jport.releases);
}

}  // namespace

int main() {
    clean_join();
    no_room_for_the_keys_aborts_before_any_commit();
    lost_first_copy_of_every_frame();
    lost_quick_copies_then_slow_repeats();
    colliding_repeats_still_join();
    waits_for_both_approvals();
    noise_envelope();
    strangers_and_other_scopes_are_ignored();
    substituted_reply_is_refused();
    tampered_noise_ends_the_join_without_a_commit();
    deadline_and_cancel();
    out_of_window_join_ends_with_a_reason();
    started_join_outlives_invite();
    unreadable_noise_frame_is_dropped();
    replay_after_use_and_refusals();
    board_join_commits_durably();
    board_current_rules();
    invite_signature_checked_once();
    noise_three_goes_again_only_when_needed();
    one_lost_frame_costs_little();
    early_frames_are_kept_and_checked();
    join_pace();
    board_review_and_storage_failures();
    join_on_a_board_without_a_display();
    dropped_copy_is_offered_again();
    review_screens_and_gestures();
    join_with_board_reviews();
    code_page_waits_for_the_button_owner();
    cancel_at_code_then_join_again();
    std::cout << "PASS 29 QR join conversation groups (pinned libsodium)\n";
    return EXIT_SUCCESS;
}
