#include "opentrail/group_nearby_board.hpp"

#include <algorithm>

#include "opentrail/configuration_store.hpp"

namespace opentrail::companion::discovery {
namespace {
using Op = GroupNearbyOperation;
using Status = GroupNearbyStatus;
using State = GroupNearbyPorts::GroupState;

// The same owner of the board, on whatever connection.
bool same_owner(const DeviceNameContext& a, const DeviceNameContext& b) {
    return a.device == b.device && a.runtime == b.runtime && a.owner == b.owner &&
           a.owner_generation == b.owner_generation;
}

template <std::size_t N>
GroupNearbyName text(const wire::Name<N>& name) {
    static_assert(N <= kGroupNearbyNameBytes);
    GroupNearbyName out{};
    out.size = static_cast<std::uint8_t>(name.size);
    std::copy_n(name.bytes.begin(), name.size, out.bytes.begin());
    return out;
}

std::uint16_t seconds(std::uint64_t ms) { return static_cast<std::uint16_t>(std::min<std::uint64_t>((ms + 999) / 1000, 0xffff)); }

DiscoverableRecord encode(const std::array<GroupId, kNearbyGroups>& ids) {
    DiscoverableRecord record{'O', 'T', 'G', 'N', 1};
    std::size_t at = 8;
    for (const auto id : ids) {
        if (id != 0) ++record[5];
        for (std::size_t i = 0; i < 8; ++i) record[at++] = static_cast<std::uint8_t>(id >> (8 * i));
    }
    const auto crc = persistence::configuration_crc32({record.data(), at});
    for (std::size_t i = 0; i < 4; ++i) record[at++] = static_cast<std::uint8_t>(crc >> (8 * i));
    return record;
}

// Anything this build did not write reads as "no group is discoverable".
std::array<GroupId, kNearbyGroups> decode(const DiscoverableRecord& record) {
    std::array<GroupId, kNearbyGroups> ids{};
    for (std::size_t n = 0; n < ids.size(); ++n)
        for (std::size_t i = 0; i < 8; ++i) ids[n] |= static_cast<GroupId>(record[8 + 8 * n + i]) << (8 * i);
    return encode(ids) == record ? ids : std::array<GroupId, kNearbyGroups>{};
}
}  // namespace

GroupNearbyBoard::GroupNearbyBoard(security::SecureRandomSource& random, const IdentityKey& identity,
                                   NearbyPolicy& policy, const identity::roster::RosterCrypto& crypto,
                                   GroupNearbyPorts& ports, GroupNearbyTiming timing)
    : random_(random), identity_(identity), removed_(ports), policy_(policy, removed_), crypto_(crypto), ports_(ports),
      timing_(timing), responder_(random, identity, policy_), desk_(random, responder_, policy_, *this),
      prober_(random), search_(prober_), asker_(random, identity, policy_, crypto) {}

GroupNearbyBoard::~GroupNearbyBoard() = default;

std::uint64_t GroupNearbyBoard::seen(std::uint64_t now_ms) { return latest_ms_ = std::max(latest_ms_, now_ms); }

void GroupNearbyBoard::drop_queued() {
    ++epoch_;
    outbox_ = {};
}

template <class T>
void GroupNearbyBoard::queue(const T& frame, std::uint64_t due_ms) {
    Out next{};
    next.size = static_cast<std::uint8_t>(wire::encode(frame, next.bytes.data(), next.bytes.size()));
    next.due_ms = due_ms;
    Out* place = nullptr;
    for (auto& o : outbox_) {
        // The same frame still waits: once is enough.
        if (o.size != 0 && o.size == next.size && o.bytes == next.bytes) return;
        if (o.size == 0 && place == nullptr) place = &o;
    }
    // Full: this copy is not sent. The other side asks again.
    if (place != nullptr) *place = next;
}

// ---- the kept choice ----

bool GroupNearbyBoard::load() {
    if (loaded_) return true;
    if (latest_ms_ < load_at_ms_) return false;
    DiscoverableRecord record{};
    const auto result = ports_.load(record);
    if (result == GroupNearbyPorts::Load::failed) {
        load_at_ms_ = latest_ms_ + timing_.retry_ms;
        return false;
    }
    if (result == GroupNearbyPorts::Load::kept) {
        const auto ids = decode(record);
        for (std::size_t i = 0; i < ids.size(); ++i) choices_[i] = {ids[i], GroupNearbyShown::no};
    }
    loaded_ = true;
    refresh_ = true;
    return true;
}

bool GroupNearbyBoard::save(const std::array<Choice, kNearbyGroups>& choices) {
    std::array<GroupId, kNearbyGroups> ids{};
    for (std::size_t i = 0; i < ids.size(); ++i) ids[i] = choices[i].id;
    // After a failure flash may hold another choice than RAM: the next change
    // writes, also one that changes nothing here.
    unsaved_ = !ports_.save(encode(ids));
    return !unsaved_;
}

GroupNearbyPorts::GroupState GroupNearbyBoard::apply(Choice& choice) {
    GroupNearbyPorts::Group group{};
    const auto state = ports_.group(choice.id, group);
    // Not readable now (a pairing holds the identity, or storage failed): the
    // waiting requests stay, but searches get no answer until it is.
    if (state == State::unavailable) return state;
    const auto before = choice.shown;
    choice.shown = GroupNearbyShown::no;
    if (state == State::active) {
        choice.shown = !group.has_room ? GroupNearbyShown::group_full
                       : desk_.set_group(choice.id, group.name.bytes.data(), group.name.size, group.rule)
                           ? GroupNearbyShown::yes : GroupNearbyShown::name_not_usable;
    }
    if (choice.shown != GroupNearbyShown::yes) desk_.group_off(choice.id);
    if (choice.shown != before) drop_queued();
    return state;
}

void GroupNearbyBoard::refresh() {
    if (!load() || !refresh_ || latest_ms_ < refresh_at_ms_) return;
    refresh_ = false;
    unread_ = false;
    bool gone = false;
    for (auto& choice : choices_) {
        if (choice.id == 0) continue;
        const auto state = apply(choice);
        if (state == State::unavailable) {
            refresh_ = unread_ = true;
            refresh_at_ms_ = latest_ms_ + timing_.retry_ms;
        }
        // Ended, forgotten or not this board's any more: the choice goes too.
        if (state == State::not_ours) {
            choice = {};
            gone = true;
        }
    }
    // If this fails, the next start checks the group again.
    if (gone) (void)save(choices_);
    // Who was removed from a group is kept as long as the group.
    for (std::size_t place = 0; place < kRemovedGroups; ++place) {
        const auto id = removed_.group_at(place);
        if (id == 0) continue;
        GroupNearbyPorts::Group group{};
        const auto state = ports_.group(id, group);
        if (state == State::not_ours) removed_.forget_group(id);
        if (state == State::unavailable) {
            refresh_ = true;
            refresh_at_ms_ = latest_ms_ + timing_.retry_ms;
        }
    }
}

// ---- the phone's session ----

void GroupNearbyBoard::forget_phone() {
    search_.stop();
    search_until_ms_ = 0;
    asker_.cancel();
    ask_ = {};
    drop_queued();
}

void GroupNearbyBoard::observe_phone(const DeviceNameAuthority& phone) {
    if (phone.phase == DeviceNamePhase::connected || phone.phase == DeviceNamePhase::ready) {
        if (had_owner_ && !same_owner(phone.context, owner_)) {
            forget_phone();
            desk_.reset();
            for (auto& choice : choices_) choice.shown = GroupNearbyShown::no;
            groups_changed();
        }
        owner_ = phone.context;
        had_owner_ = true;
        phone_forgotten_ = false;
        lost_ms_.reset();
        return;
    }
    if (!had_owner_ || phone_forgotten_) return;
    if (!lost_ms_) lost_ms_ = latest_ms_;
    if (phone.phase == DeviceNamePhase::revoked || latest_ms_ - *lost_ms_ >= timing_.phone_grace_ms) {
        forget_phone();
        phone_forgotten_ = true;
    }
}

void GroupNearbyBoard::service(const DeviceNameAuthority& phone) {
    (void)seen(phone.now_ms);
    observe_phone(phone);
    // The lists read just now: their groups are checked at once.
    if (!removed_read_ && removed_.service(latest_ms_)) {
        removed_read_ = true;
        groups_changed();
    }
    refresh();
    if (removed_read_) (void)removed_.service(latest_ms_);
    if (const auto group = ports_.admin_join(); group != 0) desk_.join_started(group);
    if (latest_ms_ >= blocked_at_ms_) {
        blocked_at_ms_ = latest_ms_ + timing_.blocked_check_ms;
        desk_.blocked_changed();
    }
    take_approval();
}

// ---- joiner ----

void GroupNearbyBoard::take_approval() {
    if (asker_.status(latest_ms_) != AskStatus::approved || ports_.join_running()) return;
    qr::DescriptorBytes invite{};
    qr::Descriptor d{};
    if (!asker_.take_invite(latest_ms_, invite)) return;
    drop_queued();
    if (!qr::verify_descriptor(invite, crypto_, d, qr::Route::approved)) {
        ask_.ended = GroupAskState::failed;
        return;
    }
    switch (ports_.join(invite)) {
    case GroupConfigurationStatus::ok:
        ask_.ended = GroupAskState::joining;
        ask_.group = d.group;
        ask_.admin = d.admin;
        break;
    case GroupConfigurationStatus::stale: ask_.ended = GroupAskState::already_member; break;
    case GroupConfigurationStatus::records_full: ask_.ended = GroupAskState::no_place; break;
    case GroupConfigurationStatus::refused:
        ask_.ended = ports_.place_free() ? GroupAskState::failed : GroupAskState::no_place;
        break;
    default: ask_.ended = GroupAskState::failed; break;
    }
}

// ---- admin ----

ApproveStatus GroupNearbyBoard::issue(GroupId group, const qr::ApprovedJoiner& joiner, std::uint64_t,
                                      qr::DescriptorBytes& out) {
    return ports_.approve(group, joiner, approving_, out);
}

void GroupNearbyBoard::withdraw(GroupId group) {
    drop_queued();
    ports_.withdraw(group);
}

// ---- radio ----

bool GroupNearbyBoard::on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
    now_ms = seen(now_ms);
    if (wire::is_group_frame(data, size)) {
        wire::GroupFrame frame{};
        if (wire::decode(data, size, frame) != wire::DecodeResult::ok) return true;
        switch (frame.type) {
        case wire::kGroupReplyType: (void)search_.on_reply(frame.reply); break;
        case wire::kJoinCheckType: asker_.on_check(frame.check, now_ms); break;
        case wire::kJoinRevealType: if (desk_.on_reveal(frame.reveal, now_ms)) ++counters_.cards; break;
        case wire::kJoinAnswerType: asker_.on_answer(frame.answer, now_ms); break;
        default: break;
        }
        return true;
    }
    wire::Frame frame{};
    if (wire::decode(data, size, frame) != wire::DecodeResult::ok) return false;
    if (frame.type == wire::FrameType::probe) {
        if ((frame.probe.ask & wire::kAskGroups) == 0) return false;
        ++counters_.probes;
        if (unread_) return (frame.probe.ask & wire::kAskPeople) == 0;
        const auto replies = responder_.on_probe(frame.probe, now_ms);
        for (std::size_t i = 0; i < replies.count; ++i) {
            queue(replies.at[i].frame, now_ms + replies.at[i].slot * timing_.slot_ms);
            ++counters_.answered;
        }
        return (frame.probe.ask & wire::kAskPeople) == 0;
    }
    if (frame.type != wire::FrameType::request || frame.request.kind != wire::RequestKind::join) return false;
    ++counters_.requests;
    if (const auto check = desk_.on_request(frame.request, now_ms)) {
        queue(*check, now_ms + timing_.check_after_ms);
        ++counters_.checks;
    }
    return true;
}

bool GroupNearbyBoard::next_frame(std::uint64_t now_ms, wire::AnswerBuffer& out, std::size_t& size) {
    now_ms = seen(now_ms);
    size = 0;
    Out* due = nullptr;
    for (auto& o : outbox_)
        if (o.size != 0 && now_ms >= o.due_ms + timing_.late_ms) o = {};
    for (auto& o : outbox_)
        if (o.size != 0 && o.due_ms <= now_ms && (due == nullptr || o.due_ms < due->due_ms)) due = &o;
    SentFrame sent{};
    if (due != nullptr) {
        size = due->size;
        std::copy_n(due->bytes.begin(), size, out.begin());
        *due = {};
    } else if (const auto answer = desk_.next_answer(now_ms)) {
        size = wire::encode(*answer, out.data(), out.size());
    } else if (asker_.next_frame(now_ms, sent)) {
        size = sent.size;
        std::copy_n(sent.bytes.begin(), size, out.begin());
    } else if (searching() && now_ms >= next_probe_ms_) {
        next_probe_ms_ = now_ms + timing_.probe_every_ms;
        auto probe = search_.next_probe(now_ms);
        if (!probe) return false;
        // Who asks, so a board that blocked this device stays silent (D-295).
        const auto filled = random_.fill(probe->asker_salt.data(), probe->asker_salt.size());
        if (!filled.ok() || filled.bytes_written != probe->asker_salt.size()) return false;
        probe->asker = reply_token(identity_, probe->id, probe->asker_salt);
        probe->has_asker = true;
        size = wire::encode(*probe, out.data(), out.size());
    }
    if (size == 0) return false;
    handed_ = epoch_;
    return true;
}

// ---- phone commands ----

GroupNearbyResult GroupNearbyBoard::execute(const DeviceNameContext& context, const GroupNearbyCommand& command) noexcept {
    // service() sees another owner's phone before its first command can.
    if (!had_owner_ || lost_ms_ || !same_owner(context, owner_)) return {command.operation, Status::unavailable};
    switch (command.operation) {
    case Op::discoverable: return discoverable(command);
    case Op::search: return search(command);
    case Op::read_found: return read_found(command);
    case Op::ask: return ask(command);
    case Op::ask_status: return ask_status();
    case Op::cancel_ask:
        asker_.cancel();
        ask_ = {};
        drop_queued();
        return {command.operation, Status::ok};
    case Op::read_request: return read_request(command);
    case Op::approve: return approve(command);
    case Op::deny: return deny(command);
    }
    return {command.operation, Status::refused};
}

GroupNearbyResult GroupNearbyBoard::serve(const GroupNearbyCommand& command) {
    switch (command.operation) {
    case Op::discoverable: return discoverable(command);
    case Op::read_request: return read_request(command);
    case Op::approve: return approve(command);
    case Op::deny: return deny(command);
    default: return {command.operation, Status::refused};
    }
}

std::optional<bool> GroupNearbyBoard::discoverable_now(GroupId group) const {
    if (!loaded_ || group == 0) return std::nullopt;
    return std::any_of(choices_.begin(), choices_.end(), [&](const Choice& c) { return c.id == group; });
}

JoinRequestId GroupNearbyBoard::waiting_request(std::size_t index) {
    const auto card = desk_.waiting(index, latest_ms_);
    return card ? card->id : 0;
}

GroupNearbyBoard::JoinState GroupNearbyBoard::join_state(JoinRequestId request) {
    const auto outcome = desk_.outcome(request, latest_ms_);
    switch (outcome.how) {
    case JoinOutcome::open: return JoinState::open;
    case JoinOutcome::denied: return JoinState::denied;
    case JoinOutcome::expired: return JoinState::expired;
    case JoinOutcome::replaced: return JoinState::replaced;
    case JoinOutcome::started: break;
    case JoinOutcome::unknown:
    case JoinOutcome::failed: return JoinState::failed;
    }
    if (ports_.admin_join() == outcome.group) return JoinState::open;
    GroupNearbyName name{};
    return ports_.member_name(outcome.group, outcome.device, name) ? JoinState::joined : JoinState::failed;
}

GroupNearbyResult GroupNearbyBoard::discoverable(const GroupNearbyCommand& command) {
    GroupNearbyResult result{command.operation, Status::ok};
    result.group = command.group;
    if (!load()) return {command.operation, Status::uncertain};
    const auto find = [&](GroupId id) {
        return std::find_if(choices_.begin(), choices_.end(), [&](const Choice& c) { return c.id == id; });
    };
    auto at = find(command.group);
    if (command.action == GroupNearbyAction::off && (at != choices_.end() || unsaved_)) {
        // Off at once, also when it cannot be kept. Off again tries once more.
        if (at != choices_.end()) *at = {};
        desk_.group_off(command.group);
        drop_queued();
        if (!save(choices_)) return {command.operation, Status::uncertain};
        return result;
    }
    if (command.action == GroupNearbyAction::on) {
        GroupNearbyPorts::Group group{};
        const auto state = ports_.group(command.group, group);
        if (state != State::active)
            return {command.operation, state == State::not_ours ? Status::missing : Status::unavailable};
        const auto size = wire::fitted_name_size(group.name.bytes.data(), group.name.size, wire::kGroupNameMaxBytes);
        if (!wire::valid_name(group.name.bytes.data(), size, wire::kGroupNameMaxBytes))
            return {command.operation, Status::invalid_name};
        if (at == choices_.end()) {
            at = find(0);
            if (at == choices_.end()) return {command.operation, Status::refused};
            auto next = choices_;
            next[static_cast<std::size_t>(at - choices_.begin())].id = command.group;
            if (!save(next)) return {command.operation, Status::uncertain};
            at->id = command.group;
        } else if (unsaved_ && !save(choices_)) {
            return {command.operation, Status::uncertain};
        }
        if (apply(*at) == State::unavailable) groups_changed();
    }
    result.on = at != choices_.end();
    if (result.on && !unread_) result.shown = at->shown;
    return result;
}

GroupNearbyResult GroupNearbyBoard::search(const GroupNearbyCommand& command) {
    drop_queued();
    search_until_ms_ = 0;
    if (command.action == GroupNearbyAction::on) {
        if (!search_.start()) return {command.operation, Status::unavailable};
        search_until_ms_ = latest_ms_ + timing_.search_ms;
        next_probe_ms_ = latest_ms_;
    } else {
        search_.stop();
    }
    GroupNearbyResult result{command.operation, Status::ok};
    result.searching = searching();
    return result;
}

GroupNearbyResult GroupNearbyBoard::read_found(const GroupNearbyCommand& command) {
    GroupNearbyResult result{command.operation, Status::ok};
    result.index = command.index;
    result.count = static_cast<std::uint8_t>(search_.heard_count());
    result.searching = searching();
    result.present = command.index < result.count;
    if (result.present) {
        const auto& group = search_.heard_group(command.index);
        result.token = group.token;
        result.rule = group.rule;
        result.name = text(group.name);
    }
    return result;
}

GroupNearbyResult GroupNearbyBoard::ask(const GroupNearbyCommand& command) {
    const auto running = asker_.status(latest_ms_);
    if (running == AskStatus::asking || running == AskStatus::code_ready || running == AskStatus::approved ||
        ports_.join_running()) return {command.operation, Status::busy};
    const wire::GroupReply* group = nullptr;
    for (std::size_t i = 0; i < search_.heard_count(); ++i)
        if (search_.heard_group(i).token == command.token) group = &search_.heard_group(i);
    if (group == nullptr) return {command.operation, Status::stale};
    if (!ports_.place_free()) return {command.operation, Status::full};
    const auto name = ports_.own_name();
    if (name.size == 0) return {command.operation, Status::invalid_name};
    if (!asker_.ask(*group, name.bytes.data(), name.size, latest_ms_)) return {command.operation, Status::refused};
    ask_ = {};
    ask_.token = group->token;
    ask_.rule = group->rule;
    // The search is over: its probes would only delay the request.
    search_until_ms_ = 0;
    GroupNearbyResult result{command.operation, Status::ok};
    result.token = command.token;
    return result;
}

GroupNearbyResult GroupNearbyBoard::ask_status() {
    GroupNearbyResult result{Op::ask_status, Status::ok};
    result.token = ask_.token;
    result.rule = ask_.rule;
    result.ask = ask_.ended;
    if (ask_.ended != GroupAskState::none) {
        result.group = ask_.group;
        result.admin = ask_.admin;
        return result;
    }
    switch (asker_.status(latest_ms_)) {
    case AskStatus::none: result.token = {}; result.rule = 0; break;
    case AskStatus::asking: result.ask = GroupAskState::asking; break;
    // Taken: this board still waits for another join of its own to finish.
    case AskStatus::approved: result.ask = GroupAskState::asking; break;
    case AskStatus::code_ready:
        result.ask = GroupAskState::code_ready;
        std::copy_n(asker_.code().begin(), result.code.size(), result.code.begin());
        break;
    case AskStatus::not_approved: result.ask = GroupAskState::not_approved; break;
    case AskStatus::no_answer: result.ask = GroupAskState::no_answer; break;
    case AskStatus::failed: result.ask = GroupAskState::failed; break;
    }
    if (result.ask == GroupAskState::asking || result.ask == GroupAskState::code_ready)
        result.seconds_left = seconds(asker_.remaining_ms(latest_ms_));
    return result;
}

GroupNearbyResult GroupNearbyBoard::read_request(const GroupNearbyCommand& command) {
    GroupNearbyResult result{command.operation, Status::ok};
    result.index = command.index;
    for (std::size_t i = 0; i < kWaitingJoins; ++i) if (desk_.waiting(i, latest_ms_)) ++result.count;
    const auto waiting = desk_.waiting(command.index, latest_ms_);
    if (!waiting) return result;
    result.present = true;
    result.request = waiting->id;
    result.group = waiting->group;
    std::copy_n(waiting->code.begin(), result.code.size(), result.code.begin());
    result.seconds_left = seconds(waiting->remaining_ms);
    result.removed_before = waiting->removed_before;
    // A listed device comes back under its listed name: that is what the admin
    // sees and approves.
    result.already_member = ports_.member_name(waiting->group, waiting->device, result.name);
    if (!result.already_member) result.name = text(waiting->name);
    return result;
}

GroupNearbyResult GroupNearbyBoard::approve(const GroupNearbyCommand& command) {
    std::optional<WaitingJoin> card{};
    for (std::size_t i = 0; i < kWaitingJoins && !card; ++i) {
        card = desk_.waiting(i, latest_ms_);
        if (card && card->id != command.request) card.reset();
    }
    if (!card) return {command.operation, Status::missing};
    GroupNearbyName name = command.name;
    if (name.size == 0 && !ports_.member_name(card->group, card->device, name)) name = text(card->name);
    approving_ = {reinterpret_cast<const char*>(name.bytes.data()), name.size};
    const auto status = desk_.approve(command.request, latest_ms_);
    approving_ = {};
    GroupNearbyResult result{command.operation, Status::ok};
    switch (status) {
    case ApproveStatus::ok: break;
    case ApproveStatus::busy: return {command.operation, Status::busy};
    case ApproveStatus::full: return {command.operation, Status::full};
    case ApproveStatus::not_found: return {command.operation, Status::missing};
    case ApproveStatus::invalid: return {command.operation, Status::invalid_name};
    case ApproveStatus::unavailable: return {command.operation, Status::unavailable};
    }
    ++counters_.approved;
    result.request = command.request;
    result.group = card->group;
    return result;
}

GroupNearbyResult GroupNearbyBoard::deny(const GroupNearbyCommand& command) {
    GroupNearbyResult result{command.operation, Status::missing};
    for (std::size_t i = 0; i < kWaitingJoins; ++i) {
        const auto card = desk_.waiting(i, latest_ms_);
        if (!card || card->id != command.request) continue;
        if (!desk_.deny(command.request, latest_ms_)) return result;
        ++counters_.denied;
        result.status = Status::ok;
        result.request = card->id;
        result.group = card->group;
        return result;
    }
    return result;
}

}  // namespace opentrail::companion::discovery
