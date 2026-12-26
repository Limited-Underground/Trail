#include "opentrail/direct_conversation_owner.hpp"

#include <algorithm>
#include <limits>

namespace opentrail::companion {
namespace {

using KvError = persistence::PersistentKvBackendError;
constexpr auto kPartition = persistence::kPersistentKvPartitionLabel;
constexpr std::array<std::uint8_t, 4> kFormat{'O', 'T', 'D', '2'};
constexpr std::array<std::uint8_t, 4> kLegacyFormat{'O', 'T', 'D', '1'};
constexpr std::size_t kHeaderBytes = 16;
constexpr std::size_t kRecordBytes = 81;

bool nonzero(const DirectIdentity& value) {
    return value != DirectIdentity{};
}

void put_u64(std::uint8_t* out, std::uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) {
        out[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

std::uint64_t get_u64(const std::uint8_t* in) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(in[i]) << (8 * i);
    }
    return value;
}

bool same_ticket(const SelectedEnrollmentRequest& a, const SelectedEnrollmentRequest& b) {
    const auto& x = a.authority;
    const auto& y = b.authority;
    if (x.device != y.device || x.runtime != y.runtime || x.owner != y.owner ||
        x.owner_generation != y.owner_generation ||
        x.transport_generation != y.transport_generation ||
        x.controller != y.controller || x.session_nonce != y.session_nonce) return false;
    return a.connection_handle == b.connection_handle && a.delivery_token == b.delivery_token &&
           a.exchange_id == b.exchange_id && a.admitted_ms == b.admitted_ms &&
           a.deadline_ms == b.deadline_ms && a.role == b.role &&
           a.pairing_code == b.pairing_code;
}

}  // namespace

bool DirectConversationOwner::valid(const DirectBinding& binding) {
    return nonzero(binding.peer) && nonzero(binding.scope);
}

DirectConversationOwner::Bytes DirectConversationOwner::encode(
    const Records& records, std::uint64_t sequence) {
    static_assert(kCatalogBytes == kHeaderBytes + (kConversations + kBlocked) * kRecordBytes);
    Bytes bytes{};
    std::copy(kFormat.begin(), kFormat.end(), bytes.begin());
    put_u64(bytes.data() + 4, sequence);
    for (std::size_t i = 0; i < records.size(); ++i) {
        const Record& record = records[i];
        auto* out = bytes.data() + kHeaderBytes + i * kRecordBytes;
        out[0] = static_cast<std::uint8_t>(record.state);
        std::copy(record.binding.peer.begin(), record.binding.peer.end(), out + 1);
        std::copy(record.binding.scope.begin(), record.binding.scope.end(), out + 33);
        put_u64(out + 65, record.session);
        put_u64(out + 73, record.generation);
    }
    return bytes;
}

bool DirectConversationOwner::decode(const Bytes& bytes, Records& records,
                                     std::uint64_t& sequence, bool& legacy) {
    legacy = std::equal(kLegacyFormat.begin(), kLegacyFormat.end(), bytes.begin());
    if ((!legacy && !std::equal(kFormat.begin(), kFormat.end(), bytes.begin())) ||
        std::any_of(bytes.begin() + 12, bytes.begin() + kHeaderBytes,
                    [](std::uint8_t value) { return value != 0; })) return false;
    sequence = get_u64(bytes.data() + 4);
    if (sequence > std::numeric_limits<std::uint32_t>::max()) return false;
    std::size_t conversations = 0;
    std::size_t blocks = 0;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const auto* in = bytes.data() + kHeaderBytes + i * kRecordBytes;
        if (in[0] > static_cast<std::uint8_t>(State::retiring_replaced)) return false;
        auto& record = records[i];
        record.state = static_cast<State>(in[0]);
        std::copy_n(in + 1, record.binding.peer.size(), record.binding.peer.begin());
        std::copy_n(in + 33, record.binding.scope.size(), record.binding.scope.begin());
        record.session = get_u64(in + 65);
        record.generation = get_u64(in + 73);
        if (record.state == State::empty) {
            if (nonzero(record.binding.peer) || nonzero(record.binding.scope) ||
                record.session || record.generation) return false;
            continue;
        }
        if (!nonzero(record.binding.peer) || record.generation > sequence ||
            ((record.session == 0) != (record.generation == 0))) return false;
        if (!legacy && (record.state == State::blocked) != (i >= kConversations)) return false;
        if (record.state == State::blocked) {
            if (nonzero(record.binding.scope) || record.generation) return false;
        } else {
            if (!valid(record.binding) ||
                (record.state == State::local_accepted && record.generation)) return false;
            ++conversations;
        }
        if (record.state == State::blocked || record.state == State::retiring_block) ++blocks;
        for (std::size_t previous = 0; previous < i; ++previous) {
            const auto& other = records[previous];
            // A replaced row and the chat that replaced it share the peer (never the scope).
            const bool replacement = (other.state == State::retiring_replaced) != (record.state == State::retiring_replaced);
            if (other.state != State::empty &&
                ((other.binding.peer == record.binding.peer && !replacement) ||
                 (nonzero(record.binding.scope) && other.binding.scope == record.binding.scope))) {
                return false;
            }
        }
    }
    if (conversations > kConversations || blocks > kBlocked) return false;
    if (legacy) {
        // OTD1 could place a block or a conversation in any row. It predated
        // durable scoped journals, so its rows can be assigned once on import.
        Records separated{};
        std::size_t conversation = 0;
        std::size_t block = kConversations;
        for (const auto& record : records) {
            if (record.state == State::empty) continue;
            separated[record.state == State::blocked ? block++ : conversation++] = record;
        }
        records = separated;
    }
    return true;
}

bool DirectConversationOwner::load() {
    if (loaded_) return healthy_;
    loaded_ = true;
    if (ended_ != nullptr) (void)ended_->load();
    Bytes bytes{};
    std::size_t size = 0;
    const auto result = backend_.read_blob(kPartition, kNamespace, kCatalogKey,
                                           bytes.data(), bytes.size(), size);
    if (result == KvError::not_found && size == 0) {
        healthy_ = true;
        if (trust_ != nullptr) (void)trust_->load();
        return true;
    }
    bool legacy = false;
    if (result != KvError::none || size != bytes.size() ||
        !decode(bytes, records_, sequence_, legacy)) return false;
    healthy_ = true;
    if (legacy && !save()) return false;
    seed_trust();
    // I-323: an End or Block that cannot finish yet (its packet lanes or scope
    // not available on this boot) stays ending and is finished later; only a
    // failed catalog save makes the catalog unhealthy.
    (void)finish_pending_retirements();
    return healthy_;
}

bool DirectConversationOwner::retirement_pending() const {
    if (!healthy()) return false;
    for (std::size_t slot = 0; slot < kConversations; ++slot) {
        const auto state = records_[slot].state;
        if (state == State::retiring_end || state == State::retiring_block || state == State::retiring_replaced)
            return true;
    }
    return false;
}

bool DirectConversationOwner::finish_pending_retirements() {
    if (!healthy()) return false;
    bool finished = true;
    for (std::size_t slot = 0; slot < kConversations; ++slot) {
        const auto state = records_[slot].state;
        if ((state == State::retiring_end || state == State::retiring_block || state == State::retiring_replaced) &&
            !finish_retirement(slot))
            finished = false;
        if (!healthy_) return false;
    }
    return finished;
}

bool DirectConversationOwner::save() {
    const auto bytes = encode(records_, sequence_);
    Bytes echo{};
    std::size_t size = 0;
    healthy_ = backend_.write_blob(kPartition, kNamespace, kCatalogKey,
                                   bytes.data(), bytes.size()) == KvError::none &&
               backend_.commit(kPartition, kNamespace) == KvError::none &&
               backend_.read_blob(kPartition, kNamespace, kCatalogKey,
                                  echo.data(), echo.size(), size) == KvError::none &&
               size == bytes.size() && echo == bytes;
    return healthy_;
}

std::optional<std::size_t> DirectConversationOwner::find(const DirectIdentity& peer) const {
    for (std::size_t i = 0; i < records_.size(); ++i) {
        if (records_[i].state != State::empty && records_[i].state != State::retiring_replaced &&
            records_[i].binding.peer == peer) return i;
    }
    return std::nullopt;
}

bool DirectConversationOwner::blocked(const DirectIdentity& peer) const {
    const auto index = find(peer);
    return healthy_ && index && (records_[*index].state == State::blocked ||
                                 records_[*index].state == State::retiring_block);
}

void DirectConversationOwner::cancel() {
    const auto pending = request_.request();
    if (request_.cancel_exact(pending)) pairing_.cancel(pending);
    declining_ = false;
    local_vote_.reset();
    reserved_.reset();
    replacing_.reset();
}

bool DirectConversationOwner::has_chat(const DirectIdentity& peer) const {
    const auto index = find(peer);
    return index && *index < kConversations &&
           records_[*index].state == State::accepted;
}

bool DirectConversationOwner::trusted(const DirectIdentity& peer) const {
    if (!healthy() || !nonzero(peer) || blocked(peer)) return false;
    return has_chat(peer) || (trust_ != nullptr && trust_->contains(peer));
}

// D-295: a finished chat's device is trusted (best effort: a failed write
// only means a later start needs the first-time steps).
void DirectConversationOwner::remember(const DirectIdentity& peer) {
    if (trust_ == nullptr) return;
    (void)trust_->add(peer, [this](const DirectTrustKey& key) { return has_chat(key); });
}

// The first start on this firmware: every chat's device is trusted.
void DirectConversationOwner::seed_trust() {
    if (trust_ == nullptr || !trust_->load()) return;
    for (std::size_t slot = 0; slot < kConversations; ++slot) {
        const auto& record = records_[slot];
        if (record.state == State::accepted && !trust_->contains(record.binding.peer))
            (void)trust_->add(record.binding.peer, [this](const DirectTrustKey& key) { return has_chat(key); }, false);
    }
    (void)trust_->commit();
}

DirectResult DirectConversationOwner::forget(const DirectIdentity& peer) {
    if (!healthy_) return DirectResult::unavailable;
    if (!nonzero(peer)) return DirectResult::refused;
    const auto index = find(peer);
    if (index && *index < kConversations) {
        if (!ended(*index)) return DirectResult::refused;
        // I-538: an ended chat whose link stayed for location. Saved as ending
        // first; a retirement that cannot finish now is finished later.
        const auto binding = records_[*index].binding;
        if (end(binding) != DirectResult::ok &&
            (!healthy_ || records_[*index].state != State::retiring_end)) return DirectResult::unavailable;
    }
    if (trust_ == nullptr) return DirectResult::unavailable;
    // D-328 (I-415): no longer a contact, but its request to start again is
    // still recognized and shown to the person as a chat request.
    return trust_->retire(peer) ? DirectResult::ok : DirectResult::unavailable;
}


void DirectConversationOwner::observe(const DeviceNameAuthority& current,
                                     std::uint16_t handle) {
    const auto pending = request_.request();
    if (request_.pending() && !request_.observe(current, handle)) {
        pairing_.cancel(pending);
        local_vote_.reset();
        reserved_.reset();
        replacing_.reset();
    }
}

DirectResult DirectConversationOwner::check(const DeviceNameAuthority& current,
                                            const SelectedEnrollmentRequest& ticket) {
    if (!healthy_) return DirectResult::unavailable;
    if (!request_.pending() || !same_ticket(request_.request(), ticket)) return DirectResult::stale;
    if (declining_) return DirectResult::stale;  // I-414: declined here; nothing more for this request
    observe(current, ticket.connection_handle);
    return request_.pending() ? DirectResult::ok : DirectResult::expired;
}

DirectResult DirectConversationOwner::begin(
    const DeviceNameAuthority& current, std::uint16_t handle, std::uint64_t delivery,
    std::uint32_t exchange, CompanionEnrollmentRole role, std::uint32_t code, bool people_nearby) {
    if (!healthy_) return DirectResult::unavailable;
    if (role == CompanionEnrollmentRole::none || code == 0 || delivery == 0) return DirectResult::refused;
    if (delivery <= last_delivery_) return DirectResult::stale;
    // I-414: a declined attempt still telling the other board holds the request
    // a few seconds; once it ended, it goes.
    if (declining_) {
        if (request_.pending() && !pairing_.failed(request_.request())) return DirectResult::busy;
        cancel();
    }
    if (request_.pending()) observe(current, request_.request().connection_handle);
    if (!people_nearby && !request_.pending() && !pairing_.code_attempt_allowed()) return DirectResult::try_later;
    const auto result = request_.admit(current, handle, delivery, exchange, role, code, people_nearby);
    if (result == SelectedEnrollmentRequestResult::busy) return DirectResult::busy;
    if (result != SelectedEnrollmentRequestResult::admitted) return DirectResult::refused;
    // The protected configuration lane issues monotonically increasing
    // delivery tokens for this runtime. Consume it even if F5 cannot start.
    last_delivery_ = delivery;
    // Reserve the conversation's storage slot before any radio work: the
    // pairing records of this attempt live in that slot's scope.
    const auto end = records_.begin() + kConversations;
    const auto empty_slot = [&] {
        return std::find_if(records_.begin(), end, [](const Record& r) { return r.state == State::empty; });
    };
    auto slot = empty_slot();
    if (slot == end && drop_idle_ended()) slot = empty_slot();
    if (slot == end) {
        // The pairing never saw this request: release it here only.
        (void)request_.cancel_exact(request_.request());
        return DirectResult::full;
    }
    reserved_ = static_cast<std::size_t>(slot - records_.begin());
    if (pairing_.begin(request_.request(), *reserved_)) return DirectResult::ok;
    cancel();
    return DirectResult::unavailable;
}

DirectResult DirectConversationOwner::ended_attempt(const SelectedEnrollmentRequest& pending) {
    const bool declined = pairing_.declined(pending);
    const auto code = pairing_.code_outcome(pending);
    cancel();
    if (declined) return DirectResult::declined;
    if (code == DirectCodeOutcome::wrong_code) return DirectResult::wrong_code;
    if (code == DirectCodeOutcome::other_needs_update) return DirectResult::other_needs_update;
    return DirectResult::refused;
}

DirectResult DirectConversationOwner::review(const DeviceNameAuthority& current, DirectBinding& out) {
    if (!healthy_) return DirectResult::unavailable;
    if (!request_.pending()) return DirectResult::stale;
    // I-539: read before the check, which drops an expired request.
    const auto code = pairing_.code_outcome(request_.request());
    const auto checked = check(current, request_.request());
    if (checked == DirectResult::expired && code == DirectCodeOutcome::other_needs_update)
        return DirectResult::other_needs_update;
    if (checked != DirectResult::ok) return checked;
    // The board's attempt ended without a review: the request ends now
    // instead of waiting out its deadline (bench D-271 checkpoint 1).
    if (pairing_.failed(request_.request())) return ended_attempt(request_.request());
    const auto binding = pairing_.reviewed(request_.request());
    if (!binding || !valid(*binding)) return DirectResult::busy;
    if (blocked(binding->peer)) {
        cancel();
        return DirectResult::blocked;
    }
    out = *binding;
    return DirectResult::ok;
}

DirectEntry DirectConversationOwner::entry(std::size_t slot) const {
    if (!healthy() || slot >= kConversations) return {};
    const auto& record = records_[slot];
    switch (record.state) {
    case State::local_accepted: return {DirectEntryState::waiting_for_peer, record.binding};
    case State::accepted: return {DirectEntryState::accepted, record.binding};
    case State::retiring_end:
    case State::retiring_block: return {DirectEntryState::ending, record.binding};
    default: return {};
    }
}

DirectIdentity DirectConversationOwner::blocked_peer(std::size_t row) const {
    if (!healthy() || row >= kBlocked) return {};
    const auto& record = records_[kConversations + row];
    return record.state == State::blocked ? record.binding.peer : DirectIdentity{};
}

DirectResult DirectConversationOwner::accept(const DeviceNameAuthority& current,
                                             const SelectedEnrollmentRequest& ticket) {
    const auto checked = check(current, ticket);
    if (checked != DirectResult::ok) return checked;
    const auto pending = request_.request();
    const auto binding = pairing_.reviewed(pending);
    if (!binding || !valid(*binding)) return DirectResult::refused;
    if (local_vote_) {
        return *local_vote_ == *binding ? DirectResult::ok : DirectResult::stale;
    }
    auto existing = find(binding->peer);
    if (existing && !blocked(binding->peer) && records_[*existing].state == State::local_accepted &&
        !(records_[*existing].binding == *binding)) {
        // I-252: a half chat with this peer from an earlier attempt that
        // never completed (only this board's vote was saved; that request is
        // gone, so nothing can finish it). This attempt reached the same peer
        // through a fresh authenticated exchange and both physical reviews,
        // and this phone accepts it now: it replaces the leftover. Retire the
        // leftover fully first; the catalog never holds two rows for a peer.
        const auto leftover = records_[*existing].binding;
        if (!reserved_ || *existing == *reserved_ || records_[*reserved_].state != State::empty) {
            cancel();
            return DirectResult::stale;
        }
        if (retire(leftover, State::retiring_end) != DirectResult::ok) {
            cancel();
            return DirectResult::unavailable;
        }
        existing = find(binding->peer);
    }
    if (existing && !blocked(binding->peer)) {
        const auto& record = records_[*existing];
        // D-295 starting again: this board already has a chat with exactly
        // this device (the handshake proved its key). A new chat with it
        // replaces the old one: a people-nearby attempt (a continuation
        // answered for a trusted device, or a request the person accepted)
        // and, since the 2026-12-15 bench, a chat by code too: the other
        // device ended or removed its side, and both people asked for a new
        // chat (D-306: no dead end). Nothing is written until both boards
        // commit; finish then retires the old chat and puts the new one in.
        const bool again = record.state == State::accepted && !(record.binding == *binding);
        if (again) {
            if (!reserved_ || *existing == *reserved_ || records_[*reserved_].state != State::empty) {
                cancel();
                return DirectResult::stale;
            }
            // An earlier replacement of this device whose old keys are not
            // retired yet: not a second one (the catalog holds at most one
            // replaced row per device). Busy: try again once it is finished.
            for (std::size_t slot = 0; slot < kConversations; ++slot) {
                if (records_[slot].state == State::retiring_replaced && records_[slot].binding.peer == binding->peer) {
                    (void)finish_retirement(slot);
                    if (records_[slot].state == State::retiring_replaced) {
                        cancel();
                        return DirectResult::busy;
                    }
                }
            }
            const auto end = records_.begin() + kConversations;
            for (auto other = records_.begin(); other != end; ++other) {
                if (other->state != State::empty && other->binding.scope == binding->scope) {
                    cancel();
                    return DirectResult::refused;
                }
            }
            if (!pairing_.commit_local_vote(pending, *binding)) {
                cancel();
                return DirectResult::unavailable;
            }
            local_vote_ = binding;
            replacing_ = *existing;
            return DirectResult::ok;
        }
    }
    if (existing) {
        if (blocked(binding->peer)) { cancel(); return DirectResult::blocked; }
        const auto& record = records_[*existing];
        // A live (accepted) chat with this peer is never replaced here: the
        // person ends it first. Its keys and history are not dropped silently.
        if (record.state != State::local_accepted || !(record.binding == *binding)) {
            cancel();
            return DirectResult::stale;
        }
    } else {
        const auto end = records_.begin() + kConversations;
        if (!reserved_ || records_[*reserved_].state != State::empty) { cancel(); return DirectResult::stale; }
        for (auto other = records_.begin(); other != end; ++other) {
            if (other->binding.scope == binding->scope) { cancel(); return DirectResult::refused; }
        }
        records_[*reserved_] = {*binding, 0, 0, State::local_accepted};
        if (!save()) { cancel(); return DirectResult::unavailable; }
    }
    if (!pairing_.commit_local_vote(pending, *binding)) {
        cancel();
        return DirectResult::unavailable;
    }
    local_vote_ = binding;
    return DirectResult::ok;
}

DirectResult DirectConversationOwner::decline(const DeviceNameAuthority& current,
                                              const SelectedEnrollmentRequest& ticket) {
    const auto checked = check(current, ticket);
    if (checked != DirectResult::ok) return checked;
    if (local_vote_) return DirectResult::stale;
    // I-414 (D-323): the other board is told at once (a signed abort vote);
    // the request stays with the pairing until it has done that.
    if (pairing_.decline(request_.request())) {
        declining_ = true;
        reserved_.reset();
        replacing_.reset();
        return DirectResult::ok;
    }
    cancel();
    return DirectResult::ok;
}

DirectResult DirectConversationOwner::finish(const DeviceNameAuthority& current,
                                             const SelectedEnrollmentRequest& ticket) {
    const auto checked = check(current, ticket);
    if (checked != DirectResult::ok) return checked;
    if (!local_vote_) return DirectResult::refused;
    const auto index = find(local_vote_->peer);
    if (replacing_) {
        if (!index || *index != *replacing_ || !reserved_ || records_[*reserved_].state != State::empty ||
            records_[*index].state != State::accepted)
            return DirectResult::stale;
    } else if (!index || records_[*index].state != State::local_accepted ||
               !(records_[*index].binding == *local_vote_)) {
        return DirectResult::stale;
    }
    const auto pending = request_.request();
    if (!pairing_.peer_committed(pending, *local_vote_)) {
        if (!pairing_.failed(pending)) return DirectResult::busy;
        // The attempt ended before the other board's commit was proven. This
        // board's vote stays as a half chat; a later attempt replaces it (I-252).
        return ended_attempt(pending);
    }
    std::optional<std::size_t> replaced;
    if (replacing_) {
        // One catalog write swaps the rows first: the new chat goes in and
        // the old one is marked replaced (no authority, find skips it). Its
        // keys and scope are retired after that write; a stop before the
        // retirement is finished at the next start (finish_pending_retirements),
        // so a power cut never leaves a listed chat without keys.
        const auto old = *replacing_;
        live_[old] = false;
        if (activation_ && activation_->index == old) activation_.reset();
        const auto previous = records_[old];
        pairing_.replacing(previous.binding, *local_vote_);
        records_[old].state = State::retiring_replaced;
        records_[*reserved_] = {*local_vote_, 0, 0, State::accepted};
        if (!save()) {
            records_[old] = previous;
            records_[*reserved_] = {};
            cancel();
            return DirectResult::unavailable;
        }
        replaced = old;
    } else {
        records_[*index].state = State::accepted;
        if (!save()) { cancel(); return DirectResult::unavailable; }
    }
    // The swap is saved; the old keys go now when they can (else at the next start).
    if (replaced) (void)finish_retirement(*replaced);
    remember(local_vote_->peer);
    request_.cancel_exact(pending);
    local_vote_.reset();
    reserved_.reset();
    replacing_.reset();
    return DirectResult::ok;
}

std::optional<std::size_t> DirectConversationOwner::scope_slot(const DirectBinding& binding) const {
    if (!healthy_) return std::nullopt;
    const auto index = find(binding.peer);
    if (!index || *index >= kConversations) return std::nullopt;
    const auto& record = records_[*index];
    if (!(record.binding == binding) ||
        (record.state != State::local_accepted && record.state != State::accepted)) return std::nullopt;
    return index;
}

std::optional<DirectTrafficGrant> DirectConversationOwner::traffic_grant(const DirectBinding& binding) const {
    const auto slot = scope_slot(binding);
    if (!slot || !live_[*slot]) return std::nullopt;
    const auto& record = records_[*slot];
    if (record.state != State::accepted || !record.generation ||
        record.session != pairing_.ready_session(binding)) return std::nullopt;
    return DirectTrafficGrant{*slot, record.session, record.generation};
}

std::uint64_t DirectConversationOwner::held_generation(const DirectBinding& binding) const {
    const auto slot = scope_slot(binding);
    if (!slot) return 0;
    const auto& record = records_[*slot];
    return record.state == State::accepted ? record.generation : 0;
}

std::uint64_t DirectConversationOwner::send_generation(const DirectBinding& binding) const {
    const auto grant = traffic_grant(binding);
    return grant ? grant->generation : 0;
}

DirectResult DirectConversationOwner::activate(const DirectBinding& binding) {
    if (!healthy_) { activation_.reset(); return DirectResult::unavailable; }
    const auto index = find(binding.peer);
    if (blocked(binding.peer)) { activation_.reset(); return DirectResult::blocked; }
    if (!index) { activation_.reset(); return DirectResult::refused; }
    auto& record = records_[*index];
    if (record.state != State::accepted || !(record.binding == binding)) {
        activation_.reset();
        return DirectResult::stale;
    }
    // I-288: carry on with this conversation's activation only while nothing
    // changed under it; anything else starts again from the durable state.
    if (activation_ && !(activation_->index == *index && activation_->binding == binding &&
                         activation_->session == pairing_.ready_session(binding) &&
                         (activation_->stage != Activation::Stage::claim ||
                          record.generation == activation_->generation))) {
        activation_.reset();
    }
    if (!activation_) {
        if (send_generation(binding)) return DirectResult::ok;
        const auto session = pairing_.ready_session(binding);
        if (!session || session <= record.session) return DirectResult::stale;
        if (sequence_ == std::numeric_limits<std::uint32_t>::max()) return DirectResult::full;
        live_[*index] = false;
        activation_ = Activation{*index, binding, session, 0, Activation::Stage::retire};
    }
    for (;;) {
        const auto result = activation_step(*index, binding);
        if (result != DirectResult::busy) {
            activation_.reset();
            return result;
        }
        if (paced_) return DirectResult::busy;
    }
}

// One durable step of the activation in activation_. Busy after a durable
// write; the caller ends its pass there when paced.
DirectResult DirectConversationOwner::activation_step(std::size_t index, const DirectBinding& binding) {
    auto& record = records_[index];
    auto& a = *activation_;
    switch (a.stage) {
        case Activation::Stage::retire:
            a.stage = Activation::Stage::save;
            if (!record.generation) return activation_step(index, binding);
            if (!packets_.quiesce_and_retire(binding.scope, record.generation)) return DirectResult::unavailable;
            return DirectResult::busy;
        case Activation::Stage::save:
            record.session = a.session;
            record.generation = ++sequence_;
            a.generation = record.generation;
            if (!save()) return DirectResult::unavailable;
            a.stage = Activation::Stage::claim;
            return DirectResult::busy;
        case Activation::Stage::claim: {
            const auto step = packets_.claim_step(binding.scope, a.generation);
            if (step == DirectClaimStep::failed) return DirectResult::unavailable;
            if (step == DirectClaimStep::pending) return DirectResult::busy;
            live_[index] = pairing_.ready_session(binding) == a.session;
            return live_[index] ? DirectResult::ok : DirectResult::stale;
        }
    }
    return DirectResult::unavailable;
}

bool DirectConversationOwner::finish_retirement(std::size_t slot) {
    auto& record = records_[slot];
    const bool deny = record.state == State::retiring_block;
    const auto tombstone = deny ? std::find_if(records_.begin() + kConversations, records_.end(),
                                             [](const Record& entry) { return entry.state == State::empty; })
                                : records_.end();
    if (deny && tombstone == records_.end()) return false;
    if (record.generation &&
        !packets_.quiesce_and_retire(record.binding.scope, record.generation)) return false;
    if (!pairing_.retire_scope(slot, record.binding)) return false;
    if (deny) {
        tombstone->binding.peer = record.binding.peer;
        tombstone->state = State::blocked;
    }
    record = {};
    return save();
}

DirectResult DirectConversationOwner::retire(const DirectBinding& binding, State state) {
    if (!healthy_) return DirectResult::unavailable;
    const auto index = find(binding.peer);
    if (!index) {
        return state == State::retiring_block ? block_reviewed(binding) : DirectResult::stale;
    }
    auto& record = records_[*index];
    if (record.state == State::blocked) {
        if (state == State::retiring_block && trust_ != nullptr) (void)trust_->remove(binding.peer);
        return state == State::retiring_block ? DirectResult::ok : DirectResult::blocked;
    }
    if (!(record.binding == binding)) return DirectResult::stale;
    if (record.state == State::retiring_end || record.state == State::retiring_block) {
        if (record.state != state) return DirectResult::stale;
        return finish_retirement(*index) ? DirectResult::ok : DirectResult::unavailable;
    }
    if (state == State::retiring_block) {
        const auto blocks = std::count_if(records_.begin(), records_.end(), [](const Record& r) {
            return r.state == State::blocked || r.state == State::retiring_block;
        });
        if (blocks >= static_cast<std::ptrdiff_t>(kBlocked)) return DirectResult::full;
    }
    live_[*index] = false;
    if (local_vote_ && *local_vote_ == binding) cancel();
    if (replacing_ && *replacing_ == *index) cancel();
    // D-295: End keeps the trust (either side can start again); Block takes it.
    if (state == State::retiring_end && record.state == State::accepted)
        remember(binding.peer);
    record.state = state;
    if (!save()) {
        // An uncertain write grants no new authority. Drain current borrowers
        // even though durable completion cannot be reported on this boot.
        if (record.generation) (void)packets_.quiesce_and_retire(binding.scope, record.generation);
        return DirectResult::unavailable;
    }
    // D-296: Block sends nothing. A failed trust removal is harmless while the
    // device is blocked (blocked always wins) and is retried by Unblock.
    if (state == State::retiring_block && trust_ != nullptr) (void)trust_->remove(binding.peer);
    return finish_retirement(*index) ? DirectResult::ok : DirectResult::unavailable;
}

// I-105: an unwanted invitation can be blocked before anyone accepts. Only
// the peer the authenticated pending attempt reviewed can be named, so a
// block never comes from an unverified identity. It holds no scope or slot.
DirectResult DirectConversationOwner::block_reviewed(const DirectBinding& binding) {
    if (!valid(binding) || !request_.pending()) return DirectResult::stale;
    const auto pending = request_.request();
    const auto reviewed = pairing_.reviewed(pending);
    if (!reviewed || !(*reviewed == binding)) return DirectResult::stale;
    // Blocks still being retired keep their reserved tombstones.
    const auto blocks = std::count_if(records_.begin(), records_.end(), [](const Record& r) {
        return r.state == State::blocked || r.state == State::retiring_block;
    });
    if (blocks >= static_cast<std::ptrdiff_t>(kBlocked)) return DirectResult::full;
    const auto tombstone = std::find_if(records_.begin() + kConversations, records_.end(),
                                        [](const Record& entry) { return entry.state == State::empty; });
    if (tombstone == records_.end()) return DirectResult::full;
    cancel();
    tombstone->binding.peer = binding.peer;
    tombstone->state = State::blocked;
    if (!save()) return DirectResult::unavailable;
    if (trust_ != nullptr) (void)trust_->remove(binding.peer);
    return DirectResult::ok;
}

DirectResult DirectConversationOwner::block_key(const DirectIdentity& peer) {
    if (!healthy_) return DirectResult::unavailable;
    if (!nonzero(peer)) return DirectResult::refused;
    const auto blocks = std::count_if(records_.begin(), records_.end(), [](const Record& r) {
        return r.state == State::blocked || r.state == State::retiring_block;
    });
    if (const auto index = find(peer)) {
        auto& record = records_[*index];
        if (record.state == State::blocked || record.state == State::retiring_block) {
            // As block: a trust entry left by a failed removal goes now.
            if (trust_ != nullptr) (void)trust_->remove(peer);
            return DirectResult::ok;
        }
        if (record.state == State::accepted || record.state == State::local_accepted)
            return block(record.binding);
        if (record.state == State::retiring_end) {
            // A chat still ending (block() would answer stale): the End turns
            // into a Block. Saved first, so a stop before the retirement
            // finishes leaves it blocked; the retirement is finished here or
            // at the next start.
            if (blocks >= static_cast<std::ptrdiff_t>(kBlocked)) return DirectResult::full;
            record.state = State::retiring_block;
            if (!save()) return DirectResult::unavailable;
            if (trust_ != nullptr) (void)trust_->remove(peer);
            return finish_retirement(*index) ? DirectResult::ok : DirectResult::unavailable;
        }
    }
    // No chat here: only a device this board knows (its trust list).
    if (trust_ == nullptr || !trust_->load() || (!trust_->contains(peer) && !trust_->removed(peer)))
        return DirectResult::refused;
    if (blocks >= static_cast<std::ptrdiff_t>(kBlocked)) return DirectResult::full;
    const auto tombstone = std::find_if(records_.begin() + kConversations, records_.end(),
                                        [](const Record& entry) { return entry.state == State::empty; });
    if (tombstone == records_.end()) return DirectResult::full;
    // A pairing under way with this device (a chat starting again) ends here.
    if (request_.pending()) {
        const auto reviewed = pairing_.reviewed(request_.request());
        if (reviewed && reviewed->peer == peer) cancel();
    }
    tombstone->binding.peer = peer;
    tombstone->state = State::blocked;
    if (!save()) return DirectResult::unavailable;
    // As after Block: a failed trust removal is harmless (blocked wins) and is retried by Unblock.
    (void)trust_->remove(peer);
    return DirectResult::ok;
}

DirectResult DirectConversationOwner::end(const DirectBinding& binding) {
    return retire(binding, State::retiring_end);
}

std::optional<std::size_t> DirectConversationOwner::accepted_slot(const DirectBinding& binding) const {
    const auto slot = scope_slot(binding);
    if (!slot || records_[*slot].state != State::accepted) return std::nullopt;
    return slot;
}

bool DirectConversationOwner::ended(std::size_t slot) const {
    return ended_ != nullptr && healthy() && slot < kConversations && records_[slot].state == State::accepted &&
           ended_->ended(slot, records_[slot].binding.scope);
}

DirectResult DirectConversationOwner::end_chat(const DirectBinding& binding) {
    const auto slot = accepted_slot(binding);
    if (!slot || ended_ == nullptr || shares_ == nullptr) return end(binding);
    if (ended(*slot)) return DirectResult::ok;
    if (!shares_->link_needed(*slot, binding)) return end(binding);
    if (replacing_ && *replacing_ == *slot) cancel();
    remember(binding.peer);
    // One write: after a power cut the chat is either still open or ended.
    if (!ended_->set_ended(*slot, binding.scope)) return DirectResult::unavailable;
    shares_->chat_ended(*slot, binding);
    return DirectResult::ok;
}

DirectResult DirectConversationOwner::reopen(const DirectBinding& binding) {
    if (!healthy_) return DirectResult::unavailable;
    const auto slot = accepted_slot(binding);
    if (!slot || !ended(*slot)) return DirectResult::stale;
    ended_->clear_ended(*slot, binding.scope);
    return DirectResult::ok;
}

void DirectConversationOwner::text_arrived(std::size_t slot) {
    if (ended(slot)) ended_->clear_ended(slot, records_[slot].binding.scope);
}

bool DirectConversationOwner::peer_shares(std::size_t slot) const {
    return ended_ != nullptr && healthy() && slot < kConversations && records_[slot].state == State::accepted &&
           ended_->peer_shares(slot, records_[slot].binding.scope);
}

void DirectConversationOwner::set_peer_shares(std::size_t slot, bool shares) {
    if (ended_ == nullptr || !healthy() || slot >= kConversations || records_[slot].state != State::accepted) return;
    ended_->set_peer_shares(slot, records_[slot].binding.scope, shares);
}

// I-538: all places taken: the oldest ended chat where neither side is known
// to share gives up its place. A share is never stopped silently.
bool DirectConversationOwner::drop_idle_ended() {
    if (ended_ == nullptr || shares_ == nullptr) return false;
    std::optional<std::size_t> oldest;
    std::uint32_t lowest = 0;
    for (std::size_t slot = 0; slot < kConversations; ++slot) {
        if (!ended(slot) || shares_->known_to_share(slot, records_[slot].binding)) continue;
        const auto order = ended_->order(slot, records_[slot].binding.scope);
        if (!oldest || order < lowest) {
            oldest = slot;
            lowest = order;
        }
    }
    if (!oldest) return false;
    const auto binding = records_[*oldest].binding;
    return end(binding) == DirectResult::ok;
}

DirectResult DirectConversationOwner::block(const DirectBinding& binding) {
    return retire(binding, State::retiring_block);
}

DirectResult DirectConversationOwner::unblock(const DirectIdentity& peer) {
    if (!healthy_) return DirectResult::unavailable;
    const auto index = find(peer);
    if (!index || records_[*index].state != State::blocked) return DirectResult::stale;
    // D-296: an unblocked device is a newly discovered one: the trust goes
    // first, and the block stays unless that removal is saved.
    if (trust_ != nullptr && !trust_->remove(peer)) return DirectResult::unavailable;
    records_[*index] = {};
    return save() ? DirectResult::ok : DirectResult::unavailable;
}

}  // namespace opentrail::companion
