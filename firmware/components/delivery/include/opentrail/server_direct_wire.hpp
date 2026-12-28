#pragma once

// Direct messages between a server's board and one member: the three content
// kinds inside the pair's protected frames (SERVER_DIRECT_MESSAGES_V1.md, "How
// the boards know"). The kind is the first byte; integers are big-endian.
//   11 notice  administrator to member: version, flags, chat tag (4)
//   12 answer  member to administrator: version, state, flags, chat tag (4)
//   13 text    both: version, chat tag (4), number (4), size, 1 to 80 bytes
// (14 is kept free for the request between two members, D-376.)
// Anything else is refused: another version, an unknown flag or state, a
// length that does not fit exactly, a tag or number of 0, text that is not
// UTF-8. A new flag needs a new version.

#include <cstddef>
#include <cstdint>

#include "opentrail/group_frame.hpp"

namespace opentrail::delivery::server_direct {

inline constexpr std::uint8_t kNotice = 11;
inline constexpr std::uint8_t kAnswer = 12;
inline constexpr std::uint8_t kText = 13;
inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::size_t kTextBytes = kGroupBodyMaxBytes;
inline constexpr std::size_t kNoticePlaintext = 1 + 1 + 1 + 4;
inline constexpr std::size_t kAnswerPlaintext = 1 + 1 + 1 + 1 + 4;
inline constexpr std::size_t kTextHeader = 1 + 1 + 4 + 4 + 1;
inline constexpr std::size_t kMostPlaintext = kTextHeader + kTextBytes;
static_assert(kTextBytes == 80 && kNoticePlaintext == 7 && kAnswerPlaintext == 8 && kMostPlaintext == 91);

struct Notice {
    bool server{false};   // this administrator is a server
    bool on{false};       // private texts are on
    bool no_room{false};  // no room for this member's texts now
    std::uint32_t tag{0};
};

enum class AnswerState : std::uint8_t { unknown = 0, ready = 1, off = 2, app_cannot = 3, no_room = 4 };
struct Answer {
    AnswerState state{AnswerState::unknown};
    bool new_record{false};
    std::uint32_t tag{0};  // 0 only with new_record: the record is damaged
    bool misfit{false};    // a text did not fit this tag: nothing more is taken under it
};

struct Text {
    std::uint32_t tag{0};
    std::uint32_t number{0};
    const std::uint8_t* text{nullptr};  // into the plaintext it was decoded from
    std::size_t size{0};
};

// The size written, or 0 when the value cannot be sent or `capacity` is short.
[[nodiscard]] std::size_t encode(const Notice& notice, std::uint8_t* out, std::size_t capacity);
[[nodiscard]] std::size_t encode(const Answer& answer, std::uint8_t* out, std::size_t capacity);
[[nodiscard]] std::size_t encode(const Text& text, std::uint8_t* out, std::size_t capacity);
[[nodiscard]] bool decode(const std::uint8_t* plain, std::size_t size, Notice& out);
[[nodiscard]] bool decode(const std::uint8_t* plain, std::size_t size, Answer& out);
[[nodiscard]] bool decode(const std::uint8_t* plain, std::size_t size, Text& out);

}  // namespace opentrail::delivery::server_direct
