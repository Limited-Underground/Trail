#include "heltec_group_roster_identity.hpp"

#include "opentrail/group_pair.hpp"

#include <array>
#include <cstring>
#include <sodium/crypto_core_ed25519.h>

#include "opentrail/enrollment_identity_store.hpp"
#include "opentrail/group_member_leave.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
static_assert(group_roster::kPublicKeyBytes == crypto_sign_PUBLICKEYBYTES);
static_assert(group_roster::kSignatureBytes == crypto_sign_BYTES);
static_assert(group_roster::kDigestBytes == crypto_hash_sha256_BYTES);
constexpr auto kInitialBodyBytes = group_roster::kHeaderBytes + group_roster::kExtensionBytes +
    group_roster::kMaximumLabelBytes + group_roster::kMemberFixedBytes + group_roster::kMaximumAliasBytes;

bool valid_key(const group_roster::PublicKey& key) {
    return crypto_core_ed25519_is_valid_point(key.data()) == 1;
}

// Records the exact signing input the QR codec builds for a descriptor. It
// never signs: its placeholder signature is discarded.
class CanonicalDescriptorInput final : public group_roster::RosterSigner {
public:
    explicit CanonicalDescriptorInput(const group_roster::PublicKey& key) : key_(key) {}
    const group_roster::PublicKey& public_key() const override { return key_; }
    bool sign(const std::uint8_t* message, std::size_t size, group_roster::Signature& output) const override {
        if (!message || size == 0 || size > bytes.size()) return false;
        std::memcpy(bytes.data(), message, size);
        this->size = size;
        output.fill(0xa5);
        return true;
    }
    mutable std::array<std::uint8_t, 512> bytes{};
    mutable std::size_t size{0};

private:
    group_roster::PublicKey key_;
};

bool canonical_descriptor_input(const group_roster::qr::Descriptor& descriptor, CanonicalDescriptorInput& input) {
    group_roster::qr::DescriptorBytes unused{};
    return group_roster::qr::issue_descriptor(descriptor, HeltecGroupRosterCrypto{}, input, unused) && input.size != 0;
}
}  // namespace

bool HeltecGroupRosterCrypto::verify(const group_roster::Signature& signature,
                                     const std::uint8_t* message, std::size_t size,
                                     const group_roster::PublicKey& key) const {
    return message && size && valid_key(key) &&
           crypto_core_ed25519_is_valid_point(signature.data()) == 1 &&
           crypto_sign_verify_detached(signature.data(), message, size, key.data()) == 0;
}

bool HeltecGroupRosterCrypto::digest(const std::uint8_t* message, std::size_t size,
                                     group_roster::Digest& output) const {
    group_roster::Digest candidate{};
    if (!message || crypto_hash_sha256(candidate.data(), message, size) != 0) return false;
    output = candidate;
    return true;
}

bool HeltecGroupRosterCrypto::fingerprint(const group_roster::PublicKey& key,
                                          group_roster::Fingerprint& output) const {
    if (!valid_key(key)) return false;
    output = key;
    return true;
}

HeltecGroupRosterSigner::HeltecGroupRosterSigner(Source source) : source_(source) {
    group_roster::PublicKey key{};
    if (source_.read && source_.sign_initial && source_.read(source_.context, key) && valid_key(key)) {
        key_ = key;
        ready_ = true;
    }
}

bool HeltecGroupRosterSigner::sign(const std::uint8_t* message, std::size_t size,
                                   group_roster::Signature& output) const {
    const auto domain = group_roster::kSignatureDomain;
    if (!ready_ || !message || size <= domain.size() || size > domain.size() + kInitialBodyBytes ||
        std::memcmp(message, domain.data(), domain.size()) != 0) return false;
    const auto body_size = size - domain.size();
    std::array<std::uint8_t, kInitialBodyBytes + group_roster::kSignatureBytes> bytes{};
    std::memcpy(bytes.data(), message + domain.size(), body_size);
    group_roster::Roster roster{};
    if (group_roster::decode(bytes.data(), body_size + group_roster::kSignatureBytes, roster) !=
            group_roster::FormatError::none ||
        roster.version != 1 || roster.members[0].key != key_) return false;

    group_roster::Signature candidate{};
    if (!source_.sign_initial(source_.context, roster, candidate) ||
        !HeltecGroupRosterCrypto{}.verify(candidate, message, size, key_)) return false;
    output = candidate;
    return true;
}

HeltecInviteSigner::HeltecInviteSigner(Source source, const group_roster::qr::Descriptor& expected)
    : source_(source), expected_(expected) {
    group_roster::PublicKey key{};
    if (source_.read && source_.sign_descriptor && source_.read(source_.context, key) && valid_key(key) &&
        expected_.admin == key) {
        key_ = key;
        ready_ = true;
    }
}

bool HeltecInviteSigner::sign(const std::uint8_t* message, std::size_t size, group_roster::Signature& output) const {
    if (!ready_ || !message) return false;
    CanonicalDescriptorInput canonical(key_);
    if (!canonical_descriptor_input(expected_, canonical) || size != canonical.size ||
        std::memcmp(message, canonical.bytes.data(), size) != 0) return false;
    group_roster::Signature candidate{};
    if (!source_.sign_descriptor(source_.context, expected_, candidate) ||
        !HeltecGroupRosterCrypto{}.verify(candidate, message, size, key_)) return false;
    output = candidate;
    return true;
}

bool sign_descriptor_with_enrollment_identity(const security_evaluation::EnrollmentIdentityStore& identity,
                                              const group_roster::qr::Descriptor& descriptor,
                                              group_roster::Signature& output) {
    group_roster::PublicKey local{};
    if (!identity.public_key(local) || descriptor.admin != local) return false;
    CanonicalDescriptorInput canonical(local);
    return canonical_descriptor_input(descriptor, canonical) &&
           identity.sign(canonical.bytes.data(), canonical.size, output);
}

bool sign_qr_join_frame_with_enrollment_identity(const security_evaluation::EnrollmentIdentityStore& identity,
                                                 const std::uint8_t* bytes, std::size_t size,
                                                 group_roster::Signature& output) {
    // QR session frames (F8 join) and introduced-pair starts and bindings
    // (I-159): each only as its exact, domain-separated signing input.
    // D-337 (I-425): and a member's leave request (its exact body).
    return (group_roster::qr::frame_signing_input(bytes, size) || group_roster::pair_signing_input(bytes, size) ||
            companion::group_member_wire::leave_signing_input(bytes, size)) &&
           identity.sign(bytes, size, output);
}

bool use_group_join_static_with_enrollment_identity(const security_evaluation::EnrollmentIdentityStore& identity,
                                                    GroupJoinStaticUse use, void* context) {
    return use != nullptr &&
           identity.with_group_join_static([&](const std::array<std::uint8_t, 32>& x25519) {
               return use(context, x25519);
           });
}

namespace {
// The exact canonical signature input of a roster: domain | body.
std::size_t roster_signing_input(const group_roster::Roster& roster, std::uint8_t* out, std::size_t capacity) {
    constexpr auto domain = group_roster::kSignatureDomain;
    if (capacity < domain.size()) return 0;
    std::memcpy(out, domain.data(), domain.size());
    const auto body = group_roster::encode_body(roster, out + domain.size(), capacity - domain.size());
    return body ? domain.size() + body : 0;
}
constexpr std::size_t kRosterInputBytes = group_roster::kSignatureDomain.size() + group_roster::kMaximumBodyBytes;
}  // namespace

bool sign_successor_with_enrollment_identity(const security_evaluation::EnrollmentIdentityStore& identity,
                                             const group_roster::Roster& previous, const group_roster::Roster& next,
                                             group_roster::Signature& output) {
    const HeltecGroupRosterCrypto crypto{};
    group_roster::PublicKey local{};
    if (!identity.public_key(local) || previous.member_count == 0 || previous.members[0].key != local ||
        !group_roster::verify_signature(previous, local, crypto) || next.version != previous.version + 1)
        return false;
    group_roster::Roster expected{};
    if (group_roster::ended(next)) {
        // I-158 / D-231: the "group ended" roster, nothing else changed.
        if (!group_roster::end_group(previous, crypto, expected)) return false;
    } else if (next.member_count == previous.member_count + 1) {
        const auto& added = next.members[next.member_count - 1];
        if (!group_roster::add_member(previous, crypto, added.key,
                {reinterpret_cast<const char*>(added.alias.data()), added.alias_bytes}, expected)) return false;
    } else if (next.member_count + 1 == previous.member_count) {
        // D-337 (I-425, bench 2026-12-21): a member's leave takes exactly that
        // member off (never the admin, member 0); nothing else changes.
        const group_roster::Member* gone = nullptr;
        for (std::size_t i = 1; i < previous.member_count; ++i) {
            if (group_roster::listed(next, previous.members[i].key)) continue;
            if (gone != nullptr) return false;
            gone = &previous.members[i];
        }
        if (gone == nullptr || !group_roster::remove_member(previous, crypto, gone->key, expected)) return false;
    } else if (next.member_count == previous.member_count && previous.member_count > 1) {
        // D-338 (I-427): a listed member let back in: the same members, and
        // nothing else changes.
        if (!group_roster::readmit_member(previous, crypto, previous.members[1].key, expected)) return false;
    } else {
        return false;
    }
    std::array<std::uint8_t, kRosterInputBytes> want{}, have{};
    const auto want_size = roster_signing_input(expected, want.data(), want.size());
    const auto have_size = roster_signing_input(next, have.data(), have.size());
    return want_size != 0 && want_size == have_size && std::memcmp(want.data(), have.data(), want_size) == 0 &&
           identity.sign(have.data(), have_size, output);
}

HeltecSuccessorSigner::HeltecSuccessorSigner(Source source, const group_roster::Roster& previous,
                                             const group_roster::Roster& next)
    : source_(source), previous_(previous), next_(next) {
    group_roster::PublicKey key{};
    if (source_.read && source_.sign_successor && source_.read(source_.context, key) && valid_key(key) &&
        previous_.member_count != 0 && previous_.members[0].key == key) {
        key_ = key;
        ready_ = true;
    }
}

bool HeltecSuccessorSigner::sign(const std::uint8_t* message, std::size_t size, group_roster::Signature& output) const {
    if (!ready_ || !message) return false;
    std::array<std::uint8_t, kRosterInputBytes> expected{};
    const auto expected_size = roster_signing_input(next_, expected.data(), expected.size());
    if (expected_size == 0 || size != expected_size || std::memcmp(message, expected.data(), size) != 0) return false;
    group_roster::Signature candidate{};
    if (!source_.sign_successor(source_.context, previous_, next_, candidate) ||
        !HeltecGroupRosterCrypto{}.verify(candidate, message, size, key_)) return false;
    output = candidate;
    return true;
}

HeltecQrJoinSigner::HeltecQrJoinSigner(Source source) : source_(source) {
    ready_ = source_.read && source_.sign_frame && source_.read(source_.context, key_);
}

bool HeltecQrJoinSigner::sign(const std::uint8_t* bytes, std::size_t size, group_roster::Signature& output) const {
    return ready_ && group_roster::qr::frame_signing_input(bytes, size) &&
           source_.sign_frame(source_.context, bytes, size, output);
}

bool sign_with_enrollment_identity(const security_evaluation::EnrollmentIdentityStore& identity,
                                   const group_roster::Roster& roster, group_roster::Signature& output) {
    if (roster.version != 1 || group_roster::validate(roster) != group_roster::FormatError::none) return false;
    group_roster::PublicKey local{};
    if (!identity.public_key(local) || roster.members[0].key != local) return false;

    constexpr auto domain = group_roster::kSignatureDomain;
    std::array<std::uint8_t, domain.size() + kInitialBodyBytes> bytes{};
    std::memcpy(bytes.data(), domain.data(), domain.size());
    const auto body = group_roster::encode_body(roster, bytes.data() + domain.size(), kInitialBodyBytes);
    return body && identity.sign(bytes.data(), domain.size() + body, output);
}

}  // namespace opentrail::target::heltec_v4_bench
