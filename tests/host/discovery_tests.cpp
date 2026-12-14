// D-271 checkpoint 2, step B4: discovery frames, reply tokens, the heard
// filter, who answers a probe and the prober's limits (DESIGN.md 4.2, 8.1,
// 8.2; SR-12, SR-19), against the shared vectors in
// tests/fixtures/discovery_v1.tsv (generated with Python hashlib), plus the
// 12-responder simulation of DESIGN.md 8.2 (>= 90 % listed after 3 probes).
#include "opentrail/discovery_owner.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifndef DISCOVERY_VECTORS
#error "DISCOVERY_VECTORS must name tests/fixtures/discovery_v1.tsv"
#endif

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

// Deterministic secure-random stand-in (xorshift64*); can be switched off.
struct Random final : opentrail::security::SecureRandomSource {
    std::uint64_t s;
    bool ready{true};
    explicit Random(std::uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ULL + 1) {}
    EntropyState state() const override { return ready ? EntropyState::ready : EntropyState::not_ready; }
    RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        if (!ready) return {RandomFillError::entropy_not_ready, 0};
        for (std::size_t i = 0; i < size; ++i) {
            s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
            out[i] = static_cast<std::uint8_t>((s * 0x2545f4914f6cdd1dULL) >> 56);
        }
        return {RandomFillError::none, size};
    }
    std::uint32_t below(std::uint32_t n) {
        std::uint8_t b[4];
        (void)fill(b, 4);
        return (static_cast<std::uint32_t>(b[0]) | b[1] << 8 | b[2] << 16 | static_cast<std::uint32_t>(b[3]) << 24) % n;
    }
};

std::vector<std::uint8_t> unhex(const std::string& s) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) out.push_back(static_cast<std::uint8_t>(std::stoul(s.substr(i, 2), nullptr, 16)));
    return out;
}
template <std::size_t N>
std::array<std::uint8_t, N> arr(const std::string& s) {
    const auto v = unhex(s);
    CHECK(v.size() == N);
    std::array<std::uint8_t, N> a{};
    for (std::size_t i = 0; i < N; ++i) a[i] = v[i];
    return a;
}
std::vector<std::string> split(const std::string& line, char by) {
    std::vector<std::string> out;
    std::string part;
    std::istringstream in(line);
    while (std::getline(in, part, by)) out.push_back(part);
    return out;
}
IdentityKey key(std::uint8_t fill) { IdentityKey k{}; k.fill(fill); return k; }
template <std::size_t Max>
w::Name<Max> name(const char* s) {
    w::Name<Max> n{};
    const auto len = std::char_traits<char>::length(s);
    CHECK(len <= Max);
    n.size = static_cast<std::uint8_t>(len);
    for (std::size_t i = 0; i < len; ++i) n.bytes[i] = static_cast<std::uint8_t>(s[i]);
    return n;
}

void shared_vectors() {
    scenario = "shared vectors";
    std::ifstream file(DISCOVERY_VECTORS, std::ios::binary);
    CHECK(file.good());
    std::string line;
    unsigned tokens = 0, bits = 0, filters = 0, frames = 0, names = 0, contacts = 0, agains = 0;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const auto f = split(line, '\t');
        if (f[0] == "token") {
            const auto k = arr<32>(f[1]);
            const auto p = arr<4>(f[2]);
            const auto s = arr<8>(f[3]);
            const auto t = arr<10>(f[4]);
            CHECK(reply_token(k, p, s) == t);
            CHECK(token_matches(k, p, s, t));
            auto other = t; other[9] ^= 1;
            CHECK(!token_matches(k, p, s, other));
            ++tokens;
        } else if (f[0] == "contact") {
            // D-296: the same secret from either board's side.
            ContactSecret got{};
            CHECK(contact_secret(arr<16>(f[1]), arr<16>(f[2]), got) && got == arr<32>(f[3]));
            CHECK(!contact_secret(arr<16>(f[1]), ContactHalf{}, got));
            ++contacts;
        } else if (f[0] == "again") {
            const auto secret = arr<32>(f[1]);
            w::Request request{};
            request.kind = w::RequestKind::again;
            request.own = arr<10>(f[2]);
            request.own_salt = arr<8>(f[3]);
            request.nonce = arr<8>(f[4]);
            request.target = arr<10>(f[5]);
            CHECK(again_tag(secret, request.own, request.own_salt, request.nonce) == request.target);
            CHECK(again_tag_matches(secret, request));
            CHECK(again_probe(request.nonce) == (w::ProbeId{request.nonce[0], request.nonce[1], request.nonce[2], request.nonce[3]}));
            for (std::size_t i = 0; i < 4; ++i) {
                auto other = request;  // every field and the secret count
                if (i == 0) other.own[0] ^= 1;
                if (i == 1) other.own_salt[7] ^= 1;
                if (i == 2) other.nonce[5] ^= 1;
                if (i == 3) other.target[9] ^= 1;
                CHECK(!again_tag_matches(secret, other));
            }
            auto wrong = secret;
            wrong[31] ^= 1;
            CHECK(!again_tag_matches(wrong, request));
            ++agains;
        } else if (f[0] == "heard") {
            const auto got = heard_bits(arr<4>(f[1]), arr<10>(f[2]));
            const auto want = split(f[3], ',');
            CHECK(want.size() == got.size());
            for (std::size_t i = 0; i < got.size(); ++i) CHECK(got[i] == std::stoul(want[i]));
            ++bits;
        } else if (f[0] == "filter") {
            w::Filter filter{};
            for (const auto& entry : split(f[1], ';')) {
                const auto pt = split(entry, ':');
                mark_heard(filter, arr<4>(pt[0]), arr<10>(pt[1]));
                CHECK(heard(filter, arr<4>(pt[0]), arr<10>(pt[1])));
            }
            CHECK(filter == arr<16>(f[2]));
            ++filters;
        } else if (f[0] == "frame") {
            const auto bytes = unhex(f[2]);
            w::Frame frame{};
            CHECK(w::decode(bytes.data(), bytes.size(), frame) == w::DecodeResult::ok);
            w::FrameBuffer again{};
            std::size_t size = 0;
            if (f[1] == "probe") { CHECK(frame.type == w::FrameType::probe); size = w::encode(frame.probe, again.data(), again.size()); }
            if (f[1] == "person_reply") { CHECK(frame.type == w::FrameType::person_reply); size = w::encode(frame.reply, again.data(), again.size()); }
            if (f[1] == "request") { CHECK(frame.type == w::FrameType::request); size = w::encode(frame.request, again.data(), again.size()); }
            if (f[1] == "answer") { CHECK(frame.type == w::FrameType::answer); size = w::encode(frame.answer, again.data(), again.size()); }
            CHECK(size == bytes.size() && size <= w::kMaxFrameBytes);
            CHECK(std::equal(bytes.begin(), bytes.end(), again.begin()));
            ++frames;
        } else if (f[0] == "name") {
            const auto bytes = unhex(f[1]);
            CHECK(w::valid_name(bytes.data(), bytes.size(), w::kReplyNameMaxBytes) == (f[2] == "1"));
            ++names;
        } else {
            CHECK(false && "unknown vector kind");
        }
    }
    CHECK(tokens >= 18 && bits == 3 && filters == 1 && frames == 6 && names >= 20 && contacts == 3 && agains == 2);
    ++groups;
}

void strict_decoding() {
    scenario = "strict decoding";
    w::FrameBuffer buf{};
    w::Probe probe{};
    probe.id = {1, 2, 3, 4};
    auto n = w::encode(probe, buf.data(), buf.size());
    CHECK(n == 28);
    w::Frame f{};
    auto bytes = std::vector<std::uint8_t>(buf.begin(), buf.begin() + n);
    CHECK(w::decode(bytes.data(), bytes.size(), f) == w::DecodeResult::ok && f.probe.id == probe.id);
    // Other family, version, type, length and field values.
    auto other = bytes; other[1] = 'P';
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::not_discovery);
    other = bytes; other[2] = 0x21;
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_version);
    for (std::uint8_t type : {0, 3, 6, 8, 9, 10, 15}) {
        other = bytes; other[2] = static_cast<std::uint8_t>(0x10 | type);
        CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::unknown_type);
    }
    other = bytes; other.pop_back();
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_length);
    other = bytes; other.push_back(0);
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_length);
    for (std::uint8_t ask : {0, 4, 0x81}) {
        other = bytes; other[7] = ask;
        CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_field);
    }
    probe.ask = 0;
    CHECK(w::encode(probe, buf.data(), buf.size()) == 0);
    probe.ask = w::kAskPeople;
    CHECK(w::encode(probe, buf.data(), 27) == 0);

    // A reply's name is the rest of the frame and must be a valid name.
    w::PersonReply reply{};
    reply.name = name<20>("Ana");
    n = w::encode(reply, buf.data(), buf.size());
    CHECK(n == 30);
    bytes.assign(buf.begin(), buf.begin() + n);
    CHECK(w::decode(bytes.data(), bytes.size(), f) == w::DecodeResult::ok && f.reply.name == reply.name);
    other = bytes; other[26] = 4;  // says 4, carries 3
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_length);
    other = bytes; other[26] = 0; other.resize(27);
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_length);
    other = bytes; other[28] = 0x07;
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_name);
    reply.name.size = 0;
    CHECK(w::encode(reply, buf.data(), buf.size()) == 0);
    reply.name = name<20>("Ana ");
    CHECK(w::encode(reply, buf.data(), buf.size()) == 0);

    // D-295: a probe with the searcher's token is 46 bytes; 28 stays valid.
    {
        w::Probe probe{};
        probe.has_asker = true;
        probe.asker[0] = 7;
        probe.asker_salt[0] = 9;
        n = w::encode(probe, buf.data(), buf.size());
        CHECK(n == 46);
        bytes.assign(buf.begin(), buf.begin() + n);
        CHECK(w::decode(bytes.data(), bytes.size(), f) == w::DecodeResult::ok && f.probe.has_asker &&
              f.probe.asker[0] == 7 && f.probe.asker_salt[0] == 9);
        for (const std::size_t cut : {std::size_t{45}, std::size_t{29}}) {
            CHECK(w::decode(bytes.data(), cut, f) == w::DecodeResult::bad_length);
        }
        CHECK(w::decode(bytes.data(), 28, f) == w::DecodeResult::ok && !f.probe.has_asker);
    }

    w::Request request{};
    request.name = name<13>("Bob");
    n = w::encode(request, buf.data(), buf.size());
    CHECK(n == 44);
    bytes.assign(buf.begin(), buf.begin() + n);
    for (std::uint8_t kind : {0, 5, 0xff}) {
        other = bytes; other[3] = kind;
        CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_field);
    }
    // D-295: kind 4 starts a chat again with a contact.
    other = bytes; other[3] = 4;
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::ok);
    CHECK(f.type == w::FrameType::request && f.request.kind == w::RequestKind::again);
    request.kind = static_cast<w::RequestKind>(9);
    CHECK(w::encode(request, buf.data(), buf.size()) == 0);

    w::Answer answer{};
    n = w::encode(answer, buf.data(), buf.size());
    CHECK(n == 40);
    bytes.assign(buf.begin(), buf.begin() + n);
    other = bytes; other[39] = 2;
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_field);
    other = bytes; other.push_back(0);
    CHECK(w::decode(other.data(), other.size(), f) == w::DecodeResult::bad_length);
    ++groups;
}

void name_fitting() {
    scenario = "name fitting";
    // 19 ASCII bytes + a 2-byte letter: cut before the letter, never inside it.
    const char* long_name = "Abcdefghijklmnopqrs\xc3\xa9xyz";
    const auto* b = reinterpret_cast<const std::uint8_t*>(long_name);
    CHECK(w::fitted_name_size(b, std::char_traits<char>::length(long_name), 20) == 19);
    const char* spaced = "Abcdefghijklmnopqrs tuv";  // the cut leaves a trailing space: dropped
    CHECK(w::fitted_name_size(reinterpret_cast<const std::uint8_t*>(spaced), 23, 20) == 19);
    Random random(1);
    DiscoveryResponder r(random, key(1));
    CHECK(r.set_name(b, std::char_traits<char>::length(long_name)) && r.has_name());
    const char* hidden = "A\xe2\x80\x8bna";  // zero-width space
    CHECK(!r.set_name(reinterpret_cast<const std::uint8_t*>(hidden), 6) && !r.has_name());
    ++groups;
}

w::Probe make_probe(std::uint8_t first, std::uint8_t ask = w::kAskPeople) {
    w::Probe p{};
    p.id = {first, 0x22, 0x33, 0x44};
    p.ask = ask;
    return p;
}

DiscoveryResponder& named(DiscoveryResponder& r, const char* n = "Ana") {
    CHECK(r.set_name(reinterpret_cast<const std::uint8_t*>(n), std::char_traits<char>::length(n)));
    return r;
}

void responder_answers_once_and_quietly() {
    scenario = "responder";
    Random random(2);
    const auto identity = key(0x5a);
    DiscoveryResponder r(random, identity);
    const std::uint64_t t0 = 1000;
    // No name: nothing. Groups only: nothing.
    CHECK(!r.on_probe(make_probe(1), t0));
    named(r);
    CHECK(!r.on_probe(make_probe(1, w::kAskGroups), t0));
    // First reply: a fresh token for this identity, the name, a slot.
    const auto first = r.on_probe(make_probe(1), t0);
    CHECK(first && !first->repeat && first->slot < 24);
    CHECK(first->frame.probe == make_probe(1).id && first->frame.name == name<20>("Ana"));
    CHECK(token_matches(identity, first->frame.probe, first->frame.salt, first->frame.token));
    CHECK(!token_matches(key(0x5b), first->frame.probe, first->frame.salt, first->frame.token));
    // Probe 2 of the same search that heard it: quiet.
    auto again = make_probe(1);
    mark_heard(again.heard, first->frame.probe, first->frame.token);
    CHECK(!r.on_probe(again, t0 + 2000));
    // Probe 2 that did not hear it: the same reply again (no new salt), twice at most.
    const auto repeat = r.on_probe(make_probe(1), t0 + 2000);
    CHECK(repeat && repeat->repeat && repeat->frame.salt == first->frame.salt && repeat->frame.token == first->frame.token);
    CHECK(r.on_probe(make_probe(1), t0 + 4000));
    CHECK(!r.on_probe(make_probe(1), t0 + 6000));
    // Another probe within 15 s: quiet; after 15 s: a new salt and token.
    CHECK(!r.on_probe(make_probe(2), t0 + 14999));
    const auto second = r.on_probe(make_probe(2), t0 + 15000);
    CHECK(second && second->frame.salt != first->frame.salt && second->frame.token != first->frame.token);
    CHECK(r.replies_in_window(t0 + 15000) == 4);
    // Recent tokens are known for 5 minutes, then forgotten.
    CHECK(r.recent(first->frame.token, t0 + 299999) != nullptr);
    CHECK(r.recent(first->frame.token, t0 + 300000) == nullptr);
    CHECK(r.recent(second->frame.token, t0 + 15000)->probe == make_probe(2).id);
    // Discoverable off: no reply and no remembered token; on again: replies.
    r.set_discoverable(false);
    CHECK(!r.on_probe(make_probe(3), t0 + 60000) && r.recent(second->frame.token, t0 + 60000) == nullptr);
    r.set_discoverable(true);
    CHECK(r.on_probe(make_probe(3), t0 + 60000));
    // No secure random bytes: no reply rather than a predictable salt.
    random.ready = false;
    CHECK(!r.on_probe(make_probe(4), t0 + 80000));
    random.ready = true;
    r.reset();
    CHECK(r.replies_in_window(t0 + 80000) == 0 && r.on_probe(make_probe(4), t0 + 80000));
    ++groups;
}

void responder_budget_keeps_a_reserve() {
    scenario = "reply budget";
    Random random(3);
    DiscoveryResponder r(random, key(7));
    named(r);
    std::uint64_t t = 1000;
    // New probes every 15 s: 30 first replies an hour, then nothing new.
    unsigned firsts = 0;
    for (std::uint8_t i = 1; i <= 40; ++i, t += 15000) if (r.on_probe(make_probe(i), t)) ++firsts;
    CHECK(firsts == 30);
    // The reserve still answers a search that did not hear this board (the
    // last probe IDs answered are within 5 minutes).
    const auto last = static_cast<std::uint8_t>(30);
    CHECK(r.on_probe(make_probe(last), t));
    CHECK(r.on_probe(make_probe(last), t + 1000));
    unsigned repeats = 2;
    for (std::uint8_t i = 29; i >= 21 && repeats < 10; --i) {
        if (r.on_probe(make_probe(i), t + 2000)) ++repeats;
        if (repeats < 10 && r.on_probe(make_probe(i), t + 3000)) ++repeats;
    }
    CHECK(repeats == 10 && r.replies_in_window(t + 3000) == 40);
    // Full: not even a repeat of a search that has not heard this board.
    CHECK(!r.on_probe(make_probe(25), t + 4000));
    // An hour after the first replies, the budget returns.
    CHECK(r.on_probe(make_probe(200), 1000 + 3600000 + 15000 * 31));
    ++groups;
}

void prober_limits() {
    scenario = "prober";
    Random random(4);
    DiscoveryProber p(random);
    CHECK(!p.start(0) && !p.start(0x04) && !p.searching());
    std::uint64_t t = 1000;
    CHECK(p.start(w::kAskPeople));
    const auto id = p.probe_id();
    CHECK(p.next_probe(t) && p.next_probe(t + 1000) && p.next_probe(t + 2000));
    CHECK(!p.next_probe(t + 3000));  // 3 per search
    // Replies: only for this search, each token once; heard ones go into the filter.
    w::PersonReply reply{};
    reply.probe = id;
    reply.token = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    reply.name = name<20>("Ana");
    CHECK(p.on_reply(reply) && !p.on_reply(reply) && p.heard_count() == 1);
    auto stranger = reply; stranger.probe[0] ^= 1; stranger.token[0] ^= 1;
    CHECK(!p.on_reply(stranger));
    // A new search: new ID, empty list, filter of its own heard replies only.
    CHECK(p.start(w::kAskPeople) && p.probe_id() != id && p.heard_count() == 0);
    const auto probe = p.next_probe(t + 4000);
    CHECK(probe && probe->heard == w::Filter{});
    reply.probe = p.probe_id();
    CHECK(p.on_reply(reply));
    const auto second = p.next_probe(t + 5000);
    CHECK(second && heard(second->heard, reply.probe, reply.token));
    // 6 probes per 10 minutes per board, whatever the screen does.
    CHECK(p.start(w::kAskPeople));
    CHECK(p.next_probe(t + 6000));    // the 6th in 10 minutes
    CHECK(!p.next_probe(t + 7000));   // the 7th waits
    CHECK(p.next_probe(t + 600000));  // the first one left the window
    random.ready = false;
    CHECK(!p.start(w::kAskPeople) && !p.searching());
    ++groups;
}

void invalid_names_are_refused_whole() {
    scenario = "whole-name validation";
    Random random(5);
    DiscoveryResponder r(random, key(2));
    // A malformed byte after a valid prefix: refused, not cut to "Ana".
    const std::uint8_t bad[] = {'A', 'n', 'a', 0xff};
    CHECK(!r.set_name(bad, sizeof bad) && !r.has_name());
    // A forbidden character beyond the 20 bytes that fit: still refused.
    const char* late = "Abcdefghijklmnopqrstuvw\xe2\x80\x8bxyz";
    CHECK(!r.set_name(reinterpret_cast<const std::uint8_t*>(late), std::char_traits<char>::length(late)));
    CHECK(!r.set_name(nullptr, 3) && !r.set_name(bad, 0));
    named(r, "Ana");
    CHECK(r.has_name());
    ++groups;
}

void clock_stepping_back_keeps_every_limit() {
    scenario = "clock steps back";
    Random random(6);
    DiscoveryResponder r(random, key(3));
    named(r);
    const std::uint64_t t = 10'000'000;
    const auto first = r.on_probe(make_probe(1), t);
    CHECK(first);
    // The clock jumps back 2 hours: the 15 s gap, the hourly count and the
    // recent tokens still hold, measured from the latest time seen.
    const std::uint64_t back = t - 7'200'000;
    CHECK(!r.on_probe(make_probe(2), back));
    CHECK(r.replies_in_window(back) == 1);
    CHECK(r.recent(first->frame.token, back) != nullptr);
    CHECK(r.on_probe(make_probe(1), back));  // a repeat of the same search, as at t
    // Fill the general budget at the real time, then step back: still full.
    std::uint64_t now = t + 15000;
    unsigned firsts = 1;
    for (std::uint8_t i = 3; firsts < 30; ++i, now += 15000) if (r.on_probe(make_probe(i), now)) ++firsts;
    CHECK(!r.on_probe(make_probe(250), now + 15000));
    CHECK(!r.on_probe(make_probe(251), 1000));
    CHECK(r.replies_in_window(1000) == 31);

    Random prober_random(7);
    DiscoveryProber p(prober_random);
    CHECK(p.start(w::kAskPeople));
    std::uint64_t pt = 5'000'000;
    for (int i = 0; i < 3; ++i) CHECK(p.next_probe(pt + i));
    CHECK(p.start(w::kAskPeople));
    for (int i = 0; i < 3; ++i) CHECK(p.next_probe(pt + 10 + i));
    CHECK(p.start(w::kAskPeople));
    CHECK(!p.next_probe(pt + 20));   // 6 per 10 minutes
    CHECK(!p.next_probe(1000));      // the clock stepping back does not empty the window
    CHECK(!p.next_probe(pt + 599'999));
    CHECK(p.next_probe(pt + 600'000));
    ++groups;
}

void spoofed_probes_only_slow_a_search() {
    scenario = "spoofed probes (accepted limit)";
    Random random(8);
    DiscoveryResponder r(random, key(4));
    named(r);
    const std::uint64_t t = 100000;
    CHECK(r.on_probe(make_probe(9), t));
    // A bystander copies the probe ID twice: the board answers both (it cannot
    // tell them from the real probes 2 and 3) and then stays quiet for this
    // search. The real search may miss this board; nothing else is affected.
    CHECK(r.on_probe(make_probe(9), t + 100) && r.on_probe(make_probe(9), t + 200));
    CHECK(!r.on_probe(make_probe(9), t + 300));
    // An all-ones filter claims every board was heard: a board that answered
    // this search stays quiet. A board that has not answered still answers.
    auto ones = make_probe(10);
    ones.heard.fill(0xff);
    CHECK(r.on_probe(make_probe(10), t + 15000));
    CHECK(!r.on_probe(ones, t + 16000));
    Random other_random(9);
    DiscoveryResponder fresh(other_random, key(5));
    named(fresh, "Bob");
    CHECK(fresh.on_probe(ones, t + 16000));
    ++groups;
}

void bounded_stores_wrap_and_evict() {
    scenario = "ring wrap and eviction";
    Random random(10);
    // No gap and no reserve, to reach the stores' edges quickly.
    ResponderLimits limits{};
    limits.gap_ms = 0;
    limits.reserve = 0;
    DiscoveryResponder r(random, key(6), limits);
    named(r);
    std::uint64_t t = 1'000'000;
    std::vector<w::Token> tokens;
    for (int i = 0; i < 40; ++i) {
        const auto reply = r.on_probe(make_probe(static_cast<std::uint8_t>(i), w::kAskPeople), t + i);
        CHECK(reply);
        tokens.push_back(reply->frame.token);
    }
    CHECK(!r.on_probe(make_probe(200), t + 41));  // 40 an hour
    // Only the last 32 tokens are kept; the oldest went first.
    for (int i = 0; i < 8; ++i) CHECK(r.recent(tokens[i], t + 50) == nullptr);
    for (int i = 8; i < 40; ++i) CHECK(r.recent(tokens[i], t + 50) != nullptr);
    // An hour later the ring of sent replies wraps and counts right again.
    const std::uint64_t later = t + 3'600'000 + 100;
    CHECK(r.replies_in_window(later) == 0);
    for (int i = 0; i < 45; ++i) {
        const auto ok = r.on_probe(make_probe(static_cast<std::uint8_t>(100 + i)), later + i).has_value();
        CHECK(ok == (i < 40));
    }
    CHECK(r.replies_in_window(later + 50) == 40);

    Random prober_random(11);
    DiscoveryProber p(prober_random);
    CHECK(p.start(w::kAskPeople));
    w::PersonReply reply{};
    reply.probe = p.probe_id();
    reply.name = name<20>("Eve");
    for (std::uint8_t i = 0; i < 17; ++i) {
        reply.token.fill(i);
        CHECK(p.on_reply(reply) == (i < 16));  // the list keeps 16 (accepted limit: junk can fill it)
    }
    CHECK(p.heard_count() == 16);
    ++groups;
}

// DESIGN.md 8.2: 12 discoverable boards in range, replies in one of 24 random
// slots, two replies in one slot are both lost. After 3 probes at least 90 %
// of boards are listed on average. Every board stays inside its limits.
void twelve_responders_simulation() {
    scenario = "12-responder simulation";
    constexpr unsigned kTrials = 300, kBoards = 12;
    Random radio(99);
    unsigned listed = 0, worst = kBoards;
    for (unsigned trial = 0; trial < kTrials; ++trial) {
        std::vector<Random> randoms;
        randoms.reserve(kBoards + 1);
        for (unsigned b = 0; b <= kBoards; ++b) randoms.emplace_back(trial * 100 + b + 1);
        std::vector<std::unique_ptr<DiscoveryResponder>> boards;
        for (unsigned b = 0; b < kBoards; ++b) {
            IdentityKey k{};
            randoms[b].fill(k.data(), k.size());
            boards.push_back(std::make_unique<DiscoveryResponder>(randoms[b], k));
            const std::string n = "Person " + std::to_string(b);
            named(*boards.back(), n.c_str());
        }
        DiscoveryProber prober(randoms[kBoards]);
        CHECK(prober.start(w::kAskPeople));
        std::uint64_t now = 10000 + trial;
        for (unsigned round = 0; round < 3; ++round, now += 2000) {
            const auto probe = prober.next_probe(now);
            CHECK(probe);
            std::vector<std::vector<w::PersonReply>> slots(24);
            for (auto& board : boards) {
                if (auto reply = board->on_probe(*probe, now)) slots[reply->slot].push_back(reply->frame);
            }
            for (const auto& slot : slots) if (slot.size() == 1) (void)prober.on_reply(slot[0]);
        }
        CHECK(!prober.next_probe(now));
        for (auto& board : boards) CHECK(board->replies_in_window(now) <= 3);
        listed += static_cast<unsigned>(prober.heard_count());
        worst = std::min<unsigned>(worst, static_cast<unsigned>(prober.heard_count()));
    }
    const double share = static_cast<double>(listed) / (kTrials * kBoards);
    std::cerr << "simulation: " << share * 100.0 << " % listed after 3 probes (worst trial " << worst << " of 12)\n";
    CHECK(share >= 0.90);
    (void)radio;
    ++groups;
}

}  // namespace

int main() {
    shared_vectors();
    strict_decoding();
    name_fitting();
    responder_answers_once_and_quietly();
    responder_budget_keeps_a_reserve();
    prober_limits();
    invalid_names_are_refused_whole();
    clock_stepping_back_keeps_every_limit();
    spoofed_probes_only_slow_a_search();
    bounded_stores_wrap_and_evict();
    twelve_responders_simulation();
    std::cout << "PASS " << groups << " discovery groups\n";
    return 0;
}
