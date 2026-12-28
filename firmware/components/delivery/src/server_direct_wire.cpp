#include "opentrail/server_direct_wire.hpp"

#include <algorithm>

namespace opentrail::delivery::server_direct {
namespace {

constexpr std::uint8_t kServerBit = 1, kOnBit = 2, kNoRoomBit = 4;
constexpr std::uint8_t kNewRecordBit = 1, kMisfitBit = 2;

void put32(std::uint8_t* out, std::uint32_t value) {
    for (int i = 3; i >= 0; --i) {
        out[i] = static_cast<std::uint8_t>(value);
        value >>= 8U;
    }
}
std::uint32_t get32(const std::uint8_t* in) {
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) value = (value << 8U) | in[i];
    return value;
}

bool sendable(const Answer& a) {
    return a.state >= AnswerState::ready && a.state <= AnswerState::no_room && (a.tag != 0 || (a.new_record && !a.misfit));
}
bool sendable(const Text& t) {
    return t.tag != 0 && t.number != 0 && t.text != nullptr && t.size >= 1 && t.size <= kTextBytes &&
           strict_utf8(t.text, t.size);
}

}  // namespace

std::size_t encode(const Notice& notice, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr || capacity < kNoticePlaintext || notice.tag == 0) return 0;
    out[0] = kNotice;
    out[1] = kVersion;
    out[2] = static_cast<std::uint8_t>((notice.server ? kServerBit : 0) | (notice.on ? kOnBit : 0) |
                                       (notice.no_room ? kNoRoomBit : 0));
    put32(out + 3, notice.tag);
    return kNoticePlaintext;
}

std::size_t encode(const Answer& answer, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr || capacity < kAnswerPlaintext || !sendable(answer)) return 0;
    out[0] = kAnswer;
    out[1] = kVersion;
    out[2] = static_cast<std::uint8_t>(answer.state);
    out[3] = static_cast<std::uint8_t>((answer.new_record ? kNewRecordBit : 0) | (answer.misfit ? kMisfitBit : 0));
    put32(out + 4, answer.tag);
    return kAnswerPlaintext;
}

std::size_t encode(const Text& text, std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr || !sendable(text) || capacity < kTextHeader + text.size) return 0;
    out[0] = kText;
    out[1] = kVersion;
    put32(out + 2, text.tag);
    put32(out + 6, text.number);
    out[10] = static_cast<std::uint8_t>(text.size);
    std::copy_n(text.text, text.size, out + kTextHeader);
    return kTextHeader + text.size;
}

bool decode(const std::uint8_t* plain, std::size_t size, Notice& out) {
    out = {};
    if (plain == nullptr || size != kNoticePlaintext || plain[0] != kNotice || plain[1] != kVersion ||
        (plain[2] & ~(kServerBit | kOnBit | kNoRoomBit)) != 0 || get32(plain + 3) == 0)
        return false;
    out = {(plain[2] & kServerBit) != 0, (plain[2] & kOnBit) != 0, (plain[2] & kNoRoomBit) != 0, get32(plain + 3)};
    return true;
}

bool decode(const std::uint8_t* plain, std::size_t size, Answer& out) {
    out = {};
    if (plain == nullptr || size != kAnswerPlaintext || plain[0] != kAnswer || plain[1] != kVersion ||
        (plain[3] & ~(kNewRecordBit | kMisfitBit)) != 0)
        return false;
    const Answer read{static_cast<AnswerState>(plain[2]), (plain[3] & kNewRecordBit) != 0, get32(plain + 4),
                      (plain[3] & kMisfitBit) != 0};
    if (!sendable(read)) return false;
    out = read;
    return true;
}

bool decode(const std::uint8_t* plain, std::size_t size, Text& out) {
    out = {};
    if (plain == nullptr || size <= kTextHeader || size > kMostPlaintext || plain[0] != kText || plain[1] != kVersion ||
        plain[10] != size - kTextHeader)
        return false;
    const Text read{get32(plain + 2), get32(plain + 6), plain + kTextHeader, plain[10]};
    if (!sendable(read)) return false;
    out = read;
    return true;
}

}  // namespace opentrail::delivery::server_direct
