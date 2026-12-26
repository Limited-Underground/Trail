#include "opentrail/companion_location_owner.hpp"

#include <algorithm>
#include <limits>

namespace opentrail::companion {
namespace {

namespace loc = location::v1;
using Operation = ConfigurationLocationOperation;
using Status = ConfigurationLocationStatus;
using Kind = ConfigurationLocationKind;

static_assert(kConfigurationLocationFixLifetimeMs == loc::kFreshFixMs);

const DeviceNameContext* ready_context(const DeviceNameAuthority& authority) {
    const auto& context = authority.context;
    return authority.phase == DeviceNamePhase::ready && context.transport_generation != 0 &&
           context.session_nonce != 0 ? &context : nullptr;
}

bool current(const DeviceNameAuthority& authority, const DeviceNameContext& context,
             std::uint64_t admitted_ms) {
    const auto* ready = ready_context(authority);
    return ready && *ready == context && authority.now_ms >= admitted_ms &&
           authority.now_ms - admitted_ms < kConfigurationLocationCommandLifetimeMs;
}

bool valid_scope(const ConfigurationLocationScope& scope) {
    if (scope.id == 0 || scope.generation == 0) return false;
    using Digest = std::array<std::uint8_t, 32>;
    switch (scope.kind) {
        case Kind::group:
            return scope.slot < kConfigurationGroupSlots &&
                   scope.generation <= std::numeric_limits<std::uint32_t>::max() &&
                   scope.admin != Digest{} && scope.digest != Digest{};
        case Kind::direct:
            return scope.slot == 0xff && scope.admin == Digest{} && scope.digest == Digest{};
    }
    return false;
}

// A version 2 off or state names its scope by kind, slot and ID only.
bool named_scope(const ConfigurationLocationScope& scope) {
    using Digest = std::array<std::uint8_t, 32>;
    if (scope.id == 0) return false;
    switch (scope.kind) {
        case Kind::group:
            return scope.slot < kConfigurationGroupSlots &&
                   scope.generation <= std::numeric_limits<std::uint32_t>::max();
        case Kind::direct:
            return scope.slot == 0xff && scope.admin == Digest{} && scope.digest == Digest{};
    }
    return false;
}

bool no_fix(const ConfigurationLocationCommand& command) {
    return command.sample == 0 && command.age_ms == 0 && command.latitude_e4 == 0 && command.longitude_e4 == 0;
}

bool valid_command(const ConfigurationLocationCommand& command) {
    switch (command.operation) {
        case Operation::consent:
        case Operation::withdraw:
            return command.lease == 0 && no_fix(command);
        case Operation::start:
            return command.lease == 0 && command.sample != 0;
        case Operation::renew:
            return command.lease != 0 && (command.sample != 0 || no_fix(command));
        case Operation::stop:
            return command.lease != 0 && no_fix(command);
        default:
            return false;
    }
}

bool valid_stays_on(const ConfigurationLocationCommand& command) {
    if (command.lease != 0) return false;
    switch (command.operation) {
        case Operation::share_on:
            return valid_scope(command.scope) && no_fix(command);
        case Operation::request:
            return command.scope.kind == Kind::direct && valid_scope(command.scope) && no_fix(command);
        case Operation::share_off:
        case Operation::state:
            return named_scope(command.scope) && no_fix(command);
        case Operation::phone_position:
            return command.scope == ConfigurationLocationScope{} && command.sample != 0;
        default:
            return false;
    }
}

loc::ScopeKind scope_kind(Kind kind) { return kind == Kind::group ? loc::ScopeKind::group : loc::ScopeKind::direct; }

std::optional<loc::Audience> audience_for(const ConfigurationLocationScope& scope, loc::GroupRule rule) {
    switch (scope.kind) {
        case Kind::group:
            if (rule != loc::GroupRule::off && rule != loc::GroupRule::preferred &&
                rule != loc::GroupRule::required) return std::nullopt;
            return loc::Audience{{loc::ScopeKind::group, scope.id,
                static_cast<std::uint32_t>(scope.generation), scope.digest}, scope.generation, rule};
        case Kind::direct:
            if (rule != loc::GroupRule::off) return std::nullopt;
            return loc::Audience{{loc::ScopeKind::direct, scope.id}, scope.generation, rule};
    }
    return std::nullopt;
}

std::optional<loc::PhoneFix> checked_fix(const ConfigurationLocationCommand& command,
                                        std::uint64_t queue_ms) {
    const loc::Coordinates coordinates{command.latitude_e4, command.longitude_e4};
    if (command.sample == 0 || !loc::valid_coordinates(coordinates) ||
        command.age_ms >= loc::kFreshFixMs || queue_ms >= loc::kFreshFixMs - command.age_ms) {
        return std::nullopt;
    }
    return loc::PhoneFix{coordinates, command.sample, command.age_ms + static_cast<std::uint32_t>(queue_ms)};
}

}  // namespace

void ConfigurationLocationOwner::clear_attachment() {
    if (!attachment_) return;
    attachment_.reset();
    groups_ = {};
    directs_ = {};
}

void ConfigurationLocationOwner::observe(const DeviceNameContext* context, std::uint64_t now_ms) noexcept {
    if (now_ms < last_now_ms_) {
        clear_attachment();
        return;
    }
    last_now_ms_ = now_ms;
    if (!context || context->transport_generation == 0 || context->session_nonce == 0) {
        clear_attachment();
        return;
    }
    if (!attachment_ || *attachment_ != *context) {
        clear_attachment();
        attachment_ = *context;
        return;
    }

    const auto expire = [now_ms](auto& entries) {
        for (auto& entry : entries) {
            if (entry.wire_lease != 0 && entry.sharing.active(entry.audience, now_ms).serial == 0) {
                entry.wire_lease = 0;
            }
        }
    };
    expire(groups_);
    expire(directs_);
}

// ---- kept choices (D-286 to D-288, D-291) ----

bool ConfigurationLocationOwner::try_load() noexcept {
    using Load = ConfigurationLocationSharingStorage::Load;
    if (loaded_) return true;
    choices_.clear();
    if (storage_ != nullptr) {
        ++diagnostics_.loads;
        std::array<std::uint8_t, loc::kSharingRecordBytes> bytes{};
        const auto loaded = storage_->load(bytes.data(), bytes.size());
        if (loaded == Load::failed) {
            // Not readable now: everything stays off and nothing is written
            // over the stored record; maintain() tries again.
            ++diagnostics_.load_failures;
            return false;
        }
        if (loaded != Load::absent &&
            !(loaded == Load::present && choices_.decode(bytes.data(), bytes.size()))) {
            // A record this board did not write: every choice is off, and an
            // empty record replaces it (the person turns sharing on again).
            ++diagnostics_.load_failures;
            choices_.clear();
            dirty_ = true;
        }
    }
    loaded_ = true;
    // Offs asked for while the record could not be read win over it.
    if (pending_overflow_) {
        if (choices_.entries() != loc::SharingChoices{}.entries()) dirty_ = true;
        choices_.clear();
    }
    for (auto& off : pending_off_) {
        if (off.id != 0 && choices_.turn_off(off.kind, off.id)) dirty_ = true;
        off = {};
    }
    pending_overflow_ = false;
    return true;
}

bool ConfigurationLocationOwner::save() noexcept {
    if (!loaded_) return false;  // never over a record not read yet
    if (storage_ == nullptr) {
        dirty_ = false;
        return true;
    }
    std::array<std::uint8_t, loc::kSharingRecordBytes> bytes{};
    if (choices_.encode(bytes.data(), bytes.size()) != bytes.size()) {
        dirty_ = true;
        ++diagnostics_.write_failures;
        return false;
    }
    ++diagnostics_.writes;
    const bool saved = storage_->save(bytes.data(), bytes.size());
    if (!saved) ++diagnostics_.write_failures;
    dirty_ = !saved;
    return saved;
}

bool ConfigurationLocationOwner::turn_off(Kind kind, std::uint64_t id) noexcept {
    // RAM first: nothing more goes out from here, whatever the write does.
    const bool was = choices_.turn_off(scope_kind(kind), id);
    if (!try_load()) {
        // Not read yet: remember the off; it wins once the record is read.
        const loc::SharingEntry off{scope_kind(kind), id};
        auto free = pending_off_.end();
        for (auto it = pending_off_.begin(); it != pending_off_.end(); ++it) {
            if (*it == off) return false;
            if (it->id == 0 && free == pending_off_.end()) free = it;
        }
        if (free != pending_off_.end()) *free = off;
        else pending_overflow_ = true;
        return false;
    }
    const bool now_off = choices_.turn_off(scope_kind(kind), id) || was;
    if (!now_off && !dirty_) return true;
    if (save()) return true;
    // The off could not be written. Remove the record instead, so that after
    // a restart every choice is off (never this one back on); the full record
    // is written again later.
    if (now_off && storage_ != nullptr && storage_->clear()) {
        ++diagnostics_.cleared;
        return true;
    }
    return false;
}

void ConfigurationLocationOwner::conversation_ended(std::uint64_t scope_id) noexcept {
    if (scope_id == 0) return;
    for (auto& entry : directs_)
        if (entry.scope.kind == Kind::direct && entry.scope.id == scope_id) entry = {};
    // D-335 / D-346 (I-431): End ends the chat and nothing else. The kept
    // sharing choice is left as it is; with no chat nothing goes for it, and
    // the upkeep (maintain) lets it lapse once the chat is gone. The phone
    // keeps sharing per person and turns it on for the next chat.
}

void ConfigurationLocationOwner::conversation_replaced(std::uint64_t from_scope_id,
                                                       std::uint64_t to_scope_id) noexcept {
    if (from_scope_id == 0 || to_scope_id == 0 || from_scope_id == to_scope_id || !try_load()) return;
    if (!choices_.on(loc::ScopeKind::direct, from_scope_id)) return;
    if (choices_.on(loc::ScopeKind::direct, to_scope_id) || choices_.turn_on(loc::ScopeKind::direct, to_scope_id)) {
        ++diagnostics_.carried;
        dirty_ = true;
        (void)save();
    }
}

void ConfigurationLocationOwner::maintain(std::uint64_t now_ms) noexcept {
    if (!look_now_ && now_ms < next_maintain_ms_ && next_maintain_ms_ - now_ms <= kMaintainMs) return;
    look_now_ = false;
    next_maintain_ms_ = now_ms + kMaintainMs;
    if (!try_load()) return;
    bool changed = false;
    const auto entries = choices_.entries();
    for (const auto& entry : entries) {
        if (entry.id == 0) continue;
        const auto state = entry.kind == loc::ScopeKind::direct ? audiences_.direct_audience(entry.id)
                                                                : audiences_.group_audience(entry.id);
        if (state != LocationAudienceState::gone) continue;
        changed = choices_.turn_off(entry.kind, entry.id) || changed;
        ++diagnostics_.pruned;
    }
    if (changed || dirty_) (void)save();
}

std::optional<loc::OwnFix> ConfigurationLocationOwner::own_fix(std::uint64_t now_ms) noexcept {
    if (board_ != nullptr) {
        const auto fix = board_->board_fix(now_ms);
        if (fix && now_ms >= fix->at_ms && now_ms - fix->at_ms < loc::kBoardFixFreshMs &&
            loc::valid_coordinates(fix->position)) {
            return loc::OwnFix{fix->position, static_cast<std::uint32_t>(now_ms - fix->at_ms), loc::Source::board};
        }
    }
    if (phone_.held) {
        if (now_ms >= phone_.admitted_ms) {
            const auto age = std::uint64_t{phone_.age_ms} + (now_ms - phone_.admitted_ms);
            if (age < loc::kFreshFixMs)
                return loc::OwnFix{phone_.position, static_cast<std::uint32_t>(age), loc::Source::phone};
        }
        // Too old (or the clock went back): the coordinates go.
        phone_.held = false;
        phone_.position = {};
    }
    return std::nullopt;
}

std::uint8_t ConfigurationLocationOwner::flags(const ConfigurationLocationScope& scope, std::uint64_t now_ms) noexcept {
    std::uint8_t out = 0;
    if (known() && scope.id != 0 && (scope.kind == Kind::group || scope.kind == Kind::direct) &&
        choices_.on(scope_kind(scope.kind), scope.id))
        out |= kConfigurationLocationSharing;
    if (board_ != nullptr) {
        const auto fix = board_->board_fix(now_ms);
        if (fix && now_ms >= fix->at_ms && now_ms - fix->at_ms < loc::kBoardFixFreshMs &&
            loc::valid_coordinates(fix->position))
            out |= kConfigurationLocationBoardFix;
    }
    if (phone_.held && now_ms >= phone_.admitted_ms &&
        std::uint64_t{phone_.age_ms} + (now_ms - phone_.admitted_ms) < loc::kFreshFixMs)
        out |= kConfigurationLocationPhoneFix;
    if (requests_ != nullptr && scope.kind == Kind::direct && scope.id != 0)
        out |= requests_->peer_flags(scope.id, now_ms) &
               (kConfigurationLocationPeerShares | kConfigurationLocationRequestOut | kConfigurationLocationPeerNoFix);
    return out;
}

// ---- what goes on air ----

loc::Share ConfigurationLocationOwner::group_share(std::uint64_t group_id, std::uint64_t now_ms) noexcept {
    loc::Share share{};
    if (group_id == 0) return share;
    // The radio loop reads its clock once per pass; a command handled later in
    // that pass may have stamped a slightly later time. Never read the lease
    // before its own last renewal (that would end it).
    const auto now = now_ms < last_now_ms_ ? last_now_ms_ : now_ms;
    if (attachment_) {
        for (auto& entry : groups_) {
            if (entry.scope.kind != Kind::group || entry.scope.id != group_id || entry.wire_lease == 0) continue;
            auto frame = entry.sharing.position(entry.audience, now);
            if (frame) return {true, frame, loc::Source::phone};
            entry.wire_lease = 0;
            break;
        }
    }
    share.known = known();
    if (!share.known || !choices_.on(loc::ScopeKind::group, group_id)) return share;
    share.sharing = true;
    if (const auto fix = own_fix(now)) {
        share.frame = loc::Frame{{loc::ScopeKind::group, group_id}, loc::Event::position, fix->position, fix->age_ms};
        share.source = fix->source;
    }
    return share;
}

loc::Share ConfigurationLocationOwner::direct_share(std::uint64_t scope_id, std::uint64_t generation,
                                                   std::uint64_t now_ms) noexcept {
    loc::Share share{};
    if (scope_id == 0) return share;
    const auto now = now_ms < last_now_ms_ ? last_now_ms_ : now_ms;
    if (attachment_ && generation != 0) {
        for (auto& entry : directs_) {
            if (entry.scope.kind != Kind::direct || entry.scope.id != scope_id || entry.wire_lease == 0) continue;
            // A lease was given for one generation only.
            if (entry.scope.generation != generation) break;
            auto frame = entry.sharing.position(entry.audience, now);
            if (frame) return {true, frame, loc::Source::phone};
            entry.wire_lease = 0;
            break;
        }
    }
    share.known = known();
    if (!share.known || !choices_.on(loc::ScopeKind::direct, scope_id)) return share;
    share.sharing = true;
    if (const auto fix = own_fix(now)) {
        share.frame = loc::Frame{{loc::ScopeKind::direct, scope_id}, loc::Event::position, fix->position, fix->age_ms};
        share.source = fix->source;
    }
    return share;
}

ConfigurationLocationOwner::Entry* ConfigurationLocationOwner::entry_for(
    const ConfigurationLocationScope& scope, bool allow_new) {
    if (scope.kind == Kind::group) {
        auto& slot = groups_[scope.slot];
        return allow_new || slot.scope == scope ? &slot : nullptr;
    }

    Entry* vacant = nullptr;
    for (auto& slot : directs_) {
        if (slot.scope == scope) return &slot;
        if (allow_new && slot.scope.id == scope.id) return &slot;
        if (slot.scope.id == 0 && !vacant) vacant = &slot;
    }
    return allow_new ? vacant : nullptr;
}

// ---- phone commands ----

ConfigurationLocationResult ConfigurationLocationOwner::execute_stays_on(
    const DeviceNameContext& context, const ConfigurationLocationCommand& command,
    std::uint64_t admitted_ms) noexcept {
    const auto before = authority_.current();
    const auto result = [&](Status status, std::uint64_t now) {
        ConfigurationLocationResult reply{command.operation, status, command.scope.id, command.scope.generation, 0};
        reply.flags = flags(command.scope, now);
        return reply;
    };
    const bool clock_current = before.now_ms >= last_now_ms_;
    observe(ready_context(before), before.now_ms);
    if (!clock_current || !current(before, context, admitted_ms) || !valid_stays_on(command))
        return result(Status::denied, before.now_ms);
    const auto now = before.now_ms;

    switch (command.operation) {
        case Operation::state:
            return result(Status::ok, now);
        case Operation::share_off: {
            // Off always wins: no roster or generation check, and any lease
            // for the same scope ends too.
            const auto end = [&](auto& entries) {
                for (auto& entry : entries)
                    if (entry.scope.kind == command.scope.kind && entry.scope.id == command.scope.id) entry = {};
            };
            end(groups_);
            end(directs_);
            return result(turn_off(command.scope.kind, command.scope.id) ? Status::ok : Status::unavailable, now);
        }
        case Operation::phone_position: {
            const auto fix = checked_fix(command, now - admitted_ms);
            if (!fix) return result(Status::denied, now);
            // Within one attachment a sample can only move forward.
            if (phone_.attachment == context.transport_generation && fix->sample <= phone_.sample)
                return result(Status::denied, now);
            phone_ = PhoneFix{true, fix->position, fix->age_ms, now, fix->sample, context.transport_generation};
            return result(Status::ok, now);
        }
        default:
            break;
    }

    // share_on and request: the exact verified scope, as a version 1 consent.
    const auto rule = audiences_.verified_rule(command.scope);
    const auto after = authority_.current();
    observe(ready_context(after), after.now_ms);
    if (after.now_ms < before.now_ms || !current(after, context, admitted_ms))
        return result(Status::denied, after.now_ms);
    const auto audience = rule ? audience_for(command.scope, *rule) : std::nullopt;
    if (!audience) return result(Status::unavailable, after.now_ms);
    if (command.operation == Operation::request) {
        // A request never turns sharing on; the chat radio decides the rest.
        if (requests_ == nullptr) return result(Status::unavailable, after.now_ms);
        switch (requests_->request_location(command.scope.id, after.now_ms)) {
            case LocationRequestResult::sent:
                return result(Status::ok, after.now_ms);
            case LocationRequestResult::not_sharing:
            case LocationRequestResult::too_soon:
                return result(Status::denied, after.now_ms);
            case LocationRequestResult::unavailable:
                break;
        }
        return result(Status::unavailable, after.now_ms);
    }
    if (command.scope.kind == Kind::group && audience->rule == loc::GroupRule::off)
        return result(Status::denied, after.now_ms);
    // Not read yet: nothing can be stored over it; the phone asks again.
    if (!try_load()) return result(Status::unavailable, after.now_ms);
    const auto kind = scope_kind(command.scope.kind);
    if (choices_.on(kind, command.scope.id)) return result(dirty_ && !save() ? Status::unavailable : Status::ok,
                                                           after.now_ms);
    if (!choices_.turn_on(kind, command.scope.id)) return result(Status::denied, after.now_ms);
    if (!save()) {
        // Not stored: not on. The stored record still holds the earlier choices.
        choices_.turn_off(kind, command.scope.id);
        return result(Status::unavailable, after.now_ms);
    }
    return result(Status::ok, after.now_ms);
}

ConfigurationLocationResult ConfigurationLocationOwner::execute(
    const DeviceNameContext& context, const ConfigurationLocationCommand& command,
    std::uint64_t admitted_ms) noexcept {
    if (configuration_location_v2(command.operation)) return execute_stays_on(context, command, admitted_ms);
    const auto result = [&](Status status, std::uint64_t lease = 0) {
        return ConfigurationLocationResult{command.operation, status, command.scope.id,
                                           command.scope.generation, lease};
    };
    const auto before = authority_.current();
    const bool clock_current = before.now_ms >= last_now_ms_;
    observe(ready_context(before), before.now_ms);
    if (!clock_current || !current(before, context, admitted_ms) ||
        !valid_scope(command.scope) || !valid_command(command)) return result(Status::denied);

    const auto operation = command.operation;
    // Any off wins: a version 1 stop or withdraw also ends a kept choice.
    if (operation == Operation::stop || operation == Operation::withdraw)
        (void)turn_off(command.scope.kind, command.scope.id);

    const auto rule = audiences_.verified_rule(command.scope);
    const auto after = authority_.current();
    observe(ready_context(after), after.now_ms);
    if (after.now_ms < before.now_ms || !current(after, context, admitted_ms)) return result(Status::denied);

    const auto audience = rule ? audience_for(command.scope, *rule) : std::nullopt;
    if (!audience) {
        // An exact previously admitted scope that can no longer be verified
        // loses its consent and any held fix. Unrelated probes cannot clear it.
        if (auto* entry = entry_for(command.scope, false)) *entry = {};
        return result(Status::unavailable);
    }

    const auto now = after.now_ms;
    auto* entry = entry_for(command.scope, operation == Operation::consent);
    if (!entry) return result(Status::denied);
    if (!(entry->scope == command.scope) || !(entry->audience == *audience)) {
        *entry = {};
        if (operation != Operation::consent) return result(Status::denied);
        entry->scope = command.scope;
        entry->audience = *audience;
        entry->sharing.set_audience(*audience);
    }

    if (operation == Operation::consent) {
        return result(entry->sharing.consent(*audience) ? Status::ok : Status::denied);
    }
    if (operation == Operation::withdraw) {
        *entry = {};
        return result(Status::ok);
    }
    if (operation == Operation::start) {
        const auto fix = checked_fix(command, now - admitted_ms);
        if (!fix || fix->sample <= entry->newest_sample ||
            next_lease_ == std::numeric_limits<std::uint64_t>::max() ||
            !entry->sharing.start(*audience, context.transport_generation, *fix, now)) return result(Status::denied);
        entry->newest_sample = fix->sample;
        entry->wire_lease = ++next_lease_;
        return result(Status::ok, entry->wire_lease);
    }

    if (command.lease != entry->wire_lease) return result(Status::denied);
    const auto inner_lease = entry->sharing.active(*audience, now);
    if (inner_lease.serial == 0 || inner_lease.attachment != context.transport_generation) return result(Status::denied);
    if (operation == Operation::stop) {
        entry->sharing.stop(inner_lease);
        entry->wire_lease = 0;
        return result(Status::ok);
    }
    if (command.sample != 0) {
        const auto fix = checked_fix(command, now - admitted_ms);
        if (!fix || !entry->sharing.update_fix(*audience, inner_lease, *fix, now)) return result(Status::denied);
        entry->newest_sample = fix->sample;
    }
    if (!entry->sharing.renew(*audience, inner_lease, now)) return result(Status::denied);
    return result(Status::ok, entry->wire_lease);
}

}  // namespace opentrail::companion
