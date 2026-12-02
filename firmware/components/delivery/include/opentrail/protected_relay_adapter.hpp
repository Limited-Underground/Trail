#pragma once
// Protected-frame relay admission for the MeshTrail Repeater: a HOST CANDIDATE
// for the "future protected-packet adapter" of SINGLE_REPEATER_FORWARDING_V0.md
// (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md). It turns one received relay
// envelope into VerifiedForwardingMetadata for SingleRepeaterForwarder, or a
// refusal. Not wired into any target; the P1-Pro image keeps refusing.
//
// Checks, cheapest first; the signature runs only when every other check passed:
//   1. envelope and inner Packet-v1 public header shape (keyless);
//   2. current group epoch;
//   3. sender and recipient are current roster members;
//   4. not from or to the Repeater itself;
//   5. both members allow relaying;
//   6. the sender's identity signature over the exact bytes and the group.
// The adapter keeps no replay, queue or airtime state: those stay with the
// forwarder, replay coordinator and dispatch controller.
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/relay_envelope.hpp"
#include "opentrail/single_repeater_forwarder.hpp"

namespace opentrail::delivery {

inline constexpr std::size_t kRelayRosterCapacity = 16;

struct RelayRosterMember {
    relay::PublicKey identity_public_key{};
    bool relay_permitted{false};
};

// Caller obligation: built only from the admin-signed group roster after the
// roster code verified its signature and version (identity::roster). The
// adapter re-checks structure, not the admin signature.
struct VerifiedRelayRoster {
    std::uint64_t group{0};
    std::uint32_t epoch{0};
    std::uint32_t roster_version{0};
    std::uint64_t repeater_alias{0};
    std::size_t member_count{0};
    std::array<RelayRosterMember, kRelayRosterCapacity> members{};
};

// Injected signature check (Ed25519 in the candidate design). Must not throw,
// keep pointers or call back into the adapter.
class RelaySignatureVerifier {
public:
    virtual ~RelaySignatureVerifier() = default;
    [[nodiscard]] virtual bool verify(
        const relay::PublicKey& key, radio::ByteView message,
        radio::ByteView signature) noexcept = 0;
};

enum class RelayAdmission : std::uint8_t {
    eligible = 0,
    invalid_argument,
    invalid_roster,
    not_envelope,
    unsupported,
    malformed,
    wrong_epoch,
    unknown_source,
    unknown_destination,
    self_source,
    destination_is_repeater,
    not_permitted,
    signature_invalid,
};

struct RelayAdmissionResult {
    RelayAdmission admission{RelayAdmission::invalid_argument};
    VerifiedForwardingMetadata metadata{};
    radio::ByteView exact_frame{};  // the whole received envelope, unchanged
};

struct ProtectedRelayStatus {
    std::uint32_t eligible{0};
    std::uint32_t shape_refused{0};
    std::uint32_t context_refused{0};
    std::uint32_t membership_refused{0};
    std::uint32_t permission_refused{0};
    std::uint32_t signature_refused{0};
    std::uint32_t signature_checks{0};
};

class ProtectedRelayAdapter {
public:
    ProtectedRelayAdapter(const VerifiedRelayRoster& roster, RelaySignatureVerifier& verifier);

    [[nodiscard]] bool valid() const { return valid_; }
    [[nodiscard]] RelayAdmissionResult admit(radio::ByteView received);
    [[nodiscard]] ProtectedRelayStatus status() const { return status_; }

    [[nodiscard]] static bool valid_roster(const VerifiedRelayRoster& roster);

private:
    [[nodiscard]] const RelayRosterMember* member(std::uint64_t alias) const;

    VerifiedRelayRoster roster_{};
    RelaySignatureVerifier& verifier_;
    bool valid_{false};
    ProtectedRelayStatus status_{};
};

}  // namespace opentrail::delivery
