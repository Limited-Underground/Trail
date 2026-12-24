#pragma once
#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/companion_confirmation_codec.hpp"
#include "opentrail/companion_semantics.hpp"
#include "opentrail/companion_public_profile_codec.hpp"
#include "opentrail/companion_gatt_authorization_adapter.hpp"

namespace opentrail::target::heltec_v4_bench {
// Pure fixed-memory lane used by the real GATT/app handoff. External short
// serialization protects it; no dispatcher or persistence call occurs here.
struct ConfigurationLane {
    bool occupied{false}, executing{false}, indicated{false}, response_ready{false};
    companion::DeviceNameContext context{};
    std::uint16_t connection{0xffff};
    std::uint64_t token{0}, admitted_ms{0};
    std::uint32_t exchange{0};
    std::uint8_t request_kind{0};
    std::size_t bytes{0};
    std::array<std::uint8_t, companion::kConfigurationRecordBytes> record{};
    [[nodiscard]] bool current(const companion::DeviceNameAuthority& authority) const {
        return occupied && authority.phase == companion::DeviceNamePhase::connected &&
            authority.context == context;
    }
    [[nodiscard]] bool expired(std::uint64_t now) const {
        return occupied && (now < admitted_ms || now - admitted_ms >= 5000);
    }
    [[nodiscard]] bool can_execute(const companion::DeviceNameAuthority& authority) const {
        return current(authority) && !executing && !indicated && !response_ready &&
            !expired(authority.now_ms);
    }
    [[nodiscard]] bool matches(std::uint16_t handle, std::uint64_t generation,
        std::uint32_t nonce, std::uint32_t id, std::uint64_t delivery) const {
        return occupied && connection == handle && context.transport_generation == generation &&
            context.session_nonce == nonce && exchange == id && token == delivery;
    }
};

// Only a confirmed first-page indication grants one continuation. The exact
// context includes the transport generation and protected session nonce.
class ConfigurationParametersContinuation {
public:
    void clear() { context_ = {}; exchange_ = 0; admitted_ms_ = 0; }

    [[nodiscard]] bool permits(const companion::ConfigurationFrame& request,
                               const companion::DeviceNameAuthority& authority,
                               std::uint64_t now_ms) const {
        if (authority.phase != companion::DeviceNamePhase::connected) return false;
        const auto first = companion::configuration_parameters_first_exchange(request);
        if (first == 0) return true;
        return context_ == authority.context && exchange_ == first &&
            now_ms >= admitted_ms_ &&
            now_ms - admitted_ms_ < companion::kConfigurationParametersLifetimeMs;
    }

    void complete(const ConfigurationLane& lane,
                  const companion::DeviceNameAuthority& authority,
                  bool confirmed, std::uint64_t now_ms) {
        clear();
        if (!confirmed || !lane.indicated || !lane.current(authority) || lane.expired(now_ms)) return;
        const auto frame = companion::decode_configuration_frame(
            lane.record.data(), lane.bytes, companion::kPublicProfileMinor);
        if (!frame.decoded() || frame.value.kind != companion::kConfigurationParametersResponse ||
            frame.value.payload[5] != 0 || frame.value.session_nonce != lane.context.session_nonce ||
            frame.value.exchange_id != lane.exchange) return;
        context_ = lane.context;
        exchange_ = lane.exchange;
        admitted_ms_ = lane.admitted_ms;
    }

private:
    companion::DeviceNameContext context_{};
    std::uint32_t exchange_{0};
    std::uint64_t admitted_ms_{0};
};

// The selected Command callback's own observations for one decoded request.
struct SelectedCommandGate {
    std::uint8_t selected_minor{0};  // the dispatcher's negotiated minor
    std::uint8_t wire_minor{0};      // the minor this connection carries
    bool location_backend{false};
    bool direct_backend{false};
    bool phone_ready{false};         // ConfigurationPhoneStatus::ready for this link
};

// I-523: what the selected Command callback does with a write before it decodes
// it. `busy`: the link and its session are good, but the command before this one
// is not finished; the write changes nothing and may be sent again on the same
// link (ATT error 0x11). `refused`: this link may not send commands (0x08).
enum class SelectedCommandEntry : std::uint8_t { admit, busy, refused };
[[nodiscard]] inline SelectedCommandEntry selected_command_entry(
    const ConfigurationLane& lane, bool adapter_command_pending,
    const companion::DeviceNameAuthority& authority, bool tokens_left, bool wire_minor_matches) {
    if (authority.phase != companion::DeviceNamePhase::connected || !tokens_left || !wire_minor_matches)
        return SelectedCommandEntry::refused;
    return lane.occupied || adapter_command_pending ? SelectedCommandEntry::busy : SelectedCommandEntry::admit;
}

// Pure kind admission for the real selected Command lane after the frame
// decodes. Every kind the dispatcher serves must be listed here, or the phone
// gets INSUFFICIENT_AUTHOR with no response (I-245).
[[nodiscard]] inline bool selected_command_kind_admissible(
    const companion::ConfigurationFrame& request, const SelectedCommandGate& gate,
    const ConfigurationParametersContinuation& parameters,
    const companion::DeviceNameAuthority& authority, std::uint64_t now_ms) {
    switch (request.kind) {
    case 1: case 2: case 4: case 5: case 6:
        return true;
    case 7:
        return gate.selected_minor == companion::kConfirmationEvaluationMinor;
    case 8:
        return gate.selected_minor == companion::kPublicProfileMinor;
    case companion::kConfigurationParametersRequest:
        return gate.selected_minor == companion::kPublicProfileMinor && gate.phone_ready &&
            parameters.permits(request, authority, now_ms);
    case companion::kConfigurationLocationCommandKind:
        return gate.wire_minor == companion::kPublicProfileMinor && gate.location_backend &&
            gate.phone_ready;
    case companion::kConfigurationGroupCommandKind:
        return gate.wire_minor == companion::kPublicProfileMinor && gate.phone_ready;
    case companion::kConfigurationCompatibilityKind:
        // D-353: the app's step and features, before or after the first snapshot.
        return gate.wire_minor == companion::kPublicProfileMinor;
    case companion::kConfigurationDirectCommandKind:
        // F9 chats (D-230, D-232): same rule as location. The board direct
        // runtime enforces D-232 (no board pair) when a chat begins.
        return gate.wire_minor == companion::kPublicProfileMinor && gate.direct_backend &&
            gate.phone_ready;
    default:
        return false;
    }
}

// I-246: request kinds whose bytes the board wipes from every copy (the
// callback's copy, the lane record and the app task's work copy) once used:
// location requests (0x0a) and chat requests (0x0c, which carry chat text).
[[nodiscard]] constexpr bool configuration_request_wiped(std::uint8_t kind) {
    return kind == companion::kConfigurationLocationCommandKind ||
        kind == companion::kConfigurationDirectCommandKind;
}

// Pure admission predicate for the real selected Command lane. Callers supply
// only observations from the protected adapter and confirmed Snapshot owner.
[[nodiscard]] inline bool selected_enrollment_lane_admissible(
    const ConfigurationLane& lane,
    const companion::DeviceNameAuthority& authority,
    const companion::CompanionGattAdapterStatus& status,
    bool selected, bool phone_ready, bool reset_blocked,
    std::uint32_t exchange_id, std::uint64_t now_ms) {
    return selected && phone_ready && !reset_blocked && lane.occupied &&
        lane.executing && !lane.indicated && !lane.response_ready &&
        !lane.expired(now_ms) && lane.current(authority) &&
        lane.exchange == exchange_id && !status.pending.valid &&
        status.connected && status.secure_bond &&
        status.lifecycle.encrypted &&
        status.lifecycle.authenticated_bond &&
        status.lifecycle.application_authorized &&
        status.lifecycle.normal_session_active &&
        status.transport_generation == lane.context.transport_generation &&
        status.lifecycle.session_nonce == lane.context.session_nonce;
}
// Render-only proof of an acknowledged protected Snapshot for this exact
// authority. It grants no command or radio permission.
class ConfigurationPhoneStatus {
public:
    void clear() { ready_ = false; context_ = {}; }
    void observe(const companion::DeviceNameAuthority& authority) {
        if (authority.phase != companion::DeviceNamePhase::connected ||
            (ready_ && authority.context != context_)) clear();
    }
    void complete(const ConfigurationLane& lane,
                  const companion::DeviceNameAuthority& authority,
                  bool confirmed, std::uint64_t now_ms, std::uint8_t selected_minor = 3) {
        observe(authority);
        if (!confirmed || !lane.indicated || !lane.current(authority) || lane.expired(now_ms)) {
            clear();
            return;
        }
        const auto frame = companion::decode_configuration_frame(
            lane.record.data(), lane.bytes, selected_minor);
        if (!frame.decoded() || frame.value.kind != 0x81 ||
            frame.value.session_nonce != lane.context.session_nonce ||
            frame.value.exchange_id != lane.exchange) return;
        const auto snapshot = companion::decode_companion_status_snapshot(
            {frame.value.payload.data(), frame.value.payload_bytes});
        if (!snapshot.decoded()) return;
        context_ = lane.context;
        ready_ = true;
    }
    [[nodiscard]] bool ready(const companion::DeviceNameAuthority& authority,
                             std::uint64_t generation) const {
        return ready_ && generation != 0 &&
            authority.phase == companion::DeviceNamePhase::connected &&
            authority.context == context_ && context_.transport_generation == generation;
    }
private:
    bool ready_{false};
    companion::DeviceNameContext context_{};
};
} // namespace opentrail::target::heltec_v4_bench
