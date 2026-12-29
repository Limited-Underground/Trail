#include "opentrail/group_nearby.hpp"

#include <algorithm>

namespace opentrail::companion::discovery {
namespace {

template <std::size_t N>
bool fill(security::SecureRandomSource& random, std::array<std::uint8_t, N>& out) {
    if (random.state() != security::EntropyState::ready) return false;
    const auto result = random.fill(out.data(), out.size());
    return result.ok() && result.bytes_written == out.size();
}

bool within(std::uint64_t at, std::uint64_t now_ms, std::uint64_t window_ms) {
    return at <= now_ms && now_ms - at < window_ms;
}

template <std::size_t Max>
bool fit_name(const std::uint8_t* bytes, std::size_t size, wire::Name<Max>& out) {
    out = {};
    // The whole input must be valid, not only the part that fits.
    if (bytes == nullptr || !wire::valid_name(bytes, size, size)) return false;
    const auto fit = wire::fitted_name_size(bytes, size, Max);
    if (!wire::valid_name(bytes, fit, Max)) return false;
    out.size = static_cast<std::uint8_t>(fit);
    std::copy_n(bytes, fit, out.bytes.begin());
    return true;
}

bool same_frame(const SentFrame& a, const SentFrame& b) {
    return a.size == b.size && std::equal(a.bytes.begin(), a.bytes.begin() + a.size, b.bytes.begin());
}

wire::JoinPrefix key_prefix(const wire::JoinKey& key) {
    wire::JoinPrefix out{};
    std::copy_n(key.begin(), out.size(), out.begin());
    return out;
}

// The bytes every approved invite starts with.
constexpr std::array<std::uint8_t, kInviteConstantBytes> kInviteConstant{
    'O', 'T', 'G', 'Q', 1, static_cast<std::uint8_t>(qr::Route::approved),
    static_cast<std::uint8_t>(identity::roster::Role::member), 0};

}  // namespace

// ---- GroupResponder ----

bool GroupResponder::shows(GroupId group, const std::uint8_t* name, std::size_t size, std::uint8_t rule) const {
    wire::Name<wire::kGroupNameMaxBytes> fitted{};
    return group != 0 && fit_name(name, size, fitted) &&
           std::any_of(groups_.begin(), groups_.end(), [&](const Group& g) {
               return g.id == group && g.rule == rule && g.name == fitted;
           });
}

bool GroupResponder::set_group(GroupId group, const std::uint8_t* name, std::size_t size, std::uint8_t rule) {
    wire::Name<wire::kGroupNameMaxBytes> fitted{};
    if (group == 0 || rule > 2 || !fit_name(name, size, fitted)) {
        clear_group(group);
        return false;
    }
    Group* place = nullptr;
    for (auto& g : groups_) {
        if (g.id == group) { place = &g; break; }
        if (g.id == 0 && place == nullptr) place = &g;
    }
    if (place == nullptr) return false;
    if (place->id != group) {
        *place = {};
    } else if (!shows(group, name, size, rule)) {
        forget(static_cast<std::size_t>(place - groups_.data()));
    }
    place->id = group;
    place->rule = rule;
    place->name = fitted;
    return true;
}

void GroupResponder::clear_group(GroupId group) {
    if (group == 0) return;
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        if (groups_[i].id != group) continue;
        forget(i);
        groups_[i] = {};
    }
}

void GroupResponder::forget(std::size_t index) {
    for (auto& r : recent_) {
        if (r.group != index + 1) continue;
        wipe(r.hidden);
        r = {};
    }
}

wire::GroupReply GroupResponder::frame_of(const Kept& kept) const {
    const auto& group = groups_[kept.group - 1U];
    wire::GroupReply frame{};
    frame.probe = kept.probe;
    frame.salt = kept.salt;
    frame.token = kept.token;
    frame.rule = group.rule;
    frame.name = group.name;
    return frame;
}

bool GroupResponder::has_group(GroupId group) const {
    return group != 0 && std::any_of(groups_.begin(), groups_.end(), [&](const Group& g) { return g.id == group; });
}

bool GroupResponder::live(const Kept& r, std::uint64_t now_ms) const {
    return r.group != 0 && within(r.sent_ms, now_ms, limits_.recent_ms);
}

unsigned GroupResponder::count(std::uint64_t now_ms, bool firsts_only) const {
    unsigned n = 0;
    for (const auto& s : sent_)
        if (s.used && within(s.at, now_ms, limits_.window_ms) && (!firsts_only || s.first)) ++n;
    return n;
}

void GroupResponder::record(std::uint64_t now_ms, bool first) {
    sent_[next_sent_] = {now_ms, true, first};
    next_sent_ = (next_sent_ + 1) % sent_.size();
}

bool GroupResponder::draw_slot(std::uint8_t& slot) {
    const unsigned slots = std::max(1U, std::min(limits_.slots, 256U));
    const unsigned limit = 256U - 256U % slots;  // unbiased
    for (int tries = 0; tries < 16; ++tries) {
        std::array<std::uint8_t, 1> byte{};
        if (!fill(random_, byte)) return false;
        if (byte[0] < limit) { slot = static_cast<std::uint8_t>(byte[0] % slots); return true; }
    }
    return false;
}

bool GroupResponder::answer(std::size_t index, const wire::Probe& probe, std::uint64_t now_ms, Reply& out) {
    auto& group = groups_[index];
    const unsigned cap = std::min<unsigned>(limits_.per_window, kMaxRepliesPerWindow);
    const unsigned total = count(now_ms, false);
    if (total >= cap) return false;
    for (auto& r : recent_) {
        if (!live(r, now_ms) || r.group != index + 1 || r.probe != probe.id) continue;
        // The same search again: quiet if it heard this group, otherwise the
        // very same reply (nothing new to link).
        if (r.repeats >= limits_.repeats_per_probe || heard(probe.heard, r.probe, r.token) ||
            !draw_slot(out.slot)) return false;
        ++r.repeats;
        record(now_ms, false);
        out.frame = frame_of(r);
        return true;
    }
    const unsigned general = cap > limits_.reserve ? cap - limits_.reserve : 0;
    if (count(now_ms, true) >= general) return false;
    if (group.last_first_ms && now_ms - *group.last_first_ms < limits_.gap_ms) return false;
    Kept sent{};
    if (!fill(random_, sent.salt) || !fill(random_, sent.hidden) || !draw_slot(out.slot)) return false;
    sent.group = static_cast<std::uint8_t>(index + 1);
    sent.sent_ms = now_ms;
    sent.probe = probe.id;
    sent.token = group_token(identity_, probe.id, sent.salt, sent.hidden);
    // At most 30 first replies an hour, so a live one is never pushed out.
    auto* place = &recent_[0];
    for (auto& r : recent_) {
        if (!live(r, now_ms)) { place = &r; break; }
        if (r.sent_ms < place->sent_ms) place = &r;
    }
    *place = sent;
    group.last_first_ms = now_ms;
    record(now_ms, true);
    out.frame = frame_of(sent);
    return true;
}

GroupResponder::Replies GroupResponder::on_probe(const wire::Probe& probe, std::uint64_t now_ms) {
    Replies out{};
    now_ms = latest_ms_ = seen(now_ms);
    if ((probe.ask & wire::kAskGroups) == 0) return out;
    // Never an answer to a device this admin blocked; it spends no budget.
    if (probe.has_asker && policy_.blocked(probe.id, probe.asker_salt, probe.asker)) return out;
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        const auto index = (first_group_ + i) % groups_.size();
        if (groups_[index].id != 0 && answer(index, probe, now_ms, out.at[out.count])) ++out.count;
    }
    first_group_ = (first_group_ + 1) % groups_.size();
    return out;
}

std::optional<SentGroupReply> GroupResponder::recent(const wire::Token& token, std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    for (const auto& r : recent_) if (live(r, now_ms) && r.token == token)
        return SentGroupReply{groups_[r.group - 1U].id, frame_of(r), r.hidden};
    return std::nullopt;
}

void GroupResponder::reset() {
    for (auto& r : recent_) wipe(r.hidden);
    groups_ = {};
    recent_ = {};
    first_group_ = 0;
}

// ---- GroupJoinDesk ----

std::uint64_t GroupJoinDesk::observe(std::uint64_t now_ms) {
    latest_ms_ = std::max(latest_ms_, now_ms);
    expire(latest_ms_);
    return latest_ms_;
}

void GroupJoinDesk::clear(Entry& entry) {
    wipe(entry.secret);
    wipe(entry.key);
    wipe(entry.hidden);
    entry = {};
}

void GroupJoinDesk::retire(Entry& entry) {
    wipe(entry.secret);
    wipe(entry.key);
    wipe(entry.hidden);
    entry.state = State::done;
}

void GroupJoinDesk::note(const Entry& entry, JoinOutcome how) {
    if (entry.state != State::shown && entry.state != State::issuing && entry.state != State::approved) return;
    for (const auto& o : over_) if (o.id == entry.id) return;
    over_[next_over_] = {entry.id, {how, entry.group, {entry.probe, entry.request.own_salt, entry.request.own}}};
    next_over_ = (next_over_ + 1) % over_.size();
}

GroupJoinDesk::Outcome GroupJoinDesk::outcome(JoinRequestId id, std::uint64_t now_ms) {
    (void)observe(now_ms);
    if (id == 0) return {};
    for (const auto& o : over_) if (o.id == id) return o.outcome;
    for (const auto& e : entries_)
        if (e.id == id && (e.state == State::shown || e.state == State::issuing || e.state == State::approved))
            return {JoinOutcome::open, e.group, {}};
    return {};
}

bool GroupJoinDesk::draw_id(JoinRequestId& id) {
    std::array<std::uint8_t, sizeof(JoinRequestId)> bytes{};
    if (!fill(random_, bytes)) return false;
    id = 0;
    for (const auto b : bytes) id = id << 8U | b;
    return id != 0 && std::none_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.id == id; });
}

bool GroupJoinDesk::set_group(GroupId group, const std::uint8_t* name, std::size_t size, std::uint8_t rule) {
    if (responder_.shows(group, name, size, rule)) return true;
    const bool ok = responder_.set_group(group, name, size, rule);
    end_requests(group, ok ? JoinOutcome::replaced : JoinOutcome::failed);
    return ok;
}

void GroupJoinDesk::expire(std::uint64_t now_ms) {
    for (auto& e : entries_) {
        if (e.state == State::empty) continue;
        if (now_ms >= e.deadline_ms) {
            note(e, JoinOutcome::expired);
            retire(e);
        }
        if (e.state == State::done && now_ms >= e.remembered_ms) clear(e);
    }
}

std::optional<wire::JoinCheck> GroupJoinDesk::on_request(const wire::Request& request, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    if (request.kind != wire::RequestKind::join) return std::nullopt;
    SentFrame sent{};
    if (!as_sent(request, sent)) return std::nullopt;
    // One check per request, however often it is heard and whatever became of
    // it: a second key for the same request would be a free try at the code.
    // Before the reply is looked up: the check can be asked for again as long
    // as the request lives, which may be longer than the reply.
    for (auto& e : entries_) {
        if (e.state == State::empty || !same_frame(e.request_sent, sent)) continue;
        if (e.state != State::checked || now_ms < e.next_check_ms) return std::nullopt;
        e.next_check_ms = now_ms + limits_.again_ms;
        return e.check;
    }
    const auto reply = responder_.recent(request.target, now_ms);
    if (!reply || reply->frame.mode != wire::JoinMode::approved) return std::nullopt;
    if (policy_.blocked(reply->frame.probe, request.own_salt, request.own)) return std::nullopt;
    std::size_t waiting = 0, unrevealed = 0;
    Entry* place = nullptr;
    for (auto& e : entries_) {
        if (e.state == State::empty && place == nullptr) place = &e;
        const bool holds = e.state == State::checked && within(e.started_ms, now_ms, limits_.reveal_ms);
        if (holds || e.state == State::shown) ++waiting;
        if (holds && e.group == reply->group) ++unrevealed;
    }
    std::optional<std::uint64_t>* taken = nullptr;
    unsigned recent = 0;
    for (auto& t : taken_) {
        if (t && within(*t, now_ms, limits_.window_ms)) ++recent;
        else if (taken == nullptr) taken = &t;
    }
    if (place == nullptr || taken == nullptr || recent >= limits_.new_per_window || waiting >= kWaitingJoins ||
        unrevealed >= limits_.unrevealed_per_group) return std::nullopt;
    Entry e{};
    if (!draw_id(e.id) || !fill(random_, e.secret) || !join_public_key(e.secret, e.check.key) || !as_sent(reply->frame, e.reply)) {
        clear(e);
        return std::nullopt;
    }
    e.check.joiner = request.own;
    e.check.request_hash = request_hash(sent);
    (void)as_sent(e.check, e.check_sent);
    e.state = State::checked;
    e.group = reply->group;
    e.probe = reply->frame.probe;
    e.hidden = reply->hidden;
    e.request = request;
    e.request_sent = sent;
    e.started_ms = now_ms;
    e.deadline_ms = e.remembered_ms = now_ms + limits_.request_ms;
    e.next_check_ms = now_ms + limits_.again_ms;
    // Counted here, not when a card appears: whoever asks can work out the code
    // before revealing, and drop the tries that do not match.
    *taken = now_ms;
    *place = e;
    wipe(e.secret);
    wipe(e.hidden);
    return place->check;
}

std::optional<JoinRequestId> GroupJoinDesk::on_reveal(const wire::JoinReveal& reveal, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    std::size_t shown = 0;
    for (const auto& e : entries_) if (e.state == State::shown) ++shown;
    for (auto& e : entries_) {
        if (e.state == State::empty || e.state == State::done || e.request.own != reveal.joiner ||
            reveal.check_key != key_prefix(e.check.key)) continue;
        if (!same_bytes(join_commitment(e.request.target, e.request.own, e.request.own_salt, reveal.key),
                        e.request.nonce)) continue;
        if (e.state == State::approved || e.state == State::denied) {
            // Still waiting for it: the same answer again.
            if (now_ms >= e.answered_ms + limits_.again_ms) e.answer_due = true;
            return std::nullopt;
        }
        if (e.state != State::checked || shown >= kWaitingJoins) return std::nullopt;
        SentFrame sent{};
        (void)as_sent(reveal, sent);
        const auto transcript = join_transcript(e.reply, e.request_sent, e.check_sent, sent);
        const bool ok = join_answer_key(e.secret, reveal.key, transcript, e.key);
        wipe(e.secret);
        if (!ok) {
            retire(e);
            return std::nullopt;
        }
        e.code = join_code(transcript);
        e.removed_before = policy_.removed_before(e.group, e.probe, e.request.own_salt, e.request.own);
        e.order = next_order_++;
        e.state = State::shown;
        return e.id;
    }
    return std::nullopt;
}

std::optional<WaitingJoin> GroupJoinDesk::waiting(std::size_t index, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    std::uint32_t after = 0;
    const Entry* found = nullptr;
    for (std::size_t i = 0; i <= index; ++i) {
        found = nullptr;
        for (const auto& e : entries_)
            if (e.state == State::shown && e.order > after && (found == nullptr || e.order < found->order)) found = &e;
        if (found == nullptr) return std::nullopt;
        after = found->order;
    }
    return WaitingJoin{found->id, found->group, found->request.name, found->code,
                       static_cast<std::uint32_t>(found->deadline_ms - now_ms), found->removed_before,
                       {found->probe, found->request.own_salt, found->request.own}};
}

GroupJoinDesk::Entry* GroupJoinDesk::find(JoinRequestId id, State state) {
    for (auto& e : entries_) if (e.state == state && e.id == id) return &e;
    return nullptr;
}

// Seals the one answer this request gets, and forgets its key.
bool GroupJoinDesk::finish(Entry& e, JoinVerdict verdict, const std::uint8_t* body, std::size_t size,
                           std::uint64_t now_ms) {
    const bool ok = seal_answer(e.key, verdict, e.request.own, body, size, e.answer);
    wipe(e.key);
    wipe(e.hidden);
    if (!ok) {
        note(e, JoinOutcome::failed);
        retire(e);
        return false;
    }
    e.state = verdict == JoinVerdict::invite ? State::approved : State::denied;
    e.answers = 0;
    e.answer_due = false;
    e.next_answer_ms = now_ms;
    return true;
}

ApproveStatus GroupJoinDesk::approve(JoinRequestId id, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    auto* e = find(id, State::shown);
    if (e == nullptr) return ApproveStatus::not_found;
    if (policy_.blocked(e->probe, e->request.own_salt, e->request.own)) {
        note(*e, JoinOutcome::failed);
        retire(*e);
        return ApproveStatus::not_found;
    }
    // One in all groups: the board runs one join at a time, and a second
    // invite would run out while it waits.
    for (const auto& other : entries_)
        if (other.state == State::approved || other.state == State::issuing) return ApproveStatus::busy;
    const qr::ApprovedJoiner joiner{e->probe, e->request.own_salt, e->request.own};
    qr::DescriptorBytes invite{};
    const auto group = e->group;
    e->state = State::issuing;
    const auto status = issuer_.issue(group, joiner, now_ms, invite);
    // The call may have ended this request: then nothing may be sealed, and an
    // invite that was made is taken back.
    e = find(id, State::issuing);
    if (e == nullptr) {
        if (status == ApproveStatus::ok) issuer_.withdraw(group);
        return ApproveStatus::not_found;
    }
    e->state = State::shown;
    if (status != ApproveStatus::ok) return status;
    std::array<std::uint8_t, wire::kJoinBodyMaxBytes> body{};
    const bool fits = invite.size > kInviteConstantBytes &&
                      invite.size - kInviteConstantBytes + sizeof(HiddenValue) <= body.size() &&
                      std::equal(kInviteConstant.begin(), kInviteConstant.end(), invite.bytes.begin());
    if (!fits) {
        issuer_.withdraw(group);
        return ApproveStatus::invalid;
    }
    std::copy(e->hidden.begin(), e->hidden.end(), body.begin());
    std::copy(invite.bytes.begin() + kInviteConstantBytes, invite.bytes.begin() + invite.size,
              body.begin() + sizeof(HiddenValue));
    const auto size = sizeof(HiddenValue) + invite.size - kInviteConstantBytes;
    const bool sealed = finish(*e, JoinVerdict::invite, body.data(), size, now_ms);
    wipe(body);
    if (!sealed) {
        issuer_.withdraw(group);
        return ApproveStatus::invalid;
    }
    // The answer lives as long as its invite; the request stays remembered.
    e->deadline_ms = now_ms + qr::kInviteMs;
    e->remembered_ms = std::max(e->remembered_ms, e->deadline_ms);
    return ApproveStatus::ok;
}

bool GroupJoinDesk::deny(JoinRequestId id, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    auto* e = find(id, State::shown);
    if (e == nullptr) return false;
    note(*e, JoinOutcome::denied);
    return finish(*e, JoinVerdict::not_approved, nullptr, 0, now_ms);
}

void GroupJoinDesk::join_started(GroupId group) {
    for (auto& e : entries_) {
        if (e.state != State::approved || e.group != group) continue;
        note(e, JoinOutcome::started);
        retire(e);
    }
}

void GroupJoinDesk::group_off(GroupId group) {
    responder_.clear_group(group);
    end_requests(group, JoinOutcome::failed);
}

void GroupJoinDesk::end_requests(GroupId group, JoinOutcome how) {
    bool approved = false;
    for (auto& e : entries_) {
        if (e.state == State::empty || e.group != group) continue;
        approved |= e.state == State::approved;
        note(e, how);
        clear(e);
    }
    // Last: the call may lead back here.
    if (approved) issuer_.withdraw(group);
}

void GroupJoinDesk::blocked_changed() {
    for (auto& e : entries_) {
        if (e.state == State::empty || !policy_.blocked(e.probe, e.request.own_salt, e.request.own)) continue;
        const bool approved = e.state == State::approved;
        const auto group = e.group;
        note(e, JoinOutcome::failed);
        // Remembered, not cleared: a copy must not become a new request if the
        // device is unblocked at once.
        retire(e);
        if (approved) issuer_.withdraw(group);
    }
}

std::optional<wire::JoinAnswer> GroupJoinDesk::next_answer(std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    for (auto& e : entries_) {
        if (e.state != State::approved && e.state != State::denied) continue;
        const bool scheduled = e.answers < limits_.quick_copies && now_ms >= e.next_answer_ms;
        if (!scheduled && !e.answer_due) continue;
        if (scheduled) {
            ++e.answers;
            e.next_answer_ms = now_ms + limits_.repeat_ms;
        }
        e.answer_due = false;
        e.answered_ms = now_ms;
        return e.answer;
    }
    return std::nullopt;
}

void GroupJoinDesk::reset() {
    // The limit stays: a reset must not hand out more tries.
    bool approved = false;
    GroupId group = 0;
    for (auto& e : entries_) {
        if (e.state == State::approved) { approved = true; group = e.group; }
        note(e, JoinOutcome::failed);
        clear(e);
    }
    responder_.reset();
    if (approved) issuer_.withdraw(group);
}

// ---- GroupSearch ----

bool GroupSearch::start() {
    stop();
    searching_ = prober_.start(wire::kAskGroups);
    return searching_;
}

void GroupSearch::stop() {
    if (searching_) prober_.stop();
    searching_ = false;
    filter_ = {};
    heard_ = {};
    count_ = 0;
}

std::optional<wire::Probe> GroupSearch::next_probe(std::uint64_t now_ms) {
    if (!searching_) return std::nullopt;
    auto probe = prober_.next_probe(now_ms);
    if (probe) probe->heard = filter_;
    return probe;
}

bool GroupSearch::on_reply(const wire::GroupReply& reply) {
    if (!searching_ || reply.probe != prober_.probe_id() || count_ == heard_.size()) return false;
    for (std::size_t i = 0; i < count_; ++i) if (heard_[i].token == reply.token) return false;
    heard_[count_++] = reply;
    mark_heard(filter_, reply.probe, reply.token);
    return true;
}

// ---- GroupJoinAsker ----

std::uint64_t GroupJoinAsker::observe(std::uint64_t now_ms) {
    latest_ms_ = std::max(latest_ms_, now_ms);
    if (latest_ms_ >= deadline_ms_) {
        if (status_ == AskStatus::asking || status_ == AskStatus::code_ready) end(AskStatus::no_answer);
        // Nobody took the invite in time: the admin's board has dropped it.
        if (status_ == AskStatus::approved) end(AskStatus::failed);
    }
    return latest_ms_;
}

void GroupJoinAsker::end(AskStatus status) {
    wipe(secret_);
    wipe(key_);
    code_ = {};
    status_ = status;
    if (status != AskStatus::approved) invite_ = {};
}

void GroupJoinAsker::cancel() { end(AskStatus::none); }

bool GroupJoinAsker::ask(const wire::GroupReply& group, const std::uint8_t* name, std::size_t size,
                         std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    if (status_ == AskStatus::asking || status_ == AskStatus::code_ready || status_ == AskStatus::approved ||
        group.mode != wire::JoinMode::approved) return false;
    cancel();
    wire::Request request{};
    request.kind = wire::RequestKind::join;
    request.target = group.token;
    if (!fit_name(name, size, request.name) || !as_sent(group, reply_sent_) || !fill(random_, request.own_salt) ||
        !fill(random_, secret_) || !join_public_key(secret_, public_)) {
        wipe(secret_);
        return false;
    }
    request.own = reply_token(identity_, group.probe, request.own_salt);
    request.nonce = join_commitment(request.target, request.own, request.own_salt, public_);
    (void)as_sent(request, request_sent_);
    request_ = request;
    group_ = group;
    status_ = AskStatus::asking;
    deadline_ms_ = now_ms + limits_.request_ms;
    next_ms_ = now_ms;
    return true;
}

void GroupJoinAsker::on_check(const wire::JoinCheck& check, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    // Only the first check: answering a second one would let whoever sends
    // them try keys until the two codes agree.
    if (status_ != AskStatus::asking || check.joiner != request_.own ||
        !same_bytes(check.request_hash, request_hash(request_sent_))) return;
    wire::JoinReveal reveal{};
    reveal.joiner = request_.own;
    reveal.check_key = key_prefix(check.key);
    reveal.key = public_;
    SentFrame check_sent{};
    (void)as_sent(check, check_sent);
    (void)as_sent(reveal, reveal_sent_);
    const auto transcript = join_transcript(reply_sent_, request_sent_, check_sent, reveal_sent_);
    const bool ok = join_answer_key(secret_, check.key, transcript, key_);
    wipe(secret_);
    if (!ok) {
        end(AskStatus::failed);
        return;
    }
    code_ = join_code(transcript);
    status_ = AskStatus::code_ready;
    // The admin's 5 minutes start at its check; a little more for the answer.
    deadline_ms_ = now_ms + limits_.request_ms + limits_.answer_grace_ms;
    reveals_ = 0;
    next_ms_ = now_ms;
}

bool GroupJoinAsker::accept_invite(const std::array<std::uint8_t, wire::kJoinBodyMaxBytes>& body, std::size_t size) {
    if (size <= sizeof(HiddenValue)) return false;
    HiddenValue hidden{};
    std::copy_n(body.begin(), hidden.size(), hidden.begin());
    qr::DescriptorBytes invite{};
    invite.size = kInviteConstantBytes + size - hidden.size();
    std::copy(kInviteConstant.begin(), kInviteConstant.end(), invite.bytes.begin());
    std::copy(body.begin() + hidden.size(), body.begin() + size, invite.bytes.begin() + kInviteConstantBytes);
    qr::Descriptor d{};
    if (!qr::verify_descriptor(invite, crypto_, d, qr::Route::approved) || d.admin == identity_) return false;
    // The admin whose reply was picked, and what the person saw and agreed to.
    if (!same_bytes(group_token(d.admin, group_.probe, group_.salt, hidden), group_.token)) return false;
    wire::Name<wire::kGroupNameMaxBytes> name{};
    if (!fit_name(d.label.data(), d.label_bytes, name) || !(name == group_.name) ||
        static_cast<std::uint8_t>(d.rule) != group_.rule || policy_.blocked_key(d.admin)) return false;
    invite_ = invite;
    return true;
}

void GroupJoinAsker::on_answer(const wire::JoinAnswer& answer, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    if (status_ != AskStatus::code_ready || answer.joiner != request_.own) return;
    std::array<std::uint8_t, wire::kJoinBodyMaxBytes> body{};
    std::size_t size = 0;
    const auto verdict = answer.sealed_size == wire::kJoinTagBytes ? JoinVerdict::not_approved : JoinVerdict::invite;
    // One that does not open is someone else's: the request goes on.
    if (!open_answer(key_, verdict, answer, body, size)) return;
    if (verdict == JoinVerdict::not_approved) {
        end(AskStatus::not_approved);
    } else {
        end(accept_invite(body, size) ? AskStatus::approved : AskStatus::failed);
        deadline_ms_ = now_ms + qr::kInviteMs;
    }
    wipe(body);
}

bool GroupJoinAsker::next_frame(std::uint64_t now_ms, SentFrame& out) {
    now_ms = observe(now_ms);
    if (now_ms < next_ms_) return false;
    if (status_ == AskStatus::asking) {
        out = request_sent_;
        next_ms_ = now_ms + limits_.repeat_ms;
        return true;
    }
    if (status_ != AskStatus::code_ready) return false;
    out = reveal_sent_;
    ++reveals_;
    next_ms_ = now_ms + (reveals_ < limits_.quick_copies ? limits_.repeat_ms : limits_.slow_reveal_ms);
    return true;
}

AskStatus GroupJoinAsker::status(std::uint64_t now_ms) {
    (void)observe(now_ms);
    return status_;
}

bool GroupJoinAsker::take_invite(std::uint64_t now_ms, qr::DescriptorBytes& out) {
    (void)observe(now_ms);
    if (status_ != AskStatus::approved || invite_.size == 0) return false;
    out = invite_;
    cancel();
    return true;
}

}  // namespace opentrail::companion::discovery
