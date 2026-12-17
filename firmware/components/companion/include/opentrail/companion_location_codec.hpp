#pragma once

#include "opentrail/companion_configuration_codec.hpp"

namespace opentrail::companion {

inline constexpr std::uint8_t kConfigurationLocationCommandKind = 0x0a;
inline constexpr std::uint8_t kConfigurationLocationResultKind = 0x8c;
inline constexpr std::size_t kConfigurationLocationCommandBytes = 112;
inline constexpr std::size_t kConfigurationLocationResultBytes = 28;
inline constexpr std::uint32_t kConfigurationLocationFixLifetimeMs = 15000;
inline constexpr std::uint64_t kConfigurationLocationCommandLifetimeMs = 5000;
static_assert(kConfigurationLocationCommandBytes <= kConfigurationPayloadBytes);

enum class ConfigurationLocationKind : std::uint8_t { group = 1, direct = 2 };
// Body version 1 (operations 1 to 5): today's app, sharing while its 15 s lease
// is renewed. Body version 2 (operations 6 to 10, D-286 to D-288, D-291):
// sharing kept by the board until the person turns it off.
//   share_on   the exact verified scope (as consent); kept across restarts.
//   share_off  names the scope by kind, slot and ID only; always accepted.
//   phone_position  a phone fix for every shared scope, no lease, no scope.
//   state      the flags below for one scope, nothing changed.
//   request    Request location: the exact verified chat scope (chats only,
//              D-291 item 3); asks the other device for a fresh position.
// Any off (share_off, or a version 1 stop or withdraw) ends both kinds.
enum class ConfigurationLocationOperation : std::uint8_t {
    consent = 1, start, renew, stop, withdraw,
    share_on = 6, share_off, phone_position, state, request
};
enum class ConfigurationLocationStatus : std::uint8_t { ok = 1, denied, unavailable };
// Version 2 replies carry these in byte 3 (version 1 keeps it zero).
inline constexpr std::uint8_t kConfigurationLocationSharing = 0x01;   // this board shares the scope
inline constexpr std::uint8_t kConfigurationLocationBoardFix = 0x02;  // its own GNSS has a fresh fix
inline constexpr std::uint8_t kConfigurationLocationPhoneFix = 0x04;  // it holds a phone fix under 15 s
// A chat only: the other person shares with this device (Request location may
// be offered), and a request went in the last 60 s (another is refused).
inline constexpr std::uint8_t kConfigurationLocationPeerShares = 0x08;
inline constexpr std::uint8_t kConfigurationLocationRequestOut = 0x10;
// I-412: a chat only: the other device answered this device's request with
// "no position right now" in the last 60 s, and no position came since.
inline constexpr std::uint8_t kConfigurationLocationPeerNoFix = 0x20;
inline constexpr std::uint8_t kConfigurationLocationFlags = 0x3f;

// Whether a chat or group a kept sharing choice names is still one this board
// may share with. unknown: not known yet (storage not read); the choice stays.
enum class LocationAudienceState : std::uint8_t { unknown, live, gone };

[[nodiscard]] constexpr bool configuration_location_v2(ConfigurationLocationOperation operation) {
    return operation >= ConfigurationLocationOperation::share_on &&
           operation <= ConfigurationLocationOperation::request;
}

struct ConfigurationLocationScope {
    ConfigurationLocationKind kind{};
    std::uint8_t slot{};
    std::uint64_t id{}, generation{};
    std::array<std::uint8_t, 32> admin{}, digest{};

    bool operator==(const ConfigurationLocationScope& other) const {
        return kind == other.kind && slot == other.slot && id == other.id &&
            generation == other.generation && admin == other.admin && digest == other.digest;
    }
};

struct ConfigurationLocationCommand {
    ConfigurationLocationScope scope{};
    ConfigurationLocationOperation operation{};
    std::uint64_t lease{}, sample{};
    std::uint32_t age_ms{};
    std::int32_t latitude_e4{}, longitude_e4{};
};

struct ConfigurationLocationResult {
    ConfigurationLocationOperation operation{};
    ConfigurationLocationStatus status{};
    std::uint64_t id{}, generation{}, lease{};
    std::uint8_t flags{};  // version 2 only
};

// Profile 5 uses the existing authenticated Configuration frame. The body is
// versioned, exact length and big-endian. Group requests pin both roster hashes.
// The reply confirms command/lease state and has no coordinate fields.
// Version 2: the same 112-byte layout with byte 0 = 2. share_off and state may
// carry a zero generation and zero roster hashes; phone_position carries an
// all-zero scope. Its reply has ID 0. Version 2 replies have no lease.
[[nodiscard]] ConfigurationEncodeResult encode_configuration_location_command(
    const ConfigurationLocationCommand&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<ConfigurationLocationCommand> decode_configuration_location_command(
    const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_configuration_location_result(
    const ConfigurationLocationResult&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<ConfigurationLocationResult> decode_configuration_location_result(
    const std::uint8_t*, std::size_t);

}  // namespace opentrail::companion
