#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/direct_ended_chats.hpp"
#include "opentrail/direct_trust.hpp"
#include "opentrail/persistent_storage_kv.hpp"
#include "opentrail/selected_enrollment_request_owner.hpp"

namespace opentrail::companion {

using DirectIdentity = std::array<std::uint8_t, 32>;

// The scope comes from the verified direct-purpose transcript. It is distinct
// from the code, the BLE request and any group or legacy F5 owner.
struct DirectBinding {
    DirectIdentity peer{};
    DirectIdentity scope{};
    bool operator==(const DirectBinding& other) const {
        return peer == other.peer && scope == other.scope;
    }
};

struct DirectTrafficGrant {
    std::size_t slot;
    std::uint64_t session;
    std::uint64_t generation;
};

enum class DirectResult : std::uint8_t {
    ok, busy, refused, blocked, full, expired, stale, unavailable,
    declined,  // I-414: the other board's person declined this chat by code
    wrong_code,          // I-539: the two boards did not have the same code
    other_needs_update,  // I-539: only a board with older firmware had this code
    try_later,           // I-539: too many wrong codes; no chat by code for now
};

// I-539: what a chat by code found out about the code.
enum class DirectCodeOutcome : std::uint8_t { none, wrong_code, other_needs_update };

// What the protected app may read about one conversation slot. Traffic
// readiness is a separate, live question (traffic_grant).
enum class DirectEntryState : std::uint8_t { empty, waiting_for_peer, accepted, ending };
struct DirectEntry {
    DirectEntryState state{DirectEntryState::empty};
    DirectBinding binding{};
};

// A board-owned adapter over F5. The request gives routing and timing only.
// Review and commit evidence must come from the authenticated direct-purpose
// endpoint with local peer/transcript confirmation. A recovered committed vote
// must be freshly proved for the exact binding. No method accepts RF or BLE
// input as proof merely because it parsed successfully.
class DirectPairingPort {
public:
    virtual ~DirectPairingPort() = default;
    // The slot is the conversation's reserved board storage index. The pairing
    // writes only into that slot's scope and clears what an earlier,
    // unfinished attempt left there first.
    virtual bool begin(const SelectedEnrollmentRequest&, std::size_t slot) = 0;
    virtual std::optional<DirectBinding> reviewed(const SelectedEnrollmentRequest&) = 0;
    virtual bool commit_local_vote(const SelectedEnrollmentRequest&, const DirectBinding&) = 0;
    virtual bool peer_committed(const SelectedEnrollmentRequest&, const DirectBinding&) = 0;
    // True once the board's attempt for exactly this request ended without
    // pairing (a refused start or review, no reply, expiry). A cancel by the
    // owner itself is not a failure. The phone is then told at once.
    virtual bool failed(const SelectedEnrollmentRequest&) = 0;
    virtual void cancel(const SelectedEnrollmentRequest&) = 0;
    // Clear the scoped pairing and rekey records after the durable retirement
    // and packet drain. A retry for the same empty slot must succeed.
    virtual bool retire_scope(std::size_t slot, const DirectBinding&) = 0;
    // Returns zero unless the exact direct scope has a current, fresh,
    // authenticated F5 session. The session number increases across rekeys.
    virtual std::uint64_t ready_session(const DirectBinding&) const = 0;
    // I-413 (D-286): a chat started again with the same device replaces the
    // old one; what the person chose for the old chat (location sharing) goes
    // on with the new one. Called before the swap is saved, so a stop leaves
    // at worst a choice for a chat that never came (removed as gone).
    virtual void replacing(const DirectBinding& old_binding, const DirectBinding& fresh) {
        (void)old_binding;
        (void)fresh;
    }
    // I-414 (D-323): the person declined the reviewed chat. True when the
    // pairing tells the other board (a signed abort vote) and ends by itself
    // soon after; false leaves the owner to cancel it as before.
    virtual bool decline(const SelectedEnrollmentRequest&) { return false; }
    // I-414: the attempt for exactly this request ended because the other
    // board's person declined it (its signed abort vote arrived).
    virtual bool declined(const SelectedEnrollmentRequest&) { return false; }
    // I-539: for exactly this request; read when its attempt ended or its time
    // is over, never as a reason to end a running attempt.
    virtual DirectCodeOutcome code_outcome(const SelectedEnrollmentRequest&) { return DirectCodeOutcome::none; }
    // I-539: whether another chat by code may start now.
    virtual bool code_attempt_allowed() { return true; }
};

// I-288: a packet claim taken one durable step per call (pending until the
// last step), so the board's main task answers its phone between flash writes.
enum class DirectClaimStep : std::uint8_t { pending, done, failed };

class DirectPacketPort {
public:
    virtual ~DirectPacketPort() = default;
    virtual bool claim(const DirectIdentity& scope, std::uint64_t generation) = 0;
    // The same claim in steps of at most one durable write each. Pending
    // after every write; done only from a call that wrote nothing. A port
    // without steps claims in one call.
    virtual DirectClaimStep claim_step(const DirectIdentity& scope, std::uint64_t generation) {
        return claim(scope, generation) ? DirectClaimStep::done : DirectClaimStep::failed;
    }
    // Stop queued sends and destroy borrowers first. Then retire only the
    // exact allocator claim, or verify it is absent, including after reboot.
    virtual bool quiesce_and_retire(const DirectIdentity& scope,
                                    std::uint64_t generation) = 0;
};

// I-538: who shares location in a chat, as the radio side knows it.
class DirectSharePort {
public:
    virtual ~DirectSharePort() = default;
    // Either side shares, may share, or this board's "stopped" has not gone:
    // End keeps the chat's link.
    [[nodiscard]] virtual bool link_needed(std::size_t slot, const DirectBinding&) = 0;
    // This side shares, or a position from the other one is still held.
    [[nodiscard]] virtual bool known_to_share(std::size_t slot, const DirectBinding&) = 0;
    // The chat was ended and its link stays: texts not sent or read yet go.
    virtual void chat_ended(std::size_t slot, const DirectBinding&) = 0;
};

// Instantiate once with an exclusive, serialized catalog backend. Only the
// protected app owner and the board-owned F5 adapter may call these methods.
class DirectConversationOwner final {
public:
    static constexpr std::size_t kConversations = 8;
    static constexpr std::size_t kBlocked = 16;
    static constexpr char kNamespace[] = "ot_direct";
    static constexpr char kCatalogKey[] = "catalog";
    static constexpr std::size_t kCatalogBytes = 16 + 81 * (kConversations + kBlocked);

    DirectConversationOwner(persistence::PersistentKvBackend& backend,
                            DirectPairingPort& pairing, DirectPacketPort& packets)
        : backend_(backend), pairing_(pairing), packets_(packets) {}
    DirectConversationOwner(const DirectConversationOwner&) = delete;
    DirectConversationOwner& operator=(const DirectConversationOwner&) = delete;

    // On restart, reconcile durable retirements before allowing another
    // action. Retained consent never restores a live traffic lease. I-323: a
    // retirement that cannot finish yet stays ending (no traffic, no slot
    // reuse) without making the catalog unhealthy.
    bool load();
    // I-323: an End or Block saved as ending whose retirement has not finished.
    [[nodiscard]] bool retirement_pending() const;
    // Finishes every such retirement it can (packet lanes retired, scope
    // cleared, row emptied and saved). True when none is left.
    bool finish_pending_retirements();
    DirectResult begin(const DeviceNameAuthority&, std::uint16_t handle,
                       std::uint64_t delivery, std::uint32_t exchange,
                       CompanionEnrollmentRole, std::uint32_t code, bool people_nearby = false);
    DirectResult accept(const DeviceNameAuthority&, const SelectedEnrollmentRequest&);
    DirectResult decline(const DeviceNameAuthority&, const SelectedEnrollmentRequest&);
    DirectResult finish(const DeviceNameAuthority&, const SelectedEnrollmentRequest&);
    void observe(const DeviceNameAuthority&, std::uint16_t handle);
    SelectedEnrollmentRequest request() const { return request_.request(); }
    // The peer and scope the authenticated pending attempt reached. Busy while
    // the exchange has not reviewed a peer yet. A blocked peer ends the attempt.
    DirectResult review(const DeviceNameAuthority&, DirectBinding& out);

    // D-295: the board's trusted devices (End keeps the trust, Remove and
    // Block take it away). Without one, nothing is trusted beyond the chats.
    void bind_trust(DirectTrust* trust) { trust_ = trust; }
    [[nodiscard]] DirectTrust* trust() const { return trust_; }
    // A device this board finished a chat with and that is not blocked: on
    // the trust list, or with an accepted chat here.
    [[nodiscard]] bool trusted(const DirectIdentity& peer) const;
    // Remove from contacts (OTDC 26): forget the trust. Refused while a chat
    // with that device is on this board (the phone ends it first). I-538: the
    // link of an ended chat is deleted here, at once.
    DirectResult forget(const DirectIdentity& peer);

    // Read-only views for the protected app. Empty when the catalog is not healthy.
    [[nodiscard]] bool healthy() const { return loaded_ && healthy_; }
    [[nodiscard]] DirectEntry entry(std::size_t slot) const;
    // Block list row 0..kBlocked-1: the blocked peer, or an all-zero identity.
    [[nodiscard]] DirectIdentity blocked_peer(std::size_t row) const;

    // A durable consent reserves one stable board storage index. Local consent
    // alone permits that slot to hold pairing records, never protected traffic.
    [[nodiscard]] std::optional<std::size_t> scope_slot(const DirectBinding&) const;
    // A new traffic generation for this accepted conversation. Durable steps:
    // retire the previous generation's packet claim, save the catalog with the
    // new generation, then the packet claim's own steps (I-288). Paced (the
    // board sets it), each call does at most one durable step and answers busy
    // until the last; call again on a later main-loop pass. Unpaced, one call
    // does them all. A stop between any two steps (power cut, the conversation
    // leaving the radio, a newer session) leaves nothing usable: no grant
    // until a later activation retires the half-made generation and finishes
    // its own.
    DirectResult activate(const DirectBinding&);
    void set_paced(bool paced) { paced_ = paced; }
    [[nodiscard]] std::optional<DirectTrafficGrant> traffic_grant(const DirectBinding&) const;
    // I-333 (D-365): the traffic generation of an accepted chat that has one,
    // live or not (0: none). A chat without the radio stays sendable under it:
    // its texts wait until it has the radio again.
    [[nodiscard]] std::uint64_t held_generation(const DirectBinding&) const;
    // Checked again by the launch caller for each exact queued generation.
    std::uint64_t send_generation(const DirectBinding&) const;
    bool blocked(const DirectIdentity&) const;
    DirectResult end(const DirectBinding&);
    // I-538 (D-416): End chat that leaves location sharing alone. While either
    // side shares, the chat is marked ended and its link stays, for location
    // only; else this is end(). The radio side ends the link once both stopped.
    void bind_ended(DirectEndedChats* ended, DirectSharePort* shares) { ended_ = ended; shares_ = shares; }
    DirectResult end_chat(const DirectBinding&);
    // The ended chat is an open one again, on the same link (no pairing).
    DirectResult reopen(const DirectBinding&);
    [[nodiscard]] bool ended(std::size_t slot) const;
    // A text from the other person opens an ended chat again.
    void text_arrived(std::size_t slot);
    // Whether the other person shared when last heard, kept over a restart.
    [[nodiscard]] bool peer_shares(std::size_t slot) const;
    void set_peer_shares(std::size_t slot, bool shares);
    // Also blocks the reviewed peer of a pending invitation before consent.
    DirectResult block(const DirectBinding&);
    // D-309 (I-340): Block from Contacts, by the device's key alone. With a
    // chat here it blocks that chat (as block); without one it writes the
    // same block tombstone for a device this board trusts (a contact) and
    // takes the trust away. Refused for a key this board does not know; ok
    // when it is blocked already; full when the block list is.
    DirectResult block_key(const DirectIdentity& peer);
    DirectResult unblock(const DirectIdentity&);

private:
    enum class State : std::uint8_t {
        empty, local_accepted, accepted, retiring_end, retiring_block, blocked,
        // A chat replaced by a new chat with the same device: no authority
        // (find skips it); its keys and scope are retired after the swap is
        // saved, and a stop before that is finished at the next start.
        retiring_replaced
    };
    struct Record {
        DirectBinding binding{};
        std::uint64_t session{};
        std::uint64_t generation{};
        State state{State::empty};
    };
    using Records = std::array<Record, kConversations + kBlocked>;
    using Bytes = std::array<std::uint8_t, kCatalogBytes>;

    static Bytes encode(const Records&, std::uint64_t sequence);
    static bool decode(const Bytes&, Records&, std::uint64_t& sequence, bool& legacy);
    static bool valid(const DirectBinding&);
    bool save();
    void cancel();
    // Ends the request whose attempt ended, and says why.
    DirectResult ended_attempt(const SelectedEnrollmentRequest&);
    DirectResult check(const DeviceNameAuthority&, const SelectedEnrollmentRequest&);
    std::optional<std::size_t> find(const DirectIdentity&) const;
    DirectResult retire(const DirectBinding&, State);
    DirectResult block_reviewed(const DirectBinding&);
    bool finish_retirement(std::size_t slot);
    DirectResult activation_step(std::size_t index, const DirectBinding&);
    bool has_chat(const DirectIdentity& peer) const;
    // The slot of exactly this accepted chat.
    std::optional<std::size_t> accepted_slot(const DirectBinding&) const;
    bool drop_idle_ended();
    void seed_trust();
    void remember(const DirectIdentity& peer);

    // I-288: an activation between its durable steps (RAM only).
    struct Activation {
        enum class Stage : std::uint8_t { retire, save, claim };
        std::size_t index{};
        DirectBinding binding{};
        std::uint64_t session{};
        std::uint64_t generation{};
        Stage stage{Stage::retire};
    };

    persistence::PersistentKvBackend& backend_;
    DirectPairingPort& pairing_;
    DirectPacketPort& packets_;
    SelectedEnrollmentRequestOwner request_{SelectedEnrollmentRequestOwner::kBoardPairingLimitMs};
    std::optional<DirectBinding> local_vote_;
    // I-414: this board declined; its pairing tells the other board, then ends.
    bool declining_{false};
    // The empty slot an invitation reserved at begin; accept uses only this one.
    std::optional<std::size_t> reserved_;
    // D-295 starting again: the chat with the same device that this attempt
    // replaces when both boards commit (RAM only; nothing is written for the
    // new chat before then, so the catalog never holds two rows for a peer).
    std::optional<std::size_t> replacing_;
    DirectTrust* trust_{nullptr};
    DirectEndedChats* ended_{nullptr};
    DirectSharePort* shares_{nullptr};
    std::array<bool, kConversations + kBlocked> live_{};
    Records records_{};
    std::uint64_t sequence_{};
    std::uint64_t last_delivery_{};
    bool loaded_{};
    bool healthy_{};
    bool paced_{};
    std::optional<Activation> activation_;
};

}  // namespace opentrail::companion
