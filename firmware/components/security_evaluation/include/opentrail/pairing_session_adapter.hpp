#pragma once
// Connects the LoRa pairing coordinator (protocol/pairing_coordinator.hpp) to
// the enrollment session (V1 F5, step R2a; plan:
// docs/security/F5-R2-BOARD-PAIRING-PLAN.md).
//
// It converts session values to and from the exact frame payloads, with
// explicit little-endian fields (never object layout), and drives the local
// steps through the session's review observer:
//   review  - own key page, press; peer key page, press; then the offer.
//   confirm - transcript confirmation page, press.
//   commit  - durable commit, then ready.
// Every received payload is untrusted; the session authenticates it. This
// adapter adds no trust decision and holds no private key.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/enrollment_candidate_session.hpp"
#include "opentrail/pairing_coordinator.hpp"

namespace opentrail::security_evaluation {

namespace pairing_codec {
using protocol::pairing::FrameType;
using protocol::pairing::payload_bytes;

class Writer {
public:
    explicit Writer(std::uint8_t* out) : out_(out) {}
    template <class T> void number(T v) {
        for (std::size_t i = 0; i < sizeof(T); ++i) {
            out_[at_++] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(v) >> (8 * i));
        }
    }
    template <std::size_t N> void bytes(const std::array<std::uint8_t, N>& v) {
        for (auto b : v) out_[at_++] = b;
    }
    std::size_t size() const { return at_; }
private:
    std::uint8_t* out_;
    std::size_t at_{0};
};
class Reader {
public:
    explicit Reader(const std::uint8_t* in) : in_(in) {}
    template <class T> void number(T& v) {
        std::uint64_t x = 0;
        for (std::size_t i = 0; i < sizeof(T); ++i) x |= static_cast<std::uint64_t>(in_[at_++]) << (8 * i);
        v = static_cast<T>(x);
    }
    template <std::size_t N> void bytes(std::array<std::uint8_t, N>& v) {
        for (auto& b : v) b = in_[at_++];
    }
    std::size_t size() const { return at_; }
private:
    const std::uint8_t* in_;
    std::size_t at_{0};
};

inline std::size_t put(std::uint8_t* out, const EvaluationEnrollmentCandidate& v) {
    Writer w(out); w.number(v.version); w.number(v.profile); w.bytes(v.public_identity); return w.size();
}
inline std::size_t get(const std::uint8_t* in, EvaluationEnrollmentCandidate& v) {
    Reader r(in); r.number(v.version); r.number(v.profile); r.bytes(v.public_identity); return r.size();
}
inline void put_context(Writer& w, const EnrollmentPossessionContext& c) {
    w.bytes(c.boot); w.number(c.generation); w.number(c.request);
}
inline void get_context(Reader& r, EnrollmentPossessionContext& c) {
    r.bytes(c.boot); r.number(c.generation); r.number(c.request);
}
inline std::size_t put(std::uint8_t* out, const EvaluationEnrollmentOffer& v) {
    Writer w(out);
    w.number(v.version); w.number(static_cast<std::uint8_t>(v.role)); w.number(v.group);
    w.bytes(v.session_identity); put_context(w, v.context); w.bytes(v.challenge);
    return w.size();
}
inline std::size_t get(const std::uint8_t* in, EvaluationEnrollmentOffer& v) {
    Reader r(in); std::uint8_t role = 0;
    r.number(v.version); r.number(role); v.role = static_cast<InvitationRole>(role); r.number(v.group);
    r.bytes(v.session_identity); get_context(r, v.context); r.bytes(v.challenge);
    return r.size();
}
inline std::size_t put(std::uint8_t* out, const EvaluationEnrollmentClockMark& v) {
    Writer w(out); w.number(v.version); put_context(w, v.context); w.number(v.now_ms); return w.size();
}
inline std::size_t get(const std::uint8_t* in, EvaluationEnrollmentClockMark& v) {
    Reader r(in); r.number(v.version); get_context(r, v.context); r.number(v.now_ms); return r.size();
}
inline std::size_t put(std::uint8_t* out, const HandshakeFrame& v) {
    Writer w(out); w.number(v.version); w.number(v.step); w.number(v.payload_bytes);
    for (auto b : v.payload) w.number(static_cast<std::uint8_t>(b));
    return w.size();
}
inline std::size_t get(const std::uint8_t* in, HandshakeFrame& v) {
    Reader r(in); r.number(v.version); r.number(v.step); r.number(v.payload_bytes);
    for (auto& b : v.payload) { std::uint8_t x = 0; r.number(x); b = x; }
    return r.size();
}
inline std::size_t put(std::uint8_t* out, const EvaluationRecord& v) {
    Writer w(out); w.number(v.group); w.number(v.counter); w.number(v.epoch);
    w.bytes(v.sender); w.bytes(v.recipient);
    for (auto b : v.ciphertext) w.number(static_cast<std::uint8_t>(b));
    return w.size();
}
inline std::size_t get(const std::uint8_t* in, EvaluationRecord& v) {
    Reader r(in); r.number(v.group); r.number(v.counter); r.number(v.epoch);
    r.bytes(v.sender); r.bytes(v.recipient);
    for (auto& b : v.ciphertext) { std::uint8_t x = 0; r.number(x); b = x; }
    return r.size();
}
}  // namespace pairing_codec

class PairingSessionAdapter final {
public:
    using FrameType = protocol::pairing::FrameType;
    using LocalStep = protocol::pairing::LocalStep;
    using LocalResult = protocol::pairing::LocalResult;

    enum class Prompt : std::uint8_t { none, own_key, peer_key, transcript };

    // outer_deadline_ms: the deadline of the original phone request this attempt
    // started from, on the session's authority clock (review of I-057: the board
    // can start after the phone request was admitted, so the session's own copy
    // of the request ends later). 0: none beyond the session's.
    explicit PairingSessionAdapter(EnrollmentCandidateSession& session, std::uint64_t outer_deadline_ms = 0)
        : session_(session), outer_deadline_ms_(outer_deadline_ms) {
        session_.set_pairing_outer_deadline(outer_deadline_ms);
    }
    PairingSessionAdapter(const PairingSessionAdapter&) = delete;
    PairingSessionAdapter& operator=(const PairingSessionAdapter&) = delete;

    bool recovery_mode() const { return session_.pairing_recovery(); }

    bool produce(FrameType t, std::uint8_t* out) {
        using namespace pairing_codec;
        switch (t) {
            case FrameType::candidate: {
                EvaluationEnrollmentCandidate v{};
                return session_.export_candidate(v) && fits(t, put(out, v));
            }
            case FrameType::offer:
                return have_local_offer_ && fits(t, put(out, local_offer_));
            case FrameType::possession: {
                std::array<std::uint8_t, 64> sig{};
                if (!have_peer_offer_ || !session_.prepare_possession(peer_offer_, sig)) return false;
                copy(sig, out);
                return true;
            }
            case FrameType::clock_mark: {
                EvaluationEnrollmentClockMark v{};
                return session_.clock_mark(v) && fits(t, put(out, v));
            }
            case FrameType::invitation_payload:
                if (!session_.issue_invitation(invitation_)) return false;
                have_payload_ = have_signature_ = true;
                copy(invitation_.payload, out);
                return true;
            case FrameType::invitation_signature:
                if (!have_signature_) return false;
                copy(invitation_.signature, out);
                return true;
            case FrameType::invitation_cosign: {
                std::array<std::uint8_t, 64> sig{};
                if (!have_payload_ || !have_signature_ || !session_.sign_invitation(invitation_, sig)) return false;
                copy(sig, out);
                return true;
            }
            case FrameType::handshake: {
                HandshakeFrame v{};
                return session_.next_handshake(v) && fits(t, put(out, v));
            }
            case FrameType::control: {
                EvaluationRecord v{};
                return session_.next_control(v) && fits(t, put(out, v));
            }
            case FrameType::prepared:
            case FrameType::committed: {
                PairingCompletionReceipt receipt{};
                // I-414: a declined chat sends its signed abort vote in place of prepared.
                const auto kind = t == FrameType::committed ? PairingCompletionKind::committed :
                                  session_.direct_declined() ? PairingCompletionKind::aborted :
                                                               PairingCompletionKind::prepared;
                if (!session_.export_pairing_receipt(kind, receipt)) return false;
                copy(receipt, out);
                return true;
            }
            case FrameType::recovery_challenge: {
                std::array<std::uint8_t,48> challenge{};
                if (!session_.export_pairing_challenge(challenge)) return false;
                copy(challenge, out);
                return true;
            }
            case FrameType::recovery_response: {
                std::array<std::uint8_t,164> response{};
                if (!session_.export_pairing_recovery_response(response)) return false;
                copy(response, out);
                return true;
            }
            case FrameType::code_proof: {
                EnrollmentCandidateSession::CodeProofPayload proof{};
                if (!session_.export_code_proof(proof)) return false;
                copy(proof, out);
                return true;
            }
            case FrameType::status:
                return false;  // not used during pairing
        }
        return false;
    }

    // I-414: a received prepared frame that is the other board's signed abort
    // vote for exactly this pairing (checked by the session).
    opentrail::protocol::pairing::PeerDecline peer_declined(const std::uint8_t* in) {
        using opentrail::protocol::pairing::PeerDecline;
        PairingCompletionReceipt receipt{};
        copy(in, receipt);
        if (receipt[1] != static_cast<std::uint8_t>(PairingCompletionKind::aborted)) return PeerDecline::none;
        return session_.receive_peer_decline(receipt) ? PeerDecline::valid : PeerDecline::forged;
    }

    // I-539: the last code_proof frame showed the other board has another code.
    bool wrong_code() const { return session_.wrong_code(); }

    bool consume(FrameType t, const std::uint8_t* in) {
        using namespace pairing_codec;
        switch (t) {
            case FrameType::candidate: {
                EvaluationEnrollmentCandidate v{};
                return fits(t, get(in, v)) && session_.receive_candidate(v);
            }
            case FrameType::offer:
                if (have_peer_offer_) return false;
                have_peer_offer_ = fits(t, get(in, peer_offer_));
                return have_peer_offer_;
            case FrameType::possession: {
                std::array<std::uint8_t, 64> sig{};
                copy(in, sig);
                return session_.accept_possession(sig);
            }
            case FrameType::clock_mark: {
                EvaluationEnrollmentClockMark v{};
                return fits(t, get(in, v)) && session_.receive_clock_mark(v);
            }
            case FrameType::invitation_payload:
                if (have_payload_) return false;
                copy(in, invitation_.payload);
                have_payload_ = true;
                return true;
            case FrameType::invitation_signature:
                if (have_signature_) return false;
                copy(in, invitation_.signature);
                have_signature_ = true;
                return true;
            case FrameType::invitation_cosign: {
                std::array<std::uint8_t, 64> sig{};
                copy(in, sig);
                return session_.begin_handshake(sig);
            }
            case FrameType::handshake: {
                HandshakeFrame v{};
                return fits(t, get(in, v)) && session_.receive_handshake(v);
            }
            case FrameType::control: {
                EvaluationRecord v{};
                return fits(t, get(in, v)) && session_.receive_control(v);
            }
            case FrameType::prepared:
            case FrameType::committed: {
                PairingCompletionReceipt receipt{};
                copy(in, receipt);
                const auto expected = t == FrameType::prepared ? PairingCompletionKind::prepared : PairingCompletionKind::committed;
                return receipt[1] == static_cast<std::uint8_t>(expected) && session_.receive_pairing_receipt(receipt);
            }
            case FrameType::recovery_challenge: {
                std::array<std::uint8_t,48> challenge{};
                copy(in, challenge);
                return session_.receive_pairing_challenge(challenge);
            }
            case FrameType::recovery_response: {
                std::array<std::uint8_t,164> response{};
                copy(in, response);
                return session_.receive_pairing_recovery_response(response);
            }
            case FrameType::code_proof: {
                EnrollmentCandidateSession::CodeProofPayload proof{};
                copy(in, proof);
                return session_.receive_code_proof(proof);
            }
            case FrameType::status:
                return false;
        }
        return false;
    }

    LocalResult local(LocalStep step, std::uint64_t /*now_ms*/) {
        if (step == LocalStep::review) return review();
        if (step == LocalStep::confirm) return confirm();
        if (step == LocalStep::direct_consent) {
            if (session_.direct_declined()) return LocalResult::declined;  // I-414
            if (!session_.prepare_direct_review()) return LocalResult::failed;
            return session_.direct_vote_committed() ? LocalResult::done : LocalResult::pending;
        }
        if (session_.recoverable_pairing()) {
            if (step == LocalStep::finish || !staged_saves_) {
                const bool done = step == LocalStep::finish ? session_.finish_pairing() : session_.commit_pairing();
                return done ? LocalResult::done : LocalResult::failed;
            }
            bool finished = false;
            if (!session_.commit_pairing_step(finished)) return LocalResult::failed;
            return finished ? LocalResult::done : LocalResult::pending;
        }
        return session_.commit() && session_.ready() ? LocalResult::done : LocalResult::failed;
    }

    // The session's own deadlines, on its clock; the coordinator's now is not used.
    bool remaining_ms(std::uint64_t /*now_ms*/, std::uint64_t& out) {
        return session_.completion_remaining_ms(out, outer_deadline_ms_);
    }

    // I-255: spread the long saves over local() calls (pending in between): the
    // confirmed code's record save runs on the call after the approval is seen,
    // and the commit runs one durable stage per call. The board's main task then
    // answers the phone between saves. Order and results are unchanged.
    void stage_saves(bool on) { staged_saves_ = on; }

    // What the person is asked to look at and press, for the status line.
    Prompt prompt() const { return prompt_; }

private:
    template <std::size_t N> static void copy(const std::array<std::uint8_t, N>& a, std::uint8_t* out) {
        for (std::size_t i = 0; i < N; ++i) out[i] = a[i];
    }
    template <std::size_t N> static void copy(const std::uint8_t* in, std::array<std::uint8_t, N>& a) {
        for (std::size_t i = 0; i < N; ++i) a[i] = in[i];
    }
    static bool fits(FrameType t, std::size_t n) { return n == protocol::pairing::payload_bytes(t); }

    // Review tokens are local observer handles, never sent. Distinct, nonzero.
    static EnrollmentReviewToken token(std::uint8_t which) {
        EnrollmentReviewToken t{};
        for (std::size_t i = 0; i < t.size(); ++i) t[i] = static_cast<std::uint8_t>(0xA0 + which + i);
        return t;
    }

    LocalResult observe(EnrollmentReviewPurpose purpose, std::uint8_t which, Prompt shown,
                        bool& started, bool& confirmed) {
        EnrollmentReviewState state{};
        if (!started) {
            if (!session_.review_start(purpose, token(which), state)) return LocalResult::failed;
            started = true;
            prompt_ = shown;
            return LocalResult::pending;
        }
        if (!session_.review_poll(token(which), state)) return LocalResult::failed;
        confirmed = state.confirmed;
        return confirmed ? LocalResult::done : LocalResult::pending;
    }

    LocalResult review() {
        if (!own_confirmed_) {
            const auto r = observe(EnrollmentReviewPurpose::local, 1, Prompt::own_key, own_started_, own_confirmed_);
            return r == LocalResult::done ? LocalResult::pending : r;
        }
        if (!peer_confirmed_) {
            const auto r = observe(EnrollmentReviewPurpose::peer, 2, Prompt::peer_key, peer_started_, peer_confirmed_);
            if (r != LocalResult::done) return r;
        }
        prompt_ = Prompt::none;
        if (!session_.finish_review(local_offer_)) return LocalResult::failed;
        have_local_offer_ = true;
        return LocalResult::done;
    }

    LocalResult confirm() {
        if (!code_confirmed_) {
            const auto r = observe(EnrollmentReviewPurpose::code, 3, Prompt::transcript, code_started_, code_confirmed_);
            if (r != LocalResult::done) return r;
            prompt_ = Prompt::none;
            if (staged_saves_) return LocalResult::pending;  // I-255: the record save on the next call
        }
        if (!session_.stage_pairing_record()) return LocalResult::failed;
        return LocalResult::done;
    }

    EnrollmentCandidateSession& session_;
    std::uint64_t outer_deadline_ms_{0};
    EvaluationEnrollmentOffer local_offer_{}, peer_offer_{};
    IndependentInvitation invitation_{};
    bool have_local_offer_{}, have_peer_offer_{}, have_payload_{}, have_signature_{};
    bool own_started_{}, own_confirmed_{}, peer_started_{}, peer_confirmed_{};
    bool code_started_{}, code_confirmed_{};
    Prompt prompt_{Prompt::none};
    bool staged_saves_{false};
};

}  // namespace opentrail::security_evaluation
