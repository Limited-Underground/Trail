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
#include <utility>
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
    CHECK(bob.requests.stored_answer(*request, t + 5100)->answer_nonce == answer->answer_nonce);
    CHECK(ana.requests.on_answer(air(*answer).answer, t + 5200));
    CHECK(!ana.requests.on_answer(air(*answer).answer, t + 5300));  // a copy gives no second start
    // Open until the pairing from this answer reaches Bob's key.
    CHECK(ana.requests.outgoing_status(t + 5300) == OutgoingStatus::waiting);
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
    CHECK(ana.requests.confirm_paired(*sa, t + 60000));
    CHECK(ana.requests.outgoing_status(t + 60000) == OutgoingStatus::answered);
    // After the 2-minute window, a replayed request still gets the stored
    // answer (its token is recent for 5 minutes), never a new prompt.
    CHECK(bob.requests.on_request(air(*request).request, t + 200000) == RequestResult::answer_again);
    CHECK(bob.requests.waiting_count(t + 200000) == 0);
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

// Answer fields are public on the air. A third party's answer reaching Ana
// first must not end the real exchange: each distinct answer gives its own
// start, the request stays open, and only the pairing that reaches Bob's key
// settles it.
void a_forged_answer_does_not_end_the_real_exchange() {
    scenario = "forged answer first";
    Board ana(18, "Ana"), bob(19, "Bob");
    std::uint64_t t = 35000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(request && bob.requests.on_request(air(*request).request, t + 10) == RequestResult::held);
    w::Answer forged{};
    forged.request_token = request->own;
    forged.answer_token = request->target;
    forged.request_nonce = request->nonce;
    forged.answer_nonce.fill(0x5e);
    CHECK(ana.requests.on_answer(air(forged).answer, t + 20));
    CHECK(ana.requests.outgoing_status(t + 20) == OutgoingStatus::waiting);
    const auto real = bob.requests.accept(bob.requests.waiting(0, t + 30)->id, t + 30);
    CHECK(real && ana.requests.on_answer(air(*real).answer, t + 40));
    const auto first = ana.requests.take_start(t + 50);
    const auto second = ana.requests.take_start(t + 50);
    const auto bobs = bob.requests.take_start(t + 50);
    CHECK(first && second && bobs && !ana.requests.take_start(t + 50));
    CHECK(first->answer_nonce == forged.answer_nonce && second->code == bobs->code && first->code != bobs->code);
    // Both name Bob's token: the forged attempt can only fail (a different
    // code, and no other key passes the filter). Only the real one settles it.
    CHECK(!ana.requests.confirm_paired(PairingStart{}, t + 60));
    CHECK(ana.requests.outgoing_status(t + 60) == OutgoingStatus::waiting);
    CHECK(ana.requests.confirm_paired(*second, t + 70));
    CHECK(ana.requests.outgoing_status(t + 70) == OutgoingStatus::answered);
    CHECK(!ana.requests.on_answer(air(forged).answer, t + 80));
    ++groups;
}

// Coordinator recheck: four or more forged answers cannot keep the real one
// out (a full list gives way to its oldest entry), and the asker's answers
// never block the same board from accepting someone else's request.
void a_flood_of_forged_answers_cannot_keep_the_real_one_out() {
    scenario = "forged answer flood";
    Board ana(29, "Ana"), bob(30, "Bob"), cy(31, "Cy");
    std::uint64_t t = 36000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(request && bob.requests.on_request(*request, t + 10) == RequestResult::held);
    w::Answer forged{};
    forged.request_token = request->own;
    forged.answer_token = request->target;
    forged.request_nonce = request->nonce;
    for (std::uint8_t i = 0; i < 6; ++i) {
        forged.answer_nonce.fill(static_cast<std::uint8_t>(0x60 + i));
        CHECK(ana.requests.on_answer(forged, t + 20 + i));
    }
    // Ana is also a target: Cy asks her and she accepts, although 4 answer
    // starts are waiting.
    const auto from_cy = cy.requests.ask(find(cy, ana, t + 30), t + 30);
    CHECK(from_cy && ana.requests.on_request(*from_cy, t + 40) == RequestResult::held);
    CHECK(ana.requests.accept(ana.requests.waiting(0, t + 40)->id, t + 50));
    const auto real = bob.requests.accept(bob.requests.waiting(0, t + 60)->id, t + 60);
    CHECK(real && ana.requests.on_answer(*real, t + 70));
    std::vector<PairingStart> starts;
    while (auto s = ana.requests.take_start(t + 80)) starts.push_back(*s);
    CHECK(starts.size() == 5);  // Cy's accepted start and 4 answers: the 2 oldest forged gave way
    unsigned responders = 0, reals = 0;
    for (const auto& s : starts) {
        if (s.role == PairingRole::responder) ++responders;
        if (s.role == PairingRole::initiator && s.answer_nonce == real->answer_nonce) ++reals;
    }
    CHECK(responders == 1 && reals == 1);
    // Even if more forged answers push the real one out, it comes back with
    // the target's stored answer to our next repeat.
    CHECK(bob.requests.on_request(*request, t + 5000) == RequestResult::answer_again);
    CHECK(ana.requests.on_answer(*bob.requests.stored_answer(*request, t + 5000), t + 5010));
    const auto again = ana.requests.take_start(t + 5020);
    CHECK(again && again->answer_nonce == real->answer_nonce);
    ++groups;
}

// A start not yet taken never outlives a new Ask or a cancel, and a second
// Accept waits until the first accepted pairing has started.
void stale_starts_are_dropped() {
    scenario = "stale starts";
    Board ana(20, "Ana"), bob(21, "Bob"), cy(22, "Cy");
    std::uint64_t t = 37000;
    const auto picked = find(ana, bob, t);
    const auto first = ana.requests.ask(picked, t);
    CHECK(bob.requests.on_request(*first, t + 10) == RequestResult::held);
    const auto answer = bob.requests.accept(bob.requests.waiting(0, t + 10)->id, t + 20);
    CHECK(answer && ana.requests.on_answer(*answer, t + 30));
    CHECK(ana.requests.ask(picked, t + 40));            // a new Ask: the old start goes
    CHECK(!ana.requests.take_start(t + 50));
    CHECK(!ana.requests.on_answer(*answer, t + 60));     // and the old answer no longer fits
    const auto again = ana.requests.ask(picked, t + 70);
    w::Answer a{};
    a.request_token = again->own; a.answer_token = again->target; a.request_nonce = again->nonce;
    CHECK(ana.requests.on_answer(a, t + 80));
    ana.requests.cancel_outgoing();                      // a cancel drops it too
    CHECK(!ana.requests.take_start(t + 90) && ana.requests.outgoing_status(t + 90) == OutgoingStatus::none);
    // Bob: a second Accept is refused while the first start is not taken.
    const auto from_cy = cy.requests.ask(find(cy, bob, t + 15000), t + 15000);
    CHECK(from_cy && bob.requests.on_request(*from_cy, t + 15010) == RequestResult::held);
    const auto cy_id = bob.requests.waiting(0, t + 15010)->id;
    CHECK(!bob.requests.accept(cy_id, t + 15020));
    CHECK(bob.requests.take_start(t + 15030));
    CHECK(bob.requests.accept(cy_id, t + 15040));
    ++groups;
}

// Not now and Mute keep copies of the same request quiet until its own
// deadline: no new prompt and no new-request credit spent.
void dismissed_requests_stay_dismissed() {
    scenario = "dismissed copies";
    Board ana(23, "Ana"), bob(24, "Bob");
    std::uint64_t t = 39000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(bob.requests.on_request(*request, t + 10) == RequestResult::held);
    CHECK(bob.requests.not_now(bob.requests.waiting(0, t + 10)->id, t + 20));
    for (int i = 0; i < 10; ++i) CHECK(bob.requests.on_request(*request, t + 30 + i * 1000) == RequestResult::repeat);
    CHECK(bob.requests.waiting_count(t + 20000) == 0 && !bob.requests.stored_answer(*request, t + 20000));
    // The copies spent no credit: 5 of 6 new strangers are still taken in this
    // window (the dismissed request itself used the sixth).
    std::vector<std::unique_ptr<Board>> others;
    unsigned held = 0;
    for (int i = 0; i < 6; ++i) {
        others.push_back(std::make_unique<Board>(300 + i, "Eve"));
        const auto now = t + 15000 * (i + 1);
        const auto r = others.back()->requests.ask(find(*others.back(), bob, now), now);
        if (bob.requests.on_request(*r, now + 1) == RequestResult::held) ++held;
    }
    CHECK(held == 5);
    ++groups;
}

// Accepted limit (DESIGN.md 4.3, SR-6): 6 new requests per 10 minutes per
// board whatever the sender, so a flood of fresh tokens can keep a real
// friend's request out for up to 10 minutes. A nuisance, not access.
void seventh_request_waits_whoever_sends_it() {
    scenario = "6 per 10 minutes (accepted limit)";
    Board bob(25, "Bob"), friend_board(26, "Ana");
    std::uint64_t t = 41000;
    std::vector<std::unique_ptr<Board>> strangers;
    for (int i = 0; i < 6; ++i, t += 15000) {
        strangers.push_back(std::make_unique<Board>(400 + i, "Eve"));
        const auto r = strangers.back()->requests.ask(find(*strangers.back(), bob, t), t);
        CHECK(bob.requests.on_request(*r, t + 1) == RequestResult::held);
    }
    const auto real = friend_board.requests.ask(find(friend_board, bob, t), t);
    CHECK(bob.requests.on_request(*real, t + 1) == RequestResult::ignored);
    ++groups;
}

// Time 0 never makes an expired request live again.
void time_zero_uses_the_latest_time() {
    scenario = "time zero";
    Board ana(27, "Ana"), bob(28, "Bob");
    std::uint64_t t = 43000;
    const auto request = ana.requests.ask(find(ana, bob, t), t);
    CHECK(bob.requests.on_request(*request, t + 10) == RequestResult::held);
    const auto id = bob.requests.waiting(0, t + 10)->id;
    CHECK(!bob.requests.take_start(t + 400000));  // the board's clock moves on past the deadline
    CHECK(!bob.requests.accept(id, 0) && !bob.requests.not_now(id, 0) && !bob.requests.mute(id, 0));
    CHECK(!bob.requests.take_start(0));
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

// D-295: a board's blocked and trusted keys, as the chat catalog gives them;
// D-296: and the contact secret it holds with each contact.
// D-304: the asking side's request counter (each test's Keys start at 0).
std::uint32_t counter = 0;

struct Keys final : DiscoveryPeerPolicy {
    std::vector<IdentityKey> blocked, trusted;
    std::vector<std::pair<IdentityKey, ContactSecret>> secrets;
    std::vector<std::pair<IdentityKey, std::uint32_t>> seen;  // as if saved: kept across a restart
    unsigned accepted{0};
    bool fail_save{false};  // I-372: the counter cannot be saved
    bool only_contacts{false};
    unsigned asked{0}, again_asked{0};
    bool is_blocked(const IdentityKey& k) const {
        for (const auto& b : blocked) if (b == k) return true;
        return false;
    }
    bool is_trusted(const IdentityKey& k) const {
        for (const auto& b : trusted) if (b == k) return !is_blocked(k);
        return false;
    }
    PeerStanding standing(const w::ProbeId& probe, const w::Salt& salt, const w::Token& token) override {
        ++asked;
        for (const auto& k : blocked) if (token_matches(k, probe, salt, token)) return PeerStanding::blocked;
        for (const auto& k : trusted) if (token_matches(k, probe, salt, token)) return PeerStanding::trusted;
        return PeerStanding::unknown;
    }
    bool contacts_only() override { return only_contacts; }
    std::optional<IdentityKey> again_asker(const w::Request& request) override {
        ++again_asked;
        for (const auto& [k, c] : secrets)
            if (is_trusted(k) && again_tag_matches(c, request)) return k;
        return std::nullopt;
    }
    std::optional<ContactSecret> contact_secret_for(const IdentityKey& peer) override {
        for (const auto& [k, c] : secrets)
            if (k == peer && is_trusted(k)) return c;
        return std::nullopt;
    }
    bool is_contact(const IdentityKey& peer) override { return is_trusted(peer); }
    bool accept_again_counter(const IdentityKey& peer, std::uint32_t n) override {
        if (!is_trusted(peer) || fail_save) return false;
        for (auto& [k, v] : seen) {
            if (k != peer) continue;
            if (n <= v) return false;
            v = n;
            ++accepted;
            return true;
        }
        seen.emplace_back(peer, n);
        ++accepted;
        return n > 0;
    }
};

// Two boards that are contacts: each trusts the other and holds the same secret.
ContactSecret pair_up(Board& a, Keys& a_keys, Board& b, Keys& b_keys, std::uint8_t seed) {
    ContactHalf one{}, two{};
    one.fill(seed);
    two.fill(static_cast<std::uint8_t>(seed + 1));
    ContactSecret secret{};
    CHECK(contact_secret(one, two, secret));
    a_keys.trusted.push_back(b.key);
    a_keys.secrets.emplace_back(b.key, secret);
    b_keys.trusted.push_back(a.key);
    b_keys.secrets.emplace_back(a.key, secret);
    return secret;
}

void blocked_devices_get_nothing() {
    scenario = "D-295 a blocked device's requests are dropped";
    Board ana(1, "Ana"), bob(2, "Bob");
    Keys ana_keys, keys;
    const auto secret = pair_up(ana, ana_keys, bob, keys, 0x10);
    keys.blocked.push_back(ana.key);  // blocked wins over trusted
    bob.requests.set_policy(&keys);
    std::uint64_t t = 10000;
    const auto picked = find(ana, bob, t);
    auto request = ana.requests.ask(picked, t + 100);
    CHECK(request && request->kind == w::RequestKind::chat);
    CHECK(bob.requests.on_request(air(*request).request, t + 200, true) == RequestResult::ignored);
    CHECK(bob.requests.on_request(air(*request).request, t + 300, true) == RequestResult::ignored);
    CHECK(bob.requests.waiting_count(t + 300) == 0 && !bob.requests.take_start(t + 300));
    CHECK(!bob.requests.stored_answer(*request, t + 300));
    // Nor is its request to start again, made with the secret it still holds.
    request = ana.requests.ask_again(bob.key, secret, ++counter, t + 400);
    CHECK(request && request->kind == w::RequestKind::again);
    CHECK(bob.requests.on_request(air(*request).request, t + 500, true) == RequestResult::ignored);
    CHECK(!bob.requests.take_start(t + 500) && !bob.requests.stored_answer(*request, t + 500));
    // Unblocked (a newly discovered device, D-296): a first-time request is
    // held again for the phone; the old secret starts nothing.
    keys.blocked.clear();
    keys.trusted.clear();
    keys.secrets.clear();
    t += 20000;
    const auto fresh = find(ana, bob, t);
    request = ana.requests.ask(fresh, t + 100);
    CHECK(bob.requests.on_request(air(*request).request, t + 200) == RequestResult::held);
    request = ana.requests.ask_again(bob.key, secret, ++counter, t + 300);
    CHECK(bob.requests.on_request(air(*request).request, t + 400, true) == RequestResult::ignored);
    ++groups;
}

void contacts_only_drops_unknown_first_time_requests() {
    scenario = "D-295 contacts-only";
    Board ana(1, "Ana"), bob(2, "Bob"), carol(3, "Carol");
    Keys keys;
    keys.only_contacts = true;
    keys.trusted.push_back(carol.key);
    bob.requests.set_policy(&keys);
    std::uint64_t t = 10000;
    auto picked = find(ana, bob, t);
    auto request = ana.requests.ask(picked, t + 100);
    CHECK(bob.requests.on_request(air(*request).request, t + 200) == RequestResult::ignored);
    CHECK(bob.requests.waiting_count(t + 200) == 0 && !bob.requests.take_start(t + 200));
    t += 20000;
    picked = find(carol, bob, t);
    request = carol.requests.ask(picked, t + 100);
    CHECK(bob.requests.on_request(air(*request).request, t + 200) == RequestResult::held);
    // Off again: a stranger's request is held for the phone's card.
    keys.only_contacts = false;
    t += 20000;
    picked = find(ana, bob, t);
    request = ana.requests.ask(picked, t + 100);
    CHECK(bob.requests.on_request(air(*request).request, t + 200) == RequestResult::held);
    ++groups;
}

void again_is_answered_only_for_contacts_also_while_hidden() {
    scenario = "D-296 starting again";
    Board ana(1, "Ana"), bob(2, "Bob"), carol(3, "Carol"), dave(4, "Dave");
    Keys ana_keys, keys, carol_keys, dave_keys;
    const auto secret = pair_up(ana, ana_keys, bob, keys, 0x20);
    bob.requests.set_policy(&keys);
    // D-296: discoverable governs strangers only; Bob is hidden throughout.
    bob.responder.set_discoverable(false);
    std::uint64_t t = 10000;
    // Carol is not Bob's contact: any secret she has is not one Bob holds.
    ContactSecret carols{};
    carols.fill(0x77);
    auto request = carol.requests.ask_again(bob.key, carols, ++counter, t + 100);
    CHECK(request && bob.requests.on_request(air(*request).request, t + 200, true) == RequestResult::ignored);
    CHECK(bob.requests.waiting_count(t + 200) == 0 && !bob.requests.take_start(t + 200));
    // Ana, while Bob's phone cannot run the pairing: nothing yet.
    request = ana.requests.ask_again(bob.key, secret, ++counter, t + 300);
    CHECK(request && request->kind == w::RequestKind::again);
    CHECK(bob.requests.on_request(air(*request).request, t + 400, false) == RequestResult::ignored);
    CHECK(!bob.requests.stored_answer(*request, t + 400) && bob.requests.waiting_count(t + 400) == 0);
    // Its repeat, once the phone is there: answered at once, no Accept.
    CHECK(bob.requests.on_request(air(*request).request, t + 3200, true) == RequestResult::answered);
    const auto answer = bob.requests.stored_answer(*request, t + 3200);
    CHECK(answer && bob.requests.waiting_count(t + 3200) == 0);
    CHECK(bob.requests.on_request(air(*request).request, t + 3300, true) == RequestResult::answer_again);
    CHECK(ana.requests.on_answer(air(*answer).answer, t + 3400));
    const auto sa = ana.requests.take_start(t + 3400);
    const auto sb = bob.requests.take_start(t + 3400);
    CHECK(sa && sb && sa->role == PairingRole::initiator && sb->role == PairingRole::responder);
    CHECK(sa->code == sb->code && sb->again && sa->again && sa->peer_name.size == 0);
    // The pairing keeps to exactly the contact's key, on both sides.
    CHECK(candidate_matches(*sb, ana.key) && !candidate_matches(*sb, carol.key) && !candidate_matches(*sb, dave.key));
    CHECK(candidate_matches(*sa, bob.key) && !candidate_matches(*sa, carol.key));
    // Dave holds both public keys and heard Ana's request, not the secret: a
    // tag he can make (Ana's or Bob's reply token, or Ana's tag over his own
    // fields) matches no contact, so Bob neither answers nor spends anything.
    t += 20000;
    const auto asked = keys.again_asked;
    for (std::uint8_t i = 0; i < 20; ++i) {
        w::Request forged = *request;
        forged.nonce[0] = static_cast<std::uint8_t>(0x80 + i);
        forged.own = reply_token(ana.key, again_probe(forged.nonce), forged.own_salt);
        forged.target = i % 2 ? reply_token(bob.key, again_probe(forged.nonce), forged.own_salt) : request->target;
        CHECK(bob.requests.on_request(air(forged).request, t + 100 + i, true) == RequestResult::ignored);
    }
    CHECK(keys.again_asked == asked + 20 && !bob.requests.take_start(t + 200));
    // A tag of Ana's under somebody else's token: refused too.
    w::Request swapped = *request;
    swapped.own = reply_token(dave.key, again_probe(swapped.nonce), swapped.own_salt);
    CHECK(bob.requests.on_request(air(swapped).request, t + 300, true) == RequestResult::ignored);
    // One at a time: a second request to start again waits while a start does.
    t += 20000;
    const auto first = ana.requests.ask_again(bob.key, secret, ++counter, t + 100);
    CHECK(bob.requests.on_request(air(*first).request, t + 200, true) == RequestResult::answered);
    const auto second = ana.requests.ask_again(bob.key, secret, ++counter, t + 300);
    CHECK(bob.requests.on_request(air(*second).request, t + 400, true) == RequestResult::ignored);
    // Not a contact any more (Remove, Block): its next request gets nothing.
    keys.trusted.clear();
    t += 200000;
    request = ana.requests.ask_again(bob.key, secret, ++counter, t + 100);
    CHECK(bob.requests.on_request(air(*request).request, t + 200, true) == RequestResult::ignored);
    ++groups;
}

// D-304: a request to start again never works twice: not after its time, not
// after a restart, and never with a counter at or below the last one taken.
// None of these spends the request budget.
void again_requests_cannot_be_replayed() {
    scenario = "D-304 no replayed start again";
    Board ana(1, "Ana"), bob(2, "Bob");
    Keys ana_keys, keys;
    const auto secret = pair_up(ana, ana_keys, bob, keys, 0x50);
    bob.requests.set_policy(&keys);
    bob.responder.set_discoverable(false);
    std::uint64_t t = 10000;
    counter = 10;
    const auto request = ana.requests.ask_again(bob.key, secret, ++counter, t);
    CHECK(request && again_counter(request->nonce) == 11);
    CHECK(bob.requests.on_request(air(*request).request, t + 100, true) == RequestResult::answered);
    CHECK(bob.requests.take_start(t + 100));
    // Copies while it is live get the same answer, nothing new.
    CHECK(bob.requests.on_request(air(*request).request, t + 3100, true) == RequestResult::answer_again);
    // After its time: a replay gets nothing, and spends no place of the budget.
    const auto accepted = keys.accepted;
    CHECK(bob.requests.on_request(air(*request).request, t + 400000, true) == RequestResult::ignored);
    CHECK(!bob.requests.take_start(t + 400000) && keys.accepted == accepted);
    // After a restart (RAM gone, the counter kept): nothing.
    Board bob2(2, "Bob");
    bob2.requests.set_policy(&keys);
    CHECK(bob2.requests.on_request(air(*request).request, t + 500, true) == RequestResult::ignored);
    CHECK(!bob2.requests.take_start(t + 500));
    // A lower or equal counter, freshly tagged (the real asker's own mistake,
    // or a stale copy of a later state), gets nothing either.
    counter = 10;
    const auto lower = ana.requests.ask_again(bob.key, secret, counter, t + 600);
    CHECK(bob2.requests.on_request(air(*lower).request, t + 700, true) == RequestResult::ignored);
    const auto equal = ana.requests.ask_again(bob.key, secret, 11, t + 800);
    CHECK(bob2.requests.on_request(air(*equal).request, t + 900, true) == RequestResult::ignored);
    CHECK(!bob2.requests.take_start(t + 900) && keys.accepted == accepted);
    // None of that spent the budget: six fresh requests are still answered.
    counter = 11;
    unsigned answered = 0;
    for (unsigned i = 0; i < 6; ++i) {
        const auto fresh = ana.requests.ask_again(bob.key, secret, ++counter, t + 1000 + i * 100);
        if (bob2.requests.on_request(air(*fresh).request, t + 1050 + i * 100, true) == RequestResult::answered) ++answered;
        (void)bob2.requests.take_start(t + 1050 + i * 100);
    }
    CHECK(answered == 6);
    // A counter taken while the phone was away still counts for its copies
    // while live, but not after.
    const auto waiting = ana.requests.ask_again(bob.key, secret, ++counter, t + 2000);
    CHECK(bob2.requests.on_request(air(*waiting).request, t + 2100, false) == RequestResult::ignored);
    const auto seen = keys.accepted;
    CHECK(bob2.requests.on_request(air(*waiting).request, t + 5100, false) == RequestResult::ignored);
    CHECK(keys.accepted == seen);  // taken once
    ++groups;
}

void again_answers_share_the_new_request_budget() {
    scenario = "D-296 starting again, bounded";
    Board ana(1, "Ana"), bob(2, "Bob");
    Keys ana_keys, keys;
    const auto secret = pair_up(ana, ana_keys, bob, keys, 0x30);
    bob.requests.set_policy(&keys);
    std::uint64_t t = 10000;
    // Forged requests first: none of them takes from the budget.
    for (std::uint8_t i = 0; i < 12; ++i) {
        ContactSecret wrong = secret;
        wrong[i] ^= 1;
        const auto forged = ana.requests.ask_again(bob.key, wrong, ++counter, t + i);
        CHECK(bob.requests.on_request(air(*forged).request, t + 50 + i, true) == RequestResult::ignored);
    }
    unsigned answered = 0;
    for (unsigned i = 0; i < 10; ++i) {
        const auto request = ana.requests.ask_again(bob.key, secret, ++counter, t + 100);  // a fresh salt and nonce each time
        if (bob.requests.on_request(air(*request).request, t + 200, true) == RequestResult::answered) ++answered;
        (void)bob.requests.take_start(t + 200);  // the phone takes each start at once
        t += 20000;
    }
    CHECK(answered == 6);  // 6 new requests per 10 minutes, whatever the kind
    ++groups;
}

// I-372: the limits of D-304's counter, each pinned down.
std::uint32_t seen_of(const Keys& keys, const IdentityKey& peer) {
    for (const auto& [k, v] : keys.seen) if (k == peer) return v;
    return 0;
}

void again_counter_limits() {
    scenario = "I-372 again counter limits";
    Board ana(1, "Ana"), bob(2, "Bob");
    Keys ana_keys, keys;
    const auto secret = pair_up(ana, ana_keys, bob, keys, 0x60);
    bob.requests.set_policy(&keys);
    std::uint64_t t = 10000;
    counter = 40;
    // Counter bits changed after tagging: the tag no longer matches, so the
    // request names no contact and nothing is taken (the budget is checked below).
    const auto real = ana.requests.ask_again(bob.key, secret, ++counter, t);
    for (unsigned byte = 0; byte < 4; ++byte) {
        auto bent = air(*real).request;
        bent.nonce[byte] ^= 0x80;  // a much higher counter, untagged
        CHECK(again_counter(bent.nonce) != 41);
        CHECK(bob.requests.on_request(bent, t + 10 + byte, true) == RequestResult::ignored);
    }
    // A forged higher counter under a wrong secret: the same, and "seen" stays.
    ContactSecret wrong = secret;
    wrong[0] ^= 1;
    const auto forged = ana.requests.ask_again(bob.key, wrong, 1000000, t + 20);
    CHECK(bob.requests.on_request(air(*forged).request, t + 30, true) == RequestResult::ignored);
    CHECK(keys.accepted == 0 && seen_of(keys, ana.key) == 0 && !bob.requests.take_start(t + 30));
    // A counter that cannot be saved: the request is not answered and its
    // counter is not taken, so the asker's next copy is answered once it can be.
    const auto pending = ana.requests.ask_again(bob.key, secret, ++counter, t + 40);
    keys.fail_save = true;
    CHECK(bob.requests.on_request(air(*pending).request, t + 50, true) == RequestResult::ignored);
    CHECK(keys.accepted == 0 && seen_of(keys, ana.key) == 0 && !bob.requests.take_start(t + 50));
    keys.fail_save = false;
    CHECK(bob.requests.on_request(air(*pending).request, t + 3050, true) == RequestResult::answered);
    CHECK(seen_of(keys, ana.key) == 42 && bob.requests.take_start(t + 3050));
    // None of the refused ones above spent the budget: five more fresh
    // requests are answered in the same 10 minutes (six in all with that one).
    unsigned answered = 0;
    for (unsigned i = 0; i < 5; ++i) {
        const auto fresh = ana.requests.ask_again(bob.key, secret, ++counter, t + 3100 + i * 100);
        if (bob.requests.on_request(air(*fresh).request, t + 3150 + i * 100, true) == RequestResult::answered) ++answered;
        (void)bob.requests.take_start(t + 3150 + i * 100);
    }
    CHECK(answered == 5);
    const auto seventh = ana.requests.ask_again(bob.key, secret, ++counter, t + 3700);
    CHECK(bob.requests.on_request(air(*seventh).request, t + 3750, true) == RequestResult::ignored);
    // The largest counter is taken once; nothing can follow it.
    Board bob2(2, "Bob");
    bob2.requests.set_policy(&keys);
    const auto last = ana.requests.ask_again(bob.key, secret, UINT32_MAX, t + 4000);
    CHECK(again_counter(last->nonce) == UINT32_MAX);
    CHECK(bob2.requests.on_request(air(*last).request, t + 4100, true) == RequestResult::answered);
    CHECK(seen_of(keys, ana.key) == UINT32_MAX);
    Board bob3(2, "Bob");
    bob3.requests.set_policy(&keys);
    CHECK(bob3.requests.on_request(air(*last).request, t + 4200, true) == RequestResult::ignored);
    // Counter 0 is never sent.
    CHECK(!ana.requests.ask_again(bob.key, secret, 0, t + 4300));
    ++groups;
}

// I-372, the limit D-304 leaves: a request the target never heard (it was
// off or away) is new to it, so a copy played later is answered once. It
// starts a pairing that cannot reach the asker's key, and confirms the
// target is there. Any later request the target hears makes it worthless.
void an_unheard_request_is_answered_once_at_most() {
    scenario = "I-372 an unheard request";
    Board ana(1, "Ana"), bob(2, "Bob");
    Keys ana_keys, keys;
    const auto secret = pair_up(ana, ana_keys, bob, keys, 0x70);
    bob.requests.set_policy(&keys);
    bob.responder.set_discoverable(false);
    std::uint64_t t = 10000;
    counter = 0;
    const auto unheard = ana.requests.ask_again(bob.key, secret, ++counter, t);  // Bob is off: never heard
    // Played later by someone who captured it: answered once, then never again.
    CHECK(bob.requests.on_request(air(*unheard).request, t + 600000, true) == RequestResult::answered);
    const auto start = bob.requests.take_start(t + 600000);
    CHECK(start && candidate_matches(*start, ana.key));  // only Ana's real key could pair
    Board bob2(2, "Bob");
    bob2.requests.set_policy(&keys);
    CHECK(bob2.requests.on_request(air(*unheard).request, t + 1200000, true) == RequestResult::ignored);
    // Another unheard one is worthless once Bob has heard a later request.
    const auto unheard2 = ana.requests.ask_again(bob.key, secret, ++counter, t + 1200100);
    const auto heard = ana.requests.ask_again(bob.key, secret, ++counter, t + 1200200);
    CHECK(bob2.requests.on_request(air(*heard).request, t + 1200300, true) == RequestResult::answered);
    (void)bob2.requests.take_start(t + 1200300);
    CHECK(bob2.requests.on_request(air(*unheard2).request, t + 1800000, true) == RequestResult::ignored);
    ++groups;
}

// I-415 (D-328): a board that keeps the secrets of the devices its person
// removed from contacts.
struct RemovedDevices final : DiscoveryPeerPolicy {
    struct Entry { IdentityKey key{}; ContactSecret secret{}; std::uint32_t highest{0}; };
    std::vector<Entry> entries;
    PeerStanding standing(const w::ProbeId&, const w::Salt&, const w::Token&) override { return PeerStanding::unknown; }
    bool contacts_only() override { return false; }
    std::optional<IdentityKey> removed_asker(const w::Request& request) override {
        for (const auto& e : entries) if (again_tag_matches(e.secret, request)) return e.key;
        return std::nullopt;
    }
    bool accept_removed_counter(const IdentityKey& peer, std::uint32_t counter) override {
        for (auto& e : entries) {
            if (e.key != peer || counter <= e.highest) continue;
            e.highest = counter;
            return true;
        }
        return false;
    }
};

// I-415: removed devices share one card among the 3 waiting, and it never
// takes the place of a first-time request.
void a_removed_devices_card_never_takes_a_first_time_requests_place() {
    scenario = "I-415 one card for removed devices";
    Board bob(60, "Bob"), ana(61, "Ana"), cy(62, "Cy");
    RemovedDevices policy;
    ContactSecret ana_secret{}, cy_secret{};
    ana_secret.fill(0x31);
    cy_secret.fill(0x32);
    policy.entries.push_back({ana.key, ana_secret});
    policy.entries.push_back({cy.key, cy_secret});
    bob.requests.set_policy(&policy);
    std::uint64_t t = 50000;
    const auto again = [&](Board& from, const ContactSecret& secret, std::uint32_t counter) {
        const auto request = from.requests.ask_again(bob.key, secret, counter, t);
        CHECK(request);
        return air(*request).request;
    };
    std::vector<std::unique_ptr<Board>> strangers;
    const auto first_time = [&] {
        strangers.push_back(std::make_unique<Board>(300 + strangers.size(), "Eve"));
        t += 15000;
        const auto request = strangers.back()->requests.ask(find(*strangers.back(), bob, t), t);
        CHECK(request);
        return air(*request).request;
    };
    const auto shown = [&](const w::Request& request) {
        for (std::size_t i = 0; i < bob.requests.waiting_count(t); ++i)
            if (bob.requests.waiting(i, t)->frame.own == request.own) return true;
        return false;
    };

    // Three first-time requests wait: Ana's request pushes none of them out.
    const auto one = first_time(), two = first_time(), three = first_time();
    for (const auto* r : {&one, &two, &three}) CHECK(bob.requests.on_request(*r, t) == RequestResult::held);
    const auto from_ana = again(ana, ana_secret, 1);
    CHECK(bob.requests.on_request(from_ana, t) == RequestResult::ignored);
    CHECK(shown(one) && shown(two) && shown(three));

    // Nothing of it was used up: once a place is free, its next repeat shows.
    for (std::size_t i = 0; i < 3; ++i) {
        const auto* r = bob.requests.waiting(i, t);
        if (r->frame.own == one.own) { CHECK(bob.requests.not_now(r->id, t)); break; }
    }
    CHECK(bob.requests.on_request(from_ana, t) == RequestResult::held && shown(from_ana));
    CHECK(bob.requests.on_request(from_ana, t) == RequestResult::repeat);

    // A second removed device waits for that card, also with a free place.
    for (std::size_t i = 0; i < 3; ++i) {
        const auto* r = bob.requests.waiting(i, t);
        if (r->frame.own == two.own) { CHECK(bob.requests.not_now(r->id, t)); break; }
    }
    const auto from_cy = again(cy, cy_secret, 1);
    CHECK(bob.requests.waiting_count(t) == 2);
    CHECK(bob.requests.on_request(from_cy, t) == RequestResult::ignored && bob.requests.waiting_count(t) == 2);
    // The same device's newer request replaces its own card.
    const auto newer = again(ana, ana_secret, 2);
    CHECK(bob.requests.on_request(newer, t) == RequestResult::held);
    CHECK(shown(newer) && !shown(from_ana) && bob.requests.waiting_count(t) == 2);

    // With all 3 taken, a first-time request takes the removed device's
    // place, although an older first-time request waits.
    const auto four = first_time(), five = first_time();
    CHECK(bob.requests.on_request(four, t) == RequestResult::held && bob.requests.waiting_count(t) == 3);
    CHECK(bob.requests.on_request(five, t) == RequestResult::held);
    CHECK(shown(three) && shown(four) && shown(five) && !shown(newer));
    ++groups;
}

}  // namespace

int main() {
    ask_accept_and_both_pairings_start();
    not_now_sends_nothing_and_the_asker_sees_no_answer();
    a_forged_answer_does_not_end_the_real_exchange();
    a_flood_of_forged_answers_cannot_keep_the_real_one_out();
    stale_starts_are_dropped();
    dismissed_requests_stay_dismissed();
    seventh_request_waits_whoever_sends_it();
    time_zero_uses_the_latest_time();
    forged_answers_are_ignored();
    mute_hides_the_same_request_for_an_hour();
    only_discoverable_boards_and_their_own_tokens_take_requests();
    a_flood_of_fresh_requests_is_bounded();
    no_entropy_no_request_and_reset_forgets();
    clock_stepping_back_and_bad_names();
    request_code_vector();
    blocked_devices_get_nothing();
    contacts_only_drops_unknown_first_time_requests();
    again_is_answered_only_for_contacts_also_while_hidden();
    again_answers_share_the_new_request_budget();
    again_requests_cannot_be_replayed();
    again_counter_limits();
    an_unheard_request_is_answered_once_at_most();
    a_removed_devices_card_never_takes_a_first_time_requests_place();
    std::cout << "PASS " << groups << " discovery request groups\n";
    return 0;
}
