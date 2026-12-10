// D-271 checkpoint 2, slice 3b part 1: the board's people-nearby owner
// (BoardDiscovery) between two simulated boards on one radio channel, driven
// by each phone's OTDC commands (encoded and decoded as on the protected
// link): search, heard, ask, requests, answer, start, then the claim by the
// phone's begin and the confirm after the key check. Also: hidden profiles,
// limits, stale and unknown commands, foreign and malformed frames, the clock
// stepping back.
#include "opentrail/discovery_board.hpp"

#include <cstdlib>
#include <iostream>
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
    Board(std::uint8_t seed, const char* name, bool visible = true)
        : random(seed), identity(key(seed)), discovery(random, identity) {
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
    void run(std::uint64_t from, std::uint64_t to) {
        for (std::uint64_t t = from; t < to; t += 10) {
            std::vector<std::pair<Board*, std::vector<std::uint8_t>>> frames;
            for (auto* b : boards) {
                std::array<std::uint8_t, w::kMaxFrameBytes> out{};
                std::size_t size = 0;
                if (b->discovery.next_frame(t, out.data(), size)) frames.push_back({b, {out.begin(), out.begin() + size}});
            }
            sent += static_cast<unsigned>(frames.size());
            if (frames.size() > 1) { lost += static_cast<unsigned>(frames.size()); continue; }
            for (auto& [from_board, bytes] : frames) {
                for (auto* b : boards) if (b != from_board) CHECK(b->discovery.on_frame(bytes.data(), bytes.size(), t));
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

}  // namespace

int main() {
    ask_accept_start_claim_confirm();
    hidden_boards_and_limits();
    not_now_and_mute_reach_the_asker_only_as_no_answer();
    foreign_malformed_frames_and_clock();
    replayed_requests_are_rate_limited();
    three_people_listed();
    std::cout << "PASS " << groups << " board discovery groups\n";
    return 0;
}
