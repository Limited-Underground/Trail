#include "opentrail/gateway_join_port.hpp"

#include <algorithm>

namespace opentrail::gateway {
namespace {
using Board = companion::discovery::GroupNearbyBoard;
using Operation = companion::GroupNearbyOperation;
using Status = companion::GroupNearbyStatus;

static_assert(kJoinRequests == companion::discovery::kWaitingJoins);
static_assert(kNameBytes == companion::kGroupNearbyNameBytes);
static_assert(std::tuple_size<decltype(JoinRequest::code)>::value == companion::kGroupNearbyCodeBytes);
}  // namespace

Code OwnerJoinPort::discoverable(std::uint64_t group, bool on) {
    if (!board_) return Code::unavailable;
    companion::GroupNearbyCommand command{Operation::discoverable};
    command.group = group;
    command.action = on ? companion::GroupNearbyAction::on : companion::GroupNearbyAction::off;
    switch (board_->serve(command).status) {
    case Status::ok: return Code::ok;
    case Status::missing: return Code::not_found;
    case Status::invalid_name: return Code::refused;  // this group's name cannot be shown nearby
    case Status::refused: return Code::busy;          // an ended group still holds the place
    case Status::unavailable: return Code::unavailable;
    default: return Code::uncertain;
    }
}

Code OwnerJoinPort::requests(std::array<JoinRequest, kJoinRequests>& out, std::size_t& count) {
    count = 0;
    if (!board_) return Code::unavailable;
    companion::GroupNearbyCommand command{Operation::read_request};
    for (std::size_t i = 0; i < out.size(); ++i) {
        command.index = static_cast<std::uint8_t>(i);
        const auto card = board_->serve(command);
        if (card.status != Status::ok) return Code::unavailable;
        if (!card.present) break;
        auto& to = out[count++];
        to = {};
        to.request = card.request;
        to.group = card.group;
        to.name_size = card.name.size;
        std::copy_n(card.name.bytes.begin(), card.name.size, to.name.begin());
        to.code = card.code;
        to.expires_in_s = card.seconds_left;
        to.removed_before = card.removed_before;
    }
    return Code::ok;
}

Code OwnerJoinPort::approve(std::uint64_t request, std::string_view name, std::uint64_t& group) {
    if (!board_) return Code::unavailable;
    companion::GroupNearbyCommand command{Operation::approve};
    if (name.size() > command.name.bytes.size()) return Code::invalid;
    command.request = request;
    command.name.size = static_cast<std::uint8_t>(name.size());
    std::copy(name.begin(), name.end(), command.name.bytes.begin());
    const auto result = board_->serve(command);
    group = result.group;
    switch (result.status) {
    case Status::ok: return Code::ok;
    case Status::missing: return Code::not_found;
    case Status::busy: return Code::busy;
    case Status::full: return Code::full;
    case Status::invalid_name: return Code::invalid;
    case Status::unavailable: return Code::unavailable;
    default: return Code::uncertain;
    }
}

Code OwnerJoinPort::deny(std::uint64_t request, std::uint64_t& group) {
    if (!board_) return Code::unavailable;
    companion::GroupNearbyCommand command{Operation::deny};
    command.request = request;
    const auto result = board_->serve(command);
    group = result.group;
    return result.status == Status::ok ? Code::ok : result.status == Status::missing ? Code::not_found : Code::uncertain;
}

std::optional<bool> OwnerJoinPort::is_discoverable(std::uint64_t group) {
    return board_ ? board_->discoverable_now(group) : std::nullopt;
}

std::uint64_t OwnerJoinPort::waiting(std::size_t index) { return board_ ? board_->waiting_request(index) : 0; }

JoinState OwnerJoinPort::state(std::uint64_t request) {
    switch (board_ ? board_->join_state(request) : Board::JoinState::open) {
    case Board::JoinState::open: return JoinState::open;
    case Board::JoinState::joined: return JoinState::joined;
    case Board::JoinState::denied: return JoinState::denied;
    case Board::JoinState::expired: return JoinState::expired;
    case Board::JoinState::replaced: return JoinState::replaced;
    case Board::JoinState::failed: break;
    }
    return JoinState::failed;
}

bool OwnerJoinPort::invite_lives(const InviteInfo& invite) {
    for (const auto& live : owner_.issued_invites())
        if (live.issued && live.issued->size == invite.size &&
            std::equal(invite.bytes.begin(), invite.bytes.begin() + invite.size, live.issued->bytes.begin()))
            return true;
    return false;
}

}  // namespace opentrail::gateway
