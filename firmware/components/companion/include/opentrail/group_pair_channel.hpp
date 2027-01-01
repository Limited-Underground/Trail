#pragma once
// F8 member messages: one QR-joined group pair as a protected Packet-v1 link.
//
// The pair's two Noise XK split keys are kept on the board (D-179), so the
// link is the same F5 packet engine (selected_packet_detail::Node) bound to
// lanes that are also kept (GroupQrPairLanes):
// - each lane key, nonce domain and prefix comes from HKDF-SHA256 over the
//   split key, salted with the committed QR join transaction, with the group,
//   both identities, the epoch, the direction and the purpose in the info;
// - the Packet-v1 context binds both identities, the transaction, the group
//   ID, the epoch and the direction into every frame;
// - counters come from durable leases (16 at a time); a restart skips the
//   rest of a lease, never reuses one;
// - received counters pass the durable replay floor of their lane;
// - one DATA at a time per pair, acknowledged by an 8-byte Packet-v1 ACK
//   (the F5 profile, unchanged).
// Closing the link (failure, idle) keeps every lane. Lanes end only when the
// pair's keys are wiped (Stop Trust) or replaced by a new join.
// I-159: an introduced pair uses the same engine over the keys and lanes of
// its committed binding (GroupIntroducedPairs, GroupPairRecords); the
// transaction is the binding transcript and the label is its own.
#include <array>
#include <cstdint>
#include <optional>

#include "opentrail/group_roster.hpp"
#include "opentrail/outbound_counter_lease_store.hpp"
#include "opentrail/packet_v1_selected_core.hpp"

namespace opentrail::companion {

class GroupPairChannel final {
public:
    using Key = std::array<std::uint8_t, 32>;
    using View = protocol::v1::View;
    using Admission = protocol::v1::selected_packet_detail::Node::DataAdmission;
    // Send counters reserved per durable write. I-418 (bench 2026-12-19):
    // with 16, a board sharing its position every 5 s renewed a lease about
    // every 40 s (data and ACK lanes), and each renewal (erase, two writes and
    // syncs, a read back) took 700 to 760 ms of one main-loop pass. A restart
    // skips the rest of a lease; the counter is 64-bit and receivers take any
    // higher counter, so skipping up to 256 costs nothing.
    static constexpr std::uint32_t kLeaseSize = 256;
    static constexpr std::size_t kFrameMtu = 163;  // the selected engine's frame limit
    static constexpr std::size_t kPlaintextBytes = protocol::v1::capacity(kFrameMtu);
    static_assert(kPlaintextBytes == 103);

    struct Keys {
        identity::roster::PublicKey local{}, peer{};
        std::uint64_t group{0};
        std::uint32_t epoch{0};
        identity::roster::Digest transaction{};
        Key transmit{}, receive{};
        bool local_is_admin{false};  // direction 0 runs from the admin to the member
        // I-159: an introduced pair (two members, keys from its signed
        // binding). Its lanes use their own HKDF label, and direction 0
        // runs from the initiator (local_is_admin then names the initiator).
        bool introduced{false};
    };
    struct Lanes {
        persistence::PersistentStorage *data_tx{}, *ack_tx{}, *data_rx{}, *ack_rx{};
        bool data_rx_blank{false}, ack_rx_blank{false};
    };
    enum class Received : std::uint8_t {
        not_mine,      // not this pair, not authentic, refused by admission, or a replay
        delivered,     // new DATA: last_plain() holds it; the ACK is queued
        duplicate,     // the same DATA again: the cached ACK is queued again
        acknowledged,  // the DATA in flight was acknowledged
        failed,        // storage failed; the link is closed
    };

    GroupPairChannel(const Keys& keys, const Lanes& lanes, radio::RadioTransport& radio, Admission admit,
                     void* admission_context);
    ~GroupPairChannel();
    GroupPairChannel(const GroupPairChannel&) = delete;
    GroupPairChannel& operator=(const GroupPairChannel&) = delete;

    // I-524: whether `frame` is an authentic Packet-v1 frame from the peer under
    // these keys. Reads and writes no lane, so it says nothing about replays:
    // only open() and receive() take a frame.
    [[nodiscard]] static bool authentic(const Keys& keys, View frame);

    // I-524: how long the two halves of open() took, for a platform that gives
    // a clock (microseconds). Without one both stay zero.
    struct OpenTimes {
        std::int64_t counters{0}, floors{0};
    };
    struct Clock {
        std::int64_t (*now)(void* context){nullptr};
        void* context{nullptr};
        [[nodiscard]] std::int64_t us() const { return now ? now(context) : 0; }
    };
    // Derives the bindings and starts the four lanes. False leaves it closed.
    [[nodiscard]] bool open() { return open({}, nullptr); }
    [[nodiscard]] bool open(Clock clock, OpenTimes* times);
    [[nodiscard]] bool usable() const { return open_ && node_.has_value(); }
    // True while a DATA waits for its ACK.
    [[nodiscard]] bool busy() const { return usable() && in_flight_ != 0; }
    [[nodiscard]] std::uint32_t in_flight() const { return in_flight_; }
    // One DATA plaintext (1 to 103 bytes) under a nonzero message ID.
    [[nodiscard]] bool send(std::uint32_t id, View plain, std::uint64_t now_ms);
    [[nodiscard]] Received receive(View frame, std::uint64_t now_ms);
    [[nodiscard]] View last_plain() const;
    // Launches a waiting ACK and runs the delivery retries.
    void service(std::uint64_t now_ms);
    // Its DATA waits only for the radio.
    [[nodiscard]] bool offer_due(std::uint64_t now_ms) const { return delivery_ && delivery_->offer_due(now_ms); }
    // Its DATA never left the radio: not an attempt, offered again at once.
    void unsent(std::uint64_t now_ms) { if (delivery_) delivery_->unsent(now_ms); }
    // The ID of a DATA whose delivery failed (expired, refused or link
    // closed), once. The link is closed afterwards and must be reopened.
    [[nodiscard]] std::optional<std::uint32_t> take_failure();
    void close();
    [[nodiscard]] const Keys& keys() const { return keys_; }

private:
    using Binding = protocol::v1::selected_packet_detail::Binding;
    using Node = protocol::v1::selected_packet_detail::Node;
    using Frame = protocol::v1::selected_packet_detail::Frame;

    struct Owners {
        explicit Owners(const Lanes& lanes)
            : data_store(*lanes.data_tx), ack_store(*lanes.ack_tx), data_counter(data_store),
              ack_counter(ack_store), data_replay(*lanes.data_rx), ack_replay(*lanes.ack_rx) {}
        persistence::OutboundCounterLeaseStore data_store, ack_store;
        persistence::OutboundCounterAllocator data_counter, ack_counter;
        security_eval::EvaluationReplayStore data_replay, ack_replay;
    };

    static bool valid(void* context, std::uint64_t lease, std::uint64_t now);
    static void closed(void* context, std::uint64_t lease);
    [[nodiscard]] static bool derive_keys(const Keys& keys, Binding& out, const Key& split, bool from_local,
                                          protocol::v1::Type purpose);
    [[nodiscard]] bool derive(Binding& out, const Key& split, bool from_local, protocol::v1::Type purpose);
    [[nodiscard]] bool start_replay(security_eval::EvaluationReplayStore& store, const Binding& binding,
                                    bool blank);
    void wipe();

    Keys keys_;  // wiped on destruction
    const Lanes lanes_;
    radio::RadioTransport& radio_;
    const Admission admit_;
    void* const admission_context_;
    Binding data_tx_{}, ack_tx_{}, data_rx_{}, ack_rx_{};
    std::optional<Owners> owners_;
    std::optional<delivery::DeliveryController> delivery_;
    std::optional<Node> node_;
    Frame pending_ack_{};
    std::uint32_t in_flight_{0};
    std::optional<std::uint32_t> failure_;
    bool open_{false}, used_{false};
};

}  // namespace opentrail::companion
