#pragma once
// First board pairing over LoRa: message order, early arrival, duplicates and
// bounded resends (V1 F5, step R2a; plan: docs/security/F5-R2-BOARD-PAIRING-PLAN.md).
//
// This owner only sequences frames. It never decides trust: every payload is
// handed to the Adapter (the enrollment session), which authenticates it, and
// the person confirms fingerprints and the transcript on each board. A refused
// payload ends the attempt.
//
// Sends: service() only offers a frame; the caller reports sent(accepted). Only
// frames the radio accepted count against max_sends (D-087), and every
// produced frame must be accepted before a local step (including commit) runs.
// A caller with a transmit queue reports a confirmed pre-launch discard with
// unsent() before accepting another frame.
//
// Loss recovery, within Limits:
// - A board repeats each frame it sent, every resend_after_ms, until a later
//   frame from the peer proves the peer received it (in the peer's script, the
//   frame was sent after the receive of ours). Hearing the peer's copy of a
//   frame exchanged at the same time is not proof: on half-duplex radios our
//   copy may have collided with it (review of I-057).
// - A repeated frame from the peer means the peer missed something. Both scripts
//   are fixed, so the repeat identifies exactly which of our frames the peer is
//   waiting for; that frame is sent again.
//
// Adapter contract (one serialized app task):
//   bool produce(FrameType, std::uint8_t* out)          // exact payload size
//   bool consume(FrameType, const std::uint8_t* in)     // exact payload size
//   LocalResult local(LocalStep, std::uint64_t now_ms)  // review, confirm, commit
//   bool remaining_ms(std::uint64_t now_ms, std::uint64_t& out)
//       // time left before the session itself refuses (its request and signed
//       // invitation deadlines, on its own clock); false if it cannot tell

#include <array>
#include <cstddef>
#include <cstdint>

#include <type_traits>
#include <utility>

#include "opentrail/pairing_frame.hpp"

namespace opentrail::protocol::pairing {

enum class LocalStep : std::uint8_t { review, confirm, commit, finish, direct_consent };
// declined (I-414): only from the direct consent step, when the person
// declined the reviewed chat.
enum class LocalResult : std::uint8_t { pending, done, failed, declined };

enum class StepKind : std::uint8_t { send, receive, local };
struct Step {
    StepKind kind;
    FrameType frame;   // send/receive
    LocalStep local;   // local
};

namespace detail {
constexpr Step S(FrameType t) { return {StepKind::send, t, LocalStep::review}; }
constexpr Step R(FrameType t) { return {StepKind::receive, t, LocalStep::review}; }
constexpr Step L(LocalStep s) { return {StepKind::local, FrameType::candidate, s}; }
using F = FrameType;
using LS = LocalStep;
}  // namespace detail

inline constexpr std::size_t kLegacyScriptSteps = 22;
inline constexpr std::size_t kScriptSteps = 28;
using Script = std::array<Step, kScriptSteps>;

// Order taken from the two-endpoint session tests. A starts ("Start pairing").
inline constexpr Script kInitiatorScript{
    detail::S(detail::F::candidate), detail::R(detail::F::candidate),
    detail::L(detail::LS::review),
    detail::S(detail::F::offer), detail::R(detail::F::offer),
    detail::S(detail::F::possession), detail::R(detail::F::possession),
    detail::S(detail::F::clock_mark), detail::R(detail::F::clock_mark),
    detail::S(detail::F::invitation_payload), detail::S(detail::F::invitation_signature),
    detail::S(detail::F::invitation_cosign), detail::R(detail::F::invitation_cosign),
    detail::S(detail::F::handshake), detail::R(detail::F::handshake),
    detail::S(detail::F::handshake),
    detail::L(detail::LS::confirm),
    detail::S(detail::F::control), detail::R(detail::F::control),
    detail::S(detail::F::control), detail::R(detail::F::control),
    detail::L(detail::LS::commit),
};
// B joins ("Join pairing").
inline constexpr Script kResponderScript{
    detail::S(detail::F::candidate), detail::R(detail::F::candidate),
    detail::L(detail::LS::review),
    detail::S(detail::F::offer), detail::R(detail::F::offer),
    detail::S(detail::F::possession), detail::R(detail::F::possession),
    detail::S(detail::F::clock_mark), detail::R(detail::F::clock_mark),
    detail::R(detail::F::invitation_payload), detail::R(detail::F::invitation_signature),
    detail::S(detail::F::invitation_cosign), detail::R(detail::F::invitation_cosign),
    detail::R(detail::F::handshake), detail::S(detail::F::handshake),
    detail::R(detail::F::handshake),
    detail::L(detail::LS::confirm),
    detail::R(detail::F::control), detail::S(detail::F::control),
    detail::R(detail::F::control), detail::S(detail::F::control),
    detail::L(detail::LS::commit),
};

// D-112: both durable votes precede public commit. A committed receipt proves
// the complete public write set, and finish admits traffic only after its peer.
inline constexpr Script kCompletionInitiatorScript{
    detail::S(detail::F::candidate), detail::R(detail::F::candidate), detail::L(detail::LS::review),
    detail::S(detail::F::offer), detail::R(detail::F::offer),
    detail::S(detail::F::possession), detail::R(detail::F::possession),
    detail::S(detail::F::clock_mark), detail::R(detail::F::clock_mark),
    detail::S(detail::F::invitation_payload), detail::S(detail::F::invitation_signature),
    detail::S(detail::F::invitation_cosign), detail::R(detail::F::invitation_cosign),
    detail::S(detail::F::handshake), detail::R(detail::F::handshake), detail::S(detail::F::handshake),
    detail::L(detail::LS::confirm), detail::S(detail::F::control), detail::R(detail::F::control),
    detail::S(detail::F::prepared), detail::R(detail::F::prepared), detail::L(detail::LS::commit),
    detail::S(detail::F::committed), detail::R(detail::F::committed), detail::L(detail::LS::finish),
};
inline constexpr Script kCompletionResponderScript{
    detail::S(detail::F::candidate), detail::R(detail::F::candidate), detail::L(detail::LS::review),
    detail::S(detail::F::offer), detail::R(detail::F::offer),
    detail::S(detail::F::possession), detail::R(detail::F::possession),
    detail::S(detail::F::clock_mark), detail::R(detail::F::clock_mark),
    detail::R(detail::F::invitation_payload), detail::R(detail::F::invitation_signature),
    detail::S(detail::F::invitation_cosign), detail::R(detail::F::invitation_cosign),
    detail::R(detail::F::handshake), detail::S(detail::F::handshake), detail::R(detail::F::handshake),
    detail::L(detail::LS::confirm), detail::R(detail::F::control), detail::S(detail::F::control),
    detail::R(detail::F::prepared), detail::S(detail::F::prepared), detail::L(detail::LS::commit),
    detail::R(detail::F::committed), detail::S(detail::F::committed), detail::L(detail::LS::finish),
};
// I-539 (version 4): the completion scripts with the code proof between the
// handshake and the confirmation: A's share, B's share and tag, A's tag.
inline constexpr Script kCodeProofInitiatorScript{
    detail::S(detail::F::candidate), detail::R(detail::F::candidate), detail::L(detail::LS::review),
    detail::S(detail::F::offer), detail::R(detail::F::offer),
    detail::S(detail::F::possession), detail::R(detail::F::possession),
    detail::S(detail::F::clock_mark), detail::R(detail::F::clock_mark),
    detail::S(detail::F::invitation_payload), detail::S(detail::F::invitation_signature),
    detail::S(detail::F::invitation_cosign), detail::R(detail::F::invitation_cosign),
    detail::S(detail::F::handshake), detail::R(detail::F::handshake), detail::S(detail::F::handshake),
    detail::S(detail::F::code_proof), detail::R(detail::F::code_proof), detail::S(detail::F::code_proof),
    detail::L(detail::LS::confirm), detail::S(detail::F::control), detail::R(detail::F::control),
    detail::S(detail::F::prepared), detail::R(detail::F::prepared), detail::L(detail::LS::commit),
    detail::S(detail::F::committed), detail::R(detail::F::committed), detail::L(detail::LS::finish),
};
inline constexpr Script kCodeProofResponderScript{
    detail::S(detail::F::candidate), detail::R(detail::F::candidate), detail::L(detail::LS::review),
    detail::S(detail::F::offer), detail::R(detail::F::offer),
    detail::S(detail::F::possession), detail::R(detail::F::possession),
    detail::S(detail::F::clock_mark), detail::R(detail::F::clock_mark),
    detail::R(detail::F::invitation_payload), detail::R(detail::F::invitation_signature),
    detail::S(detail::F::invitation_cosign), detail::R(detail::F::invitation_cosign),
    detail::R(detail::F::handshake), detail::S(detail::F::handshake), detail::R(detail::F::handshake),
    detail::R(detail::F::code_proof), detail::S(detail::F::code_proof), detail::R(detail::F::code_proof),
    detail::L(detail::LS::confirm), detail::R(detail::F::control), detail::S(detail::F::control),
    detail::R(detail::F::prepared), detail::S(detail::F::prepared), detail::L(detail::LS::commit),
    detail::R(detail::F::committed), detail::S(detail::F::committed), detail::L(detail::LS::finish),
};
inline constexpr Script kRecoveryScript{
    detail::S(detail::F::recovery_challenge), detail::R(detail::F::recovery_challenge),
    detail::S(detail::F::recovery_response), detail::R(detail::F::recovery_response),
    detail::L(detail::LS::commit), detail::S(detail::F::committed), detail::R(detail::F::committed),
    detail::L(detail::LS::finish),
};
inline constexpr std::size_t kCompletionScriptSteps = 25;
inline constexpr std::size_t kCodeProofScriptSteps = 28;
inline constexpr std::size_t kRecoveryScriptSteps = 8;

// The scripts must mirror each other: every frame one board sends, in order
// per type, is a frame the other board receives.
constexpr bool scripts_mirror(const Script& a, const Script& b) {
    for (std::uint8_t t = 1; t <= 15; ++t) {
        int a_send = 0, b_recv = 0, b_send = 0, a_recv = 0;
        for (const auto& s : a) {
            if (static_cast<std::uint8_t>(s.frame) != t || s.kind == StepKind::local) continue;
            (s.kind == StepKind::send ? a_send : a_recv) += 1;
        }
        for (const auto& s : b) {
            if (static_cast<std::uint8_t>(s.frame) != t || s.kind == StepKind::local) continue;
            (s.kind == StepKind::send ? b_send : b_recv) += 1;
        }
        if (a_send != b_recv || b_send != a_recv) return false;
    }
    return true;
}
static_assert(scripts_mirror(kInitiatorScript, kResponderScript),
              "pairing scripts must mirror each other");
static_assert(scripts_mirror(kCompletionInitiatorScript, kCompletionResponderScript),
              "completion scripts must mirror each other");
static_assert(scripts_mirror(kCodeProofInitiatorScript, kCodeProofResponderScript),
              "code proof scripts must mirror each other");
static_assert(scripts_mirror(kRecoveryScript, kRecoveryScript),
              "recovery script must mirror itself");

struct Limits {
    bool peer_confirmed_completion{false};
    bool recovery_completion{false};
    std::uint64_t resend_after_ms{3000};
    // Half-duplex radios (review of I-057): after a shared step both boards are
    // ready to send in the same instant. The responder holds each new frame this
    // long (more than one frame's airtime at the bench profile, SF7: up to 0.31 s for the 194-byte invitation)
    // and resends on a shorter interval, so neither the first copies nor the
    // resends collide.
    std::uint64_t responder_turn_delay_ms{600};
    std::uint64_t responder_resend_after_ms{2300};
    std::uint8_t max_sends{4};          // per frame (D-107; was 2 under D-087)
    std::uint64_t attempt_limit_ms{300000};  // D-110 (was 120 s, D-087)
    // D-106 (I-057): the first frame, the candidate "hello", repeats on a slow
    // interval for the whole window, so a board started while the other phone's
    // person is still typing the code still receives it. The two roles use
    // different intervals so half-duplex boards never stay in lockstep and
    // collide on every repeat (review of I-057). 30 sends cover 120 s at 4.3 s.
    std::uint64_t hello_resend_after_ms{5000};            // initiator
    std::uint64_t hello_responder_resend_after_ms{4300};  // responder
    std::uint8_t hello_max_sends{70};  // 70 x 4.3 s covers the 300 s window (D-110)
    // The final exchange is A control 1, B control 1, A control 2, B control 2;
    // B commits once its control 2 is accepted, A once it receives it. A board
    // produces its first control only with final_reserve_ms left, and each later
    // control only with final_step_reserve_ms left, measured to the earlier of
    // its own window and the session's deadlines. So a board that sends a control
    // can still receive the answer it needs, and a board that could not finish
    // fails before the peer can commit (reviews of I-057: late confirmations let
    // the responder commit after the initiator had expired).
    std::uint64_t final_reserve_ms{15000};
    std::uint64_t final_step_reserve_ms{10000};
    // While running, a control frame goes to the radio only with time left for
    // its answer: its first copy with final_first_send_floor_ms (room for that
    // copy and one resend, resend_after_ms later), a resend with
    // final_send_floor_ms (reviews of I-057; a lossless round trip is about 1.4 s). The radio may refuse offers for a
    // while (a transmit hold), so the first copy can go out long after the frame
    // was made.
    std::uint64_t final_first_send_floor_ms{6500};
    // 3 s, not less: a later resend can collide with the peer's held final reply
    // and spend the last send (sixth review of I-057).
    std::uint64_t final_send_floor_ms{3000};
    // I-419 (bench 2026-12-17): a paired board answered the peer's repeats for
    // a fixed 15 s (the runtime's linger) with the radio otherwise idle, before
    // the chat could open. linger_done() ends it as soon as the peer needs
    // nothing more: at once when the peer's last frame was the last one in the
    // exchange, else after this long with nothing heard from the peer (more
    // than two of its repeat intervals, so a lost final frame is still
    // repeated, and answered, first).
    std::uint64_t linger_quiet_ms{7000};
    // I-414: after the person declines, the board sends its abort vote and
    // answers the peer's repeats with it this long, then ends the attempt.
    std::uint64_t decline_linger_ms{15000};
    // I-539: the same after the other board's proof of the code was wrong. Room
    // for three copies of the notice; this board's phone hears of it after.
    std::uint64_t wrong_code_linger_ms{8000};
    // Neither board transmits until this long after it last heard a frame from
    // the peer, so it never answers into the rest of the peer's burst (a simple
    // stand-in for listen-before-talk; review of I-057). 0 disables.
    std::uint64_t quiet_after_rx_ms{500};
    bool direct_completion{false};
    // I-539: a chat by code (frame version 4). The coordinator's `code` is then
    // this attempt's random number, never the code the person typed.
    bool code_proof{false};
    // Version 4 takes a later frame only once the peer's hello was heard, so an
    // offer repeats long enough for a few more hellos.
    std::uint8_t code_offer_max_sends{12};
    // I-255: at most one script step per service() call. Each produce, consume
    // or local step can be a durable save (the commit is about 38 NVS writes),
    // and the board's main task also answers the phone. Splitting the steps over
    // calls lets it answer between them. The script and frames are unchanged.
    bool one_step_per_service{false};
    // I-463: other traffic may use the radio between this board's repeats once
    // the exchange has stood still this long: nothing heard from the peer and
    // no new frame sent. Longer than three of the peer's repeat intervals, so
    // a lost frame is repeated and answered first.
    std::uint64_t room_after_ms{10000};
};

enum class Outcome : std::uint8_t { running, paired, failed };
enum class FailReason : std::uint8_t {
    none, adapter_refused, local_failed, expired,
    frame_store_full, bad_state,
    declined,       // I-414: this board's person declined the reviewed chat
    peer_declined,  // I-414: the other board's signed abort vote arrived
    wrong_code,     // I-539: the two boards did not have the same code
};

enum class PeerDecline : std::uint8_t { none, valid, forged };

namespace detail {
// I-414: an adapter that can check a received prepared frame for the peer's
// signed abort vote: PeerDecline::none (not an abort), valid, or forged (not
// signed for this pairing: dropped, so it is checked once). Adapters without
// it never see one.
template <class A, class = void>
struct has_peer_declined : std::false_type {};
template <class A>
struct has_peer_declined<A, decltype(void(std::declval<A&>().peer_declined(static_cast<const std::uint8_t*>(nullptr))))>
    : std::true_type {};
// I-539: an adapter whose code_proof frame can be read and still not prove the
// code. Adapters without it never carry one.
template <class A, class = void>
struct has_wrong_code : std::false_type {};
template <class A>
struct has_wrong_code<A, decltype(void(std::declval<A&>().wrong_code()))> : std::true_type {};
}  // namespace detail

template <class Adapter>
class PairingCoordinator final {
public:
    static constexpr std::size_t kSlots = 16;

    PairingCoordinator(Adapter& adapter, bool initiator, std::uint32_t code,
                       Limits limits = {})
        : adapter_(adapter), initiator_(initiator),
          own_(limits.recovery_completion ? kRecoveryScript : limits.code_proof ?
                (initiator ? kCodeProofInitiatorScript : kCodeProofResponderScript) : limits.peer_confirmed_completion ?
                (initiator ? kCompletionInitiatorScript : kCompletionResponderScript) :
                (initiator ? kInitiatorScript : kResponderScript)),
          peer_(limits.recovery_completion ? kRecoveryScript : limits.code_proof ?
                (initiator ? kCodeProofResponderScript : kCodeProofInitiatorScript) : limits.peer_confirmed_completion ?
                (initiator ? kCompletionResponderScript : kCompletionInitiatorScript) :
                (initiator ? kResponderScript : kInitiatorScript)),
          script_steps_(limits.recovery_completion ? kRecoveryScriptSteps :
                        limits.code_proof ? kCodeProofScriptSteps :
                        limits.peer_confirmed_completion ? kCompletionScriptSteps : kLegacyScriptSteps),
          code_(limits.code_proof ? (initiator ? kInitiatorTag : 0) | (code & (kInitiatorTag - 1)) : code),
          limits_(limits) {}
    PairingCoordinator(const PairingCoordinator&) = delete;
    PairingCoordinator& operator=(const PairingCoordinator&) = delete;

    // The owner has already started the session for this request.
    bool begin(std::uint64_t now_ms) {
        if (begun_ || !routing_valid(code_, version()) || limits_.max_sends == 0 || limits_.hello_max_sends == 0 ||
            (limits_.code_proof && (!limits_.direct_completion || limits_.recovery_completion)) ||
            (limits_.direct_completion && !limits_.peer_confirmed_completion && !limits_.recovery_completion)) {
            return fail(FailReason::bad_state);
        }
        begun_ = true;
        start_ms_ = now_ms;
        return true;
    }

    // Received radio bytes. Other traffic and other attempts are ignored.
    void on_receive(const std::uint8_t* data, std::size_t size) {
        if (outcome_ == Outcome::failed || !begun_) return;
        Frame f{};
        if (limits_.code_proof) {
            if (!routed(data, size, f)) return;
        } else if (decode(data, size, code_, f, version()) != DecodeResult::ok) {
            return;
        }
        heard_ = true;  // stamped with the time at the next service()
        for (std::size_t i = 0; i < consumed_count_; ++i) {
            if (same(consumed_[i], f)) {  // peer repeats: it missed our reply
                answer_repeat(f.type, consumed_[i].instance);
                return;
            }
        }
        if (outcome_ != Outcome::running) return;
        for (std::size_t i = 0; i < inbox_count_; ++i) {
            if (same(inbox_[i], f)) return;  // duplicate still waiting
        }
        if (inbox_count_ == kSlots) { (void)fail(FailReason::frame_store_full); return; }
        store(inbox_[inbox_count_++], f, 0);
    }

    // Advance the script and return a frame to transmit now, if any.
    bool service(std::uint64_t now_ms, FrameBuffer& out, std::size_t& out_size) {
        out_size = 0;
        if (outcome_ == Outcome::failed || !begun_) return false;
        if (outcome_ == Outcome::running &&
            (now_ms < start_ms_ || now_ms - start_ms_ >= limits_.attempt_limit_ms)) {
            return fail(FailReason::expired);
        }
        now_ms_ = now_ms;
        if (outcome_ == Outcome::running && !advance(now_ms)) return false;
        if (heard_) { heard_ = false; heard_ms_ = now_ms; heard_any_ = true; }
        if (heard_any_ && now_ms - heard_ms_ < limits_.quiet_after_rx_ms) return false;  // wait for quiet
        return transmit(now_ms, out, out_size);
    }

    // Reports what the radio did with the frame the last service() offered.
    // Only an accepted frame counts against max_sends (D-087); a refused or
    // held frame is offered again on a later service().
    void sent(bool accepted, std::uint64_t now_ms) {
        if (offered_ == 0) return;
        const auto offered = offered_;
        offered_ = 0;
        if (!accepted) return;
        auto& o = sent_[offered - 1];
        last_accepted_ = {offered, o.last_ms, o.wait_ms, now_ms,
                          static_cast<std::uint8_t>(o.sends + 1), offered_budget_};
        if (o.sends == 0) new_frame_ms_ = now_ms;
        ++o.sends;
        o.last_ms = now_ms;
        o.wait_ms = interval(o);
        o.due = false;
        o.retry_unsent = false;
    }

    // Take back the most recently accepted copy once, when the caller knows it
    // was discarded before transmission. A refused offer leaves that copy alone.
    // Any offer made before the correction must be recomputed on the next service.
    bool unsent() {
        if (last_accepted_.index == 0 || outcome_ == Outcome::failed) return false;
        auto& o = sent_[last_accepted_.index - 1];
        --o.sends;
        o.last_ms = last_accepted_.previous_ms;
        o.wait_ms = last_accepted_.previous_wait_ms;
        o.due = !o.received;
        o.retry_unsent = o.due;
        last_accepted_ = {};
        offered_ = 0;
        return true;
    }

    // Query only the exact most recently accepted queue copy. The caller must
    // still own that unlaunched entry; no offer, script step or refund occurs.
    // In particular sends==1 is not a resend: its pre-increment floor is saved.
    bool queued_launch_allowed(std::uint64_t now_ms) {
        if (!begun_ || outcome_ == Outcome::failed || last_accepted_.index == 0 ||
            now_ms < start_ms_ || now_ms < now_ms_ ||
            now_ms < last_launch_check_ms_ || now_ms < last_accepted_.accepted_ms) return false;
        last_launch_check_ms_ = now_ms;  // monotonic observation watermark only
        const auto& copy = last_accepted_;
        const auto& frame = sent_[copy.index - 1];
        if (frame.sends != copy.sends || frame.received || heard_ ||
            (heard_any_ && now_ms - heard_ms_ < limits_.quiet_after_rx_ms) ||
            now_ms - start_ms_ >= limits_.attempt_limit_ms ||
            !copy.budget.valid || now_ms < copy.budget.checked_ms) return false;
        const auto used = now_ms - copy.budget.checked_ms;
        if (used >= copy.budget.left_ms) return false;
        auto left = copy.budget.left_ms - used;
        if (outcome_ == Outcome::running) {
            std::uint64_t live = 0;
            if (!remaining(now_ms, live) || live == 0) return false;
            if (live < left) left = live;
        }
        // After public commit the adapter can retire its completion budget.
        // Only this copy's aged original live window survives for the linger.
        return left >= copy.budget.floor_ms;
    }

    Outcome outcome() const { return outcome_; }
    // A frame of this attempt arrived from the other board.
    bool heard_peer() const { return heard_ || heard_any_; }
    // I-419: true once a paired board may stop answering the peer's repeats.
    bool linger_done(std::uint64_t now_ms) const {
        if (outcome_ != Outcome::paired) return false;
        if (peer_needs_nothing()) return true;
        const auto last = heard_any_ && heard_ms_ > paired_ms_ ? heard_ms_ : paired_ms_;
        return now_ms >= last && now_ms - last >= limits_.linger_quiet_ms;
    }
    // I-463: true while other traffic may go between this board's repeats: no
    // peer heard yet (only the hello repeats), or the exchange stands still,
    // because a person is reviewing or the other board is gone. False again
    // with the next frame from the peer or the next new frame to it.
    bool leaves_room(std::uint64_t now_ms) const {
        if (outcome_ != Outcome::running || !begun_) return false;
        if (heard_) return false;
        if (!heard_any_) return true;
        if (declining_ || unsent_pending()) return false;
        const auto last = heard_ms_ > new_frame_ms_ ? heard_ms_ : new_frame_ms_;
        return now_ms >= last && now_ms - last >= limits_.room_after_ms;
    }
    FailReason reason() const { return reason_; }
    std::size_t step() const { return step_; }
    static constexpr std::size_t steps() { return kScriptSteps; }

private:
    struct Stored {
        FrameType type{};
        std::uint8_t instance{};  // 1-based count of this type from the peer
        std::uint8_t size{};
        std::array<std::uint8_t, kMaxPayloadBytes> payload{};
    };
    struct Outgoing {
        FrameType type{};
        std::uint8_t instance{};  // 1-based count of this type we sent
        FrameBuffer bytes{};
        std::size_t size{};
        std::uint8_t sends{};
        std::uint64_t last_ms{};
        std::uint64_t created_ms{};
        bool due{};
        bool received{};
        bool retry_unsent{};
        std::uint64_t wait_ms{};  // until the next timed resend          // the peer's later frames prove it has this one               // resend requested by a peer repeat
    };

    struct LaunchBudget {
        std::uint64_t checked_ms{};
        std::uint64_t left_ms{};
        std::uint64_t floor_ms{};
        bool valid{};
    };

    struct AcceptedSend {
        std::size_t index{};
        std::uint64_t previous_ms{};
        std::uint64_t previous_wait_ms{};
        std::uint64_t accepted_ms{};
        std::uint8_t sends{};
        LaunchBudget budget{};
    };

    // D-106: the candidate hello uses its own limits; every other frame keeps D-087.
    std::uint8_t cap(const Outgoing& o) const {
        if (limits_.code_proof && o.type == FrameType::offer) return limits_.code_offer_max_sends;
        return o.type == FrameType::candidate ? limits_.hello_max_sends : limits_.max_sends;
    }
    std::uint64_t interval(const Outgoing& o) const {
        if (o.type != FrameType::candidate) {
            return initiator_ ? limits_.resend_after_ms : limits_.responder_resend_after_ms;
        }
        return initiator_ ? limits_.hello_resend_after_ms : limits_.hello_responder_resend_after_ms;
    }

    // Version 4: whether a received frame belongs to this attempt. The first
    // hello of the other role names the peer; later frames carry the tag made
    // of both hellos.
    bool routed(const std::uint8_t* data, std::size_t size, Frame& out) {
        std::uint32_t tag = 0;
        if (decode_any(data, size, tag, out, version()) != DecodeResult::ok) return false;
        if (out.type != FrameType::candidate) return have_peer_tag_ && tag == frame_tag();
        if (((tag & kInitiatorTag) != 0) == initiator_) return false;
        if (have_peer_tag_ && tag != peer_tag_) return restarted(out, tag);
        have_peer_tag_ = true;
        peer_tag_ = tag;
        return true;
    }
    // The peer's person started again before it answered anything: the same
    // board says hello with a new number. Our frames go to that new attempt.
    bool restarted(const Frame& hello, std::uint32_t tag) {
        if (outcome_ != Outcome::running || declining_ || consumed_count_ + inbox_count_ != 1 ||
            !same(consumed_count_ == 1 ? consumed_[0] : inbox_[0], hello)) return false;
        peer_tag_ = tag;
        for (std::size_t k = 0; k < sent_count_; ++k) {
            if (sent_[k].type != FrameType::candidate) sent_[k].sends = 0;
        }
        last_accepted_ = {};
        offered_ = 0;
        return true;
    }
    std::uint32_t frame_tag() const {
        return initiator_ ? attempt_tag(code_, peer_tag_) : attempt_tag(peer_tag_, code_);
    }

    static bool same(const Stored& s, const Frame& f) {
        if (s.type != f.type || s.size != f.size) return false;
        for (std::size_t i = 0; i < f.size; ++i) {
            if (s.payload[i] != f.payload[i]) return false;
        }
        return true;
    }
    static void store(Stored& s, const Frame& f, std::uint8_t instance) {
        s.type = f.type;
        s.instance = instance;
        s.size = static_cast<std::uint8_t>(f.size);
        for (std::size_t i = 0; i < f.size; ++i) s.payload[i] = f.payload[i];
    }

    // The peer repeated its `instance`-th frame of `type`. In its script, find
    // the receive it is blocked on after that send, and mark our frame due.
    void answer_repeat(FrameType type, std::uint8_t instance) {
        int seen = 0;
        std::size_t at = script_steps_;
        for (std::size_t i = 0; i < script_steps_; ++i) {
            if (peer_[i].kind == StepKind::send && peer_[i].frame == type &&
                ++seen == instance) { at = i; break; }
        }
        if (at == script_steps_) return;
        for (std::size_t i = at + 1; i < script_steps_; ++i) {
            if (peer_[i].kind != StepKind::receive) continue;
            const auto wanted = peer_[i].frame;
            std::uint8_t index = 0;
            for (std::size_t j = 0; j <= i; ++j) {
                if (peer_[j].kind == StepKind::receive && peer_[j].frame == wanted) ++index;
            }
            for (std::size_t k = 0; k < sent_count_; ++k) {
                // Hellos repeat on their own timer until proven received, and a
                // frame the peer has proven it received needs no answer: both
                // would only echo repeats back and forth (review of I-057).
                if (sent_[k].type == FrameType::candidate || sent_[k].received) continue;
                if (sent_[k].type == wanted && sent_[k].instance == index) {
                    sent_[k].due = true;
                }
            }
            return;
        }
    }

    // Index in `script` of the instance-th step of `kind` for `type`, or kScriptSteps.
    std::size_t position(const Script& script, StepKind kind, FrameType type,
                                std::uint8_t instance) const {
        std::uint8_t seen = 0;
        for (std::size_t i = 0; i < script_steps_; ++i) {
            if (script[i].kind == kind && script[i].frame == type && ++seen == instance) return i;
        }
        return script_steps_;
    }

    // We consumed the peer's instance-th frame of `type`. Every frame of ours the
    // peer's script receives before sending that one has arrived.
    void mark_received(FrameType type, std::uint8_t instance) {
        const auto sent_at = position(peer_, StepKind::send, type, instance);
        for (std::size_t k = 0; k < sent_count_; ++k) {
            auto& o = sent_[k];
            if (position(peer_, StepKind::receive, o.type, o.instance) < sent_at) {
                o.received = true;
                o.due = false;  // an answer queued before the proof is no longer needed
                o.retry_unsent = false;
            }
        }
    }

    // Time left before this board or its session refuses.
    bool remaining(std::uint64_t now_ms, std::uint64_t& out) {
        const auto used = now_ms - start_ms_;
        out = used >= limits_.attempt_limit_ms ? 0 : limits_.attempt_limit_ms - used;
        std::uint64_t session = 0;
        if (!adapter_.remaining_ms(now_ms, session)) return false;
        if (session < out) out = session;
        return true;
    }

    bool sent_any(FrameType type) const {
        for (std::size_t k = 0; k < sent_count_; ++k) {
            if (sent_[k].type == type) return true;
        }
        return false;
    }

    bool unsent_pending() const {
        for (std::size_t k = 0; k < sent_count_; ++k) {
            if (sent_[k].sends == 0) return true;
        }
        return false;
    }

    // I-414: a prepared frame from the peer that is its signed abort vote for
    // this pairing ends the attempt at once (before or after this board's vote).
    bool peer_declined_now() {
        if constexpr (detail::has_peer_declined<Adapter>::value) {
            for (std::size_t i = 0; i < inbox_count_;) {
                if (inbox_[i].type != FrameType::prepared) { ++i; continue; }
                const PeerDecline seen = adapter_.peer_declined(inbox_[i].payload.data());
                if (seen == PeerDecline::valid) return true;
                if (seen == PeerDecline::forged) {
                    for (std::size_t j = i + 1; j < inbox_count_; ++j) inbox_[j - 1] = inbox_[j];
                    --inbox_count_;
                    continue;
                }
                ++i;
            }
        }
        return false;
    }

    // I-414: the person declined: the abort vote goes in place of this board's
    // prepared frame, and repeats of the peer are answered with it until the
    // linger ends. I-539: so does the notice of a wrong code, in place of this
    // board's proof.
    bool tell_and_end(FrameType type, FailReason reason, std::uint64_t linger_ms, std::uint64_t now_ms) {
        if (sent_count_ == kSlots) return fail(FailReason::frame_store_full);
        std::array<std::uint8_t, kMaxPayloadBytes> payload{};
        if (!adapter_.produce(type, payload.data())) return fail(reason);
        auto& o = sent_[sent_count_];
        o = {};
        o.type = type;
        o.created_ms = now_ms;
        for (std::size_t k = 0; k < sent_count_; ++k) {
            if (sent_[k].type == type) ++o.instance;
        }
        ++o.instance;
        if (!encode(type, code_, payload.data(), payload_bytes(type), o.bytes, o.size, version())) {
            return fail(FailReason::bad_state);
        }
        ++sent_count_;
        declining_ = true;
        ending_reason_ = reason;
        decline_until_ms_ = now_ms + linger_ms;
        return true;
    }

    bool advance(std::uint64_t now_ms) {
        if (declining_) return now_ms >= decline_until_ms_ ? fail(ending_reason_) : true;
        while (step_ < script_steps_) {
            const Step& st = own_[step_];
            if (limits_.direct_completion && st.frame == FrameType::prepared && peer_declined_now())
                return fail(FailReason::peer_declined);
            if (limits_.direct_completion && !direct_consent_passed_ && st.frame == FrameType::prepared) {
                // Both roles wait before touching their first Prepared. In
                // particular the responder can review before receiving A's vote.
                if (unsent_pending()) return true;
                std::uint64_t left = 0;
                if (!remaining(now_ms, left)) return fail(FailReason::local_failed);
                if (left < limits_.final_step_reserve_ms) return fail(FailReason::expired);
                const auto consent = adapter_.local(LocalStep::direct_consent, now_ms);
                if (consent == LocalResult::declined)
                    return tell_and_end(FrameType::prepared, FailReason::declined, limits_.decline_linger_ms, now_ms);
                if (consent == LocalResult::pending) return true;
                if (consent != LocalResult::done) return fail(FailReason::local_failed);
                direct_consent_passed_ = true;
            }
            if (st.kind == StepKind::send) {
                if (sent_count_ == kSlots) return fail(FailReason::frame_store_full);
                if (final_frame(st.frame)) {
                    std::uint64_t left = 0;
                    if (!remaining(now_ms, left)) return fail(FailReason::local_failed);
                    const auto need = sent_any(FrameType::control) ? limits_.final_step_reserve_ms
                                                                   : limits_.final_reserve_ms;
                    if (left < need) return fail(FailReason::expired);  // too late for both boards
                }
                std::array<std::uint8_t, kMaxPayloadBytes> payload{};
                if (!adapter_.produce(st.frame, payload.data())) {
                    return fail(FailReason::adapter_refused);
                }
                auto& o = sent_[sent_count_];
                o = {};
                o.type = st.frame;
                o.created_ms = now_ms;
                for (std::size_t k = 0; k < sent_count_; ++k) {
                    if (sent_[k].type == st.frame) ++o.instance;
                }
                ++o.instance;
                if (!encode(st.frame, code_, payload.data(), payload_bytes(st.frame),
                            o.bytes, o.size, version())) {
                    return fail(FailReason::bad_state);
                }
                ++sent_count_;
                ++step_;
                if (limits_.one_step_per_service) return true;
                continue;
            }
            if (st.kind == StepKind::receive) {
                // Our pending frames go out before we act on the peer's.
                if (unsent_pending()) return true;
                std::size_t found = inbox_count_;
                for (std::size_t i = 0; i < inbox_count_; ++i) {
                    if (inbox_[i].type == st.frame) { found = i; break; }
                }
                if (found == inbox_count_) return true;  // wait
                Stored got = inbox_[found];
                for (std::size_t i = found + 1; i < inbox_count_; ++i) inbox_[i - 1] = inbox_[i];
                --inbox_count_;
                if (!adapter_.consume(st.frame, got.payload.data())) {
                    return fail(FailReason::adapter_refused);
                }
                if (consumed_count_ == kSlots) return fail(FailReason::frame_store_full);
                got.instance = 1;
                for (std::size_t k = 0; k < consumed_count_; ++k) {
                    if (consumed_[k].type == got.type) ++got.instance;
                }
                consumed_[consumed_count_++] = got;
                mark_received(got.type, got.instance);
                ++step_;
                if constexpr (detail::has_wrong_code<Adapter>::value) {
                    // The initiator learns it first and still owes a frame: it
                    // tells the other board. The responder just ends.
                    if (st.frame == FrameType::code_proof && adapter_.wrong_code()) {
                        if (!initiator_) return fail(FailReason::wrong_code);
                        return tell_and_end(FrameType::code_proof, FailReason::wrong_code,
                                            limits_.wrong_code_linger_ms, now_ms);
                    }
                }
                if (limits_.one_step_per_service) return true;
                continue;
            }
            // Every produced frame is accepted by the radio at least once before
            // a local step; in particular the final control goes out before commit.
            if (unsent_pending()) return true;
            const auto r = adapter_.local(st.local, now_ms);
            if (r == LocalResult::pending) return true;
            if (r == LocalResult::failed) return fail(FailReason::local_failed);
            ++step_;
            if (limits_.one_step_per_service && step_ < script_steps_) return true;
        }
        outcome_ = Outcome::paired;
        paired_ms_ = now_ms;
        return true;
    }

    // I-419: this board's last frame step received the peer's last frame step
    // (a send). The peer then had everything before it sent that frame, and
    // waits for nothing from this board.
    bool peer_needs_nothing() const {
        const auto last_frame = [this](const Script& script) {
            for (std::size_t i = script_steps_; i-- > 0;)
                if (script[i].kind != StepKind::local) return script[i].kind;
            return StepKind::local;
        };
        return last_frame(own_) == StepKind::receive && last_frame(peer_) == StepKind::send;
    }

    bool transmit(std::uint64_t now_ms, FrameBuffer& out, std::size_t& out_size) {
        // 1. First sends, in order.
        for (std::size_t k = 0; k < sent_count_; ++k) {
            if (sent_[k].sends != 0) continue;
            if (!initiator_ && now_ms - sent_[k].created_ms < limits_.responder_turn_delay_ms) {
                return false;  // the responder's turn has not come yet
            }
            return offer(k, out, out_size);
        }
        // 2. Frames the peer asked for by repeating.
        for (std::size_t k = 0; k < sent_count_; ++k) {
            auto& o = sent_[k];
            if (!o.due) continue;
            if (o.sends < cap(o)) return offer(k, out, out_size);
            o.due = false;
        }
        if (outcome_ != Outcome::running) return false;
        // 3. Repeat every frame the peer has not proved it received, on the resend
        //    interval. Once every send is used, keep listening: the peer's person may still be
        //    reviewing. The request window (attempt_limit_ms) ends the attempt.
        for (std::size_t k = 0; k < sent_count_; ++k) {
            auto& o = sent_[k];
            if (o.received || o.sends >= cap(o)) continue;
            if (now_ms - o.last_ms >= o.wait_ms) {
                return offer(k, out, out_size);
            }
        }
        return false;
    }

    // Offers a frame to the caller. It counts as a send only when the caller
    // reports that the radio accepted it (sent(true, ...)); D-087.
    bool offer(std::size_t k, FrameBuffer& out, std::size_t& out_size) {
        const auto& o = sent_[k];
        const bool final = final_frame(o.type);
        const auto floor = final ? (o.sends == 0 ? limits_.final_first_send_floor_ms
                                                : limits_.final_send_floor_ms) : 0;
        LaunchBudget budget{};
        if (outcome_ == Outcome::running) {
            std::uint64_t left = 0;
            const bool live = remaining(now_ms_, left);
            if (final && (!live || left < floor)) return false;
            budget = {now_ms_, left, floor, live && left != 0};
            if (final) {
                final_budget_checked_ms_ = now_ms_;
                final_budget_left_ms_ = left;
            }
        } else if (final && now_ms_ >= final_budget_checked_ms_) {
            // A paired reply can use only the last observed live window.
            const auto used = now_ms_ - final_budget_checked_ms_;
            if (used < final_budget_left_ms_) {
                budget = {now_ms_, final_budget_left_ms_ - used, floor, true};
            }
            if (o.retry_unsent && (!budget.valid || budget.left_ms < floor)) return false;
        } else if (final && o.retry_unsent) {
            return false;
        }
        offered_budget_ = budget;
        out = o.bytes;
        // Version 4: the tag as it is now (the peer may have started again).
        if (limits_.code_proof && o.type != FrameType::candidate) put_routing(frame_tag(), out);
        out_size = o.size;
        offered_ = k + 1;
        return true;
    }

    bool fail(FailReason reason) {
        // A paired result is final; later problems only stop the answers.
        if (outcome_ == Outcome::running) { outcome_ = Outcome::failed; reason_ = reason; }
        return false;
    }

    static bool final_frame(FrameType type) {
        return type == FrameType::control || type == FrameType::prepared || type == FrameType::committed;
    }
    std::uint8_t version() const {
        if (limits_.code_proof) return kCodeProofVersion;
        if (limits_.direct_completion) return kDirectCompletionVersion;
        return limits_.peer_confirmed_completion || limits_.recovery_completion ? kCompletionVersion : kVersion;
    }

    Adapter& adapter_;
    bool initiator_;
    const Script& own_;
    const Script& peer_;
    const std::size_t script_steps_;
    std::uint32_t code_;
    Limits limits_;
    std::size_t step_{0};
    std::array<Stored, kSlots> inbox_{};
    std::size_t inbox_count_{0};
    std::array<Stored, kSlots> consumed_{};
    std::size_t consumed_count_{0};
    std::array<Outgoing, kSlots> sent_{};
    std::size_t sent_count_{0};
    std::size_t offered_{0};  // 1-based index of the frame last offered
    AcceptedSend last_accepted_{};
    LaunchBudget offered_budget_{};
    std::uint64_t last_launch_check_ms_{0};
    std::uint64_t final_budget_checked_ms_{0};
    std::uint64_t final_budget_left_ms_{0};
    std::uint64_t start_ms_{0};
    bool heard_{false}, heard_any_{false};
    std::uint64_t now_ms_{0};  // of the current service()
    std::uint64_t heard_ms_{0};
    std::uint64_t new_frame_ms_{0};  // I-463: first copy of our newest frame
    bool begun_{false};
    bool direct_consent_passed_{};
    std::uint64_t paired_ms_{0};  // I-419
    bool declining_{};  // I-414, I-539: telling the peer, then ending
    FailReason ending_reason_{FailReason::none};
    bool have_peer_tag_{false};  // I-539: the peer's hello was heard
    std::uint32_t peer_tag_{0};
    std::uint64_t decline_until_ms_{0};
    Outcome outcome_{Outcome::running};
    FailReason reason_{FailReason::none};
};

}  // namespace opentrail::protocol::pairing
