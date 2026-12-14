#include "opentrail/direct_text_session.hpp"

#include <algorithm>

#include "opentrail/enrollment_candidate_session.hpp"

namespace opentrail::companion {
namespace {
namespace packet = protocol::v1;
using Binding = packet::selected_packet_detail::Binding;
using Replay = security_eval::EvaluationReplayStore;
constexpr std::size_t kPacketMtu = 163;
constexpr std::uint32_t kDeliveryMs = 30000;
static_assert(std::uint64_t{DirectTextSession::kDeliveryAttempts} * DirectTextSession::kAttemptIntervalMs < kDeliveryMs,
              "every attempt and the last one's ACK wait fit in a DATA's delivery time");

bool blank_lane(persistence::PersistentStorage& lane) {
    for (std::size_t slot = 0; slot < persistence::kPersistentSlotCount; ++slot) {
        std::array<std::uint8_t, persistence::kPersistentSlotBytes> bytes{};
        const auto read = lane.read_slot(persistence::StorageDomain::outbound_counter_state, slot,
                                         {bytes.data(), bytes.size()});
        if (!read.read() || read.bytes_read != bytes.size() ||
            !std::all_of(bytes.begin(), bytes.end(), [](auto byte) { return byte == 0xff; })) return false;
    }
    return true;
}

bool start_replay(Replay& replay, const Binding& binding) {
    Replay::Context context{};
    std::copy(binding.domain.begin(), binding.domain.end(), context.begin());
    std::copy(binding.prefix.begin(), binding.prefix.end(), context.begin() + binding.domain.size());
    return replay.start(context, true) == security_eval::ReplayError::none;
}
}  // namespace

std::uint64_t direct_location_scope_id(const DirectIdentity& scope) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) value |= static_cast<std::uint64_t>(scope[i]) << (8 * i);
    return value;
}

bool direct_location_audience(const DirectConversationOwner& owner, std::uint64_t scope_id,
                              std::uint64_t generation) {
    if (!owner.healthy() || scope_id == 0 || generation == 0) return false;
    bool matched = false;
    for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
        const auto entry = owner.entry(slot);
        if (entry.state != DirectEntryState::accepted || direct_location_scope_id(entry.binding.scope) != scope_id)
            continue;
        // Two conversations under one ID would be ambiguous: neither is verified.
        if (matched) return false;
        const auto grant = owner.traffic_grant(entry.binding);
        if (!grant || grant->generation != generation) return false;
        matched = true;
    }
    return matched;
}

bool DirectTextSession::start(std::uint64_t now, std::uint64_t deadline) {
    if (closed_ || grant_ || now >= deadline ||
        transport_.mtu() < packet::header_bytes + packet::tag_bytes + otxt::envelope_bytes + 1) return false;
    deadline_ = deadline;
    grant_ = owner_.traffic_grant(binding_);
    if (!permitted(now)) return fail();
    const auto lanes = storage_.packet_lanes(grant_->slot, binding_.scope, grant_->generation);
    for (std::size_t index = 0; index < lanes.size(); ++index) {
        if (!lanes[index] || !permitted(now)) return fail();
        for (std::size_t earlier = 0; earlier < index; ++earlier) {
            if (lanes[index] == lanes[earlier]) return fail();
        }
        if (!blank_lane(*lanes[index])) return fail();
    }
    if (!permitted(now)) return fail();
    packet_.emplace(lanes);
    auto& owners = *packet_;
    auto& dt = rekey_.data_tx();
    auto& at = rekey_.ack_tx();
    auto& dr = rekey_.data_rx();
    auto& ar = rekey_.ack_rx();
    using CounterError = persistence::OutboundCounterError;
    if (owners.data_counter.start({dt.domain, dt.context.epoch, 1}) != CounterError::none ||
        owners.ack_counter.start({at.domain, at.context.epoch, 1}) != CounterError::none ||
        !start_replay(owners.data_replay, dr) || !start_replay(owners.ack_replay, ar) ||
        !permitted(now)) return fail();
    // I-320: a DATA the other board leaves unanswered ends only itself; the
    // keys both boards share stay for the next one.
    owners.node.emplace(dt, at, dr, ar, owners.data_counter, owners.ack_counter,
                        owners.data_replay, owners.ack_replay, delivery_, &packet_permitted, this,
                        delivery::DeliveryPolicy{true, kDeliveryAttempts, kAttemptIntervalMs, kDeliveryMs},
                        &admit_data, this, true);
    return true;
}

bool DirectTextSession::send_text(std::uint32_t id, radio::ByteView bytes, std::uint64_t now) {
    if (!packet_ || closed_ || data_waiting() || !direct_text_id(id) || !permitted(now)) return false;
    std::array<std::uint8_t, otxt::envelope_bytes + otxt::max_text_bytes> payload{};
    const auto size = otxt::encode({bytes.data, bytes.size}, {payload.data(), payload.size()}, transport_.mtu());
    if (!size) return false;
    const auto accepted = packet_->node->send(id, {payload.data(), size}, now);
    sodium_memzero(payload.data(), payload.size());
    if (!accepted) return fail();
    data_deadline_ = now + std::min<std::uint64_t>(kDeliveryMs, deadline_ - now);
    send_state_ = SendState::queued;
    return true;
}

bool DirectTextSession::send_location(std::uint32_t id, const location::v1::Frame& frame, std::uint64_t now) {
    namespace loc = location::v1;
    if (!packet_ || closed_ || data_waiting() ||
        !direct_location_id(id) || location_scope_ == 0 || frame.scope.kind != loc::ScopeKind::direct ||
        frame.scope.id != location_scope_ || !permitted(now)) return false;
    std::array<std::uint8_t, loc::kMaximumLocationFrameBytes> payload{};
    const auto size = loc::encode_frame(frame, payload.data(), payload.size());
    if (size == 0 || packet::header_bytes + packet::tag_bytes + size > transport_.mtu()) return false;
    const auto accepted = packet_->node->send(id, {payload.data(), size}, now, true);
    sodium_memzero(payload.data(), payload.size());
    if (!accepted) return fail();
    location_deadline_ = now + std::min<std::uint64_t>(kDeliveryMs, deadline_ - now);
    location_queued_ = true;
    return true;
}

bool DirectTextSession::send_receipt(std::uint32_t id, std::uint32_t collected_id, std::uint64_t now) {
    if (!packet_ || closed_ || data_waiting() || !direct_receipt_id(id) || !direct_text_id(collected_id) ||
        location_scope_ == 0 || !permitted(now)) return false;
    std::array<std::uint8_t, direct_receipt::frame_bytes> payload{};
    const auto size = direct_receipt::encode(location_scope_, collected_id, {payload.data(), payload.size()});
    if (size == 0 || packet::header_bytes + packet::tag_bytes + size > transport_.mtu()) return false;
    // ACKed as a text: a receipt that never arrives ends the lease, and the
    // conversation radio keeps it for the next one.
    const auto accepted = packet_->node->send(id, {payload.data(), size}, now);
    sodium_memzero(payload.data(), payload.size());
    if (!accepted) return fail();
    receipt_deadline_ = now + std::min<std::uint64_t>(kDeliveryMs, deadline_ - now);
    receipt_queued_ = true;
    return true;
}

bool DirectTextSession::send_name(std::uint32_t id, const std::uint8_t* name, std::size_t size, std::uint64_t now) {
    if (!packet_ || closed_ || data_waiting() || !direct_receipt_id(id) || location_scope_ == 0 || !permitted(now))
        return false;
    std::array<std::uint8_t, direct_name::max_frame_bytes> payload{};
    const auto encoded = direct_name::encode(location_scope_, name, size, {payload.data(), payload.size()});
    if (encoded == 0 || packet::header_bytes + packet::tag_bytes + encoded > transport_.mtu()) return false;
    // ACKed, so the sender knows to stop; an unanswered one ends only itself.
    const auto accepted = packet_->node->send(id, {payload.data(), encoded}, now);
    sodium_memzero(payload.data(), payload.size());
    if (!accepted) return fail();
    name_deadline_ = now + std::min<std::uint64_t>(kDeliveryMs, deadline_ - now);
    name_queued_ = true;
    return true;
}

bool DirectTextSession::send_closed(std::uint32_t id, std::uint64_t now) {
    if (!packet_ || closed_ || !closing_ || data_waiting() || !direct_receipt_id(id) || location_scope_ == 0 ||
        !permitted(now)) return false;
    std::array<std::uint8_t, direct_closed::frame_bytes> payload{};
    const auto size = direct_closed::encode(location_scope_, {payload.data(), payload.size()});
    if (size == 0 || packet::header_bytes + packet::tag_bytes + size > transport_.mtu()) return false;
    // ACKed, so the sender knows it arrived; an unanswered one ends only itself.
    const auto accepted = packet_->node->send(id, {payload.data(), size}, now);
    sodium_memzero(payload.data(), payload.size());
    if (!accepted) return fail();
    closed_deadline_ = now + std::min<std::uint64_t>(kDeliveryMs, deadline_ - now);
    closed_queued_ = true;
    return true;
}

DirectTextSession::Ingress DirectTextSession::receive(radio::ByteView frame, std::uint64_t now) {
    if (!packet_ || !permitted(now) || !frame.data || frame.size < 4 || frame.size > transport_.mtu())
        return Ingress::refused;
    const auto type = static_cast<packet::Type>(frame.data[3]);
    Frame ack{};
    using Outcome = packet::selected_packet_detail::Outcome;
    const auto result = packet_->node->receive({frame.data, frame.size}, type, ack, now);
    if (result == Outcome::storage_failure) {
        close();
        return Ingress::refused;
    }
    if (ack.size) pending_ack_ = ack;
    if (result == Outcome::acknowledged) {
        // One DATA waits at a time: the ACK is for whichever is in flight.
        if (location_queued_) {
            location_queued_ = false;
            return Ingress::location_acknowledged;
        }
        if (receipt_queued_) {
            receipt_queued_ = false;
            return Ingress::receipt_acknowledged;
        }
        if (name_queued_) {
            name_queued_ = false;
            return Ingress::name_acknowledged;
        }
        if (closed_queued_) {
            closed_queued_ = false;
            return Ingress::closed_acknowledged;
        }
        send_state_ = SendState::acknowledged;
        return Ingress::acknowledged;
    }
    if (result == Outcome::delivered && permitted(now) && !closing_) {
        unread_ = true;
        return Ingress::delivered;
    }
    return result == Outcome::duplicate ? Ingress::duplicate : Ingress::refused;
}

std::optional<DirectTextSession::Received> DirectTextSession::take_received(std::uint64_t now, bool text_room) {
    if (!unread_ || !permitted(now) || closing_) return std::nullopt;
    const auto identity = packet_->node->received_identity();
    if (!identity) return std::nullopt;
    const auto plain = packet_->node->last_plain();
    Received result{};
    result.identity = *identity;
    location::v1::Frame frame{};
    if (location::v1::decode_frame(plain.data, plain.size, frame)) {
        // Admission already checked the scope; check again before handing it on.
        if (frame.scope.kind != location::v1::ScopeKind::direct || frame.scope.id != location_scope_ ||
            location_scope_ == 0) {
            unread_ = false;
            return std::nullopt;
        }
        result.kind = Payload::location;
        result.location = frame;
        unread_ = false;
        return result;
    }
    // I-213: a collected receipt, never a text. Admission checked the scope.
    if (const auto collected = direct_receipt::decode(plain, location_scope_)) {
        unread_ = false;
        if (!direct_receipt_id(identity->message_id)) return std::nullopt;
        result.kind = Payload::receipt;
        result.collected_id = *collected;
        return result;
    }
    // D-295: the other board closed this chat. Admission checked the scope.
    if (direct_closed::decode(plain, location_scope_)) {
        unread_ = false;
        if (!direct_receipt_id(identity->message_id)) return std::nullopt;
        result.kind = Payload::closed;
        return result;
    }
    // D-287: the other board's public name, never a text. Admission checked
    // the scope and the name rules; decode checks them again.
    if (const auto name = direct_name::decode(plain, location_scope_)) {
        unread_ = false;
        if (!direct_receipt_id(identity->message_id)) return std::nullopt;
        result.kind = Payload::name;
        std::copy_n(name->bytes.begin(), name->size, result.bytes.begin());
        result.size = name->size;
        return result;
    }
    const auto text = otxt::decode(plain, transport_.mtu());
    if (!text.data || !text_room) return std::nullopt;
    // The sender's id goes to the phone: only the phone text space.
    if (!direct_text_id(identity->message_id)) {
        unread_ = false;
        return std::nullopt;
    }
    std::copy_n(text.data, text.size, result.bytes.data());
    result.size = text.size;
    unread_ = false;
    return result;
}

void DirectTextSession::service(std::uint64_t now) {
    if (!packet_ || closed_) return;
    if (!permitted(now)) return close();
    if (pending_ack_.size) {
        const auto sent = transport_.send({pending_ack_.bytes.data(), pending_ack_.size}, now);
        if (sent.accepted()) pending_ack_ = {};
        else if (sent.error != radio::RadioError::busy && sent.error != radio::RadioError::queue_full &&
                 sent.error != radio::RadioError::not_ready) return close();
    }
    packet_->node->service(now);
    if (!permitted(now)) return close();
    if (packet_->node->pending()) return;
    // A location frame's single attempt ended without an ACK.
    location_queued_ = false;
    // D-287: a name without an ACK ends only itself. A board on older firmware
    // refuses it, so this never says the other board stopped answering.
    name_queued_ = false;
    // D-295: so does the closed notice (the chat closes here either way).
    closed_queued_ = false;
    // I-320: a text or receipt ended without an ACK; the lease goes on.
    if (receipt_queued_) {
        receipt_queued_ = false;
        unanswered_ = true;
    }
    if (send_state_ == SendState::queued) {
        send_state_ = SendState::unanswered;
        unanswered_ = true;
    }
}

bool DirectTextSession::frame_eligible(radio::ByteView frame, std::uint64_t now) {
    if (!frame.data || !queued_frame_.size || frame.size != queued_frame_.size ||
        std::memcmp(frame.data, queued_frame_.bytes.data(), frame.size) != 0 || !permitted(now)) return false;
    const auto type = static_cast<packet::Type>(frame.data[3]);
    return type == packet::Type::ack || (type == packet::Type::data &&
           ((send_state_ == SendState::queued && now < data_deadline_) ||
            (location_queued_ && now < location_deadline_) ||
            (receipt_queued_ && now < receipt_deadline_) ||
            (name_queued_ && now < name_deadline_) ||
            (closed_queued_ && now < closed_deadline_)));
}

bool DirectTextSession::permitted(std::uint64_t now) {
    if (closed_ || !grant_ || now < last_now_) return false;
    last_now_ = now;
    if (now >= deadline_) return false;
    const auto state = radio_.status().state;
    if (state == radio::RadioState::fault || state == radio::RadioState::offline) return false;
    // D-295: a closing chat has no traffic grant any more (it is blocked);
    // its lease stays only for the closed notice, on the same keys.
    const auto observed = closing_ ? grant_ : owner_.traffic_grant(binding_);
    if (!observed || observed->slot != grant_->slot || observed->generation != grant_->generation ||
        observed->session != grant_->session ||
        !rekey_.ready_for_scope(binding_.peer, binding_.scope,
            security_evaluation::EnrollmentCandidateSession::kDirectPairingGroup) ||
        rekey_.active_generation() != grant_->session) return false;
    return true;
}

bool DirectTextSession::packet_permitted(void* context, std::uint64_t now) {
    return static_cast<DirectTextSession*>(context)->permitted(now);
}

bool DirectTextSession::admit_data(void* context, packet::View plaintext) {
    const auto& self = *static_cast<DirectTextSession*>(context);
    // D-295: a closing chat takes nothing from the other board (no ACK).
    if (self.closing_ || self.unread_ || self.pending_ack_.size != 0) return false;
    if (otxt::decode(plaintext, self.transport_.mtu()).data) return true;
    // I-213: a collected receipt naming exactly this conversation.
    if (direct_receipt::decode(plaintext, self.location_scope_)) return true;
    // D-287: the other board's name for exactly this conversation, within the
    // public-name rules. Anything else is refused here, before any ACK.
    if (direct_name::decode(plaintext, self.location_scope_)) return true;
    // D-295: the other board closed exactly this conversation.
    if (direct_closed::decode(plaintext, self.location_scope_)) return true;
    // Requirement 7: a direct location frame naming exactly this conversation.
    location::v1::Frame frame{};
    return self.location_scope_ != 0 && location::v1::decode_frame(plaintext.data, plaintext.size, frame) &&
           frame.scope.kind == location::v1::ScopeKind::direct && frame.scope.id == self.location_scope_;
}

void DirectTextSession::close() {
    if (closed_) return;
    closed_ = true;
    send_state_ = SendState::closed;
    unread_ = false;
    location_queued_ = false;
    receipt_queued_ = false;
    name_queued_ = false;
    closed_queued_ = false;
    if (packet_) {
        if (packet_->node) packet_->node->shutdown();
        if (packet_->data_replay.ready()) (void)packet_->data_replay.retire();
        if (packet_->ack_replay.ready()) (void)packet_->ack_replay.retire();
        packet_.reset();
    }
    sodium_memzero(&pending_ack_, sizeof pending_ack_);
    sodium_memzero(&queued_frame_, sizeof queued_frame_);
}

std::size_t DirectTextSession::GuardedTransport::mtu() const {
    return std::min(owner_.radio_.mtu(), kPacketMtu);
}

radio::TransportStatus DirectTextSession::GuardedTransport::status() const {
    return owner_.radio_.status();
}

radio::SendResult DirectTextSession::GuardedTransport::send(radio::ByteView frame, std::uint64_t now) {
    if (!frame.data || frame.size < 4 || frame.size > mtu())
        return {radio::RadioError::invalid_argument, 0};
    if (owner_.radio_.status().transmit_queue_depth) return {radio::RadioError::busy, 0};
    if (!owner_.permitted(now)) return {radio::RadioError::not_ready, 0};
    const auto result = owner_.radio_.send(frame, now);
    if (result.accepted()) {
        if (result.accepted_bytes != frame.size) return {radio::RadioError::io_failure, 0};
        std::copy_n(frame.data, frame.size, owner_.queued_frame_.bytes.data());
        owner_.queued_frame_.size = frame.size;
    }
    return result;
}

}  // namespace opentrail::companion
