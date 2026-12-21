#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/group_qr_pair_keys.hpp"

namespace opentrail::persistence {

// I-424 (bench 2026-12-21, #568 review): what a QR join that finds no room in
// the pair-key places may free. Only a group this board neither holds nor is
// about to hold. Never freed:
// - a group with a roster slot here, in any state (held);
// - the group being joined;
// - a group whose leave still waits (D-340: its keys carry the leave);
// - a group whose join this board committed since it started (fresh): its
//   roster comes over the new pair after the commit, so it has keys and no
//   roster slot yet;
// - the staged join (a record of its own, never part of the places).
// Nothing at all is freed when the held groups or the kept leave cannot be
// read (refused).
struct GroupQrPairKeyRoom {
    bool held_known{false};
    const std::uint64_t* held{nullptr};
    std::size_t held_count{0};
    int leave{0};  // 1: a leave of leave_group is kept; 0: none; -1: unreadable
    std::uint64_t leave_group{0};
    std::uint64_t joining{0};
    const std::uint64_t* fresh{nullptr};
    std::size_t fresh_count{0};
};

inline constexpr std::size_t kGroupQrPairKeyRoomMostKept = 16;

// `dropped` counts the records freed.
[[nodiscard]] inline GroupQrPairKeyError free_pair_key_room(GroupQrPairKeys& keys, const GroupQrPairKeyRoom& room,
                                                            std::size_t& dropped) {
    dropped = 0;
    if ((room.held == nullptr && room.held_count != 0) || (room.fresh == nullptr && room.fresh_count != 0) ||
        room.joining == 0 || room.held_count + room.fresh_count + 2 > kGroupQrPairKeyRoomMostKept)
        return GroupQrPairKeyError::invalid;
    if (!room.held_known || room.leave < 0) return GroupQrPairKeyError::refused;
    std::array<std::uint64_t, kGroupQrPairKeyRoomMostKept> keep{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < room.held_count; ++i) keep[count++] = room.held[i];
    for (std::size_t i = 0; i < room.fresh_count; ++i) keep[count++] = room.fresh[i];
    keep[count++] = room.joining;
    if (room.leave > 0) keep[count++] = room.leave_group;
    return keys.reclaim_unheld(keep.data(), count, dropped);
}

}  // namespace opentrail::persistence
