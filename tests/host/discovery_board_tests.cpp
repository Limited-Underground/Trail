// D-271 checkpoint 2, slice 3b part 1: the board's people-nearby owner
// (BoardDiscovery) between two simulated boards on one radio channel, driven
// by each phone's OTDC commands (encoded and decoded as on the protected
// link): search, heard, ask, requests, answer, start, then the claim by the
// phone's begin and the confirm after the key check. Also: hidden profiles,
// limits, stale and unknown commands, foreign and malformed frames, the clock
// stepping back.
#include "opentrail/discovery_board.hpp"
#include "opentrail/discovery_phone_watch.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace opentrail::companion;
using namespace opentrail::companion::discovery;
namespace w = opentrail::protocol::discovery;
using opentrail::security::EntropyState;
using opentrail::security::RandomFillError;
using opentrail::security::RandomFillResult;
using Op = DirectConfigurationOperation;
using Status = DirectConfigurationStatus;

const char* scenario = "setup";
unsigned groups = 0;
void check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::cerr << "FAIL " << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

struct Random final : opentrail::security::SecureRandomSource {
    std::uint64_t s;
    bool ready{true};
    explicit Random(std::uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ULL + 11) {}
    EntropyState state() const override { return ready ? EntropyState::ready : EntropyState::not_ready; }
    RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        if (!ready) return {RandomFillError::entropy_not_ready, 0};
        for (std::size_t i = 0; i < size; ++i) {
            s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
            out[i] = static_cast<std::uint8_t>((s * 0x2545f4914f6cdd1dULL) >> 56);
        }
        return {RandomFillError::none, size};
    }
};

IdentityKey key(std::uint8_t seed) {
    IdentityKey k{};
    for (std::size_t i = 0; i < k.size(); ++i) k[i] = static_cast<std::uint8_t>(seed * 17 + i);
    return k;
}

struct Board {
    Random random;
    IdentityKey identity;
    BoardDiscovery discovery;
    Board(std::uint8_t seed, const char* name, bool visible = true, BoardDiscoveryTiming timing = {})
        : random(seed), identity(key(seed)), discovery(random, identity, timing) {
        discovery.set_profile(reinterpret_cast<const std::uint8_t*>(name), std::char_traits<char>::length(name), visible);
    }
    // The phone's command, through the OTDC codec both ways, as on the link.
    DirectConfigurationResult phone(DirectConfigurationCommand command, std::uint64_t now) {
        std::array<std::uint8_t, kConfigurationPayloadBytes> buf{};
        const auto sent = encode_direct_configuration_command(command, buf.data(), buf.size());
        CHECK(sent.encoded());
        const auto got = decode_direct_configuration_command(buf.data(), sent.encoded_bytes);
        CHECK(got.decoded());
        const auto result = discovery.discovery(got.value, now);
        const auto answered = encode_direct_configuration_result(result, buf.data(), buf.size());
        CHECK(answered.encoded());
        const auto back = decode_direct_configuration_result(buf.data(), answered.encoded_bytes);
        CHECK(back.decoded());
        return back.value;
    }
    DirectConfigurationResult simple(Op op, std::uint64_t now, std::uint8_t action = 0, std::uint8_t index = 0,
                                     std::uint32_t id = 0) {
        DirectConfigurationCommand c{op};
        c.discovery.action = action;
        c.discovery.index = index;
        c.discovery.id = id;
        return phone(c, now);
    }
};

// One radio channel: every frame a board sends reaches every other board.
// Frames sent in the same 10 ms step collide and are lost.
struct Air {
    explicit Air(std::vector<Board*> b) : boards(std::move(b)) {}
    std::vector<Board*> boards;
    unsigned sent{0}, lost{0};
    // D-306 (bench 2026-12-15): a board whose pairing holds the radio sends
    // answers only; and the next answer frames that are lost on the way.
    std::vector<Board*> pairing;
    unsigned lose_answers{0};
    // I-391 (bench 2026-12-16): a board re-arms receive only in its loop, so
    // after each frame it sends it hears nothing for this long.
    std::uint64_t deaf_after_send_ms{0};
    std::vector<std::pair<Board*, std::uint64_t>> sent_at;
    bool deaf(Board* b, std::uint64_t t) const {
        for (const auto& [board, at] : sent_at)
            if (board == b && t < at + deaf_after_send_ms) return true;
        return false;
    }
    void run(std::uint64_t from, std::uint64_t to) {
        for (std::uint64_t t = from; t < to; t += 10) {
            std::vector<std::pair<Board*, std::vector<std::uint8_t>>> frames;
            for (auto* b : boards) {
                std::array<std::uint8_t, w::kMaxFrameBytes> out{};
                std::size_t size = 0;
                const bool answers_only = std::find(pairing.begin(), pairing.end(), b) != pairing.end();
                if (b->discovery.next_frame(t, out.data(), size, answers_only))
                    frames.push_back({b, {out.begin(), out.begin() + size}});
            }
            sent += static_cast<unsigned>(frames.size());
            for (auto& frame : frames) {
                sent_at.erase(std::remove_if(sent_at.begin(), sent_at.end(),
                                             [&](const auto& e) { return e.first == frame.first; }), sent_at.end());
                sent_at.push_back({frame.first, t});
            }
            if (frames.size() > 1) { lost += static_cast<unsigned>(frames.size()); continue; }
            if (frames.size() == 1 && (frames[0].second[2] & 0x0fU) == static_cast<std::uint8_t>(w::FrameType::answer) &&
                lose_answers != 0) {
                --lose_answers;
                ++lost;
                continue;
            }
            for (auto& [from_board, bytes] : frames) {
                for (auto* b : boards)
                    if (b != from_board && !deaf(b, t)) CHECK(b->discovery.on_frame(bytes.data(), bytes.size(), t));
            }
        }
    }
};

void ask_accept_start_claim_confirm() {
    scenario = "ask, accept, start, claim, confirm";
    Board ana(1, "Ana"), bob(2, "Bob");
    Air air({&ana, &bob});
    std::uint64_t t = 10000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 3000);
    t += 3000;
    const auto heard = ana.simple(Op::heard, t, 0, 0);
    CHECK(heard.status == Status::ok && heard.discovery.name_size == 3 && heard.discovery.name[0] == 'B');
    CHECK(token_matches(bob.identity, heard.discovery.probe, heard.discovery.salt, heard.discovery.token));
    CHECK(ana.simple(Op::heard, t, 0, 1).status == Status::busy);  // only Bob
    // Ask from the card: exactly the heard entry.
    DirectConfigurationCommand ask{Op::ask};
    ask.discovery.probe = heard.discovery.probe;
    ask.discovery.salt = heard.discovery.salt;
    ask.discovery.token = heard.discovery.token;
    auto wrong = ask;
    wrong.discovery.token[0] ^= 1;
    CHECK(ana.phone(wrong, t).status == Status::stale);
    CHECK(ana.phone(ask, t).status == Status::ok);
    CHECK(ana.simple(Op::outgoing, t).discovery.state == 1);
    air.run(t, t + 500);
    t += 500;
    const auto request = bob.simple(Op::requests, t, 0, 0);
    CHECK(request.status == Status::ok && request.discovery.name_size == 3 && request.discovery.name[0] == 'A');
    CHECK(request.discovery.remaining_ms > 290000 && request.discovery.remaining_ms <= 300000);
    CHECK(bob.simple(Op::requests, t, 0, 1).status == Status::busy);
    // A repeat of the request (every 3 s) is the same request, not a second one.
    air.run(t, t + 7000);
    t += 7000;
    CHECK(bob.discovery.requests().waiting_count(t) == 1);
    CHECK(bob.simple(Op::answer, t, 1, 0, request.discovery.id).status == Status::ok);
    CHECK(bob.simple(Op::answer, t, 1, 0, request.discovery.id).status == Status::stale);
    air.run(t, t + 4000);  // the answer, and again for Ana's next repeat if any
    t += 4000;
    const auto sa = ana.simple(Op::start, t);
    const auto sb = bob.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sb.status == Status::ok);
    CHECK(sa.discovery.role == 1 && sb.discovery.role == 2 && sa.discovery.code == sb.discovery.code);
    CHECK(sa.discovery.name[0] == 'B' && sb.discovery.name[0] == 'A');
    CHECK(ana.simple(Op::outgoing, t).discovery.state == 1);  // open until the pairing reaches Bob's key
    // The phones' begin claims each start once; the pairing keeps to the key.
    CHECK(!ana.discovery.claim_start(PairingRole::responder, sa.discovery.code, t));
    const auto ca = ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t);
    const auto cb = bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t);
    CHECK(ca && cb && !ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t));
    CHECK(candidate_matches(*ca, bob.identity) && !candidate_matches(*ca, ana.identity));
    CHECK(candidate_matches(*cb, ana.identity) && !candidate_matches(*cb, bob.identity));
    CHECK(ana.simple(Op::start, t).status == Status::busy);
    CHECK(ana.discovery.confirm(*ca, t + 30000));
    CHECK(ana.simple(Op::outgoing, t + 30000).discovery.state == 2);
    ++groups;
}

void hidden_boards_and_limits() {
    scenario = "hidden, limits, stale commands";
    Board ana(3, "Ana"), hidden(4, "Hid", false), nameless(5, "");
    Air air({&ana, &hidden, &nameless});
    std::uint64_t t = 20000;
    CHECK(!hidden.discovery.discoverable() && !nameless.discovery.discoverable());
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 9000);
    t += 9000;
    CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::busy);  // nobody answered
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);       // 3 more probes
    air.run(t, t + 9000);
    t += 9000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::busy);     // 6 per 10 minutes
    CHECK(ana.simple(Op::search, t, 2).status == Status::ok);
    CHECK(ana.simple(Op::outgoing, t).status == Status::busy);
    CHECK(ana.simple(Op::start, t).status == Status::busy);
    CHECK(ana.simple(Op::requests, t, 0, 0).status == Status::busy);
    CHECK(ana.simple(Op::answer, t, 1, 0, 99).status == Status::stale);
    // A nameless board cannot ask anyone.
    Board bob(6, "Bob");
    Air two({&nameless, &bob});
    CHECK(nameless.simple(Op::search, t, 1).status == Status::ok);
    two.run(t, t + 3000);
    t += 3000;
    const auto heard = nameless.simple(Op::heard, t, 0, 0);
    CHECK(heard.status == Status::ok);
    DirectConfigurationCommand ask{Op::ask};
    ask.discovery.probe = heard.discovery.probe;
    ask.discovery.salt = heard.discovery.salt;
    ask.discovery.token = heard.discovery.token;
    CHECK(nameless.phone(ask, t).status == Status::refused);
    ++groups;
}

void not_now_and_mute_reach_the_asker_only_as_no_answer() {
    scenario = "not now, mute";
    for (const std::uint8_t action : {std::uint8_t{2}, std::uint8_t{3}}) {
        Board ana(7, "Ana"), bob(8, "Bob");
        Air air({&ana, &bob});
        std::uint64_t t = 30000;
        CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
        air.run(t, t + 3000);
        t += 3000;
        const auto heard = ana.simple(Op::heard, t, 0, 0);
        DirectConfigurationCommand ask{Op::ask};
        ask.discovery.probe = heard.discovery.probe;
        ask.discovery.salt = heard.discovery.salt;
        ask.discovery.token = heard.discovery.token;
        CHECK(ana.phone(ask, t).status == Status::ok);
        air.run(t, t + 500);
        t += 500;
        const auto id = bob.simple(Op::requests, t, 0, 0).discovery.id;
        CHECK(bob.simple(Op::answer, t, action, 0, id).status == Status::ok);
        // The repeats keep coming and never show again.
        air.run(t, t + 30000);
        t += 30000;
        CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy);
        CHECK(ana.simple(Op::outgoing, t).discovery.state == 1);
        CHECK(ana.simple(Op::outgoing, 33000 + 300000).discovery.state == 3);  // no answer after 5 minutes
        CHECK(bob.simple(Op::start, t).status == Status::busy);
    }
    ++groups;
}

void foreign_malformed_frames_and_clock() {
    scenario = "frames and clock";
    Board bob(9, "Bob");
    const std::uint8_t pairing[] = {'O', 'P', 0x31, 1, 2, 3};
    CHECK(!bob.discovery.on_frame(pairing, sizeof pairing, 1000));      // another family: not ours
    const std::uint8_t broken[] = {'O', 'D', 0x11, 1, 2};
    CHECK(bob.discovery.on_frame(broken, sizeof broken, 1000));          // ours, dropped quietly
    const std::uint8_t future[] = {'O', 'D', 0x21, 0};
    CHECK(bob.discovery.on_frame(future, sizeof future, 1000));
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    CHECK(!bob.discovery.next_frame(1000, out.data(), size) && size == 0);
    // A probe then the clock stepping back: the reply still goes out at its
    // slot measured from the latest time, and the 15 s gap holds.
    w::Probe probe{};
    probe.id = {9, 9, 9, 9};
    std::array<std::uint8_t, w::kMaxFrameBytes> bytes{};
    const auto n = w::encode(probe, bytes.data(), bytes.size());
    CHECK(bob.discovery.on_frame(bytes.data(), n, 50000));
    bool replied = false;
    for (std::uint64_t t = 50000; t < 51000 && !replied; t += 10) replied = bob.discovery.next_frame(t, out.data(), size);
    CHECK(replied);
    probe.id = {8, 8, 8, 8};
    const auto n2 = w::encode(probe, bytes.data(), bytes.size());
    CHECK(bob.discovery.on_frame(bytes.data(), n2, 1000));  // clock back: still within the gap
    replied = false;
    for (std::uint64_t t = 51000; t < 52000 && !replied; t += 10) replied = bob.discovery.next_frame(t, out.data(), size);
    CHECK(!replied);
    ++groups;
}

// Replaying a heard request makes the board send its stored answer at most
// once a second; the outbox never grows past its places.
void replayed_requests_are_rate_limited() {
    scenario = "replayed requests";
    Board ana(14, "Ana"), bob(15, "Bob");
    Air air({&ana, &bob});
    std::uint64_t t = 70000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 3000);
    t += 3000;
    const auto heard = ana.simple(Op::heard, t, 0, 0);
    DirectConfigurationCommand ask{Op::ask};
    ask.discovery.probe = heard.discovery.probe;
    ask.discovery.salt = heard.discovery.salt;
    ask.discovery.token = heard.discovery.token;
    CHECK(ana.phone(ask, t).status == Status::ok);
    std::array<std::uint8_t, w::kMaxFrameBytes> request{};
    std::size_t request_size = 0;
    CHECK(ana.discovery.next_frame(t, request.data(), request_size));
    CHECK(bob.discovery.on_frame(request.data(), request_size, t));
    const auto id = bob.simple(Op::requests, t, 0, 0).discovery.id;
    CHECK(bob.simple(Op::answer, t, 1, 0, id).status == Status::ok);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    CHECK(bob.discovery.next_frame(t, out.data(), size));  // the answer
    // A stranger replays the request 100 times in 2 seconds.
    unsigned answers = 0;
    for (int i = 0; i < 100; ++i) {
        const auto now = t + 20 * static_cast<std::uint64_t>(i + 1);
        CHECK(bob.discovery.on_frame(request.data(), request_size, now));
        while (bob.discovery.next_frame(now, out.data(), size)) ++answers;
    }
    CHECK(answers >= 1 && answers <= 3);
    ++groups;
}

// Helpers for the review groups: Ana finds Bob and asks him.
DirectConfigurationCommand ask_for(const DirectConfigurationResult& heard) {
    DirectConfigurationCommand ask{Op::ask};
    ask.discovery.probe = heard.discovery.probe;
    ask.discovery.salt = heard.discovery.salt;
    ask.discovery.token = heard.discovery.token;
    return ask;
}
w::Request asked(Board& ana, Board& bob, std::uint64_t& t) {
    Air air({&ana, &bob});
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 3000);
    t += 3000;
    const auto heard = ana.simple(Op::heard, t, 0, 0);
    CHECK(heard.status == Status::ok && ana.phone(ask_for(heard), t).status == Status::ok);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    CHECK(ana.discovery.next_frame(t, out.data(), size));
    w::Frame f{};
    CHECK(w::decode(out.data(), size, f) == w::DecodeResult::ok && f.type == w::FrameType::request);
    return f.request;
}
std::vector<std::uint8_t> encoded(const w::Answer& a) {
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    const auto n = w::encode(a, out.data(), out.size());
    CHECK(n != 0);
    return {out.begin(), out.begin() + n};
}

// Coordinator review of #417: turning Discoverable off sends nothing more.
void hiding_drops_everything_not_yet_sent() {
    scenario = "hiding drops queued frames";
    Board ana(16, "Ana"), bob(17, "Bob");
    // A probe reaches Bob; his reply waits in its slot; Bob hides at once.
    w::Probe probe{};
    probe.id = {7, 7, 7, 7};
    std::array<std::uint8_t, w::kMaxFrameBytes> bytes{};
    const auto n = w::encode(probe, bytes.data(), bytes.size());
    CHECK(bob.discovery.on_frame(bytes.data(), n, 80000));
    CHECK(bob.discovery.queued_frames() == 1);
    bob.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Bob"), 3, false);
    CHECK(bob.discovery.queued_frames() == 0);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    for (std::uint64_t t = 80000; t < 82000; t += 10) CHECK(!bob.discovery.next_frame(t, out.data(), size));
    // A held request and an outgoing request go too.
    Board cy(18, "Cy"), dee(19, "Dee");
    std::uint64_t t = 90000;
    const auto request = asked(cy, dee, t);
    std::array<std::uint8_t, w::kMaxFrameBytes> rq{};
    const auto rn = w::encode(request, rq.data(), rq.size());
    CHECK(dee.discovery.on_frame(rq.data(), rn, t));
    CHECK(dee.simple(Op::requests, t, 0, 0).status == Status::ok);
    dee.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Dee"), 3, false);
    CHECK(dee.simple(Op::requests, t, 0, 0).status == Status::busy);
    cy.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Cy"), 2, false);
    CHECK(cy.simple(Op::outgoing, t).status == Status::busy);  // none
    // Cy's own search may go on (hiding is about being found), but no request leaves.
    for (std::uint64_t u = t; u < t + 10000; u += 10) {
        while (cy.discovery.next_frame(u, out.data(), size)) {
            w::Frame f{};
            CHECK(w::decode(out.data(), size, f) == w::DecodeResult::ok && f.type == w::FrameType::probe);
        }
    }
    // Calling it again while off changes nothing; turning on again starts clean.
    dee.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Dee"), 3, false);
    dee.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Dee"), 3, true);
    CHECK(dee.discovery.discoverable() && dee.simple(Op::requests, t, 0, 0).status == Status::busy);
    ++groups;
}

// The phone that set it all up is gone: nothing it saw or set up stays.
void a_gone_phone_leaves_nothing_behind() {
    scenario = "phone gone";
    Board ana(20, "Ana"), bob(21, "Bob");
    std::uint64_t t = 100000;
    const auto request = asked(ana, bob, t);
    std::array<std::uint8_t, w::kMaxFrameBytes> rq{};
    const auto rn = w::encode(request, rq.data(), rq.size());
    CHECK(bob.discovery.on_frame(rq.data(), rn, t));
    const auto id = bob.simple(Op::requests, t, 0, 0).discovery.id;
    CHECK(bob.simple(Op::answer, t, 1, 0, id).status == Status::ok);  // Bob's start waits
    CHECK(bob.simple(Op::start, t).status == Status::ok);
    ana.discovery.phone_gone();
    bob.discovery.phone_gone();
    CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::busy);
    CHECK(ana.simple(Op::outgoing, t).status == Status::busy);
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy);
    CHECK(bob.simple(Op::start, t).status == Status::busy);
    CHECK(!bob.discovery.claim_start(PairingRole::responder, 1, t));
    CHECK(ana.discovery.queued_frames() == 0 && bob.discovery.queued_frames() == 0);
    // Bob still answers someone else's search.
    Board cy(22, "Cy");
    Air air({&cy, &bob});
    t += 20000;
    CHECK(cy.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 3000);
    CHECK(cy.simple(Op::heard, t + 3000, 0, 0).status == Status::ok);
    ++groups;
}

void stopping_a_search_drops_its_queued_probe() {
    scenario = "search stop";
    Board ana(23, "Ana");
    const std::uint64_t t = 110000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    CHECK(ana.discovery.queued_frames() == 1);
    CHECK(ana.simple(Op::search, t, 2).status == Status::ok);
    CHECK(ana.discovery.queued_frames() == 0);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    for (std::uint64_t u = t; u < t + 12000; u += 10) CHECK(!ana.discovery.next_frame(u, out.data(), size));
    ++groups;
}

// Several answers give several starts; a claim takes exactly the one named
// by role and code, never an expired one; the board keeps the newest five.
void claims_take_exactly_the_named_live_start() {
    scenario = "claims";
    Board ana(24, "Ana"), bob(25, "Bob");
    std::uint64_t t = 120000;
    const auto request = asked(ana, bob, t);
    std::vector<std::uint32_t> codes;
    for (std::uint8_t i = 0; i < 7; ++i) {
        w::Answer a{};
        a.request_token = request.own;
        a.answer_token = request.target;
        a.request_nonce = request.nonce;
        a.answer_nonce.fill(static_cast<std::uint8_t>(0x70 + i));
        const auto bytes = encoded(a);
        CHECK(ana.discovery.on_frame(bytes.data(), bytes.size(), t + i));
        codes.push_back(request_code(a.request_token, a.answer_token, a.request_nonce, a.answer_nonce));
    }
    t += 10;
    CHECK(!ana.discovery.claim_start(PairingRole::responder, codes[6], t));  // wrong role
    CHECK(!ana.discovery.claim_start(PairingRole::initiator, codes[6] % 999999 + 1, t));  // wrong code
    CHECK(!ana.discovery.claim_start(PairingRole::initiator, codes[0], t));  // the oldest gave way
    CHECK(ana.discovery.claim_start(PairingRole::initiator, codes[4], t));
    CHECK(!ana.discovery.claim_start(PairingRole::initiator, codes[4], t));  // once
    CHECK(ana.simple(Op::start, t).status == Status::ok);                    // others still listed
    // After the 2-minute window no start can be claimed.
    CHECK(!ana.discovery.claim_start(PairingRole::initiator, codes[6], t + 130000));
    CHECK(ana.simple(Op::start, t + 130000).status == Status::busy);
    ++groups;
}

// Deadlines and limits are measured from the latest time seen.
void deadlines_hold_when_the_clock_steps_back() {
    scenario = "deadlines and clock";
    Board ana(26, "Ana"), bob(27, "Bob");
    std::uint64_t t = 1'000'000;
    const auto request = asked(ana, bob, t);
    std::array<std::uint8_t, w::kMaxFrameBytes> rq{};
    const auto rn = w::encode(request, rq.data(), rq.size());
    CHECK(bob.discovery.on_frame(rq.data(), rn, t));
    const auto id = bob.simple(Op::requests, t, 0, 0).discovery.id;
    const auto back = t - 500000;
    // The request's remaining time does not grow when the clock steps back.
    const auto left = bob.simple(Op::requests, back, 0, 0).discovery.remaining_ms;
    CHECK(left <= 300000 && left > 290000);
    CHECK(bob.simple(Op::answer, t, 1, 0, id).status == Status::ok);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    CHECK(bob.discovery.next_frame(t, out.data(), size));  // the answer
    // A copy of the request a moment later, then with the clock stepped back:
    // at most one more answer within the second.
    CHECK(bob.discovery.on_frame(rq.data(), rn, t + 100));
    unsigned answers = 0;
    while (bob.discovery.next_frame(t + 100, out.data(), size)) ++answers;
    CHECK(bob.discovery.on_frame(rq.data(), rn, back));
    while (bob.discovery.next_frame(back, out.data(), size)) ++answers;
    CHECK(answers <= 1);
    // The start's remaining time is measured from the latest time, too.
    const auto start = bob.simple(Op::start, back);
    CHECK(start.status == Status::ok && start.discovery.remaining_ms <= 120000 && start.discovery.remaining_ms > 110000);
    // A search: no extra probe when the clock steps back, and it ends on time.
    Board cy(28, "Cy");
    CHECK(cy.simple(Op::search, t, 1).status == Status::ok);
    CHECK(cy.discovery.next_frame(t, out.data(), size));       // probe 1
    CHECK(!cy.discovery.next_frame(back, out.data(), size));   // not due yet
    CHECK(cy.discovery.next_frame(t + 2000, out.data(), size)); // probe 2
    CHECK(cy.discovery.next_frame(t + 4000, out.data(), size)); // probe 3
    CHECK(!cy.discovery.next_frame(t + 6000, out.data(), size)); // 3 per search
    ++groups;
}

// The outbox keeps the newest frames when full.
void a_full_outbox_keeps_the_newest_frames() {
    scenario = "outbox full";
    ResponderLimits fast{};
    fast.gap_ms = 0;
    Random random(29);
    BoardDiscovery bob(random, key(29), BoardDiscoveryTiming{}, fast);
    bob.set_profile(reinterpret_cast<const std::uint8_t*>("Bob"), 3, true);
    std::array<std::uint8_t, w::kMaxFrameBytes> bytes{};
    for (std::uint8_t i = 0; i < 9; ++i) {
        w::Probe probe{};
        probe.id = {i, 1, 1, 1};
        const auto n = w::encode(probe, bytes.data(), bytes.size());
        CHECK(bob.on_frame(bytes.data(), n, 130000 + i * 100));
    }
    CHECK(bob.queued_frames() == kDiscoveryOutbox);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    unsigned sent = 0;
    bool oldest_sent = false;
    for (std::uint64_t t = 131000; t < 133000; t += 10) {
        while (bob.next_frame(t, out.data(), size)) {
            ++sent;
            w::Frame f{};
            CHECK(w::decode(out.data(), size, f) == w::DecodeResult::ok);
            if (f.reply.probe[0] == 0) oldest_sent = true;
        }
    }
    CHECK(sent == kDiscoveryOutbox && !oldest_sent);
    ++groups;
}

// Part 2 wiring: the board's phone watch calls phone_gone() when the phone
// disconnects and when another owner or connection takes its place, through
// the same BoardDiscovery the board composes; the same session keeps its state.
void the_phone_watch_forgets_on_disconnect_and_on_a_new_session() {
    scenario = "phone watch";
    using Change = DiscoveryPhoneWatch::Change;
    DeviceNameAuthority phone{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 1000};
    for (int variant = 0; variant < 3; ++variant) {
        Board ana(30 + variant, "Ana"), bob(40 + variant, "Bob");
        DiscoveryPhoneWatch watch;
        std::uint64_t t = 200000;
        CHECK(watch.observe(phone, ana.discovery) == Change::none);
        const auto request = asked(ana, bob, t);
        (void)request;
        CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::ok);
        CHECK(ana.simple(Op::outgoing, t).status == Status::ok);
        // The same session: nothing is forgotten.
        auto same = phone;
        same.now_ms += 500;
        CHECK(watch.observe(same, ana.discovery) == Change::none);
        CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::ok);
        auto next = phone;
        if (variant == 0) next.phase = DeviceNamePhase::disconnected;      // the phone goes away
        if (variant == 1) ++next.context.session_nonce;                     // a new connection
        if (variant == 2) ++next.context.owner_generation;                  // another owner
        const auto change = watch.observe(next, ana.discovery);
        CHECK(change == (variant == 0 ? Change::gone : variant == 1 ? Change::replaced : Change::new_owner));
        CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::busy);
        CHECK(ana.simple(Op::outgoing, t).status == Status::busy);
        CHECK(ana.discovery.queued_frames() == 0);
        // Seeing the same state again changes nothing more.
        CHECK(watch.observe(next, ana.discovery) == Change::none);
    }
    ++groups;
}

// I-282 (DESIGN.md 3.5): requests from others waiting for an answer (at most
// 3) stay in RAM while the same owner's phone is away: across a disconnect,
// a reconnect and another connection of that owner. The phone's own data
// (its list, its request) never stays. Another owner (another owner
// generation) finds no waiting request, whether it reconnects after a
// disconnect or takes the place of a linked phone.
void waiting_requests_stay_for_the_same_owner() {
    scenario = "waiting requests and the owner";
    using Change = DiscoveryPhoneWatch::Change;
    const DeviceNameAuthority phone{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 1000};
    for (int variant = 0; variant < 2; ++variant) {
        Board ana(80 + variant, "Ana"), fay(90 + variant, "Fay");
        DiscoveryPhoneWatch watch;
        std::uint64_t t = 300000;
        CHECK(watch.observe(phone, ana.discovery) == Change::none);
        // Four people ask Ana; she holds the newest three.
        std::vector<std::unique_ptr<Board>> askers;
        std::vector<std::uint32_t> held;
        for (std::uint8_t i = 0; i < 4; ++i) {
            t += 20000;  // Ana replies to a new search at most every 15 s
            askers.push_back(std::make_unique<Board>(static_cast<std::uint8_t>(100 + 10 * variant + i), "Asker"));
            const auto request = asked(*askers.back(), ana, t);
            std::array<std::uint8_t, w::kMaxFrameBytes> rq{};
            const auto rn = w::encode(request, rq.data(), rq.size());
            CHECK(ana.discovery.on_frame(rq.data(), rn, t));
        }
        const auto count = [&] {
            std::size_t n = 0;
            while (n < kWaitingRequests && ana.simple(Op::requests, t, 0, static_cast<std::uint8_t>(n)).status == Status::ok) ++n;
            return n;
        };
        CHECK(count() == kWaitingRequests);
        for (std::uint8_t i = 0; i < kWaitingRequests; ++i)
            held.push_back(ana.simple(Op::requests, t, 0, i).discovery.id);
        // Ana's phone's own data: a list and a request of its own.
        t += 20000;
        {
            Air air({&ana, &fay});
            CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
            air.run(t, t + 3000);
            t += 3000;
            const auto heard = ana.simple(Op::heard, t, 0, 0);
            CHECK(heard.status == Status::ok && ana.phone(ask_for(heard), t).status == Status::ok);
        }
        CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::ok);
        CHECK(ana.simple(Op::outgoing, t).status == Status::ok);
        const auto same_requests = [&] {
            for (std::uint8_t i = 0; i < kWaitingRequests; ++i) {
                const auto r = ana.simple(Op::requests, t, 0, i);
                if (r.status != Status::ok || r.discovery.id != held[i]) return false;
            }
            return count() == kWaitingRequests;
        };
        const auto own_gone = [&] {
            return ana.simple(Op::heard, t, 0, 0).status == Status::busy &&
                   ana.simple(Op::outgoing, t).status == Status::busy && ana.discovery.queued_frames() == 0;
        };
        // The phone goes away: its own data goes, the waiting requests stay.
        auto away = phone;
        away.phase = DeviceNamePhase::disconnected;
        CHECK(watch.observe(away, ana.discovery) == Change::gone);
        CHECK(own_gone() && same_requests());
        // The same owner reconnects (a new connection): still there, and
        // another connection of that owner taking its place keeps them too.
        auto back = phone;
        ++back.context.transport_generation;
        ++back.context.session_nonce;
        CHECK(watch.observe(back, ana.discovery) == Change::none);
        CHECK(same_requests());
        auto other_link = back;
        ++other_link.context.session_nonce;
        CHECK(watch.observe(other_link, ana.discovery) == Change::replaced);
        CHECK(same_requests());
        // Another owner: nothing waits for it.
        auto next_owner = other_link;
        ++next_owner.context.owner_generation;
        if (variant == 0) {  // after a disconnect
            CHECK(watch.observe(away, ana.discovery) == Change::gone);
            CHECK(same_requests());
            ++next_owner.context.session_nonce;
        }
        CHECK(watch.observe(next_owner, ana.discovery) == Change::new_owner);
        CHECK(count() == 0 && own_gone());
        // Seeing that owner again changes nothing more.
        CHECK(watch.observe(next_owner, ana.discovery) == Change::none);
    }
    ++groups;
}

// #419 review: every way in goes through the phone-bound gate, which checks
// the phone first. A phone that takes another's place inside one board tick
// (no tick in between) never reads or uses the earlier phone's state: its
// list, request, starts and claims. A start claimed before the phone changed
// settles nothing afterwards.
struct PhoneSource final : opentrail::companion::DeviceNameAuthoritySource {
    DeviceNameAuthority value{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 1000};
    DeviceNameAuthority current() noexcept override { return value; }
};
unsigned g_gate_reports = 0;
void count_gate_report(PhoneBoundDiscovery::Change) { ++g_gate_reports; }

void the_gate_checks_the_phone_on_every_use() {
    scenario = "phone-bound gate";
    using Change = PhoneBoundDiscovery::Change;
    {
        // No authority source, or no owner yet: nothing is available.
        Board lone(60, "Lone");
        PhoneBoundDiscovery gate;
        gate.attach(lone.discovery);
        CHECK(gate.discovery(DirectConfigurationCommand{Op::heard}, 1000).status == Status::unavailable);
        CHECK(!gate.start_waiting(true, 1, 1000) && !gate.claim(PairingRole::initiator, 1, 1000));
        PhoneSource phone;
        PhoneBoundDiscovery empty;
        empty.bind(phone);
        CHECK(empty.discovery(DirectConfigurationCommand{Op::heard}, 1000).status == Status::unavailable);
    }
    for (int variant = 0; variant < 4; ++variant) {
        Board ana(61 + variant, "Ana"), bob(71 + variant, "Bob");
        PhoneSource phone;
        PhoneBoundDiscovery gate;
        gate.bind(phone);
        gate.attach(ana.discovery);
        gate.on_change(&count_gate_report);
        g_gate_reports = 0;
        std::uint64_t t = 300000;
        CHECK(gate.watch() == Change::none);  // the first phone
        const auto request = asked(ana, bob, t);
        // An answer gives Ana a start.
        w::Answer a{};
        a.request_token = request.own;
        a.answer_token = request.target;
        a.request_nonce = request.nonce;
        a.answer_nonce.fill(0x5a);
        const auto bytes = encoded(a);
        CHECK(gate.on_frame(bytes.data(), bytes.size(), t));
        const auto code = request_code(a.request_token, a.answer_token, a.request_nonce, a.answer_nonce);
        DirectConfigurationCommand heard{Op::heard};
        // The same phone sees its state.
        CHECK(gate.discovery(heard, t).status == Status::ok);
        CHECK(gate.discovery(DirectConfigurationCommand{Op::outgoing}, t).status == Status::ok);
        CHECK(gate.start_waiting(true, code, t) && !gate.start_waiting(false, code, t));
        std::optional<PairingStart> claimed;
        if (variant == 3) {
            claimed = gate.claim(PairingRole::initiator, code, t);  // claimed, then the phone changes
            CHECK(claimed.has_value());
        }
        // Inside one tick: no watch() call between the change and the next use.
        if (variant == 0) ++phone.value.context.session_nonce;       // reconnect, new connection
        if (variant == 1) ++phone.value.context.owner_generation;    // another owner
        if (variant == 2) phone.value.phase = DeviceNamePhase::disconnected;
        if (variant == 3) ++phone.value.context.transport_generation;
        phone.value.now_ms += 100;
        const auto heard_now = gate.discovery(heard, t + 100);
        CHECK(heard_now.status == Status::busy);
        CHECK(g_gate_reports == 1);
        if (variant == 2) {  // the phone comes back as a new session
            phone.value.phase = DeviceNamePhase::connected;
            ++phone.value.context.session_nonce;
        }
        CHECK(gate.discovery(DirectConfigurationCommand{Op::outgoing}, t + 200).status == Status::busy);
        CHECK(!gate.start_waiting(true, code, t + 200));
        CHECK(!gate.claim(PairingRole::initiator, code, t + 200));
        CHECK(gate.discovery(DirectConfigurationCommand{Op::start}, t + 200).status == Status::busy);
        if (claimed) CHECK(!gate.confirm(*claimed, t + 300));  // its request went with the phone
        CHECK(ana.discovery.queued_frames() == 0);
        CHECK(g_gate_reports == 1);  // a connected phone after a seen disconnect is no second change
    }
    ++groups;
}

// I-287: a frame already given to the radio (waiting out a CAD back-off) goes
// only while the outbox would still hold it: never after Discoverable off or
// the phone gone; a probe not after its search stopped or restarted.
std::vector<std::uint8_t> probe_bytes(std::uint8_t id) {
    w::Probe probe{};
    probe.id = {id, id, id, id};
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    const auto n = w::encode(probe, out.data(), out.size());
    CHECK(n != 0);
    return {out.begin(), out.begin() + n};
}
bool hand_reply(Board& bob, std::uint8_t probe_id, std::uint64_t t) {
    const auto probe = probe_bytes(probe_id);
    CHECK(bob.discovery.on_frame(probe.data(), probe.size(), t));
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    for (std::uint64_t u = t; u < t + 2000; u += 10) {
        if (bob.discovery.next_frame(u, out.data(), size)) {
            w::Frame f{};
            CHECK(w::decode(out.data(), size, f) == w::DecodeResult::ok && f.type == w::FrameType::person_reply);
            return true;
        }
    }
    return false;
}

void a_frame_in_the_radio_goes_only_while_wanted() {
    scenario = "frame in the radio";
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    {
        // A reply handed to the radio, then Bob hides: withdrawn.
        Board bob(80, "Bob");
        CHECK(!bob.discovery.handed_frame_wanted());
        CHECK(hand_reply(bob, 1, 400000));
        CHECK(bob.discovery.handed_frame_wanted());
        bob.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Bob"), 3, false);
        CHECK(!bob.discovery.handed_frame_wanted());
        // Showing again does not bring it back.
        bob.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Bob"), 3, true);
        CHECK(!bob.discovery.handed_frame_wanted());
        // A profile write that keeps Bob discoverable withdraws nothing.
        CHECK(hand_reply(bob, 2, 420000));
        bob.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Bobby"), 5, true);
        CHECK(bob.discovery.handed_frame_wanted());
        // A name that is not valid makes Bob not discoverable: withdrawn.
        const std::uint8_t bad[] = {'B', 0x01};
        bob.discovery.set_profile(bad, sizeof bad, true);
        CHECK(!bob.discovery.discoverable() && !bob.discovery.handed_frame_wanted());
    }
    {
        // The phone is gone: withdrawn. A restart (reset): withdrawn.
        Board bob(81, "Bob");
        CHECK(hand_reply(bob, 3, 400000));
        bob.discovery.phone_gone();
        CHECK(!bob.discovery.handed_frame_wanted());
        CHECK(hand_reply(bob, 4, 420000));
        bob.discovery.reset();
        CHECK(!bob.discovery.handed_frame_wanted());
    }
    {
        // A probe in the radio: a stopped or restarted search withdraws it.
        Board ana(82, "Ana");
        std::uint64_t t = 500000;
        CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
        CHECK(ana.discovery.next_frame(t, out.data(), size));
        CHECK(ana.discovery.handed_frame_wanted());
        CHECK(ana.simple(Op::search, t, 2).status == Status::ok);
        CHECK(!ana.discovery.handed_frame_wanted());
        CHECK(ana.simple(Op::search, t + 10, 1).status == Status::ok);
        CHECK(ana.discovery.next_frame(t + 10, out.data(), size));
        CHECK(ana.simple(Op::search, t + 20, 1).status == Status::ok);  // a new search
        CHECK(!ana.discovery.handed_frame_wanted());
        // Hiding withdraws a probe too, as it drops queued probes; the
        // search's next probe is queued afresh at its time.
        CHECK(ana.discovery.next_frame(t + 20, out.data(), size));
        ana.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Ana"), 3, false);
        CHECK(!ana.discovery.handed_frame_wanted());
    }
    {
        // A request in the radio: a new search (probes only) leaves it; hiding withdraws it.
        Board ana(83, "Ana"), bob(84, "Bob");
        std::uint64_t t = 600000;
        (void)asked(ana, bob, t);  // the request is handed to the radio
        CHECK(ana.discovery.handed_frame_wanted());
        CHECK(ana.simple(Op::search, t, 2).status == Status::ok);
        CHECK(ana.discovery.handed_frame_wanted());
        ana.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Ana"), 3, false);
        CHECK(!ana.discovery.handed_frame_wanted());
    }
    {
        // Through the phone-bound gate, as the board asks: a phone that changed
        // inside one tick withdraws the frame before the radio sends it.
        Board bob(85, "Bob");
        PhoneSource phone;
        PhoneBoundDiscovery gate;
        CHECK(!gate.launch_allowed());  // no owner, no authority source
        gate.bind(phone);
        gate.attach(bob.discovery);
        CHECK(gate.watch() == PhoneBoundDiscovery::Change::none);
        CHECK(!gate.launch_allowed());  // nothing handed yet
        const auto probe = probe_bytes(5);
        CHECK(gate.on_frame(probe.data(), probe.size(), 700000));
        bool handed = false;
        for (std::uint64_t u = 700000; u < 702000 && !handed; u += 10) handed = gate.next_frame(u, out.data(), size);
        CHECK(handed && gate.launch_allowed());
        ++phone.value.context.session_nonce;
        CHECK(!gate.launch_allowed());
    }
    ++groups;
}

// Audit A-9: one accepted pairing at a time. The first accepted start moves to
// the board's list at once; a second accept must still wait until the phone's
// begin claims the first (or it expires).
void a_second_accept_waits_for_the_first_start() {
    scenario = "one accept at a time";
    Board bob(90, "Bob"), ana(91, "Ana"), cy(92, "Cy");
    std::uint64_t t = 800000;
    const auto from_ana = asked(ana, bob, t);
    t += 20000;  // Bob's first replies to different probes are 15 s apart
    const auto from_cy = asked(cy, bob, t);
    for (const auto* request : {&from_ana, &from_cy}) {
        std::array<std::uint8_t, w::kMaxFrameBytes> rq{};
        const auto rn = w::encode(*request, rq.data(), rq.size());
        CHECK(bob.discovery.on_frame(rq.data(), rn, t));
    }
    const auto first = bob.simple(Op::requests, t, 0, 0).discovery.id;
    const auto second = bob.simple(Op::requests, t, 0, 1).discovery.id;
    CHECK(first != 0 && second != 0 && first != second);
    CHECK(bob.simple(Op::answer, t, 1, 0, first).status == Status::ok);
    CHECK(bob.simple(Op::answer, t, 1, 0, second).status == Status::busy);
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::ok);  // still waiting, not lost
    const auto start = bob.simple(Op::start, t);
    CHECK(start.status == Status::ok && start.discovery.role == 2);
    CHECK(bob.discovery.claim_start(PairingRole::responder, start.discovery.code, t));
    CHECK(bob.simple(Op::answer, t, 1, 0, second).status == Status::ok);
    // And after a start expires unclaimed, the next accept goes too.
    Board dee(93, "Dee"), eve(94, "Eve"), fay(95, "Fay");
    t += 20000;
    const auto from_eve = asked(eve, dee, t);
    t += 20000;
    const auto from_fay = asked(fay, dee, t);
    for (const auto* request : {&from_eve, &from_fay}) {
        std::array<std::uint8_t, w::kMaxFrameBytes> rq{};
        const auto rn = w::encode(*request, rq.data(), rq.size());
        CHECK(dee.discovery.on_frame(rq.data(), rn, t));
    }
    const auto a = dee.simple(Op::requests, t, 0, 0).discovery.id;
    const auto b = dee.simple(Op::requests, t, 0, 1).discovery.id;
    CHECK(dee.simple(Op::answer, t, 1, 0, a).status == Status::ok);
    CHECK(dee.simple(Op::answer, t + 1000, 1, 0, b).status == Status::busy);
    CHECK(dee.simple(Op::answer, t + 121000, 1, 0, b).status == Status::ok);  // the first start's 2 minutes ended
    ++groups;
}

void three_people_listed() {
    scenario = "three people";
    Board ana(10, "Ana"), bob(11, "Bob"), cy(12, "Cy"), dee(13, "Dee");
    Air air({&ana, &bob, &cy, &dee});
    std::uint64_t t = 60000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 9000);
    t += 9000;
    unsigned listed = 0;
    for (std::uint8_t i = 0; i < 16; ++i) if (ana.simple(Op::heard, t, 0, i).status == Status::ok) ++listed;
    CHECK(listed == 3);
    ++groups;
}

// D-295: a board's blocked and trusted keys; D-296: and its contact secrets.
struct Keys final : DiscoveryPeerPolicy {
    std::vector<IdentityKey> blocked, trusted;
    std::vector<std::pair<IdentityKey, ContactSecret>> secrets;
    bool only_contacts{false};
    bool usable(const IdentityKey& k) const {
        for (const auto& b : blocked) if (b == k) return false;
        for (const auto& b : trusted) if (b == k) return true;
        return false;
    }
    PeerStanding standing(const w::ProbeId& probe, const w::Salt& salt, const w::Token& token) override {
        for (const auto& k : blocked) if (token_matches(k, probe, salt, token)) return PeerStanding::blocked;
        for (const auto& k : trusted) if (token_matches(k, probe, salt, token)) return PeerStanding::trusted;
        return PeerStanding::unknown;
    }
    bool contacts_only() override { return only_contacts; }
    std::optional<IdentityKey> again_asker(const w::Request& request) override {
        for (const auto& [k, c] : secrets) if (usable(k) && again_tag_matches(c, request)) return k;
        return std::nullopt;
    }
    std::optional<ContactSecret> contact_secret_for(const IdentityKey& peer) override {
        for (const auto& [k, c] : secrets) if (k == peer && usable(k)) return c;
        return std::nullopt;
    }
    // D-304: each side's saved counters.
    std::uint32_t sent{0};
    std::vector<std::pair<IdentityKey, std::uint32_t>> seen;
    bool fail_save{false};
    bool is_contact(const IdentityKey& peer) override { return usable(peer); }
    std::optional<std::uint32_t> next_again_counter(const IdentityKey& peer) override {
        if (!usable(peer) || fail_save) return std::nullopt;
        return ++sent;
    }
    bool accept_again_counter(const IdentityKey& peer, std::uint32_t n) override {
        if (!usable(peer)) return false;
        return take(peer, n);
    }
    bool take(const IdentityKey& peer, std::uint32_t n) {
        for (auto& [k, v] : seen) if (k == peer) { if (n <= v) return false; v = n; return true; }
        seen.emplace_back(peer, n);
        return true;
    }
    // D-328: devices removed from contacts, kept with their secret.
    std::vector<IdentityKey> removed;
    bool is_removed(const IdentityKey& k) const {
        for (const auto& b : blocked) if (b == k) return false;
        for (const auto& r : removed) if (r == k) return true;
        return false;
    }
    std::optional<IdentityKey> removed_asker(const w::Request& request) override {
        for (const auto& [k, c] : secrets) if (is_removed(k) && again_tag_matches(c, request)) return k;
        return std::nullopt;
    }
    bool accept_removed_counter(const IdentityKey& peer, std::uint32_t n) override {
        return is_removed(peer) && take(peer, n);
    }
};

// I-407 (bench 2026-12-16): the Note20 found no one three times. Board B heard
// every probe and answered none; it had been hidden since the 12-15 bench (its
// last "discoverable=0"), and nothing on the board said so. Each probe is now
// counted as answered or refused, with the reason, for the bench log.
void probe_outcomes_are_counted() {
    scenario = "I-407 each probe is answered or refused, with the reason";
    using Counters = BoardDiscovery::ProbeCounters;
    Board ana(71, "Ana"), bob(72, "Bob", false);  // Bob hidden, as board B was
    Keys bob_keys;
    bob.discovery.set_policy(&bob_keys);
    Air air({&ana, &bob});
    std::uint64_t t = 10000;
    CHECK((bob.discovery.probe_counters() == Counters{}));
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 9000);
    t += 9000;
    CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::busy);  // found no one
    auto c = bob.discovery.probe_counters();
    CHECK(c.heard == 3 && c.hidden == 3 && c.answered == 0 && c.blocked == 0 && c.limited == 0);

    // Discoverable on: the first probe of the next search is answered; its
    // repeats, from a search that heard Bob, are kept quiet (limited).
    bob.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Bob"), 3, true);
    t += 600000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 9000);
    t += 9000;
    CHECK(ana.simple(Op::heard, t, 0, 0).status == Status::ok);
    c = bob.discovery.probe_counters();
    CHECK(c.heard == 6 && c.hidden == 3 && c.answered >= 1 && c.answered + c.limited == 3 && c.blocked == 0);

    // Bob blocks Ana: her probes are refused as blocked.
    bob_keys.blocked.push_back(ana.identity);
    const auto before = c;
    t += 600000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 9000);
    t += 9000;
    c = bob.discovery.probe_counters();
    CHECK(c.heard == before.heard + 3 && c.blocked == 3 && c.answered == before.answered &&
          c.hidden == before.hidden && c.limited == before.limited);
    ++groups;
}

// I-557: a repeater sends every frame of a search back to the board that
// searches. It must not answer itself, during the search or after it.
void a_board_never_answers_its_own_search() {
    scenario = "I-557 own search heard back";
    Board ana(81, "Ana"), bob(82, "Bob");
    const std::uint64_t t = 110000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    std::uint64_t u = t;
    while (!ana.discovery.next_frame(u, out.data(), size)) CHECK((u += 10) < t + 9000);
    const auto probe = out;
    const auto probe_size = size;
    CHECK(ana.discovery.on_frame(probe.data(), probe_size, u + 100));
    CHECK((ana.discovery.probe_counters() == BoardDiscovery::ProbeCounters{}));
    CHECK(ana.discovery.responder().replies_in_window(u + 100) == 0);
    CHECK(ana.simple(Op::search, u + 200, 2).status == Status::ok);  // the search stops
    CHECK(ana.discovery.on_frame(probe.data(), probe_size, u + 300));
    CHECK(ana.discovery.queued_frames() == 0);
    // Everyone else answers it, and Ana answers others.
    CHECK(bob.discovery.on_frame(probe.data(), probe_size, u + 100) && bob.discovery.queued_frames() == 1);
    CHECK(bob.simple(Op::search, u, 1).status == Status::ok);
    for (u += 30000; !bob.discovery.next_frame(u, out.data(), size) ||
                     (out[2] & 0x0fU) != static_cast<std::uint8_t>(w::FrameType::probe); u += 10) CHECK(u < t + 60000);
    CHECK(ana.discovery.on_frame(out.data(), size, u) && ana.discovery.probe_counters().answered == 1);
    ++groups;
}

// The heard entry with this name's first letter.
DirectConfigurationResult heard_named(Board& board, char first, std::uint64_t now) {
    for (std::uint8_t i = 0; i < 16; ++i) {
        const auto heard = board.simple(Op::heard, now, 0, i);
        if (heard.status != Status::ok) break;
        if (heard.discovery.name[0] == first) return heard;
    }
    return DirectConfigurationResult{Op::heard, Status::busy};
}

DirectConfigurationCommand again_with(const IdentityKey& peer) {
    DirectConfigurationCommand again{Op::again};
    std::copy(peer.begin(), peer.end(), again.binding.peer.begin());
    return again;
}

// D-296: a contact starts a chat again with no search, also while the other
// board is not discoverable; strangers and blocked devices still see nothing.
void starting_again_needs_a_contact_and_the_phone() {
    scenario = "D-296 starting again through the board";
    Board ana(1, "Ana"), bob(2, "Bob", false), carol(3, "Carol");
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x41);
    two.fill(0x42);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.trusted.push_back(ana.identity);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    bob_keys.blocked.push_back(carol.identity);
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    Air air({&ana, &bob, &carol});
    std::uint64_t t = 10000;
    CHECK(!bob.discovery.discoverable());
    // Not a contact on Ana's board (Carol): nothing goes.
    CHECK(ana.phone(again_with(carol.identity), t).status == Status::stale);
    // A contact whose secret has not been exchanged yet: unavailable (chat once more).
    ana_keys.trusted.push_back(carol.identity);
    CHECK(ana.phone(again_with(carol.identity), t).status == Status::unavailable);
    ana_keys.trusted.pop_back();
    // D-304: a counter that cannot be saved: nothing goes.
    ana_keys.fail_save = true;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::busy);
    ana_keys.fail_save = false;
    CHECK(ana.discovery.queued_frames() == 0 && ana_keys.sent == 0);
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    // Bob's phone is not linked: nothing is answered, and no card is held.
    air.run(t, t + 7000);
    t += 7000;
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy);
    CHECK(bob.simple(Op::start, t).status == Status::busy && ana.simple(Op::start, t).status == Status::busy);
    CHECK(ana.simple(Op::outgoing, t).discovery.state == 1);
    // Linked: Ana's next repeat is answered by Bob's hidden board itself.
    bob.discovery.set_phone_linked(true);
    air.run(t, t + 4000);
    t += 4000;
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy);
    const auto sa = ana.simple(Op::start, t);
    const auto sb = bob.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sb.status == Status::ok && sa.discovery.code == sb.discovery.code);
    CHECK(sa.discovery.role == 1 && sa.discovery.again == 1 && sa.discovery.name_size == 0 &&
          sb.discovery.role == 2 && sb.discovery.again == 1 && sb.discovery.name_size == 3);
    const auto cb = bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t);
    CHECK(cb && cb->again && candidate_matches(*cb, ana.identity) && !candidate_matches(*cb, carol.identity));
    const auto ca = ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t);
    CHECK(ca && candidate_matches(*ca, bob.identity) && !candidate_matches(*ca, carol.identity));
    CHECK(ana_keys.sent == 1 && bob_keys.seen.size() == 1 && bob_keys.seen[0].second == 1);
    // Hidden, Bob is never listed in a search, by Ana or by Carol.
    t += 20000;
    CHECK(ana.simple(Op::search, t, 1).status == Status::ok);
    CHECK(carol.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    CHECK(heard_named(ana, 'B', t).status == Status::busy && heard_named(carol, 'B', t).status == Status::busy);
    // Visible again, Carol (blocked) still never lists Bob, and Bob's board
    // sends nothing for her probes; Ana does list him.
    bob.discovery.set_profile(reinterpret_cast<const std::uint8_t*>("Bob"), 3, true);
    t += 20000;
    const auto sent_before = air.sent;
    const auto replies_before = bob.discovery.responder().replies_in_window(t);
    CHECK(carol.simple(Op::search, t, 1).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    CHECK(air.sent > sent_before);  // Carol's probes went
    CHECK(heard_named(carol, 'B', t).status == Status::busy && heard_named(carol, 'A', t).status == Status::ok);
    CHECK(bob.discovery.queued_frames() == 0 && bob.discovery.responder().replies_in_window(t) == replies_before);
    // A phone that goes away can no longer have a chat started again.
    bob.discovery.phone_gone();
    t += 20000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    CHECK(bob.simple(Op::start, t).status == Status::busy && ana.simple(Op::start, t).status == Status::busy);
    // Removed from Bob's contacts: Ana's request gets nothing, linked or not.
    bob.discovery.set_phone_linked(true);
    bob_keys.trusted.clear();
    t += 20000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    CHECK(bob.simple(Op::start, t).status == Status::busy && ana.simple(Op::start, t).status == Status::busy);
    ++groups;
}

// I-391 (bench 2026-12-16, step R1): the board that still holds the chat asks
// to start again (D-306). The answer makes its start; its phone must read and
// claim it within the 2-minute window. On the bench the claim never came, and
// 128 s later only a plain code begin (which cannot match). The counters show
// each step in the board log; a start read late is gone, never claimed.
void the_holding_boards_start_waits_two_minutes_for_its_phone() {
    scenario = "I-391 the asker's start and its counters";
    for (int late = 0; late < 2; ++late) {
        Board ana(11 + late, "Ana"), bob(21 + late, "Bob");
        Keys ana_keys, bob_keys;
        ContactHalf one{}, two{};
        one.fill(0x61);
        two.fill(0x62);
        ContactSecret secret{};
        CHECK(contact_secret(one, two, secret));
        ana_keys.trusted.push_back(bob.identity);
        ana_keys.secrets.emplace_back(bob.identity, secret);
        bob_keys.trusted.push_back(ana.identity);
        bob_keys.secrets.emplace_back(ana.identity, secret);
        ana.discovery.set_policy(&ana_keys);
        bob.discovery.set_policy(&bob_keys);
        ana.discovery.set_phone_linked(true);
        bob.discovery.set_phone_linked(true);
        Air air({&ana, &bob});
        std::uint64_t t = 10000;
        CHECK((ana.discovery.start_counters(t) == BoardDiscovery::StartCounters{}));
        CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
        air.run(t, t + 4000);
        t += 4000;
        auto counts = ana.discovery.start_counters(t);
        CHECK(counts.answers_taken >= 1 && counts.starts_read == 0 && counts.starts_claimed == 0 &&
              counts.starts_expired == 0);
        if (late == 0) {
            // Read (twice: one start, counted once), then claimed in time.
            const auto start = ana.simple(Op::start, t);
            CHECK(start.status == Status::ok && start.discovery.role == 1 && start.discovery.again == 1 &&
                  start.discovery.remaining_ms > 110000);
            CHECK(ana.simple(Op::start, t + 1000).status == Status::ok);
            CHECK(ana.discovery.claim_start(PairingRole::initiator, start.discovery.code, t + 2000));
            counts = ana.discovery.start_counters(t + 2000);
            CHECK(counts.starts_read == 1 && counts.starts_claimed == 1 && counts.starts_expired == 0);
        } else {
            // Read, but the begin comes 128 s after the answer, as on the bench.
            const auto start = ana.simple(Op::start, t);
            CHECK(start.status == Status::ok);
            t += 128000;
            CHECK(ana.simple(Op::start, t).status == Status::busy);
            CHECK(!ana.discovery.claim_start(PairingRole::initiator, start.discovery.code, t));
            counts = ana.discovery.start_counters(t);
            CHECK(counts.starts_read == 1 && counts.starts_claimed == 0 && counts.starts_expired >= 1);
        }
    }
    ++groups;
}

// I-391 (bench 2026-12-16): B held the chat A had ended and asked to start
// again. B's loop took about 270 ms while it held the chat, and a board re-arms
// receive only in its loop: after each of its requests B heard nothing for that
// long. A answered at once, every time, and B never took an answer. An answer
// sent after answer_after_ms reaches it.
void the_holding_board_hears_the_answer_to_its_request() {
    scenario = "I-391 the asker holding a chat hears the answer";
    for (int wait = 0; wait < 2; ++wait) {
        BoardDiscoveryTiming timing{};
        if (wait == 0) timing.answer_after_ms = 0;  // as on the bench
        Board bob(51, "Bob", true, timing), ana(61, "Ana", true, timing);
        Keys ana_keys, bob_keys;
        ContactHalf one{}, two{};
        one.fill(0x71);
        two.fill(0x72);
        ContactSecret secret{};
        CHECK(contact_secret(one, two, secret));
        ana_keys.trusted.push_back(bob.identity);
        ana_keys.secrets.emplace_back(bob.identity, secret);
        bob_keys.trusted.push_back(ana.identity);
        bob_keys.secrets.emplace_back(ana.identity, secret);
        ana.discovery.set_policy(&ana_keys);
        bob.discovery.set_policy(&bob_keys);
        ana.discovery.set_phone_linked(true);
        bob.discovery.set_phone_linked(true);
        Air air({&ana, &bob});
        air.deaf_after_send_ms = 270;
        std::uint64_t t = 10000;
        CHECK(bob.phone(again_with(ana.identity), t).status == Status::ok);  // Bob holds the chat and asks
        air.run(t, t + 10000);
        t += 10000;
        const auto counts = bob.discovery.start_counters(t);
        if (wait == 0) {
            CHECK(counts.answers_taken == 0);  // every answer came while Bob was deaf
            CHECK(bob.simple(Op::start, t).status == Status::busy);
        } else {
            CHECK(counts.answers_taken >= 1);
            const auto start = bob.simple(Op::start, t);
            CHECK(start.status == Status::ok && start.discovery.role == 1 && start.discovery.again == 1);
        }
        // Ana answered either way: her start waits for her phone.
        CHECK(ana.simple(Op::start, t).status == Status::ok);
    }
    ++groups;
}

// D-306 (bench 2026-12-15): A ended the chat; B's text went unanswered and
// its phone asked to start again. A's board answered and its phone began the
// pairing at once, so A's radio belonged to the pairing; B never heard that
// first answer. A must still answer B's next copy while its pairing waits
// (answers only), or nothing starts until the pairing's request ends.
void an_again_answer_still_goes_while_the_pairing_waits() {
    scenario = "D-306 the answer goes again during the pairing";
    Board ana(1, "Ana"), bob(2, "Bob", false);
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x51);
    two.fill(0x52);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.trusted.push_back(ana.identity);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    bob.discovery.set_phone_linked(true);
    Air air({&ana, &bob});
    air.lose_answers = 1;  // Bob's first answer is not heard by Ana
    std::uint64_t t = 10000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 2000);
    t += 2000;
    // Bob's board answered and gave its phone the start; the phone began, so
    // Bob's radio now belongs to that pairing.
    const auto sb = bob.simple(Op::start, t);
    CHECK(sb.status == Status::ok && sb.discovery.again == 1 && air.lost >= 1);
    CHECK(bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t));
    air.pairing.push_back(&bob);
    CHECK(ana.simple(Op::start, t).status == Status::busy);  // Ana heard nothing yet
    // Ana repeats her request; Bob answers it although his pairing holds the radio.
    air.run(t, t + 8000);
    t += 8000;
    const auto sa = ana.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sa.discovery.role == 1 && sa.discovery.again == 1 &&
          sa.discovery.code == sb.discovery.code);
    // Without that rule nothing would come: a board in a pairing sends no
    // other discovery frame (no probe reply, no request of its own).
    CHECK(bob.discovery.queued_frames() == 0);
    ++groups;
}

}  // namespace

// I-411 (bench 2026-12-17, steps 11 and 16): after a board restart the chat
// came back by itself, and seconds later the phone, whose text had gone
// unanswered while the board was off, asked to start it again (D-306). Both
// boards claimed the start and closed the working chat for about a minute. A
// start again with the other device of a working chat is never sent, read or
// claimed; with anyone else, or once the chat no longer works, it stands.
struct Live final : LiveChatPort {
    std::optional<IdentityKey> peer;
    std::optional<IdentityKey> live_peer(std::uint64_t) const override { return peer; }
    // I-511: a chat that works while another one holds the radio.
    std::optional<IdentityKey> waiting;
    std::optional<IdentityKey> working_peer(std::size_t index, std::uint64_t) const override {
        return index == 0 ? peer : index == 3 ? waiting : std::nullopt;
    }
    void asked_again(const IdentityKey& from, std::uint64_t) override {
        ++asked;
        asker = from;
    }
    unsigned asked{0};
    IdentityKey asker{};
};

void a_working_chat_is_not_started_again() {
    scenario = "I-411 a working chat is not started again";
    Board ana(31, "Ana"), bob(32, "Bob"), carol(33, "Carol");
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x71);
    two.fill(0x72);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.trusted.push_back(ana.identity);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    ana.discovery.set_phone_linked(true);
    bob.discovery.set_phone_linked(true);
    Live ana_live, bob_live;
    ana.discovery.set_live_chat(&ana_live);
    bob.discovery.set_live_chat(&bob_live);
    Air air({&ana, &bob});
    std::uint64_t t = 10000;

    // Step 11: Ana's chat with Bob works again; her phone's request is refused
    // at once and nothing goes on air.
    ana_live.peer = bob.identity;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::busy);
    CHECK(ana.discovery.queued_frames() == 0 && ana_keys.sent == 0);
    CHECK(ana.discovery.start_counters(t).again_refused_live == 1);
    air.run(t, t + 4000);
    t += 4000;
    CHECK(bob.simple(Op::start, t).status == Status::busy && ana.simple(Op::start, t).status == Status::busy);

    // A chat with someone else works: the request goes, and both starts stand.
    ana_live.peer = carol.identity;
    bob_live.peer = carol.identity;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 4000);
    t += 4000;
    auto sa = ana.simple(Op::start, t), sb = bob.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sb.status == Status::ok && sa.discovery.again == 1);
    CHECK(bob.discovery.start_waiting(false, sb.discovery.code, t));

    // Step 16: the request was answered while the chat was coming back; once
    // it works, neither start is read, waited on or claimed.
    ana_live.peer = bob.identity;
    bob_live.peer = ana.identity;
    CHECK(!bob.discovery.start_waiting(false, sb.discovery.code, t));
    CHECK(!bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t));
    CHECK(!ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t));
    CHECK(ana.simple(Op::start, t).status == Status::busy && bob.simple(Op::start, t).status == Status::busy);
    const auto ca = ana.discovery.start_counters(t), cb = bob.discovery.start_counters(t);
    CHECK(ca.starts_live == 1 && cb.starts_live == 1 && ca.starts_claimed == 0 && cb.starts_claimed == 0);

    // The chat no longer works (the other person ended it, D-306): starting
    // again goes through as before.
    ana_live.peer.reset();
    bob_live.peer.reset();
    t += 40000;  // past the answered quiet time of the last request
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 4000);
    t += 4000;
    sa = ana.simple(Op::start, t);
    sb = bob.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sb.status == Status::ok);
    const auto claimed_b = bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t);
    const auto claimed_a = ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t);
    CHECK(claimed_b && claimed_a && candidate_matches(*claimed_b, ana.identity) &&
          candidate_matches(*claimed_a, bob.identity));
    ++groups;
}

// I-511 (range walk 2026-12-23): Bob's board answered Ana's request to start
// their chat again and then dropped its own start, because the chat worked for
// Bob. Ana's board paired with nobody for five minutes with its chat radio
// closed, and texts stopped both ways.
void a_restart_nobody_will_run_is_not_answered() {
    scenario = "I-511 a restart of a chat that works for the other board";
    Board ana(31, "Ana"), bob(32, "Bob"), carol(33, "Carol");
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x71);
    two.fill(0x72);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.trusted.push_back(ana.identity);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    ana.discovery.set_phone_linked(true);
    bob.discovery.set_phone_linked(true);
    Live ana_live, bob_live;
    ana.discovery.set_live_chat(&ana_live);
    bob.discovery.set_live_chat(&bob_live);
    Air air({&ana, &bob});
    std::uint64_t t = 10000;

    // The chat works for Bob only: no answer, so Ana has nothing to pair
    // with; Bob's chat is told, to renew its keys.
    bob_live.waiting = ana.identity;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 8000);
    t += 8000;
    CHECK(ana.simple(Op::start, t).status == Status::busy && bob.simple(Op::start, t).status == Status::busy);
    CHECK(ana.discovery.start_counters(t).answers_taken == 0);
    CHECK(bob_live.asked != 0 && bob_live.asker == ana.identity);

    // The chat stops working for Bob too: the next copy is answered.
    bob_live.waiting.reset();
    air.run(t, t + 8000);
    t += 8000;
    CHECK(ana.simple(Op::start, t).status == Status::ok);
    const auto first = bob.simple(Op::start, t);
    CHECK(first.status == Status::ok);

    // It comes back for Bob before his phone runs the start: the start goes,
    // and copies of the request no longer bring its answer.
    bob_live.peer = ana.identity;
    CHECK(bob.simple(Op::start, t).status == Status::busy);
    const auto taken = ana.discovery.start_counters(t).answers_taken;
    const auto claimed = ana.discovery.claim_start(PairingRole::initiator, first.discovery.code, t);
    CHECK(claimed.has_value());
    air.run(t, t + 45000);
    t += 45000;
    CHECK(ana.discovery.start_counters(t).answers_taken == taken);
    CHECK(ana.simple(Op::outgoing, t).discovery.state == 1);

    // Ana's pairing heard nobody: its request ends, and nothing starts again.
    if (claimed) ana.discovery.unanswered(*claimed, t);
    CHECK(ana.simple(Op::outgoing, t).discovery.state == 3);
    bob_live.peer.reset();
    air.run(t, t + 20000);
    t += 20000;
    CHECK(ana.simple(Op::start, t).status == Status::busy && bob.simple(Op::start, t).status == Status::busy);

    // A chat that works while another holds the radio is not started again.
    ana_live.peer = carol.identity;
    ana_live.waiting = bob.identity;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::busy);
    ++groups;
}

// D-328 (I-415, bench 2026-12-17 step 17): Bob removed Ana from his contacts;
// Ana's phone, which still has the chat, sends a text and asks to start the
// chat again. Bob's board used to drop the request and nothing reached Bob.
// It now holds it as a chat request for Bob (Accept or Not now), also while
// Bob is not discoverable; it is never answered by itself.
void a_removed_contacts_request_waits_for_the_person() {
    scenario = "D-328 a removed contact's request is shown, not answered";
    Board ana(41, "Ana"), bob(42, "Bob", false), carol(43, "Carol");
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x51);
    two.fill(0x52);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    bob_keys.removed.push_back(ana.identity);  // Bob removed Ana: no longer trusted
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    ana.discovery.set_phone_linked(true);
    bob.discovery.set_phone_linked(true);
    Air air({&ana, &bob, &carol});
    std::uint64_t t = 10000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    // No answer went: neither board has a start, and Ana is still waiting.
    CHECK(ana.simple(Op::start, t).status == Status::busy && bob.simple(Op::start, t).status == Status::busy);
    CHECK(ana.simple(Op::outgoing, t).discovery.state == 1);
    // Bob's phone lists one request, with the name Ana's request carries.
    const auto card = bob.simple(Op::requests, t, 0, 0);
    CHECK(card.status == Status::ok && card.discovery.name_size == 3 && card.discovery.name[0] == 'A');
    CHECK(bob.simple(Op::requests, t, 0, 1).status == Status::busy);  // Ana's repeats make no second card
    // Bob accepts: the answer goes (he is still hidden); Bob's start is a
    // person-accepted one, Ana's is her restart; both reach exactly the other key.
    CHECK(bob.simple(Op::answer, t, 1, 0, card.discovery.id).status == Status::ok);
    air.run(t, t + 4000);
    t += 4000;
    const auto sa = ana.simple(Op::start, t), sb = bob.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sb.status == Status::ok && sa.discovery.code == sb.discovery.code);
    CHECK(sa.discovery.again == 1 && sb.discovery.again == 0 && sb.discovery.role == 2);
    const auto cb = bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t);
    const auto ca = ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t);
    CHECK(cb && ca && candidate_matches(*cb, ana.identity) && !candidate_matches(*cb, carol.identity) &&
          candidate_matches(*ca, bob.identity));
    CHECK(!bob.discovery.discoverable());

    // Not now: nothing is sent, and the request's copies stay quiet.
    t += 400000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 4000);
    t += 4000;
    const auto second = bob.simple(Op::requests, t, 0, 0);
    CHECK(second.status == Status::ok);
    CHECK(bob.simple(Op::answer, t, 2, 0, second.discovery.id).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy && ana.simple(Op::start, t).status == Status::busy);

    // A blocked device's request is dropped.
    t += 400000;
    bob_keys.blocked.push_back(ana.identity);
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 7000);
    t += 7000;
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy);
    ++groups;
}

// D-328: a removed contact's request heard again later (replayed) makes no
// second card: each request's counter is taken once.
void a_replayed_removed_request_is_not_shown_again() {
    scenario = "D-328 a replayed removed contact's request";
    Board ana(51, "Ana"), bob(52, "Bob");
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x61);
    two.fill(0x62);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    bob_keys.removed.push_back(ana.identity);
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    bob.discovery.set_phone_linked(true);
    std::uint64_t t = 10000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    std::array<std::uint8_t, w::kMaxFrameBytes> frame{};
    std::size_t size = 0;
    CHECK(ana.discovery.next_frame(t, frame.data(), size) && size != 0);
    CHECK(bob.discovery.on_frame(frame.data(), size, t));
    const auto card = bob.simple(Op::requests, t, 0, 0);
    CHECK(card.status == Status::ok);
    CHECK(bob.simple(Op::answer, t, 2, 0, card.discovery.id).status == Status::ok);  // Not now
    // Long after (the request's tombstone gone), the recorded copy comes again.
    t += 3600000;
    CHECK(bob.discovery.on_frame(frame.data(), size, t));
    CHECK(bob.simple(Op::requests, t, 0, 0).status == Status::busy);
    ++groups;
}

// I-419 (bench 2026-12-17 PM): after a chat started again, the asking board
// kept repeating its request to start again every 3 s (30 s apart once
// answered) for its whole 5-minute window, and the other board answered each
// copy. Its pairing reached the contact's key, but settling the request
// compared the start with the request's target, which for a request to start
// again is the contact tag: it never matched. Now the request is settled and
// nothing more goes.
void a_settled_request_to_start_again_stops() {
    scenario = "I-419 a request to start again is settled by its pairing";
    Board ana(61, "Ana"), bob(62, "Bob");
    Keys ana_keys, bob_keys;
    ContactHalf one{}, two{};
    one.fill(0x31);
    two.fill(0x32);
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    ana_keys.trusted.push_back(bob.identity);
    ana_keys.secrets.emplace_back(bob.identity, secret);
    bob_keys.trusted.push_back(ana.identity);
    bob_keys.secrets.emplace_back(ana.identity, secret);
    ana.discovery.set_policy(&ana_keys);
    bob.discovery.set_policy(&bob_keys);
    ana.discovery.set_phone_linked(true);
    bob.discovery.set_phone_linked(true);
    Air air({&ana, &bob});
    std::uint64_t t = 10000;
    CHECK(ana.phone(again_with(bob.identity), t).status == Status::ok);
    air.run(t, t + 4000);
    t += 4000;
    const auto sa = ana.simple(Op::start, t), sb = bob.simple(Op::start, t);
    CHECK(sa.status == Status::ok && sb.status == Status::ok);
    const auto ca = ana.discovery.claim_start(PairingRole::initiator, sa.discovery.code, t);
    const auto cb = bob.discovery.claim_start(PairingRole::responder, sb.discovery.code, t);
    CHECK(ca && cb);
    // The pairing reached Bob's key and committed: the request is settled.
    CHECK(ana.discovery.confirm(*ca, t + 20000));
    CHECK(ana.simple(Op::outgoing, t + 20000).discovery.state == 2);  // answered
    // Nothing more goes from Ana for the rest of the window.
    std::array<std::uint8_t, w::kMaxFrameBytes> out{};
    std::size_t size = 0;
    for (std::uint64_t at = t + 20000; at < t + 300000; at += 500)
        CHECK(!ana.discovery.next_frame(at, out.data(), size));
    ++groups;
}

int main() {
    ask_accept_start_claim_confirm();
    hidden_boards_and_limits();
    not_now_and_mute_reach_the_asker_only_as_no_answer();
    foreign_malformed_frames_and_clock();
    replayed_requests_are_rate_limited();
    hiding_drops_everything_not_yet_sent();
    a_gone_phone_leaves_nothing_behind();
    stopping_a_search_drops_its_queued_probe();
    claims_take_exactly_the_named_live_start();
    deadlines_hold_when_the_clock_steps_back();
    a_full_outbox_keeps_the_newest_frames();
    the_phone_watch_forgets_on_disconnect_and_on_a_new_session();
    waiting_requests_stay_for_the_same_owner();
    the_gate_checks_the_phone_on_every_use();
    a_frame_in_the_radio_goes_only_while_wanted();
    a_second_accept_waits_for_the_first_start();
    three_people_listed();
    starting_again_needs_a_contact_and_the_phone();
    an_again_answer_still_goes_while_the_pairing_waits();
    the_holding_boards_start_waits_two_minutes_for_its_phone();
    the_holding_board_hears_the_answer_to_its_request();
    probe_outcomes_are_counted();
    a_board_never_answers_its_own_search();
    a_settled_request_to_start_again_stops();
    a_working_chat_is_not_started_again();
    a_restart_nobody_will_run_is_not_answered();
    a_removed_contacts_request_waits_for_the_person();
    a_replayed_removed_request_is_not_shown_again();
    std::cout << "PASS " << groups << " board discovery groups\n";
    return 0;
}
