#pragma once

// Groups nearby and request to join on the board
// (docs/security/GROUPS_NEARBY_V1.md), only in builds with
// OPENTRAIL_GROUPS_NEARBY (off by default, never in V1 production). The logic
// is companion::discovery::GroupNearbyBoard; this file gives it the board:
// identity, random numbers, group owner, blocked list, storage. App task only.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/secure_random.hpp"

namespace opentrail::companion::discovery {
class GroupNearbyBoard;
}

namespace opentrail::target::heltec_v4_bench {

// The largest frame this owner sends.
inline constexpr std::size_t kGroupNearbyFrameBytes = 235;

// Once, before Bluetooth starts.
void attach_group_nearby(security::SecureRandomSource& random);
// The phone commands. `authority` says which phone is connected. Unavailable
// until the board identity can be read.
companion::ConfigurationGroupNearbyBackend& companion_group_nearby_backend(
    companion::DeviceNameAuthoritySource& authority);

// Once per main-loop pass, whatever the radio does.
void group_nearby_tick(std::uint64_t now_ms);
// A received frame; true when it is only for this owner. Ask before people nearby.
bool group_nearby_on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms);
// The next frame to send into an empty queue, and whether that frame is still
// wanted just before it goes on the air.
bool group_nearby_next_frame(std::uint64_t now_ms, std::uint8_t (&out)[kGroupNearbyFrameBytes], std::size_t& size);
bool group_nearby_launch_allowed();
// A roster on this board changed (joined, left, ended, forgotten).
void group_nearby_groups_changed();
// This board's admin removed that member (never for a member's own Leave), so
// a later request from it can say so (D-400).
void group_nearby_removed_by_admin(std::uint64_t group, const std::array<std::uint8_t, 32>& member);
#if OPENTRAIL_GATEWAY
// For the server's join commands; null until the board identity can be read.
companion::discovery::GroupNearbyBoard* group_nearby_board();
#endif

}  // namespace opentrail::target::heltec_v4_bench
