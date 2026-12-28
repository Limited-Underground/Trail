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

// I-562: the places inside one group. The administrator keeps the pair with a
// member it removed, because the removal goes to that member over it. A new
// joiner that finds all five places taken gets one of those. Never freed:
// - a member of the present roster, or a device whose join is committed and
//   whose roster is not stored yet (both in `keep`);
// - anything while the roster is not known (refused).
// `told`: removed members whose boards have taken their removal; they go first.
// One that has not loses its pair: it hears no more from this board, as if the
// administrator were out of range, until its person leaves the group.
struct GroupQrPairPlaceRoom {
    std::uint64_t group{0};
    const identity::roster::PublicKey* keep{nullptr};
    std::size_t keep_count{0};
    const identity::roster::PublicKey* told{nullptr};
    std::size_t told_count{0};
};

[[nodiscard]] inline GroupQrPairKeyError free_pair_place(GroupQrPairKeys& keys, const GroupQrPairPlaceRoom& room,
                                                         std::size_t& dropped) {
    dropped = 0;
    if (room.keep == nullptr || room.keep_count == 0) return GroupQrPairKeyError::refused;
    return keys.free_place(room.group, room.keep, room.keep_count, room.told, room.told_count, dropped);
}

}  // namespace opentrail::persistence
