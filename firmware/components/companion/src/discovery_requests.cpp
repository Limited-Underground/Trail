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
    if (now_ms != 0) now_ms = observe(now_ms);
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
    out.target_salt = picked.salt;
    out.deadline_ms = now_ms + limits_.request_ms;
    outgoing_ = out;
    target_name_ = picked.name;
    return out.frame;
}

OutgoingStatus PeerRequestOwner::outgoing_status(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    if (!outgoing_) return OutgoingStatus::none;
    if (outgoing_->answered) return OutgoingStatus::answered;
    return now_ms >= outgoing_->deadline_ms ? OutgoingStatus::no_answer : OutgoingStatus::waiting;
}

const OutgoingRequest* PeerRequestOwner::outgoing(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    return outgoing_status(now_ms) == OutgoingStatus::waiting ? &*outgoing_ : nullptr;
}

bool PeerRequestOwner::on_answer(const wire::Answer& answer, std::uint64_t now_ms) {
    if (now_ms != 0) now_ms = observe(now_ms);
    if (outgoing_status(now_ms) != OutgoingStatus::waiting) return false;
    const auto& frame = outgoing_->frame;
    if (answer.answer != wire::AnswerKind::accepted || answer.request_token != frame.own ||
        answer.answer_token != frame.target || answer.request_nonce != frame.nonce) return false;
    outgoing_->answered = true;
    PairingStart start{};
    start.role = PairingRole::initiator;
    start.code = request_code(frame.own, frame.target, frame.nonce, answer.answer_nonce);
    start.probe = outgoing_->probe;
    start.peer_token = frame.target;
    start.peer_salt = outgoing_->target_salt;
    start.peer_name = target_name_;
    start.machine_deadline_ms = now_ms + limits_.machine_ms;
    start_ = start;
    return true;
}

bool PeerRequestOwner::muted(const wire::Token& token, std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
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

RequestResult PeerRequestOwner::on_request(const wire::Request& request, std::uint64_t now_ms) {
    if (now_ms != 0) now_ms = observe(now_ms);
    // QR proofs (slice 6) and group joins (checkpoint 3) are not handled yet.
    if (request.kind != wire::RequestKind::chat || now_ms == 0 || !responder_.discoverable()) return RequestResult::ignored;
    const auto* ours = responder_.recent(request.target, now_ms);
    if (ours == nullptr || muted(request.own, now_ms)) return RequestResult::ignored;
    for (const auto& r : incoming_) {
        if (live(r, now_ms) && r.frame.own == request.own && r.frame.nonce == request.nonce) {
            return r.answered ? RequestResult::answer_again : RequestResult::repeat;
        }
    }
    // A free place, or the oldest request still waiting for the phone.
    IncomingRequest* slot = nullptr;
    for (auto& r : incoming_) if (!live(r, now_ms)) { slot = &r; break; }
    if (slot == nullptr) {
        for (auto& r : incoming_) {
            if (!r.answered && (slot == nullptr || r.order < slot->order)) slot = &r;
        }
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

std::size_t PeerRequestOwner::waiting_count(std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    std::size_t n = 0;
    for (const auto& r : incoming_) if (live(r, now_ms) && !r.answered) ++n;
    return n;
}

const IncomingRequest* PeerRequestOwner::waiting(std::size_t index, std::uint64_t now_ms) const {
    now_ms = seen(now_ms);
    for (const auto& r : incoming_) {
        if (!live(r, now_ms) || r.answered) continue;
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

std::optional<wire::Answer> PeerRequestOwner::accept(std::uint32_t id, std::uint64_t now_ms) {
    if (now_ms != 0) now_ms = observe(now_ms);
    auto* r = find_live(id, now_ms);
    if (r == nullptr || r->answered || !responder_.discoverable()) return std::nullopt;
    wire::Answer answer{};
    answer.request_token = r->frame.own;
    answer.answer_token = r->frame.target;
    answer.request_nonce = r->frame.nonce;
    if (!fill(answer.answer_nonce)) return std::nullopt;
    r->answered = true;
    r->answer = answer;
    // Kept through the machine window, so a repeated request gets the same answer.
    r->deadline_ms = now_ms + limits_.machine_ms;
    PairingStart start{};
    start.role = PairingRole::responder;
    start.code = request_code(answer.request_token, answer.answer_token, answer.request_nonce, answer.answer_nonce);
    start.probe = r->probe;
    start.peer_token = r->frame.own;
    start.peer_salt = r->frame.own_salt;
    start.peer_name.size = r->frame.name.size;
    std::copy(r->frame.name.bytes.begin(), r->frame.name.bytes.begin() + r->frame.name.size, start.peer_name.bytes.begin());
    start.machine_deadline_ms = now_ms + limits_.machine_ms;
    start_ = start;
    return answer;
}

bool PeerRequestOwner::not_now(std::uint32_t id, std::uint64_t now_ms) {
    if (now_ms != 0) now_ms = observe(now_ms);
    auto* r = find_live(id, now_ms);
    if (r == nullptr || r->answered) return false;
    *r = {};  // nothing is sent (SR-6)
    return true;
}

bool PeerRequestOwner::mute(std::uint32_t id, std::uint64_t now_ms) {
    if (now_ms != 0) now_ms = observe(now_ms);
    auto* r = find_live(id, now_ms);
    if (r == nullptr || r->answered) return false;
    auto* place = &muted_[0];
    for (auto& m : muted_) {
        if (m.until_ms <= now_ms) { place = &m; break; }
        if (m.until_ms < place->until_ms) place = &m;
    }
    *place = {r->frame.own, now_ms + limits_.mute_ms};
    *r = {};
    return true;
}

std::optional<PairingStart> PeerRequestOwner::take_start(std::uint64_t now_ms) {
    if (now_ms != 0) now_ms = observe(now_ms);
    auto start = start_;
    start_.reset();
    if (!start || start->machine_deadline_ms <= now_ms) return std::nullopt;
    return start;
}

void PeerRequestOwner::reset() {
    incoming_ = {};
    outgoing_.reset();
    muted_ = {};
    new_times_ = {};
    start_.reset();
    // latest_ms_ stays: a reset does not move the clock back.
}

}  // namespace opentrail::companion::discovery
