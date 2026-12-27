#include "opentrail/companion_direct_owner.hpp"

#include <algorithm>

namespace opentrail::companion {
namespace {

using Op = DirectConfigurationOperation;
using Status = DirectConfigurationStatus;
using State = DirectConfigurationState;

static_assert(static_cast<int>(DirectResult::ok) == static_cast<int>(Status::ok) &&
              static_cast<int>(DirectResult::busy) == static_cast<int>(Status::busy) &&
              static_cast<int>(DirectResult::refused) == static_cast<int>(Status::refused) &&
              static_cast<int>(DirectResult::blocked) == static_cast<int>(Status::blocked) &&
              static_cast<int>(DirectResult::full) == static_cast<int>(Status::full) &&
              static_cast<int>(DirectResult::expired) == static_cast<int>(Status::expired) &&
              static_cast<int>(DirectResult::stale) == static_cast<int>(Status::stale) &&
              static_cast<int>(DirectResult::unavailable) == static_cast<int>(Status::unavailable) &&
              static_cast<int>(DirectResult::declined) == static_cast<int>(Status::declined),
              "OTDC status order follows DirectResult");
static_assert(static_cast<int>(DirectResult::try_later) == static_cast<int>(Status::try_later));
static_assert(DirectConversationOwner::kConversations == kDirectConfigurationConversations &&
              DirectConversationOwner::kBlocked == kDirectConfigurationBlocked);

Status status(DirectResult result) { return static_cast<Status>(result); }

DirectBinding to_owner(const DirectConfigurationBinding& binding) { return {binding.peer, binding.scope}; }
DirectConfigurationBinding to_wire(const DirectBinding& binding) { return {binding.peer, binding.scope}; }

// The command must still belong to the live protected attachment that admitted it.
bool current(const DeviceNameAuthority& authority, const DeviceNameContext& context, std::uint64_t admitted_ms) {
    return context.session_nonce != 0 && authority.context == context &&
           authority.now_ms >= admitted_ms &&
           authority.now_ms - admitted_ms < DeviceNameOwner::admission_lifetime_ms &&
           (authority.phase == DeviceNamePhase::connected || authority.phase == DeviceNamePhase::ready);
}

}  // namespace

DirectConfigurationResult ConfigurationDirectOwner::execute(
    const DeviceNameContext& context, const DirectConfigurationCommand& command,
    std::uint64_t admitted_ms) noexcept {
    DirectConfigurationResult result{command.operation, Status::refused};
    auto authority = authority_.current();
    if (!current(authority, context, admitted_ms)) return result;
    // D-271: approval slots belong to the board, not to the chat catalog.
    if (command.operation == Op::approval || command.operation == Op::approve ||
        command.operation == Op::reject) return approval(authority, command);
    // D-271 checkpoint 2: people nearby belong to the board's discovery owner.
    // D-296: so does starting a chat again with a contact.
    if ((static_cast<std::uint8_t>(command.operation) >= static_cast<std::uint8_t>(Op::search) &&
         static_cast<std::uint8_t>(command.operation) <= static_cast<std::uint8_t>(Op::start)) ||
        command.operation == Op::again) {
        if (discovery_ == nullptr) {
            result.status = Status::unavailable;
            return result;
        }
        return discovery_->discovery(command, authority.now_ms);
    }
    if (!owner_.load()) {
        result.status = Status::unavailable;
        return result;
    }
    // A ready protected attachment is also a connected one for the pending
    // invitation request, which binds the same context and handle.
    authority.phase = DeviceNamePhase::connected;
    result = run(authority, command);
    // I-539: an app without the feature bit keeps the statuses it knows.
    if (!app_has(Feature::chat_code_proof)) {
        if (result.status == Status::wrong_code || result.status == Status::other_needs_update)
            result.status = Status::refused;
        else if (result.status == Status::try_later)
            result.status = Status::busy;
    } else if (result.status == Status::other_needs_update && command.operation != Op::review) {
        result.status = Status::expired;  // the time of an accept or finish ran out
    }
    return result;
}

DirectResult ConfigurationDirectOwner::reviewed_exactly(const DeviceNameAuthority& authority,
                                                        const DirectConfigurationBinding& named) {
    DirectBinding reviewed{};
    const auto checked = owner_.review(authority, reviewed);
    if (checked != DirectResult::ok) return checked;
    return reviewed == to_owner(named) ? DirectResult::ok : DirectResult::stale;
}

DirectConfigurationResult ConfigurationDirectOwner::approval(const DeviceNameAuthority& authority,
                                                             const DirectConfigurationCommand& command) {
    DirectConfigurationResult result{command.operation, Status::unavailable};
    if (approvals_ == nullptr) return result;
    const ApprovalOwner who{authority.context.owner, authority.context.owner_generation};
    if (!who.valid()) return result;
    const auto now = authority.now_ms;
    if (command.operation == Op::approval) {
        const auto view = approvals_->pending(who, now);
        if (!view) {
            result.status = Status::busy;
            return result;
        }
        result.status = Status::ok;
        result.approval = {view->attempt, static_cast<std::uint8_t>(view->kind), view->remaining_ms,
                           view->local, view->peer, view->value};
        return result;
    }
    ApprovalAnswer answer{ApprovalAnswer::stale};
    if (command.operation == Op::approve) {
        if (!valid_approval_kind(command.approval.kind)) {
            result.status = Status::refused;
            return result;
        }
        answer = approvals_->approve(who, {command.approval.attempt,
            static_cast<ApprovalKind>(command.approval.kind), command.approval.peer, command.approval.value}, now);
    } else {
        answer = approvals_->reject(who, command.approval.attempt, now);
    }
    switch (answer) {
    case ApprovalAnswer::approved: case ApprovalAnswer::rejected: result.status = Status::ok; break;
    case ApprovalAnswer::stale: result.status = Status::stale; break;
    case ApprovalAnswer::refused: result.status = Status::refused; break;
    case ApprovalAnswer::expired: result.status = Status::expired; break;
    }
    return result;
}

DirectConfigurationResult ConfigurationDirectOwner::run(const DeviceNameAuthority& authority,
                                                        const DirectConfigurationCommand& command) {
    DirectConfigurationResult result{command.operation, Status::refused};
    switch (command.operation) {
    case Op::begin: {
        // Roles 1 start, 2 join; 3 and 4 the same for a people-nearby start
        // (D-271), refused unless that start is waiting now.
        const bool people = command.role == 3 || command.role == 4;
        const auto wire = people ? command.role - 2 : command.role;
        const auto role = wire == 1 ? CompanionEnrollmentRole::initiator
                        : wire == 2 ? CompanionEnrollmentRole::responder
                                    : CompanionEnrollmentRole::none;
        if (role == CompanionEnrollmentRole::none) return result;
        const auto handle = link_.connection_handle();
        if (handle == 0xffff || (people && discovery_ == nullptr)) {
            result.status = Status::unavailable;
            return result;
        }
        if (people && !discovery_->start_waiting(wire == 1, command.code, authority.now_ms)) return result;
        // Each admitted begin gets a fresh, increasing delivery token and a
        // nonzero exchange identifier, as the Bluetooth pairing request does.
        ++delivery_;
        if (++exchange_ == 0) exchange_ = 1;
        result.status = status(owner_.begin(authority, handle, delivery_, exchange_, role, command.code, people));
        return result;
    }
    case Op::review: {
        DirectBinding reviewed{};
        result.status = status(owner_.review(authority, reviewed));
        if (result.status == Status::ok) result.binding = to_wire(reviewed);
        return result;
    }
    case Op::accept: {
        const auto checked = reviewed_exactly(authority, command.binding);
        result.status = status(checked == DirectResult::ok ? owner_.accept(authority, owner_.request()) : checked);
        return result;
    }
    case Op::decline:
        result.status = status(owner_.decline(authority, owner_.request()));
        return result;
    case Op::finish: {
        const auto checked = reviewed_exactly(authority, command.binding);
        result.status = status(checked == DirectResult::ok ? owner_.finish(authority, owner_.request()) : checked);
        return result;
    }
    case Op::read: {
        if (command.slot >= kDirectConfigurationConversations) return result;
        const auto entry = owner_.entry(command.slot);
        result.status = Status::ok;
        result.slot = command.slot;
        result.binding = to_wire(entry.binding);
        switch (entry.state) {
        case DirectEntryState::empty: result.binding = {}; break;
        case DirectEntryState::waiting_for_peer: result.state = State::waiting_for_peer; break;
        case DirectEntryState::ending: result.state = State::ending; break;
        case DirectEntryState::accepted: {
            // I-333 (D-365): a chat without the radio (another chat has it, or
            // it has not opened yet on this boot) stays Ready: its texts wait.
            const auto grant = owner_.traffic_grant(entry.binding);
            const auto generation = grant ? grant->generation : owner_.held_generation(entry.binding);
            // I-538: an older app sees an ended chat as the open one it knows.
            result.state = owner_.ended(command.slot) && app_has(Feature::location_after_end) ? State::ended
                           : generation                                                       ? State::ready
                                                                                              : State::accepted;
            result.generation = generation;
            // D-287: the name the other board sent inside this exact chat's session.
            DirectConfigurationPeerName name{};
            if (traffic_ != nullptr && traffic_->peer_name(command.slot, entry.binding, name) &&
                name.size != 0 && name.size <= kDirectConfigurationPeerNameBytes) {
                result.peer_name.size = name.size;
                std::copy_n(name.bytes.begin(), name.size, result.peer_name.bytes.begin());
            }
            break;
        }
        }
        return result;
    }
    case Op::end:
        result.status = status(owner_.end(to_owner(command.binding)));
        return result;
    case Op::end_chat:
        result.status = status(owner_.end_chat(to_owner(command.binding)));
        return result;
    case Op::reopen:
        result.status = status(owner_.reopen(to_owner(command.binding)));
        return result;
    case Op::block:
        result.status = status(owner_.block(to_owner(command.binding)));
        return result;
    case Op::unblock:
        result.status = status(owner_.unblock(command.binding.peer));
        return result;
    case Op::forget:
        result.status = status(owner_.forget(command.binding.peer));
        return result;
    case Op::block_key:
        result.status = status(owner_.block_key(command.binding.peer));
        return result;
    case Op::contacts_only: {
        // A set starts a fresh record when the stored one cannot be read.
        auto* trust = owner_.trust();
        const bool done = trust != nullptr && (command.contacts_only != 0
                                                   ? trust->set_contacts_only(command.contacts_only == 2)
                                                   : trust->load());
        if (!done) {
            result.status = Status::unavailable;
            return result;
        }
        result.status = Status::ok;
        result.contacts_only = trust->contacts_only() ? 1 : 0;
        return result;
    }
    case Op::read_blocked:
        if (command.slot >= kDirectConfigurationBlocked) return result;
        result.status = Status::ok;
        result.slot = command.slot;
        result.binding.peer = owner_.blocked_peer(command.slot);
        return result;
    case Op::send: case Op::send_first: {
        if (traffic_ == nullptr) {
            result.status = Status::unavailable;
            return result;
        }
        // I-538: an older app writes in a chat it still sees as open.
        if (!app_has(Feature::location_after_end) && owner_.ended(command.text.slot)) {
            const auto binding = owner_.entry(command.text.slot).binding;
            if (owner_.held_generation(binding) == command.text.generation) (void)owner_.reopen(binding);
        }
        const auto& text = command.text;
        result.status = status(command.operation == Op::send_first
            ? traffic_->send_first(text.slot, text.generation, text.message_id, text.bytes.data(), text.size)
            : traffic_->send(text.slot, text.generation, text.message_id, text.bytes.data(), text.size));
        return result;
    }
    case Op::received: {
        if (traffic_ == nullptr) {
            result.status = Status::unavailable;
            return result;
        }
        DirectReceivedText text{};
        result.status = status(traffic_->received(command.text.slot, command.text.generation,
                                                  command.text.message_id, text));
        if (result.status == Status::ok) result.text = text;
        return result;
    }
    case Op::delivery: {
        if (traffic_ == nullptr) {
            result.status = Status::unavailable;
            return result;
        }
        DirectConfigurationDelivery phase{};
        result.status = status(traffic_->delivery(command.text.slot, command.text.generation,
                                                  command.text.message_id, phase));
        if (result.status == Status::ok) {
            result.text.slot = command.text.slot;
            result.text.generation = command.text.generation;
            result.text.message_id = command.text.message_id;
            result.phase = phase;
        }
        return result;
    }
    case Op::location: {
        if (traffic_ == nullptr) {
            result.status = Status::unavailable;
            return result;
        }
        DirectLocationPin pin{};
        result.status = status(traffic_->location(command.text.slot, command.text.generation, pin));
        // Only the exact conversation the phone named.
        if (result.status == Status::ok && (pin.slot != command.text.slot || pin.generation != command.text.generation))
            result.status = Status::stale;
        if (result.status == Status::ok) result.location = pin;
        return result;
    }
    case Op::collected:
        if (traffic_ == nullptr) {
            result.status = Status::unavailable;
            return result;
        }
        result.status = status(traffic_->collected(command.text.slot, command.text.generation,
                                                   command.text.message_id));
        return result;
    case Op::approval: case Op::approve: case Op::reject:
    case Op::search: case Op::heard: case Op::ask: case Op::outgoing: case Op::requests: case Op::answer:
    case Op::start: case Op::again:
        return result;  // answered in execute()
    }
    return result;
}

}  // namespace opentrail::companion
