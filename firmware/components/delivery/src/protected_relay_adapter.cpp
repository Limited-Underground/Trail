#include "opentrail/protected_relay_adapter.hpp"

namespace opentrail::delivery {
namespace {

bool nonzero(const relay::PublicKey& key) {
    for (const auto byte : key) {
        if (byte) return true;
    }
    return false;
}

}  // namespace

bool ProtectedRelayAdapter::valid_roster(const VerifiedRelayRoster& roster) {
    if (!roster.group || !roster.epoch || !roster.roster_version || !roster.repeater_alias ||
        roster.member_count < 2 || roster.member_count > kRelayRosterCapacity) {
        return false;
    }
    for (std::size_t i = 0; i < roster.member_count; ++i) {
        const auto& key = roster.members[i].identity_public_key;
        const auto alias = relay::alias_of(key);
        // An alias of zero cannot appear in a valid Packet-v1 header, and the
        // Repeater is never a member whose traffic it relays.
        if (!nonzero(key) || !alias || alias == roster.repeater_alias) return false;
        for (std::size_t j = 0; j < i; ++j) {
            // Aliases must be unique, so one alias selects one key.
            if (relay::alias_of(roster.members[j].identity_public_key) == alias) return false;
        }
    }
    return true;
}

ProtectedRelayAdapter::ProtectedRelayAdapter(const VerifiedRelayRoster& roster,
                                             RelaySignatureVerifier& verifier)
    : roster_(roster), verifier_(verifier), valid_(valid_roster(roster)) {}

const RelayRosterMember* ProtectedRelayAdapter::member(std::uint64_t alias) const {
    for (std::size_t i = 0; i < roster_.member_count; ++i) {
        if (relay::alias_of(roster_.members[i].identity_public_key) == alias) {
            return &roster_.members[i];
        }
    }
    return nullptr;
}

RelayAdmissionResult ProtectedRelayAdapter::admit(radio::ByteView received) {
    RelayAdmissionResult result{};
    if (!valid_) {
        result.admission = RelayAdmission::invalid_roster;
        return result;
    }
    if (!received.data || !received.size) {
        ++status_.shape_refused;
        return result;
    }

    const auto parsed = relay::parse_envelope(received);
    switch (parsed.error) {
    case relay::EnvelopeError::none:
        break;
    case relay::EnvelopeError::not_envelope:
        result.admission = RelayAdmission::not_envelope;
        ++status_.shape_refused;
        return result;
    case relay::EnvelopeError::unsupported_version:
    case relay::EnvelopeError::unsupported_proof:
        result.admission = RelayAdmission::unsupported;
        ++status_.shape_refused;
        return result;
    case relay::EnvelopeError::invalid_argument:
        ++status_.shape_refused;
        return result;
    case relay::EnvelopeError::malformed:
    case relay::EnvelopeError::bounds:
        result.admission = RelayAdmission::malformed;
        ++status_.shape_refused;
        return result;
    }
    const auto& header = parsed.view.header;

    if (header.epoch != roster_.epoch) {
        result.admission = RelayAdmission::wrong_epoch;
        ++status_.context_refused;
        return result;
    }
    if (header.sender_alias == roster_.repeater_alias) {
        result.admission = RelayAdmission::self_source;
        ++status_.context_refused;
        return result;
    }
    if (header.recipient_alias == roster_.repeater_alias) {
        result.admission = RelayAdmission::destination_is_repeater;
        ++status_.context_refused;
        return result;
    }
    const auto* source = member(header.sender_alias);
    if (!source) {
        result.admission = RelayAdmission::unknown_source;
        ++status_.membership_refused;
        return result;
    }
    const auto* destination = member(header.recipient_alias);
    if (!destination) {
        result.admission = RelayAdmission::unknown_destination;
        ++status_.membership_refused;
        return result;
    }
    if (!source->relay_permitted || !destination->relay_permitted) {
        result.admission = RelayAdmission::not_permitted;
        ++status_.permission_refused;
        return result;
    }

    std::array<std::uint8_t, relay::kSigningInputCapacity> input{};
    const auto input_bytes = relay::signing_input(
        roster_.group, parsed.view.signed_part, input.data(), input.size());
    if (!input_bytes) {
        result.admission = RelayAdmission::malformed;
        ++status_.shape_refused;
        return result;
    }
    ++status_.signature_checks;
    if (!verifier_.verify(source->identity_public_key, {input.data(), input_bytes},
                          parsed.view.signature)) {
        result.admission = RelayAdmission::signature_invalid;
        ++status_.signature_refused;
        return result;
    }

    result.admission = RelayAdmission::eligible;
    result.metadata = {
        roster_.group,
        header.sender_alias,
        header.recipient_alias,
        roster_.epoch,
        relay::frame_identity(parsed.view),
        true,
        true,
        true,
    };
    result.exact_frame = received;
    ++status_.eligible;
    return result;
}

}  // namespace opentrail::delivery
