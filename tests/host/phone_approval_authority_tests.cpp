// D-271: the board's approval slots (PhoneApprovalAuthority). Every rule in
// the header: a slot opened by the board is approved only by its own phone
// owner naming it exactly, once, before its deadline.
#include "opentrail/phone_approval_authority.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

#include "fake_secure_random.hpp"

namespace {
using namespace opentrail::companion;
using opentrail::security::EntropyState;
using opentrail::security::RandomFillError;
using opentrail::security::RandomFillResult;
using opentrail::security::test_support::FakeSecureRandomSource;

const char* scenario = "setup";
void check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::cerr << "FAIL " << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

ApprovalKey key(std::uint8_t fill) {
    ApprovalKey k{};
    k.fill(fill);
    return k;
}

const ApprovalOwner kOwner{11, 3};
const ApprovalKey kLocal = key(0x11), kPeer = key(0x22), kValue = key(0x33);
constexpr std::uint64_t kNow = 1000, kDeadline = kNow + 60000;

// Fresh distinct nonzero attempts: 16 bytes each, all from the script.
struct Random {
    FakeSecureRandomSource source;
    explicit Random(std::uint8_t seed = 1) {
        std::vector<std::uint8_t> bytes(FakeSecureRandomSource::kScriptCapacity);
        for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(seed + i);
        CHECK(source.load_bytes(bytes.data(), bytes.size()));
        source.set_state(EntropyState::ready);
    }
};

// A source that reports success with fewer bytes than asked for.
struct PartialRandom final : opentrail::security::SecureRandomSource {
    EntropyState state() const override { return EntropyState::ready; }
    RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        for (std::size_t i = 0; i < size; ++i) out[i] = 0x5a;
        return {RandomFillError::none, size / 2};
    }
};

struct Fixture {
    Random random;
    PhoneApprovalAuthority authority{random.source};
    std::optional<ApprovalAttempt> open(std::uint64_t now = kNow, std::uint64_t deadline = kDeadline,
                                        const ApprovalOwner& owner = kOwner, const ApprovalKey& peer = kPeer,
                                        const ApprovalKey& value = kValue) {
        return authority.open(owner, ApprovalKind::board_pair, kLocal, peer, value, now, deadline);
    }
    ApprovalAnswer approve(const ApprovalAttempt& attempt, std::uint64_t now = kNow + 1,
                           const ApprovalOwner& owner = kOwner, ApprovalKind kind = ApprovalKind::board_pair,
                           const ApprovalKey& peer = kPeer, const ApprovalKey& value = kValue) {
        return authority.approve(owner, {attempt, kind, peer, value}, now);
    }
};

void exact_approval_approves_once() {
    scenario = "exact approval approves once";
    Fixture f;
    const auto attempt = f.open();
    CHECK(attempt && f.authority.alive(*attempt, kOwner, kNow));
    CHECK(!f.authority.approved(*attempt, kOwner, kNow + 1));
    CHECK(f.approve(*attempt) == ApprovalAnswer::approved);
    CHECK(f.authority.approved(*attempt, kOwner, kNow + 2) && f.authority.alive(*attempt, kOwner, kNow + 2));
    CHECK(!f.authority.pending(kOwner, kNow + 2));  // an answered slot is no longer offered
    CHECK(f.approve(*attempt) == ApprovalAnswer::stale);  // never approved twice
    CHECK(f.authority.reject(kOwner, *attempt, kNow + 3) == ApprovalAnswer::stale);  // nor rejected afterwards
    CHECK(f.authority.approved(*attempt, kOwner, kNow + 3));
}

void unknown_attempt_is_stale() {
    scenario = "unknown attempt is stale";
    Fixture f;
    const auto attempt = f.open();
    CHECK(attempt);
    auto other = *attempt;
    other[15] ^= 1;
    CHECK(f.approve(other) == ApprovalAnswer::stale);
    CHECK(f.authority.reject(kOwner, other, kNow + 1) == ApprovalAnswer::stale);
    CHECK(f.authority.pending(kOwner, kNow + 1));  // the real slot is untouched
    CHECK(f.approve(*attempt) == ApprovalAnswer::approved);
    CHECK(f.authority.approve({0, 0}, {*attempt, ApprovalKind::board_pair, kPeer, kValue}, kNow + 2) ==
          ApprovalAnswer::stale);  // an invalid owner answers nothing
    CHECK(f.authority.reject({11, 0}, *attempt, kNow + 2) == ApprovalAnswer::stale);
}

void each_wrong_field_refuses_and_closes() {
    scenario = "each wrong field refuses and closes";
    auto other_peer = kPeer, other_value = kValue;
    other_peer[31] ^= 1;
    other_value[0] ^= 1;
    for (unsigned field = 0; field < 4; ++field) {
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt);
        const auto answer =
            field == 0 ? f.approve(*attempt, kNow + 1, kOwner, ApprovalKind::chat_out) :
            field == 1 ? f.approve(*attempt, kNow + 1, kOwner, ApprovalKind::board_pair, other_peer) :
            field == 2 ? f.approve(*attempt, kNow + 1, kOwner, ApprovalKind::board_pair, kPeer, other_value) :
                         f.approve(*attempt, kNow + 1, kOwner, ApprovalKind::board_pair, kPeer, ApprovalKey{});
        CHECK(answer == ApprovalAnswer::refused);
        CHECK(!f.authority.alive(*attempt, kOwner, kNow + 1) && !f.authority.pending(kOwner, kNow + 1));
        CHECK(f.approve(*attempt, kNow + 2) == ApprovalAnswer::stale);  // closed: the right answer is too late
        CHECK(!f.authority.approved(*attempt, kOwner, kNow + 2));
    }
    // A zero value is a value like any other: it must be named exactly.
    Fixture f;
    const auto attempt = f.open(kNow, kDeadline, kOwner, kPeer, ApprovalKey{});
    CHECK(attempt && f.approve(*attempt, kNow + 1, kOwner, ApprovalKind::board_pair, kPeer, ApprovalKey{}) ==
                         ApprovalAnswer::approved);
}

void reject_closes() {
    scenario = "reject closes";
    Fixture f;
    const auto attempt = f.open();
    CHECK(attempt);
    CHECK(f.authority.reject(kOwner, *attempt, kNow + 1) == ApprovalAnswer::rejected);
    CHECK(!f.authority.alive(*attempt, kOwner, kNow + 1) && !f.authority.pending(kOwner, kNow + 1));
    CHECK(f.approve(*attempt, kNow + 2) == ApprovalAnswer::stale);
    CHECK(f.authority.reject(kOwner, *attempt, kNow + 2) == ApprovalAnswer::stale);
    CHECK(!f.authority.approved(*attempt, kOwner, kNow + 2));
}

void expiry_for_approve_and_reject() {
    scenario = "expiry for approve and reject";
    {
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt && f.authority.alive(*attempt, kOwner, kDeadline - 1));
        CHECK(!f.authority.alive(*attempt, kOwner, kDeadline));
        CHECK(f.approve(*attempt, kDeadline) == ApprovalAnswer::expired);
        CHECK(f.approve(*attempt, kDeadline - 1) == ApprovalAnswer::stale);  // closed by the expired answer
        CHECK(!f.authority.approved(*attempt, kOwner, kDeadline - 1));
    }
    {
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt && f.authority.reject(kOwner, *attempt, kDeadline + 5) == ApprovalAnswer::expired);
        CHECK(f.authority.reject(kOwner, *attempt, kNow + 1) == ApprovalAnswer::stale);
    }
    {
        // A clock reading from before the slot opened is not inside its window.
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt && !f.authority.alive(*attempt, kOwner, kNow - 1));
        CHECK(f.approve(*attempt, kNow - 1) == ApprovalAnswer::expired);
        const auto second = f.open();
        CHECK(second && f.authority.reject(kOwner, *second, kNow - 1) == ApprovalAnswer::expired);
    }
    {
        // An approved slot stops counting at its deadline.
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt && f.approve(*attempt, kDeadline - 1) == ApprovalAnswer::approved);
        CHECK(f.authority.approved(*attempt, kOwner, kDeadline - 1));
        CHECK(!f.authority.approved(*attempt, kOwner, kDeadline) && !f.authority.alive(*attempt, kOwner, kDeadline));
        CHECK(!f.authority.approved(*attempt, kOwner, kNow - 1));
    }
}

void approved_only_for_its_owner_and_generation() {
    scenario = "approved only for its owner and generation";
    Fixture f;
    const auto attempt = f.open();
    CHECK(attempt && f.approve(*attempt) == ApprovalAnswer::approved);
    CHECK(f.authority.approved(*attempt, kOwner, kNow + 5));
    CHECK(!f.authority.approved(*attempt, {12, 3}, kNow + 5) && !f.authority.alive(*attempt, {12, 3}, kNow + 5));
    CHECK(!f.authority.approved(*attempt, {11, 4}, kNow + 5) && !f.authority.alive(*attempt, {11, 4}, kNow + 5));
}

void other_owner_or_generation_closes_slots() {
    scenario = "other owner or generation closes slots";
    {
        // The next generation of the same owner answering closes the old slot.
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt);
        CHECK(!f.authority.pending({11, 4}, kNow + 1));  // it cannot read it
        CHECK(f.approve(*attempt, kNow + 1, {11, 4}) == ApprovalAnswer::stale);
        CHECK(!f.authority.pending(kOwner, kNow + 1) && !f.authority.alive(*attempt, kOwner, kNow + 1));
        CHECK(f.approve(*attempt, kNow + 2) == ApprovalAnswer::stale);
    }
    {
        // Another owner rejecting closes it too, without being able to answer it.
        Fixture f;
        const auto attempt = f.open();
        CHECK(attempt && f.authority.reject({12, 1}, *attempt, kNow + 1) == ApprovalAnswer::stale);
        CHECK(!f.authority.alive(*attempt, kOwner, kNow + 1));
    }
    {
        // A slot opened for a new owner generation closes the earlier ones,
        // approved ones included.
        Fixture f;
        const auto first = f.open();
        const auto second = f.open();
        CHECK(first && second && f.approve(*second) == ApprovalAnswer::approved);
        const auto next = f.open(kNow + 2, kDeadline, {11, 4});
        CHECK(next && !f.authority.alive(*first, kOwner, kNow + 3) && !f.authority.approved(*second, kOwner, kNow + 3));
        CHECK(f.authority.alive(*next, {11, 4}, kNow + 3));
    }
}

void pending_returns_the_oldest_open_slot() {
    scenario = "pending returns the oldest open slot";
    Fixture f;
    const auto first = f.open(kNow, kNow + 10000);
    const auto second = f.open(kNow + 100, kNow + 300100, kOwner, key(0x44), key(0x55));
    const auto third = f.open(kNow + 200, kNow + 50000);
    CHECK(first && second && third);
    auto view = f.authority.pending(kOwner, kNow + 300);
    CHECK(view && view->attempt == *first && view->kind == ApprovalKind::board_pair && view->local == kLocal &&
          view->peer == kPeer && view->value == kValue && view->remaining_ms == 9700);
    CHECK(!f.authority.pending({11, 4}, kNow + 300) && !f.authority.pending({12, 3}, kNow + 300));
    CHECK(f.approve(*first, kNow + 400) == ApprovalAnswer::approved);
    view = f.authority.pending(kOwner, kNow + 500);
    CHECK(view && view->attempt == *second && view->peer == key(0x44) && view->value == key(0x55) &&
          view->remaining_ms == 299600);
    CHECK(f.authority.reject(kOwner, *second, kNow + 600) == ApprovalAnswer::rejected);
    view = f.authority.pending(kOwner, kNow + 700);
    CHECK(view && view->attempt == *third && view->remaining_ms == 49300);
    CHECK(!f.authority.pending(kOwner, kNow + 50000));  // expired slots are not offered
    CHECK(!f.authority.pending(kOwner, kNow + 100));     // nor before they opened
}

void four_slots_and_reuse() {
    scenario = "four slots and reuse";
    Fixture f;
    std::array<ApprovalAttempt, PhoneApprovalAuthority::kSlots> attempts{};
    for (std::size_t i = 0; i < attempts.size(); ++i) {
        const auto attempt = f.open(kNow, i == 0 ? kNow + 100 : kDeadline);
        CHECK(attempt);
        attempts[i] = *attempt;
    }
    CHECK(!f.open(kNow + 50));  // full
    // An expired slot is reused.
    const auto reused = f.open(kNow + 100);
    CHECK(reused && !f.authority.alive(attempts[0], kOwner, kNow + 100));
    CHECK(!f.open(kNow + 101));
    // A closed slot is reused, and the others stay.
    f.authority.close(attempts[1]);
    CHECK(!f.authority.alive(attempts[1], kOwner, kNow + 102));
    const auto again = f.open(kNow + 102);
    CHECK(again && f.authority.alive(attempts[2], kOwner, kNow + 102) && f.authority.alive(*reused, kOwner, kNow + 102));
    // close_all closes every slot, approved ones included.
    CHECK(f.approve(attempts[2], kNow + 103) == ApprovalAnswer::approved);
    f.authority.close_all();
    for (const auto& a : {attempts[2], attempts[3], *reused, *again}) {
        CHECK(!f.authority.alive(a, kOwner, kNow + 104) && !f.authority.approved(a, kOwner, kNow + 104));
    }
    CHECK(!f.authority.pending(kOwner, kNow + 104));
    for (std::size_t i = 0; i < PhoneApprovalAuthority::kSlots; ++i) CHECK(f.open(kNow + 105));
}

void open_needs_secure_random() {
    scenario = "open needs secure random";
    for (const auto state : {EntropyState::not_ready, EntropyState::failed}) {
        Random random;
        random.source.set_state(state);
        PhoneApprovalAuthority authority{random.source};
        CHECK(!authority.open(kOwner, ApprovalKind::board_pair, kLocal, kPeer, kValue, kNow, kDeadline));
    }
    {
        Random random;
        random.source.fail_next_fill();
        PhoneApprovalAuthority authority{random.source};
        CHECK(!authority.open(kOwner, ApprovalKind::board_pair, kLocal, kPeer, kValue, kNow, kDeadline));
        CHECK(!authority.pending(kOwner, kNow + 1));
    }
    {
        PartialRandom partial;
        PhoneApprovalAuthority authority{partial};
        CHECK(!authority.open(kOwner, ApprovalKind::board_pair, kLocal, kPeer, kValue, kNow, kDeadline));
    }
    {
        // An all-zero attempt and a repeated attempt are both refused.
        FakeSecureRandomSource source;
        std::array<std::uint8_t, 64> bytes{};
        for (std::size_t i = 16; i < 32; ++i) bytes[i] = 0x7e;
        for (std::size_t i = 32; i < 48; ++i) bytes[i] = 0x7e;
        CHECK(source.load_bytes(bytes.data(), bytes.size()));
        source.set_state(EntropyState::ready);
        PhoneApprovalAuthority authority{source};
        CHECK(!authority.open(kOwner, ApprovalKind::board_pair, kLocal, kPeer, kValue, kNow, kDeadline));
        const auto first = authority.open(kOwner, ApprovalKind::board_pair, kLocal, kPeer, kValue, kNow, kDeadline);
        CHECK(first);
        CHECK(!authority.open(kOwner, ApprovalKind::board_pair, kLocal, kPeer, kValue, kNow, kDeadline));
        CHECK(authority.alive(*first, kOwner, kNow));
    }
}

void open_refuses_bad_requests() {
    scenario = "open refuses bad requests";
    Fixture f;
    const auto open = [&](const ApprovalOwner& owner, std::uint8_t kind, const ApprovalKey& local,
                          const ApprovalKey& peer, std::uint64_t now, std::uint64_t deadline) {
        return f.authority.open(owner, static_cast<ApprovalKind>(kind), local, peer, kValue, now, deadline);
    };
    CHECK(!open(kOwner, 7, ApprovalKey{}, kPeer, kNow, kDeadline));
    CHECK(!open(kOwner, 7, kLocal, ApprovalKey{}, kNow, kDeadline));
    CHECK(!open(kOwner, 7, kLocal, kLocal, kNow, kDeadline));
    CHECK(!open({0, 3}, 7, kLocal, kPeer, kNow, kDeadline));
    CHECK(!open({11, 0}, 7, kLocal, kPeer, kNow, kDeadline));
    CHECK(!open(kOwner, 0, kLocal, kPeer, kNow, kDeadline));
    CHECK(!open(kOwner, 9, kLocal, kPeer, kNow, kDeadline));
    CHECK(!open(kOwner, 7, kLocal, kPeer, kNow, kNow));
    CHECK(!open(kOwner, 7, kLocal, kPeer, kNow, kNow - 1));
    CHECK(!open(kOwner, 7, kLocal, kPeer, kNow, kNow + PhoneApprovalAuthority::kMaximumWindowMs + 1));
    CHECK(f.random.source.successful_fill_count() == 0);  // nothing drawn for a refused request
    CHECK(open(kOwner, 7, kLocal, kPeer, kNow, kNow + PhoneApprovalAuthority::kMaximumWindowMs));
    CHECK(open(kOwner, 1, kLocal, kPeer, kNow, kNow + 1));
    CHECK(open(kOwner, 8, kLocal, kPeer, kNow, kNow + 1));
    CHECK(valid_approval_kind(1) && valid_approval_kind(8) && !valid_approval_kind(0) && !valid_approval_kind(9));
}

void alive_follows_the_slot() {
    scenario = "alive follows the slot";
    Fixture f;
    const auto open = f.open(), approved = f.open(), rejected = f.open(), refused = f.open();
    CHECK(open && approved && rejected && refused);
    CHECK(f.approve(*approved) == ApprovalAnswer::approved);
    CHECK(f.authority.reject(kOwner, *rejected, kNow + 1) == ApprovalAnswer::rejected);
    CHECK(f.approve(*refused, kNow + 1, kOwner, ApprovalKind::qr_share) == ApprovalAnswer::refused);
    CHECK(f.authority.alive(*open, kOwner, kNow + 2) && f.authority.alive(*approved, kOwner, kNow + 2));
    CHECK(!f.authority.alive(*rejected, kOwner, kNow + 2) && !f.authority.alive(*refused, kOwner, kNow + 2));
    CHECK(!f.authority.alive(*open, {11, 4}, kNow + 2) && !f.authority.alive(*open, kOwner, kDeadline));
    f.authority.close(*open);
    CHECK(!f.authority.alive(*open, kOwner, kNow + 2));
    CHECK(!f.authority.alive(ApprovalAttempt{}, kOwner, kNow + 2));
}
}  // namespace

int main() {
    void (*const tests[])() = {
        exact_approval_approves_once,
        unknown_attempt_is_stale,
        each_wrong_field_refuses_and_closes,
        reject_closes,
        expiry_for_approve_and_reject,
        approved_only_for_its_owner_and_generation,
        other_owner_or_generation_closes_slots,
        pending_returns_the_oldest_open_slot,
        four_slots_and_reuse,
        open_needs_secure_random,
        open_refuses_bad_requests,
        alive_follows_the_slot,
    };
    for (const auto test : tests) test();
    std::cout << "PASS " << std::size(tests) << " phone approval authority groups\n";
    return 0;
}
