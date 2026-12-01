// Host tests for the signed group roster (GROUP_PAIRWISE_V1 implementation order step 1).
// The crypto below is a deterministic TEST-ONLY stand-in: anyone can forge its
// "signatures". It exercises the roster rules, not any algorithm, which is not selected.
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "opentrail/group_roster.hpp"

namespace {

using namespace opentrail::identity::roster;

int failures = 0;
void expect(bool condition, const char* expression, int line) {
    if (!condition) {
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
        ++failures;
    }
}
#define EXPECT(expression) expect((expression), #expression, __LINE__)

// ---- test-only stand-in primitives ----
std::uint64_t fnv(const std::uint8_t* p, std::size_t n, std::uint64_t seed) {
    std::uint64_t h = 1469598103934665603ULL ^ seed;
    for (std::size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ULL; h ^= h >> 32;
    return h;
}
template <std::size_t N>
void fill_hash(std::array<std::uint8_t, N>& out, const std::vector<std::uint8_t>& in, std::uint64_t seed) {
    for (std::size_t lane = 0; lane < N / 8; ++lane) {
        const std::uint64_t h = fnv(in.data(), in.size(), seed * 131 + lane);
        for (std::size_t b = 0; b < 8; ++b) out[lane * 8 + b] = static_cast<std::uint8_t>(h >> (8 * b));
    }
}
std::vector<std::uint8_t> join(const std::uint8_t* a, std::size_t an, const std::uint8_t* b, std::size_t bn) {
    std::vector<std::uint8_t> v(a, a + an);
    v.insert(v.end(), b, b + bn);
    return v;
}

class TestCrypto final : public RosterCrypto {
public:
    bool fail_digest{false};
    bool verify(const Signature& s, const std::uint8_t* m, std::size_t n, const PublicKey& k) const override {
        Signature expected{};
        fill_hash(expected, join(k.data(), k.size(), m, n), 7);
        return expected == s;
    }
    bool digest(const std::uint8_t* m, std::size_t n, Digest& out) const override {
        if (fail_digest) return false;
        fill_hash(out, std::vector<std::uint8_t>(m, m + n), 3);
        return true;
    }
    bool fingerprint(const PublicKey& k, Fingerprint& out) const override {
        fill_hash(out, std::vector<std::uint8_t>(k.begin(), k.end()), 5);
        return true;
    }
};

class TestSigner final : public RosterSigner {
public:
    explicit TestSigner(const PublicKey& key) : key_(key) {}
    const PublicKey& public_key() const override { return key_; }
    bool sign(const std::uint8_t* m, std::size_t n, Signature& out) const override {
        fill_hash(out, join(key_.data(), key_.size(), m, n), 7);
        return true;
    }
private:
    PublicKey key_;
};

PublicKey key(std::uint8_t marker) {
    PublicKey k{};
    for (std::size_t i = 0; i < k.size(); ++i) k[i] = static_cast<std::uint8_t>(marker * 37 + i);
    return k;
}

const TestCrypto crypto{};
const PublicKey kAdmin = key(1), kB = key(2), kC = key(3), kD = key(4), kE = key(5), kF = key(6), kG = key(7);
const PublicKey kOtherAdmin = key(9);
constexpr std::uint64_t kGroup = 0x0123456789ABCDEFULL;

struct Signed {
    Roster roster{};
    Digest digest{};
    std::vector<std::uint8_t> bytes;
};

Signed seal(Roster r, const PublicKey& signer_key = kAdmin) {
    Signed s{};
    EXPECT(sign(r, TestSigner(signer_key)) || signer_key != r.members[0].key);
    if (signer_key != r.members[0].key) {  // forged by someone else: sign the body directly
        std::array<std::uint8_t, kSignatureDomain.size() + kMaximumBodyBytes> in{};
        std::memcpy(in.data(), kSignatureDomain.data(), kSignatureDomain.size());
        const std::size_t n = encode_body(r, in.data() + kSignatureDomain.size(), kMaximumBodyBytes);
        TestSigner(signer_key).sign(in.data(), kSignatureDomain.size() + n, r.signature);
    }
    s.roster = r;
    s.bytes.resize(kMaximumRosterBytes);
    s.bytes.resize(encode(r, s.bytes.data(), s.bytes.size()));
    EXPECT(!s.bytes.empty());
    EXPECT(roster_digest(r, crypto, s.digest));
    return s;
}

Signed first(LocationRule rule = LocationRule::off) {
    Roster r{};
    EXPECT(create_first(kGroup, kAdmin, "admin", rule, r));
    return seal(r);
}
Signed added(const Signed& cur, const PublicKey& k, const char* alias) {
    Roster r{};
    EXPECT(add_member(cur.roster, crypto, k, alias, r));
    return seal(r);
}
Signed removed(const Signed& cur, const PublicKey& k) {
    Roster r{};
    EXPECT(remove_member(cur.roster, crypto, k, r));
    return seal(r);
}

Outcome offer(RosterState& s, const Signed& r) { return s.offer(r.bytes.data(), r.bytes.size(), crypto); }

bool set_alias_for_test(Roster& r, std::string_view alias) {
    if (alias.size() > kMaximumAliasBytes) return false;
    r.members[0].alias.fill(0);
    std::memcpy(r.members[0].alias.data(), alias.data(), alias.size());
    r.members[0].alias_bytes = static_cast<std::uint8_t>(alias.size());
    return true;
}
RosterState member_state(const PublicKey& own) {
    RosterState s;
    EXPECT(s.initialize(kAdmin, kGroup, own));
    return s;
}

// ---------------------------------------------------------------- tests

void test_round_trip_and_size_budget() {
    Signed v = first();
    const std::array<std::pair<PublicKey, const char*>, 5> joiners{{
        {kB, "bob"}, {kC, "carol"}, {kD, "dave"}, {kE, "erin"}, {kF, "frank"}}};
    for (const auto& joiner : joiners) v = added(v, joiner.first, joiner.second);
    EXPECT(v.roster.member_count == 6);
    EXPECT(v.roster.version == 6);
    Roster decoded{};
    EXPECT(decode(v.bytes.data(), v.bytes.size(), decoded) == FormatError::none);
    std::vector<std::uint8_t> again(kMaximumRosterBytes);
    again.resize(encode(decoded, again.data(), again.size()));
    EXPECT(again == v.bytes);
    // Seventh member refused.
    Roster seventh{};
    EXPECT(!add_member(v.roster, crypto, kG, "gina", seventh));
    // Six members with maximum aliases and the longest name (format 2, I-158): 7 fragments
    // at a 94-byte frame, within the 16-fragment limit (D-060). Format 1 was 5.
    EXPECT(kMaximumRosterBytes == 584);
    EXPECT(kMaximumRosterBytes <= 7 * 94);
    EXPECT(kLegacyMaximumRosterBytes == 439);
}

void test_strict_decode_rejects_malformed() {
    Signed v = added(added(first(), kB, "bob"), kC, "carol");
    auto mutate = [&](std::size_t at, std::uint8_t value) {
        std::vector<std::uint8_t> b = v.bytes;
        b[at] = value;
        Roster r{};
        return decode(b.data(), b.size(), r);
    };
    Roster r{};
    EXPECT(mutate(0, 'X') == FormatError::magic);
    EXPECT(mutate(4, 3) == FormatError::format_version);
    EXPECT(mutate(4, 0) == FormatError::format_version);
    EXPECT(decode(v.bytes.data(), v.bytes.size() - 1, r) == FormatError::length);
    std::vector<std::uint8_t> longer = v.bytes; longer.push_back(0);
    EXPECT(decode(longer.data(), longer.size(), r) == FormatError::length);
    EXPECT(mutate(49, 3) == FormatError::location_rule);
    EXPECT(mutate(50, 2) == FormatError::flags);              // reserved flags
    EXPECT(mutate(50, 0x80) == FormatError::flags);
    EXPECT(mutate(50, kFlagEnded) == FormatError::none);      // "ended" (signature not checked here)
    EXPECT(mutate(51, 48) == FormatError::label);             // name longer than 47
    EXPECT(mutate(51, 3) != FormatError::none);               // name length shifts the body
    EXPECT(mutate(52, 0) == FormatError::member_count);
    EXPECT(mutate(52, 7) == FormatError::member_count);
    EXPECT(mutate(53, 2) == FormatError::role);               // admin not first
    EXPECT(mutate(53, 9) == FormatError::role);
    EXPECT(mutate(57, 2) == FormatError::added_in);           // admin added-in must be 1
    // Version 0, and version 1 with a previous digest.
    EXPECT(mutate(16, 0) != FormatError::none);
    Signed one = first();
    std::vector<std::uint8_t> b = one.bytes; b[17] = 1;
    EXPECT(decode(b.data(), b.size(), r) == FormatError::previous_digest);
    EXPECT(decode(nullptr, 0, r) == FormatError::length);
}

void test_structural_rules() {
    Signed v = added(added(first(), kB, "bob"), kC, "carol");
    Roster r = v.roster;
    r.members[2].added_in = 2;  // not strictly increasing
    EXPECT(validate(r) == FormatError::added_in);
    r = v.roster; r.members[2].added_in = 4;  // later than roster version
    EXPECT(validate(r) == FormatError::added_in);
    r = v.roster; r.members[2].key = kB;
    EXPECT(validate(r) == FormatError::duplicate_identity);
    r = v.roster; r.members[2].alias = r.members[1].alias; r.members[2].alias_bytes = r.members[1].alias_bytes;
    EXPECT(validate(r) == FormatError::duplicate_alias);
    r = v.roster; r.members[1].role = Role::admin;
    EXPECT(validate(r) == FormatError::role);
    r = v.roster; r.previous.fill(0);
    EXPECT(validate(r) == FormatError::previous_digest);
    // Aliases: empty, too long, control character, invalid UTF-8, overlong, surrogate.
    Roster bad{};
    EXPECT(!create_first(kGroup, kAdmin, "", LocationRule::off, bad));
    EXPECT(!create_first(kGroup, kAdmin, "thirty-three-bytes-for-an-alias!!", LocationRule::off, bad));
    EXPECT(create_first(kGroup, kAdmin, "thirty-two-bytes-for-an-alias!!!", LocationRule::off, bad));
    EXPECT(!create_first(kGroup, kAdmin, std::string_view("a\nb"), LocationRule::off, bad));
    EXPECT(!create_first(kGroup, kAdmin, "\xC3", LocationRule::off, bad));
    EXPECT(!create_first(kGroup, kAdmin, "\xC0\xAF", LocationRule::off, bad));
    EXPECT(!create_first(kGroup, kAdmin, "\xED\xA0\x80", LocationRule::off, bad));
    EXPECT(create_first(kGroup, kAdmin, "Zo\xC3\xAB \xF0\x9F\x8C\xB2", LocationRule::off, bad));
    // Version 1 lists only the admin.
    Signed one = first();
    r = one.roster; r.member_count = 2; r.members[1] = v.roster.members[1]; r.members[1].added_in = 1;
    EXPECT(validate(r) != FormatError::none);
}

void test_signature_domain_and_authority() {
    Signed v = first();
    RosterState s = member_state(kAdmin);
    // Signed by a different key: refused, and it cannot cause a conflict.
    Signed forged = seal(v.roster, kOtherAdmin);
    EXPECT(offer(s, forged) == Outcome::rejected_signature);
    EXPECT(s.state() == State::awaiting_roster);
    // Any changed body byte breaks the signature.
    std::vector<std::uint8_t> tampered = v.bytes;
    tampered[10] ^= 1;
    EXPECT(s.offer(tampered.data(), tampered.size(), crypto) == Outcome::rejected_signature);
    // Signature without the roster domain label is refused.
    Roster raw = v.roster;
    std::array<std::uint8_t, kMaximumBodyBytes> body{};
    const std::size_t n = encode_body(raw, body.data(), body.size());
    TestSigner(kAdmin).sign(body.data(), n, raw.signature);
    std::vector<std::uint8_t> raw_bytes(kMaximumRosterBytes);
    raw_bytes.resize(encode(raw, raw_bytes.data(), raw_bytes.size()));
    EXPECT(s.offer(raw_bytes.data(), raw_bytes.size(), crypto) == Outcome::rejected_signature);
    // Signer must be the roster's admin.
    Roster r = v.roster;
    EXPECT(!sign(r, TestSigner(kB)));
    // The genuine roster is accepted by the creator.
    EXPECT(offer(s, v) == Outcome::accepted);
    EXPECT(s.state() == State::active);
}

void test_group_name_binding() {
    Signed v = added(first(), kB, "bob");
    RosterState s = member_state(kB);
    // Same admin, different group ID.
    Roster other_id = v.roster; other_id.group_id ^= 1;
    EXPECT(offer(s, seal(other_id)) == Outcome::rejected_group);
    // Same group ID, different admin (signed by that admin): not the admin verified in person.
    Roster other_admin{};
    EXPECT(create_first(kGroup, kOtherAdmin, "admin", LocationRule::off, other_admin));
    Signed oa = seal(other_admin, kOtherAdmin);
    Roster oa2{};
    EXPECT(add_member(oa.roster, crypto, kB, "bob", oa2));
    EXPECT(offer(s, seal(oa2, kOtherAdmin)) == Outcome::rejected_signature);
    // Group name is the admin fingerprint plus group ID.
    GroupName a{}, b{};
    EXPECT(group_name(v.roster, crypto, a));
    EXPECT(group_name(oa2, crypto, b));
    EXPECT(a.group_id == b.group_id && a.admin != b.admin);
    // Signed by the pinned admin, but naming a different admin identity as member 0.
    Roster renamed = v.roster;
    renamed.members[0].key = kOtherAdmin;
    EXPECT(offer(s, seal(renamed, kAdmin)) == Outcome::rejected_group);
    EXPECT(offer(s, v) == Outcome::accepted);
}

// Records the exact bytes given to the primitives, to pin the domain labels.
class RecordingCrypto final : public RosterCrypto {
public:
    mutable std::vector<std::uint8_t> verified, digested;
    bool verify(const Signature& s, const std::uint8_t* m, std::size_t n, const PublicKey& k) const override {
        verified.assign(m, m + n);
        return crypto.verify(s, m, n, k);
    }
    bool digest(const std::uint8_t* m, std::size_t n, Digest& out) const override {
        digested.assign(m, m + n);
        return crypto.digest(m, n, out);
    }
    bool fingerprint(const PublicKey& k, Fingerprint& out) const override { return crypto.fingerprint(k, out); }
};

void test_domain_labels_are_bound() {
    Signed v = added(first(), kB, "bob");
    RecordingCrypto rec;
    RosterState s = member_state(kB);
    EXPECT(s.offer(v.bytes.data(), v.bytes.size(), rec) == Outcome::accepted);
    const std::size_t body = v.bytes.size() - kSignatureBytes;
    EXPECT(rec.verified.size() == kSignatureDomain.size() + body);
    EXPECT(std::memcmp(rec.verified.data(), kSignatureDomain.data(), kSignatureDomain.size()) == 0);
    EXPECT(std::memcmp(rec.verified.data() + kSignatureDomain.size(), v.bytes.data(), body) == 0);
    EXPECT(rec.digested.size() == kDigestDomain.size() + v.bytes.size());
    EXPECT(std::memcmp(rec.digested.data(), kDigestDomain.data(), kDigestDomain.size()) == 0);
    EXPECT(std::memcmp(rec.digested.data() + kDigestDomain.size(), v.bytes.data(), v.bytes.size()) == 0);
    EXPECT(kSignatureDomain != kDigestDomain);
}

void test_joiner_first_roster_must_list_it() {
    Signed v2 = added(first(), kB, "bob");
    RosterState c = member_state(kC);
    EXPECT(offer(c, v2) == Outcome::rejected_not_listed);
    EXPECT(!c.has_roster());
    Signed v3 = added(v2, kC, "carol");
    EXPECT(offer(c, v3) == Outcome::accepted);
    EXPECT(c.roster().version == 3);
}

void test_chain_duplicate_stale_and_conflict() {
    Signed v1 = first();
    Signed v2 = added(v1, kB, "bob");
    Signed v3 = added(v2, kC, "carol");
    RosterState s = member_state(kB);
    EXPECT(offer(s, v2) == Outcome::accepted);
    EXPECT(offer(s, v2) == Outcome::duplicate);
    EXPECT(offer(s, v1) == Outcome::stale);
    // Version 3 that does not continue the chain.
    Roster broken = v3.roster; broken.previous[0] ^= 0x55;
    EXPECT(offer(s, seal(broken)) == Outcome::conflict);
    EXPECT(s.state() == State::conflict);
    EXPECT(s.conflict_kind() == ConflictKind::chain_break);
    EXPECT(offer(s, v3) == Outcome::blocked_by_conflict);
    EXPECT(s.roster().version == 2);
    EXPECT(s.keep_current());
    EXPECT(offer(s, v3) == Outcome::accepted);
    EXPECT(s.digest() == v3.digest);
}

void test_same_version_different_roster_is_conflict() {
    Signed v2 = added(first(), kB, "bob");
    Signed v3 = added(v2, kC, "carol");
    Signed v3_other = added(v2, kD, "dave");
    RosterState s = member_state(kB);
    EXPECT(offer(s, v2) == Outcome::accepted);
    EXPECT(offer(s, v3) == Outcome::accepted);
    // An unsigned look-alike cannot trigger the conflict.
    EXPECT(offer(s, seal(v3_other.roster, kOtherAdmin)) == Outcome::rejected_signature);
    EXPECT(s.state() == State::active);
    EXPECT(offer(s, v3_other) == Outcome::conflict);
    EXPECT(s.conflict_kind() == ConflictKind::same_version_different_roster);
    EXPECT(s.roster().members[2].key == kC);
    // The user leaves the group instead of keeping the current roster.
    s.stop_trusting();
    EXPECT(s.state() == State::distrusted);
    EXPECT(offer(s, v3) == Outcome::not_member);
}

void test_gap_accepted_when_history_agrees() {
    Signed v2 = added(first(), kB, "bob");
    Signed v3 = added(v2, kC, "carol");
    Signed v4 = removed(v3, kC);
    Signed v5 = added(v4, kD, "dave");
    Signed v6 = added(v5, kC, "carol");  // re-added: new added-in version
    RosterState b = member_state(kB);
    EXPECT(offer(b, v3) == Outcome::accepted);
    EXPECT(offer(b, v6) == Outcome::accepted);  // missed v4 and v5
    EXPECT(b.roster().version == 6);
    EXPECT(b.roster().member_count == 4);
}

void test_gap_with_forked_history_is_conflict() {
    Signed v2 = added(first(), kB, "bob");
    Signed v3 = added(v2, kC, "carol");
    // A fork from v2 where D was added at version 3 instead of C.
    Signed f3 = added(v2, kD, "dave");
    Signed f4 = added(f3, kE, "erin");
    Signed f5 = added(f4, kF, "frank");
    RosterState b = member_state(kB);
    EXPECT(offer(b, v3) == Outcome::accepted);
    EXPECT(offer(b, f5) == Outcome::conflict);
    EXPECT(b.conflict_kind() == ConflictKind::history_mismatch);
    // Exactly one higher, chained correctly, but rewriting a held member's history.
    RosterState c = member_state(kB);
    EXPECT(offer(c, v3) == Outcome::accepted);
    Roster r{};
    EXPECT(add_member(v3.roster, crypto, kE, "erin", r));
    r.members[2].alias[0] = 'K';  // alias change alone is presentation: still consistent
    Signed ok = seal(r);
    EXPECT(offer(c, ok) == Outcome::accepted);
    RosterState d = member_state(kB);
    EXPECT(offer(d, v3) == Outcome::accepted);
    Roster swapped{};
    EXPECT(add_member(v3.roster, crypto, kE, "erin", swapped));
    swapped.members[2].key = kG;  // C replaced by another identity under the same added-in version
    EXPECT(offer(d, seal(swapped)) == Outcome::conflict);
    EXPECT(d.conflict_kind() == ConflictKind::history_mismatch);
}

void test_removal_of_self_and_leaving() {
    Signed v3 = added(added(first(), kB, "bob"), kC, "carol");
    RosterState c = member_state(kC);
    EXPECT(offer(c, v3) == Outcome::accepted);
    Signed v4 = removed(v3, kC);
    EXPECT(offer(c, v4) == Outcome::accepted_removed_self);
    EXPECT(c.state() == State::left);
    EXPECT(c.roster().version == 4);  // stored first, so pairs can be retired from it
    EXPECT(offer(c, added(v4, kD, "dave")) == Outcome::not_member);
    // The admin can never be removed.
    Roster r{};
    EXPECT(!remove_member(v3.roster, crypto, kAdmin, r));
    EXPECT(!remove_member(v3.roster, crypto, kG, r));
}

void test_location_rule_and_version_limit() {
    Signed v2 = added(first(), kB, "bob");
    RosterState b = member_state(kB);
    EXPECT(offer(b, v2) == Outcome::accepted);
    Roster r{};
    EXPECT(change_location_rule(v2.roster, crypto, LocationRule::required, r));
    EXPECT(offer(b, seal(r)) == Outcome::accepted);
    EXPECT(b.roster().location_rule == LocationRule::required);
    Roster max = v2.roster;
    max.version = 0xFFFFFFFFU;
    const Signed max_signed = seal(max);
    EXPECT(!add_member(max_signed.roster, crypto, kC, "carol", r));
    // A successor is only built from a genuinely signed current roster.
    Roster unsigned_current = v2.roster;
    unsigned_current.signature[0] ^= 1;
    EXPECT(!add_member(unsigned_current, crypto, kC, "carol", r));
}

void test_digest_covers_whole_roster_and_crypto_failure() {
    Signed v2 = added(first(), kB, "bob");
    Roster changed = v2.roster;
    changed.location_rule = LocationRule::preferred;
    Digest d{};
    EXPECT(roster_digest(changed, crypto, d) && d != v2.digest);
    Roster resigned = v2.roster;
    resigned.signature[63] ^= 1;
    EXPECT(roster_digest(resigned, crypto, d) && d != v2.digest);
    EXPECT(digest_prefix(v2.digest)[0] == v2.digest[0] && digest_prefix(v2.digest)[3] == v2.digest[3]);
    TestCrypto failing;
    failing.fail_digest = true;
    RosterState b = member_state(kB);
    EXPECT(b.offer(v2.bytes.data(), v2.bytes.size(), failing) == Outcome::crypto_failure);
    EXPECT(!b.has_roster());
    RosterState none;
    EXPECT(offer(none, v2) == Outcome::not_initialized);
    EXPECT(!b.initialize(kAdmin, kGroup, kB));
}


// ---- added after the independent review of PR #248 ----

Signed rule(const Signed& cur, LocationRule r) {
    Roster next{};
    EXPECT(change_location_rule(cur.roster, crypto, r, next));
    return seal(next);
}

void test_fork_evidence_after_gap_is_remembered() {
    const Signed v2 = added(first(), kB, "bob");
    const Signed good3 = rule(v2, LocationRule::preferred);
    const Signed fork3 = rule(v2, LocationRule::required);
    const Signed fork4 = rule(fork3, LocationRule::off);
    const Signed fork5 = rule(fork4, LocationRule::required);
    // The fork's branch point (version 3) is not visible from fork 5 alone: accepted.
    RosterState b = member_state(kB);
    EXPECT(offer(b, good3) == Outcome::accepted);
    EXPECT(offer(b, fork5) == Outcome::accepted);
    // The delayed roster from the other branch contradicts the version 3 this board held.
    EXPECT(offer(b, fork3) == Outcome::conflict);
    EXPECT(b.conflict_kind() == ConflictKind::known_version_mismatch);
    // An addition fork whose added member is removed again before the offered roster.
    const Signed add3 = added(v2, kC, "carol");
    const Signed alt3 = added(v2, kD, "dave");
    const Signed alt4 = removed(alt3, kD);
    RosterState c = member_state(kB);
    EXPECT(offer(c, add3) == Outcome::accepted);
    EXPECT(offer(c, alt4) == Outcome::conflict);  // exactly one higher, wrong previous digest
    EXPECT(c.conflict_kind() == ConflictKind::chain_break);
    // Across a gap the same fork looks like a legitimate removal of C (the documented
    // limit), but the other branch's version 3 is caught as soon as it is seen.
    const Signed alt5 = rule(alt4, LocationRule::required);
    RosterState c2 = member_state(kB);
    EXPECT(offer(c2, add3) == Outcome::accepted);
    EXPECT(offer(c2, alt5) == Outcome::accepted);
    EXPECT(offer(c2, alt3) == Outcome::conflict);
    EXPECT(c2.conflict_kind() == ConflictKind::known_version_mismatch);
    // (A member whose added-in version contradicts the held roster: see
    // test_gap_with_forked_history_is_conflict.)
    // A stale roster that contradicts a version this board has seen is also a conflict.
    RosterState d = member_state(kB);
    const Signed v4 = rule(good3, LocationRule::off);
    const Signed v5 = rule(v4, LocationRule::preferred);
    EXPECT(offer(d, good3) == Outcome::accepted);
    EXPECT(offer(d, v4) == Outcome::accepted);
    EXPECT(offer(d, v5) == Outcome::accepted);
    EXPECT(offer(d, fork4) == Outcome::conflict);  // older; version 4 known with another digest
    EXPECT(d.conflict_kind() == ConflictKind::known_version_mismatch);
    // An older roster whose own version is unknown here, but whose previous link
    // contradicts a version this board held, is a conflict.
    RosterState g = member_state(kB);
    const Signed v6 = rule(v5, LocationRule::required);
    EXPECT(offer(g, good3) == Outcome::accepted);
    EXPECT(offer(g, v6) == Outcome::accepted);  // knows versions 2, 3, 5 and 6
    EXPECT(offer(g, fork4) == Outcome::conflict);
    EXPECT(g.conflict_kind() == ConflictKind::known_version_mismatch);
    // Control: the legitimate history is still stale, not a conflict.
    RosterState e = member_state(kB);
    EXPECT(offer(e, good3) == Outcome::accepted);
    EXPECT(offer(e, v4) == Outcome::accepted);
    EXPECT(offer(e, good3) == Outcome::stale);
    EXPECT(offer(e, v2) == Outcome::stale);
    EXPECT(e.state() == State::active);
}

void test_dismissed_conflict_replay_is_ignored() {
    const Signed v2 = added(first(), kB, "bob");
    const Signed good3 = rule(v2, LocationRule::preferred);
    const Signed fork3 = rule(v2, LocationRule::required);
    const Signed other3 = rule(v2, LocationRule::off);
    RosterState b = member_state(kB);
    EXPECT(offer(b, good3) == Outcome::accepted);
    EXPECT(offer(b, fork3) == Outcome::conflict);
    EXPECT(b.keep_current());
    EXPECT(offer(b, fork3) == Outcome::resolved_replay);
    EXPECT(b.state() == State::active);
    EXPECT(offer(b, rule(good3, LocationRule::off)) == Outcome::accepted);
    // A distinct conflicting roster is still shown.
    RosterState c = member_state(kB);
    EXPECT(offer(c, good3) == Outcome::accepted);
    EXPECT(offer(c, fork3) == Outcome::conflict);
    EXPECT(c.keep_current());
    EXPECT(offer(c, other3) == Outcome::conflict);
    EXPECT(c.state() == State::conflict);
}

class FingerprintCrypto final : public RosterCrypto {
public:
    bool fail_for_c{false};
    bool c_like_b{false};
    bool verify(const Signature& s, const std::uint8_t* m, std::size_t n, const PublicKey& k) const override {
        return crypto.verify(s, m, n, k);
    }
    bool digest(const std::uint8_t* m, std::size_t n, Digest& out) const override { return crypto.digest(m, n, out); }
    bool fingerprint(const PublicKey& k, Fingerprint& out) const override {
        if (fail_for_c && k == kC) return false;
        return crypto.fingerprint(c_like_b && k == kC ? kB : k, out);
    }
};

void test_member_fingerprints_are_recomputed() {
    const Signed v3 = added(added(first(), kB, "bob"), kC, "carol");
    FingerprintCrypto failing;
    failing.fail_for_c = true;
    RosterState b = member_state(kB);
    EXPECT(b.offer(v3.bytes.data(), v3.bytes.size(), failing) == Outcome::crypto_failure);
    EXPECT(!b.has_roster() && b.state() == State::awaiting_roster);
    FingerprintCrypto same;
    same.c_like_b = true;
    EXPECT(b.offer(v3.bytes.data(), v3.bytes.size(), same) == Outcome::rejected_identity);
    EXPECT(!b.has_roster());
    EXPECT(offer(b, v3) == Outcome::accepted);
    Fingerprint fc{};
    EXPECT(crypto.fingerprint(kC, fc) && b.fingerprints()[2] == fc);
}

void test_group_id_zero_is_reserved() {
    Roster r{};
    EXPECT(!create_first(0, kAdmin, "admin", LocationRule::off, r));
    RosterState s;
    EXPECT(!s.initialize(kAdmin, 0, kAdmin));
    EXPECT(!s.initialize(kAdmin, kGroup, kAdmin, 0));
    Signed v = first();
    Roster z = v.roster;
    z.group_id = 0;
    EXPECT(validate(z) == FormatError::group_id);
    std::vector<std::uint8_t> b = v.bytes;
    for (std::size_t i = 5; i < 13; ++i) b[i] = 0;
    Roster out{};
    EXPECT(decode(b.data(), b.size(), out) == FormatError::group_id);
}

void test_alias_code_points() {
    Roster r{};
    EXPECT(!create_first(kGroup, kAdmin, "A\xC2\x85", LocationRule::off, r));        // C1 NEL
    EXPECT(!create_first(kGroup, kAdmin, "A\xC2\x80", LocationRule::off, r));        // first C1
    EXPECT(!create_first(kGroup, kAdmin, "A\xC2\x9F", LocationRule::off, r));        // last C1
    EXPECT(!create_first(kGroup, kAdmin, "A\x7F", LocationRule::off, r));            // DEL
    EXPECT(create_first(kGroup, kAdmin, "A\xC2\xA0", LocationRule::off, r));         // U+00A0
    EXPECT(create_first(kGroup, kAdmin, "\xF4\x8F\xBF\xBF", LocationRule::off, r));  // U+10FFFF
    EXPECT(!create_first(kGroup, kAdmin, "\xF4\x90\x80\x80", LocationRule::off, r)); // above U+10FFFF
    EXPECT(!create_first(kGroup, kAdmin, "\xE2\x28\xA1", LocationRule::off, r));     // bad continuation
    EXPECT(!create_first(kGroup, kAdmin, "\xF8\x88\x80\x80\x80", LocationRule::off, r));  // 5-byte form
    EXPECT(!create_first(kGroup, kAdmin, "\xE0\x80\xAF", LocationRule::off, r));     // overlong
    EXPECT(!create_first(kGroup, kAdmin, "\xE0\x83\xA9", LocationRule::off, r));     // overlong U+00E9
    EXPECT(!create_first(kGroup, kAdmin, "\xF0\x80\x83\xA9", LocationRule::off, r)); // overlong U+00E9
    EXPECT(create_first(kGroup, kAdmin, "\xC3\xA9", LocationRule::off, r));          // U+00E9
}

void test_encode_writes_nothing_unless_it_fits() {
    const Signed v2 = added(first(), kB, "bob");
    const std::size_t total = v2.bytes.size();
    std::vector<std::uint8_t> out(total + 4, 0xEE);
    EXPECT(encode(v2.roster, out.data(), total - kSignatureBytes) == 0);
    EXPECT(encode(v2.roster, out.data(), total - 1) == 0);
    EXPECT(std::all_of(out.begin(), out.end(), [](std::uint8_t b) { return b == 0xEE; }));
    EXPECT(encode(v2.roster, out.data(), total) == total);
    EXPECT(std::equal(v2.bytes.begin(), v2.bytes.end(), out.begin()));
    EXPECT(out[total] == 0xEE);
}

void test_join_minimum_version_refuses_old_roster() {
    const Signed v2 = added(first(), kB, "bob");
    const Signed v3 = removed(v2, kB);
    const Signed v4 = added(v3, kB, "bob");  // B joins again after its removal
    RosterState b;
    EXPECT(b.initialize(kAdmin, kGroup, kB, 4));
    EXPECT(offer(b, v2) == Outcome::stale);  // authentic and lists B, but older than the join
    EXPECT(!b.has_roster());
    EXPECT(offer(b, v4) == Outcome::accepted);
}

void test_literal_encoding_and_full_size() {
    const Signed v = first();
    const std::vector<std::uint8_t>& b = v.bytes;
    EXPECT(b.size() == kHeaderBytes + kExtensionBytes + kMemberFixedBytes + 5 + kSignatureBytes);
    const std::uint8_t head[] = {'O', 'T', 'G', 'R', 2, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF, 0, 0, 0, 1};
    EXPECT(std::memcmp(b.data(), head, sizeof(head)) == 0);
    EXPECT(std::all_of(b.begin() + 17, b.begin() + 49, [](std::uint8_t x) { return x == 0; }));
    EXPECT(b[49] == 0 && b[50] == 0 && b[51] == 0);  // location rule off, no flags, no name
    EXPECT(b[52] == 1);                              // one member
    const std::uint8_t member[] = {1, 0, 0, 0, 1};   // admin, added in version 1
    EXPECT(std::memcmp(b.data() + 53, member, sizeof(member)) == 0);
    EXPECT(std::equal(kAdmin.begin(), kAdmin.end(), b.begin() + 58));
    EXPECT(b[90] == 5 && std::memcmp(b.data() + 91, "admin", 5) == 0);
    EXPECT(std::equal(v.roster.signature.begin(), v.roster.signature.end(), b.begin() + 96));
    // A 47-byte name and six members, each with a 32-byte alias, on the wire; every
    // shorter prefix refused.
    Roster big{};
    EXPECT(create_first(kGroup, kAdmin, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", LocationRule::off,
                        "Name of the group, forty-seven bytes long. 1234", big));
    Signed cur = seal(big);
    const char* names[] = {"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "cccccccccccccccccccccccccccccccc",
                           "dddddddddddddddddddddddddddddddd", "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee",
                           "ffffffffffffffffffffffffffffffff"};
    const PublicKey keys[] = {kB, kC, kD, kE, kF};
    for (std::size_t i = 0; i < 5; ++i) cur = added(cur, keys[i], names[i]);
    EXPECT(cur.bytes.size() == kMaximumRosterBytes);
    Roster back{};
    EXPECT(decode(cur.bytes.data(), cur.bytes.size(), back) == FormatError::none);
    bool all_refused = true;
    for (std::size_t n = 0; n < cur.bytes.size(); ++n) {
        if (decode(cur.bytes.data(), n, back) == FormatError::none) all_refused = false;
    }
    EXPECT(all_refused);
    // A signature made for another purpose (an existing domain prefix) does not verify.
    Roster other = v.roster;
    const std::string_view possession{"OT-POSSESSION"};
    std::vector<std::uint8_t> in(possession.begin(), possession.end());
    in.resize(possession.size() + kMaximumBodyBytes);
    const std::size_t body = encode_body(other, in.data() + possession.size(), kMaximumBodyBytes);
    in.resize(possession.size() + body);
    TestSigner(kAdmin).sign(in.data(), in.size(), other.signature);
    EXPECT(!verify_signature(other, kAdmin, crypto));
}

// I-158: the group's name rides in the signed roster, every successor keeps it, and
// it is covered by the signature and digest.
void test_group_label() {
    const std::string_view name{"Camp \xF0\x9F\x8C\xB2"};
    Roster r{};
    EXPECT(create_first(kGroup, kAdmin, "admin", LocationRule::off, name, r));
    const Signed one = seal(r);
    EXPECT(one.bytes[51] == 9 && std::memcmp(one.bytes.data() + 52, name.data(), 9) == 0);
    Roster back{};
    EXPECT(decode(one.bytes.data(), one.bytes.size(), back) == FormatError::none);
    EXPECT(back.label_bytes == 9 && std::memcmp(back.label.data(), name.data(), 9) == 0);
    const Signed two = added(one, kB, "bob");
    EXPECT(two.roster.label_bytes == 9 && two.roster.label == one.roster.label);
    // Changing the name changes what the admin signed.
    Roster renamed = one.roster;
    renamed.label[0] = 'D';
    EXPECT(!verify_signature(renamed, kAdmin, crypto));
    // Name rules: at most 47 bytes, display text only. Empty means no name.
    Roster bad{};
    EXPECT(!create_first(kGroup, kAdmin, "admin", LocationRule::off,
                         "Name of the group, forty-eight bytes long. 12345", bad));
    EXPECT(!create_first(kGroup, kAdmin, "admin", LocationRule::off, std::string_view("a\tb"), bad));
    EXPECT(!create_first(kGroup, kAdmin, "admin", LocationRule::off, "\xC3", bad));
    EXPECT(create_first(kGroup, kAdmin, "admin", LocationRule::off, "", bad) && bad.label_bytes == 0);
    // A member board reads the name from the roster it accepts.
    RosterState b = member_state(kB);
    EXPECT(offer(b, two) == Outcome::accepted);
    EXPECT(b.roster().label_bytes == 9);
}

// I-158: rosters written before format 2 still decode, verify and chain; their
// successors are written in format 2 with the same aliases.
void test_format_one_rosters_still_read() {
    Roster r{};
    EXPECT(create_first(kGroup, kAdmin, "admin", LocationRule::preferred, r));
    r.format = kLegacyFormatVersion;
    const Signed old1 = seal(r);
    EXPECT(old1.bytes[4] == 1 && old1.bytes.size() == kHeaderBytes + kMemberFixedBytes + 5 + kSignatureBytes);
    EXPECT(old1.bytes[49] == 1 && old1.bytes[50] == 1);  // rule, then member count (no flags or name)
    Roster back{};
    EXPECT(decode(old1.bytes.data(), old1.bytes.size(), back) == FormatError::none);
    EXPECT(back.format == kLegacyFormatVersion && back.label_bytes == 0);
    std::vector<std::uint8_t> again(kMaximumRosterBytes);
    again.resize(encode(back, again.data(), again.size()));
    EXPECT(again == old1.bytes);  // exact bytes, so its digest is unchanged
    Roster legacy = back;         // format 1 keeps its 16-byte alias limit and has no name
    EXPECT(set_alias_for_test(legacy, "seventeen-bytes!!") && validate(legacy) == FormatError::alias);
    legacy = back;
    legacy.label_bytes = 1;
    legacy.label[0] = 'x';
    EXPECT(validate(legacy) == FormatError::label);

    const Signed next = added(old1, kB, "Robert Bobsworth the Third");  // 26 bytes
    EXPECT(next.roster.format == kFormatVersion && next.bytes[4] == 2);
    EXPECT(next.roster.previous == old1.digest);
    RosterState admin;
    EXPECT(admin.initialize(kAdmin, kGroup, kAdmin));
    EXPECT(offer(admin, old1) == Outcome::accepted);
    EXPECT(offer(admin, next) == Outcome::accepted);
    RosterState b = member_state(kB);
    EXPECT(offer(b, next) == Outcome::accepted);
}

void test_alias_prefix_cuts_whole_characters() {
    EXPECT(alias_prefix("") == 0);
    EXPECT(alias_prefix("Ana") == 3);
    EXPECT(alias_prefix(std::string_view("a\nb")) == 0);  // control character
    EXPECT(alias_prefix("\xC3") == 0);                    // broken UTF-8
    const std::string forty(40, 'x');
    EXPECT(alias_prefix(forty) == kMaximumAliasBytes);
    // 31 ASCII bytes then a two-byte character: the cut drops the whole character.
    std::string cut(31, 'y');
    cut += "\xC3\xAB tail";
    EXPECT(alias_prefix(cut) == 31);
    // Ten four-byte characters (40 bytes): the first eight fit exactly.
    std::string trees;
    for (int i = 0; i < 10; ++i) trees += "\xF0\x9F\x8C\xB2";
    EXPECT(alias_prefix(trees) == 32);
}

// I-158 / D-231: the "group ended" roster is the last version. Members that accept
// it end the group; nothing may follow it.
void test_end_group() {
    Roster named{};
    EXPECT(create_first(kGroup, kAdmin, "admin", LocationRule::off, "Lake", named));
    const Signed v1 = seal(named);
    const Signed v2 = added(v1, kB, "bob");
    Roster last{};
    EXPECT(end_group(v2.roster, crypto, last));
    EXPECT(ended(last) && last.version == 3 && last.member_count == 2 && last.label == v2.roster.label);
    EXPECT(last.previous == v2.digest);
    const Signed v3 = seal(last);
    EXPECT(v3.bytes[50] == kFlagEnded);
    // Nothing is built on an ended roster.
    Roster after{};
    EXPECT(!add_member(v3.roster, crypto, kC, "carol", after));
    EXPECT(!end_group(v3.roster, crypto, after));
    EXPECT(!change_location_rule(v3.roster, crypto, LocationRule::required, after));
    // A version-1 or format-1 roster cannot be an ended one.
    Roster bad = v1.roster;
    bad.flags = kFlagEnded;
    EXPECT(validate(bad) == FormatError::flags);
    bad = v2.roster;
    bad.flags = kFlagEnded;
    bad.format = kLegacyFormatVersion;
    bad.label_bytes = 0;
    EXPECT(validate(bad) == FormatError::flags);
    // A member accepts it once and refuses everything after it.
    RosterState b = member_state(kB);
    EXPECT(offer(b, v2) == Outcome::accepted);
    EXPECT(offer(b, v3) == Outcome::accepted_ended);
    EXPECT(b.state() == State::ended && b.roster().version == 3);
    EXPECT(offer(b, v3) == Outcome::not_member);
    EXPECT(!b.accept_member(kAdmin));
    b.stop_trusting();
    EXPECT(b.state() == State::distrusted);
    // A board that first hears of the group through its ended roster ends it too.
    RosterState late = member_state(kB);
    EXPECT(offer(late, v3) == Outcome::accepted_ended);
    // Only the admin can end it: a forged ended roster is refused.
    Roster forged{};
    EXPECT(end_group(v2.roster, crypto, forged));
    const Signed fake = seal(forged, kC);
    RosterState c = member_state(kB);
    EXPECT(offer(c, v2) == Outcome::accepted);
    EXPECT(offer(c, fake) == Outcome::rejected_signature);
    EXPECT(c.state() == State::active);
}

void test_terminal_states_refuse_newer_rosters() {
    const Signed v2 = added(first(), kB, "bob");
    const Signed v3 = added(v2, kC, "carol");
    RosterState b = member_state(kB);
    EXPECT(offer(b, v2) == Outcome::accepted);
    b.stop_trusting();
    EXPECT(offer(b, v3) == Outcome::not_member);
    RosterState c = member_state(kB);
    EXPECT(offer(c, v2) == Outcome::accepted);
    EXPECT(offer(c, rule(v2, LocationRule::required)) == Outcome::accepted);
    EXPECT(offer(c, rule(v2, LocationRule::preferred)) == Outcome::conflict);
    EXPECT(offer(c, v3) == Outcome::blocked_by_conflict);
}

}  // namespace

int main() {
    test_round_trip_and_size_budget();
    test_strict_decode_rejects_malformed();
    test_structural_rules();
    test_signature_domain_and_authority();
    test_group_name_binding();
    test_domain_labels_are_bound();
    test_joiner_first_roster_must_list_it();
    test_chain_duplicate_stale_and_conflict();
    test_same_version_different_roster_is_conflict();
    test_gap_accepted_when_history_agrees();
    test_gap_with_forked_history_is_conflict();
    test_removal_of_self_and_leaving();
    test_location_rule_and_version_limit();
    test_digest_covers_whole_roster_and_crypto_failure();
    test_fork_evidence_after_gap_is_remembered();
    test_dismissed_conflict_replay_is_ignored();
    test_member_fingerprints_are_recomputed();
    test_group_id_zero_is_reserved();
    test_alias_code_points();
    test_encode_writes_nothing_unless_it_fits();
    test_join_minimum_version_refuses_old_roster();
    test_literal_encoding_and_full_size();
    test_terminal_states_refuse_newer_rosters();
    test_group_label();
    test_format_one_rosters_still_read();
    test_alias_prefix_cuts_whole_characters();
    test_end_group();
    if (failures != 0) {
        std::cerr << failures << " group roster assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS: 27 group roster scenario groups\n";
    return EXIT_SUCCESS;
}
