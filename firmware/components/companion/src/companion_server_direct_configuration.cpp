#include "opentrail/companion_server_direct_configuration.hpp"

#include <algorithm>

#include "opentrail/companion_configuration_body.hpp"
#include "opentrail/group_frame.hpp"

namespace opentrail::companion {
namespace {
using Op = ServerDirectOperation;
using Status = ServerDirectStatus;
using Body = configuration_detail::Body;
using configuration_detail::emit;
constexpr std::size_t kHeader = configuration_detail::kGroupHeaderBytes;
constexpr std::array<std::uint8_t, 5> kStart{'O', 'T', 'G', 'C', 1};
constexpr std::uint8_t kMostWaiting = 4;

bool status_known(std::uint8_t s) {
    return s <= static_cast<std::uint8_t>(Status::missing) || s == static_cast<std::uint8_t>(Status::full);
}

bool text_valid(const ServerDirectWords& t) {
    return t.size != 0 && t.size <= t.bytes.size() && delivery::strict_utf8(t.bytes.data(), t.size);
}

bool command_body(ServerDirectCommand& c, Body& b) {
    if (c.operation == Op::read) {
        b.number(c.boot);
        b.number(c.after);
        return b.ok && (c.after == 0 || c.boot != 0);
    }
    b.number(c.group);
    switch (c.operation) {
    case Op::state: break;
    case Op::turn: b.flag(c.on); break;
    case Op::send:
        b.number(c.tag);
        b.name(c.text);
        if (!b.ok || c.tag == 0 || !text_valid(c.text)) return false;
        break;
    case Op::delivery:
        b.number(c.tag);
        b.number(c.number);
        if (c.tag == 0 || c.number == 0) return false;
        break;
    default: return false;
    }
    return b.ok && c.group != 0;
}

bool result_body(ServerDirectResult& r, Body& b) {
    if (r.operation == Op::read) {
        b.number(r.boot);
        b.number(r.serial);
    }
    b.number(r.group);
    if (r.operation == Op::turn) {
        b.flag(r.on);
        return b.ok && r.group != 0;
    }
    b.number(r.tag);
    switch (r.operation) {
    case Op::state: {
        auto flags = static_cast<std::uint8_t>((r.server ? 1 : 0) | (r.on ? 2 : 0) | (r.turned_off ? 4 : 0) |
                                               (r.can_send ? 8 : 0));
        b.number(flags);
        b.number(r.waiting);
        b.number(r.number);
        if (flags > 15 || r.waiting > kMostWaiting) return false;
        r.server = (flags & 1) != 0;
        r.on = (flags & 2) != 0;
        r.turned_off = (flags & 4) != 0;
        r.can_send = (flags & 8) != 0;
        if (r.can_send && (!r.server || !r.on || r.turned_off)) return false;
        break;
    }
    case Op::send:
        b.number(r.number);
        if (r.number == 0) return false;
        break;
    case Op::read:
        b.number(r.number);
        b.number(r.skipped);
        b.name(r.text);
        if (!b.ok || r.boot == 0 || r.serial == 0 || r.number == 0 || !text_valid(r.text)) return false;
        break;
    case Op::delivery:
        b.number(r.number);
        b.choice(r.delivery, ServerDirectDelivery::failed);
        b.choice(r.reason, ServerDirectReason::restarted);
        if (r.number == 0 || (r.delivery == ServerDirectDelivery::failed) != (r.reason != ServerDirectReason::none))
            return false;
        break;
    default: return false;
    }
    return b.ok && r.group != 0 && r.tag != 0;
}
}  // namespace

bool is_server_direct_payload(const std::uint8_t* b, std::size_t size) {
    return b != nullptr && size >= kHeader && std::equal(kStart.begin(), kStart.end(), b) &&
           b[5] >= static_cast<std::uint8_t>(Op::state) && b[5] <= static_cast<std::uint8_t>(Op::delivery);
}

ConfigurationEncodeResult encode_server_direct_command(const ServerDirectCommand& command, std::uint8_t* out,
                                                       std::size_t capacity) {
    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{'O', 'T', 'G', 'C', 1,
        static_cast<std::uint8_t>(command.operation)};
    auto copy = command;
    Body body{nullptr, bytes.data(), bytes.size()};
    if (!command_body(copy, body)) return {ConfigurationCodecError::malformed, 0};
    return emit(bytes, body.at, out, capacity);
}

ConfigurationDecodeResult<ServerDirectCommand> decode_server_direct_command(const std::uint8_t* b, std::size_t size) {
    if (!is_server_direct_payload(b, size) || size > kConfigurationPayloadBytes || b[6] != 0 || b[7] != 0)
        return {ConfigurationCodecError::malformed, {}};
    ServerDirectCommand command{};
    command.operation = static_cast<Op>(b[5]);
    Body body{b, nullptr, size};
    if (!command_body(command, body) || body.at != size) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, command};
}

ConfigurationEncodeResult encode_server_direct_result(const ServerDirectResult& result, std::uint8_t* out,
                                                      std::size_t capacity) {
    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{'O', 'T', 'G', 'C', 1,
        static_cast<std::uint8_t>(result.operation), static_cast<std::uint8_t>(result.status)};
    if (!is_server_direct_payload(bytes.data(), bytes.size()) || !status_known(bytes[6]))
        return {ConfigurationCodecError::malformed, 0};
    auto copy = result;
    Body body{nullptr, bytes.data(), bytes.size()};
    if (result.status == Status::ok && !result_body(copy, body)) return {ConfigurationCodecError::malformed, 0};
    return emit(bytes, body.at, out, capacity);
}

ConfigurationDecodeResult<ServerDirectResult> decode_server_direct_result(const std::uint8_t* b, std::size_t size) {
    if (!is_server_direct_payload(b, size) || size > kConfigurationPayloadBytes || b[7] != 0 || !status_known(b[6]))
        return {ConfigurationCodecError::malformed, {}};
    ServerDirectResult result{};
    result.operation = static_cast<Op>(b[5]);
    result.status = static_cast<Status>(b[6]);
    Body body{b, nullptr, size};
    if ((result.status == Status::ok && !result_body(result, body)) || body.at != size)
        return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, result};
}

bool server_direct_result_matches(const ServerDirectCommand& command, const ServerDirectResult& result) {
    if (result.operation != command.operation) return false;
    if (result.status != Status::ok) return true;
    switch (command.operation) {
    case Op::state: return result.group == command.group;
    case Op::turn: return result.group == command.group && result.on == command.on;
    case Op::send: return result.group == command.group && result.tag == command.tag;
    // A serial compares only with others of the same boot.
    case Op::read: return result.boot != command.boot || result.serial > command.after;
    case Op::delivery:
        return result.group == command.group && result.tag == command.tag && result.number == command.number;
    }
    return false;
}

}  // namespace opentrail::companion
