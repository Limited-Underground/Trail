#include "opentrail/companion_group_owner.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>

namespace opentrail::companion {
namespace {
namespace roster = identity::roster;
using IndexError = persistence::GroupPairIndexError;
using Error = roster::DurableRosterError;
using Operation = GroupConfigurationOperation;
using Status = GroupConfigurationStatus;
using State = GroupConfigurationRosterState;

static_assert(kConfigurationGroupSlots == persistence::GroupPairIndex::kMaximumGroups);
static_assert(kConfigurationGroupRosterBytes == roster::kMaximumRosterBytes);

GroupConfigurationScope scope_of(const roster::DurableRosterSnapshot& snapshot) {
    return {snapshot.group.admin, snapshot.group.group_id, snapshot.digest};
}

GroupConfigurationRosterState state_of(const roster::DurableRosterSnapshot& snapshot) {
    // I-199: a group this board was removed from by its admin is gone from it
    // too: the phone shows both as removed and can clear them.
    if (snapshot.state == roster::State::distrusted || snapshot.state == roster::State::left)
        return State::distrusted;
    return snapshot.state == roster::State::ended ? State::ended : State::active;
}

Status mutation_status(Error error) {
    switch (error) {
    case Error::none: return Status::ok;
    case Error::capacity:
    case Error::refused:
    case Error::invalid_scope: return Status::refused;
    default: return Status::uncertain;
    }
}
} // namespace

bool ConfigurationGroupOwner::available() const noexcept {
    return platform_.prepare() != nullptr;
}

bool ConfigurationGroupOwner::current(const DeviceNameContext& context, std::uint64_t admitted_ms) const noexcept {
    const auto observed = authority_.current();
    return context.session_nonce != 0 && observed.context == context &&
        observed.now_ms >= admitted_ms && observed.now_ms - admitted_ms < DeviceNameOwner::admission_lifetime_ms &&
        (observed.phase == DeviceNamePhase::connected || observed.phase == DeviceNamePhase::ready);
}

bool ConfigurationGroupOwner::inspect(const roster::PublicKey& local, Slots& slots) {
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
        const auto status = roster::DurableGroupRoster::inspect_slot(rosters_, slot, slots[slot]);
        if (status == Error::missing) continue;
        if (status != Error::none || slots[slot].local != local) return false;
    }
    return true;
}

Error ConfigurationGroupOwner::load_snapshot(const Slot& slot, roster::DurableRosterSnapshot& snapshot) {
    auto& owner = roster_.emplace(rosters_, *index_, crypto_, slot.admin, slot.group_id,
        slot.local, slot.minimum_version);
    const auto opened = owner.reopen();
    return opened == Error::none ?
        owner.snapshot(snapshot, roster_bytes_.data(), roster_bytes_.size()) : opened;
}

std::optional<roster::LocationRule> ConfigurationGroupOwner::verified_location_rule(
    const ConfigurationLocationScope& scope) noexcept {
    if (scope.kind != ConfigurationLocationKind::group || scope.slot >= kConfigurationGroupSlots ||
        scope.generation == 0 || scope.generation > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }

    const auto* signer = platform_.prepare();
    roster::DurableRosterSlot slot{};
    roster::Fingerprint local{};
    if (!signer || !crypto_.fingerprint(signer->public_key(), local) || local == roster::Fingerprint{} ||
        roster::DurableGroupRoster::inspect_slot(rosters_, scope.slot, slot) != Error::none ||
        slot.group_id != scope.id || slot.local != signer->public_key()) return std::nullopt;

    // Build the existing owner's read scratch without reopening either store.
    roster_.reset();
    index_.emplace(catalog_, local);
    auto& owner = roster_.emplace(rosters_, *index_, crypto_, slot.admin, slot.group_id,
        slot.local, slot.minimum_version);
    return owner.read_active_location_rule(scope.slot, static_cast<std::uint32_t>(scope.generation),
                                           scope.admin, scope.digest);
}

// I-159 review: a roster or a group's state changed on this board: the
// platform's introduced pairs look again at once.
GroupConfigurationResult ConfigurationGroupOwner::stored(GroupConfigurationResult result) noexcept {
    if (result.status == Status::ok) platform_.roster_stored(result.scope.group_id);
    return result;
}

GroupConfigurationResult ConfigurationGroupOwner::execute(
    const DeviceNameContext& context, const GroupConfigurationCommand& request, std::uint64_t admitted_ms) noexcept {
    if (!current(context, admitted_ms)) return {request.operation, Status::refused};
    const auto* signer = platform_.prepare();
    roster::Fingerprint fingerprint{};
    if (!signer || !crypto_.fingerprint(signer->public_key(), fingerprint) || fingerprint == roster::Fingerprint{})
        return {request.operation, Status::unavailable};
    if (request.operation == Operation::discover) return {request.operation, Status::ok};
    if (request.operation == Operation::join_progress) {
        GroupConfigurationResult result{request.operation, Status::ok};
        result.progress = platform_.join_progress();
        return result;
    }
    if (request.operation == Operation::send_group_text || request.operation == Operation::read_group_messages ||
        request.operation == Operation::group_delivery || request.operation == Operation::read_group_locations ||
        request.operation == Operation::group_pairs || request.operation == Operation::group_coming)
        return platform_.group_messages(request);

    roster_.reset();
    index_.emplace(catalog_, fingerprint);
    const auto catalog = index_->reopen();
    auto& slots = slots_;
    slots = {};
    if (!inspect(signer->public_key(), slots) || (catalog != IndexError::none && catalog != IndexError::missing))
        return {request.operation, Status::uncertain};
    const bool blank = std::none_of(slots.begin(), slots.end(), [](const Slot& slot) { return slot.group_id != 0; });
    if (catalog == IndexError::missing && !blank) return {request.operation, Status::uncertain};
    if (!current(context, admitted_ms)) return {request.operation, Status::refused};

    switch (request.operation) {
    case Operation::create:
        return create(context, admitted_ms, request, *signer, slots, catalog == IndexError::missing);
    case Operation::read_roster:
        return read(request, slots);
    case Operation::group_admin: {
        // I-501: from the held record, whatever its roster state.
        const auto held = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
            return slot.group_id != 0 && slot.group_id == request.text.group_id;
        });
        if (held == slots.end()) return {request.operation, Status::missing};
        GroupConfigurationResult result{request.operation, Status::ok};
        result.pairs.group_id = held->group_id;
        result.pairs.admin = held->admin == signer->public_key();
        return result;
    }
    case Operation::stop_trust:
        return stored(stop_trust(context, admitted_ms, request, slots));
    case Operation::forget_group:
        return stored(forget_group(context, admitted_ms, request, slots));
    case Operation::leave_group:
        return leave_group(context, admitted_ms, request, *signer, slots);
    case Operation::end_group:
        return stored(end_group(context, admitted_ms, request, *signer, slots));
    case Operation::invite:
        return invite(context, admitted_ms, request, *signer, slots);
    case Operation::read_invite:
        return read_invite(request);
    case Operation::join:
        return stored(join(context, admitted_ms, request, *signer, slots));
    case Operation::accept_member:
        return accept_member(context, admitted_ms, request, *signer, slots);
    default:
        return {request.operation, Status::refused};
    }
}

// I-159 / D-059: this person's one tap accepting a newer member of a group
// this board belongs to (not as its admin). Kept in the durable roster record;
// the board's introduced pairs read it from there. Only a member added after
// this board can be accepted; a removed and re-added member needs a new tap.
GroupConfigurationResult ConfigurationGroupOwner::accept_member(const DeviceNameContext& context,
    std::uint64_t admitted_ms, const GroupConfigurationCommand& request, const roster::RosterSigner& signer,
    const Slots& slots) {
    constexpr auto operation = Operation::accept_member;
    const auto& wanted = request.text.member;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        return slot.group_id != 0 && slot.group_id == request.text.group_id;
    });
    if (selected == slots.end()) return {operation, Status::missing};
    if (selected->admin == signer.public_key()) return {operation, Status::refused};
    roster::DurableRosterSnapshot snapshot{};
    const auto opened = load_snapshot(*selected, snapshot);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    if (snapshot.state != roster::State::active) return {operation, Status::refused};
    auto& held = candidate_;
    held = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, held) != roster::FormatError::none)
        return {operation, Status::uncertain};
    // The member is named by the first 8 bytes of its key: exactly one match.
    const roster::Member* match = nullptr;
    for (std::size_t i = 0; i < held.member_count; ++i) {
        const auto& m = held.members[i];
        if (!std::equal(wanted.begin(), wanted.end(), m.key.begin())) continue;
        if (match) return {operation, Status::refused};
        match = &m;
    }
    if (!match || match->role == roster::Role::admin || match->key == signer.public_key())
        return {operation, Status::refused};
    if (!current(context, admitted_ms)) return {operation, Status::refused};
    const auto accepted = roster_->accept_member(match->key);
    if (accepted != Error::none) return {operation, mutation_status(accepted)};
    platform_.member_accepted(request.text.group_id);
    GroupConfigurationResult result{operation, Status::ok};
    result.pairs.group_id = request.text.group_id;
    result.pairs.count = 1;
    result.pairs.entries[0].member = wanted;
    return result;
}

GroupConfigurationResult ConfigurationGroupOwner::create(const DeviceNameContext& context, std::uint64_t admitted_ms,
    const GroupConfigurationCommand& request, const roster::RosterSigner& signer, const Slots& slots,
    bool commission) {
    constexpr auto operation = Operation::create;
    const auto occupied = [&](std::uint64_t id) {
        return std::any_of(slots.begin(), slots.end(), [id](const Slot& slot) { return slot.group_id == id; });
    };
    if (!occupied(0) || request.location_rule > static_cast<std::uint8_t>(roster::LocationRule::required))
        return {operation, Status::refused};

    // I-158: a group name that is not display text is refused before anything else.
    const std::string_view label{reinterpret_cast<const char*>(request.label.bytes.data()), request.label.size};
    if (!label.empty() &&
        !roster::valid_display_text(request.label.bytes.data(), request.label.size, roster::kMaximumLabelBytes))
        return {operation, Status::refused};

    std::uint64_t group_id = 0;
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        if (!platform_.random_group_id(group_id)) return {operation, Status::unavailable};
        if (group_id != 0 && !occupied(group_id)) break;
        group_id = 0;
    }
    if (group_id == 0) return {operation, Status::refused};
    // I-199: never a group this board could not send or receive in, and never
    // at the cost of a live group's records.
    {
        roster::GroupName name{};
        name.group_id = group_id;
        if (!crypto_.fingerprint(signer.public_key(), name.admin)) return {operation, Status::unavailable};
        const auto room = records_room(slots, name, name.admin);
        if (room != Status::ok) return {operation, room};
    }

    auto& candidate = candidate_;
    candidate = {};
    // I-158: the group's name from the Create command (optional) and the admin's
    // own public name as its alias ("Admin" when none is set), both signed.
    std::array<char, roster::kMaximumAliasBytes> alias{};
    std::size_t alias_size = 0;
    const bool named = platform_.local_alias(alias, alias_size) && alias_size != 0 && alias_size <= alias.size();
    const auto rule = static_cast<roster::LocationRule>(request.location_rule);
    const bool shaped =
        (named && roster::create_first(group_id, signer.public_key(), {alias.data(), alias_size}, rule, label,
                                       candidate)) ||
        roster::create_first(group_id, signer.public_key(), "Admin", rule, label, candidate);
    if (!shaped ||
        !roster::sign(candidate, signer)) return {operation, Status::unavailable};
    const auto bytes = roster::encode(candidate, roster_bytes_.data(), roster_bytes_.size());
    if (bytes == 0) return {operation, Status::uncertain};
    if (!current(context, admitted_ms)) return {operation, Status::refused};

    if (commission && index_->initialize() != IndexError::none) return {operation, Status::uncertain};
    if (!commission && !release_unheld(slots)) return {operation, Status::uncertain};
    if (!current(context, admitted_ms)) return {operation, Status::refused};
    auto& owner = roster_.emplace(rosters_, *index_, crypto_, signer.public_key(), group_id, signer.public_key());
    const auto created = owner.create_owned(roster_bytes_.data(), bytes);
    if (created != Error::none) return {operation, mutation_status(created)};

    roster::DurableRosterSnapshot snapshot{};
    if (owner.snapshot(snapshot, roster_bytes_.data(), roster_bytes_.size()) != Error::none ||
        snapshot.state != roster::State::active || snapshot.version != 1)
        return {operation, Status::uncertain};
    return {operation, Status::ok, scope_of(snapshot)};
}

GroupConfigurationResult ConfigurationGroupOwner::read(const GroupConfigurationCommand& request, const Slots& slots) {
    constexpr auto operation = Operation::read_roster;
    if (request.read.slot >= slots.size() || request.read.offset % kConfigurationRosterFragmentBytes != 0)
        return {operation, Status::refused};
    const auto& slot = slots[request.read.slot];
    if (slot.group_id == 0)
        return {operation, request.read.offset == 0 ? Status::missing : Status::stale};

    roster::DurableRosterSnapshot snapshot{};
    const auto opened = load_snapshot(slot, snapshot);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    const auto scope = scope_of(snapshot);
    const auto state = state_of(snapshot);
    if (request.read.offset >= snapshot.bytes ||
        (request.read.offset != 0 && (request.scope != scope || request.read.state != state)))
        return {operation, Status::stale};

    GroupConfigurationResult result{operation, Status::ok, scope};
    auto& fragment = result.fragment;
    fragment.slot = request.read.slot;
    fragment.offset = request.read.offset;
    fragment.state = state;
    fragment.total_bytes = static_cast<std::uint16_t>(snapshot.bytes);
    const auto size = std::min(kConfigurationRosterFragmentBytes, snapshot.bytes - request.read.offset);
    fragment.size = static_cast<std::uint8_t>(size);
    std::copy_n(roster_bytes_.data() + request.read.offset, size, fragment.bytes.data());
    return result;
}

// D-337 (I-425): a member's Leave. Nothing is stored here: the messenger sends
// the signed leave to the admin, and the admin's roster N+1 (this board off it)
// makes the group left on this board when it arrives.
GroupConfigurationResult ConfigurationGroupOwner::leave_group(const DeviceNameContext& context,
    std::uint64_t admitted_ms, const GroupConfigurationCommand& request, const roster::RosterSigner& signer,
    const Slots& slots) {
    constexpr auto operation = Operation::leave_group;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        roster::Fingerprint admin{};
        return slot.group_id != 0 && slot.group_id == request.scope.group_id &&
            crypto_.fingerprint(slot.admin, admin) && admin == request.scope.admin;
    });
    if (selected == slots.end()) return {operation, Status::stale};
    if (selected->admin == signer.public_key()) return {operation, Status::refused};  // the admin ends instead
    roster::DurableRosterSnapshot snapshot{};
    const auto opened = load_snapshot(*selected, snapshot);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    if (scope_of(snapshot) != request.scope) return {operation, Status::stale};
    if (snapshot.state != roster::State::active) return {operation, Status::refused};
    if (!current(context, admitted_ms)) return {operation, Status::refused};
    if (!platform_.request_leave(request.scope.group_id)) return {operation, Status::unavailable};
    return {operation, Status::ok, request.scope};
}

bool ConfigurationGroupOwner::messaging_remove_member(std::uint64_t group, const roster::PublicKey& member) noexcept {
    const auto step = [this](RemoveStep at) {
        last_remove_ = at;
        return at == RemoveStep::removed || at == RemoveStep::not_listed;
    };
    const auto* signer = platform_.prepare();
    if (!signer || group == 0 || !open_slots(signer->public_key(), false)) return step(RemoveStep::no_signer);
    const auto* slot = slot_for(group);
    if (!slot || slot->admin != signer->public_key() || member == signer->public_key())
        return step(RemoveStep::not_admin);
    roster::DurableRosterSnapshot snapshot{};
    if (load_snapshot(*slot, snapshot) != Error::none || snapshot.state != roster::State::active)
        return step(RemoveStep::not_active);
    auto& current = candidate_;
    current = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, current) != roster::FormatError::none ||
        current.version != snapshot.version || current.group_id != group)
        return step(RemoveStep::bad_roster);
    if (!roster::listed(current, member)) return step(RemoveStep::not_listed);  // already off the roster
    auto& next = successor_;
    next = {};
    if (!roster::remove_member(current, crypto_, member, next)) return step(RemoveStep::no_successor);
    const auto* successor_signer = platform_.successor_signer(current, next);
    if (!successor_signer || successor_signer->public_key() != signer->public_key() ||
        !roster::sign(next, *successor_signer))
        return step(RemoveStep::not_signed);
    auto& wire = successor_bytes_;
    wire = {};
    const auto bytes = roster::encode(next, wire.data(), wire.size());
    if (bytes == 0) return step(RemoveStep::bad_roster);
    const auto offered = roster_->offer(wire.data(), bytes);
    if (offered.error != Error::none || offered.outcome != roster::Outcome::accepted)
        return step(RemoveStep::not_stored);
    roster::DurableRosterSnapshot after{};
    if (roster_->snapshot(after, roster_bytes_.data(), roster_bytes_.size()) != Error::none ||
        after.state != roster::State::active || after.version != next.version || after.bytes != bytes ||
        !std::equal(wire.begin(), wire.begin() + bytes, roster_bytes_.begin()))
        return step(RemoveStep::not_read_back);
    platform_.roster_stored(group);
    return step(RemoveStep::removed);
}

GroupConfigurationResult ConfigurationGroupOwner::stop_trust(const DeviceNameContext& context, std::uint64_t admitted_ms,
    const GroupConfigurationCommand& request, const Slots& slots) {
    constexpr auto operation = Operation::stop_trust;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        roster::Fingerprint admin{};
        return slot.group_id != 0 && slot.group_id == request.scope.group_id &&
            crypto_.fingerprint(slot.admin, admin) && admin == request.scope.admin;
    });
    if (selected == slots.end()) return {operation, Status::stale};

    roster::DurableRosterSnapshot before{};
    const auto opened = load_snapshot(*selected, before);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    if (scope_of(before) != request.scope) return {operation, Status::stale};
    if (!current(context, admitted_ms)) return {operation, Status::refused};

    const auto stopped = roster_->stop_trusting();
    if (stopped != Error::none) return {operation, mutation_status(stopped)};
    roster::DurableRosterSnapshot after{};
    if (roster_->snapshot(after, roster_bytes_.data(), roster_bytes_.size()) != Error::none ||
        after.state != roster::State::distrusted || scope_of(after) != request.scope)
        return {operation, Status::uncertain};
    // D-179: a group no longer trusted keeps no pair keys.
    if (!platform_.wipe_group_pair_keys(request.scope.group_id)) return {operation, Status::uncertain};
    return {operation, Status::ok, request.scope};
}

// I-199 / D-307: forget a group gone from this board (distrusted here, or left:
// its admin removed this board) and free its place. Its pair keys are wiped
// first (a left group still holds them), then its roster record is erased and
// read back absent, then its pair index place is freed. The message numbers
// and receive histories stay, so a later rejoin continues them. A repeat after
// a lost answer finds no record and frees any place the cut left.
GroupConfigurationResult ConfigurationGroupOwner::forget_group(const DeviceNameContext& context,
    std::uint64_t admitted_ms, const GroupConfigurationCommand& request, const Slots& slots) {
    constexpr auto operation = Operation::forget_group;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        roster::Fingerprint admin{};
        return slot.group_id != 0 && slot.group_id == request.scope.group_id &&
            crypto_.fingerprint(slot.admin, admin) && admin == request.scope.admin;
    });
    if (selected == slots.end()) {
        if (!current(context, admitted_ms)) return {operation, Status::refused};
        return release_unheld(slots) ? GroupConfigurationResult{operation, Status::ok, request.scope}
                                     : GroupConfigurationResult{operation, Status::uncertain};
    }

    roster::DurableRosterSnapshot before{};
    const auto opened = load_snapshot(*selected, before);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    if (scope_of(before) != request.scope) return {operation, Status::stale};
    // I-158: an ended group is gone for everyone and can be cleared too.
    if (before.state != roster::State::distrusted && before.state != roster::State::left &&
        before.state != roster::State::ended)
        return {operation, Status::refused};
    if (!current(context, admitted_ms)) return {operation, Status::refused};

    // D-179: a group gone from this board keeps no pair keys.
    if (!platform_.wipe_group_pair_keys(request.scope.group_id)) return {operation, Status::uncertain};
    const auto forgotten = roster_->forget();
    roster_.reset();
    if (forgotten != Error::none) return {operation, mutation_status(forgotten)};
    // I-160: its message records go too. The sender-number record only when
    // this board can never send in that group again: it ended, or this board
    // was its administrator (a member may be invited back and continues its
    // numbers, I-199). A failure leaves them as before (Create and Join then
    // say records_full); the group is forgotten either way.
    roster::GroupName name{};
    roster::Fingerprint local{};
    if (crypto_.fingerprint(selected->local, local)) {
        name.group_id = request.scope.group_id;
        name.admin = request.scope.admin;
        const bool numbers = before.state == roster::State::ended || selected->admin == selected->local;
        (void)platform_.forget_group_records(name, local, numbers);
    }
    return {operation, Status::ok, request.scope};
}

GroupConfigurationStatus ConfigurationGroupOwner::records_room(const Slots& slots, const roster::GroupName& target,
                                                              const roster::Fingerprint& local) noexcept {
    std::array<roster::GroupName, kConfigurationGroupSlots + 1> groups{};
    std::size_t count = 0;
    for (const auto& slot : slots) {
        if (slot.group_id == 0) continue;
        roster::DurableRosterSnapshot snapshot{};
        const auto opened = load_snapshot(slot, snapshot);
        // A group gone from this board (or ended) sends nothing more; one not
        // readable as such counts as live.
        if (opened == Error::none && (snapshot.state == roster::State::distrusted ||
                                      snapshot.state == roster::State::left || snapshot.state == roster::State::ended))
            continue;
        if (opened != Error::none && opened != Error::refused) return Status::uncertain;
        if (!crypto_.fingerprint(slot.admin, groups[count].admin)) return Status::unavailable;
        groups[count++].group_id = slot.group_id;
    }
    groups[count++] = target;
    switch (platform_.group_records_room(groups.data(), count, local)) {
    case GroupRecordsRoom::room: return Status::ok;
    case GroupRecordsRoom::full: return Status::records_full;
    case GroupRecordsRoom::unavailable: return Status::unavailable;
    }
    return Status::uncertain;
}

bool ConfigurationGroupOwner::release_unheld(const Slots& slots) noexcept {
    std::array<roster::GroupName, kConfigurationGroupSlots> held{};
    std::size_t count = 0;
    for (const auto& slot : slots) {
        if (slot.group_id == 0) continue;
        if (!crypto_.fingerprint(slot.admin, held[count].admin)) return false;
        held[count++].group_id = slot.group_id;
    }
    return index_->release_unheld(held.data(), count) == IndexError::none;
}

// I-158 / D-231: the admin board ends its group for everyone. It signs the
// "group ended" roster (version + 1, same members), stores it and reads it back.
// The pair keys stay: the board resends this roster to each member over F8's
// group pair channel until the member confirms or the admin stops (Stop Trust
// on the ended group wipes them, as for any group).
GroupConfigurationResult ConfigurationGroupOwner::end_group(const DeviceNameContext& context,
    std::uint64_t admitted_ms, const GroupConfigurationCommand& request, const roster::RosterSigner& signer,
    const Slots& slots) {
    constexpr auto operation = Operation::end_group;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        roster::Fingerprint admin{};
        return slot.group_id != 0 && slot.group_id == request.scope.group_id &&
            crypto_.fingerprint(slot.admin, admin) && admin == request.scope.admin;
    });
    if (selected == slots.end()) return {operation, Status::stale};
    // Only the group's admin board ends it.
    if (selected->admin != signer.public_key()) return {operation, Status::refused};

    roster::DurableRosterSnapshot snapshot{};
    const auto opened = load_snapshot(*selected, snapshot);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    // A repeat after an uncertain or lost answer names the ended roster, or the
    // roster it directly followed: same result, the ended scope.
    if (snapshot.state == roster::State::ended) {
        if (scope_of(snapshot) == request.scope) return {operation, Status::ok, request.scope};
        auto& ended = candidate_;
        ended = {};
        if (roster::decode(roster_bytes_.data(), snapshot.bytes, ended) != roster::FormatError::none ||
            ended.version != snapshot.version) return {operation, Status::uncertain};
        if (ended.version > 1 && ended.previous == request.scope.roster_digest)
            return {operation, Status::ok, scope_of(snapshot)};
        return {operation, Status::stale};
    }
    if (scope_of(snapshot) != request.scope) return {operation, Status::stale};
    if (snapshot.state != roster::State::active) return {operation, Status::refused};
    auto& held = candidate_;
    held = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, held) != roster::FormatError::none ||
        held.version != snapshot.version) return {operation, Status::uncertain};
    auto& next = successor_;
    next = {};
    if (!roster::end_group(held, crypto_, next)) return {operation, Status::refused};
    const auto* successor_signer = platform_.successor_signer(held, next);
    if (!successor_signer || successor_signer->public_key() != signer.public_key() ||
        !roster::sign(next, *successor_signer)) return {operation, Status::unavailable};
    auto& wire = successor_bytes_;
    wire = {};
    const auto bytes = roster::encode(next, wire.data(), wire.size());
    if (bytes == 0) return {operation, Status::uncertain};
    if (!current(context, admitted_ms)) return {operation, Status::refused};

    const auto offered = roster_->offer(wire.data(), bytes);
    if (offered.error != Error::none) return {operation, mutation_status(offered.error)};
    if (offered.outcome != roster::Outcome::accepted_ended) return {operation, Status::refused};
    roster::DurableRosterSnapshot after{};
    if (roster_->snapshot(after, roster_bytes_.data(), roster_bytes_.size()) != Error::none ||
        after.state != roster::State::ended || after.version != next.version || after.bytes != bytes ||
        !std::equal(wire.begin(), wire.begin() + bytes, roster_bytes_.begin()))
        return {operation, Status::uncertain};
    return {operation, Status::ok, scope_of(after)};
}

GroupConfigurationResult ConfigurationGroupOwner::invite(const DeviceNameContext& context, std::uint64_t admitted_ms,
    const GroupConfigurationCommand& request, const roster::RosterSigner& signer, const Slots& slots) {
    constexpr auto operation = Operation::invite;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        roster::Fingerprint admin{};
        return slot.group_id != 0 && slot.group_id == request.scope.group_id &&
            crypto_.fingerprint(slot.admin, admin) && admin == request.scope.admin;
    });
    if (selected == slots.end()) return {operation, Status::stale};
    // Only the group's admin board issues invites for it.
    if (selected->admin != signer.public_key()) return {operation, Status::refused};

    roster::DurableRosterSnapshot snapshot{};
    const auto opened = load_snapshot(*selected, snapshot);
    if (opened != Error::none) return {operation, opened == Error::refused ? Status::refused : Status::uncertain};
    if (scope_of(snapshot) != request.scope) return {operation, Status::stale};
    if (snapshot.state != roster::State::active) return {operation, Status::refused};
    auto& current_roster = candidate_;
    current_roster = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, current_roster) != roster::FormatError::none ||
        current_roster.version != snapshot.version) return {operation, Status::uncertain};
    // D-057: at most six members. A full group cannot invite a seventh.
    if (current_roster.member_count >= roster::kMaximumMembers) return {operation, Status::refused};

    // #579 review: a join of this group that started on an invite may outlive
    // it; no new invite until that join has finished (it would take the old
    // invite's place and end the join).
    if (platform_.qr_join_running(snapshot.group.group_id)) return {operation, Status::refused};

    const auto at = now();
    // One live invite per group: repeat the same Invite to get the same ID.
    for (const auto& issued : issued_.view()) {
        std::uint64_t end = 0;
        if (!issued.issued || !issued.timing.deadline(end) || at >= end) continue;
        roster::qr::Descriptor live{};
        if (!roster::qr::verify_descriptor(*issued.issued, crypto_, live, roster::qr::expected_route(issued.route())))
            continue;
        if (live.group != snapshot.group.group_id || live.admin != signer.public_key()) continue;
#if OPENTRAIL_GROUPS_NEARBY
        // An approved device is on its way; its invite is never shown as a code.
        if (issued.joiner != nullptr) return {operation, Status::refused};
#endif
        if (live.roster_version != snapshot.version || live.roster_digest != snapshot.digest)
            return {operation, Status::refused};  // Roster changed; wait for this invite to expire.
        GroupConfigurationResult result{operation, Status::ok, request.scope};
        result.invite.invite_id = live.invite_id;
        result.invite.total_bytes = static_cast<std::uint16_t>(issued.issued->size);
        return result;
    }

    roster::qr::Descriptor descriptor{};
    descriptor.admin = signer.public_key();
    descriptor.group = snapshot.group.group_id;
    descriptor.roster_version = snapshot.version;
    descriptor.roster_digest = snapshot.digest;
    descriptor.rule = current_roster.location_rule;
    descriptor.label_bytes = request.label.size;
    std::copy_n(request.label.bytes.begin(), request.label.size, descriptor.label.begin());
    if (!platform_.random_invite_id(descriptor.invite_id) ||
        std::all_of(descriptor.invite_id.begin(), descriptor.invite_id.end(), [](std::uint8_t b) { return b == 0; }))
        return {operation, Status::unavailable};
    const auto* invite_signer = platform_.invite_signer(descriptor);
    if (!invite_signer || invite_signer->public_key() != signer.public_key()) return {operation, Status::unavailable};
    if (!current(context, admitted_ms)) return {operation, Status::refused};

    roster::qr::DescriptorBytes wire{};
    if (!issued_.issue(descriptor, {at, at}, at, crypto_, *invite_signer, wire))
        return {operation, Status::refused};  // Bad label, four live invites, or clock went back.
    GroupConfigurationResult result{operation, Status::ok, request.scope};
    result.invite.invite_id = descriptor.invite_id;
    result.invite.total_bytes = static_cast<std::uint16_t>(wire.size);
    return result;
}

GroupConfigurationResult ConfigurationGroupOwner::read_invite(const GroupConfigurationCommand& request) {
    constexpr auto operation = Operation::read_invite;
    const auto at = now();
    for (const auto& issued : issued_.view()) {
        std::uint64_t end = 0;
        if (!issued.issued || !issued.timing.deadline(end) || at >= end) continue;
#if OPENTRAIL_GROUPS_NEARBY
        if (issued.joiner != nullptr) continue;  // only that device gets it, sealed
#endif
        const auto& wire = *issued.issued;
        // The invite ID sits at a fixed offset in the signed descriptor.
        constexpr std::size_t kInviteIdOffset = 84;
        if (!std::equal(request.invite.invite_id.begin(), request.invite.invite_id.end(),
                wire.bytes.begin() + kInviteIdOffset)) continue;
        if (request.invite.offset >= wire.size) return {operation, Status::stale};
        GroupConfigurationResult result{operation, Status::ok};
        auto& page = result.invite;
        page.invite_id = request.invite.invite_id;
        page.offset = request.invite.offset;
        page.total_bytes = static_cast<std::uint16_t>(wire.size);
        page.size = static_cast<std::uint8_t>(
            std::min(kConfigurationInviteFragmentBytes, wire.size - request.invite.offset));
        std::copy_n(wire.bytes.begin() + page.offset, page.size, page.bytes.begin());
        return result;
    }
    return {operation, Status::stale};  // Unknown, expired, or issued before a restart.
}

GroupConfigurationResult ConfigurationGroupOwner::join(const DeviceNameContext& context, std::uint64_t admitted_ms,
    const GroupConfigurationCommand& request, const roster::RosterSigner& signer, const Slots& slots) {
    constexpr auto operation = Operation::join;
    if (!joins_) return {operation, Status::unavailable};
    const auto& page = request.invite;
    auto& upload = upload_;
    if (page.offset == 0) {
        upload = {};
        upload.context = context;
        upload.total = page.total_bytes;
    } else if (upload.context != context || upload.total != page.total_bytes || upload.received != page.offset) {
        upload = {};
        return {operation, Status::stale};  // Start again from offset zero.
    }
    std::copy_n(page.bytes.begin(), page.size, upload.wire.bytes.begin() + page.offset);
    upload.received = static_cast<std::uint16_t>(page.offset + page.size);

    GroupConfigurationResult result{operation, Status::ok};
    result.invite.offset = page.offset;
    result.invite.total_bytes = page.total_bytes;
    if (upload.received < upload.total) return result;

    upload.wire.size = upload.total;
    const auto wire = upload.wire;
    upload = {};
    return accept_invite(&context, admitted_ms, wire, roster::qr::Route::qr, result, signer, slots);
}

GroupConfigurationResult ConfigurationGroupOwner::accept_invite(const DeviceNameContext* context,
    std::uint64_t admitted_ms, const roster::qr::DescriptorBytes& wire, roster::qr::Route route,
    GroupConfigurationResult result, const roster::RosterSigner& signer, const Slots& slots) {
    constexpr auto operation = Operation::join;
    roster::qr::Descriptor descriptor{};
    if (!roster::qr::verify_descriptor(wire, crypto_, descriptor, route)) return {operation, Status::refused};
    // A board does not join a group it administers.
    if (descriptor.admin == signer.public_key()) return {operation, Status::refused};
    roster::Fingerprint admin{}, local{};
    if (!crypto_.fingerprint(descriptor.admin, admin) || !crypto_.fingerprint(signer.public_key(), local))
        return {operation, Status::unavailable};
    // Already holding this group (active or distrusted) makes the invite stale.
    const bool known = std::any_of(slots.begin(), slots.end(), [&](const Slot& slot) {
        return slot.group_id == descriptor.group && slot.admin == descriptor.admin;
    });
    if (known) return {operation, Status::stale};
    // D-059: at most four groups per board.
    if (std::none_of(slots.begin(), slots.end(), [](const Slot& slot) { return slot.group_id == 0; }))
        return {operation, Status::refused};
    // I-199: never a group this board could not send or receive in, and never
    // at the cost of a live group's records.
    {
        const auto room = records_room(slots, roster::GroupName{admin, descriptor.group}, local);
        if (room != Status::ok) return {operation, room};
    }

    persistence::GroupJoinClaims claims(*joins_, local);
    const auto opened = claims.reopen();
    if (opened != persistence::GroupJoinClaimError::none && opened != persistence::GroupJoinClaimError::missing)
        return {operation, Status::uncertain};
    if (claims.claimed(admin, descriptor.group, descriptor.invite_id)) return {operation, Status::stale};
    if (context != nullptr && !current(*context, admitted_ms)) return {operation, Status::refused};
    const auto claimed = claims.claim(admin, descriptor.group, descriptor.invite_id);
    if (claimed == persistence::GroupJoinClaimError::replayed) return {operation, Status::stale};
    if (claimed != persistence::GroupJoinClaimError::none) {
        // The claim may be durable. The invite is treated as spent.
        pending_.reset();
        return {operation, Status::uncertain};
    }
    pending_ = GroupPendingJoin{wire, descriptor, now() + roster::qr::kRequestMs};

    result.scope = {admin, descriptor.group, descriptor.roster_digest};
    result.invite.invite_id = descriptor.invite_id;
    return result;
}

Error ConfigurationGroupOwner::open_qr_group(const roster::qr::Descriptor& d, roster::DurableRosterSnapshot& snapshot) {
    const auto* signer = platform_.prepare();
    roster::Fingerprint fingerprint{};
    if (!signer || signer->public_key() != d.admin || !crypto_.fingerprint(signer->public_key(), fingerprint) ||
        fingerprint == roster::Fingerprint{}) return Error::refused;
    roster_.reset();
    index_.emplace(catalog_, fingerprint);
    if (index_->reopen() != IndexError::none) return Error::storage_failure;
    auto& slots = slots_;
    slots = {};
    if (!inspect(signer->public_key(), slots)) return Error::storage_failure;
    const auto selected = std::find_if(slots.begin(), slots.end(), [&](const Slot& slot) {
        return slot.group_id != 0 && slot.group_id == d.group && slot.admin == d.admin;
    });
    if (selected == slots.end()) return Error::invalid_scope;
    const auto opened = load_snapshot(*selected, snapshot);
    if (opened != Error::none) return opened;
    if (snapshot.state != roster::State::active || snapshot.group.group_id != d.group) return Error::refused;
    return Error::none;
}

bool ConfigurationGroupOwner::open_slots(const roster::PublicKey& local, bool commission) noexcept {
    roster::Fingerprint fingerprint{};
    if (!crypto_.fingerprint(local, fingerprint) || fingerprint == roster::Fingerprint{}) return false;
    roster_.reset();
    index_.emplace(catalog_, fingerprint);
    const auto catalog = index_->reopen();
    slots_ = {};
    if (!inspect(local, slots_)) return false;
    if (catalog == IndexError::none) return true;
    const bool blank =
        std::none_of(slots_.begin(), slots_.end(), [](const Slot& slot) { return slot.group_id != 0; });
    return catalog == IndexError::missing && blank && commission && index_->initialize() == IndexError::none;
}

const ConfigurationGroupOwner::Slot* ConfigurationGroupOwner::slot_for(std::uint64_t group) const noexcept {
    if (group == 0) return nullptr;
    const auto found = std::find_if(slots_.begin(), slots_.end(),
                                    [group](const Slot& slot) { return slot.group_id == group; });
    return found == slots_.end() ? nullptr : &*found;
}

bool ConfigurationGroupOwner::messaging_roster(std::uint64_t group, roster::Roster& out, roster::Digest& digest,
                                               bool& owned, bool& ended) noexcept {
    const auto* signer = platform_.prepare();
    if (!signer || !open_slots(signer->public_key(), false)) return false;
    const auto* slot = slot_for(group);
    roster::DurableRosterSnapshot snapshot{};
    if (!slot || load_snapshot(*slot, snapshot) != Error::none ||
        (snapshot.state != roster::State::active && snapshot.state != roster::State::ended) ||
        snapshot.group.group_id != group)
        return false;
    roster::Roster decoded{};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, decoded) != roster::FormatError::none ||
        decoded.version != snapshot.version || decoded.group_id != group)
        return false;
    out = decoded;
    digest = snapshot.digest;
    owned = slot->admin == signer->public_key();
    ended = snapshot.state == roster::State::ended;
    return true;
}

LocationAudienceState ConfigurationGroupOwner::location_audience(std::uint64_t group) noexcept {
    const auto* signer = platform_.prepare();
    if (group == 0 || !signer || !open_slots(signer->public_key(), false)) return LocationAudienceState::unknown;
    const auto* slot = slot_for(group);
    if (!slot) return LocationAudienceState::gone;
    roster::DurableRosterSnapshot snapshot{};
    if (load_snapshot(*slot, snapshot) != Error::none) return LocationAudienceState::unknown;
    if (snapshot.state == roster::State::left || snapshot.state == roster::State::distrusted ||
        snapshot.state == roster::State::ended)
        return LocationAudienceState::gone;
    if (snapshot.state != roster::State::active || snapshot.group.group_id != group)
        return LocationAudienceState::unknown;
    roster::Roster decoded{};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, decoded) != roster::FormatError::none ||
        decoded.version != snapshot.version || decoded.group_id != group)
        return LocationAudienceState::unknown;
    if (decoded.location_rule == roster::LocationRule::off) return LocationAudienceState::gone;
    for (std::size_t i = 0; i < decoded.member_count; ++i)
        if (decoded.members[i].key == signer->public_key()) return LocationAudienceState::live;
    return LocationAudienceState::gone;
}

bool ConfigurationGroupOwner::messaging_owns_group(std::uint64_t group) noexcept {
    const auto* signer = platform_.prepare();
    if (!signer || !open_slots(signer->public_key(), false)) return false;
    const auto* slot = slot_for(group);
    return slot && slot->admin == signer->public_key();
}

bool ConfigurationGroupOwner::messaging_held_groups(std::array<std::uint64_t, kConfigurationGroupSlots>& out,
                                                    std::size_t& count) noexcept {
    out = {};
    count = 0;
    const auto* signer = platform_.prepare();
    if (!signer || !open_slots(signer->public_key(), false)) return false;
    for (const auto& slot : slots_)
        if (slot.group_id != 0) out[count++] = slot.group_id;
    return true;
}

std::size_t ConfigurationGroupOwner::messaging_signed_roster(std::uint64_t group, std::uint8_t* out,
                                                             std::size_t capacity) noexcept {
    const auto* signer = platform_.prepare();
    if (!out || !signer || !open_slots(signer->public_key(), false)) return 0;
    const auto* slot = slot_for(group);
    roster::DurableRosterSnapshot snapshot{};
    if (!slot || slot->admin != signer->public_key() || load_snapshot(*slot, snapshot) != Error::none ||
        (snapshot.state != roster::State::active && snapshot.state != roster::State::ended) || snapshot.bytes == 0 ||
        snapshot.bytes > capacity)
        return 0;
    std::copy_n(roster_bytes_.data(), snapshot.bytes, out);
    return snapshot.bytes;
}

bool ConfigurationGroupOwner::offer_member_roster(std::uint64_t group, const roster::PublicKey& admin,
                                                  const std::uint8_t* bytes, std::size_t size) noexcept {
    // Version 1 lists only the admin, so a joiner's first roster is 2 or later.
    constexpr std::uint32_t kFirstMemberVersion = 2;
    const auto* signer = platform_.prepare();
    if (!signer || group == 0 || !bytes || size == 0 || size > roster::kMaximumRosterBytes ||
        admin == signer->public_key() || admin == roster::PublicKey{})
        return false;
    const auto local = signer->public_key();
    // A group this board already holds (read without creating anything).
    const auto* slot = open_slots(local, false) ? slot_for(group) : nullptr;
    if (slot && slot->admin != admin) return false;  // another admin under this group ID
    if (!slot) {
        // A new group: checked in memory before any slot is made for it, and
        // only a plain acceptance (this board listed, the group active) makes
        // one. A held group's later roster (I-158: ended, or this board
        // removed) is checked by its durable owner below.
        auto& trial = trial_;
        std::destroy_at(&trial);
        ::new (static_cast<void*>(&trial)) roster::RosterState();
        if (!trial.initialize(admin, group, local, kFirstMemberVersion) ||
            trial.offer(bytes, size, crypto_) != roster::Outcome::accepted)
            return false;
        if (!open_slots(local, true)) return false;
        slot = slot_for(group);
        if (slot && slot->admin != admin) return false;
    }
    // I-199: a place a cut Forget left is freed before a new group takes one.
    if (!slot && !release_unheld(slots_)) return false;
    if (slot) {
        auto& owner = roster_.emplace(rosters_, *index_, crypto_, slot->admin, group, slot->local,
                                      slot->minimum_version);
        if (owner.reopen() != Error::none) return false;
    } else {
        auto& owner = roster_.emplace(rosters_, *index_, crypto_, admin, group, local, kFirstMemberVersion);
        if (owner.initialize() != Error::none) return false;
    }
    const auto offered = roster_->offer(bytes, size);
    // I-158 (D-231): the admin ended the group, or removed this board; the
    // durable owner checked the admin's signature and the history. Either is
    // kept, so the group shows as ended (or left) and can be cleared.
    const bool changed = offered.outcome == roster::Outcome::accepted ||
                         offered.outcome == roster::Outcome::accepted_ended ||
                         offered.outcome == roster::Outcome::accepted_removed_self;
    // A held group that is ended or left answers not_member to everything,
    // its own roster again included; that exact roster is a duplicate, so
    // the admin board stops resending it.
    bool same = offered.error == Error::none && offered.outcome == roster::Outcome::not_member;
    if (same) {
        roster::DurableRosterSnapshot held{};
        same = roster_->snapshot(held, roster_bytes_.data(), roster_bytes_.size()) == Error::none &&
               (held.state == roster::State::ended || held.state == roster::State::left) &&
               held.bytes == size && std::equal(bytes, bytes + size, roster_bytes_.begin());
    }
    const bool kept = offered.error == Error::none &&
                      (changed || same || offered.outcome == roster::Outcome::duplicate);
    if (kept && changed) platform_.roster_stored(group);
    return kept;
}

bool ConfigurationGroupOwner::qr_join_roster(const roster::qr::Descriptor& d, roster::Roster& out) noexcept {
    roster::DurableRosterSnapshot snapshot{};
    roster::Roster current{};
    if (open_qr_group(d, snapshot) != Error::none || snapshot.version != d.roster_version ||
        snapshot.digest != d.roster_digest ||
        roster::decode(roster_bytes_.data(), snapshot.bytes, current) != roster::FormatError::none ||
        current.version != snapshot.version) return false;
    out = current;
    return true;
}

bool ConfigurationGroupOwner::qr_join_member_alias(const roster::Roster& current, std::string_view preferred,
    std::array<char, roster::kMaximumAliasBytes>& out, std::size_t& size) noexcept {
    const auto length = roster::alias_prefix(preferred);
    const bool used = length != 0 &&
        std::any_of(current.members.begin(), current.members.begin() + current.member_count,
            [&](const roster::Member& m) {
                return m.alias_bytes == length && std::memcmp(m.alias.data(), preferred.data(), length) == 0;
            });
    if (length != 0 && !used) {
        std::copy_n(preferred.begin(), length, out.begin());
        size = length;
        return true;
    }
    return qr_join_member_alias(current, out, size);
}

bool ConfigurationGroupOwner::qr_join_member_alias(const roster::Roster& current,
    std::array<char, roster::kMaximumAliasBytes>& out, std::size_t& size) noexcept {
    for (unsigned n = 2; n <= roster::kMaximumMembers + 1; ++n) {
        std::array<char, roster::kMaximumAliasBytes + 1> text{};
        const int written = std::snprintf(text.data(), text.size(), "Member %u", n);
        if (written <= 0 || static_cast<std::size_t>(written) > roster::kMaximumAliasBytes) return false;
        const auto length = static_cast<std::size_t>(written);
        const bool used = std::any_of(current.members.begin(), current.members.begin() + current.member_count,
            [&](const roster::Member& m) {
                return m.alias_bytes == length && std::memcmp(m.alias.data(), text.data(), length) == 0;
            });
        if (used) continue;
        std::copy_n(text.begin(), length, out.begin());
        size = length;
        return true;
    }
    return false;
}

GroupConfigurationStatus ConfigurationGroupOwner::add_qr_join_member(const roster::qr::Descriptor& d,
    const roster::PublicKey& joiner, std::string_view alias, std::uint8_t* out, std::size_t capacity,
    std::size_t& size) noexcept {
    size = 0;
    if (out == nullptr) return Status::refused;
    roster::DurableRosterSnapshot snapshot{};
    const auto opened = open_qr_group(d, snapshot);
    if (opened == Error::invalid_scope) return Status::stale;
    if (opened != Error::none) return opened == Error::refused ? Status::refused : Status::uncertain;
    if (snapshot.version != d.roster_version || snapshot.digest != d.roster_digest) return Status::stale;
    auto& current = candidate_;
    current = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, current) != roster::FormatError::none ||
        current.version != snapshot.version) return Status::uncertain;
    if (joiner == d.admin) return Status::refused;
    // D-338 (I-427): a joiner still listed (its board lost the group) is let
    // back in: the same members, version + 1, signed again.
    const bool rejoin = roster::listed(current, joiner);
    // D-057: at most six members.
    if (!rejoin && current.member_count >= roster::kMaximumMembers) return Status::refused;
    // An empty name picks the default "Member N" (recovery after restart).
    std::array<char, roster::kMaximumAliasBytes> fallback{};
    std::size_t fallback_size = 0;
#if OPENTRAIL_GROUPS_NEARBY
    // Also when a kept receipt is settled later (GroupQrMemberRecovery, which
    // knows no name), as long as this board has not restarted.
    if (const auto* approved = approved_name(d.invite_id)) alias = {approved->name.data(), approved->size};
#endif
    if (alias.empty()) {
        if (!qr_join_member_alias(current, fallback, fallback_size)) return Status::refused;
        alias = {fallback.data(), fallback_size};
    }
    auto& next = successor_;
    next = {};
    if (rejoin ? !roster::readmit_member(current, crypto_, joiner, next)
               : !roster::add_member(current, crypto_, joiner, alias, next))
        return Status::refused;
    const auto* signer = platform_.successor_signer(current, next);
    if (!signer || signer->public_key() != d.admin) return Status::unavailable;
    if (!roster::sign(next, *signer)) return Status::unavailable;
    auto& wire = successor_bytes_;
    wire = {};
    const auto bytes = roster::encode(next, wire.data(), wire.size());
    if (bytes == 0 || bytes > capacity) return Status::uncertain;
    auto& owner = *roster_;
    const auto offered = owner.offer(wire.data(), bytes);
    if (offered.error != Error::none) return mutation_status(offered.error);
    if (offered.outcome != roster::Outcome::accepted) return Status::refused;
    // The snapshot bytes were decoded into `current` above; reuse that buffer.
    auto& readback = roster_bytes_;
    readback = {};
    const auto kept = owner.copy_signed_roster(readback.data(), readback.size());
    if (kept != bytes || !std::equal(wire.begin(), wire.begin() + bytes, readback.begin())) return Status::uncertain;
    std::copy_n(wire.begin(), bytes, out);
    size = bytes;
    // I-418: the new member is seen at once (the messenger's roster views and
    // the location owner no longer read every group every 10 s).
    platform_.roster_stored(d.group);
    return Status::ok;
}

bool ConfigurationGroupOwner::revoke_qr_join_invite(const roster::qr::Descriptor& d) noexcept {
    for (const auto& issued : issued_.view()) {
        roster::qr::Descriptor live{};
        if (issued.issued &&
            roster::qr::verify_descriptor(*issued.issued, crypto_, live, roster::qr::expected_route(issued.route())) &&
            live.invite_id == d.invite_id) {
            const auto copy = *issued.issued;
            return issued_.revoke(copy);
        }
    }
    return false;
}

bool ConfigurationGroupOwner::qr_join_successor_readback(const roster::qr::Descriptor& d,
    const std::uint8_t* bytes, std::size_t size) noexcept {
    roster::DurableRosterSnapshot snapshot{};
    if (bytes == nullptr || size == 0 || open_qr_group(d, snapshot) != Error::none) return false;
    auto& readback = roster_bytes_;
    readback = {};
    const auto kept = roster_->copy_signed_roster(readback.data(), readback.size());
    return kept == size && std::equal(bytes, bytes + size, readback.begin());
}

const GroupPendingJoin* ConfigurationGroupOwner::pending_join(std::uint64_t now_ms) const noexcept {
    return pending_ && now_ms < pending_->deadline_ms ? &*pending_ : nullptr;
}

#if OPENTRAIL_GROUPS_NEARBY
ConfigurationGroupOwner::NearbyGroupState ConfigurationGroupOwner::nearby_group(std::uint64_t group,
                                                                                NearbyGroup& out) noexcept {
    out = {};
    const auto* signer = platform_.prepare();
    if (!signer || !open_slots(signer->public_key(), false)) return NearbyGroupState::unavailable;
    const auto* slot = slot_for(group);
    if (!slot || slot->admin != signer->public_key()) return NearbyGroupState::not_ours;
    roster::DurableRosterSnapshot snapshot{};
    const auto opened = load_snapshot(*slot, snapshot);
    if (opened != Error::none)
        return opened == Error::refused ? NearbyGroupState::not_ours : NearbyGroupState::unavailable;
    if (snapshot.state != roster::State::active || snapshot.group.group_id != group) return NearbyGroupState::not_ours;
    auto& held = candidate_;
    held = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, held) != roster::FormatError::none ||
        held.version != snapshot.version) return NearbyGroupState::unavailable;
    out.rule = held.location_rule;
    out.name.size = held.label_bytes;
    std::copy_n(held.label.begin(), held.label_bytes, out.name.bytes.begin());
    out.members = held.member_count;
    return NearbyGroupState::active;
}

bool ConfigurationGroupOwner::nearby_member_name(std::uint64_t group, const roster::qr::ApprovedJoiner& joiner,
                                                 GroupConfigurationLabel& out) noexcept {
    out = {};
    NearbyGroup unused{};
    if (nearby_group(group, unused) != NearbyGroupState::active) return false;
    for (std::size_t i = 0; i < candidate_.member_count; ++i) {
        const auto& member = candidate_.members[i];
        if (!roster::qr::approved_joiner_matches(joiner, member.key, crypto_)) continue;
        out.size = member.alias_bytes;
        std::copy_n(member.alias.begin(), member.alias_bytes, out.bytes.begin());
        return true;
    }
    return false;
}

discovery::ApproveStatus ConfigurationGroupOwner::approve_joiner(std::uint64_t group,
    const roster::qr::ApprovedJoiner& joiner, std::string_view name, roster::qr::DescriptorBytes& out) noexcept {
    using Result = discovery::ApproveStatus;
    out = {};
    const auto at = now();
    if (platform_.any_join_running() || pending_join(at) != nullptr) return Result::busy;
    for (const auto& issued : issued_.view()) {
        std::uint64_t end = 0;
        if (issued.issued && issued.joiner != nullptr && issued.timing.deadline(end) && at < end) return Result::busy;
    }
    GroupConfigurationLabel listed{};
    const bool rejoin = nearby_member_name(group, joiner, listed);
    const auto* signer = platform_.prepare();
    if (!signer || !open_slots(signer->public_key(), false)) return Result::unavailable;
    const auto* slot = slot_for(group);
    roster::DurableRosterSnapshot snapshot{};
    if (!slot || slot->admin != signer->public_key()) return Result::not_found;
    if (load_snapshot(*slot, snapshot) != Error::none) return Result::unavailable;
    if (snapshot.state != roster::State::active || snapshot.group.group_id != group) return Result::not_found;
    auto& held = candidate_;
    held = {};
    if (roster::decode(roster_bytes_.data(), snapshot.bytes, held) != roster::FormatError::none ||
        held.version != snapshot.version) return Result::unavailable;
    if (!rejoin && held.member_count >= roster::kMaximumMembers) return Result::full;
    if (name.empty() || name.size() > roster::kMaximumAliasBytes || roster::alias_prefix(name) != name.size())
        return Result::invalid;
    if (rejoin) {
        // It keeps its listed name, so that is the only one to approve.
        if (name.size() != listed.size || !std::equal(name.begin(), name.end(), listed.bytes.begin()))
            return Result::invalid;
    } else if (!protocol::discovery::valid_name(reinterpret_cast<const std::uint8_t*>(name.data()), name.size(),
                                                roster::kMaximumAliasBytes) ||
               std::any_of(held.members.begin(), held.members.begin() + held.member_count,
                           [&](const roster::Member& m) {
                               return m.alias_bytes == name.size() &&
                                      std::equal(name.begin(), name.end(), m.alias.begin());
                           })) {
        return Result::invalid;
    }

    roster::qr::Descriptor descriptor{};
    descriptor.admin = signer->public_key();
    descriptor.group = group;
    descriptor.roster_version = snapshot.version;
    descriptor.roster_digest = snapshot.digest;
    descriptor.rule = held.location_rule;
    descriptor.route = roster::qr::Route::approved;
    descriptor.label_bytes = static_cast<std::uint8_t>(protocol::discovery::fitted_name_size(
        held.label.data(), held.label_bytes, discovery::kInviteLabelMaxBytes));
    std::copy_n(held.label.begin(), descriptor.label_bytes, descriptor.label.begin());
    if (descriptor.label_bytes == 0) return Result::invalid;
    if (!platform_.random_invite_id(descriptor.invite_id) || descriptor.invite_id == roster::qr::Nonce{})
        return Result::unavailable;
    const auto* invite_signer = platform_.invite_signer(descriptor);
    if (!invite_signer || invite_signer->public_key() != descriptor.admin) return Result::unavailable;
    // The board keeps one live invite per group; after this join a QR invite of
    // the old roster would be out of date anyway.
    for (const auto& issued : issued_.view()) {
        roster::qr::Descriptor live{};
        if (!issued.issued || !roster::qr::verify_descriptor(*issued.issued, crypto_, live, issued.route()) ||
            live.group != group) continue;
        const auto copy = *issued.issued;
        (void)issued_.revoke(copy);
    }
    if (!issued_.issue(descriptor, {at, at}, at, crypto_, *invite_signer, out, &joiner)) return Result::busy;
    auto& kept = approved_names_[next_approved_name_];
    next_approved_name_ = (next_approved_name_ + 1) % approved_names_.size();
    kept = {};
    kept.invite_id = descriptor.invite_id;
    std::copy(name.begin(), name.end(), kept.name.begin());
    kept.size = name.size();
    return Result::ok;
}

void ConfigurationGroupOwner::join_ended(const roster::qr::Nonce& invite_id) noexcept {
    if (pending_ && pending_->descriptor.invite_id == invite_id) pending_.reset();
}

void ConfigurationGroupOwner::withdraw_approved(std::uint64_t group) noexcept {
    if (platform_.qr_join_running(group)) return;
    for (const auto& issued : issued_.view()) {
        roster::qr::Descriptor live{};
        if (!issued.issued || issued.joiner == nullptr ||
            !roster::qr::verify_descriptor(*issued.issued, crypto_, live, roster::qr::Route::approved) ||
            live.group != group) continue;
        const auto copy = *issued.issued;
        (void)issued_.revoke(copy);
        return;
    }
}

GroupConfigurationStatus ConfigurationGroupOwner::join_approved(const roster::qr::DescriptorBytes& wire) noexcept {
    const auto* signer = platform_.prepare();
    roster::Fingerprint local{};
    if (!joins_ || !signer || !crypto_.fingerprint(signer->public_key(), local) || local == roster::Fingerprint{})
        return Status::unavailable;
    if (platform_.any_join_running()) return Status::refused;
    // As execute() does: a board that holds no group yet has no pair index.
    roster_.reset();
    index_.emplace(catalog_, local);
    const auto catalog = index_->reopen();
    slots_ = {};
    if (!inspect(signer->public_key(), slots_) || (catalog != IndexError::none && catalog != IndexError::missing))
        return Status::uncertain;
    if (catalog == IndexError::missing &&
        std::any_of(slots_.begin(), slots_.end(), [](const Slot& slot) { return slot.group_id != 0; }))
        return Status::uncertain;
    return stored(accept_invite(nullptr, 0, wire, roster::qr::Route::approved, {Operation::join, Status::ok}, *signer,
                                slots_)).status;
}

bool ConfigurationGroupOwner::join_member_alias(const roster::qr::Descriptor& d, const roster::Roster& current,
    std::string_view sent, std::array<char, roster::kMaximumAliasBytes>& out, std::size_t& size) const noexcept {
    if (d.route != roster::qr::Route::approved) return qr_join_member_alias(current, sent, out, size);
    const auto* approved = approved_name(d.invite_id);
    if (approved == nullptr) return false;
    out = approved->name;
    size = approved->size;
    return true;
}
#endif

} // namespace opentrail::companion
