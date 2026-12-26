#include "opentrail/discovery_requests.hpp"

#include <algorithm>
#include <cstring>

#include <sodium/crypto_hash_sha256.h>

namespace opentrail::companion::discovery {

std::uint32_t request_code(const wire::Token& request_token, const wire::Token& answer_token,
                           const wire::Nonce& request_nonce, const wire::Nonce& answer_nonce) {
    crypto_hash_sha256_state state{};
    crypto_hash_sha256_init(&state);
    crypto_hash_sha256_update(&state, reinterpret_cast<const unsigned char*>(kRequestCodeDomain),
                              std::strlen(kRequestCodeDomain));
    crypto_hash_sha256_update(&state, request_token.data(), request_token.size());
    crypto_hash_sha256_update(&state, answer_token.data(), answer_token.size());
    crypto_hash_sha256_update(&state, request_nonce.data(), request_nonce.size());
    crypto_hash_sha256_update(&state, answer_nonce.data(), answer_nonce.size());
    std::array<std::uint8_t, crypto_hash_sha256_BYTES> digest{};
    crypto_hash_sha256_final(&state, digest.data());
    const std::uint32_t value = static_cast<std::uint32_t>(digest[0]) | static_cast<std::uint32_t>(digest[1]) << 8U |
                                static_cast<std::uint32_t>(digest[2]) << 16U | static_cast<std::uint32_t>(digest[3]) << 24U;
    return 1U + value % 999999U;
}

bool candidate_matches(const PairingStart& start, const IdentityKey& candidate) {
    return token_matches(candidate, start.probe, start.peer_salt, start.peer_token);
}

template <std::size_t N>
bool PeerRequestOwner::fill(std::array<std::uint8_t, N>& out) {
    if (random_.state() != security::EntropyState::ready) return false;
    const auto result = random_.fill(out.data(), out.size());
    return result.ok() && result.bytes_written == out.size();
}

bool PeerRequestOwner::set_name(const std::uint8_t* bytes, std::size_t size) {
    name_ = {};
    if (bytes == nullptr || !wire::valid_name(bytes, size, size)) return false;
    const auto fit = wire::fitted_name_size(bytes, size, wire::kRequestNameMaxBytes);
    if (!wire::valid_name(bytes, fit, wire::kRequestNameMaxBytes)) return false;
    name_.size = static_cast<std::uint8_t>(fit);
    std::copy(bytes, bytes + fit, name_.bytes.begin());
    return true;
}

std::optional<wire::Request> PeerRequestOwner::ask(const wire::PersonReply& picked, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    // A new Ask replaces the old one, with every start it gave.
    outgoing_.reset();
    drop_starts(PairingRole::initiator);
    if (name_.size == 0 || now_ms == 0) return std::nullopt;
    OutgoingRequest out{};
    out.frame.kind = wire::RequestKind::chat;
    out.frame.target = picked.token;
    out.frame.name = name_;
    if (!fill(out.frame.own_salt) || !fill(out.frame.nonce)) return std::nullopt;
    // Our own one-time token for this request, under the same probe ID, so
    // the target can check our key against it after the handshake.
    out.frame.own = reply_token(identity_, picked.probe, out.frame.own_salt);
    out.probe = picked.probe;
    out.target_token = picked.token;
    out.target_salt = picked.salt;
    out.target_name = picked.name;
    out.deadline_ms = now_ms + limits_.request_ms;
    outgoing_ = out;
    return out.frame;
}

std::optional<wire::Request> PeerRequestOwner::ask_again(const IdentityKey& peer, const ContactSecret& secret,
                                                         std::uint32_t counter, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    outgoing_.reset();
    drop_starts(PairingRole::initiator);
    if (name_.size == 0 || now_ms == 0 || peer == IdentityKey{} || secret == ContactSecret{} || counter == 0)
        return std::nullopt;
    OutgoingRequest out{};
    out.frame.kind = wire::RequestKind::again;
    out.frame.name = name_;
    if (!fill(out.frame.own_salt) || !fill(out.frame.nonce)) return std::nullopt;
    // D-304: the counter in the nonce's first 4 bytes (the tag covers it).
    for (unsigned i = 0; i < 4; ++i) out.frame.nonce[i] = static_cast<std::uint8_t>(counter >> (8 * (3 - i)));
    out.probe = again_probe(out.frame.nonce);
    out.frame.own = reply_token(identity_, out.probe, out.frame.own_salt);
    out.frame.target = again_tag(secret, out.frame.own, out.frame.own_salt, out.frame.nonce);
    // The pairing must reach exactly the contact's key: its token under the
    // same probe ID and salt, computed here from the key this board holds.
    out.target_token = reply_token(peer, out.probe, out.frame.own_salt);
    out.target_salt = out.frame.own_salt;
    out.deadline_ms = now_ms + limits_.request_ms;
    outgoing_ = out;
    return out.frame;
}

void PeerRequestOwner::cancel_outgoing() {
    outgoing_.reset();
    drop_starts(PairingRole::initiator);
}

OutgoingStatus PeerRequestOwner::outgoing_status(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    if (!outgoing_) return OutgoingStatus::none;
    if (outgoing_->paired) return OutgoingStatus::answered;
    if (now_ms < outgoing_->deadline_ms || pending_start(PairingRole::initiator, now_ms)) return OutgoingStatus::waiting;
    return OutgoingStatus::no_answer;
}

const OutgoingRequest* PeerRequestOwner::outgoing(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    return outgoing_ && !outgoing_->paired && now_ms < outgoing_->deadline_ms ? &*outgoing_ : nullptr;
}

bool PeerRequestOwner::on_answer(const wire::Answer& answer, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    if (outgoing(now_ms) == nullptr) return false;
    const auto& frame = outgoing_->frame;
    if (answer.answer != wire::AnswerKind::accepted || answer.request_token != frame.own ||
        answer.answer_token != frame.target || answer.request_nonce != frame.nonce) return false;
    for (const auto& s : starts_) {
        if (s && s->role == PairingRole::initiator && s->answer_nonce == answer.answer_nonce) return false;  // a copy
    }
    PairingStart start{};
    start.role = PairingRole::initiator;
    start.code = request_code(frame.own, frame.target, frame.nonce, answer.answer_nonce);
    start.probe = outgoing_->probe;
    start.peer_token = outgoing_->target_token;
    start.peer_salt = outgoing_->target_salt;
    start.answer_nonce = answer.answer_nonce;
    start.peer_name = outgoing_->target_name;
    start.machine_deadline_ms = now_ms + limits_.machine_ms;
    // D-296: this phone asked to start again with a contact (no name here).
    start.again = frame.kind == wire::RequestKind::again;
    return add_start(start, now_ms);
}

bool PeerRequestOwner::confirm_paired(const PairingStart& start, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    if (start.role != PairingRole::initiator) return true;  // the target's tombstone already holds the answer
    // I-419 (bench 2026-12-17 PM): the start's peer token is the answering
    // device's token under the request's probe (target_token). For a chat
    // request that is the request's target; for a request to start again the
    // target is the contact tag, so comparing with it never matched: the
    // request was never settled and went on repeating for its whole window
    // after the chat had started again.
    if (!outgoing_ || outgoing_->paired || start.peer_token != outgoing_->target_token ||
        start.code != request_code(outgoing_->frame.own, outgoing_->frame.target, outgoing_->frame.nonce,
                                   start.answer_nonce)) return false;
    outgoing_->paired = true;
    drop_starts(PairingRole::initiator);
    return true;
}

bool PeerRequestOwner::add_start(const PairingStart& start, std::uint64_t now_ms) {
    if (start.role == PairingRole::responder) {  // its own place: the asker's answers never block it
        target_start_ = start;
        return true;
    }
    // A free place, or else the oldest answer not taken yet: forged answers
    // cannot keep the real one out, and the real one comes again with each
    // repeat of our request (the target sends its stored answer again).
    auto* place = &starts_[0];
    for (auto& s : starts_) {
        if (!s || s->machine_deadline_ms <= now_ms) { place = &s; break; }
        if (s->machine_deadline_ms < (*place)->machine_deadline_ms) place = &s;
    }
    *place = start;
    return true;
}

void PeerRequestOwner::drop_starts(PairingRole role) {
    if (role == PairingRole::responder) { target_start_.reset(); return; }
    for (auto& s : starts_) s.reset();
}

bool PeerRequestOwner::pending_start(PairingRole role, std::uint64_t now_ms) const {
    if (role == PairingRole::responder) return target_start_ && target_start_->machine_deadline_ms > now_ms;
    for (const auto& s : starts_) if (s && s->machine_deadline_ms > now_ms) return true;
    return false;
}

bool PeerRequestOwner::muted(const wire::Token& token, std::uint64_t now_ms) const {
    for (const auto& m : muted_) if (m.until_ms > now_ms && m.token == token) return true;
    return false;
}

bool PeerRequestOwner::take_new(std::uint64_t now_ms) {
    const auto cap = std::min<std::size_t>(limits_.new_per_window, new_times_.size());
    std::size_t recent = 0;
    std::size_t oldest = 0;
    for (std::size_t i = 0; i < new_times_.size(); ++i) {
        const auto t = new_times_[i];
        if (t != 0 && now_ms - t < limits_.window_ms) ++recent;  // now_ms is the latest time seen
        if (new_times_[i] < new_times_[oldest]) oldest = i;
    }
    if (recent >= cap) return false;
    new_times_[oldest] = now_ms;
    return true;
}

const PeerRequestOwner::Tombstone* PeerRequestOwner::tombstone(const wire::Request& request,
                                                               std::uint64_t now_ms) const {
    for (const auto& t : tombstones_) {
        if (t.until_ms > now_ms && t.own == request.own && t.nonce == request.nonce) return &t;
    }
    return nullptr;
}

void PeerRequestOwner::bury(const IncomingRequest& r, const wire::Answer* answer, std::uint64_t now_ms) {
    auto* place = &tombstones_[0];
    for (auto& t : tombstones_) {
        if (t.until_ms <= now_ms) { place = &t; break; }
        if (t.until_ms < place->until_ms) place = &t;
    }
    *place = {};
    place->own = r.frame.own;
    place->nonce = r.frame.nonce;
    place->until_ms = r.deadline_ms;  // the request's own deadline: as long as its token is recent
    if (answer != nullptr) { place->answered = true; place->answer = *answer; }
}

RequestResult PeerRequestOwner::on_request(const wire::Request& request, std::uint64_t now_ms, bool may_answer) {
    now_ms = observe(now_ms);
    // QR proofs (slice 6) and group joins (checkpoint 3) are not handled yet.
    if (now_ms == 0) return RequestResult::ignored;
    if (request.kind == wire::RequestKind::again) return on_again(request, now_ms, may_answer);
    if (request.kind != wire::RequestKind::chat || !responder_.discoverable()) return RequestResult::ignored;
    const auto* ours = responder_.recent(request.target, now_ms);
    if (ours == nullptr || muted(request.own, now_ms)) return RequestResult::ignored;
    // D-295: who is asking, by the request's own token under our probe ID.
    const auto standing = policy_ != nullptr ? policy_->standing(ours->probe, request.own_salt, request.own)
                                             : PeerStanding::unknown;
    if (standing == PeerStanding::blocked) return RequestResult::ignored;
    if (const auto* t = tombstone(request, now_ms)) return t->answered ? RequestResult::answer_again : RequestResult::repeat;
    if (policy_ != nullptr && standing != PeerStanding::trusted && policy_->contacts_only()) return RequestResult::ignored;
    for (const auto& r : incoming_) {
        if (live(r, now_ms) && r.frame.own == request.own && r.frame.nonce == request.nonce) return RequestResult::repeat;
    }
    // A free place, or a removed device's card (I-415), or the oldest request
    // still waiting for the phone.
    IncomingRequest* slot = nullptr;
    for (auto& r : incoming_) if (!live(r, now_ms)) { slot = &r; break; }
    if (slot == nullptr) {
        for (auto& r : incoming_) if (r.frame.kind == wire::RequestKind::again) { slot = &r; break; }
    }
    if (slot == nullptr) {
        for (auto& r : incoming_) if (slot == nullptr || r.order < slot->order) slot = &r;
    }
    if (slot == nullptr || !take_new(now_ms)) return RequestResult::ignored;
    *slot = {};
    slot->id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    slot->order = slot->id;
    slot->frame = request;
    slot->probe = ours->probe;
    slot->received_ms = now_ms;
    slot->deadline_ms = now_ms + limits_.request_ms;
    return RequestResult::held;
}

std::optional<wire::Answer> PeerRequestOwner::stored_answer(const wire::Request& request, std::uint64_t now_ms) const {
    const auto* t = tombstone(request, seen(now_ms));
    if (t == nullptr || !t->answered) return std::nullopt;
    return t->answer;
}

bool PeerRequestOwner::again_open(const wire::Request& request, std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    return request.kind == wire::RequestKind::again &&
           std::any_of(again_seen_.begin(), again_seen_.end(), [&](const AgainSeen& s) {
               return s.until_ms > now_ms && s.own == request.own && s.nonce == request.nonce;
           });
}

void PeerRequestOwner::withdraw_answer(const wire::Nonce& answer_nonce) {
    for (auto& t : tombstones_)
        if (t.answered && t.answer.answer_nonce == answer_nonce) t = {};
}

void PeerRequestOwner::give_up(const PairingStart& start, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    if (start.role != PairingRole::initiator || !outgoing_ || outgoing_->paired ||
        start.peer_token != outgoing_->target_token) return;
    outgoing_->deadline_ms = std::min(outgoing_->deadline_ms, now_ms);
    drop_starts(PairingRole::initiator);
}

std::size_t PeerRequestOwner::waiting_count(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    std::size_t n = 0;
    for (const auto& r : incoming_) if (live(r, now_ms)) ++n;
    return n;
}

const IncomingRequest* PeerRequestOwner::waiting(std::size_t index, std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    for (const auto& r : incoming_) {
        if (!live(r, now_ms)) continue;
        if (index-- == 0) return &r;
    }
    return nullptr;
}

const IncomingRequest* PeerRequestOwner::find(std::uint32_t id, std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    for (const auto& r : incoming_) if (id != 0 && r.id == id && live(r, now_ms)) return &r;
    return nullptr;
}

IncomingRequest* PeerRequestOwner::find_live(std::uint32_t id, std::uint64_t now_ms) {
    for (auto& r : incoming_) if (id != 0 && r.id == id && live(r, now_ms)) return &r;
    return nullptr;
}

// The answer to one request, with the responder start it gives; copies of
// the request get the same answer again (its tombstone).
std::optional<wire::Answer> PeerRequestOwner::answer(const wire::Request& request, const wire::ProbeId& probe,
                                                     bool again, std::uint64_t until_ms, std::uint64_t now_ms) {
    wire::Answer answer{};
    answer.request_token = request.own;
    answer.answer_token = request.target;
    answer.request_nonce = request.nonce;
    if (!fill(answer.answer_nonce)) return std::nullopt;
    PairingStart start{};
    start.role = PairingRole::responder;
    start.code = request_code(answer.request_token, answer.answer_token, answer.request_nonce, answer.answer_nonce);
    start.probe = probe;
    start.peer_token = request.own;
    start.peer_salt = request.own_salt;
    start.answer_nonce = answer.answer_nonce;
    start.peer_name.size = request.name.size;
    std::copy(request.name.bytes.begin(), request.name.bytes.begin() + request.name.size, start.peer_name.bytes.begin());
    start.machine_deadline_ms = now_ms + limits_.machine_ms;
    start.again = again;
    if (!add_start(start, now_ms)) return std::nullopt;
    IncomingRequest held{};
    held.frame = request;
    held.deadline_ms = until_ms;
    bury(held, &answer, now_ms);
    return answer;
}

// D-296: a request to start again, whether or not this board is discoverable.
RequestResult PeerRequestOwner::on_again(const wire::Request& request, std::uint64_t now_ms, bool may_answer) {
    // Only a contact's tag counts; anything else is dropped before any state
    // or budget is touched.
    const auto asker = policy_ != nullptr ? policy_->again_asker(request) : std::nullopt;
    if (!asker) return on_removed_again(request, now_ms);
    if (muted(request.own, now_ms)) return RequestResult::ignored;
    const auto probe = again_probe(request.nonce);
    if (!token_matches(*asker, probe, request.own_salt, request.own)) return RequestResult::ignored;
    if (const auto* t = tombstone(request, now_ms)) return t->answered ? RequestResult::answer_again : RequestResult::repeat;
    // D-304: a new counter is taken (and saved) once; copies of that request
    // count only while it is live here.
    auto* live = std::find_if(again_seen_.begin(), again_seen_.end(), [&](const AgainSeen& s) {
        return s.until_ms > now_ms && s.own == request.own && s.nonce == request.nonce;
    });
    if (live == again_seen_.end()) {
        if (!policy_->accept_again_counter(*asker, again_counter(request.nonce))) return RequestResult::ignored;
        live = std::min_element(again_seen_.begin(), again_seen_.end(),
                                [](const AgainSeen& a, const AgainSeen& b) { return a.until_ms < b.until_ms; });
        *live = AgainSeen{request.own, request.nonce, now_ms + limits_.request_ms};
    }
    // Answered by this board, no Accept, only when the pairing can run now.
    // Otherwise nothing (the asker repeats). Each answer starts a pairing the
    // phone runs at once, so these count in the same budget as new
    // first-time requests (6 per 10 minutes).
    if (!may_answer || pending_start(PairingRole::responder, now_ms) || !take_new(now_ms))
        return RequestResult::ignored;
    if (!answer(request, probe, true, now_ms + limits_.request_ms, now_ms)) return RequestResult::ignored;
    return RequestResult::answered;
}

// D-328 (I-415): a request to start again from a device the person removed
// from contacts. Its tag is checked with the secret this board kept, and it is
// held for the person (Accept or Not now), like a first-time request, whether
// or not this board is discoverable. Never answered by itself.
RequestResult PeerRequestOwner::on_removed_again(const wire::Request& request, std::uint64_t now_ms) {
    const auto asker = policy_ != nullptr ? policy_->removed_asker(request) : std::nullopt;
    if (!asker || muted(request.own, now_ms)) return RequestResult::ignored;
    const auto probe = again_probe(request.nonce);
    if (!token_matches(*asker, probe, request.own_salt, request.own)) return RequestResult::ignored;
    if (const auto* t = tombstone(request, now_ms)) return t->answered ? RequestResult::answer_again : RequestResult::repeat;
    for (const auto& r : incoming_) {
        if (live(r, now_ms) && r.frame.own == request.own && r.frame.nonce == request.nonce) return RequestResult::repeat;
    }
    // One card for all removed devices: a newer request from the same device
    // replaces it. Another device's request, or one that finds no free place,
    // is not taken now and never pushes a card out. Its counter is not used
    // up, so a repeat of it is shown if there is room by then.
    IncomingRequest* slot = nullptr;
    for (auto& r : incoming_) {
        if (!live(r, now_ms) || r.frame.kind != wire::RequestKind::again) continue;
        if (!token_matches(*asker, r.probe, r.frame.own_salt, r.frame.own)) return RequestResult::ignored;
        slot = &r;
        break;
    }
    const bool newer = slot != nullptr;
    if (!newer) {
        for (auto& r : incoming_) if (!live(r, now_ms)) { slot = &r; break; }
        if (slot == nullptr) return RequestResult::ignored;
    }
    // D-304: each request's counter is taken (and saved) once.
    if (!policy_->accept_removed_counter(*asker, again_counter(request.nonce))) return RequestResult::ignored;
    if (!newer && !take_new(now_ms)) return RequestResult::ignored;
    *slot = {};
    slot->id = next_id_++;
    if (next_id_ == 0) next_id_ = 1;
    slot->order = slot->id;
    slot->frame = request;
    slot->probe = probe;
    slot->received_ms = now_ms;
    slot->deadline_ms = now_ms + limits_.request_ms;
    return RequestResult::held;
}

std::optional<wire::Answer> PeerRequestOwner::accept(std::uint32_t id, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    auto* r = find_live(id, now_ms);
    // One accepted pairing at a time: not while the last one has not started.
    // D-328: a removed device's request needs no Discoverable.
    if (r == nullptr || (!responder_.discoverable() && r->frame.kind != wire::RequestKind::again) ||
        pending_start(PairingRole::responder, now_ms)) return std::nullopt;
    // The tombstone keeps the request's own deadline (as long as its token is recent).
    auto result = answer(r->frame, r->probe, false, r->deadline_ms, now_ms);
    if (!result) return std::nullopt;
    *r = {};
    return result;
}

bool PeerRequestOwner::not_now(std::uint32_t id, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    auto* r = find_live(id, now_ms);
    if (r == nullptr) return false;
    bury(*r, nullptr, now_ms);  // nothing is sent (SR-6); copies stay quiet
    *r = {};
    return true;
}

bool PeerRequestOwner::mute(std::uint32_t id, std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    auto* r = find_live(id, now_ms);
    if (r == nullptr) return false;
    auto* place = &muted_[0];
    for (auto& m : muted_) {
        if (m.until_ms <= now_ms) { place = &m; break; }
        if (m.until_ms < place->until_ms) place = &m;
    }
    *place = {r->frame.own, now_ms + limits_.mute_ms};
    bury(*r, nullptr, now_ms);
    *r = {};
    return true;
}

std::optional<PairingStart> PeerRequestOwner::take_start(std::uint64_t now_ms) {
    now_ms = observe(now_ms);
    std::optional<PairingStart>* oldest = nullptr;
    const auto consider = [&](std::optional<PairingStart>& s) {
        if (s && s->machine_deadline_ms <= now_ms) s.reset();
        if (s && (oldest == nullptr || s->machine_deadline_ms < (*oldest)->machine_deadline_ms)) oldest = &s;
    };
    consider(target_start_);
    for (auto& s : starts_) consider(s);
    if (oldest == nullptr) return std::nullopt;
    auto start = *oldest;
    oldest->reset();
    return start;
}

void PeerRequestOwner::reset() {
    incoming_ = {};
    tombstones_ = {};
    outgoing_.reset();
    muted_ = {};
    new_times_ = {};
    starts_ = {};
    target_start_.reset();
    // latest_ms_ stays: a reset does not move the clock back.
}

void PeerRequestOwner::phone_gone() {
    outgoing_.reset();
    starts_ = {};
    target_start_.reset();
}

}  // namespace opentrail::companion::discovery
