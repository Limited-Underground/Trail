#include "opentrail/gateway_group_port.hpp"

#include <algorithm>

namespace opentrail::gateway {
namespace {
namespace roster = identity::roster;
using Operation = companion::GroupConfigurationOperation;
using Status = companion::GroupConfigurationStatus;
using State = companion::GroupConfigurationRosterState;

static_assert(kGroups == companion::kConfigurationGroupSlots && kMembers == roster::kMaximumMembers);
static_assert(kGroupNameBytes == roster::kMaximumLabelBytes &&
              kGroupNameBytes == companion::kConfigurationInviteLabelBytes);
static_assert(kSendBytes == companion::kConfigurationGroupTextBytes && kNameBytes == roster::kMaximumAliasBytes);
static_assert(kInviteBytes == companion::kConfigurationInviteBytes);
static_assert(static_cast<int>(LocationRule::off) == static_cast<int>(roster::LocationRule::off) &&
              static_cast<int>(LocationRule::optional) == static_cast<int>(roster::LocationRule::preferred) &&
              static_cast<int>(LocationRule::required) == static_cast<int>(roster::LocationRule::required));

// A session of its own; only current() while serving ever returns it.
constexpr companion::DeviceNameContext kServerSession{0x6777, 0x6777, 0x6777, 1, 1, 0x6777, 0x64657631};

Code code_of(Status status) {
    switch (status) {
    case Status::ok: return Code::ok;
    case Status::unavailable: return Code::unavailable;
    case Status::refused: return Code::refused;
    case Status::stale: return Code::busy;  // the roster moved on between two steps, or a text was not taken
    case Status::uncertain: return Code::uncertain;
    case Status::missing: return Code::not_found;
    case Status::records_full: return Code::full;
    }
    return Code::uncertain;
}

bool display_text(std::string_view text) {
    return roster::valid_display_text(reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), kGroupNameBytes);
}

void set_label(companion::GroupConfigurationLabel& label, std::string_view text) {
    label.size = static_cast<std::uint8_t>(text.size());
    std::copy(text.begin(), text.end(), label.bytes.begin());
}
}  // namespace

companion::DeviceNameAuthority ServerAuthority::current() noexcept {
    auto authority = phone_.current();  // its clock, always
    if (serving_) {
        authority.phase = companion::DeviceNamePhase::ready;
        authority.context = kServerSession;
    }
    return authority;
}

companion::GroupConfigurationResult OwnerGroupPort::execute(const companion::GroupConfigurationCommand& command) {
    const ServerAuthority::Serving serving(authority_);
    const auto now = authority_.current();
    return backend_.execute(now.context, command, now.now_ms);
}

companion::GroupConfigurationResult OwnerGroupPort::read_slot(std::uint8_t slot) {
    command_ = {};
    command_.operation = Operation::read_roster;
    command_.read.slot = slot;
    return execute(command_);
}

Code OwnerGroupPort::groups(std::array<std::uint64_t, kGroups>& out, std::size_t& count) {
    count = 0;
    for (std::uint8_t slot = 0; slot < kGroups; ++slot) {
        const auto result = read_slot(slot);
        if (result.status == Status::missing) continue;
        if (result.status != Status::ok) return code_of(result.status);
        out[count++] = result.scope.group_id;
    }
    return Code::ok;
}

Code OwnerGroupPort::find(std::uint64_t group, Found& out) {
    for (std::uint8_t slot = 0; slot < kGroups; ++slot) {
        const auto result = read_slot(slot);
        if (result.status == Status::missing) continue;
        if (result.status != Status::ok) return code_of(result.status);
        if (result.scope.group_id != group) continue;
        out = {result.scope, result.fragment.state};
        return Code::ok;
    }
    return Code::not_found;
}

Code OwnerGroupPort::own_active(std::uint64_t group, Found& out) {
    if (const auto code = find(group, out); code != Code::ok) return code;
    if (!owner_.messaging_owns_group(group)) return Code::not_admin;
    return out.state == State::active ? Code::ok : Code::refused;
}

Code OwnerGroupPort::info(std::uint64_t group, GroupInfo& out) {
    out = {};
    Found found{};
    if (const auto code = find(group, found); code != Code::ok) return code;
    out.group = group;
    if (found.state != State::active && found.state != State::ended) {
        out.state = GroupState::left;
        return Code::ok;
    }
    roster::Digest digest{};
    bool owned = false, ended = false;
    if (!owner_.messaging_roster(group, roster_, digest, owned, ended)) return Code::uncertain;
    out.state = ended ? GroupState::ended : GroupState::active;
    out.admin = owned;
    out.version = roster_.version;
    out.rule = static_cast<LocationRule>(roster_.location_rule);
    out.name_size = roster_.label_bytes;
    std::copy_n(roster_.label.begin(), roster_.label_bytes, out.name.begin());
    out.member_count = roster_.member_count;
    roster::PublicKey local{};
    const bool have_local = links_.local(local);
    for (std::size_t i = 0; i < roster_.member_count; ++i) {
        const auto& from = roster_.members[i];
        auto& to = out.members[i];
        to.key = from.key;
        to.name_size = from.alias_bytes;
        std::copy_n(from.alias.begin(), from.alias_bytes, to.name.begin());
        to.admin = from.role == roster::Role::admin;
        to.self = have_local && from.key == local;
        if (to.self) continue;
        to.connected = links_.connected(group, to.key);
        to.heard_ago_s = links_.heard_ago_s(group, to.key);
        to.signal = links_.signal(to.key);
#if OPENTRAIL_SERVER_DIRECT
        if (out.admin) to.direct = links_.direct(group, to.key);
#endif
    }
    return Code::ok;
}

Code OwnerGroupPort::create(std::string_view name, LocationRule rule, std::uint64_t& group) {
    if (!display_text(name)) return Code::invalid;
    std::array<std::uint64_t, kGroups> held{};
    std::size_t count = 0;
    if (const auto code = groups(held, count); code != Code::ok) return code;
    if (count == kGroups) return Code::full;
    command_ = {};
    command_.operation = Operation::create;
    command_.location_rule = static_cast<std::uint8_t>(rule);
    set_label(command_.label, name);
    const auto result = execute(command_);
    group = result.scope.group_id;
    return code_of(result.status);
}

Code OwnerGroupPort::invite(std::uint64_t group, std::string_view label, InviteInfo& out) {
    out = {};
    if (label.empty()) label = inviter_;
    if (!display_text(label)) return Code::invalid;
    Found found{};
    if (const auto code = own_active(group, found); code != Code::ok) return code;
    roster::Digest digest{};
    bool owned = false, ended = false;
    if (!owner_.messaging_roster(group, roster_, digest, owned, ended)) return Code::uncertain;
    if (roster_.member_count >= kMembers) return Code::full;
    command_ = {};
    command_.operation = Operation::invite;
    command_.scope = found.scope;
    set_label(command_.label, label);
    const auto issued = execute(command_);
    // The lasting reasons to refuse are answered above; what is left passes: a
    // join under way, or a live invite of an older roster.
    if (issued.status == Status::refused) return Code::busy;
    if (issued.status != Status::ok) return code_of(issued.status);
    const std::size_t total = issued.invite.total_bytes;
    if (total == 0 || total > out.bytes.size()) return Code::uncertain;
    while (out.size < total) {
        command_ = {};
        command_.operation = Operation::read_invite;
        command_.invite.invite_id = issued.invite.invite_id;
        command_.invite.offset = static_cast<std::uint16_t>(out.size);
        const auto page = execute(command_);
        if (page.status != Status::ok) return code_of(page.status);
        if (page.invite.size == 0 || page.invite.size > total - out.size) return Code::uncertain;
        std::copy_n(page.invite.bytes.begin(), page.invite.size, out.bytes.begin() + out.size);
        out.size += page.invite.size;
    }
    const auto now = authority_.current().now_ms;
    for (const auto& live : owner_.issued_invites()) {
        std::uint64_t end = 0;
        if (live.issued && live.issued->size == out.size &&
            std::equal(out.bytes.begin(), out.bytes.begin() + out.size, live.issued->bytes.begin()) &&
            live.timing.deadline(end) && end > now) {
            out.expires_in_s = static_cast<std::uint32_t>((end - now) / 1000);
            return Code::ok;
        }
    }
    return Code::busy;  // it ended just now
}

Code OwnerGroupPort::remove(std::uint64_t group, const MemberKey& member) {
    Found found{};
    if (const auto code = own_active(group, found); code != Code::ok) return code;
    roster::PublicKey local{};
    if (!links_.local(local)) return Code::unavailable;
    if (member == local) return Code::refused;
    // The admin's side of a member's Leave (D-337), without the member asking.
    using Step = companion::ConfigurationGroupOwner::RemoveStep;
    if (owner_.messaging_remove_member(group, member)) {
#if OPENTRAIL_GROUPS_NEARBY
        // Not for someone already off the roster: they may have left themselves.
        if (owner_.last_remove_step() == Step::removed) links_.removed_by_admin(group, member);
#endif
        return Code::ok;
    }
    switch (owner_.last_remove_step()) {
    case Step::no_signer:
    case Step::not_signed: return Code::unavailable;
    case Step::not_admin: return Code::not_admin;
    case Step::not_active: return Code::refused;
    default: return Code::uncertain;
    }
}

Code OwnerGroupPort::send(std::uint64_t group, std::string_view text, DeliveryInfo& out) {
    out = {};
    Found found{};
    if (const auto code = own_active(group, found); code != Code::ok) return code;
    command_ = {};
    command_.operation = Operation::send_group_text;
    command_.text.group_id = group;
    command_.text.size = static_cast<std::uint8_t>(text.size());
    std::copy(text.begin(), text.end(), command_.text.bytes.begin());
    const auto result = execute(command_);
    // Held by the owner, not yet seen by the messenger: a moment after Create.
    if (result.status == Status::missing) return Code::busy;
    const auto& d = result.delivery;
    out = {d.number, d.total, 0, 0, d.no_pair};
    return code_of(result.status);
}

Code OwnerGroupPort::delivery(std::uint64_t group, std::uint32_t number, DeliveryInfo& out) {
    out = {};
    Found found{};
    if (const auto code = find(group, found); code != Code::ok) return code;
    if (number == 0) {
        if (!owner_.messaging_owns_group(group)) return Code::not_admin;
        if (found.state != State::ended) return Code::refused;
    }
    command_ = {};
    command_.operation = Operation::group_delivery;
    command_.text.group_id = group;
    command_.text.number = number;
    const auto result = execute(command_);
    const auto& d = result.delivery;
    out = {number, d.total, d.delivered, d.failed, d.no_pair};
    return code_of(result.status);
}

Code OwnerGroupPort::end(std::uint64_t group) {
    Found found{};
    const auto code = own_active(group, found);
    if (code == Code::refused && found.state == State::ended) return Code::ok;
    if (code != Code::ok) return code;
    command_ = {};
    command_.operation = Operation::end_group;
    command_.scope = found.scope;
    return code_of(execute(command_).status);
}

Code OwnerGroupPort::forget(std::uint64_t group) {
    Found found{};
    if (const auto code = find(group, found); code != Code::ok) return code;
    if (found.state == State::active) return Code::refused;
#if OPENTRAIL_SERVER_DIRECT
    if (const auto code = links_.may_forget(group); code != Code::ok) return code;
#endif
    command_ = {};
    command_.operation = Operation::forget_group;
    command_.scope = found.scope;
    return code_of(execute(command_).status);
}

}  // namespace opentrail::gateway
