#pragma once

// D-286 to D-288, D-291 (location build details): sharing stays on until the
// person turns it off. The board keeps each chat's and group's on/off itself
// (across restarts, scope IDs only), sends a position every kShareIntervalMs
// from its own GNSS fix when it has one, else from a fresh phone fix, and
// sends nothing while it has neither.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/v1_location_frame.hpp"

namespace opentrail::location::v1 {

// D-288: one position every 5 minutes while sharing is on.
inline constexpr std::uint64_t kShareIntervalMs = 5ULL * 60 * 1000;
// D-288: the pin timers keep their ratios to the interval (150 s and 240 s at
// 60 s): current until 2.5 intervals old, old until 4, then gone.
inline constexpr std::uint64_t kSharedStalePinMs = kShareIntervalMs * 5 / 2;
inline constexpr std::uint64_t kSharedRemovePinMs = kShareIntervalMs * 4;
static_assert(kSharedStalePinMs == 750000 && kSharedRemovePinMs == 1200000);
// The board's own GNSS fix is used while younger than this (one NMEA fix
// arrives about every second). A phone fix is used below kFreshFixMs.
inline constexpr std::uint32_t kBoardFixFreshMs = 5000;
static_assert(kBoardFixFreshMs < kFreshFixMs);

enum class Source : std::uint8_t { none = 0, board = 1, phone = 2 };

// This board's position as it stands now: where it came from and its age.
struct OwnFix {
    Coordinates position{};
    std::uint32_t age_ms{};
    Source source{Source::none};
};

// What this board says for one chat or group now. sharing: the person's choice
// is on (or today's app lease is current). frame: a position to send, only
// with a fresh fix. A group frame whose roster_version is 0 takes the roster
// the board holds when it goes out.
struct Share {
    bool sharing{false};
    std::optional<Frame> frame;
    Source source{Source::none};
    // I-537: false while the kept choices cannot be read: not sharing then is
    // not yet an off.
    bool known{true};
};

// A fix from the board's GNSS at board monotonic time, already rounded to
// 1e-4 degree. RAM only; never logged.
struct TimedFix {
    Coordinates position{};
    std::uint64_t at_ms{};
};

class BoardFixSource {
public:
    virtual ~BoardFixSource() = default;
    // The newest valid fix, or nothing.
    [[nodiscard]] virtual std::optional<TimedFix> board_fix(std::uint64_t now_ms) = 0;
};

// The person's sharing choices (D-291 item 1): scope IDs only, no position,
// no time, no name. At most 8 chats and 4 groups (the board's own limits).
struct SharingEntry {
    ScopeKind kind{};
    std::uint64_t id{};
    bool operator==(const SharingEntry& other) const { return kind == other.kind && id == other.id; }
};

inline constexpr std::size_t kSharingDirectEntries = 8;
inline constexpr std::size_t kSharingGroupEntries = 4;
inline constexpr std::size_t kSharingEntries = kSharingDirectEntries + kSharingGroupEntries;
// "OTLS", version 1, three zero bytes, then per entry the kind and the
// big-endian scope ID (an empty entry is all zero).
inline constexpr std::size_t kSharingRecordBytes = 8 + kSharingEntries * 9;
static_assert(kSharingRecordBytes == 116);

class SharingChoices {
public:
    [[nodiscard]] bool on(ScopeKind kind, std::uint64_t id) const;
    // false: an invalid scope, or 8 chats or 4 groups already on.
    [[nodiscard]] bool turn_on(ScopeKind kind, std::uint64_t id);
    // true when it was on.
    bool turn_off(ScopeKind kind, std::uint64_t id);
    void clear() { entries_ = {}; }
    [[nodiscard]] const std::array<SharingEntry, kSharingEntries>& entries() const { return entries_; }

    [[nodiscard]] std::size_t encode(std::uint8_t* output, std::size_t capacity) const;
    // All or nothing: a malformed record leaves every choice off and returns false.
    [[nodiscard]] bool decode(const std::uint8_t* input, std::size_t size);

private:
    std::array<SharingEntry, kSharingEntries> entries_{};
};

}  // namespace opentrail::location::v1
