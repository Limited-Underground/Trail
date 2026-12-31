#include "opentrail/discovery_board.hpp"

#include <algorithm>

namespace opentrail::companion::discovery {
namespace {

using Op = DirectConfigurationOperation;
using Status = DirectConfigurationStatus;

template <std::size_t Max>
void put_name(DirectConfigurationDiscovery& d, const wire::Name<Max>& name) {
    d.name = {};
    d.name_size = name.size;
    std::copy(name.bytes.begin(), name.bytes.begin() + name.size, d.name.begin());
}

std::uint32_t remaining(std::uint64_t deadline_ms, std::uint64_t now_ms) {
    return deadline_ms > now_ms ? static_cast<std::uint32_t>(deadline_ms - now_ms) : 0;
}

bool is_probe(const wire::FrameBuffer& bytes) {
    return (bytes[2] & 0x0fU) == static_cast<std::uint8_t>(wire::FrameType::probe);
}

}  // namespace

void BoardDiscovery::set_profile(const std::uint8_t* name, std::size_t size, bool visible) {
    const bool was = discoverable();
    const bool named = responder_.set_name(name, size);
    (void)requests_.set_name(name, size);
    // Off (hidden, or no valid name): no reply, no request held, tokens forgotten.
    responder_.set_discoverable(visible && named);
    // Turning off sends nothing more: queued replies, requests, answers and
    // starts go too (the search, if any, is the person's own and may go on).
    if (was && !discoverable()) forget_exchanges();
}

void BoardDiscovery::drop_queued(bool probes_only) {
    for (auto& o : outbox_) {
        if (o.size == 0) continue;
        if (!probes_only || is_probe(o.bytes)) o = {};
    }
    // I-287: the frame already in the radio goes the same way.
    if (!probes_only || handed_.probe) handed_ = {};
}

void BoardDiscovery::forget_exchanges() {
    drop_queued(false);
    requests_.reset();
    starts_ = {};
    start_read_ = {};
    next_request_ms_ = next_answer_ms_ = 0;
}

void BoardDiscovery::phone_gone() {
    phone_linked_ = false;
    prober_.forget();
    search_until_ms_ = next_probe_ms_ = 0;
    // I-282: as forget_exchanges(), except that others' waiting requests stay.
    drop_queued(false);
    requests_.phone_gone();
    starts_ = {};
    next_request_ms_ = next_answer_ms_ = 0;
}

void BoardDiscovery::owner_changed() {
    phone_gone();
    requests_.reset();
}

std::size_t BoardDiscovery::queued_frames() const {
    std::size_t n = 0;
    for (const auto& o : outbox_) if (o.size != 0) ++n;
    return n;
}

template <class Frame>
bool BoardDiscovery::queue(const Frame& frame, std::uint64_t not_before_ms) {
    // A free place, or the oldest waiting frame gives way: the newest frames
    // answer the newest probes and requests.
    auto* place = &outbox_[0];
    for (auto& o : outbox_) {
        if (o.size == 0) { place = &o; break; }
        if (o.not_before_ms < place->not_before_ms) place = &o;
    }
    Out out{};
    out.size = wire::encode(frame, out.bytes.data(), out.bytes.size());
    if (out.size == 0) return false;
    out.not_before_ms = not_before_ms;
    *place = out;
    return true;
}

void BoardDiscovery::expire_starts(std::uint64_t now_ms) {
    for (std::size_t i = 0; i < starts_.size(); ++i) {
        if (starts_[i] && starts_[i]->machine_deadline_ms <= now_ms) {
            if (starts_[i]->again && starts_[i]->role == PairingRole::responder)
                requests_.withdraw_answer(starts_[i]->answer_nonce);
            starts_[i].reset();
            start_read_[i] = false;
            ++start_counters_.starts_expired;
        }
    }
}

template <class Pred>
std::optional<IdentityKey> BoardDiscovery::working(std::uint64_t now_ms, Pred pred) const {
    if (live_chat_ == nullptr) return std::nullopt;
    for (std::size_t i = 0; i < LiveChatPort::kChats; ++i)
        if (const auto peer = live_chat_->working_peer(i, now_ms); peer && pred(*peer)) return peer;
    return std::nullopt;
}

void BoardDiscovery::drop_live_starts(std::uint64_t now_ms) {
    for (std::size_t i = 0; i < starts_.size(); ++i) {
        if (starts_[i] && starts_[i]->again &&
            working(now_ms, [&](const IdentityKey& peer) { return candidate_matches(*starts_[i], peer); })) {
            // I-511: this board will not pair, so its answer goes out no more.
            if (starts_[i]->role == PairingRole::responder) requests_.withdraw_answer(starts_[i]->answer_nonce);
            starts_[i].reset();
            start_read_[i] = false;
            ++start_counters_.starts_live;
        }
    }
}

void BoardDiscovery::pull_starts(std::uint64_t now_ms) {
    expire_starts(now_ms);
    while (auto start = requests_.take_start(now_ms)) {
        auto* place = &starts_[0];
        for (auto& s : starts_) {
            if (!s || s->machine_deadline_ms <= now_ms) { place = &s; break; }
            if (s->machine_deadline_ms < (*place)->machine_deadline_ms) place = &s;
        }
        // A live start that gives way ends unclaimed.
        if (*place && (*place)->machine_deadline_ms > now_ms) ++start_counters_.starts_expired;
        start_read_[static_cast<std::size_t>(place - starts_.data())] = false;
        *place = *start;
    }
}

bool BoardDiscovery::add_asker(wire::Probe& probe) {
    if (random_.state() != security::EntropyState::ready) return false;
    const auto filled = random_.fill(probe.asker_salt.data(), probe.asker_salt.size());
    if (!filled.ok() || filled.bytes_written != probe.asker_salt.size()) return false;
    probe.asker = reply_token(identity_, probe.id, probe.asker_salt);
    probe.has_asker = true;
    return true;
}

bool BoardDiscovery::on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
    now_ms = seen(now_ms);
    latest_ms_ = now_ms;
    wire::Frame frame{};
    const auto decoded = wire::decode(data, size, frame);
    if (decoded == wire::DecodeResult::not_discovery) return false;
    if (decoded != wire::DecodeResult::ok) return true;  // ours, malformed: dropped quietly
    switch (frame.type) {
        case wire::FrameType::probe:
            // I-557: this board's own search, sent back by a repeater: nobody
            // asks here, so no answer, no count and nothing of the budget.
            if (prober_.own(frame.probe.id)) break;
            ++probe_counters_.heard;
            // D-295: never an answer to a device this board blocked (no
            // presence leak); its probe spends nothing of the reply budget.
            if (frame.probe.has_asker && policy_ != nullptr &&
                policy_->standing(frame.probe.id, frame.probe.asker_salt, frame.probe.asker) == PeerStanding::blocked) {
                ++probe_counters_.blocked;
                break;
            }
            if (!discoverable()) {
                ++probe_counters_.hidden;
                break;
            }
            if (const auto reply = responder_.on_probe(frame.probe, now_ms)) {
                (void)queue(reply->frame, now_ms + reply->slot * timing_.slot_ms);
                ++probe_counters_.answered;
            } else {
                ++probe_counters_.limited;
            }
            break;
        case wire::FrameType::person_reply:
            (void)prober_.on_reply(frame.reply);
            break;
        case wire::FrameType::request: {
            // D-295: a request to start again is answered here at once, only
            // while the phone can run the pairing and no other start waits.
            pull_starts(now_ms);
            // I-511 (range walk 2026-12-23): this board used to answer a
            // request to start again a chat that works here and then drop its
            // own start (I-411). The asker paired with nobody for five
            // minutes, its chat radio closed. Such a request is not answered:
            // the working chat renews its keys instead, which the asker's
            // chat takes.
            drop_live_starts(now_ms);
            const auto asker = frame.request.kind != wire::RequestKind::again ? std::nullopt :
                working(now_ms, [&](const IdentityKey& peer) {
                    return token_matches(peer, again_probe(frame.request.nonce), frame.request.own_salt,
                                         frame.request.own);
                });
            const bool may_answer = phone_linked_ && !asker && !responder_waiting(now_ms);
            const auto result = requests_.on_request(frame.request, now_ms, may_answer);
            if (asker) {
                if (requests_.again_open(frame.request, now_ms)) live_chat_->asked_again(*asker, now_ms);
                break;
            }
            if (result == RequestResult::answered) {
                if (const auto answer = requests_.stored_answer(frame.request, now_ms)) {
                    (void)queue(*answer, now_ms + timing_.answer_after_ms);
                    next_answer_ms_ = now_ms + timing_.answer_again_ms;
                }
                pull_starts(now_ms);
                break;
            }
            // A copy of an accepted request gets the same answer again, at most
            // once a second: replaying a heard request cannot make this board
            // transmit more than that.
            if (result == RequestResult::answer_again && now_ms >= next_answer_ms_) {
                if (const auto answer = requests_.stored_answer(frame.request, now_ms)) {
                    (void)queue(*answer, now_ms + timing_.answer_after_ms);
                    next_answer_ms_ = now_ms + timing_.answer_again_ms;
                }
            }
            break;
        }
        case wire::FrameType::answer:
            if (requests_.on_answer(frame.answer, now_ms)) {
                ++start_counters_.answers_taken;
                pull_starts(now_ms);
                // Answered: give the pairing room before repeating the request
                // (a repeat brings the real answer back if this one was forged).
                next_request_ms_ = now_ms + timing_.answered_quiet_ms;
            }
            break;
    }
    return true;
}

bool BoardDiscovery::next_frame(std::uint64_t now_ms, std::uint8_t* out, std::size_t& size, bool answers_only) {
    size = 0;
    now_ms = seen(now_ms);
    latest_ms_ = now_ms;
    if (answers_only) {
        Out* due = nullptr;
        for (auto& o : outbox_) {
            if (o.size != 0 && o.not_before_ms <= now_ms &&
                (o.bytes[2] & 0x0fU) == static_cast<std::uint8_t>(wire::FrameType::answer) &&
                (due == nullptr || o.not_before_ms < due->not_before_ms)) due = &o;
        }
        if (due == nullptr || out == nullptr) return false;
        std::copy_n(due->bytes.begin(), due->size, out);
        size = due->size;
        handed_ = {true, false};
        *due = {};
        return true;
    }
    if (prober_.searching() && now_ms < search_until_ms_ && now_ms >= next_probe_ms_) {
        next_probe_ms_ = now_ms + timing_.probe_every_ms;
        if (auto probe = prober_.next_probe(now_ms); probe && add_asker(*probe)) (void)queue(*probe, now_ms);
    }
    if (const auto* outgoing = requests_.outgoing(now_ms)) {
        if (now_ms >= next_request_ms_) {
            next_request_ms_ = now_ms + timing_.request_every_ms;
            (void)queue(outgoing->frame, now_ms);
        }
    }
    Out* due = nullptr;
    for (auto& o : outbox_) {
        if (o.size != 0 && o.not_before_ms <= now_ms && (due == nullptr || o.not_before_ms < due->not_before_ms)) due = &o;
    }
    if (due == nullptr || out == nullptr) return false;
    std::copy_n(due->bytes.begin(), due->size, out);
    size = due->size;
    handed_ = {true, is_probe(due->bytes)};
    *due = {};
    return true;
}

bool BoardDiscovery::has_work(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    for (const auto& o : outbox_) if (o.size != 0) return true;
    return (prober_.searching() && now_ms < search_until_ms_) ||
           requests_.outgoing(now_ms) != nullptr;
}

DirectConfigurationResult BoardDiscovery::discovery(const DirectConfigurationCommand& command, std::uint64_t now_ms) {
    now_ms = seen(now_ms);
    latest_ms_ = now_ms;
    DirectConfigurationResult result{command.operation, Status::refused};
    const auto& d = command.discovery;
    switch (command.operation) {
        case Op::search: {
            // A new or stopped search drops the probes of the last one not yet sent.
            drop_queued(true);
            if (d.action == 2) {
                prober_.stop();
                search_until_ms_ = 0;
                result.status = Status::ok;
                break;
            }
            if (!prober_.start(wire::kAskPeople)) { search_until_ms_ = 0; result.status = Status::busy; break; }
            auto probe = prober_.next_probe(now_ms);
            if (probe && !add_asker(*probe)) probe.reset();
            if (!probe) {  // 6 probes per 10 minutes (or no random bytes): the board holds this search
                prober_.stop();
                search_until_ms_ = 0;
                result.status = Status::busy;
                break;
            }
            (void)queue(*probe, now_ms);
            search_until_ms_ = now_ms + timing_.search_ms;
            next_probe_ms_ = now_ms + timing_.probe_every_ms;
            result.status = Status::ok;
            break;
        }
        case Op::heard: {
            if (d.index >= prober_.heard_count()) { result.status = Status::busy; break; }
            const auto& reply = prober_.heard(d.index);
            result.status = Status::ok;
            result.discovery.index = d.index;
            result.discovery.flags = reply.flags;
            result.discovery.probe = reply.probe;
            result.discovery.salt = reply.salt;
            result.discovery.token = reply.token;
            put_name(result.discovery, reply.name);
            break;
        }
        case Op::ask: {
            // Only a person this search heard, named exactly as the card showed it.
            std::optional<wire::PersonReply> picked;
            for (std::size_t i = 0; i < prober_.heard_count(); ++i) {
                const auto& reply = prober_.heard(i);
                if (reply.probe == d.probe && reply.salt == d.salt && reply.token == d.token) picked = reply;
            }
            if (!picked) { result.status = Status::stale; break; }
            const auto request = requests_.ask(*picked, now_ms);
            if (!request) { result.status = responder_.has_name() ? Status::busy : Status::refused; break; }
            // Starts from an earlier request no longer apply.
            for (auto& s : starts_) if (s && s->role == PairingRole::initiator) s.reset();
            (void)queue(*request, now_ms);
            next_request_ms_ = now_ms + timing_.request_every_ms;
            result.status = Status::ok;
            break;
        }
        case Op::again: {
            // D-296: straight to a contact, tagged with the pair's contact secret.
            const auto& peer = command.binding.peer;
            const auto secret = policy_ != nullptr ? policy_->contact_secret_for(peer) : std::nullopt;
            if (!secret) {
                // A contact whose secret has not been exchanged yet (they must chat once more) or not a contact.
                result.status = policy_ != nullptr && policy_->is_contact(peer) ? Status::unavailable : Status::stale;
                break;
            }
            if (!responder_.has_name()) { result.status = Status::refused; break; }
            // I-411: the chat with this device works: nothing to start again.
            if (working(now_ms, [&](const IdentityKey& works) { return works == peer; })) {
                ++start_counters_.again_refused_live;
                result.status = Status::busy;
                break;
            }
            // D-304: the request's counter is saved before it goes.
            const auto counter = policy_->next_again_counter(peer);
            if (!counter) { result.status = Status::busy; break; }
            const auto request = requests_.ask_again(peer, *secret, *counter, now_ms);
            if (!request) { result.status = Status::busy; break; }
            for (auto& s : starts_) if (s && s->role == PairingRole::initiator) s.reset();
            (void)queue(*request, now_ms);
            next_request_ms_ = now_ms + timing_.request_every_ms;
            result.status = Status::ok;
            break;
        }
        case Op::outgoing: {
            pull_starts(now_ms);
            const auto state = requests_.outgoing_status(now_ms);
            if (state == OutgoingStatus::none) { result.status = Status::busy; break; }
            result.status = Status::ok;
            result.discovery.state = state == OutgoingStatus::waiting ? 1 : state == OutgoingStatus::answered ? 2 : 3;
            break;
        }
        case Op::requests: {
            const auto* r = requests_.waiting(d.index, now_ms);
            if (r == nullptr) { result.status = Status::busy; break; }
            result.status = Status::ok;
            result.discovery.index = d.index;
            result.discovery.id = r->id;
            result.discovery.remaining_ms = remaining(r->deadline_ms, now_ms);
            put_name(result.discovery, r->frame.name);
            break;
        }
        case Op::answer: {
            if (requests_.find(d.id, now_ms) == nullptr) { result.status = Status::stale; break; }
            if (d.action == 1) {
                // One accepted pairing at a time (audit A-9): the last accepted
                // start may already have moved here from the request owner, so
                // its own check alone would let a second accept through.
                pull_starts(now_ms);
                if (responder_waiting(now_ms)) { result.status = Status::busy; break; }
                const auto answer = requests_.accept(d.id, now_ms);
                if (!answer) { result.status = Status::busy; break; }
                (void)queue(*answer, now_ms);
                pull_starts(now_ms);
            } else if (d.action == 2) {
                (void)requests_.not_now(d.id, now_ms);
            } else {
                (void)requests_.mute(d.id, now_ms);
            }
            result.status = Status::ok;
            break;
        }
        case Op::start: {
            pull_starts(now_ms);
            drop_live_starts(now_ms);
            const std::optional<PairingStart>* oldest = nullptr;
            for (const auto& s : starts_) {
                if (s && s->machine_deadline_ms > now_ms &&
                    (oldest == nullptr || s->machine_deadline_ms < (*oldest)->machine_deadline_ms)) oldest = &s;
            }
            if (oldest == nullptr) { result.status = Status::busy; break; }
            const auto& s = **oldest;
            auto& read = start_read_[static_cast<std::size_t>(oldest - starts_.data())];
            if (!read) ++start_counters_.starts_read;
            read = true;
            result.status = Status::ok;
            result.discovery.role = s.role == PairingRole::initiator ? 1 : 2;
            result.discovery.again = s.again ? 1 : 0;
            result.discovery.code = s.code;
            result.discovery.remaining_ms = remaining(s.machine_deadline_ms, now_ms);
            put_name(result.discovery, s.peer_name);
            break;
        }
        default:
            break;
    }
    return result;
}

bool BoardDiscovery::responder_waiting(std::uint64_t now_ms) const {
    for (const auto& s : starts_)
        if (s && s->role == PairingRole::responder && s->machine_deadline_ms > now_ms) return true;
    return false;
}

std::optional<PairingStart> BoardDiscovery::claim_start(PairingRole role, std::uint32_t code, std::uint64_t now_ms) {
    now_ms = seen(now_ms);
    latest_ms_ = now_ms;
    pull_starts(now_ms);
    drop_live_starts(now_ms);
    for (auto& s : starts_) {
        if (s && s->machine_deadline_ms > now_ms && s->role == role && s->code == code) {
            auto claimed = s;
            s.reset();
            start_read_[static_cast<std::size_t>(&s - starts_.data())] = false;
            ++start_counters_.starts_claimed;
            return claimed;
        }
    }
    return std::nullopt;
}

bool BoardDiscovery::start_waiting(bool initiator, std::uint32_t code, std::uint64_t now_ms) {
    now_ms = seen(now_ms);
    latest_ms_ = now_ms;
    pull_starts(now_ms);
    drop_live_starts(now_ms);
    const auto role = initiator ? PairingRole::initiator : PairingRole::responder;
    for (const auto& s : starts_)
        if (s && s->machine_deadline_ms > now_ms && s->role == role && s->code == code) return true;
    return false;
}

void BoardDiscovery::reset() {
    responder_.reset();
    prober_.stop();
    requests_.reset();
    outbox_ = {};
    handed_ = {};
    starts_ = {};
    start_read_ = {};
    search_until_ms_ = next_probe_ms_ = next_request_ms_ = next_answer_ms_ = 0;
}

}  // namespace opentrail::companion::discovery
