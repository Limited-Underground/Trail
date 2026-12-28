#include "opentrail/companion_group_nearby_configuration.hpp"

#include <algorithm>

#include "opentrail/companion_configuration_body.hpp"

namespace opentrail::companion {
namespace {
using Op = GroupNearbyOperation;
using Status = GroupNearbyStatus;
using Body = configuration_detail::Body;
using configuration_detail::emit;
constexpr std::size_t kHeader = configuration_detail::kGroupHeaderBytes;
constexpr std::array<std::uint8_t, 5> kStart{'O', 'T', 'G', 'C', 1};

template <class T, std::size_t N>
bool zero(const std::array<T, N>& v) {
    return std::all_of(v.begin(), v.end(), [](T b) { return b == T{}; });
}

bool command_body(GroupNearbyCommand& c, Body& b) {
    switch (c.operation) {
    case Op::discoverable: b.number(c.group); b.choice(c.action, GroupNearbyAction::read); return b.ok && c.group != 0;
    case Op::search: b.choice(c.action, GroupNearbyAction::on); return b.ok;
    case Op::read_found: case Op::read_request: b.number(c.index); return b.ok;
    case Op::ask: b.bytes(c.token); return b.ok && !zero(c.token);
    case Op::ask_status: case Op::cancel_ask: return true;
    case Op::approve: b.number(c.request); b.name(c.name); return b.ok && c.request != 0;
    case Op::deny: b.number(c.request); return b.ok && c.request != 0;
    }
    return false;
}

bool code_valid(const std::array<char, kGroupNearbyCodeBytes>& code) {
    return std::all_of(code.begin(), code.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'); });
}

bool result_body(GroupNearbyResult& r, Body& b) {
    switch (r.operation) {
    case Op::discoverable:
        b.number(r.group); b.flag(r.on); b.choice(r.shown, GroupNearbyShown::group_full);
        return b.ok && r.group != 0 && (r.on || r.shown == GroupNearbyShown::no);
    case Op::search: b.flag(r.searching); return b.ok;
    case Op::read_found:
        b.number(r.index); b.number(r.count); b.flag(r.searching); b.flag(r.present);
        if (!b.ok || r.present != (r.index < r.count)) return false;
        if (!r.present) return true;
        b.bytes(r.token); b.number(r.rule); b.name(r.name);
        return b.ok && r.rule <= 2 && r.name.size != 0;
    case Op::ask: b.bytes(r.token); return b.ok;
    case Op::ask_status:
        b.choice(r.ask, GroupAskState::no_place); b.number(r.rule); b.bytes(r.code); b.bytes(r.token);
        b.number(r.seconds_left); b.number(r.group); b.bytes(r.admin);
        return b.ok && r.rule <= 2 && (r.ask == GroupAskState::code_ready ? code_valid(r.code) : zero(r.code)) &&
               (r.ask == GroupAskState::joining) == (r.group != 0) && (r.group != 0) == !zero(r.admin);
    case Op::cancel_ask: return true;
    case Op::read_request: {
        b.number(r.index); b.number(r.count); b.flag(r.present);
        std::uint8_t flags = static_cast<std::uint8_t>((r.removed_before ? 1 : 0) | (r.already_member ? 2 : 0));
        b.number(flags);
        if (!b.ok || flags > 3 || r.present != (r.index < r.count) || (!r.present && flags != 0)) return false;
        r.removed_before = (flags & 1) != 0;
        r.already_member = (flags & 2) != 0;
        if (!r.present) return true;
        b.number(r.request); b.number(r.group); b.bytes(r.code); b.number(r.seconds_left); b.name(r.name);
        return b.ok && r.request != 0 && r.group != 0 && code_valid(r.code) && r.name.size != 0;
    }
    case Op::approve: case Op::deny:
        b.number(r.request); b.number(r.group);
        return b.ok && r.request != 0 && r.group != 0;
    }
    return false;
}
}  // namespace

bool is_group_nearby_payload(const std::uint8_t* b, std::size_t size) {
    return b != nullptr && size >= kHeader && std::equal(kStart.begin(), kStart.end(), b) &&
           b[5] >= static_cast<std::uint8_t>(Op::discoverable) && b[5] <= static_cast<std::uint8_t>(Op::deny);
}

ConfigurationEncodeResult encode_group_nearby_command(const GroupNearbyCommand& command, std::uint8_t* out,
                                                      std::size_t capacity) {
    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{'O', 'T', 'G', 'C', 1,
        static_cast<std::uint8_t>(command.operation)};
    auto copy = command;
    Body body{nullptr, bytes.data(), bytes.size()};
    if (!command_body(copy, body)) return {ConfigurationCodecError::malformed, 0};
    return emit(bytes, body.at, out, capacity);
}

ConfigurationDecodeResult<GroupNearbyCommand> decode_group_nearby_command(const std::uint8_t* b, std::size_t size) {
    if (!is_group_nearby_payload(b, size) || size > kConfigurationPayloadBytes || b[6] != 0 || b[7] != 0)
        return {ConfigurationCodecError::malformed, {}};
    GroupNearbyCommand command{};
    command.operation = static_cast<Op>(b[5]);
    Body body{b, nullptr, size};
    if (!command_body(command, body) || body.at != size) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, command};
}

ConfigurationEncodeResult encode_group_nearby_result(const GroupNearbyResult& result, std::uint8_t* out,
                                                     std::size_t capacity) {
    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{'O', 'T', 'G', 'C', 1,
        static_cast<std::uint8_t>(result.operation), static_cast<std::uint8_t>(result.status)};
    if (!is_group_nearby_payload(bytes.data(), bytes.size()) || result.status > Status::invalid_name)
        return {ConfigurationCodecError::malformed, 0};
    auto copy = result;
    Body body{nullptr, bytes.data(), bytes.size()};
    if (result.status == Status::ok && !result_body(copy, body)) return {ConfigurationCodecError::malformed, 0};
    return emit(bytes, body.at, out, capacity);
}

ConfigurationDecodeResult<GroupNearbyResult> decode_group_nearby_result(const std::uint8_t* b, std::size_t size) {
    if (!is_group_nearby_payload(b, size) || size > kConfigurationPayloadBytes || b[7] != 0 ||
        b[6] > static_cast<std::uint8_t>(Status::invalid_name)) return {ConfigurationCodecError::malformed, {}};
    GroupNearbyResult result{};
    result.operation = static_cast<Op>(b[5]);
    result.status = static_cast<Status>(b[6]);
    Body body{b, nullptr, size};
    if ((result.status == Status::ok && !result_body(result, body)) || body.at != size)
        return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, result};
}

bool group_nearby_result_matches(const GroupNearbyCommand& command, const GroupNearbyResult& result) {
    if (result.operation != command.operation) return false;
    if (result.status != Status::ok) return true;
    switch (command.operation) {
    case Op::discoverable: return result.group == command.group;
    case Op::read_found: case Op::read_request: return result.index == command.index;
    case Op::ask: return result.token == command.token;
    case Op::approve: case Op::deny: return result.request == command.request;
    default: return true;
    }
}

}  // namespace opentrail::companion
