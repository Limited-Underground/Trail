// The MeshTrail Repeater's shared code (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md):
// the relay frames, what a repeater passes on, and a board's side of it.
// Real Ed25519 (libsodium) and the real Packet-v1 frame codec; no radio.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>

#include <sodium/crypto_sign.h>

#include "opentrail/air_frame_version.hpp"
#include "opentrail/packet_v1.hpp"
#include "opentrail/relay_envelope.hpp"
#include "opentrail/relay_route.hpp"
#include "opentrail/repeater_loop.hpp"
#include "opentrail/repeater_relay.hpp"
#include "opentrail/repeater_self_check.hpp"

namespace {
namespace relay = opentrail::delivery::relay;
namespace pv1 = opentrail::protocol::v1;
namespace air = opentrail::protocol::air;
using opentrail::delivery::RelayRoute;
using opentrail::delivery::RepeaterRelay;
using opentrail::radio::ByteView;
using Result = RepeaterRelay::Result;
using Came = RelayRoute::Came;

unsigned groups = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::fprintf(stderr, "FAIL line %d: %s\n", line, what);
    std::exit(1);
}
#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

constexpr std::uint32_t kRepeater = 0x51A7C0DE;

struct Device {
    relay::PublicKey key{};
    std::array<std::uint8_t, 64> secret{};
    explicit Device(std::uint8_t seed) {
        std::array<std::uint8_t, 32> s{};
        s.fill(seed);
        CHECK(crypto_sign_seed_keypair(key.data(), secret.data(), s.data()) == 0);
    }
    relay::Signature sign(const std::uint8_t* bytes, std::size_t size) const {
        relay::Signature out{};
        CHECK(crypto_sign_detached(out.data(), nullptr, bytes, size, secret.data()) == 0);
        return out;
    }
};

struct Frame {
    std::array<std::uint8_t, 255> bytes{};
    std::size_t size{0};
    ByteView view() const { return {bytes.data(), size}; }
};
bool same(ByteView a, const Frame& b) { return a.size == b.size && a.data && !std::memcmp(a.data, b.bytes.data(), a.size); }
// The repeater's copy of a frame: one bit more.
Frame passed(Frame f) {
    f.bytes[3] |= relay::kPassedOn;
    return f;
}

// A Packet-v1 frame from the real codec. The ciphertext is a stand-in: nobody
// between the two devices can read it anyway.
Frame packet(const Device& from, const Device& to, std::uint32_t id, std::uint64_t counter, bool ack = false,
             std::uint16_t ciphertext = 103, std::uint32_t epoch = 3) {
    pv1::Context c{};
    c.sender = from.key;
    c.recipient = to.key;
    c.transcript.fill(0x5A);
    c.sender_alias = relay::alias8(from.key);
    c.recipient_alias = relay::alias8(to.key);
    c.group = 77;
    c.epoch = epoch;
    pv1::Header h{};
    h.type = ack ? pv1::Type::ack : pv1::Type::data;
    h.epoch = epoch;
    h.sender_alias = c.sender_alias;
    h.recipient_alias = c.recipient_alias;
    h.message_id = id;
    h.counter = counter;
    h.fragment_index = 0;
    h.fragment_count = 1;
    h.ciphertext_bytes = ack ? 8 : ciphertext;
    std::array<std::uint8_t, 255> text{};
    text.fill(0xC3);
    std::array<std::uint8_t, 16> tag{};
    for (std::size_t i = 0; i < tag.size(); ++i)
        tag[i] = static_cast<std::uint8_t>(i * 3 + counter * 7 + id * 13 + from.key[0] + (ack ? 101 : 0));
    Frame out{};
    const auto r = pv1::assemble_frame(h, c, {text.data(), h.ciphertext_bytes}, {tag.data(), tag.size()},
                                       {out.bytes.data(), out.bytes.size()}, 60U + h.ciphertext_bytes);
    CHECK(r.error == pv1::Error::none);
    out.size = r.encoded_bytes;
    return out;
}

Frame wrap(const Device& signer, const Frame& inner, std::uint32_t repeater = kRepeater) {
    std::array<std::uint8_t, relay::kSigningInputCapacity> input{};
    const auto n = relay::message_signing_input(repeater, inner.view(), input);
    CHECK(n && relay::is_message_signing_input(input.data(), n));
    Frame out{};
    out.size = relay::build_message(repeater, inner.view(), signer.sign(input.data(), n), out.bytes.data(), out.bytes.size());
    CHECK(out.size == inner.size + 72);
    return out;
}

// An OTF5 frame as F5RekeySession lays it out and signs it.
Frame renewal(const Device& from, std::uint8_t kind) {
    Frame f{};
    f.size = kind <= 2 ? 236 : 104;
    for (std::size_t i = 8; i < f.size; ++i) f.bytes[i] = static_cast<std::uint8_t>(i * kind);
    std::memcpy(f.bytes.data(), "OTF5", 4);
    f.bytes[4] = 2;
    f.bytes[5] = kind;
    f.bytes[6] = 1;
    f.bytes[7] = 0;
    const auto signature = from.sign(f.bytes.data(), f.size - 64);
    std::memcpy(f.bytes.data() + f.size - 64, signature.data(), 64);
    return f;
}
Frame wrap_renewal(const Device& from, const Device& to, const Frame& inner) {
    Frame out{};
    out.size = relay::build_renewal(kRepeater, from.key, to.key, inner.view(), out.bytes.data(), out.bytes.size());
    CHECK(out.size == inner.size + 16);
    return out;
}
Frame announcement(std::uint32_t repeater, std::uint32_t number, std::initializer_list<const Device*> served) {
    std::array<relay::PublicKey, relay::kMaximumServed> keys{};
    std::size_t n = 0;
    for (const auto* d : served) keys[n++] = d->key;
    Frame out{};
    out.size = relay::build_announcement(repeater, number, keys.data(), n, out.bytes.data(), out.bytes.size());
    CHECK(out.size == 13 + 4 * n);
    return out;
}

const Device ana(1), bob(2), cleo(3), stranger(4);

std::unique_ptr<RepeaterRelay> repeater() {
    auto r = std::make_unique<RepeaterRelay>(kRepeater);
    CHECK(r->serve(ana.key) && r->serve(bob.key) && r->serve(cleo.key));
    return r;
}
// Takes and sends everything that is due but announcements; how many went.
unsigned drain(RepeaterRelay& r, std::uint64_t now, const Frame* expected = nullptr) {
    unsigned n = 0;
    for (auto f = r.next(now); f.size; f = r.next(now)) {
        relay::View v{};
        CHECK(relay::parse(f, v) == relay::Error::none);
        if (v.kind != relay::Kind::announcement) {
            ++n;
            CHECK(v.passed_on);
            if (expected) CHECK(same(f, passed(*expected)));
        }
        r.sent(now);
    }
    return n;
}

void frames_and_sizes() {
    // The largest frame a board sends, its answer, and both renewal sizes.
    const auto data = packet(ana, bob, 41, 9);
    const auto ack = packet(bob, ana, 41, 2, true);
    CHECK(data.size == relay::kPacketMaximumBytes && ack.size == relay::kPacketAckBytes);
    const auto e = wrap(ana, data);
    CHECK(e.size == 235 && wrap(bob, ack).size == 140);
    CHECK(wrap_renewal(ana, bob, renewal(ana, 1)).size == 252 && wrap_renewal(ana, bob, renewal(ana, 5)).size == 120);

    relay::View v{};
    CHECK(relay::parse(e.view(), v) == relay::Error::none);
    CHECK(v.kind == relay::Kind::message && v.repeater == kRepeater && same(v.inner, data));
    CHECK(v.packet.sender == relay::alias8(ana.key) && v.packet.recipient == relay::alias8(bob.key));
    CHECK(v.packet.message_id == 41 && !v.packet.ack);
    CHECK(v.sender == relay::alias4(ana.key) && v.recipient == relay::alias4(bob.key));
    CHECK(relay::signature_valid(v, ana.key) && !relay::signature_valid(v, bob.key));
    CHECK(relay::parse(wrap(bob, ack).view(), v) == relay::Error::none && v.packet.ack);

    for (std::uint8_t kind = 1; kind <= 7; ++kind) {
        const auto inner = renewal(ana, kind);
        const auto f = wrap_renewal(ana, bob, inner);
        CHECK(relay::parse(f.view(), v) == relay::Error::none && v.kind == relay::Kind::renewal);
        CHECK(same(v.inner, inner) && relay::signature_valid(v, ana.key) && !relay::signature_valid(v, bob.key));
    }
    // Nothing larger than a board sends is wrapped.
    Frame big = packet(ana, bob, 41, 9, false, 104);
    std::array<std::uint8_t, relay::kSigningInputCapacity> input{};
    CHECK(relay::message_signing_input(kRepeater, big.view(), input) == 0);
    CHECK(relay::message_signing_input(0, data.view(), input) == 0);
    std::array<std::uint8_t, 234> small{};
    CHECK(relay::build_message(kRepeater, data.view(), {}, small.data(), small.size()) == 0);
    ++groups;
}

void every_changed_byte_and_length_is_refused() {
    // Whole frames: each flipped bit pattern, each shorter length, one longer.
    for (const auto& good : {wrap(ana, packet(ana, bob, 5, 6)), wrap(bob, packet(bob, ana, 5, 1, true)),
                             wrap_renewal(ana, bob, renewal(ana, 1)), wrap_renewal(ana, bob, renewal(ana, 7))}) {
        for (std::size_t i = 0; i < good.size; ++i) {
            auto bad = good;
            bad.bytes[i] ^= 0x01;
            auto r = repeater();
            CHECK(r->on_frame(bad.view(), 1000) != Result::passed_on);
            CHECK(drain(*r, 1000) == 0);
        }
        for (std::size_t n = 0; n <= good.size + 1 && n <= 255; ++n) {
            if (n == good.size) continue;
            auto r = repeater();
            CHECK(r->on_frame({good.bytes.data(), n}, 1000) != Result::passed_on);
            CHECK(drain(*r, 1000) == 0 && r->counters().signature_checks == 0);
        }
    }
    auto r = repeater();
    CHECK(r->on_frame({nullptr, 0}, 1) == Result::not_relay);
    ++groups;
}

void the_signature_has_one_purpose() {
    const auto data = packet(ana, bob, 41, 9);
    std::array<std::uint8_t, relay::kSigningInputCapacity> input{};
    const auto n = relay::message_signing_input(kRepeater, data.view(), input);
    CHECK(relay::is_message_signing_input(input.data(), n));
    // The identity signs only a whole, well-formed relay input.
    CHECK(!relay::is_message_signing_input(input.data(), n - 1) && !relay::is_message_signing_input(nullptr, n));
    CHECK(!relay::is_message_signing_input(data.bytes.data(), data.size));
    for (std::size_t i = 0; i < relay::kMessageDomainBytes + 4; ++i) {
        auto changed = input;
        changed[i] ^= 1;
        CHECK(!relay::is_message_signing_input(changed.data(), n));
    }
    // A signature over the frame without the domain is no relay signature.
    Frame f{};
    f.size = relay::build_message(kRepeater, data.view(),
                                  ana.sign(input.data() + relay::kMessageDomainBytes, n - relay::kMessageDomainBytes),
                                  f.bytes.data(), f.bytes.size());
    auto r = repeater();
    CHECK(r->on_frame(f.view(), 1) == Result::bad_signature);
    // Signed for another repeater: this one leaves it alone.
    CHECK(r->on_frame(wrap(ana, data, kRepeater + 1).view(), 2) == Result::other_repeater);
    ++groups;
}

void only_served_devices_and_exact_bytes() {
    auto r = repeater();
    std::uint64_t t = 1000;
    (void)drain(*r, t);
    const auto e = wrap(ana, packet(ana, bob, 1, 1));
    CHECK(r->on_frame(e.view(), t) == Result::passed_on);
    CHECK(drain(*r, t, &e) == 1 && drain(*r, t) == 0);  // once, only the bit added
    CHECK(r->on_frame(passed(e).view(), t + 60000) == Result::already_passed);  // never twice
    relay::View v{};
    CHECK(relay::parse(passed(e).view(), v) == relay::Error::none && v.passed_on && v.kind == relay::Kind::message);
    CHECK(relay::signature_valid(v, ana.key));  // still its sender's frame
    CHECK(relay::parse(passed(announcement(9, 1, {&ana})).view(), v) == relay::Error::malformed);
    const auto k = wrap_renewal(bob, ana, renewal(bob, 2));
    CHECK(r->on_frame(k.view(), t) == Result::passed_on && drain(*r, t, &k) == 1);
    CHECK(r->on_frame(wrap(stranger, packet(stranger, bob, 1, 1)).view(), t) == Result::unknown_sender);
    CHECK(r->on_frame(wrap(ana, packet(ana, stranger, 1, 1)).view(), t) == Result::unknown_recipient);
    CHECK(r->on_frame(wrap(bob, packet(ana, bob, 2, 2)).view(), t) == Result::bad_signature);  // Bob as Ana
    CHECK(r->on_frame(packet(ana, bob, 1, 1).view(), t) == Result::not_relay);
    CHECK(r->on_frame(renewal(ana, 1).view(), t) == Result::not_relay);
    CHECK(r->on_frame(announcement(9, 1, {&ana}).view(), t) == Result::other_repeater);
    auto newer = e;
    newer.bytes[2] = 2;
    CHECK(r->on_frame(newer.view(), t) == Result::other_version);
    CHECK(drain(*r, t) == 0);
    const auto& c = r->counters();
    CHECK(c.heard == 10 && c.by_result[0] == 2 && c.sent == 2 && c.signature_checks == 3);
    CHECK(!std::strcmp(RepeaterRelay::name(Result::bad_signature), "bad_signature") &&
          !std::strcmp(RepeaterRelay::name(Result::count), "?"));
    // The list: no device twice, none beyond its size.
    CHECK(!r->serve(ana.key) && !r->serve({}));
    for (std::uint8_t i = 10; r->served() < relay::kMaximumServed; ++i) CHECK(r->serve(Device(i).key));
    CHECK(!r->serve(Device(99).key));
    ++groups;
}

void copies_retries_and_replays() {
    auto r = repeater();
    std::uint64_t t = 100000;
    const auto e = wrap(ana, packet(ana, bob, 1, 1));
    CHECK(r->on_frame(e.view(), t) == Result::passed_on && drain(*r, t) == 1);
    CHECK(r->on_frame(e.view(), t + 1999) == Result::copy);
    // Its sender's retries, 4 s apart, are passed on; replays later are not.
    for (int i = 1; i < RepeaterRelay::kMaximumPasses; ++i) {
        t += 4000;
        CHECK(r->on_frame(e.view(), t) == Result::passed_on && drain(*r, t) == 1);
    }
    for (int i = 0; i < 50; ++i) CHECK(r->on_frame(e.view(), t += 60000) == Result::too_often);
    CHECK(drain(*r, t) == 0);
    // A key renewal frame may go twice as often, then no more either.
    const auto keys = wrap_renewal(ana, bob, renewal(ana, 6));
    for (int i = 0; i < RepeaterRelay::kMaximumRenewalPasses; ++i) {
        t += 2500;
        CHECK(r->on_frame(keys.view(), t) == Result::passed_on && drain(*r, t) == 1);
        CHECK(r->on_frame(keys.view(), t + 1000) == Result::copy);
    }
    for (int i = 0; i < 20; ++i) CHECK(r->on_frame(keys.view(), t += 60000) == Result::too_often);
    // The same number and counter under other keys, or an answer, is another frame.
    CHECK(r->on_frame(wrap(ana, packet(ana, bob, 1, 1, false, 90, 4)).view(), t) == Result::passed_on);
    CHECK(r->on_frame(wrap(bob, packet(bob, ana, 1, 1, true)).view(), t) == Result::passed_on);
    // After a restart (a new repeater ID) the captured frame is nothing to it.
    RepeaterRelay again(kRepeater + 5);
    CHECK(again.serve(ana.key) && again.serve(bob.key));
    CHECK(again.on_frame(e.view(), 1) == Result::other_repeater);
    ++groups;
}

void floods_are_bounded_and_nobody_spends_anothers_share() {
    auto r = repeater();
    std::uint64_t t = 1000;
    // Ana sends as fast as she can: her burst, then one per 2 s.
    unsigned passed = 0;
    std::uint32_t id = 1;
    for (; t < 61000; t += 100, ++id) {
        passed += r->on_frame(wrap(ana, packet(ana, bob, id, id)).view(), t) == Result::passed_on;
        (void)drain(*r, t);
    }
    CHECK(passed >= 38 && passed <= 41);
    CHECK(r->counters().by_result[static_cast<std::size_t>(Result::sender_limit)] > 500);
    // Bob still gets through at once.
    CHECK(r->on_frame(wrap(bob, packet(bob, ana, 1, 1)).view(), t) == Result::passed_on);

    // Forged frames in Bob's name spend only signature checks, 5 a second, and
    // none of his allowance.
    auto f = repeater();
    const auto checks_before = f->counters().signature_checks;
    for (t = 1000; t < 61000; t += 20, ++id)
        CHECK(f->on_frame(wrap(stranger, packet(bob, ana, id, id)).view(), t) != Result::passed_on);
    CHECK(f->counters().signature_checks - checks_before <= 20 + 60 * 5 + 1);
    CHECK(f->on_frame(wrap(bob, packet(bob, ana, 1, 1)).view(), t += 1000) == Result::passed_on);

    // All together: 60 a minute after the burst.
    auto all = repeater();
    passed = 0;
    const Device* devices[] = {&ana, &bob, &cleo};
    for (t = 1000; t < 121000; t += 100, ++id) {
        const auto& from = *devices[id % 3];
        const auto& to = *devices[(id + 1) % 3];
        passed += all->on_frame(wrap(from, packet(from, to, id, id)).view(), t) == Result::passed_on;
        (void)drain(*all, t);
    }
    CHECK(passed >= 138 && passed <= 141);
    CHECK(all->counters().by_result[static_cast<std::size_t>(Result::total_limit)] > 0);
    ++groups;
}

void the_queue_is_short_and_fresh() {
    auto r = repeater();
    const std::uint64_t t = 1000;
    for (std::uint32_t i = 1; i <= RepeaterRelay::kQueue; ++i)
        CHECK(r->on_frame(wrap(ana, packet(ana, bob, i, i)).view(), t) == Result::passed_on);
    const auto late = wrap(ana, packet(ana, bob, 9, 9));
    CHECK(r->on_frame(late.view(), t) == Result::queue_full);
    // Refused for room, not remembered: its retry goes.
    CHECK(r->next(t).size && r->next(t).size);  // the same one until settled
    r->not_sent();
    CHECK(r->counters().not_sent == 1);
    CHECK(r->on_frame(late.view(), t + 10) == Result::passed_on);
    // What could not leave in time is dropped.
    CHECK(r->next(t + 1500 + 9).size == late.size && r->counters().expired == 3);
    r->sent(t + 1509);
    CHECK(r->counters().sent == 1);
    ++groups;
}

void announcements() {
    auto r = repeater();
    unsigned n = 0;
    std::uint32_t last = 0;
    for (std::uint64_t t = 0; t < 600000; t += 100) {
        const auto f = r->next(t);
        if (!f.size) continue;
        relay::View v{};
        CHECK(relay::parse(f, v) == relay::Error::none && v.kind == relay::Kind::announcement);
        CHECK(v.repeater == kRepeater && v.number > last && v.tags == 3);
        last = v.number;
        CHECK(relay::names(v, ana.key) && relay::names(v, bob.key) && !relay::names(v, stranger.key));
        ++n;
        r->sent(t);
    }
    CHECK(n >= 12 && n <= 13);
    // A frame to pass on goes before an announcement.
    auto q = repeater();
    const auto e = wrap(ana, packet(ana, bob, 1, 1));
    CHECK(q->on_frame(e.view(), 0) == Result::passed_on && same(q->next(0), passed(e)));
    // The tags change with every number.
    const auto a = announcement(kRepeater, 1, {&ana}), b = announcement(kRepeater, 2, {&ana});
    CHECK(std::memcmp(a.bytes.data() + 13, b.bytes.data() + 13, 4) != 0);
    ++groups;
}

void a_board_without_a_repeater_sends_as_before() {
    RelayRoute route;
    route.set_own_key(ana.key);
    const auto data = packet(ana, bob, 1, 1);
    for (int copy = 0; copy < 4; ++copy) {
        CHECK(route.choose(bob.key, data.view(), 1000) == 0);
        route.sent(data.view());
    }
    // One that serves only this board, or only the contact, is no way to Bob.
    CHECK(route.on_announcement(announcement(kRepeater, 1, {&ana, &cleo}).view(), 1000));
    CHECK(route.repeater_for(bob.key, 1000) == 0 && route.repeater_for(cleo.key, 1000) == kRepeater);
    RelayRoute other;
    other.set_own_key(ana.key);
    CHECK(other.on_announcement(announcement(kRepeater, 1, {&bob, &cleo}).view(), 1000));
    CHECK(other.repeater_for(bob.key, 1000) == 0);
    CHECK(!other.on_announcement(data.view(), 1000));
    ++groups;
}

void presence_ends_and_old_announcements_do_not_count() {
    RelayRoute route;
    route.set_own_key(ana.key);
    const auto first = announcement(kRepeater, 1, {&ana, &bob}), second = announcement(kRepeater, 2, {&ana, &bob});
    CHECK(route.on_announcement(second.view(), 1000) && route.repeater_for(bob.key, 1000) == kRepeater);
    CHECK(route.on_announcement(first.view(), 100000));
    CHECK(route.on_announcement(second.view(), 100000));
    CHECK(route.repeater_for(bob.key, 1000 + RelayRoute::kPresentMs - 1) == kRepeater);
    CHECK(route.repeater_for(bob.key, 1000 + RelayRoute::kPresentMs) == 0);
    // Restarted, it has a new ID and starts at 1 again.
    CHECK(route.on_announcement(announcement(8, 1, {&ana, &bob}).view(), 300000));
    CHECK(route.repeater_for(bob.key, 300000) == 8);
    // It stops serving this board.
    CHECK(route.on_announcement(announcement(8, 2, {&bob}).view(), 301000) && route.repeater_for(bob.key, 301000) == 0);
    ++groups;
}

void direct_first_then_through_the_repeater() {
    std::uint64_t t = 1000;
    RelayRoute a, b;
    a.set_own_key(ana.key);
    b.set_own_key(bob.key);
    const auto here = announcement(kRepeater, 1, {&ana, &bob});
    CHECK(a.on_announcement(here.view(), t) && b.on_announcement(here.view(), t));
    // Bob is not known to read the relay form: direct, relayed, direct.
    auto data = packet(ana, bob, 1, 1);
    CHECK(a.choose(bob.key, data.view(), t) == 0);
    a.sent(data.view());
    CHECK(a.choose(bob.key, data.view(), t + 4000) == kRepeater);
    a.sent(data.view());
    CHECK(a.choose(bob.key, data.view(), t + 8000) == 0);

    // The relayed one arrives: the answer goes the same way, after the copy.
    t += 5000;
    CHECK(!b.is_copy(data.view(), t));
    b.taken(ana.key, data.view(), Came::relay_form, true, t);
    CHECK(!b.via_repeater(ana.key, t) && b.answer_waits(packet(bob, ana, 1, 1, true).view(), t + 399));
    b.taken(ana.key, data.view(), Came::through_repeater, true, t);
    CHECK(b.is_copy(data.view(), t + 200) && !b.is_copy(data.view(), t + 4000));
    const auto ack = packet(bob, ana, 1, 1, true);
    CHECK(b.choose(ana.key, ack.view(), t) == kRepeater);
    CHECK(!b.answer_waits(ack.view(), t));  // the repeater's copy is over
    CHECK(!b.answer_waits(packet(bob, ana, 2, 2, true).view(), t));
    a.taken(bob.key, ack.view(), Came::through_repeater, true, t + 500);

    // Now both use it at once, for ten minutes; then a direct try comes first.
    CHECK(a.via_repeater(bob.key, t) && b.via_repeater(ana.key, t));
    data = packet(ana, bob, 2, 2);
    CHECK(a.choose(bob.key, data.view(), t + 1000) == kRepeater);
    // More of them do not make it longer.
    a.taken(bob.key, packet(bob, ana, 2, 2, true).view(), Came::through_repeater, true, t + 300000);
    const auto later = t + 500 + RelayRoute::kViaRepeaterMs;
    CHECK(a.on_announcement(announcement(kRepeater, 9, {&ana, &bob}).view(), later - 1000));
    CHECK(a.choose(bob.key, data.view(), later - 1) == kRepeater);
    CHECK(a.choose(bob.key, data.view(), later) == 0);
    a.sent(data.view());
    // Bob reads the relay form: every later copy is relayed.
    CHECK(a.choose(bob.key, data.view(), later) == kRepeater);
    a.sent(data.view());
    CHECK(a.choose(bob.key, data.view(), later) == kRepeater);

    // A direct frame ends it at once; its answer is direct. A repeat proves nothing.
    a.taken(bob.key, packet(bob, ana, 7, 7).view(), Came::through_repeater, true, later);
    CHECK(a.via_repeater(bob.key, later));
    const auto direct = packet(bob, ana, 8, 8);
    a.taken(bob.key, direct.view(), Came::direct, false, later);
    CHECK(a.via_repeater(bob.key, later));
    a.taken(bob.key, direct.view(), Came::direct, true, later);
    CHECK(!a.via_repeater(bob.key, later) && a.choose(bob.key, packet(ana, bob, 8, 9, true).view(), later) == 0);
    ++groups;
}

// I-633: a copy the radio gave up on a busy channel never left, and one that
// waited long in the radio left later than it was handed over.
void a_copy_that_never_left_is_none() {
    std::uint64_t t = 1000;
    RelayRoute a;
    a.set_own_key(ana.key);
    CHECK(a.on_announcement(announcement(kRepeater, 1, {&ana, &bob}).view(), t));
    const auto data = packet(ana, bob, 1, 1);
    // The first direct copy is still the first, however often it did not leave.
    for (int i = 0; i < 3; ++i) {
        CHECK(a.choose(bob.key, data.view(), t) == 0);
        a.sent(data.view(), false, t);
        a.not_sent();
    }
    a.not_sent();  // nothing more to take back
    CHECK(a.choose(bob.key, data.view(), t) == 0);
    a.sent(data.view(), false, t);
    a.leaves(t + 10);
    // The second one goes relayed, also after it did not leave.
    t += 4000;
    CHECK(a.choose(bob.key, data.view(), t) == kRepeater);
    a.sent(data.view(), true, t);
    a.not_sent();
    CHECK(a.choose(bob.key, data.view(), t) == kRepeater && !a.copy_waits(bob.key, data.view(), t));
    a.sent(data.view(), true, t);
    a.leaves(t + 2900);
    // Bob reads this form: the third is relayed too, but not as an echo.
    a.taken(bob.key, packet(bob, ana, 5, 5).view(), Came::through_repeater, true, t + 3000);
    CHECK(a.choose(bob.key, data.view(), t + 4000) == kRepeater);
    CHECK(a.copy_waits(bob.key, data.view(), t + 4000));
    CHECK(a.copy_waits(bob.key, data.view(), t + 2900 + RelayRoute::kRelayedGapMs - 1));
    CHECK(!a.copy_waits(bob.key, data.view(), t + 2900 + RelayRoute::kRelayedGapMs));
    CHECK(!a.copy_waits(bob.key, packet(ana, bob, 2, 2).view(), t + 4000));
    // A confirmation in between takes nothing back.
    a.sent(packet(ana, bob, 5, 5, true).view(), true, t + 4000);
    a.not_sent();
    CHECK(a.copy_waits(bob.key, data.view(), t + 4000));

    // Key renewals: direct and relayed in turn.
    RelayRoute k;
    k.set_own_key(ana.key);
    t = 1000;
    CHECK(k.on_announcement(announcement(kRepeater, 1, {&ana, &bob}).view(), t));
    const auto keys = renewal(ana, 1);
    const auto way = [&](std::uint64_t at) { return k.choose_renewal(bob.key, keys.view(), at); };
    k.renewal_sent(keys.view(), false, t);
    k.not_sent();
    CHECK(!way(t).wait && way(t).repeater == 0);
    k.renewal_sent(keys.view(), false, t);
    CHECK(way(t + 1000).repeater == kRepeater);
    k.renewal_sent(keys.view(), true, t + 1000);
    k.not_sent();
    CHECK(way(t + 1100).repeater == kRepeater);  // at once, no gap to keep
    k.renewal_sent(keys.view(), true, t + 1100);
    k.leaves(t + 3000);
    k.renewal_sent(keys.view(), false, t + 3100);
    // The gap to the next relayed one runs from when this one left.
    CHECK(way(t + 3000 + RelayRoute::kRelayedGapMs - 1).repeater == 0);
    CHECK(way(t + 3000 + RelayRoute::kRelayedGapMs).repeater == kRepeater);
    ++groups;
}

void contacts_are_bounded() {
    RelayRoute route;
    route.set_own_key(ana.key);
    for (std::uint8_t i = 20; i < 20 + RelayRoute::kContacts + 1; ++i)
        route.taken(Device(i).key, packet(Device(i), ana, i, i).view(), Came::through_repeater, true, i);
    CHECK(!route.via_repeater(Device(20).key, 100));  // the oldest made room
    CHECK(route.via_repeater(Device(21).key, 100) && route.via_repeater(Device(36).key, 100));
    ++groups;
}

// The Heltec driver's behaviour towards the loop: one frame waiting to go, a
// busy channel that delays it, drops counted.
struct FakeRadio {
    struct Counters {
        std::uint32_t tx_refused{0}, tx_prelaunch_dropped{0};
    } count{};
    std::optional<Frame> heard{}, waiting{};
    unsigned launched{0};
    std::uint64_t done_ms{0};
    bool busy{false}, drop{false}, allowed{true}, sending{false};
    Frame last{};

    Counters counters() const { return count; }
    void service(std::uint64_t now) {
        if (sending && now >= done_ms) sending = false;
    }
    opentrail::radio::ReceiveResult receive(opentrail::radio::MutableByteView out) {
        if (!heard) return {opentrail::radio::RadioError::no_data, 0, {}};
        const auto f = *heard;
        heard.reset();
        std::memcpy(out.data, f.bytes.data(), f.size);
        opentrail::radio::LinkMetadata signal{};
        signal.rssi_dbm = -63;
        signal.rssi_valid = true;
        return {opentrail::radio::RadioError::none, f.size, signal};
    }
    opentrail::radio::SendResult send_as(ByteView f, std::uint64_t, opentrail::radio::AirPriority p) {
        CHECK(p == opentrail::radio::AirPriority::forward);  // the repeater's own waits (I-633)
        if (waiting || sending) return {opentrail::radio::RadioError::queue_full, 0};
        waiting.emplace();
        std::memcpy(waiting->bytes.data(), f.data, f.size);
        waiting->size = f.size;
        return {opentrail::radio::RadioError::none, f.size};
    }
    void launch_queued(std::uint64_t now) {
        if (!waiting || sending || busy) return;
        if (!allowed || drop) {
            if (!allowed) ++count.tx_refused;
            ++count.tx_prelaunch_dropped;
            waiting.reset();
            return;
        }
        last = *waiting;
        waiting.reset();
        sending = true;
        done_ms = now + 90;
        ++launched;
    }
    opentrail::radio::TransportStatus status() const {
        opentrail::radio::TransportStatus s{};
        s.state = sending ? opentrail::radio::RadioState::transmitting : opentrail::radio::RadioState::receiving;
        s.transmit_queue_depth = waiting ? 1 : 0;
        return s;
    }
};

void the_loop_sends_only_what_passed() {
    auto r = repeater();
    FakeRadio radio;
    opentrail::delivery::RepeaterLoop<FakeRadio> loop{radio, *r};
    std::uint64_t t = 1000;
    const auto run = [&](std::uint64_t ms) { for (std::uint64_t end = t + ms; t < end; t += 10) (void)loop.pass(t); };
    run(30000);
    CHECK(radio.launched == 3);  // its announcements
    CHECK(!loop.last_heard());
    // Refused frames of every sort: nothing goes out.
    auto broken = wrap(ana, packet(ana, bob, 1, 1));
    broken.bytes[broken.size - 1] ^= 1;
    for (const auto& f : {broken, packet(ana, bob, 1, 1), wrap(stranger, packet(stranger, bob, 1, 1)), renewal(ana, 1),
                          passed(wrap(ana, packet(ana, bob, 1, 1))), Frame{{}, 40}}) {
        radio.heard = f;
        const auto result = loop.pass(t);
        CHECK(result && *result != Result::passed_on);
        run(500);
    }
    CHECK(radio.launched == 3);
    // A good one goes once, as the repeater's copy.
    const auto good = wrap(ana, packet(ana, bob, 2, 2));
    radio.heard = good;
    CHECK(loop.pass(t) == Result::passed_on);
    run(500);
    CHECK(radio.launched == 4 && same(radio.last.view(), passed(good)) && r->counters().sent == 1);
    // A busy channel delays it; a dropped or forbidden one is not sent later.
    radio.busy = true;
    radio.heard = wrap(ana, packet(ana, bob, 3, 3));
    run(500);
    CHECK(radio.launched == 4);
    radio.busy = false;
    run(100);
    CHECK(radio.launched == 5 && r->counters().sent == 2);
    radio.drop = true;
    radio.heard = wrap(ana, packet(ana, bob, 4, 4));
    run(200);
    radio.drop = false;
    radio.allowed = false;
    radio.heard = wrap(ana, packet(ana, bob, 5, 5));
    run(200);
    radio.allowed = true;
    run(2000);
    CHECK(radio.launched == 5 && r->counters().sent == 2 && r->counters().not_sent == 2);
    ++groups;
}

// The screen's "messages passed on": each message once, when it has left.
void messages_are_counted_once_and_confirmations_never() {
    auto r = repeater();
    FakeRadio radio;
    opentrail::delivery::RepeaterLoop<FakeRadio> loop{radio, *r};
    std::uint64_t t = 1000;
    const auto run = [&](std::uint64_t ms) { for (std::uint64_t end = t + ms; t < end; t += 10) (void)loop.pass(t); };
    const auto hears = [&](const Frame& f) { radio.heard = f; CHECK(loop.pass(t) == Result::passed_on); run(5000); };
    const auto text = wrap(ana, packet(ana, bob, 1, 1));
    hears(text);
    CHECK(r->counters().messages == 1 && r->counters().sent == 1);
    hears(text);  // its sender repeats it
    CHECK(r->counters().messages == 1 && r->counters().sent == 2);
    hears(wrap(bob, packet(bob, ana, 1, 1, true)));  // the confirmation
    hears(wrap_renewal(ana, bob, renewal(ana, 1)));
    CHECK(r->counters().messages == 1 && r->counters().sent == 4);
    // One that never left is not counted; its repeat is.
    const auto late = wrap(ana, packet(ana, bob, 2, 2));
    radio.drop = true;
    hears(late);
    CHECK(r->counters().messages == 1 && r->counters().not_sent == 1);
    radio.drop = false;
    hears(late);
    CHECK(r->counters().messages == 2 && r->counters().sent == 5);
    CHECK(loop.last_heard() && loop.last_heard()->rssi_dbm == -63 && loop.last_heard()->received_at_ms == t - 5000);
    ++groups;
}

void the_start_check_is_a_real_frame() {
    CHECK(relay::self_check());
    const auto made = wrap(bob, packet(bob, ana, 1, 1, true));
    CHECK(same({relay::kSelfCheckFrame.data(), relay::kSelfCheckFrame.size()}, made) &&
          relay::kSelfCheckSender == bob.key);
    ++groups;
}

void the_family_is_known_and_older_firmware_ignores_it() {
    const auto e = wrap(ana, packet(ana, bob, 1, 1));
    const auto v = air::classify(e.bytes.data(), e.size);
    CHECK(v.family == air::Family::relay && v.version == relay::kVersion && !v.newer());
    CHECK(air::frame_type(e.bytes.data(), e.size) == 1 && !std::strcmp(air::name(v.family), "relay"));
    // Every other family's start differs from it in the second letter.
    CHECK(e.bytes[1] != 'T' && e.bytes[1] != 'D' && e.bytes[1] != 'P');
    ++groups;
}

}  // namespace

int main() {
    frames_and_sizes();
    every_changed_byte_and_length_is_refused();
    the_signature_has_one_purpose();
    only_served_devices_and_exact_bytes();
    copies_retries_and_replays();
    floods_are_bounded_and_nobody_spends_anothers_share();
    the_queue_is_short_and_fresh();
    announcements();
    a_board_without_a_repeater_sends_as_before();
    presence_ends_and_old_announcements_do_not_count();
    direct_first_then_through_the_repeater();
    a_copy_that_never_left_is_none();
    contacts_are_bounded();
    the_loop_sends_only_what_passed();
    messages_are_counted_once_and_confirmations_never();
    the_start_check_is_a_real_frame();
    the_family_is_known_and_older_firmware_ignores_it();
    std::printf("PASS %u relay groups (repeater %zu bytes, board %zu bytes)\n", groups, sizeof(RepeaterRelay),
                sizeof(RelayRoute));
}
