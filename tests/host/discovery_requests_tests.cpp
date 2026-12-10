// D-271 checkpoint 2, step B5 part 1: chat requests and answers between two
// boards that found each other (DESIGN.md 4.3, 3.3, 8.6; SR-6, SR-7, SR-9).
// Two real responders, provers and request owners exchange real encoded
// frames: ask > accept > both pairings start with the same code and opposite
// roles, each accepting only the other's real key; not now; mute; Discoverable
// off; floods of fresh requests; forged answers; retransmissions.
#include "opentrail/discovery_requests.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {
using namespace opentrail::companion::discovery;
namespace w = opentrail::protocol::discovery;
using opentrail::security::EntropyState;
using opentrail::security::RandomFillError;
using opentrail::security::RandomFillResult;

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
    explicit Random(std::uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ULL + 7) {}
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

// Frames always travel encoded, as over the radio.
template <class T>
w::Frame air(const T& frame) {
    w::FrameBuffer buf{};
    const auto size = w::encode(frame, buf.data(), buf.size());
    CHECK(size != 0);
    w::Frame out{};
    CHECK(w::decode(buf.data(), size, out) == w::DecodeResult::ok);
    return out;
}

struct Board {
    Random random;
    IdentityKey key{};
    DiscoveryResponder responder;
    DiscoveryProber prober;
    PeerRequestOwner requests;
    Board(std::uint64_t seed, const char* name)
        : random(seed), key(make_key(seed)), responder(random, key), prober(random), requests(random, responder, key) {
        const auto* b = reinterpret_cast<const std::uint8_t*>(name);
        const auto n = std::char_traits<char>::length(name);
        CHECK(responder.set_name(b, n) && requests.set_name(b, n));
    }
    static IdentityKey make_key(std::uint64_t seed) {
        IdentityKey k{};
        for (std::size_t i = 0; i < k.size(); ++i) k[i] = static_cast<std::uint8_t>(seed * 31 + i * 7 + 1);
        return k;
    }
};

// A searches and hears B's reply.
w::PersonReply find(Board& a, Board& b, std::uint64_t now) {
    CHECK(a.prober.start(w::kAskPeople));
    const auto probe = a.prober.next_probe(now);
    CHECK(probe);
    const auto reply = b.responder.on_probe(air(*probe).probe, now);
    CHECK(reply);
    const auto heard = air(reply->frame).reply;
    CHECK(a.prober.on_reply(heard));
    return heard;
}

void ask_accept_and_both_pairings_start() {
    scenario = "ask, accept, start";
    Board ana(1, "Ana"), bob(2, "Bob");
    std::uint64_t t = 10000;
    const auto picked = find(ana, bob, t);
    const auto request = ana.requests.ask(picked, t + 100);
    CHECK(request && request->kind == w::RequestKind::chat && request->target == picked.token);
    CHECK(token_matches(ana.key, picked.probe, request->own_salt, request->own));
    CHECK(ana.requests.outgoing_status(t + 100) == OutgoingStatus::waiting);
    // Bob's board holds it for his phone: the claimed name, no mark.
    CHECK(bob.requests.on_request(air(*request).request, t + 200) == RequestResult::held);
    CHECK(bob.requests.waiting_count(t + 200) == 1);
    const auto* waiting = bob.requests.waiting(0, t + 200);
    CHECK(waiting && waiting->frame.name.size == 3 && waiting->frame.name.bytes[0] == 'A');
    // A retransmission is the same request.
    CHECK(bob.requests.on_request(air(*request).request, t + 300) == RequestResult::repeat);
    CHECK(bob.requests.waiting_count(t + 300) == 1);
    // Accept: the answer travels; Ana's board recognises it.
    const auto answer = bob.requests.accept(waiting->id, t + 5000);
    CHECK(answer && bob.requests.waiting_count(t + 5000) == 0);
    CHECK(bob.requests.on_request(air(*request).request, t + 5100) == RequestResult::answer_again);
    CHECK(ana.requests.on_answer(air(*answer).answer, t + 5200));
    CHECK(!ana.requests.on_answer(air(*answer).answer, t + 5300));  // once
    CHECK(ana.requests.outgoing_status(t + 5300) == OutgoingStatus::answered);
    // Both start once, with the same code and opposite roles.
    const auto sa = ana.requests.take_start(t + 5300);
    const auto sb = bob.requests.take_start(t + 5300);
    CHECK(sa && sb && !ana.requests.take_start(t + 5300) && !bob.requests.take_start(t + 5300));
    CHECK(sa->role == PairingRole::initiator && sb->role == PairingRole::responder);
    CHECK(sa->code == sb->code && sa->code >= 1 && sa->code <= 999999);
    CHECK(sa->machine_deadline_ms == t + 5200 + 120000 && sb->machine_deadline_ms == t + 5000 + 120000);
    // Each pairing accepts only the other's real key (DESIGN.md 3.3).
    CHECK(candidate_matches(*sa, bob.key) && !candidate_matches(*sa, ana.key));
    CHECK(candidate_matches(*sb, ana.key) && !candidate_matches(*sb, bob.key));
    auto stranger = bob.key; stranger[0] ^= 1;
    CHECK(!candidate_matches(*sa, stranger));
    CHECK(sa->peer_name == picked.name && sb->peer_name.size == 3);
    ++groups;
}

void not_now_sends_nothing_and_the_asker_sees_no_answer() {
    scenario = "not now";
    Board ana(3, "Ana"), bob(4, "Bob");
    std::uint64_t t = 20000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(request && bob.requests.on_request(air(*request).request, t + 10) == RequestResult::held);
    CHECK(bob.requests.not_now(bob.requests.waiting(0, t + 10)->id, t + 20));
    CHECK(bob.requests.waiting_count(t + 20) == 0 && !bob.requests.take_start(t + 20));
    CHECK(ana.requests.outgoing_status(t + 299999) == OutgoingStatus::waiting);
    CHECK(ana.requests.outgoing_status(t + 300000) == OutgoingStatus::no_answer);
    CHECK(ana.requests.outgoing(t + 300000) == nullptr);
    // A forged or late answer cannot start anything.
    w::Answer forged{};
    forged.request_token = request->own;
    forged.answer_token = request->target;
    forged.request_nonce = request->nonce;
    CHECK(!ana.requests.on_answer(forged, t + 300001));
    ++groups;
}

void forged_answers_are_ignored() {
    scenario = "forged answers";
    Board ana(5, "Ana"), bob(6, "Bob");
    std::uint64_t t = 30000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(request);
    w::Answer a{};
    a.request_token = request->own;
    a.answer_token = request->target;
    a.request_nonce = request->nonce;
    auto wrong = a; wrong.request_nonce[0] ^= 1;
    CHECK(!ana.requests.on_answer(wrong, t + 10));
    wrong = a; wrong.answer_token[0] ^= 1;
    CHECK(!ana.requests.on_answer(wrong, t + 10));
    wrong = a; wrong.request_token[0] ^= 1;
    CHECK(!ana.requests.on_answer(wrong, t + 10));
    CHECK(ana.requests.outgoing_status(t + 10) == OutgoingStatus::waiting && !ana.requests.take_start(t + 10));
    // The exact one does (a stranger who heard the request could also send
    // it; that only starts a pairing the candidate filter then holds to Bob's key).
    CHECK(ana.requests.on_answer(a, t + 20));
    ++groups;
}

void mute_hides_the_same_request_for_an_hour() {
    scenario = "mute";
    Board ana(7, "Ana"), bob(8, "Bob");
    std::uint64_t t = 40000;
    const auto picked = find(ana, bob, t);
    const auto request = ana.requests.ask(picked, t);
    CHECK(bob.requests.on_request(air(*request).request, t + 10) == RequestResult::held);
    CHECK(bob.requests.mute(bob.requests.waiting(0, t + 10)->id, t + 20));
    CHECK(bob.requests.on_request(air(*request).request, t + 30) == RequestResult::ignored);
    CHECK(bob.requests.waiting_count(t + 30) == 0);
    // Ana asks again (a new request, new token): it shows; muting is per request.
    const auto again = ana.requests.ask(picked, t + 40);
    CHECK(again && again->own != request->own);
    CHECK(bob.requests.on_request(air(*again).request, t + 50) == RequestResult::held);
    ++groups;
}

void only_discoverable_boards_and_their_own_tokens_take_requests() {
    scenario = "who takes requests";
    Board ana(9, "Ana"), bob(10, "Bob");
    std::uint64_t t = 50000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    // Not one of Bob's tokens.
    auto other = *request; other.target[0] ^= 1;
    CHECK(bob.requests.on_request(other, t + 10) == RequestResult::ignored);
    // QR and join kinds are not handled in this slice.
    other = *request; other.kind = w::RequestKind::qr;
    CHECK(bob.requests.on_request(other, t + 10) == RequestResult::ignored);
    other.kind = w::RequestKind::join;
    CHECK(bob.requests.on_request(other, t + 10) == RequestResult::ignored);
    // Discoverable off: the tokens are forgotten, nothing is held.
    bob.responder.set_discoverable(false);
    CHECK(bob.requests.on_request(*request, t + 10) == RequestResult::ignored);
    bob.responder.set_discoverable(true);
    CHECK(bob.requests.on_request(*request, t + 10) == RequestResult::ignored);  // still forgotten
    // After 5 minutes Bob no longer knows the token either.
    Board cy(11, "Cy"), dee(12, "Dee");
    const auto late = cy.requests.ask(find(cy, dee, t), t);
    CHECK(dee.requests.on_request(*late, t + 300000) == RequestResult::ignored);
    ++groups;
}

void a_flood_of_fresh_requests_is_bounded() {
    scenario = "flood";
    Board bob(13, "Bob");
    std::uint64_t t = 60000;
    // Strangers each find Bob (new probe IDs, 15 s apart for his reply gap) and ask.
    std::vector<std::unique_ptr<Board>> strangers;
    std::vector<w::Request> requests;
    for (int i = 0; i < 8; ++i, t += 15000) {
        strangers.push_back(std::make_unique<Board>(100 + i, "Eve"));
        const auto r = strangers.back()->requests.ask(find(*strangers.back(), bob, t), t);
        CHECK(r);
        requests.push_back(*r);
    }
    // All within 5 minutes of their reply; deliver them now.
    unsigned held = 0;
    for (const auto& r : requests) if (bob.requests.on_request(r, t) == RequestResult::held) ++held;
    CHECK(held == 6);                                // 6 new requests per 10 minutes, whatever the sender
    CHECK(bob.requests.waiting_count(t) == 3);       // 3 waiting; each new one replaced the oldest
    const auto* newest = bob.requests.waiting(2, t);
    CHECK(newest && newest->frame.own == requests[5].own);
    for (std::size_t i = 0; i < 3; ++i) CHECK(bob.requests.waiting(i, t)->frame.own != requests[0].own);
    ++groups;
}

void no_entropy_no_request_and_reset_forgets() {
    scenario = "entropy and reset";
    Board ana(14, "Ana"), bob(15, "Bob");
    std::uint64_t t = 70000;
    const auto picked = find(ana, bob, t);
    ana.random.ready = false;
    CHECK(!ana.requests.ask(picked, t));
    ana.random.ready = true;
    const auto request = ana.requests.ask(picked, t);
    CHECK(bob.requests.on_request(*request, t) == RequestResult::held);
    bob.random.ready = false;
    CHECK(!bob.requests.accept(bob.requests.waiting(0, t)->id, t));  // no predictable nonce
    bob.random.ready = true;
    bob.requests.reset();
    ana.requests.reset();
    CHECK(bob.requests.waiting_count(t) == 0 && ana.requests.outgoing_status(t) == OutgoingStatus::none);
    // No name: no request.
    PeerRequestOwner unnamed(ana.random, ana.responder, ana.key);
    CHECK(!unnamed.ask(picked, t));
    ++groups;
}

void clock_stepping_back_and_bad_names() {
    scenario = "clock steps back, bad names";
    Board ana(16, "Ana"), bob(17, "Bob");
    const std::uint64_t t = 50'000'000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(request && bob.requests.on_request(*request, t) == RequestResult::held);
    const auto id = bob.requests.waiting(0, t)->id;
    CHECK(bob.requests.mute(id, t + 10));
    // Two hours back: the mute, the waiting request's deadline and Ana's
    // outgoing deadline are all measured from the latest time seen.
    const std::uint64_t back = t - 7'200'000;
    CHECK(bob.requests.on_request(*request, back) == RequestResult::ignored);
    CHECK(ana.requests.outgoing_status(back) == OutgoingStatus::waiting);
    CHECK(ana.requests.outgoing_status(t + 300000) == OutgoingStatus::no_answer);
    CHECK(ana.requests.outgoing_status(back) == OutgoingStatus::waiting);  // const reads do not move time
    // A name with a malformed byte is refused whole, not cut.
    const std::uint8_t bad[] = {'B', 'o', 'b', 0xff};
    PeerRequestOwner unnamed(bob.random, bob.responder, bob.key);
    CHECK(!unnamed.set_name(bad, sizeof bad));
    CHECK(!unnamed.ask(w::PersonReply{}, t));
    ++groups;
}

void request_code_vector() {
    scenario = "request code";
    w::Token t1{}, t2{};
    w::Nonce n1{}, n2{};
    for (std::uint8_t i = 0; i < 10; ++i) { t1[i] = static_cast<std::uint8_t>(1 + i); t2[i] = static_cast<std::uint8_t>(11 + i); }
    for (std::uint8_t i = 0; i < 8; ++i) { n1[i] = static_cast<std::uint8_t>(21 + i); n2[i] = static_cast<std::uint8_t>(29 + i); }
    // Python: 1 + int.from_bytes(sha256(b"MeshTrail request code v1"+t1+t2+n1+n2)[:4], "little") % 999999
    CHECK(request_code(t1, t2, n1, n2) == 95965);
    CHECK(request_code(t2, t1, n1, n2) != 95965);
    ++groups;
}

}  // namespace

int main() {
    ask_accept_and_both_pairings_start();
    not_now_sends_nothing_and_the_asker_sees_no_answer();
    forged_answers_are_ignored();
    mute_hides_the_same_request_for_an_hour();
    only_discoverable_boards_and_their_own_tokens_take_requests();
    a_flood_of_fresh_requests_is_bounded();
    no_entropy_no_request_and_reset_forgets();
    clock_stepping_back_and_bad_names();
    request_code_vector();
    std::cout << "PASS " << groups << " discovery request groups\n";
    return 0;
}
