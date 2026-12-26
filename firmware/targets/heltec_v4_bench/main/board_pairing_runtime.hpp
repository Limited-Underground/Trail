#pragma once
// First board pairing over LoRa, product composition (V1 F5, step R2a 5b).
// Plan: docs/security/F5-R2-BOARD-PAIRING-PLAN.md. Decisions D-076, D-082,
// D-085, D-086, D-087.
//
// App task only. When the owner's phone has an admitted product pairing request
// (role and code, D-085), this owner starts exactly one enrollment session for
// it. It copies the request into its own app-task request owner; the phone's
// request still governs: every active tick re-reads it, and once it is
// cancelled, expires or the connection changes, the attempt ends.
//
// Trust is never decided here. The enrollment session authenticates every
// frame. D-271: no button press. A board pairing's PEER ID page is approved by
// this board's own phone (an approval slot naming the full peer key, answered
// over the protected link); a direct chat's pages are approved by the route
// itself, because each phone accepts the exact authenticated binding before
// anything is committed (LocalStep::direct_consent).
//
// D-112 finishes only after durable peer proof, then answers repeats for
// kLingerMs. Interrupted decisions recover in their saved transaction on a
// fresh phone request. D-111 reports a local durable save separately from
// bilateral proof; historical negative recovery never reports another pair.
#include <cstddef>
#include <cstdint>
#include <optional>

#include "direct_nvs_storage.hpp"
#include "enrollment_identity_nvs_storage.hpp"
#include "heltec_enrollment_input_arbiter.hpp"
#include "heltec_v4_secure_random.hpp"
#include "pairing_nvs_storage.hpp"
#include "opentrail/enrollment_session_review_device_port.hpp"
#include "opentrail/pairing_coordinator.hpp"
#include "opentrail/pairing_session_adapter.hpp"
#include "opentrail/direct_code_attempts.hpp"
#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/discovery_pairing_filter.hpp"
#include "opentrail/phone_review_approver.hpp"

namespace opentrail::target::heltec_v4_bench {

// F9 (D-230, D-232): the pairing of one conversation outside a group. The
// direct consent owner admitted the phone's code and reserved the slot; this
// runtime runs the same radio exchange and board review in that slot's scope,
// under the direct purpose. App task only.
class DirectPairingSource {
public:
    virtual ~DirectPairingSource() = default;
    // An admitted attempt not yet started, if any. Each is handed out once.
    virtual bool pending_start(companion::SelectedEnrollmentRequest&, std::size_t& slot) = 0;
    // A fresh authority that is connected only while this exact attempt is
    // still the consent owner's pending request on the live link.
    virtual companion::DeviceNameAuthority authority(const companion::SelectedEnrollmentRequest&) = 0;
    virtual DirectNvsStorage::Scope* scope(std::size_t slot) = 0;
    // A live direct chat stops and gives back the radio and the board identity
    // before any pairing attempt takes them.
    virtual void release_radio() = 0;
    // D-271 checkpoint 2: the people-nearby start this attempt's begin claimed,
    // if any. The pairing then accepts only a candidate, and commits only with
    // a peer, whose identity key matches its token commitment (I-280).
    virtual std::optional<companion::discovery::PairingStart> discovery_start(
        const companion::SelectedEnrollmentRequest&) { return std::nullopt; }
    // The pairing from that start reached its key and both boards committed.
    virtual void discovery_paired(const companion::discovery::PairingStart&, std::uint64_t /*now_ms*/) {}
    // I-511: nobody answered the pairing from that start.
    virtual void discovery_unanswered(const companion::discovery::PairingStart&, std::uint64_t /*now_ms*/) {}
};

class BoardPairingRuntime final : private companion::DeviceNameAuthoritySource {
public:
    enum class Phase : std::uint8_t {
        idle,         // no attempt
        running,      // exchanging frames or waiting for the phone's approval
        paired,       // durable local commit and verified peer commit
        failed,       // attempt ended; durable pending/local state may remain
        closed,       // terminal (factory reset)
    };
    static constexpr std::uint64_t kLingerMs = 15000;

    BoardPairingRuntime(HeltecEnrollmentInputArbiter& input, security::SecureRandomSource& random,
                        companion::PhoneApprovalAuthority& approvals)
        : input_(input), random_(random), approvals_(approvals),
          phone_approver_(approvals, static_cast<companion::DeviceNameAuthoritySource&>(*this)),
          pair_input_(input, phone_approver_), direct_input_(input, automatic_approver_) {}
    ~BoardPairingRuntime() override { close(); }
    BoardPairingRuntime(const BoardPairingRuntime&) = delete;
    BoardPairingRuntime& operator=(const BoardPairingRuntime&) = delete;

    // radio_ready: the radio is running and transmit is permitted now. A new
    // attempt starts only when it is ready. Returns a frame to offer to the
    // radio (out_size 0 if none); report the result with sent().
    void service(std::uint64_t now_ms, bool radio_ready, protocol::pairing::FrameBuffer& out,
                 std::size_t& out_size);
    // Whether the radio accepted the frame the last service() offered.
    void sent(bool accepted, std::uint64_t now_ms);
    void unsent();
    // The last accepted copy is still owned by the radio queue, before launch.
    bool queued_launch_allowed(std::uint64_t now_ms);
    // Received LoRa bytes. Non-pairing traffic is ignored by the coordinator.
    void on_receive(const std::uint8_t* data, std::size_t size);
    // The radio stopped: an attempt in progress ends.
    void radio_lost();
    // Terminal: called before factory reset. Closes the session and unmounts storage.
    void close();

    Phase phase() const { return phase_; }
    // True while frames may flow: running, or lingering after a local commit.
    bool active() const { return phase_ == Phase::running || lingering_; }
    // I-463: an attempt no other board answered, or one that waits for a
    // person or for a board that is gone, leaves the radio free between its
    // copies; group texts may go then (app_main), so a chat start nobody
    // finishes no longer silences the board's groups for five minutes.
    bool leaves_room(std::uint64_t now_ms) const {
        return phase_ == Phase::running && !lingering_ && coordinator_ && coordinator_->leaves_room(now_ms);
    }
    // I-418 (bench 2026-12-18): an attempt ended during the last service()
    // call. The main loop then opens no chat in that pass: ending the attempt
    // and opening the chat (about 750 ms) shared one pass of 1.3 to 2.3 s.
    bool ended_in_last_service() const { return ended_in_service_; }
    bool owns_enrollment_identity() const { return identity_.has_value(); }
    security_evaluation::PairingSessionAdapter::Prompt prompt() const {
        return adapter_ ? adapter_->prompt() : security_evaluation::PairingSessionAdapter::Prompt::none;
    }

    // F9 direct conversations. A direct attempt never publishes a board-pair
    // result and ends idle, so the retained-pair messaging owner never starts.
    using DirectEvidence = security_evaluation::EnrollmentCandidateSession::DirectPairingEvidence;
    void attach_direct(DirectPairingSource* source) { direct_source_ = source; }
    // The slot whose scope the running or lingering direct attempt uses.
    std::optional<std::size_t> direct_slot() const {
        return direct_ && (phase_ == Phase::running || lingering_) ? std::optional<std::size_t>{direct_slot_}
                                                                   : std::nullopt;
    }
    // The pairing storage mount, shared with the direct chats' packet lanes.
    // Mounted on first use, once per boot; null when not available.
    PairingNvsStorage* shared_storage();
    std::optional<DirectEvidence> direct_reviewed(const companion::SelectedEnrollmentRequest&) const;
    bool commit_direct_vote(const companion::SelectedEnrollmentRequest&, const DirectEvidence&);
    bool direct_peer_committed(const companion::SelectedEnrollmentRequest&, const DirectEvidence&) const;
    // The direct attempt for exactly this request ended without pairing.
    bool direct_failed(const companion::SelectedEnrollmentRequest&) const;
    void cancel_direct(const companion::SelectedEnrollmentRequest&);
    // I-414 (D-323): the person declined the reviewed chat before this board
    // voted: the attempt sends a signed abort vote, answers the other board's
    // repeats with it for a few seconds, then ends. False: not possible now.
    bool decline_direct(const companion::SelectedEnrollmentRequest&);
    // I-414: the direct attempt for exactly this request ended because the
    // other board's signed abort vote arrived.
    bool direct_declined(const companion::SelectedEnrollmentRequest&) const;
    // I-539: what this chat by code found out about the code. Older firmware
    // is known already while the attempt runs, but must not end it early:
    // ending would tell a stranger that the code it called out was right.
    companion::DirectCodeOutcome direct_code_outcome(const companion::SelectedEnrollmentRequest&) const;
    // I-539: at most 5 wrong codes in 30 minutes; people nearby is not limited.
    bool code_attempt_allowed(std::uint64_t now_ms) const { return code_attempts_.allowed(now_ms); }

private:
    using Session = security_evaluation::EnrollmentCandidateSession;
    using Device = security_evaluation::EnrollmentSessionReviewDevicePort<ApprovingReviewInput>;
    using Coordinator = protocol::pairing::PairingCoordinator<security_evaluation::PairingSessionAdapter>;
    static constexpr std::uint64_t kClockDomain = 0x52324131;  // "R2A1", local constant
    static constexpr std::uint64_t kDirectClockDomain = 0x44495231;  // "DIR1", local constant

    companion::DeviceNameAuthority current() noexcept override;
    bool start(const companion::SelectedEnrollmentRequest& phone, std::uint64_t now_ms);
    bool start_direct(const companion::SelectedEnrollmentRequest& phone, std::size_t slot, std::uint64_t now_ms);
    bool mount_storage();
    bool same_direct(const companion::SelectedEnrollmentRequest& r) const { return direct_ && same_phone_request(r); }
    void end(Phase result);
    void publish_result(companion::CompanionPairingState, companion::CompanionPairingReason);
    bool same_phone_request(const companion::SelectedEnrollmentRequest& r) const;
    static bool same_request(const companion::SelectedEnrollmentRequest& a,
                             const companion::SelectedEnrollmentRequest& b);
    bool direct_cancel_requested_{false};

    HeltecEnrollmentInputArbiter& input_;
    security::SecureRandomSource& random_;
    // D-271: who approves the review pages (see the comment at the top).
    companion::PhoneApprovalAuthority& approvals_;
    companion::PhoneReviewApprover phone_approver_;
    security_evaluation::AutomaticReviewApprover automatic_approver_{};
    ApprovingReviewInput pair_input_, direct_input_;
    companion::SelectedEnrollmentRequestOwner request_{
        companion::SelectedEnrollmentRequestOwner::kBoardPairingLimitMs};  // D-110
    companion::SelectedEnrollmentRequest phone_{};
    std::uint64_t last_ms_{0}, linger_until_ms_{0};
    bool clock_seen_{false}, have_phone_{false}, busy_{false}, lingering_{false};
    bool ended_in_service_{false};
    std::optional<PairingNvsStorage> storage_;  // mounted once per boot (review R2A-8)
    std::optional<targets::heltec_v4_bench::EnrollmentIdentityNvsStorage> identity_;
    std::optional<Device> device_;
    std::optional<Session> session_;
    std::optional<security_evaluation::PairingSessionAdapter> adapter_;
    std::optional<Coordinator> coordinator_;
    Phase phase_{Phase::idle};
    companion::CompanionPairingReason failure_reason_{companion::CompanionPairingReason::unavailable};
    bool saw_peer_{false}, sent_any_{false};
    bool phone_wait_logged_{false};  // I-324: the last logged phone-approval wait state
    bool successful_start_{false};
    DirectPairingSource* direct_source_{nullptr};
    DirectNvsStorage* direct_storage_{nullptr};  // the attempt's scope owner (I-255 diagnostics)
    bool direct_{false};
    std::size_t direct_slot_{0};
    // A finished direct attempt's verified result, kept for the phone's later
    // Finish after the session closes. Exactly that request; cleared on cancel.
    struct DirectDone {
        companion::SelectedEnrollmentRequest request{};
        DirectEvidence evidence{};
    };
    std::optional<DirectDone> direct_done_;
    // D-271 checkpoint 2: the people-nearby start of the running direct attempt.
    companion::discovery::DiscoveryPairingGuard discovery_;
    // The last direct attempt that ended without pairing, until the phone's
    // request is cancelled or another direct attempt starts.
    std::optional<companion::SelectedEnrollmentRequest> direct_failed_;
    std::optional<companion::SelectedEnrollmentRequest> direct_declined_;  // I-414
    bool peer_declined_{false};  // the attempt ending now: the other board declined
    // I-539: the running direct attempt is a chat by code.
    bool by_code_{false};
    bool old_board_heard_{false};  // with this code, before the code was proven
    companion::DirectCodeAttempts code_attempts_;
    struct CodeOutcome {
        companion::SelectedEnrollmentRequest request{};
        companion::DirectCodeOutcome outcome{};
    };
    std::optional<CodeOutcome> code_outcome_;
};

}  // namespace opentrail::target::heltec_v4_bench
