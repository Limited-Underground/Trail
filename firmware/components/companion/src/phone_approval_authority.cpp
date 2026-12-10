#include "opentrail/phone_approval_authority.hpp"

namespace opentrail::companion {
namespace {

template <std::size_t N>
bool nonzero(const std::array<std::uint8_t, N>& value) {
    std::uint8_t any = 0;
    for (const auto b : value) any = static_cast<std::uint8_t>(any | b);
    return any != 0;
}

// Constant time over the whole value; the fields are not secret, but an
// approval decision should not depend on where a difference is.
template <std::size_t N>
bool same(const std::array<std::uint8_t, N>& a, const std::array<std::uint8_t, N>& b) {
    std::uint8_t diff = 0;
    for (std::size_t i = 0; i < N; ++i) diff = static_cast<std::uint8_t>(diff | (a[i] ^ b[i]));
    return diff == 0;
}

bool filled(const security::RandomFillResult& result, std::size_t size) {
    return result.ok() && result.bytes_written == size;
}

}  // namespace

bool valid_approval_kind(std::uint8_t kind) {
    return kind >= static_cast<std::uint8_t>(ApprovalKind::chat_out) &&
           kind <= static_cast<std::uint8_t>(ApprovalKind::post_check);
}

PhoneApprovalAuthority::Slot* PhoneApprovalAuthority::find(const ApprovalAttempt& attempt) {
    for (auto& slot : slots_)
        if (slot.state != State::empty && same(slot.attempt, attempt)) return &slot;
    return nullptr;
}

const PhoneApprovalAuthority::Slot* PhoneApprovalAuthority::find(const ApprovalAttempt& attempt) const {
    for (const auto& slot : slots_)
        if (slot.state != State::empty && same(slot.attempt, attempt)) return &slot;
    return nullptr;
}

void PhoneApprovalAuthority::retire_other_generations(const ApprovalOwner& owner) {
    for (auto& slot : slots_)
        if (slot.state != State::empty && !(slot.owner == owner)) slot = Slot{};
}

std::optional<ApprovalAttempt> PhoneApprovalAuthority::open(const ApprovalOwner& owner, ApprovalKind kind,
    const ApprovalKey& local, const ApprovalKey& peer, const ApprovalKey& value,
    std::uint64_t now_ms, std::uint64_t deadline_ms) {
    if (!owner.valid() || !valid_approval_kind(static_cast<std::uint8_t>(kind)) || !nonzero(local) ||
        !nonzero(peer) || same(local, peer) || deadline_ms <= now_ms || deadline_ms - now_ms > kMaximumWindowMs)
        return std::nullopt;
    retire_other_generations(owner);
    Slot* free = nullptr;
    for (auto& slot : slots_) {
        if (slot.state != State::empty && now_ms >= slot.deadline_ms) slot = Slot{};  // expired
        if (slot.state == State::empty && !free) free = &slot;
    }
    if (!free) return std::nullopt;
    ApprovalAttempt attempt{};
    if (random_.state() != security::EntropyState::ready ||
        !filled(random_.fill(attempt.data(), attempt.size()), attempt.size()) || !nonzero(attempt) ||
        find(attempt))
        return std::nullopt;
    if (++order_ == 0) order_ = 1;
    *free = Slot{State::open, owner, attempt, kind, local, peer, value, now_ms, deadline_ms, order_};
    return attempt;
}

bool PhoneApprovalAuthority::approved(const ApprovalAttempt& attempt, const ApprovalOwner& owner,
                                      std::uint64_t now_ms) const {
    const auto* slot = find(attempt);
    return slot && slot->state == State::approved && slot->owner == owner && now_ms >= slot->opened_ms &&
           now_ms < slot->deadline_ms;
}

bool PhoneApprovalAuthority::alive(const ApprovalAttempt& attempt, const ApprovalOwner& owner,
                                   std::uint64_t now_ms) const {
    const auto* slot = find(attempt);
    return slot && slot->owner == owner && now_ms >= slot->opened_ms && now_ms < slot->deadline_ms;
}

void PhoneApprovalAuthority::close(const ApprovalAttempt& attempt) {
    if (auto* slot = find(attempt)) *slot = Slot{};
}

void PhoneApprovalAuthority::close_all() {
    for (auto& slot : slots_) slot = Slot{};
}

ApprovalAnswer PhoneApprovalAuthority::approve(const ApprovalOwner& owner, const ApprovalRequest& request,
                                               std::uint64_t now_ms) {
    if (!owner.valid()) return ApprovalAnswer::stale;
    retire_other_generations(owner);
    auto* slot = find(request.attempt);
    // Unknown, or already answered: ignored. An approved slot is not approved twice.
    if (!slot || slot->state != State::open) return ApprovalAnswer::stale;
    if (now_ms < slot->opened_ms || now_ms >= slot->deadline_ms) {
        *slot = Slot{};
        return ApprovalAnswer::expired;
    }
    const bool exact = slot->kind == request.kind && same(slot->peer, request.peer) &&
                       same(slot->value, request.value);
    if (!exact) {
        *slot = Slot{};  // DESIGN 3.1: a wrong field closes the slot as refused (SR-23)
        return ApprovalAnswer::refused;
    }
    slot->state = State::approved;
    return ApprovalAnswer::approved;
}

ApprovalAnswer PhoneApprovalAuthority::reject(const ApprovalOwner& owner, const ApprovalAttempt& attempt,
                                              std::uint64_t now_ms) {
    if (!owner.valid()) return ApprovalAnswer::stale;
    retire_other_generations(owner);
    auto* slot = find(attempt);
    if (!slot || slot->state != State::open) return ApprovalAnswer::stale;
    const bool expired = now_ms < slot->opened_ms || now_ms >= slot->deadline_ms;
    *slot = Slot{};
    return expired ? ApprovalAnswer::expired : ApprovalAnswer::rejected;
}

std::optional<ApprovalView> PhoneApprovalAuthority::pending(const ApprovalOwner& owner,
                                                            std::uint64_t now_ms) const {
    const Slot* oldest = nullptr;
    for (const auto& slot : slots_) {
        if (slot.state != State::open || !(slot.owner == owner) || now_ms < slot.opened_ms ||
            now_ms >= slot.deadline_ms) continue;
        if (!oldest || slot.order < oldest->order) oldest = &slot;
    }
    if (!oldest) return std::nullopt;
    return ApprovalView{oldest->attempt, oldest->kind, oldest->local, oldest->peer, oldest->value,
                        static_cast<std::uint32_t>(oldest->deadline_ms - now_ms)};
}

}  // namespace opentrail::companion
