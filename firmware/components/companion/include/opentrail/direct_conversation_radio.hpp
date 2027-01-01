#pragma once

// F9 (requirement 5; D-059 part 2; D-230; D-232): the radio side of
// conversations outside a group on one board.
//
// One serialized app-task owner. It keeps one accepted conversation on the
// radio at a time: it opens that conversation's F5 rekey over the
// conversation's own D-163 scope, renews the keys automatically (after Finish
// and after every restart, D-059 part 2), activates the traffic generation in
// the consent owner and runs one DirectTextSession for the fresh lease. The
// phone sends and polls through DirectTrafficPort (OTDC 11 to 15).
//
// I-320: a text the other board leaves unanswered ends only that text. The
// chat stays Ready on the keys both boards still share, so the phone can send
// again (a quick status, Need assistance included); the board renews the keys
// beside them, at the same pace as any renewal (D-284), and the old keys go
// only when the new ones are confirmed (the rekey's handoff). Anything heard
// from the other board on the current keys ends that need.
//
// I-350: from a renewal's CONFIRM on, F5 has retired the old keys, so each
// handshake frame that waits for the other board's answer goes again every
// 2-3 s until it comes (and a repeat from the other board is answered at
// once): one missed copy no longer leaves the chat without keys, reading
// "accepted" on the phone, until the attempt ends 60 s later.
//
// I-213 (D-264): when the receiving phone has stored a text it says collected
// (OTDC 15); the board keeps a receipt in RAM and sends it to the other board
// as an ACKed DATA (text first, then the name, then receipts, then location).
// The sending board marks that send collected for its phone. Nothing here is
// in flash.
//
// D-287 (DESIGN.md 3.4): on every fresh lease (after the pairing, each key
// renewal and each restart) the board sends its own public name once as an
// ACKed DATA, at most kNameAttempts times. The other board keeps the name it
// received with the conversation (RAM, per slot and binding) and reports it in
// the phone's read (OTDC 6). A board on older firmware sends none and refuses
// ours; neither ends anything.
//
// Trust is never decided here: the rekey verifies the scope's D-112 record and
// every frame; the consent owner alone grants traffic; DirectTextSession checks
// both again for every frame. Frames go out one at a time, only on a poll the
// app task allows and only into an empty radio queue (the F8 rule).

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/direct_text_session.hpp"
#include "opentrail/direct_traffic_port.hpp"
#include "opentrail/f5_pairing_trust.hpp"
#include "opentrail/f5_rekey_session.hpp"
#include "opentrail/relay_route.hpp"
#include "opentrail/secure_random.hpp"
#include "opentrail/v1_location_stays_on.hpp"

namespace opentrail::companion {

// What one conversation's scope lends its rekey. Seven distinct views that
// stay valid until the scope is released.
struct DirectScopeStores {
    persistence::PersistentStorage* journal{};
    persistence::PersistentStorage* binding{};
    persistence::PersistentStorage* completion{};
    persistence::PersistentStorage* membership{};
    persistence::PersistentStorage* evidence{};
    persistence::PersistentStorage* state{};
    persistence::PersistentStorage* state_tail{};
};

// Requirement 7 and D-286: the board's location owner, asked what this board
// shares with one conversation (its location scope ID): whether sharing is on
// (the person's kept choice, or today's app lease at exactly that traffic
// generation) and a position when it has a fresh fix.
class DirectLocationSource {
public:
    virtual ~DirectLocationSource() = default;
    virtual location::v1::Share direct_share(std::uint64_t scope_id, std::uint64_t generation,
                                             std::uint64_t now_ms) = 0;
    // End or Block: the conversation's sharing choice ends at once.
    virtual void conversation_ended(std::uint64_t scope_id) { (void)scope_id; }
    // I-413 (D-286): the chat started again with the same device; its choice
    // goes on under the new chat's scope ID.
    virtual void conversation_replaced(std::uint64_t from_scope_id, std::uint64_t to_scope_id) {
        (void)from_scope_id;
        (void)to_scope_id;
    }
};

// The board side: storage, the identity hand-off and the radio queue.
class DirectRadioPort {
public:
    virtual ~DirectRadioPort() = default;
    virtual std::uint64_t now_ms() = 0;
    virtual bool scope_stores(std::size_t slot, DirectScopeStores& out) = 0;
    // The board identity's storage, owned here alone until release_identity.
    // Null when another owner holds it.
    virtual persistence::PersistentStorage* acquire_identity() = 0;
    virtual void release_identity() = 0;
    // The four packet lanes in the shared packet inventory, owned by the
    // conversation scope at one traffic generation.
    virtual bool claim_lanes(const DirectIdentity& scope, std::uint64_t generation) = 0;
    // I-288: the same claim, at most one durable write per call (pending
    // after each write, done from a call that wrote nothing).
    virtual DirectClaimStep claim_lanes_step(const DirectIdentity& scope, std::uint64_t generation) {
        return claim_lanes(scope, generation) ? DirectClaimStep::done : DirectClaimStep::failed;
    }
    virtual DirectTextStoragePort::Lanes lanes(const DirectIdentity& scope, std::uint64_t generation) = 0;
    // Borrowers are already destroyed. Also retires an absent claim after restart.
    virtual bool retire_lanes(const DirectIdentity& scope, std::uint64_t generation) = 0;
    // No packet record or lane exists for this scope: its first rekey may seed.
    virtual bool lanes_absent(const DirectIdentity& scope) = 0;
    // Drop the frame this owner queued, if it has not launched.
    virtual void discard_queued() = 0;
};

class DirectConversationRadio final : public DirectPacketPort,
                                      public DirectTextStoragePort,
                                      public DirectTrafficPort,
                                      public DirectSharePort {
public:
    using Rekey = security_evaluation::F5RekeySession;
    static constexpr std::size_t kInbox = 8;
    static constexpr std::size_t kOutbox = 8;
    // I-333 (D-365): texts the phone sent to a chat without the radio, kept
    // (in order) until that chat has the radio again.
    static constexpr std::size_t kHeld = 4;
    // A rekey attempt lasts 60 s (F5RekeySession::kAttemptMs); then wait this long.
    static constexpr std::uint64_t kStartRetryMs = 65000;
    // I-511: the other board's request to start again changes nothing this
    // long after it was heard on the keys in use.
    static constexpr std::uint64_t kAskedHeardMs = 30000;
    // After a refused open or a failed rekey, the conversation rests this long.
    static constexpr std::uint64_t kSlotRestMs = 60000;
    // I-511: after unanswered attempts a chat whose text waits on this board
    // rests only this long: its contact may be back in reach any moment.
    static constexpr std::uint64_t kHeldRestMs = 1000;
    // Unanswered attempts before another accepted conversation gets the radio.
    static constexpr unsigned kAttemptsBeforeRotate = 2;
    // A peer's START for another conversation switches at most this often.
    static constexpr std::uint64_t kSwitchMs = 5000;
    // I-511 (range walk 2026-12-23): one chat holds the radio at a time, and
    // with three boards in range each chat's START took it from the other,
    // sometimes while the new keys were still being saved. A chat whose keys
    // just became ready keeps the radio this long, so its name, contact
    // secret, receipts and waiting texts go before another chat takes it.
    static constexpr std::uint64_t kChatDwellMs = 15000;
    // I-511: after a START left, this board gives the radio to no other
    // waiting chat for this long, so the other board's answer finds it here.
    // Another contact's START still takes it: that board is heard now, and it
    // is not known whether the one asked here is in range.
    static constexpr std::uint64_t kStartAnswerMs = 3000;
    // I-511: a chat with texts or receipts waiting takes the radio from an
    // idle one; one that then hears nothing is tried again this much later.
    // Each turn lasts at least kChatDwellMs, so a board starts at most four
    // key changes a minute (each is a flash write), however many chats wait.
    static constexpr std::uint64_t kWaitingRetryMs = 15000;
    // I-511: a chat that never had keys cannot take a text yet; it gets the
    // radio from an idle one too, at most this often.
    static constexpr std::uint64_t kFirstKeysRetryMs = 600000;
    // I-511 (bench 2026-12-25): a chat just paired gets the radio first, once
    // per pairing. Before, the turn went to the next chat, and texts waiting
    // in the phone for the paired one lost 35 s. It keeps the radio this long
    // while its START is unanswered; then the usual rules hold.
    static constexpr std::uint64_t kPairedTurnMs = 20000;
    // At most one such turn on this board in this time, whichever chat it is
    // for, so chats that keep pairing again cannot starve the others.
    static constexpr std::uint64_t kPairedTurnEveryMs = 120000;
    // The text session's own deadline. After it, the keys are renewed.
    static constexpr std::uint64_t kTextLifetimeMs = 6ULL * 60 * 60 * 1000;
    // Requirement 7 and D-288: this board's position goes at once when sharing
    // starts (and after a restart), then every 5 minutes while it has a fix;
    // one stop after sharing ends.
    static constexpr std::uint64_t kLocationIntervalMs = location::v1::kShareIntervalMs;
    // The peer's position shows as current until this age, old until
    // kRemovePinMs, then is gone (D-288: 2.5 and 4 intervals).
    static constexpr std::uint64_t kStalePinMs = location::v1::kSharedStalePinMs;
    static constexpr std::uint64_t kRemovePinMs = location::v1::kSharedRemovePinMs;
    // I-213: collected receipts waiting for the other board (all conversations).
    static constexpr std::size_t kReceipts = 8;
    // I-323: an unfinished End or Block is tried again at most this often.
    static constexpr std::uint64_t kRetireRetryMs = 5000;
    // Sends of one receipt (each a full ACKed delivery) before it is dropped;
    // the other phone resends the text and this phone says collected again.
    static constexpr std::uint8_t kReceiptAttempts = 4;
    // D-287: deliveries of this board's name per lease (each two radio
    // attempts), this far apart, before it waits for the next lease.
    static constexpr std::uint8_t kNameAttempts = 3;
    // D-296: this board's half of the contact secret goes once per lease too.
    static constexpr std::uint8_t kSecretAttempts = 3;
    static constexpr std::uint64_t kNameRetryMs = 30000;
    // Request location (D-288, D-291 item 3): one request per chat in this
    // window, asked only while the other person shares with this board; the
    // other board answers at most once per window, with a fresh fix that
    // comes within kAnswerWaitMs, and only while it shares.
    static constexpr std::uint64_t kRequestWindowMs = 60000;
    static constexpr std::uint64_t kAnswerWaitMs = 45000;
    // I-538: "stopped" goes again when the other board did not acknowledge
    // it, at most this often in all, this far apart. The other side keeps an
    // ended chat's link until it hears it.
    static constexpr std::uint8_t kStopAttempts = 3;
    static constexpr std::uint64_t kStopRetryMs = 30000;
    // I-538: an ended chat's link goes this long after both sides stopped, so
    // the last acknowledgement still leaves and a Stop taken back at once
    // finds the link. With a "stopped" that cannot go (the other board is
    // away) it waits kRemovePinMs at most: no position shows any longer then.
    static constexpr std::uint64_t kEndedSettleMs = 5000;
    static constexpr std::uint64_t kEndedCheckMs = 1000;
    enum class LocationRequest : std::uint8_t { sent, not_sharing, too_soon, unavailable };
    struct PeerLocation {
        bool shares{false};  // a position from the other person, not stopped, not expired
        bool asked{false};   // a request went in the last kRequestWindowMs
        // I-412: the other device answered this board's request with "no
        // position right now" in the last kRequestWindowMs, and no position
        // came since.
        bool no_fix{false};
    };
    struct LocationCounters {
        // sent_board and sent_phone split sent by the fix's source.
        std::uint32_t sent{0}, received{0}, sent_board{0}, sent_phone{0}, stops{0}, dropped_at_launch{0};
        std::uint32_t requests_sent{0}, requests_received{0}, requests_answered{0}, requests_refused{0};
        // I-412: requests answered "no position right now", and such answers received.
        std::uint32_t requests_answered_none{0}, none_received{0};
    };
    struct ReceiptCounters {
        std::uint32_t sent{0}, received{0}, dropped{0};
    };
    // D-287: names the other board ACKed, names received, and deliveries
    // that ended without an ACK (an older peer refuses every one).
    struct NameCounters {
        std::uint32_t sent{0}, received{0}, unanswered{0};
    };
    // I-373: the contact secret's halves (counts only, never the bytes).
    // unsaved: a half (this board's new one, or the other board's) that the
    // trust record could not keep; not_trusted: a lease whose device is not on
    // the trust list, so no half goes.
    struct SecretCounters {
        std::uint32_t sent{0}, received{0}, unanswered{0}, unsaved{0}, not_trusted{0};
    };

    DirectConversationRadio(DirectRadioPort& port, radio::RadioTransport& radio,
                            security::SecureRandomSource& random)
        : port_(port), radio_(radio), random_(random), air_(*this) {}
    ~DirectConversationRadio() override { close(); }
    DirectConversationRadio(const DirectConversationRadio&) = delete;
    DirectConversationRadio& operator=(const DirectConversationRadio&) = delete;

    void bind(DirectConversationOwner& owner) { owner_ = &owner; }
    // Requirement 7 (Link Test): without a source no position goes out.
    void bind_location(DirectLocationSource* source) { location_ = source; }
    [[nodiscard]] const LocationCounters& location_counters() const { return location_counters_; }
    // The phone's Request location for the chat with this location scope ID.
    // Only the chat that holds the radio can send one (else unavailable).
    [[nodiscard]] LocationRequest request_location(std::uint64_t scope_id, std::uint64_t now);
    [[nodiscard]] PeerLocation peer_location(std::uint64_t scope_id, std::uint64_t now) const;
    [[nodiscard]] const ReceiptCounters& receipt_counters() const { return receipt_counters_; }
    [[nodiscard]] const NameCounters& name_counters() const { return name_counters_; }
    [[nodiscard]] const SecretCounters& secret_counters() const { return secret_counters_; }
    // MeshTrail Repeater (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md): whether
    // chats use one that announces itself for this board and the contact. Off
    // unless the build turns it on; then the relay frames are not even read.
    void use_repeater(bool on) { relay_on_ = on; }
#if OPENTRAIL_BENCH_RELAY_ONLY
    // Bench only, compiled into no other build: this board does not take a
    // chat or key renewal frame it hears from the contact's own radio, only the repeater's copy.
    void bench_relay_only(bool on) { bench_relay_only_ = on; }
    // This board's public identity key, for the repeater's list; all zero until
    // a chat first opened.
    [[nodiscard]] const delivery::relay::PublicKey& bench_own_key() const { return own_key_; }
#endif
    struct RelayCounters {
        std::uint32_t announcements{0};  // of any repeater
        std::uint32_t sent{0};           // chat frames handed to the radio in the relay form
        std::uint32_t keys_sent{0}, keys_taken{0};  // key renewal frames in the relay form
        std::uint32_t not_signed{0};     // sent directly instead
        std::uint32_t from_repeater{0}, from_sender{0};  // relay frames taken, by whose radio
        std::uint32_t copies{0};         // taken a moment ago already
        std::uint32_t bench_ignored{0};  // by the bench switch
        std::uint32_t sign_most_us{0};
        bool operator==(const RelayCounters& o) const {
            return announcements == o.announcements && sent == o.sent && keys_sent == o.keys_sent &&
                   keys_taken == o.keys_taken && not_signed == o.not_signed &&
                   from_repeater == o.from_repeater && from_sender == o.from_sender && copies == o.copies &&
                   bench_ignored == o.bench_ignored && sign_most_us == o.sign_most_us;
        }
    };
    [[nodiscard]] const RelayCounters& relay_counters() const { return relay_counters_; }
    // The repeater the live chat could use now, and whether its contact was
    // last reached only through it.
    [[nodiscard]] bool repeater_there(std::uint64_t now) const {
        return relay_on_ && live_ && route_.repeater_for(live_->binding.peer, now) != 0;
    }
    [[nodiscard]] bool via_repeater(std::uint64_t now) const {
        return relay_on_ && live_ && route_.via_repeater(live_->binding.peer, now);
    }
    // D-287: this board's stored public name (the whole name must pass the
    // public-name rules; it is fitted to 44 bytes). Call at start and after
    // each profile change. False, and no name is sent, when it does not pass.
    // A different name goes out again on the live lease.
    bool set_own_name(const std::uint8_t* bytes, std::size_t size);
    [[nodiscard]] bool has_own_name() const { return own_name_.size != 0; }
    // I-320: texts and receipts the other board left unanswered (the chat
    // stayed Ready), and whether keys are being renewed beside the live ones.
    [[nodiscard]] std::uint32_t unanswered_total() const { return unanswered_total_; }
    [[nodiscard]] bool renewing_beside_live_keys() const { return renew_; }
    [[nodiscard]] std::size_t receipts_waiting() const {
        return static_cast<std::size_t>(std::count_if(receipts_.begin(), receipts_.end(),
                                                      [](const Receipt& r) { return r.used; }));
    }

    // DirectPacketPort (called by the consent owner).
    bool claim(const DirectIdentity& scope, std::uint64_t generation) override;
    DirectClaimStep claim_step(const DirectIdentity& scope, std::uint64_t generation) override;
    // I-288: durable steps an activation (chat renewal) took, for the board's
    // per-step timing log. Each paced step is one service call.
    [[nodiscard]] std::uint32_t activation_steps() const { return activation_steps_; }
    // Activations that finished (their last pass also starts the text session).
    [[nodiscard]] std::uint32_t activations_completed() const { return activations_completed_; }
    bool quiesce_and_retire(const DirectIdentity& scope, std::uint64_t generation) override;
    // DirectTextStoragePort (called by the text session).
    Lanes packet_lanes(std::size_t slot, const DirectIdentity& scope, std::uint64_t generation) override;

    // For the consent owner's pairing port: the live rekey's fresh session.
    std::uint64_t ready_session(const DirectBinding&);
    // I-413: a chat started again with the same device replaces this one.
    void chat_replaced(const DirectBinding& from, const DirectBinding& to) {
        if (location_ != nullptr)
            location_->conversation_replaced(direct_location_scope_id(from.scope), direct_location_scope_id(to.scope));
    }
    // DirectSharePort (called by the consent owner), I-538.
    bool link_needed(std::size_t slot, const DirectBinding&) override;
    bool known_to_share(std::size_t slot, const DirectBinding&) override;
    void chat_ended(std::size_t slot, const DirectBinding&) override;
    // End or Block: give the slot's scope back before it is cleared. `ending`
    // (End or Block) also ends the person's sharing choice for that chat.
    void release_slot(std::size_t slot, const DirectBinding* ending = nullptr);
    // Stop every radio activity and release the identity (pairing, reset, radio stop).
    void close();
    [[nodiscard]] bool holds_identity() const { return identity_held_; }

    // I-396: where a chat pass spends its time, for the bench log. The board
    // sets a microsecond clock; without one (host) nothing is measured.
    enum class Step : std::uint8_t {
        owner, pick, rekey, text_setup, renew, offer, text_frames, text_session, location,
        // I-418 (bench 2026-12-17 late): opening a chat took 480 to 700 ms in
        // one pass; its three parts are timed apart (pick is what is left).
        open_identity, open_trust, open_rekey, count
    };
    static constexpr std::size_t kSteps = static_cast<std::size_t>(Step::count);
    using MicrosClock = std::int64_t (*)();
    void set_step_clock(MicrosClock clock) { step_clock_ = clock; }
    // Each step's longest time in one pass since the last take, in
    // microseconds; taking clears them.
    std::array<std::uint32_t, kSteps> take_step_times() {
        const auto times = step_max_us_;
        step_max_us_ = {};
        return times;
    }
    // The live rekey while it holds the board identity, for the group signers.
    [[nodiscard]] Rekey* identity_holder() { return identity_held_ && rekey_ ? &*rekey_ : nullptr; }
    // I-411 (bench 2026-12-17): the other device of the live chat while the
    // chat works: its board was heard on this chat's keys (an accepted
    // handshake frame of the renewal, or a new authenticated DATA or ACK)
    // within kLiveChatHeardMs. None once the chat closes, rests or goes quiet.
    static constexpr std::uint64_t kLiveChatHeardMs = 60000;
    [[nodiscard]] std::optional<DirectIdentity> live_peer(std::uint64_t now) const {
        if (!live_ || !heard_ms_ || now < *heard_ms_ || now - *heard_ms_ >= kLiveChatHeardMs) return std::nullopt;
        return live_->binding.peer;
    }
    // I-511: the other device of the chat in this slot while that chat works,
    // also when another chat holds the radio now: it was heard on its keys
    // within kLiveChatHeardMs and has not failed since.
    [[nodiscard]] std::optional<DirectIdentity> working_peer(std::size_t slot, std::uint64_t now) const {
        if (slot >= heard_.size() || !heard_[slot]) return std::nullopt;
        const auto& heard = *heard_[slot];
        if (now < heard.at_ms || now - heard.at_ms >= kLiveChatHeardMs) return std::nullopt;
        return heard.peer;
    }
    // I-511: this device, whose chat works here, asked to start it again: it
    // may not hear this board on these keys, so they are renewed beside the
    // live ones (I-320), at most once every kStartRetryMs and not within
    // kAskedHeardMs of hearing it on these keys.
    void asked_again(const DirectIdentity& peer, std::uint64_t now);
    [[nodiscard]] std::optional<std::size_t> live_slot() const {
        return live_ ? std::optional<std::size_t>{live_->slot} : std::nullopt;
    }

    // App task radio loop. allowed: chats may use the radio now (no board
    // pair, no pairing attempt). may_send: one frame may be queued on this poll.
    void service(bool allowed, bool may_send);
    // True when the frame is a direct conversation's (taken).
    bool on_receive(const std::uint8_t* frame, std::size_t size);
    [[nodiscard]] bool frame_queued() const { return queued_ != Queued::none; }
    // The radio queue is empty again (launched or dropped).
    void queue_drained() { queued_ = Queued::none; }
    // The frame this owner queued was dropped before launch.
    void launch_dropped();
    // Asked by the driver before launch: the exact queued copy is still current.
    [[nodiscard]] bool launch_allowed();
    [[nodiscard]] bool has_work() const;
    // I-633: "Need assistance" of the chat on the radio waits for its turn.
    [[nodiscard]] bool urgent_waiting() const;
    // The queued frame found the channel busy for too long and never left.
    // Asked before launch_dropped().
    void launch_busy();
    // I-419 (bench 2026-12-17 late): the chat's only work is a key renewal
    // whose START the other board has not answered: nothing queued, no text,
    // position, receipt or name in flight. That can last minutes (the other
    // board is away or ended the chat), and has_work() then held every
    // people-nearby frame and beacon, so a request to start again waited about
    // two minutes. Such frames may go between the START's copies; once the
    // other board answers, the handshake keeps the radio as before.
    [[nodiscard]] bool only_unanswered_start() const;

    // DirectTrafficPort (OTDC 11 to 15).
    DirectResult send(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                      const std::uint8_t* bytes, std::size_t size) override;
    DirectResult send_first(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                            const std::uint8_t* bytes, std::size_t size) override;
    DirectResult received(std::size_t slot, std::uint64_t generation, std::uint32_t after,
                          DirectReceivedText& out) override;
    DirectResult delivery(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                          DirectConfigurationDelivery& out) override;
    DirectResult location(std::size_t slot, std::uint64_t generation, DirectLocationPin& out) override;
    // I-213: send with an id the other phone already collected answers ok
    // without going on air again; its delivery stays collected. A resend of an
    // id that is not collected goes on air again and reuses its record.
    DirectResult collected(std::size_t slot, std::uint64_t generation, std::uint32_t sender_id) override;
    // D-287: the name the other board sent for exactly this slot and binding.
    bool peer_name(std::size_t slot, const DirectBinding& binding, DirectConfigurationPeerName& out) const override;

private:
    enum class Queued : std::uint8_t { none, rekey, text };
    class Air final : public radio::RadioTransport {
    public:
        explicit Air(DirectConversationRadio& owner) : owner_(owner) {}
        std::size_t mtu() const override { return owner_.radio_.mtu(); }
        radio::TransportStatus status() const override { return owner_.radio_.status(); }
        radio::SendResult send(radio::ByteView frame, std::uint64_t now) override {
            return owner_.queue(frame, now, Queued::text);
        }
        radio::ReceiveResult receive(radio::MutableByteView) override { return {}; }
        void service(std::uint64_t) override {}
    private:
        DirectConversationRadio& owner_;
    };
    struct Live {
        std::size_t slot{};
        DirectBinding binding{};
    };
    struct Claim {
        DirectIdentity scope{};
        std::uint64_t generation{};
    };
    struct Inbound {
        bool used{};
        std::size_t slot{};
        DirectBinding binding{};
        std::uint32_t serial{};
        std::uint32_t sender{};  // the other phone's message id (I-213)
        std::uint8_t size{};
        std::array<std::uint8_t, kDirectConfigurationMaxTextBytes> bytes{};
    };
    // The peer's latest position for one conversation (RAM only). It outlives
    // new keys (D-286); End, Block, a stop or its age end it.
    struct Pin {
        bool held{};
        DirectBinding binding{};
        location::v1::Coordinates position{};
        std::uint32_t fix_age_ms{};
        std::uint64_t received_ms{};
    };
    // What this board sent one conversation: a position the peer may hold, and
    // when it went. It outlives new keys, so the interval does too.
    struct Sent {
        DirectBinding binding{};
        bool out{};     // a position went (or may have) and no stop was acknowledged since
        bool any{};     // a position went under this sharing (the interval runs)
        std::uint64_t at_ms{};
        std::uint8_t stops{};  // stops sent since the last position (I-538)
        std::uint64_t next_stop_ms{};
    };
    // Request location, per chat: this board's last request, and its answer
    // to the other board's.
    struct Asked {
        DirectBinding binding{};
        bool held{};  // asked at at_ms
        bool due{};   // the request frame has not gone yet
        std::uint64_t at_ms{};
        bool no_fix{};  // I-412: answered "no position right now" at no_fix_ms
        std::uint64_t no_fix_ms{};
    };
    struct Answer {
        DirectBinding binding{};
        bool due{};   // answer with the next fresh fix until until_ms; then "none" (I-412)
        bool any{};   // answered at last_ms
        std::uint64_t until_ms{}, last_ms{};
    };
    struct Outbound {
        bool used{};
        std::size_t slot{};
        DirectBinding binding{};
        std::uint32_t id{};
        DirectConfigurationDelivery phase{DirectConfigurationDelivery::queued};
        std::uint64_t order{};
    };
    // I-213: a receipt to send. It stays until ACKed, End, Block, a changed
    // binding or kReceiptAttempts sends; a new generation keeps it.
    struct Receipt {
        bool used{};
        std::size_t slot{};
        DirectBinding binding{};
        std::uint32_t id{};  // the collected text's sender id
        std::uint8_t attempts{};
        std::uint64_t order{};
    };
    // D-287: the other board's name for one slot (RAM only).
    struct PeerName {
        bool held{};
        DirectBinding binding{};
        direct_name::Name name{};
    };

    static std::uint64_t clock(void*);
    static bool read_trust(void*, security_evaluation::InvitationKey&);
    static bool seed_allowed(void*);
    static bool trust_guard(void*);

    radio::SendResult queue(radio::ByteView frame, std::uint64_t now, Queued kind);
    // The relay form of a chat frame; its size, 0 when it could not be signed.
    using RelayFrame = std::array<std::uint8_t, delivery::relay::kRenewalOverheadBytes +
                                                    delivery::relay::kRenewalOfferBytes>;
    static_assert(std::tuple_size<RelayFrame>::value >= delivery::relay::kMessageOverheadBytes +
                                                            delivery::relay::kPacketMaximumBytes);
    std::size_t relay_form(std::uint32_t repeater, radio::ByteView packet, RelayFrame& out);
    [[nodiscard]] bool live_chat_frame(radio::ByteView packet) const;
    void receive_relay(radio::ByteView frame, std::uint64_t now);
    // One key renewal frame (OTF5), however it came.
    bool take_renewal(const std::uint8_t* frame, std::size_t size, delivery::RelayRoute::Came came,
                      std::uint64_t now);
    bool take_packet(radio::ByteView packet, delivery::RelayRoute::Came came, std::uint64_t now);
    bool open(std::size_t slot, const DirectBinding& binding);
    void close_live();
    void rest_live(std::uint64_t now);
    void pick(std::uint64_t now);
    void route_start(const std::uint8_t* frame, std::uint64_t now);
    // I-511: the live chat may leave the radio to another one now.
    bool may_switch(std::uint64_t now) const;
    // I-511: another chat whose texts, receipts or first keys wait for the radio.
    std::optional<std::size_t> waiting_slot(std::uint64_t now) const;
    void note_heard(std::uint64_t now);
    bool busy() const;
    void offer(const Rekey::Frame& frame);
    // The rekey's answer to a frame from the other board (I-350: a repeat of
    // the frame already offered goes again at once).
    void answer(const Rekey::Frame& frame);
    void ask_last_frame(std::uint64_t now);
    void send_offer(std::uint64_t now);
    void ensure_text(std::uint64_t now);
    void drop_text();
    void take_inbound(std::uint64_t now);
    void fail_queued_sends();
    void share_location(std::uint64_t now);
    void send_receipt(std::uint64_t now);
    void send_name(std::uint64_t now);
    void send_secret(std::uint64_t now);
    void take_secret(const DirectBinding& binding, const std::uint8_t* half, std::size_t size);
    void mark_collected(std::uint32_t id);
    Outbound* find_sent(std::size_t slot, const DirectBinding& binding, std::uint32_t id);
    Outbound& outbox_place();
    void keep_location(const location::v1::Frame& frame, std::uint64_t now);
    [[nodiscard]] bool send_request(std::uint64_t scope, std::uint64_t now);
    [[nodiscard]] bool peer_shares(std::size_t slot, std::uint64_t now) const;
    void clear_location(std::size_t slot);
    // I-537: the peer may still show a position from before this start.
    [[nodiscard]] bool sent_before_start(std::size_t slot, std::uint64_t now) const;
    [[nodiscard]] bool still_sharing(std::uint64_t now);
    // I-538: this person shares with that chat, or the choices cannot be read yet.
    [[nodiscard]] bool may_share(const DirectBinding& binding, std::uint64_t now);
    // I-538: ends the link of an ended chat once both sides have stopped.
    void settle_ended(std::uint64_t now);
    void note_peer_shares(bool shares);
    bool current(std::size_t slot, std::uint64_t generation, DirectBinding& binding) const;

    DirectRadioPort& port_;
    radio::RadioTransport& radio_;
    security::SecureRandomSource& random_;
    Air air_;
    DirectConversationOwner* owner_{nullptr};
    std::optional<Live> live_;
    // I-411: when the live chat's other board was last heard on its keys.
    std::optional<std::uint64_t> heard_ms_;
    // I-511: the same for every chat, kept while another holds the radio.
    struct Heard {
        DirectIdentity peer{};
        std::uint64_t at_ms{};
    };
    std::array<std::optional<Heard>, DirectConversationOwner::kConversations> heard_{};
    // I-511: the rekey scope each chat's STARTs name, learned when it opens
    // (it is computed from the chat's records, not kept in the catalog).
    struct RekeyScope {
        DirectBinding binding{};
        DirectIdentity scope{};
    };
    std::array<std::optional<RekeyScope>, DirectConversationOwner::kConversations> rekey_scopes_{};
    // I-511: when the live chat got the radio, then when its text session began.
    std::uint64_t since_ms_{0}, next_asked_ms_{0};
    std::array<std::uint64_t, DirectConversationOwner::kConversations> waiting_next_ms_{};
    std::optional<security_evaluation::F5PairingTrustView> trust_;
    // I-396: step timing (see take_step_times).
    void step_begin() {
        if (step_clock_ != nullptr) step_at_ = step_clock_();
    }
    void step_end(Step step) {
        if (step_clock_ == nullptr) return;
        const auto at = step_clock_();
        const auto spent = at > step_at_ ? static_cast<std::uint64_t>(at - step_at_) : 0;
        auto& most = step_max_us_[static_cast<std::size_t>(step)];
        most = std::max<std::uint32_t>(most, static_cast<std::uint32_t>(std::min<std::uint64_t>(spent, UINT32_MAX)));
        step_at_ = at;
    }
    MicrosClock step_clock_{nullptr};
    std::int64_t step_at_{0};
    std::array<std::uint32_t, kSteps> step_max_us_{};
    std::optional<Rekey> rekey_;
    std::optional<DirectTextSession> text_;
    std::optional<Claim> claim_;
    std::uint64_t text_generation_{0};
    Rekey::Frame pending_{}, queued_copy_{};
    Queued queued_{Queued::none};
    std::uint64_t queued_latest_ms_{0}, next_offer_ms_{0}, next_start_ms_{0}, next_switch_ms_{0}, next_retire_ms_{0};
    // repeat_answers_: extra copies of pending_ sent because the other board
    // repeated the frame it answers (I-350). packet_asks_: extra copies of the
    // sixth frame, sent because the other board already uses the new keys.
    unsigned accepted_offers_{0}, repeat_answers_{0}, packet_asks_{0}, attempts_{0};
    std::uint64_t next_packet_ask_ms_{0};
    std::optional<std::uint64_t> start_left_ms_{};  // when this chat's last START left
    // I-511: the last handshake frame taken was the seventh, so the other board
    // has the new keys; and whether that, or a packet, showed it for the keys
    // in use.
    bool last_frame_heard_{false}, peer_ready_{false};
    std::uint32_t activation_steps_{0}, activations_completed_{0};
    std::array<std::uint64_t, DirectConversationOwner::kConversations> rest_until_{};
    std::size_t next_pick_{0};
    // I-511: the chat of each slot that had its first turn, when the next
    // first turn may be, and until when the live chat's own one lasts.
    std::optional<std::size_t> just_paired(std::uint64_t now) const;
    std::array<std::optional<DirectBinding>, DirectConversationOwner::kConversations> paired_turn_{};
    std::uint64_t next_paired_turn_ms_{0}, paired_until_ms_{0};
    std::array<Inbound, kInbox> inbox_{};
    std::array<Outbound, kOutbox> outbox_{};
    struct Held {
        bool used{};
        std::size_t slot{};
        DirectBinding binding{};
        std::uint32_t id{};
        std::uint8_t size{};
        std::array<std::uint8_t, kDirectConfigurationMaxTextBytes> bytes{};
        std::uint64_t order{};
        bool first{};  // I-563: urgent, goes before the regular ones
        [[nodiscard]] bool before(const Held& other) const {
            return first != other.first ? first : order < other.order;
        }
    };
    std::array<Held, kHeld> held_{};
    bool text_first_{false};  // the text handed to the session last is urgent
    [[nodiscard]] radio::AirPriority air_priority(radio::ByteView frame, Queued kind) const;
    bool held_waiting(std::size_t slot, const DirectBinding& binding) const;
    bool is_held(const Outbound& sent) const;
    DirectResult submit(std::size_t slot, std::uint64_t generation, std::uint32_t id, const std::uint8_t* bytes,
                        std::size_t size, bool first);
    DirectResult hold(std::size_t slot, const DirectBinding& binding, std::uint32_t id, const std::uint8_t* bytes,
                      std::size_t size, bool first);
    void drop_held(Held& held);
    void send_held(std::uint64_t now);
    void drop_stale_held();
    std::uint32_t serial_{0};
    std::uint64_t order_{0};
    DirectLocationSource* location_{nullptr};
    LocationCounters location_counters_{};
    std::array<Pin, DirectConversationOwner::kConversations> pins_{};
    std::array<Sent, DirectConversationOwner::kConversations> sent_{};
    // I-537: sent_ is lost at a restart, the pin the peer holds is not. The
    // chats accepted when this board started, until each got a position or a
    // stop; after kRemovePinMs no peer shows an earlier position any more.
    std::array<std::optional<DirectBinding>, DirectConversationOwner::kConversations> from_before_{};
    std::optional<std::uint64_t> started_ms_;
    std::array<Asked, DirectConversationOwner::kConversations> asked_{};
    std::array<Answer, DirectConversationOwner::kConversations> answers_{};
    std::uint32_t location_sequence_{0};
    // The location DATA the text session carries now is a position (not a stop).
    bool position_in_flight_{false};
    bool stop_in_flight_{false};  // or a stop (I-538)
    // I-538: since when neither side of an ended chat shares.
    std::array<std::optional<std::uint64_t>, DirectConversationOwner::kConversations> idle_since_{};
    std::uint64_t next_settle_ms_{0};
    std::array<Receipt, kReceipts> receipts_{};
    // I-538: the last texts the phone said it collected, so a copy that comes
    // again (the receipt was lost) does not open an ended chat. RAM only.
    struct Collected {
        std::uint64_t scope{};
        std::uint32_t id{};
    };
    std::array<Collected, 16> collected_{};
    std::size_t next_collected_{0};
    DirectResult hold_receipt(std::size_t slot, const DirectBinding& binding, std::uint32_t sender_id);
    [[nodiscard]] bool was_collected(std::uint64_t scope, std::uint32_t id) const;
    ReceiptCounters receipt_counters_{};
    std::uint32_t receipt_sequence_{0};
    // The sender id of the receipt the text session carries now, 0 for none.
    std::uint32_t receipt_out_{0};
    // D-287: this board's name, and its sending on the current lease.
    direct_name::Name own_name_{};
    std::array<PeerName, DirectConversationOwner::kConversations> peer_names_{};
    NameCounters name_counters_{};
    SecretCounters secret_counters_{};
    bool secret_untrusted_noted_{false};  // counted once per lease
    std::uint64_t next_name_ms_{0};
    std::uint8_t name_tries_{0};
    // name_stale_: the name in flight is no longer this board's name.
    bool name_out_{false}, name_done_{false}, name_stale_{false};
    bool secret_out_{false}, secret_done_{false};
    std::uint8_t secret_tries_{0};
    std::uint64_t next_secret_ms_{0};
    bool identity_held_{false}, allowed_{false}, may_send_{false};
    // I-320: the other board left a DATA unanswered on the live keys; renew
    // them beside the live lease until it is heard again or new keys start.
    bool renew_{false};
    std::uint32_t unanswered_total_{0};
    delivery::RelayRoute route_{};
    delivery::relay::PublicKey own_key_{};
    RelayCounters relay_counters_{};
    bool relay_on_{false};
#if OPENTRAIL_BENCH_RELAY_ONLY
    bool bench_relay_only_{false};
#else
    static constexpr bool bench_relay_only_ = false;
#endif
};

}  // namespace opentrail::companion
