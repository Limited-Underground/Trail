#include "opentrail/direct_conversation_radio.hpp"
#include "opentrail/air_frame_version.hpp"

#include <algorithm>
#include <cstring>
#include <limits>

#include <sodium/utils.h>

#include "opentrail/direct_trust.hpp"
#include "opentrail/enrollment_candidate_session.hpp"
#include "opentrail/enrollment_identity_store.hpp"

namespace opentrail::security_evaluation {
bool F5RekeySession::sign_relay_message(const std::uint8_t* bytes, std::size_t size,
                                        std::array<std::uint8_t, 64>& output) {
    Guard guard(*this);
    return guard && source_ready_ && delivery::relay::is_message_signing_input(bytes, size) &&
           identity_.sign(bytes, size, output);
}
}  // namespace opentrail::security_evaluation

namespace opentrail::companion {
namespace {

constexpr auto kPurpose = security_evaluation::EnrollmentCandidateSession::kDirectPairingGroup;
// Rekey frame pacing, as the retained-pair messaging owner (I-140): a START is
// offered twice 1 s apart, then every 4-5 s while the attempt keeps it
// eligible.
// I-350 (bench 2026-12-13): every later handshake frame that waits for the
// other board's answer (the REPLY to the sixth frame, kinds 2 to 6) goes twice
// 1 s apart, then every 2-3 s until that answer comes or the attempt ends, at
// most kMaxHandshakeOffers times. From the CONFIRM on, F5 has retired the old
// keys (its handoff boundary), so two copies in one or two passes of a busy
// board left that board without keys until its attempt ended 60 s later. The
// last frame (kind 7) waits for nothing: it goes twice, and again whenever the
// other board repeats the frame it answers (at most kMaxLastFrameAnswers more).
constexpr unsigned kQuickOffers = 2, kMaxStartOffers = 12, kMaxHandshakeOffers = 10, kMaxRepeatAnswers = 8;
// I-511 (walk 2026-12-26): a board that waits for the last frame (kind 7) and
// hears packets it cannot read asks for it again at once: its own sixth frame
// goes again, at most this many extra times and 1 s apart.
constexpr unsigned kMaxPacketAsks = 12;
// So the last frame may answer every one of those copies: the board that waits
// for it has no keys until it arrives.
constexpr unsigned kMaxLastFrameAnswers = kMaxHandshakeOffers + kMaxPacketAsks;
constexpr std::uint64_t kRetryMs = 1000, kReofferMs = 4000, kReofferSpreadMs = 1000, kHandshakeReofferMs = 2000;

bool same(const security_evaluation::F5RekeySession::Frame& a,
          const security_evaluation::F5RekeySession::Frame& b) {
    return a.size && a.size == b.size && std::memcmp(a.bytes.data(), b.bytes.data(), a.size) == 0;
}

std::uint64_t big_endian(const std::uint8_t* bytes, unsigned size) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < size; ++i) value = (value << 8) | bytes[i];
    return value;
}

// D-353 review: only the version this firmware speaks; an offer from a newer
// partner is never routed (it used to start a conversation switch before the
// rekey session's header check refused it).
bool rekey_frame(const std::uint8_t* frame, std::size_t size) {
    return frame != nullptr && size >= 8 && std::memcmp(frame, "OTF5", 4) == 0 &&
           frame[4] == protocol::air::kF5RekeyVersion;
}

// Offers (kinds 1 and 2) name the conversation purpose and the rekey scope.
bool offer_frame(const std::uint8_t* frame, std::size_t size) {
    return rekey_frame(frame, size) && size >= 60 && (frame[5] == 1 || frame[5] == 2);
}

bool packet_frame(const std::uint8_t* frame, std::size_t size) {
    return frame != nullptr && size >= 4 && frame[0] == 'O' && frame[1] == 'T' && frame[2] == 1;
}

// A Packet-v1 DATA (byte 3 is the clear header type), not an ACK.
bool packet_data(const std::uint8_t* frame, std::size_t size) {
    return packet_frame(frame, size) && frame[3] == static_cast<std::uint8_t>(protocol::v1::Type::data);
}

}  // namespace

std::uint64_t DirectConversationRadio::clock(void* context) {
    return static_cast<DirectConversationRadio*>(context)->port_.now_ms();
}

bool DirectConversationRadio::read_trust(void* context, security_evaluation::InvitationKey& scope) {
    auto& self = *static_cast<DirectConversationRadio*>(context);
    return self.trust_ && self.trust_->read(scope);
}

bool DirectConversationRadio::seed_allowed(void* context) {
    auto& self = *static_cast<DirectConversationRadio*>(context);
    return self.live_ && self.port_.lanes_absent(self.live_->binding.scope);
}

bool DirectConversationRadio::trust_guard(void* context) {
    auto& self = *static_cast<DirectConversationRadio*>(context);
    return self.trust_ && self.trust_->available();
}

// ---- packet lanes (consent owner and text session) ----

bool DirectConversationRadio::claim(const DirectIdentity& scope, std::uint64_t generation) {
    if (!live_ || live_->binding.scope != scope || claim_) return false;
    if (!port_.claim_lanes(scope, generation)) return false;
    claim_ = Claim{scope, generation};
    return true;
}

DirectClaimStep DirectConversationRadio::claim_step(const DirectIdentity& scope, std::uint64_t generation) {
    if (!live_ || live_->binding.scope != scope || claim_) return DirectClaimStep::failed;
    const auto step = port_.claim_lanes_step(scope, generation);
    if (step == DirectClaimStep::done) claim_ = Claim{scope, generation};
    return step;
}

bool DirectConversationRadio::quiesce_and_retire(const DirectIdentity& scope, std::uint64_t generation) {
    if (claim_ && claim_->scope == scope && claim_->generation == generation) {
        // Stop the borrower and its queued copy before the lanes go.
        drop_text();
        claim_.reset();
    }
    return port_.retire_lanes(scope, generation);
}

DirectTextStoragePort::Lanes DirectConversationRadio::packet_lanes(std::size_t slot, const DirectIdentity& scope,
                                                                   std::uint64_t generation) {
    if (!live_ || live_->slot != slot || !claim_ || claim_->scope != scope || claim_->generation != generation)
        return {};
    return port_.lanes(scope, generation);
}

std::uint64_t DirectConversationRadio::ready_session(const DirectBinding& binding) {
    if (!live_ || !rekey_ || !(live_->binding == binding) ||
        !rekey_->ready_for_scope(binding.peer, binding.scope, kPurpose)) return 0;
    return rekey_->active_generation();
}

// ---- the live conversation ----

bool DirectConversationRadio::open(std::size_t slot, const DirectBinding& binding) {
    DirectScopeStores stores{};
    if (!port_.scope_stores(slot, stores) || !stores.journal || !stores.binding || !stores.completion ||
        !stores.membership || !stores.evidence || !stores.state || !stores.state_tail) return false;
    auto* identity = port_.acquire_identity();
    if (identity == nullptr) return false;
    identity_held_ = true;
    live_ = Live{slot, binding};
    // Bind the completion's local role to the actual board identity. The probe
    // never provisions or signs and retires its private seed copy.
    security_evaluation::InvitationKey local{};
    {
        security_evaluation::EnrollmentIdentityStore probe(*identity, random_);
        if (probe.load_existing() != security_evaluation::EnrollmentIdentityStore::LoadResult::ready ||
            !probe.public_key(local)) local.fill(0);
        probe.retire();
    }
    own_key_ = local;
    route_.set_own_key(local);
    step_end(Step::open_identity);
    trust_.emplace(*stores.journal, *stores.evidence, *stores.binding, *stores.completion, local);
    // The scope's verified D-112 transaction must be exactly this conversation.
    security_evaluation::InvitationKey trusted{};
    const bool trusted_scope = trust_->read(trusted) && trusted == binding.scope;
    step_end(Step::open_trust);
    if (!trusted_scope) {
        close_live();
        return false;
    }
    rekey_.emplace(Rekey::Stores{*identity, *stores.journal, *stores.membership, *stores.evidence,
                                 *stores.binding, *stores.state, *stores.state_tail},
                   random_, kPurpose, &clock, this, Rekey::Trust{&read_trust, this, &seed_allowed, &trust_guard});
    const bool initialized = rekey_->initialize();
    step_end(Step::open_rekey);
    if (!initialized) {
        close_live();
        return false;
    }
    pending_ = {};
    accepted_offers_ = 0;
    repeat_answers_ = 0;
    packet_asks_ = 0;
    next_packet_ask_ms_ = 0;
    last_frame_heard_ = false;
    attempts_ = 0;
    next_offer_ms_ = 0;
    next_start_ms_ = 0;
    rekey_scopes_[slot] = RekeyScope{binding, rekey_->packet_owner()};
    since_ms_ = port_.now_ms();
    start_left_ms_.reset();
    return true;
}

void DirectConversationRadio::drop_text() {
    if (queued_ == Queued::text) {
        port_.discard_queued();
        queued_ = Queued::none;
    }
    if (text_) {
        text_.reset();
        fail_queued_sends();
    }
    peer_ready_ = false;
    // A receipt in flight stays queued for the next session (I-213).
    receipt_out_ = 0;
    // D-287: the next lease sends this board's name again.
    name_out_ = false;
    name_done_ = false;
    name_stale_ = false;
    name_tries_ = 0;
    next_name_ms_ = 0;
    // D-296: and its half of the contact secret.
    secret_out_ = false;
    secret_done_ = false;
    secret_tries_ = 0;
    next_secret_ms_ = 0;
    secret_untrusted_noted_ = false;
    text_generation_ = 0;
    // D-286: sharing and pins outlive new keys; only the frame in flight goes.
    position_in_flight_ = false;
    stop_in_flight_ = false;
}

void DirectConversationRadio::clear_location(std::size_t slot) {
    if (slot >= pins_.size()) return;
    pins_[slot] = {};
    sent_[slot] = {};
    from_before_[slot].reset();
    asked_[slot] = {};
    answers_[slot] = {};
}

bool DirectConversationRadio::sent_before_start(std::size_t slot, std::uint64_t now) const {
    return from_before_[slot] && live_ && *from_before_[slot] == live_->binding && started_ms_ &&
           now >= *started_ms_ && now - *started_ms_ < kRemovePinMs;
}

void DirectConversationRadio::close_live() {
    drop_text();
    if (queued_ != Queued::none) {
        port_.discard_queued();
        queued_ = Queued::none;
    }
    pending_ = {};
    queued_copy_ = {};
    if (rekey_) {
        rekey_->close();
        rekey_.reset();
    }
    if (trust_) {
        trust_->retire();
        trust_.reset();
    }
    if (identity_held_) {
        port_.release_identity();
        identity_held_ = false;
    }
    // The durable claim stays with the consent owner's record; it is retired
    // through quiesce_and_retire when this conversation activates again or ends.
    claim_.reset();
    live_.reset();
    heard_ms_.reset();
    renew_ = false;
    paired_until_ms_ = 0;
}

void DirectConversationRadio::rest_live(std::uint64_t now) {
    if (live_) {
        rest_until_[live_->slot] = now + kSlotRestMs;
        heard_[live_->slot].reset();  // I-511: it does not work now
    }
    close_live();
}

void DirectConversationRadio::release_slot(std::size_t slot, const DirectBinding* ending) {
    if (live_ && live_->slot == slot) close_live();
    // End or Block: the chat's phone lease ends with it; the kept sharing
    // choice is left as it is (D-335, D-346).
    if (ending != nullptr && location_ != nullptr) location_->conversation_ended(direct_location_scope_id(ending->scope));
    clear_location(slot);
    for (auto& in : inbox_)
        if (in.used && in.slot == slot) in = {};
    for (auto& out : outbox_)
        if (out.used && out.slot == slot) out = {};
    for (auto& receipt : receipts_)
        if (receipt.used && receipt.slot == slot) receipt = {};
    if (slot < peer_names_.size()) peer_names_[slot] = {};
    if (slot < heard_.size()) {
        idle_since_[slot].reset();
        heard_[slot].reset();
        waiting_next_ms_[slot] = 0;
    }
}

void DirectConversationRadio::close() {
    close_live();
    claim_.reset();
    allowed_ = false;
}

// I-511: an accepted chat that never had keys and has not had its first turn.
std::optional<std::size_t> DirectConversationRadio::just_paired(std::uint64_t now) const {
    if (now < next_paired_turn_ms_) return std::nullopt;
    for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
        const auto entry = owner_->entry(slot);
        if (entry.state == DirectEntryState::accepted && owner_->held_generation(entry.binding) == 0 &&
            !(paired_turn_[slot] && *paired_turn_[slot] == entry.binding)) return slot;
    }
    return std::nullopt;
}

void DirectConversationRadio::pick(std::uint64_t now) {
    // A rest left by the slot's earlier chat does not count for a new one.
    if (const auto slot = just_paired(now)) {
        const auto binding = owner_->entry(*slot).binding;
        paired_turn_[*slot] = binding;
        next_paired_turn_ms_ = now + kPairedTurnEveryMs;
        if (open(*slot, binding)) {
            paired_until_ms_ = now + kPairedTurnMs;
            return;
        }
        rest_until_[*slot] = now + kSlotRestMs;
    }
    for (std::size_t step = 0; step < DirectConversationOwner::kConversations; ++step) {
        const auto slot = (next_pick_ + step) % DirectConversationOwner::kConversations;
        if (now < rest_until_[slot]) continue;
        const auto entry = owner_->entry(slot);
        if (entry.state != DirectEntryState::accepted) continue;
        next_pick_ = (slot + 1) % DirectConversationOwner::kConversations;
        if (open(slot, entry.binding)) return;
        rest_until_[slot] = now + kSlotRestMs;
    }
}

bool DirectConversationRadio::busy() const {
    if (rekey_ && rekey_->candidate_active()) return true;
    return text_ && (text_->send_state() == DirectTextSession::SendState::queued || text_->receipt_in_flight() ||
                     text_->name_in_flight());
}

// A peer's START for another accepted conversation. The live one gives way only
// when may_switch allows it, at most every kSwitchMs. Only a conversation whose
// own verified rekey scope matches the frame takes it; the rekey checks the
// signature. I-511: a START that names no accepted chat closes nothing, and
// the chat it names is opened directly. Only a chat not opened since the board
// started is opened to learn its scope.
void DirectConversationRadio::route_start(const std::uint8_t* frame, std::uint64_t now) {
    security_evaluation::InvitationKey wanted{};
    std::memcpy(wanted.data(), frame + 28, wanted.size());
    if (rekey_ && rekey_->packet_owner() == wanted) return;
    std::optional<std::size_t> named;
    bool unknown = false;
    for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
        const auto entry = owner_->entry(slot);
        if (entry.state != DirectEntryState::accepted) continue;
        const auto& known = rekey_scopes_[slot];
        if (!known || !(known->binding == entry.binding)) unknown = true;
        else if (known->scope == wanted) named = slot;
    }
    if (!named && !unknown) return;
    if (live_ && !may_switch(now)) return;
    if (now < next_switch_ms_) return;
    next_switch_ms_ = now + kSwitchMs;
    const auto previous = live_ ? std::optional<std::size_t>{live_->slot} : std::nullopt;
    close_live();
    step_begin();  // I-418: the open's parts are timed from here, outside a pass
    for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
        const auto entry = owner_->entry(slot);
        if (entry.state != DirectEntryState::accepted || (named && slot != *named)) continue;
        const auto& known = rekey_scopes_[slot];
        if (!named && known && known->binding == entry.binding) continue;
        if (!open(slot, entry.binding)) continue;
        if (rekey_->packet_owner() == wanted) return;
        close_live();
    }
    // It does not open: carry on with the previous conversation on the next pick.
    if (previous) next_pick_ = *previous;
}

bool DirectConversationRadio::may_switch(std::uint64_t now) const {
    if (!live_) return true;
    // I-511: the first turn of a chat just paired, until its keys are ready.
    if (!text_ && now < paired_until_ms_) return false;
    // A START nobody has answered gives way; an answered handshake, a text, a
    // receipt or a name in flight does not.
    if (busy() && !only_unanswered_start()) return false;
    // New keys whose lanes are still being saved, one step per pass. Asked of
    // the rekey itself: the last frame can bring the keys between two passes.
    if (rekey_ && rekey_->active_generation() != 0 && !text_) return false;
    return !text_ || now < since_ms_ || now - since_ms_ >= kChatDwellMs;
}

std::optional<std::size_t> DirectConversationRadio::waiting_slot(std::uint64_t now) const {
    if (!live_) return std::nullopt;
    const auto waits = [&](std::size_t slot, const DirectBinding& binding) {
        if (slot == live_->slot || slot >= waiting_next_ms_.size() || now < waiting_next_ms_[slot] ||
            now < rest_until_[slot]) return false;
        const auto entry = owner_->entry(slot);
        return entry.state == DirectEntryState::accepted && entry.binding == binding;
    };
    const Held* text = nullptr;
    for (const auto& h : held_)
        if (h.used && waits(h.slot, h.binding) && (text == nullptr || h.before(*text))) text = &h;
    if (text != nullptr) return text->slot;
    const Receipt* next = nullptr;
    for (const auto& r : receipts_)
        if (r.used && r.attempts < kReceiptAttempts && waits(r.slot, r.binding) &&
            (next == nullptr || r.order < next->order)) next = &r;
    if (next != nullptr) return next->slot;
    for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
        const auto binding = owner_->entry(slot).binding;
        if (waits(slot, binding) && owner_->held_generation(binding) == 0) return slot;
    }
    return std::nullopt;
}

void DirectConversationRadio::note_heard(std::uint64_t now) {
    heard_ms_ = now;  // I-411: the other board answers on this chat's keys
    if (!live_) return;
    heard_[live_->slot] = Heard{live_->binding.peer, now};
    waiting_next_ms_[live_->slot] = 0;
}

void DirectConversationRadio::asked_again(const DirectIdentity& peer, std::uint64_t now) {
    if (!live_ || !(live_->binding.peer == peer) || !text_ || !rekey_ || renew_ || rekey_->candidate_active() ||
        now < next_asked_ms_) return;
    // I-511: the other board was just heard on these keys, or on the handshake
    // that makes them: it has them, or gets them from the last frame's repeats.
    // One that lost its keys since then starts new ones itself.
    if (heard_ms_ && now >= *heard_ms_ && now - *heard_ms_ < kAskedHeardMs) return;
    next_asked_ms_ = now + kStartRetryMs;
    renew_ = true;
    next_start_ms_ = std::min(next_start_ms_, now);
}

// ---- radio ----

radio::SendResult DirectConversationRadio::queue(radio::ByteView frame, std::uint64_t now, Queued kind) {
    const auto status = radio_.status();
    if (!may_send_ || queued_ != Queued::none || status.transmit_queue_depth != 0 ||
        status.state == radio::RadioState::transmitting)
        return {radio::RadioError::busy, 0};
    if (!frame.data || !frame.size || frame.size > queued_copy_.bytes.size())
        return {radio::RadioError::invalid_argument, 0};
    // MeshTrail Repeater: a chat frame may go in the relay form. The checks
    // before launch stay on the exact chat frame (queued_copy_).
    radio::ByteView air = frame;
    RelayFrame relayed{};
    const bool routed = relay_on_ && live_ && kind == Queued::text;
    if (routed) {
        if (route_.answer_waits(frame, now) || route_.copy_waits(live_->binding.peer, frame, now)) return {radio::RadioError::busy, 0};
        if (const auto repeater = route_.choose(live_->binding.peer, frame, now)) {
            if (const auto size = relay_form(repeater, frame, relayed)) air = {relayed.data(), size};
            else ++relay_counters_.not_signed;
        }
    }
    const bool keys = relay_on_ && live_ && kind == Queued::rekey;
    if (keys) {
        const auto way = route_.choose_renewal(live_->binding.peer, frame, now);
        if (way.wait) return {radio::RadioError::busy, 0};
        if (way.repeater) {
            if (const auto size = delivery::relay::build_renewal(way.repeater, own_key_, live_->binding.peer, frame,
                                                                 relayed.data(), relayed.size()))
                air = {relayed.data(), size};
        }
    }
    // The priority is that of the chat frame, in the relay form too.
    auto sent = radio_.send_as(air, now, air_priority(frame, kind));
    if (sent.accepted() && sent.accepted_bytes == air.size) {
        sent.accepted_bytes = frame.size;
        if (routed) route_.sent(frame, air.size != frame.size, now);
        if (keys) route_.renewal_sent(frame, air.size != frame.size, now);
        if (air.size != frame.size) ++(keys ? relay_counters_.keys_sent : relay_counters_.sent);
        queued_ = kind;
        queued_copy_ = {};
        queued_copy_.size = frame.size;
        std::memcpy(queued_copy_.bytes.data(), frame.data, frame.size);
    }
    return sent;
}

std::size_t DirectConversationRadio::relay_form(std::uint32_t repeater, radio::ByteView packet, RelayFrame& out) {
    std::array<std::uint8_t, delivery::relay::kSigningInputCapacity> input{};
    const auto size = delivery::relay::message_signing_input(repeater, packet, input);
    delivery::relay::Signature signature{};
    const auto started = step_clock_ ? step_clock_() : 0;
    if (!size || !rekey_ || !rekey_->sign_relay_message(input.data(), size, signature)) return 0;
    if (step_clock_) {
        const auto spent = std::max<std::int64_t>(0, step_clock_() - started);
        relay_counters_.sign_most_us = std::max(relay_counters_.sign_most_us, static_cast<std::uint32_t>(spent));
    }
    return delivery::relay::build_message(repeater, packet, signature, out.data(), out.size());
}

// Whether a Packet-v1 frame names the live chat's contact and this board.
bool DirectConversationRadio::live_chat_frame(radio::ByteView packet) const {
    delivery::relay::PacketFacts facts{};
    return live_ && delivery::relay::parse_packet(packet, facts) &&
           facts.recipient == delivery::relay::alias8(own_key_) &&
           facts.sender == delivery::relay::alias8(live_->binding.peer);
}

void DirectConversationRadio::receive_relay(radio::ByteView frame, std::uint64_t now) {
    using Came = delivery::RelayRoute::Came;
    if (route_.on_announcement(frame, now)) {
        ++relay_counters_.announcements;
        return;
    }
    delivery::relay::View view{};
    if (delivery::relay::parse(frame, view) != delivery::relay::Error::none) return;
    const bool keys = view.kind == delivery::relay::Kind::renewal;
    // A renewal names this board; the renewal itself checks whose it is, as for
    // a direct one, and may belong to a chat that is not live.
    if (keys ? own_key_ == delivery::relay::PublicKey{} || view.recipient != delivery::relay::alias4(own_key_) : !live_chat_frame(view.inner)) return;
    if (bench_relay_only_ && !view.passed_on) {
        ++relay_counters_.bench_ignored;
        return;
    }
    const auto came = view.passed_on ? Came::through_repeater : Came::relay_form;
    if (!keys) {
        (void)take_packet(view.inner, came, now);
        return;
    }
    if (route_.is_renewal_copy(view.inner, came, now)) {
        ++relay_counters_.copies;
        return;
    }
    (void)take_renewal(view.inner.data, view.inner.size, came, now);
}

void DirectConversationRadio::offer(const Rekey::Frame& frame) {
    if (!frame.size || same(frame, pending_)) return;
    if (queued_ == Queued::rekey) {
        port_.discard_queued();
        queued_ = Queued::none;
    }
    pending_ = frame;
    accepted_offers_ = 0;
    repeat_answers_ = 0;
    packet_asks_ = 0;
    next_offer_ms_ = 0;
}

// I-350: the rekey answered the other board's repeated frame with the frame
// already offered here. The other board missed it: it goes again at once.
void DirectConversationRadio::answer(const Rekey::Frame& frame) {
    if (frame.size && same(frame, pending_)) {
        const bool last = frame.size > 5 && frame.bytes[5] == 7;
        if (repeat_answers_ < (last ? kMaxLastFrameAnswers : kMaxRepeatAnswers)) {
            ++repeat_answers_;
            next_offer_ms_ = 0;
        }
        return;
    }
    offer(frame);
}

// I-511: the other board already uses the new keys, so it has the sixth frame,
// and this board missed the last one. The packet itself proves nothing and is
// not read; it only brings the next copy of a frame offered here anyway. The
// other board answers a repeat with its last frame.
void DirectConversationRadio::ask_last_frame(std::uint64_t now) {
    if (!rekey_ || !rekey_->candidate_active() || pending_.size <= 5 || pending_.bytes[5] != 6 ||
        packet_asks_ >= kMaxPacketAsks || now < next_packet_ask_ms_) return;
    ++packet_asks_;
    next_packet_ask_ms_ = now + kRetryMs;
    next_offer_ms_ = 0;
}

void DirectConversationRadio::send_offer(std::uint64_t now) {
    if (!pending_.size || !rekey_) return;
    const auto kind = pending_.size > 5 ? pending_.bytes[5] : 0;
    const bool start = kind == 1;
    // Kinds 2 to 6 wait for the other board's next frame (I-350).
    const bool awaits_answer = kind >= 2 && kind <= 6;
    const unsigned limit = (start ? kMaxStartOffers : awaits_answer ? kMaxHandshakeOffers : kQuickOffers) +
                           repeat_answers_ + packet_asks_;
    if (accepted_offers_ >= limit || now < next_offer_ms_) return;
    // Each copy leaves at least 1 s before the attempt ends.
    const auto end = rekey_->attempt_deadline();
    if (end < kRetryMs || now > end - kRetryMs || !rekey_->frame_eligible(pending_)) return;
    if (!queue({pending_.bytes.data(), pending_.size}, now, Queued::rekey).accepted()) return;
    queued_latest_ms_ = end - kRetryMs;
    ++accepted_offers_;
    std::uint64_t spread = kReofferSpreadMs / 2;
    std::array<std::uint8_t, 2> bytes{};
    const auto filled = random_.fill(bytes.data(), bytes.size());
    if (filled.ok() && filled.bytes_written == bytes.size())
        spread = ((std::uint64_t{bytes[0]} << 8) | bytes[1]) % (kReofferSpreadMs + 1);
    next_offer_ms_ = now + (accepted_offers_ < kQuickOffers ? kRetryMs
                                                            : (start ? kReofferMs : kHandshakeReofferMs) + spread);
}

// How soon a frame may go. Nothing in the frame says it.
radio::AirPriority DirectConversationRadio::air_priority(radio::ByteView frame, Queued kind) const {
    // Keys: the first frame starts something, the others answer one.
    if (kind == Queued::rekey)
        return frame.size > 5 && frame.data[5] == 1 ? radio::AirPriority::normal : radio::AirPriority::prompt;
    if (!packet_data(frame.data, frame.size)) return radio::AirPriority::prompt;  // a confirmation
    if (text_ && (text_->location_in_flight() || text_->name_in_flight())) return radio::AirPriority::background;
    if (text_ && text_first_ && text_->send_state() == DirectTextSession::SendState::queued &&
        !text_->receipt_in_flight() && !text_->secret_in_flight())
        return radio::AirPriority::urgent;
    return radio::AirPriority::normal;
}

bool DirectConversationRadio::urgent_waiting() const {
    if (!text_ || !live_) return false;
    if (text_first_ && text_->send_state() == DirectTextSession::SendState::queued)
        return text_->offer_due(port_.now_ms());
    return !text_->data_waiting() && std::any_of(held_.begin(), held_.end(), [&](const Held& h) {
        return h.used && h.first && h.slot == live_->slot && h.binding == live_->binding;
    });
}

void DirectConversationRadio::launch_busy() {
    if (queued_ == Queued::text && text_ && packet_data(queued_copy_.bytes.data(), queued_copy_.size))
        text_->unsent(port_.now_ms());
}

void DirectConversationRadio::launch_dropped() {
    if (queued_ == Queued::rekey && accepted_offers_) {
        --accepted_offers_;
        next_offer_ms_ = 0;
    }
    // This copy never left: the next one goes the way this one should have.
    if (queued_ != Queued::none) route_.not_sent();
    queued_ = Queued::none;
}

bool DirectConversationRadio::launch_allowed() {
    const auto now = port_.now_ms();
    if (!allowed_ || !live_) return false;
    if (queued_ == Queued::rekey) {
        if (!rekey_ || !rekey_->frame_eligible(queued_copy_) || now > queued_latest_ms_) return false;
        if (queued_copy_.size > 5 && queued_copy_.bytes[5] == 1) start_left_ms_ = now;
        route_.leaves(now);
        return true;
    }
    if (queued_ == Queued::text) {
        if (!text_) return false;
        // Stop wins at the last moment too: a position queued before the
        // person turned sharing off (or the chat's choice ended) never goes.
        // Its single attempt then simply ends (no key renewal). While it
        // waits, the only DATA is that position; an ACK this board owes the
        // other one still goes.
        if (position_in_flight_ && text_->location_in_flight() &&
            packet_data(queued_copy_.bytes.data(), queued_copy_.size) && !still_sharing(now)) {
            ++location_counters_.dropped_at_launch;
            return false;
        }
        if (!text_->frame_eligible({queued_copy_.bytes.data(), queued_copy_.size}, now)) return false;
        route_.leaves(now);
        return true;
    }
    return false;
}

bool DirectConversationRadio::still_sharing(std::uint64_t now) {
    if (location_ == nullptr || !text_ || !live_ || text_generation_ == 0) return false;
    return location_->direct_share(text_->location_scope(), text_generation_, now).sharing;
}

bool DirectConversationRadio::has_work() const {
    return queued_ != Queued::none || (pending_.size && rekey_ && rekey_->candidate_active()) || busy() ||
           (text_ && (text_->location_in_flight() || text_->receipt_in_flight() || text_->name_in_flight()));
}

bool DirectConversationRadio::only_unanswered_start() const {
    if (queued_ != Queued::none || !rekey_ || !rekey_->candidate_active()) return false;
    if (pending_.size <= 5 || pending_.bytes[5] != 1) return false;  // kind 1: START
    return !(text_ && (text_->send_state() == DirectTextSession::SendState::queued || text_->location_in_flight() ||
                       text_->receipt_in_flight() || text_->name_in_flight()));
}

void DirectConversationRadio::ensure_text(std::uint64_t now) {
    const auto& binding = live_->binding;
    auto grant = owner_->traffic_grant(binding);
    if (!grant) {
        // A fresh session: retire the old generation and claim the next one.
        drop_text();
        renew_ = false;
        // The old text session (the only borrower of the lease bindings) is
        // gone: free the retired lease slots, or the third renewal in this
        // radio session finds none and rests the chat.
        rekey_->release_retired_leases();
        // Each activation writes the catalog: a failure rests the conversation.
        // I-288: paced, it takes one durable step per pass and answers busy
        // until done; the conversation keeps the radio and no text starts.
        // I-396: activation writes; the checks inside it and after it read
        // the durable sources afresh.
        const bool in_pass = rekey_->in_pass();
        rekey_->end_pass();
        const auto activated = owner_->activate(binding);
        if (in_pass && rekey_) rekey_->begin_pass();
        ++activation_steps_;  // every pass, the last one too (it also starts the text)
        if (activated == DirectResult::busy) return;
        if (activated != DirectResult::ok || !(grant = owner_->traffic_grant(binding))) {
            rest_live(now);
            return;
        }
        ++activations_completed_;
    }
    if (text_ && text_generation_ == grant->generation &&
        text_->send_state() != DirectTextSession::SendState::closed) return;
    drop_text();
    text_.emplace(*owner_, binding, *rekey_, *this, air_);
    if (now > std::numeric_limits<std::uint64_t>::max() - kTextLifetimeMs ||
        !text_->start(now, now + kTextLifetimeMs)) {
        text_.reset();
        rest_live(now);
        return;
    }
    text_generation_ = grant->generation;
    peer_ready_ = last_frame_heard_;
    since_ms_ = now;
}

void DirectConversationRadio::take_inbound(std::uint64_t now) {
    if (!text_ || !live_) return;
    auto free = std::find_if(inbox_.begin(), inbox_.end(), [](const Inbound& in) { return !in.used; });
    // Full: leave a text unread, so further DATA is refused until the phone
    // reads. A location frame is taken either way.
    const auto text = text_->take_received(now, free != inbox_.end());
    if (!text) return;
    if (text->kind == DirectTextSession::Payload::location) {
        keep_location(text->location, now);
        return;
    }
    if (text->kind == DirectTextSession::Payload::receipt) {
        mark_collected(text->collected_id);
        return;
    }
    if (text->kind == DirectTextSession::Payload::secret) {
        take_secret(live_->binding, text->bytes.data(), text->size);
        return;
    }
    if (text->kind == DirectTextSession::Payload::name) {
        // D-287: kept with this conversation; a later name replaces it.
        if (text->size == 0 || text->size > direct_name::max_name_bytes) return;
        auto& kept = peer_names_[live_->slot];
        kept = {};
        kept.held = true;
        kept.binding = live_->binding;
        kept.name.size = static_cast<std::uint8_t>(text->size);
        std::copy_n(text->bytes.begin(), text->size, kept.name.bytes.begin());
        ++name_counters_.received;
        return;
    }
    if (free == inbox_.end() || text->size == 0 || text->size > kDirectConfigurationMaxTextBytes) return;
    // I-213: a resend that arrived before the phone took the first copy.
    const auto sender = text->identity.message_id;
    for (const auto& in : inbox_)
        if (in.used && in.slot == live_->slot && in.binding == live_->binding && in.sender == sender) return;
    // I-538: nothing new for an ended chat: only the receipt goes again.
    if (owner_->ended(live_->slot) && was_collected(direct_location_scope_id(live_->binding.scope), sender)) {
        (void)hold_receipt(live_->slot, live_->binding, sender);
        return;
    }
    if (++serial_ == 0) serial_ = 1;
    *free = {};
    free->used = true;
    free->slot = live_->slot;
    free->binding = live_->binding;
    free->serial = serial_;
    free->sender = sender;
    free->size = static_cast<std::uint8_t>(text->size);
    std::copy_n(text->bytes.begin(), text->size, free->bytes.begin());
    // I-538: the other person writes in a chat this person ended: it opens
    // again. (Lost in a power cut, the text comes again: it is not collected.)
    if (owner_->ended(live_->slot)) {
        const bool in_pass = rekey_ && rekey_->in_pass();
        if (in_pass) rekey_->end_pass();  // I-396: a write; later checks read afresh
        owner_->text_arrived(live_->slot);
        if (in_pass && rekey_) rekey_->begin_pass();
    }
}

// ---- I-538: chats ended while someone still shares ----

bool DirectConversationRadio::may_share(const DirectBinding& binding, std::uint64_t now) {
    if (location_ == nullptr) return false;
    const auto share = location_->direct_share(direct_location_scope_id(binding.scope),
                                               owner_->held_generation(binding), now);
    return share.sharing || !share.known;
}

bool DirectConversationRadio::link_needed(std::size_t slot, const DirectBinding& binding) {
    if (owner_ == nullptr || slot >= sent_.size()) return false;
    return may_share(binding, port_.now_ms()) || owner_->peer_shares(slot) ||
           (sent_[slot].out && sent_[slot].binding == binding);
}

bool DirectConversationRadio::known_to_share(std::size_t slot, const DirectBinding& binding) {
    if (owner_ == nullptr || slot >= pins_.size()) return false;
    const auto now = port_.now_ms();
    const auto& pin = pins_[slot];
    return may_share(binding, now) ||
           (pin.held && pin.binding == binding && now >= pin.received_ms &&
            std::uint64_t{pin.fix_age_ms} + (now - pin.received_ms) < kRemovePinMs);
}

void DirectConversationRadio::chat_ended(std::size_t slot, const DirectBinding& binding) {
    // A text the phone has not taken comes again from the other phone (D-264)
    // and then opens a new chat; one that waits here never goes.
    for (auto& in : inbox_)
        if (in.used && in.slot == slot && in.binding == binding) in = {};
    drop_stale_held();
}

void DirectConversationRadio::note_peer_shares(bool shares) {
    if (owner_ == nullptr || !live_ || owner_->peer_shares(live_->slot) == shares) return;
    const bool in_pass = rekey_ && rekey_->in_pass();
    if (in_pass) rekey_->end_pass();  // I-396: a write; later checks read afresh
    owner_->set_peer_shares(live_->slot, shares);
    if (in_pass && rekey_) rekey_->begin_pass();
}

void DirectConversationRadio::settle_ended(std::uint64_t now) {
    if (now < next_settle_ms_) return;
    next_settle_ms_ = now + kEndedCheckMs;
    for (std::size_t slot = 0; slot < idle_since_.size(); ++slot) {
        if (!owner_->ended(slot)) {
            idle_since_[slot].reset();
            continue;
        }
        const auto binding = owner_->entry(slot).binding;
        if (may_share(binding, now) || owner_->peer_shares(slot)) {
            idle_since_[slot].reset();
            continue;
        }
        if (!idle_since_[slot]) idle_since_[slot] = now;
        const auto idle = now - *idle_since_[slot];
        const bool stop_waits = (sent_[slot].out && sent_[slot].binding == binding) ||
                                (from_before_[slot] && *from_before_[slot] == binding && started_ms_ &&
                                 now - *started_ms_ < kRemovePinMs);
        if (idle < (stop_waits ? kRemovePinMs : kEndedSettleMs)) continue;
        // An acknowledgement still on its way out goes first.
        if (live_ && live_->slot == slot && queued_ != Queued::none) continue;
        (void)owner_->end(binding);
        return;  // at most one per check: it writes several records
    }
}

void DirectConversationRadio::keep_location(const location::v1::Frame& frame, std::uint64_t now) {
    namespace loc = location::v1;
    if (!live_ || !text_ || frame.scope.kind != loc::ScopeKind::direct || frame.scope.id != text_->location_scope())
        return;
    auto& pin = pins_[live_->slot];
    if (frame.event == loc::Event::request) {
        // Request location: answered only while this board shares with this
        // chat, at most once per kRequestWindowMs, with the next fresh fix
        // within kAnswerWaitMs. A request never turns sharing on.
        ++location_counters_.requests_received;
        auto& answer = answers_[live_->slot];
        if (!(answer.binding == live_->binding)) answer = Answer{live_->binding};
        const bool sharing = location_ != nullptr &&
                             location_->direct_share(frame.scope.id, text_generation_, now).sharing;
        if (!sharing || answer.due ||
            (answer.any && now >= answer.last_ms && now - answer.last_ms < kRequestWindowMs)) {
            ++location_counters_.requests_refused;
            return;
        }
        answer.due = true;
        answer.until_ms = now + kAnswerWaitMs;
        return;
    }
    if (frame.event == loc::Event::none) {
        // I-412: the answer to this board's request when the other device had
        // no fresh fix. Taken only while that request's window is open.
        auto& asked = asked_[live_->slot];
        if (!(asked.binding == live_->binding) || !asked.held || now < asked.at_ms ||
            now - asked.at_ms >= kRequestWindowMs) return;
        asked.no_fix = true;
        asked.no_fix_ms = now;
        ++location_counters_.none_received;
        return;
    }
    if (frame.event == loc::Event::stop) {
        pin = {};
        note_peer_shares(false);
        return;
    }
    pin = Pin{true, live_->binding, frame.position, frame.fix_age_ms, now};
    ++location_counters_.received;
    note_peer_shares(true);
    // I-412: a position answers whatever "no position" said before.
    if (asked_[live_->slot].binding == live_->binding) asked_[live_->slot].no_fix = false;
}

// This board's own position (requirement 7, D-286 to D-288): at once when
// sharing starts, then every kLocationIntervalMs while there is a fresh fix
// (none: nothing goes, the other pin ages); one stop once sharing ends if a
// position went, or may have gone before a restart (I-537). A stop the other
// board did not acknowledge goes again, kStopAttempts in all (I-538). Sharing and its interval outlive new keys. Text goes first:
// nothing starts while a DATA waits.
void DirectConversationRadio::share_location(std::uint64_t now) {
    namespace loc = location::v1;
    if (location_ == nullptr || !text_ || !live_ || text_generation_ == 0 || text_->data_waiting()) return;
    const auto scope = text_->location_scope();
    if (scope == 0) return;
    auto& sent = sent_[live_->slot];
    if (!(sent.binding == live_->binding)) sent = Sent{live_->binding};
    // The person's Request location goes first (one DATA at a time).
    auto& asked = asked_[live_->slot];
    if (!(asked.binding == live_->binding)) asked = Asked{live_->binding};
    if (asked.due) {
        if (now < asked.at_ms || now - asked.at_ms >= kRequestWindowMs) {
            asked.due = false;  // it never found a moment to go: the window is over
        } else {
            if (send_request(scope, now)) asked.due = false;
            return;
        }
    }
    auto share = location_->direct_share(scope, text_generation_, now);
    auto& frame = share.frame;
    if (frame && (frame->event != loc::Event::position || frame->scope.kind != loc::ScopeKind::direct ||
                  frame->scope.id != scope)) frame.reset();
    // An answer to the other board's request goes with the next fresh fix,
    // whatever the interval says, while this board still shares.
    auto& answer = answers_[live_->slot];
    if (!(answer.binding == live_->binding)) answer = Answer{live_->binding};
    if (answer.due && !share.sharing) answer.due = false;
    if (answer.due && now > answer.until_ms) {
        // I-412: no fresh fix came in time: answer "no position right now",
        // so the asking phone is not left waiting with nothing.
        if (++location_sequence_ >= kDirectIdSequenceLimit) location_sequence_ = 1;
        const loc::Frame none{{loc::ScopeKind::direct, scope}, loc::Event::none, {}, 0};
        if (!text_->send_location(kDirectLocationIdBit | location_sequence_, none, now)) return;
        position_in_flight_ = stop_in_flight_ = false;
        answer.due = false;
        answer.any = true;
        answer.last_ms = now;
        ++location_counters_.requests_answered_none;
        return;
    }
    const bool answering = answer.due;
    if (!share.sharing) {
        // Off: the next on sends at once.
        sent.any = false;
        // Choices that cannot be read yet are not an off.
        if (!sent.out) {
            if (!share.known || !sent_before_start(live_->slot, now)) return;
            sent.out = true;
            sent.stops = 0;
        }
        if (sent.stops != 0 && now < sent.next_stop_ms) return;
        if (sent.stops >= kStopAttempts) {
            sent.out = false;
            return;
        }
        frame = loc::Frame{{loc::ScopeKind::direct, scope}, loc::Event::stop, {}, 0};
    } else if (from_before_[live_->slot] && *from_before_[live_->slot] == live_->binding) {
        // Shared before this start and still on: the other board counts on a
        // stop whenever it ends, also when no position went since (I-538).
        sent.out = true;
        sent.stops = 0;
        from_before_[live_->slot].reset();
    }
    if (share.sharing &&
        (!frame || (!answering && sent.any && now >= sent.at_ms && now - sent.at_ms < kLocationIntervalMs)))
        return;
    // Location IDs stay below the receipt space (I-213).
    if (++location_sequence_ >= kDirectIdSequenceLimit) location_sequence_ = 1;
    const auto id = kDirectLocationIdBit | location_sequence_;
    const bool stop = frame->event == loc::Event::stop;
    const bool queued = text_->send_location(id, *frame, now);
    frame.reset();
    if (!queued) return;
    position_in_flight_ = !stop;
    stop_in_flight_ = stop;
    sent.out = true;  // until a stop is acknowledged
    from_before_[live_->slot].reset();
    if (stop) {
        ++sent.stops;
        sent.next_stop_ms = now + kStopRetryMs;
        ++location_counters_.stops;
        return;
    }
    sent.stops = 0;
    sent.any = true;
    sent.at_ms = now;  // an answer restarts the interval too
    ++location_counters_.sent;
    if (answering) {
        answer.due = false;
        answer.any = true;
        answer.last_ms = now;
        ++location_counters_.requests_answered;
    }
    if (share.source == loc::Source::board) ++location_counters_.sent_board;
    if (share.source == loc::Source::phone) ++location_counters_.sent_phone;
}

bool DirectConversationRadio::send_request(std::uint64_t scope, std::uint64_t now) {
    namespace loc = location::v1;
    if (++location_sequence_ >= kDirectIdSequenceLimit) location_sequence_ = 1;
    const loc::Frame request{{loc::ScopeKind::direct, scope}, loc::Event::request, {}, 0};
    if (!text_->send_location(kDirectLocationIdBit | location_sequence_, request, now)) return false;
    position_in_flight_ = stop_in_flight_ = false;
    ++location_counters_.requests_sent;
    return true;
}

bool DirectConversationRadio::peer_shares(std::size_t slot, std::uint64_t now) const {
    const auto& pin = pins_[slot];
    if (!pin.held || !live_ || live_->slot != slot || !(pin.binding == live_->binding) || now < pin.received_ms)
        return false;
    return std::uint64_t{pin.fix_age_ms} + (now - pin.received_ms) < kRemovePinMs;
}

DirectConversationRadio::LocationRequest DirectConversationRadio::request_location(std::uint64_t scope_id,
                                                                                     std::uint64_t now) {
    if (scope_id == 0 || !live_ || !text_ || text_generation_ == 0 || text_->location_scope() != scope_id)
        return LocationRequest::unavailable;
    const auto slot = live_->slot;
    // Offered only when the other person shares with this board (D-288).
    if (!peer_shares(slot, now)) return LocationRequest::not_sharing;
    auto& asked = asked_[slot];
    if (!(asked.binding == live_->binding)) asked = Asked{live_->binding};
    // One at a time: again only after kRequestWindowMs, answered or not.
    if (asked.held && now >= asked.at_ms && now - asked.at_ms < kRequestWindowMs) return LocationRequest::too_soon;
    asked = Asked{live_->binding, true, true, now};
    return LocationRequest::sent;
}

DirectConversationRadio::PeerLocation DirectConversationRadio::peer_location(std::uint64_t scope_id,
                                                                             std::uint64_t now) const {
    PeerLocation out{};
    if (scope_id == 0) return out;
    for (std::size_t slot = 0; slot < pins_.size(); ++slot) {
        const auto& pin = pins_[slot];
        if (pin.held && direct_location_scope_id(pin.binding.scope) == scope_id && now >= pin.received_ms &&
            std::uint64_t{pin.fix_age_ms} + (now - pin.received_ms) < kRemovePinMs)
            out.shares = true;
        const auto& asked = asked_[slot];
        if (asked.held && direct_location_scope_id(asked.binding.scope) == scope_id && now >= asked.at_ms &&
            now - asked.at_ms < kRequestWindowMs)
            out.asked = true;
        if (asked.no_fix && direct_location_scope_id(asked.binding.scope) == scope_id && now >= asked.no_fix_ms &&
            now - asked.no_fix_ms < kRequestWindowMs)
            out.no_fix = true;
    }
    return out;
}

// I-213: the oldest waiting receipt of the live conversation goes out when no
// DATA waits. Text goes first (a phone send waits for it), location after.
void DirectConversationRadio::send_receipt(std::uint64_t now) {
    // I-320: while the other board does not answer, receipts wait (their
    // attempts are not used up) until it is heard again or new keys start.
    if (!text_ || !live_ || text_generation_ == 0 || receipt_out_ != 0 || renew_ || text_->data_waiting()) return;
    Receipt* next = nullptr;
    for (auto& receipt : receipts_) {
        if (!receipt.used || receipt.slot != live_->slot) continue;
        // Another conversation now holds the slot, or the tries are used up.
        if (!(receipt.binding == live_->binding) || receipt.attempts >= kReceiptAttempts) {
            receipt = {};
            ++receipt_counters_.dropped;
            continue;
        }
        if (next == nullptr || receipt.order < next->order) next = &receipt;
    }
    if (next == nullptr) return;
    if (++receipt_sequence_ >= kDirectIdSequenceLimit) receipt_sequence_ = 1;
    if (!text_->send_receipt(kDirectReceiptIdBase | receipt_sequence_, next->id, now)) return;
    ++next->attempts;
    receipt_out_ = next->id;
}

// D-287: this board's name goes once per lease when no DATA waits: after a
// text, before receipts and location. While the other board does not answer
// (I-320) it waits, as receipts do. An unanswered delivery is tried again
// after kNameRetryMs, at most kNameAttempts times per lease.
// D-296: this board's half of the pair's contact secret, made once for a
// trusted device and kept with it (DirectTrust). Only for a device on the
// trust list; nothing goes while it cannot be saved.
void DirectConversationRadio::send_secret(std::uint64_t now) {
    if (!text_ || !live_ || owner_ == nullptr || text_generation_ == 0 || secret_done_ || secret_out_ ||
        secret_tries_ >= kSecretAttempts || renew_ || now < next_secret_ms_ || text_->data_waiting()) return;
    auto* trust = owner_->trust();
    const auto& peer = live_->binding.peer;
    if (trust == nullptr || !trust->load() || !trust->contains(peer)) {
        if (!secret_untrusted_noted_) ++secret_counters_.not_trusted;
        secret_untrusted_noted_ = true;
        return;
    }
    auto half = trust->mine(peer);
    if (half == DirectTrustHalf{}) {
        const auto filled = random_.fill(half.data(), half.size());
        if (!filled.ok() || filled.bytes_written != half.size() || half == DirectTrustHalf{} ||
            !trust->set_mine(peer, half)) {
            sodium_memzero(half.data(), half.size());
            ++secret_counters_.unsaved;
            next_secret_ms_ = now + kNameRetryMs;
            return;
        }
    }
    if (++receipt_sequence_ >= kDirectIdSequenceLimit) receipt_sequence_ = 1;
    const bool sent = text_->send_secret(kDirectReceiptIdBase | receipt_sequence_, half, now);
    sodium_memzero(half.data(), half.size());
    if (!sent) return;
    ++secret_tries_;
    secret_out_ = true;
}

void DirectConversationRadio::take_secret(const DirectBinding& binding, const std::uint8_t* half,
                                          std::size_t size) {
    if (owner_ == nullptr || size != std::tuple_size_v<DirectTrustHalf>) return;
    auto* trust = owner_->trust();
    if (trust == nullptr || !trust->load() || !trust->contains(binding.peer)) return;
    DirectTrustHalf theirs{};
    std::copy_n(half, theirs.size(), theirs.begin());
    // A failed save is tried again when the half comes on the next lease.
    const bool in_pass = rekey_ && rekey_->in_pass();
    if (in_pass) rekey_->end_pass();  // I-396: a write; later checks read afresh
    if (trust->set_theirs(binding.peer, theirs)) ++secret_counters_.received;
    else ++secret_counters_.unsaved;
    if (in_pass && rekey_) rekey_->begin_pass();
    sodium_memzero(theirs.data(), theirs.size());
}

void DirectConversationRadio::send_name(std::uint64_t now) {
    if (!text_ || !live_ || text_generation_ == 0 || own_name_.size == 0 || name_done_ || name_out_ ||
        name_tries_ >= kNameAttempts || renew_ || now < next_name_ms_ || text_->data_waiting()) return;
    if (++receipt_sequence_ >= kDirectIdSequenceLimit) receipt_sequence_ = 1;
    if (!text_->send_name(kDirectReceiptIdBase | receipt_sequence_, own_name_.bytes.data(), own_name_.size, now))
        return;
    ++name_tries_;
    name_out_ = true;
}

bool DirectConversationRadio::set_own_name(const std::uint8_t* bytes, std::size_t size) {
    const auto name = direct_name::own(bytes, size);
    const bool same = name.size == own_name_.size &&
                      std::equal(name.bytes.begin(), name.bytes.begin() + name.size, own_name_.bytes.begin());
    own_name_ = name;
    if (!same) {
        // A new name goes out on the live lease too; one in flight finishes
        // first, and its ACK is then for the old name (D-287 review).
        name_done_ = false;
        name_stale_ = name_out_;
        name_tries_ = 0;
        next_name_ms_ = 0;
    }
    return name.size != 0;
}

bool DirectConversationRadio::peer_name(std::size_t slot, const DirectBinding& binding,
                                        DirectConfigurationPeerName& out) const {
    if (slot >= peer_names_.size()) return false;
    const auto& kept = peer_names_[slot];
    if (!kept.held || !(kept.binding == binding) || kept.name.size == 0) return false;
    out = {};
    out.size = kept.name.size;
    std::copy_n(kept.name.bytes.begin(), kept.name.size, out.bytes.begin());
    return true;
}

DirectConversationRadio::Outbound* DirectConversationRadio::find_sent(std::size_t slot, const DirectBinding& binding,
                                                                      std::uint32_t id) {
    for (auto& sent : outbox_)
        if (sent.used && sent.slot == slot && sent.binding == binding && sent.id == id) return &sent;
    return nullptr;
}

// Keep the newest kOutbox sends; the oldest one makes room.
DirectConversationRadio::Outbound& DirectConversationRadio::outbox_place() {
    auto place = std::find_if(outbox_.begin(), outbox_.end(), [](const Outbound& o) { return !o.used; });
    if (place == outbox_.end())
        place = std::min_element(outbox_.begin(), outbox_.end(),
                                 [](const Outbound& a, const Outbound& b) { return a.order < b.order; });
    return *place;
}

// I-213: the other phone stored our text with this id. Without a record (this
// board restarted since) one is made, so the phone can still read collected.
void DirectConversationRadio::mark_collected(std::uint32_t id) {
    if (!live_ || !direct_text_id(id)) return;
    ++receipt_counters_.received;
    // A copy held to go again is not needed any more.
    for (auto& h : held_)
        if (h.used && h.slot == live_->slot && h.binding == live_->binding && h.id == id) drop_held(h);
    if (auto* sent = find_sent(live_->slot, live_->binding, id)) {
        sent->phase = DirectConfigurationDelivery::collected;
        return;
    }
    outbox_place() = Outbound{true, live_->slot, live_->binding, id, DirectConfigurationDelivery::collected, ++order_};
}

void DirectConversationRadio::fail_queued_sends() {
    // I-333: a held text has not gone yet: it waits for its chat's radio.
    for (auto& out : outbox_)
        if (out.used && out.phase == DirectConfigurationDelivery::queued && !is_held(out))
            out.phase = DirectConfigurationDelivery::failed;
}

void DirectConversationRadio::service(bool allowed, bool may_send) {
    const auto now = port_.now_ms();
    allowed_ = allowed;
    if (!allowed || owner_ == nullptr) {
        if (live_) close_live();
        return;
    }
    step_begin();
    if (!owner_->load()) return;
    if (!started_ms_) {
        started_ms_ = now;
        for (std::size_t slot = 0; slot < from_before_.size(); ++slot) {
            const auto entry = owner_->entry(slot);
            if (entry.state == DirectEntryState::accepted) from_before_[slot] = entry.binding;
        }
    }
    // I-323: an End or Block that could not finish (its lanes or scope were
    // not available then) finishes here without the phone asking again.
    if (owner_->retirement_pending() && now >= next_retire_ms_) {
        next_retire_ms_ = now + kRetireRetryMs;
        (void)owner_->finish_pending_retirements();
    }
    if (live_) {
        const auto entry = owner_->entry(live_->slot);
        if (entry.state != DirectEntryState::accepted || !(entry.binding == live_->binding)) close_live();
    }
    drop_stale_held();
    settle_ended(now);
    // I-511 (range walk 2026-12-23): texts for one chat waited without end
    // while an idle chat with someone else held the radio: the other board
    // still held keys it thought good and so sent no START.
    // Nor right after its START, whose answer may be on its way.
    const bool awaits_answer = start_left_ms_ && now - *start_left_ms_ < kStartAnswerMs;
    if (live_ && now >= since_ms_ && now - since_ms_ >= kChatDwellMs && !awaits_answer && may_switch(now)) {
        if (const auto waiting = waiting_slot(now)) {
            const bool keyed = owner_->held_generation(owner_->entry(*waiting).binding) != 0;
            waiting_next_ms_[*waiting] = now + (keyed ? kWaitingRetryMs : kFirstKeysRetryMs);
            next_switch_ms_ = now + kSwitchMs;
            close_live();
            next_pick_ = *waiting;
        }
    }
    step_end(Step::owner);
    const bool opening = !live_;
    if (opening) pick(now);
    step_end(Step::pick);
    if (!live_) return;
    // I-418 (bench 2026-12-17 late): a chat opened in this pass starts its
    // keys on the next one. Opening (480 to 700 ms on the bench) and the
    // first renewal's durable start (180 to 250 ms) shared one pass, which
    // took 700 to 960 ms while the phone waited.
    if (opening) return;
    may_send_ = may_send;
    // I-396: the rekey session reads its durable sources once in this pass,
    // not on each of its checks; the pass ends however service returns.
    struct PassEnd {
        std::optional<Rekey>& rekey;
        ~PassEnd() { if (rekey) rekey->end_pass(); }
    } pass_end{rekey_};
    rekey_->begin_pass();

    Rekey::Frame out{};
    const bool serviced = rekey_->service(out);
    step_end(Step::rekey);
    if (!serviced || rekey_->failed()) {
        rest_live(now);
        may_send_ = false;
        return;
    }
    offer(out);
    if (pending_.size && !rekey_->frame_eligible(pending_)) {
        if (queued_ == Queued::rekey) {
            port_.discard_queued();
            queued_ = Queued::none;
        }
        pending_ = {};
        accepted_offers_ = 0;
        repeat_answers_ = 0;
        packet_asks_ = 0;
    }

    const bool ready = rekey_->ready();
    if (ready) {
        if (!renew_) attempts_ = 0;
        ensure_text(now);
        step_end(Step::text_setup);
        if (!live_) {
            may_send_ = false;
            return;
        }
    } else {
        if (text_) drop_text();
        renew_ = false;
    }
    // Renew the keys when there are none, or (I-320) beside the live ones
    // while the other board does not answer on them. A renewal beside live
    // keys keeps them until the new ones are confirmed.
    const bool renew = ready ? renew_ && !rekey_->candidate_active() : rekey_->can_start();
    if (renew && now >= next_start_ms_) {
        // Rotate to another accepted conversation after unanswered attempts.
        if (attempts_ >= kAttemptsBeforeRotate) {
            bool other = false;
            for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot)
                other = other || (slot != live_->slot &&
                                  owner_->entry(slot).state == DirectEntryState::accepted);
            if (other) {
                const auto slot = live_->slot;
                const bool text_waits = std::any_of(held_.begin(), held_.end(), [&](const Held& h) {
                    return h.used && h.slot == slot && h.binding == live_->binding;
                });
                rest_live(now);
                if (text_waits) rest_until_[slot] = now + kHeldRestMs;
                may_send_ = false;
                return;
            }
        }
        Rekey::Frame start{};
        if (!rekey_->start(start)) {
            rest_live(now);
            may_send_ = false;
            return;
        }
        ++attempts_;
        next_start_ms_ = now + kStartRetryMs;
        offer(start);
    }

    step_end(Step::renew);
    // Rekey frames go first; text uses the same single queue slot.
    send_offer(now);
    step_end(Step::offer);
    if (text_) {
        take_inbound(now);
        // I-511: texts that waited go before the name and the secret once the
        // other board is known to hold these keys. Until then the name goes
        // first: a text spent on a board that is not ready yet would fail.
        if (peer_ready_) send_held(now);
        send_name(now);
        send_held(now);
        send_secret(now);
        send_receipt(now);
        step_end(Step::text_frames);
        text_->service(now);
        step_end(Step::text_session);
        if (text_->send_state() == DirectTextSession::SendState::closed) {
            // The lease ended (new keys took over, or a terminal failure): renew soon.
            drop_text();
            next_start_ms_ = std::min(next_start_ms_, now + 2 * kRetryMs);
            may_send_ = false;
            return;
        }
        // D-287: the name's delivery ended without an ACK (an ACK clears
        // name_out_ in on_receive). Only it ended, and it is no sign that the
        // other board stopped answering (an older board never ACKs it).
        if (name_out_ && !text_->name_in_flight()) {
            name_out_ = false;
            name_stale_ = false;
            next_name_ms_ = now + kNameRetryMs;
            ++name_counters_.unanswered;
        }
        if (secret_out_ && !text_->secret_in_flight()) {
            secret_out_ = false;
            ++secret_counters_.unanswered;
            next_secret_ms_ = now + kNameRetryMs;
        }
        if (text_->take_unanswered()) {
            // I-320: the other board did not answer this text or receipt. Only
            // that DATA ended; the chat stays Ready and renewal starts beside it.
            ++unanswered_total_;
            fail_queued_sends();
            if (receipt_out_ != 0 && !text_->receipt_in_flight()) receipt_out_ = 0;  // it stays queued
            if (!renew_) {
                renew_ = true;
                next_start_ms_ = std::min(next_start_ms_, now + 2 * kRetryMs);
            }
        }
        // Location last, and only into a free radio slot: the session's own
        // frames (an ACK owed for the other board's request) go first, so a
        // position or an answer never spends its attempt on a busy slot.
        if (text_ && queued_ == Queued::none) share_location(now);
        step_end(Step::location);
    }
    may_send_ = false;
}

bool DirectConversationRadio::on_receive(const std::uint8_t* frame, std::size_t size) {
    if (!allowed_ || owner_ == nullptr || frame == nullptr || size == 0 || size > Rekey::Frame{}.bytes.size())
        return false;
    const auto now = port_.now_ms();
    if (rekey_frame(frame, size)) return take_renewal(frame, size, delivery::RelayRoute::Came::direct, now);
    if (relay_on_ && size >= 2 && frame[0] == delivery::relay::kMagic0 && frame[1] == delivery::relay::kMagic1) {
        receive_relay({frame, size}, now);
        return true;
    }
    if (!packet_frame(frame, size)) return false;
    if (bench_relay_only_ && text_ && live_chat_frame({frame, size})) {
        ++relay_counters_.bench_ignored;
        return true;
    }
    return take_packet({frame, size}, delivery::RelayRoute::Came::direct, now);
}

bool DirectConversationRadio::take_renewal(const std::uint8_t* frame, std::size_t size,
                                           delivery::RelayRoute::Came came, std::uint64_t now) {
    if (offer_frame(frame, size) && big_endian(frame + 8, 8) != kPurpose) return false;
    if (bench_relay_only_ && came == delivery::RelayRoute::Came::direct) {
        ++relay_counters_.bench_ignored;
        return true;
    }
    if (offer_frame(frame, size) && frame[5] == 1) route_start(frame, now);
    if (!rekey_) return offer_frame(frame, size);
    Rekey::Frame input{}, response{};
    input.size = size;
    std::memcpy(input.bytes.data(), frame, size);
    const bool accepted = rekey_->receive(input, response);
    if (rekey_->failed()) {
        rest_live(now);
        return true;
    }
    if (accepted) {
        last_frame_heard_ = frame[5] == 7;
        note_heard(now);
        if (relay_on_ && live_) {
            route_.renewal_taken(live_->binding.peer, {frame, size}, came, now);
            if (came != delivery::RelayRoute::Came::direct) ++relay_counters_.keys_taken;
        }
        answer(response);
    }
    return accepted || offer_frame(frame, size);
}

// One Packet-v1 frame, however it came.
bool DirectConversationRadio::take_packet(radio::ByteView packet, delivery::RelayRoute::Came came, std::uint64_t now) {
    if (!text_) {
        ask_last_frame(now);
        return false;
    }
    if (relay_on_ && route_.is_copy(packet, now)) {
        ++relay_counters_.copies;
        return true;
    }
    const auto ingress = text_->receive(packet, now);
    if (relay_on_ && live_ && ingress != DirectTextSession::Ingress::refused) {
        route_.taken(live_->binding.peer, packet, came, ingress != DirectTextSession::Ingress::duplicate, now);
        if (came == delivery::RelayRoute::Came::through_repeater) ++relay_counters_.from_repeater;
        if (came == delivery::RelayRoute::Came::relay_form) ++relay_counters_.from_sender;
    }
    // I-320: the other board answers on these keys (a new authenticated DATA
    // or ACK; a replayed duplicate does not count): no renewal is needed.
    if (ingress != DirectTextSession::Ingress::refused && ingress != DirectTextSession::Ingress::duplicate) {
        renew_ = false;
        peer_ready_ = true;
        note_heard(now);
    }
    switch (ingress) {
    case DirectTextSession::Ingress::delivered:
        take_inbound(now);
        return true;
    case DirectTextSession::Ingress::acknowledged:
        for (auto& out : outbox_)
            if (out.used && out.phase == DirectConfigurationDelivery::queued && live_ && out.slot == live_->slot &&
                !is_held(out))  // I-563: a held text has not gone yet
                out.phase = DirectConfigurationDelivery::delivered;
        return true;
    case DirectTextSession::Ingress::location_acknowledged:
        // A location frame never enters the phone's delivery records.
        if (stop_in_flight_ && live_) sent_[live_->slot].out = false;
        stop_in_flight_ = false;
        return true;
    case DirectTextSession::Ingress::receipt_acknowledged:
        // I-213: the other board has it; this receipt is done.
        for (auto& receipt : receipts_)
            if (receipt.used && live_ && receipt.slot == live_->slot && receipt.binding == live_->binding &&
                receipt.id == receipt_out_) receipt = {};
        if (receipt_out_ != 0) ++receipt_counters_.sent;
        receipt_out_ = 0;
        return true;
    case DirectTextSession::Ingress::name_acknowledged:
        // D-287: the other board has this board's name for this lease.
        if (name_out_) ++name_counters_.sent;
        name_out_ = false;
        // Done only when the name it ACKed is still this board's name.
        name_done_ = !name_stale_;
        name_stale_ = false;
        return true;
    case DirectTextSession::Ingress::secret_acknowledged:
        // D-296: the other board has this board's half for this lease.
        if (secret_out_) ++secret_counters_.sent;
        secret_out_ = false;
        secret_done_ = true;
        return true;
    case DirectTextSession::Ingress::duplicate:
        return true;
    case DirectTextSession::Ingress::refused:
        ask_last_frame(now);  // perhaps sent on the keys a renewal beside these is making
        if (text_->send_state() == DirectTextSession::SendState::closed) drop_text();
        return false;
    }
    return false;
}

// ---- the phone ----

bool DirectConversationRadio::current(std::size_t slot, std::uint64_t generation, DirectBinding& binding) const {
    if (owner_ == nullptr || !owner_->healthy() || slot >= DirectConversationOwner::kConversations) return false;
    const auto entry = owner_->entry(slot);
    if (entry.state != DirectEntryState::accepted) return false;
    // I-333 (D-365): the live grant, or the generation of a chat that waits
    // for the radio (its texts are held).
    const auto grant = owner_->traffic_grant(entry.binding);
    const auto current_generation = grant ? grant->generation : owner_->held_generation(entry.binding);
    if (current_generation == 0 || current_generation != generation) return false;
    binding = entry.binding;
    return true;
}

// ---- I-333 (D-365): texts held for a chat without the radio ----

bool DirectConversationRadio::held_waiting(std::size_t slot, const DirectBinding& binding) const {
    return std::any_of(held_.begin(), held_.end(),
                       [&](const Held& h) { return h.used && h.slot == slot && h.binding == binding; });
}

bool DirectConversationRadio::is_held(const Outbound& sent) const {
    return std::any_of(held_.begin(), held_.end(), [&](const Held& h) {
        return h.used && h.slot == sent.slot && h.binding == sent.binding && h.id == sent.id;
    });
}

DirectResult DirectConversationRadio::hold(std::size_t slot, const DirectBinding& binding, std::uint32_t id,
                                           const std::uint8_t* bytes, std::size_t size, bool first) {
    for (auto& h : held_) {
        if (!h.used || h.slot != slot || !(h.binding == binding) || h.id != id) continue;
        h.first = h.first || first;
        return DirectResult::ok;  // a repeat
    }
    auto free = std::find_if(held_.begin(), held_.end(), [](const Held& h) { return !h.used; });
    if (free == held_.end() && first) {
        // I-563: the newest regular text gives up its place, an urgent one never.
        for (auto h = held_.begin(); h != held_.end(); ++h)
            if (!h->first && (free == held_.end() || h->order > free->order)) free = h;
        if (free != held_.end()) drop_held(*free);
    }
    if (free == held_.end()) return DirectResult::busy;
    *free = {};
    free->used = true;
    free->slot = slot;
    free->binding = binding;
    free->id = id;
    free->size = static_cast<std::uint8_t>(size);
    std::copy_n(bytes, size, free->bytes.begin());
    free->order = ++order_;
    free->first = first;
    auto* earlier = find_sent(slot, binding, id);
    auto& place = earlier ? *earlier : outbox_place();
    place = Outbound{true, slot, binding, id, DirectConfigurationDelivery::queued, free->order};
    return DirectResult::ok;
}

// A held text that will not go: failed, unless it arrived already (a resend).
void DirectConversationRadio::drop_held(Held& held) {
    if (auto* sent = find_sent(held.slot, held.binding, held.id);
        sent != nullptr && sent->phase == DirectConfigurationDelivery::queued)
        sent->phase = DirectConfigurationDelivery::failed;
    sodium_memzero(held.bytes.data(), held.bytes.size());
    held = {};
}

// The live chat's held texts go, oldest first, one DATA at a time, once the
// other board has answered since this chat got the radio and answers still
// (D-365: they go when it is heard).
void DirectConversationRadio::send_held(std::uint64_t now) {
    if (!text_ || !live_ || !heard_ms_ || renew_ || text_->data_waiting() ||
        text_->send_state() == DirectTextSession::SendState::queued)
        return;
    Held* next = nullptr;
    for (auto& h : held_)
        if (h.used && h.slot == live_->slot && h.binding == live_->binding && (!next || h.order < next->order))
            next = &h;
    if (next == nullptr) return;
    if (!text_->send_text(next->id, {next->bytes.data(), next->size}, now)) return;  // tried again next pass
    text_first_ = next->first;
    if (auto* sent = find_sent(next->slot, next->binding, next->id)) sent->phase = DirectConfigurationDelivery::queued;
    sodium_memzero(next->bytes.data(), next->bytes.size());
    *next = {};
}

// A held text of a chat that ended (I-538: its link may stay), was blocked or
// changed never goes.
void DirectConversationRadio::drop_stale_held() {
    for (auto& h : held_) {
        if (!h.used) continue;
        const auto entry = owner_->entry(h.slot);
        if (entry.state == DirectEntryState::accepted && entry.binding == h.binding && !owner_->ended(h.slot)) continue;
        drop_held(h);
    }
}

DirectResult DirectConversationRadio::send(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                           const std::uint8_t* bytes, std::size_t size) {
    return submit(slot, generation, id, bytes, size, false);
}

DirectResult DirectConversationRadio::send_first(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                                 const std::uint8_t* bytes, std::size_t size) {
    return submit(slot, generation, id, bytes, size, true);
}

DirectResult DirectConversationRadio::submit(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                             const std::uint8_t* bytes, std::size_t size, bool first) {
    if (owner_ == nullptr || !owner_->healthy()) return DirectResult::unavailable;
    DirectBinding binding{};
    if (!current(slot, generation, binding)) return DirectResult::stale;
    if (owner_->ended(slot)) return DirectResult::stale;  // I-538: the phone opens it again first
    // IDs with the top bit belong to the board's own frames.
    if (!direct_text_id(id) || bytes == nullptr || size == 0 || size > kDirectConfigurationMaxTextBytes)
        return DirectResult::refused;
    // I-213: the other phone already has it; nothing goes on air again.
    auto* earlier = find_sent(slot, binding, id);
    if (earlier && earlier->phase == DirectConfigurationDelivery::collected) return DirectResult::ok;
    if (first) {
        // I-563: this text is on the air now (the phone missed the answer).
        if (earlier && earlier->phase == DirectConfigurationDelivery::queued && !is_held(*earlier))
            return DirectResult::ok;
        // The chat's regular texts wait on the phone until this one is delivered.
        for (auto& h : held_)
            if (h.used && !h.first && h.slot == slot && h.binding == binding && h.id != id) drop_held(h);
    }
    // I-333 (D-365): a chat without the radio (or not ready on it yet) holds
    // the text until it has the radio, and so does one with texts still held,
    // so they keep their order. The live chat whose other board stopped
    // answering stays as I-320 has it: each text gets its attempt and the
    // phone resends a failed one (D-264).
    if (!text_ || !live_ || live_->slot != slot || text_generation_ != generation || held_waiting(slot, binding) ||
        (first && text_->data_waiting()))  // I-563: the frame on the air ends first
        return hold(slot, binding, id, bytes, size, first);
    // One DATA waits at a time; a location frame's single attempt ends within seconds.
    if (text_->data_waiting()) return DirectResult::busy;
    if (!text_->send_text(id, {bytes, size}, port_.now_ms())) {
        if (text_->send_state() == DirectTextSession::SendState::closed) {
            drop_text();
            return DirectResult::unavailable;
        }
        return DirectResult::refused;
    }
    text_first_ = first;
    // A resend (same id, I-213) reuses its record.
    auto& place = earlier ? *earlier : outbox_place();
    place = Outbound{true, slot, binding, id, DirectConfigurationDelivery::queued, ++order_};
    return DirectResult::ok;
}

DirectResult DirectConversationRadio::received(std::size_t slot, std::uint64_t generation, std::uint32_t after,
                                               DirectReceivedText& out) {
    if (owner_ == nullptr || !owner_->healthy()) return DirectResult::unavailable;
    DirectBinding binding{};
    if (!current(slot, generation, binding)) return DirectResult::stale;
    // The phone has everything up to its cursor: those entries are done.
    for (auto& in : inbox_)
        if (in.used && in.slot == slot && in.serial <= after) in = {};
    const Inbound* next = nullptr;
    for (const auto& in : inbox_) {
        if (!in.used || in.slot != slot || !(in.binding == binding) || in.serial <= after) continue;
        if (next == nullptr || in.serial < next->serial) next = &in;
    }
    if (next == nullptr) return DirectResult::busy;
    out = {};
    out.slot = static_cast<std::uint8_t>(slot);
    out.generation = generation;
    out.message_id = next->serial;
    out.sender_id = next->sender;
    out.size = next->size;
    std::copy_n(next->bytes.begin(), next->size, out.bytes.begin());
    return DirectResult::ok;
}

DirectResult DirectConversationRadio::delivery(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                               DirectConfigurationDelivery& out) {
    if (owner_ == nullptr || !owner_->healthy()) return DirectResult::unavailable;
    DirectBinding binding{};
    if (!current(slot, generation, binding)) return DirectResult::stale;
    for (const auto& sent : outbox_) {
        if (sent.used && sent.slot == slot && sent.binding == binding && sent.id == id) {
            out = sent.phase;
            return DirectResult::ok;
        }
    }
    return DirectResult::refused;
}

DirectResult DirectConversationRadio::collected(std::size_t slot, std::uint64_t generation, std::uint32_t sender_id) {
    if (owner_ == nullptr || !owner_->healthy()) return DirectResult::unavailable;
    DirectBinding binding{};
    if (!current(slot, generation, binding)) return DirectResult::stale;
    if (!direct_text_id(sender_id)) return DirectResult::refused;
    const auto scope = direct_location_scope_id(binding.scope);
    if (!was_collected(scope, sender_id)) {
        collected_[next_collected_] = {scope, sender_id};
        next_collected_ = (next_collected_ + 1) % collected_.size();
    }
    return hold_receipt(slot, binding, sender_id);
}

bool DirectConversationRadio::was_collected(std::uint64_t scope, std::uint32_t id) const {
    return std::any_of(collected_.begin(), collected_.end(),
                       [&](const Collected& c) { return c.id == id && c.scope == scope; });
}

DirectResult DirectConversationRadio::hold_receipt(std::size_t slot, const DirectBinding& binding,
                                                   std::uint32_t sender_id) {
    Receipt* free = nullptr;
    for (auto& receipt : receipts_) {
        // Holding the same id again is ok and takes no second place.
        if (receipt.used && receipt.slot == slot && receipt.binding == binding && receipt.id == sender_id)
            return DirectResult::ok;
        if (!receipt.used && free == nullptr) free = &receipt;
    }
    if (free == nullptr) return DirectResult::busy;
    *free = Receipt{true, slot, binding, sender_id, 0, ++order_};
    return DirectResult::ok;
}

DirectResult DirectConversationRadio::location(std::size_t slot, std::uint64_t generation, DirectLocationPin& out) {
    if (owner_ == nullptr || !owner_->healthy()) return DirectResult::unavailable;
    DirectBinding binding{};
    if (!current(slot, generation, binding)) return DirectResult::stale;
    // D-286: the pin outlives new keys of the same conversation.
    auto& pin = pins_[slot];
    if (!pin.held || !(pin.binding == binding)) return DirectResult::busy;
    const auto now = port_.now_ms();
    const std::uint64_t age = now >= pin.received_ms ? pin.fix_age_ms + (now - pin.received_ms) : kRemovePinMs;
    if (age >= kRemovePinMs) {
        pin = {};
        return DirectResult::busy;
    }
    out = {};
    out.slot = static_cast<std::uint8_t>(slot);
    out.generation = generation;
    out.current = age < kStalePinMs;
    out.age_seconds = static_cast<std::uint32_t>(age / 1000);
    out.latitude_e4 = pin.position.latitude_e4;
    out.longitude_e4 = pin.position.longitude_e4;
    return DirectResult::ok;
}

}  // namespace opentrail::companion
