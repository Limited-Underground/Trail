#pragma once

#include "opentrail/direct_closed_frame.hpp"
#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/direct_name_frame.hpp"
#include "opentrail/direct_receipt_frame.hpp"
#include "opentrail/f5_rekey_session.hpp"
#include "opentrail/otxt_payload_codec.hpp"
#include "opentrail/v1_location_frame.hpp"

namespace opentrail::companion {

// Requirement 7: a conversation's location scope ID is the first 8 bytes of its
// DirectIdentity scope read little-endian (zero when those bytes are all zero:
// no location for that scope). The phone computes the same from the scope that
// OTDC read returns.
[[nodiscard]] std::uint64_t direct_location_scope_id(const DirectIdentity& scope);
// The location audience check for a direct scope: true only when an accepted
// conversation has this location scope ID and this current traffic generation.
[[nodiscard]] bool direct_location_audience(const DirectConversationOwner& owner, std::uint64_t scope_id,
                                            std::uint64_t generation);
// Message IDs with the top bit set are the board's own frames. Phone text IDs
// never use it, so they cannot meet in one delivery record. I-213 splits the
// top half: location frames use 0x80000000 to 0xbfffffff, collected receipts
// 0xc0000000 and up. D-287: the board's name frames share the receipt space
// and its sequence (the payload tells them apart).
inline constexpr std::uint32_t kDirectLocationIdBit = 0x80000000U;
inline constexpr std::uint32_t kDirectReceiptIdBase = 0xC0000000U;
inline constexpr std::uint32_t kDirectIdSpaceMask = 0xC0000000U;
// Sequence numbers within the location or receipt space: 1 to kDirectIdSequenceLimit - 1.
inline constexpr std::uint32_t kDirectIdSequenceLimit = 0x40000000U;
[[nodiscard]] constexpr bool direct_text_id(std::uint32_t id) { return id != 0 && !(id & kDirectLocationIdBit); }
[[nodiscard]] constexpr bool direct_location_id(std::uint32_t id) {
    return (id & kDirectIdSpaceMask) == kDirectLocationIdBit && id != kDirectLocationIdBit;
}
[[nodiscard]] constexpr bool direct_receipt_id(std::uint32_t id) {
    return (id & kDirectIdSpaceMask) == kDirectReceiptIdBase && id != kDirectReceiptIdBase;
}

// The serialized packet owner lends the four stable views of the exact claim.
// A miss returns empty views. It destroys borrowers before retiring the claim.
class DirectTextStoragePort {
public:
    using Lanes = std::array<persistence::PersistentStorage*, 4>;
    virtual ~DirectTextStoragePort() = default;
    virtual Lanes packet_lanes(std::size_t slot, const DirectIdentity& scope,
                               std::uint64_t generation) = 0;
};

// Owns one Packet-v1 text lease and one entry in the shared transport queue.
// The launch caller must check frame_eligible for that exact queued copy.
// A text the other board leaves unanswered (no ACK in its attempts) ends only
// that text: the lease and its keys stay (I-320); the owner may renew the keys
// beside them. Any other delivery failure retires the Packet lease and
// requires fresh rekey. Requirement 7: the same lease also carries this conversation's
// location frames (OTLP, direct scope), one DATA at a time with text. A
// location frame is best effort: one attempt, and its loss ends only that frame.
// I-213: it also carries collected receipts (OTCR, this conversation's scope
// ID), ACKed like text: an unACKed receipt ends only itself, as a text does.
// D-287: and this board's public name (OTNM, this conversation's scope ID),
// ACKed; an unACKed name ends only itself and never counts as the other board
// not answering (a board on older firmware refuses the frame and never ACKs it).
// D-295: and the closed notice (OTCL) the board that blocks this chat sends
// once. While it closes (begin_closing), the session keeps the lease for that
// notice only: it takes no DATA from the other board (no ACK, nothing
// delivered) and sends nothing else, although the owner no longer grants
// traffic for the chat.
class DirectTextSession final {
    using Rekey = security_evaluation::F5RekeySession;
    using Node = protocol::v1::selected_packet_detail::Node;
    using Frame = protocol::v1::selected_packet_detail::Frame;

    class GuardedTransport final : public radio::RadioTransport {
    public:
        explicit GuardedTransport(DirectTextSession& owner) : owner_(owner) {}
        std::size_t mtu() const override;
        radio::TransportStatus status() const override;
        radio::SendResult send(radio::ByteView, std::uint64_t now) override;
        radio::ReceiveResult receive(radio::MutableByteView) override { return {}; }
        void service(std::uint64_t) override {}
    private:
        DirectTextSession& owner_;
    };

    struct PacketOwners {
        explicit PacketOwners(const DirectTextStoragePort::Lanes& lanes)
            : data_store(*lanes[0]), ack_store(*lanes[1]),
              data_counter(data_store), ack_counter(ack_store),
              data_replay(*lanes[2]), ack_replay(*lanes[3]) {}
        persistence::OutboundCounterLeaseStore data_store, ack_store;
        persistence::OutboundCounterAllocator data_counter, ack_counter;
        security_eval::EvaluationReplayStore data_replay, ack_replay;
        std::optional<Node> node;
    };

public:
    enum class Ingress {
        refused, delivered, duplicate, acknowledged, location_acknowledged, receipt_acknowledged, name_acknowledged,
        closed_acknowledged
    };
    enum class Payload : std::uint8_t { text, location, receipt, name, closed };
    // unanswered: the last text ended without an ACK; the lease goes on.
    enum class SendState { idle, queued, acknowledged, unanswered, closed };

    struct Received {
        Payload kind{Payload::text};
        Node::MessageIdentity identity{};
        location::v1::Frame location{};  // kind location: a valid direct frame for this scope
        std::uint32_t collected_id{};    // kind receipt: the sender's text id the peer phone stored
        // kind text: the text; kind name (D-287): the other board's public name, rules checked
        std::array<std::uint8_t, otxt::max_text_bytes> bytes{};
        std::size_t size{};
    };
    static_assert(direct_name::max_name_bytes <= otxt::max_text_bytes);

    // I-335 (bench 2026-12-13): an ACKed DATA (text, receipt, name) goes up to
    // kDeliveryAttempts times, kAttemptIntervalMs apart, and ends unanswered
    // kAttemptIntervalMs after the last. With a chat each board's main loop
    // pass took about a second, so a DATA and its ACK took 2 to 5 s; with two
    // attempts most "no answer" ends came 0.6 s before the second one's ACK and
    // each started a key renewal for nothing. A third attempt gives the second
    // one's ACK 8 s and covers a first copy lost to the other board
    // transmitting at the same moment. A location frame keeps one attempt.
    static constexpr std::uint8_t kDeliveryAttempts = 3;
    static constexpr std::uint32_t kAttemptIntervalMs = 4000;

    DirectTextSession(DirectConversationOwner& owner, const DirectBinding& binding,
                      Rekey& rekey, DirectTextStoragePort& storage,
                      radio::RadioTransport& radio)
        : owner_(owner), binding_(binding), rekey_(rekey), storage_(storage), radio_(radio),
          transport_(*this), delivery_(transport_) {}
    ~DirectTextSession() { close(); }
    DirectTextSession(const DirectTextSession&) = delete;
    DirectTextSession& operator=(const DirectTextSession&) = delete;

    bool start(std::uint64_t now, std::uint64_t deadline);
    bool send_text(std::uint32_t id, radio::ByteView, std::uint64_t now);
    // A direct position or stop for this conversation's scope under an ID with
    // kDirectLocationIdBit. Refused while any DATA waits.
    bool send_location(std::uint32_t id, const location::v1::Frame& frame, std::uint64_t now);
    // I-213: a collected receipt for collected_id (a text id) under a receipt
    // space ID (direct_receipt_id). Refused while any DATA waits.
    bool send_receipt(std::uint32_t id, std::uint32_t collected_id, std::uint64_t now);
    // D-287: this board's public name (1 to 44 bytes, already checked by the
    // sender with direct_name::own) under a receipt space ID. Refused while any
    // DATA waits.
    bool send_name(std::uint32_t id, const std::uint8_t* name, std::size_t size, std::uint64_t now);
    // D-295: from now on only the closed notice may go; no DATA is taken.
    void begin_closing() { closing_ = true; }
    [[nodiscard]] bool closing() const { return closing_; }
    // D-295: the closed notice under a receipt space ID, only while closing.
    // Refused while any DATA waits.
    bool send_closed(std::uint32_t id, std::uint64_t now);
    Ingress receive(radio::ByteView frame, std::uint64_t now);
    // text_room false leaves an unread text in place (the phone's inbox is
    // full) while a location frame is still taken.
    std::optional<Received> take_received(std::uint64_t now, bool text_room = true);
    void service(std::uint64_t now);
    bool frame_eligible(radio::ByteView exact_frame, std::uint64_t now);
    SendState send_state() const { return send_state_; }
    [[nodiscard]] bool location_in_flight() const { return location_queued_; }
    [[nodiscard]] bool receipt_in_flight() const { return receipt_queued_; }
    [[nodiscard]] bool name_in_flight() const { return name_queued_; }
    [[nodiscard]] bool closed_in_flight() const { return closed_queued_; }
    // An ACK this board owes the other board has not gone to the radio yet.
    [[nodiscard]] bool ack_owed() const { return pending_ack_.size != 0; }
    // Any DATA (text, location, receipt, name or closed notice) waits for its ACK or its attempt.
    [[nodiscard]] bool data_waiting() const {
        return send_state_ == SendState::queued || location_queued_ || receipt_queued_ || name_queued_ ||
               closed_queued_;
    }
    [[nodiscard]] std::uint64_t location_scope() const { return location_scope_; }
    // I-320: true once after each text or receipt that ended without an ACK
    // (the other board did not answer on these keys). A location frame's
    // single attempt does not count, nor does a name (D-287).
    [[nodiscard]] bool take_unanswered() {
        const bool was = unanswered_;
        unanswered_ = false;
        return was;
    }
    void close();

private:
    static bool admit_data(void*, protocol::v1::View);
    static bool packet_permitted(void*, std::uint64_t now);
    bool permitted(std::uint64_t now);
    bool fail() { close(); return false; }

    DirectConversationOwner& owner_;
    const DirectBinding binding_;
    Rekey& rekey_;
    DirectTextStoragePort& storage_;
    radio::RadioTransport& radio_;
    GuardedTransport transport_;
    delivery::DeliveryController delivery_;
    std::optional<DirectTrafficGrant> grant_;
    std::optional<PacketOwners> packet_;
    Frame pending_ack_{}, queued_frame_{};
    std::uint64_t deadline_{}, last_now_{}, data_deadline_{};
    SendState send_state_{SendState::idle};
    std::uint64_t location_deadline_{}, receipt_deadline_{}, name_deadline_{}, closed_deadline_{};
    const std::uint64_t location_scope_{direct_location_scope_id(binding_.scope)};
    bool unread_{}, closed_{}, location_queued_{}, receipt_queued_{}, name_queued_{}, unanswered_{};
    bool closing_{}, closed_queued_{};
};

}  // namespace opentrail::companion
