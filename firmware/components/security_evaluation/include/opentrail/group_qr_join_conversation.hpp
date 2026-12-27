#pragma once

// F8 step 2c (D-170): one QR group join between two boards over the radio.
// It runs the signed QR session (group_qr_invite.hpp) and the Noise XK binding
// (group_qr_noise_binding.hpp) as one ordered exchange of radio frames:
//
//   joiner                         admin
//   Start, Noise 1   ----------->
//                    <-----------  Reply, Noise 2
//   Noise 3          ----------->
//   admission        <---------->  admission        (each after local approval)
//   confirmation     <---------->  confirmation     (each after local approval)
//   prepared         <---------->  prepared         (durable before it is sent)
//   committed        <---------->  committed        (durable before it is sent)
//
// QR frames keep their own signed layout ("OTGJ"). The three Noise messages go
// in a small envelope ("OTGN") that names the QR scope, so a board drops Noise
// messages for any other join. Every frame fits the 236-byte QR radio limit.
//
// Retries follow qr::Copies (a few quick exact copies per phase, then slow
// ones until the deadline, each wait with a random jitter, I-392). A
// Noise message follows its companion QR frame each time that frame is
// accepted by the radio (Noise 3 only with a repeated admission, I-550). A
// repeated peer frame from an earlier phase makes the board offer its own frame
// of that phase again, so one lost frame does not stall the exchange.
// I-550: a peer frame that comes before the one this board still misses is kept
// (one per kind, in RAM, gone with the conversation) and goes through the same
// checks as any received frame once its phase is reached; this board then
// repeats its own current frame at once, which makes the peer repeat the missing
// one. The admin's first copy of each two-way frame waits a moment for the
// joiner's, so the boards take turns instead of sending at the same time. The trusted local ports (approvals, durable receipts,
// clock, issued invites) stay with the board's qr::Authority; this class adds
// only the Noise result. Host model only: no radio callbacks, one app task.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

#include "opentrail/group_qr_invite.hpp"
#include "opentrail/group_qr_noise_binding.hpp"
#include "opentrail/secure_random.hpp"

namespace opentrail::security_evaluation {

namespace qr_join {

namespace roster = identity::roster;
namespace qr = identity::roster::qr;

inline constexpr std::array<std::uint8_t, 4> kQrMagic{'O', 'T', 'G', 'J'};
inline constexpr std::array<std::uint8_t, 4> kNoiseMagic{'O', 'T', 'G', 'N'};
inline constexpr std::uint8_t kNoiseVersion = 1;
// magic(4) version(1) stage(1) sender side(1) zero(1) scope(32) message
inline constexpr std::size_t kNoiseHeaderBytes = 8 + 32;

inline constexpr std::size_t noise_message_bytes(std::uint8_t stage) {
    return stage == 1 ? GroupQrNoiseBinding::kMessageOneBytes :
           stage == 2 ? GroupQrNoiseBinding::kMessageTwoBytes :
           stage == 3 ? GroupQrNoiseBinding::kMessageThreeBytes : 0;
}
inline constexpr qr::Side noise_sender(std::uint8_t stage) {
    return stage == 2 ? qr::Side::admin : qr::Side::joiner;
}
static_assert(kNoiseHeaderBytes + GroupQrNoiseBinding::kMessageThreeBytes <= qr::kRadioLimit);

struct NoiseFrame {
    std::uint8_t stage{};
    roster::Digest scope{};
    const std::uint8_t* message{};
    std::size_t size{};
};

inline bool encode_noise(std::uint8_t stage, const roster::Digest& scope, const std::uint8_t* message,
                         std::size_t size, qr::RadioFrame& out) {
    if (message == nullptr || size == 0 || size != noise_message_bytes(stage)) return false;
    qr::RadioFrame frame{};
    std::memcpy(frame.bytes.data(), kNoiseMagic.data(), kNoiseMagic.size());
    frame.bytes[4] = kNoiseVersion;
    frame.bytes[5] = stage;
    frame.bytes[6] = static_cast<std::uint8_t>(noise_sender(stage));
    frame.bytes[7] = 0;
    std::memcpy(frame.bytes.data() + 8, scope.data(), scope.size());
    std::memcpy(frame.bytes.data() + kNoiseHeaderBytes, message, size);
    frame.size = kNoiseHeaderBytes + size;
    out = frame;
    return true;
}

// Exact shape only. The scope and message are authenticated by Noise and by
// comparing the scope with the live join.
inline bool decode_noise(const std::uint8_t* bytes, std::size_t size, NoiseFrame& out) {
    if (bytes == nullptr || size < kNoiseHeaderBytes ||
        std::memcmp(bytes, kNoiseMagic.data(), kNoiseMagic.size()) != 0 || bytes[4] != kNoiseVersion ||
        bytes[7] != 0) return false;
    const auto stage = bytes[5];
    if (noise_message_bytes(stage) == 0 || size != kNoiseHeaderBytes + noise_message_bytes(stage) ||
        bytes[6] != static_cast<std::uint8_t>(noise_sender(stage))) return false;
    NoiseFrame frame{};
    frame.stage = stage;
    std::memcpy(frame.scope.data(), bytes + 8, frame.scope.size());
    frame.message = bytes + kNoiseHeaderBytes;
    frame.size = size - kNoiseHeaderBytes;
    out = frame;
    return true;
}

inline bool is_qr_frame(const std::uint8_t* bytes, std::size_t size) {
    return bytes != nullptr && size >= qr::kHeaderBytes && size <= qr::kRadioLimit &&
           std::memcmp(bytes, kQrMagic.data(), kQrMagic.size()) == 0;
}

// True for any frame that belongs to a QR group join, valid or not, so the
// radio loop can route it here instead of to pairing or messaging.
inline bool is_join_frame(const std::uint8_t* bytes, std::size_t size) {
    return is_qr_frame(bytes, size) ||
           (bytes != nullptr && size >= kNoiseMagic.size() &&
            std::memcmp(bytes, kNoiseMagic.data(), kNoiseMagic.size()) == 0);
}

}  // namespace qr_join

// Trusted local port: begins Noise with this board's own X25519 static, derived
// from its Ed25519 identity (D-172). The static never leaves the port.
class GroupQrJoinIdentity {
public:
    virtual ~GroupQrJoinIdentity() = default;
    virtual bool begin_noise(GroupQrNoiseBinding&, identity::roster::qr::Side,
                             const identity::roster::PublicKey& peer,
                             const ot_noise_xk_keypair& ephemeral,
                             const identity::roster::Digest& scope) = 0;
    // #546 review: keep this join's pair keys durably (staged) before this
    // board's prepared receipt. False (they will not fit, or the write failed)
    // aborts the join before either board can commit. The default keeps none.
    virtual bool stage_pair_keys(const identity::roster::qr::DescriptorBytes& /*invite*/,
                                 const identity::roster::PublicKey& /*peer*/, std::uint32_t /*epoch*/,
                                 const identity::roster::Digest& /*transaction*/,
                                 const GroupQrNoiseBinding::Key& /*transmit*/,
                                 const GroupQrNoiseBinding::Key& /*receive*/) {
        return true;
    }
};

class GroupQrJoinConversation final : private identity::roster::qr::Authority {
public:
    using Side = identity::roster::qr::Side;
    using Kind = identity::roster::qr::Kind;
    using RadioFrame = identity::roster::qr::RadioFrame;
    using Key = GroupQrNoiseBinding::Key;

    enum class Phase : std::uint8_t {
        idle, handshake, admission, confirmation, prepared, committing, committed, aborted, failed,
    };

    // boot: this board's boot-scoped token (nonzero, fresh each boot).
    GroupQrJoinConversation(Side side, const identity::roster::RosterCrypto& crypto,
                            const identity::roster::RosterSigner& signer,
                            identity::roster::qr::Authority& authority, GroupQrJoinIdentity& identity,
                            security::SecureRandomSource& random, const identity::roster::BootToken& boot)
        : side_(side), crypto_(crypto), signer_(signer), outer_(authority), identity_(identity),
          random_(random), boot_(boot) {}
    GroupQrJoinConversation(const GroupQrJoinConversation&) = delete;
    GroupQrJoinConversation& operator=(const GroupQrJoinConversation&) = delete;
    ~GroupQrJoinConversation() override {
        sodium_memzero(&ephemeral_, sizeof ephemeral_);
        sodium_memzero(transmit_.data(), transmit_.size());
        sodium_memzero(receive_.data(), receive_.size());
    }

    [[nodiscard]] Phase phase() const { return phase_; }
    [[nodiscard]] Side side() const { return side_; }
    [[nodiscard]] const identity::roster::Digest& scope() const { return scope_; }
    // D-353: why the join ended when the boards are outside each other's
    // window (ok otherwise), and the other board's step and features.
    [[nodiscard]] identity::roster::qr::Window window() const {
        return session_ ? session_->window() : identity::roster::qr::Window::ok;
    }
    [[nodiscard]] identity::roster::qr::Compatibility peer_compatibility() const {
        return session_ ? session_->peer_compatibility() : identity::roster::qr::Compatibility{0, 0, 0};
    }
    // The join's original deadline (zero until the join starts).
    [[nodiscard]] std::uint64_t deadline() const { return deadline_; }
    // The other board's identity, and the invite this join runs under.
    [[nodiscard]] const identity::roster::PublicKey& peer() const { return peer_key_; }
    [[nodiscard]] const identity::roster::qr::DescriptorBytes& invite() const { return descriptor_; }
    [[nodiscard]] identity::roster::qr::Route route() const { return route_; }

    // Admin board, after both boards committed: shape roster N+1 (the session
    // checks the current roster against the invite), then confirm the signed
    // N+1 the board stored (qr::Session::successor and membership).
    bool successor(const identity::roster::Roster& current, std::string_view alias, identity::roster::Roster& out) {
        return phase_ == Phase::committed && side_ == Side::admin && session_ &&
               session_->successor(current, alias, out);
    }
    // I-158: the name the peer board signed into its admission frame (empty
    // when none). The admin board uses the joiner's as its roster alias.
    [[nodiscard]] std::string_view peer_name() const {
        return session_ ? session_->peer_name() : std::string_view{};
    }
    bool membership(const identity::roster::Roster& previous, std::string_view alias, const std::uint8_t* bytes,
                    std::size_t size) {
        return phase_ == Phase::committed && side_ == Side::admin && session_ &&
               session_->membership(previous, alias, bytes, size);
    }

    // Joiner only: the invite this board verified and claimed, the local
    // timing of that Join, and the authoritative pair epoch.
    bool open(const identity::roster::qr::DescriptorBytes& invite, identity::roster::qr::Timing timing,
              std::uint32_t epoch, identity::roster::qr::Route route = identity::roster::qr::Route::qr) {
        namespace qr = identity::roster::qr;
        if (side_ != Side::joiner || phase_ != Phase::idle) return false;
        // The join starts now: it runs to its own limit, not the invite's.
        // I-444 (bench 2026-12-21): the board opens the join in the same loop
        // pass as the phone's Join, with that pass's clock reading, which can be
        // a few ms before the tap time the join's timing was taken from. A start
        // a little before the issue counts as starting at the issue.
        timing.handshake_started = std::max(outer_.now(), timing.invitation_issued);
        qr::Descriptor descriptor{};
        qr::Start start{};
        start.epoch = epoch;
        start.joiner = signer_.public_key();
        if (!epoch || !timing.deadline(deadline_) || !qr::verify_descriptor(invite, crypto_, descriptor, route) ||
            descriptor.admin == start.joiner || !fresh(start.fresh) ||
            !qr::scope_digest(invite, start.joiner, crypto_, start.scope, route) ||
            !qr::sign_start(start, crypto_, signer_, start_) ||
            !identity_.begin_noise(noise_, Side::joiner, descriptor.admin, ephemeral_, start.scope)) {
            return fail();
        }
        wipe_ephemeral();
        std::array<std::uint8_t, GroupQrNoiseBinding::kMessageOneBytes> message{};
        std::size_t size = 0;
        if (!noise_.write(message.data(), message.size(), size) ||
            !qr_join::encode_noise(1, start.scope, message.data(), size, noise_local_[0])) return fail();
        descriptor_ = invite;
        route_ = route;
        peer_key_ = descriptor.admin;
        timing_ = timing;
        scope_ = start.scope;
        remember(start_);
        phase_ = Phase::handshake;
        return true;
    }

    // Any received radio frame. True when it belongs to a QR join (whether or
    // not this board used it), so the caller does not pass it elsewhere.
    bool receive(const std::uint8_t* bytes, std::size_t size) {
        if (!qr_join::is_join_frame(bytes, size)) return false;
        // A failed board, or a joiner that has not opened a join, drops them.
        // After its final receipt a board only answers the peer's repeats of it.
        if (phase_ == Phase::failed || (phase_ == Phase::idle && side_ == Side::joiner)) return true;
        qr_join::NoiseFrame noise{};
        if (qr_join::decode_noise(bytes, size, noise)) {
            on_noise(noise);
            return true;
        }
        // D-353 review: a Noise frame this board cannot read (another version
        // or shape) is dropped here, never handed to the QR frame parser.
        if (size >= qr_join::kNoiseMagic.size() &&
            std::memcmp(bytes, qr_join::kNoiseMagic.data(), qr_join::kNoiseMagic.size()) == 0) return true;
        RadioFrame frame{};
        std::memcpy(frame.bytes.data(), bytes, size);
        frame.size = size;
        on_qr(frame);
        return true;
    }

    // Advances local work: approvals, the transcript and the receipts.
    void service() {
        advance();
        // Each kept frame whose phase is reached is received now.
        while (take_early()) advance();
    }

private:
    void advance() {
        if (terminal()) return;
        if (phase_ != Phase::idle && outer_.now() >= deadline_) { fail(); return; }
        // D-353: the other board is outside this board's window, or this
        // board outside its. This board keeps offering its own admission for
        // a short while, so the other board learns it too (it may not have
        // it yet), then ends the join; window() says which board to update.
        if (session_ && session_->window() != identity::roster::qr::Window::ok) {
            const auto now = outer_.now();
            if (incompatible_at_ == 0) incompatible_at_ = now == 0 ? 1 : now;
            else if (now - incompatible_at_ >= kIncompatibleLingerMs) { fail(); return; }
        }
        if (!session_) return;
        if (peer_aborted_) { finish_abort(); return; }
        if (phase_ == Phase::handshake && noise_.complete()) phase_ = Phase::admission;
        if (phase_ == Phase::admission) {
            if (!local(Kind::admission).size) {
                RadioFrame out{};
                if (session_->admission(out)) remember(out);
            }
            if (local(Kind::admission).size && peer_admission_ && session_->enter_transcript())
                phase_ = Phase::confirmation;
        }
        if (phase_ == Phase::confirmation) {
            if (!local(Kind::confirmed).size) {
                RadioFrame out{};
                if (session_->confirmation(out)) remember(out);
            }
            if (local(Kind::confirmed).size && peer_confirmation_) {
                // #546 review: the pair keys are kept (staged) before this
                // board's prepared receipt, or the join aborts now.
                if (!keys_staged_) {
                    if (!split_keys() || !identity_.stage_pair_keys(descriptor_, peer_key_, session_->epoch(),
                                                                    session_->transaction(), transmit_, receive_)) {
                        finish_abort();
                        return;
                    }
                    keys_staged_ = true;
                }
                RadioFrame out{};
                if (session_->receipt(Kind::prepared, out)) {
                    remember(out);
                    phase_ = Phase::prepared;
                }
            }
        }
        if (phase_ == Phase::prepared && peer_prepared_) {
            RadioFrame out{};
            if (session_->receipt(Kind::committed, out)) {
                remember(out);
                phase_ = Phase::committing;
            }
        }
        if (phase_ == Phase::committing && peer_committed_) phase_ = Phase::committed;
    }

public:
    // The next frame to send now, if any. Report the radio's answer with sent().
    bool next(RadioFrame& out) {
        if (phase_ == Phase::idle || phase_ == Phase::failed) return false;
        if (follow_) { pending_ = *follow_; pending_noise_ = true; out = pending_; return true; }
        pending_noise_ = false;
        const auto now = outer_.now();
        // A frame made in the same poll as the next one still goes out first.
        for (const auto kind : {Kind::start, Kind::reply, Kind::admission, Kind::confirmed,
                                Kind::prepared, Kind::committed, Kind::aborted}) {
            if (!local(kind).size || sent_once_[index(kind)] || (latest_ != kind && !behind(kind))) continue;
            if (yields(kind, now)) continue;
            if (!copies_.offer(local(kind), timing_, now)) continue;
            pending_ = local(kind);
            out = pending_;
            return true;
        }
        if (echo_ && copies_.offer(local(*echo_), timing_, now)) {
            pending_ = local(*echo_);
            out = pending_;
            return true;
        }
        if (latest_ && !yields(*latest_, now) && copies_.offer(local(*latest_), timing_, now)) {
            pending_ = local(*latest_);
            out = pending_;
            return true;
        }
        return false;
    }

    void sent(bool accepted) {
        if (pending_noise_) {
            if (accepted && follow_ && follow_->bytes[5] == 3) noise_three_sent_ = true;
            follow_.reset();
            pending_noise_ = false;
            return;
        }
        if (!pending_.size) return;
        const auto kind = static_cast<Kind>(pending_.bytes[5]);
        const auto frame = pending_;
        pending_ = {};
        if (!accepted || !copies_.accepted(frame, timing_, outer_.now(), jitter())) return;
        const bool repeat = sent_once_[index(kind)];
        sent_once_[index(kind)] = true;
        if (echo_ && *echo_ == kind) echo_.reset();
        sent_at_[index(kind)] = outer_.now();
        // I-550: twice per frame, while the peer is heard, the wait for its
        // answer is shorter; an exchange without loss answers well inside it.
        if (brisk_[index(kind)] < 2 && !terminal() &&
            (kind == Kind::start || (heard_ && outer_.now() - heard_at_ < kHeardMs))) {
            ++brisk_[index(kind)];
            copies_.sooner(kind, (kind == Kind::start ? 3000 : side_ == Side::joiner ? 1500 : 1900) + jitter() / 2);
        }
        // Each accepted copy carries this board's Noise message along with it.
        if (kind == Kind::start && noise_local_[0].size) follow_ = noise_local_[0];
        if (kind == Kind::reply) {
            copies_sent_reply_ = true;
            if (noise_local_[1].size) follow_ = noise_local_[1];
        }
        // I-550: Noise 3 went out at once when it was made; it goes again with
        // the repeats of the admission, until the admin's own admission shows
        // that it has it. An admin that missed it also repeats its Reply.
        if (kind == Kind::admission && side_ == Side::joiner && noise_local_[2].size && !peer_admission_ &&
            (repeat || !noise_three_sent_)) follow_ = noise_local_[2];
    }

    // Local cancel. Sends an aborted receipt when the session still allows one.
    void cancel() {
        if (terminal()) return;
        if (!session_) { fail(); return; }
        finish_abort();
    }

    // I-550: this board is done, but its last receipt has not gone out once;
    // the other board waits for exactly that frame.
    [[nodiscard]] bool owes_last_receipt() const {
        return phase_ == Phase::committed && !sent_once_[index(Kind::committed)];
    }

    // The Noise pair keys, once, after both boards committed. The caller keeps
    // them only with the durable committed receipt (step 2d).
    bool pair_keys(Key& transmit, Key& receive) {
        if (phase_ != Phase::committed || keys_given_ || !split_keys()) return false;
        keys_given_ = true;
        transmit = transmit_;
        receive = receive_;
        return true;
    }
    // #546 review: the join's transaction (the staged keys are promoted by it).
    [[nodiscard]] const identity::roster::Digest* transaction() const {
        return session_ ? &session_->transaction() : nullptr;
    }

private:
    bool terminal() const {
        return phase_ == Phase::committed || phase_ == Phase::aborted || phase_ == Phase::failed;
    }
    static std::size_t index(Kind kind) { return static_cast<std::size_t>(kind) - 1; }
    // The Noise split, once; kept until the conversation goes.
    bool split_keys() {
        if (!keys_split_) keys_split_ = noise_.split(transmit_, receive_);
        return keys_split_;
    }
    // Admission, confirmation and prepared stay owed to the peer after this
    // board moves on in the same poll.
    bool behind(Kind kind) const {
        return kind == Kind::admission || kind == Kind::confirmed || kind == Kind::prepared;
    }
    RadioFrame& local(Kind kind) { return local_[index(kind)]; }
    void remember(const RadioFrame& frame) {
        const auto kind = static_cast<Kind>(frame.bytes[5]);
        local(kind) = frame;
        made_at_[index(kind)] = outer_.now();
        latest_ = kind;
    }
    bool fail() {
        phase_ = Phase::failed;
        follow_.reset();
        echo_.reset();
        wipe_ephemeral();
        noise_.abort();
        return false;
    }
    void wipe_ephemeral() { sodium_memzero(&ephemeral_, sizeof ephemeral_); }
    // I-392: a random wait (below qr::kCopyJitterMs) before this frame's next
    // copy, so two boards never keep repeating in step. None when the random
    // source cannot give it: the copy then waits its plain spacing.
    std::uint64_t jitter() {
        std::array<std::uint8_t, 2> bytes{};
        if (!fill(bytes.data(), bytes.size())) return 0;
        return (static_cast<std::uint64_t>(bytes[0]) << 8 | bytes[1]) % identity::roster::qr::kCopyJitterMs;
    }

    bool fresh(identity::roster::qr::Fresh& out) {
        identity::roster::qr::Fresh value{};
        if (!fill(ephemeral_.secret, sizeof ephemeral_.secret) ||
            crypto_scalarmult_curve25519_base(ephemeral_.public_key, ephemeral_.secret) != 0 ||
            !fill(value.challenge.data(), value.challenge.size())) return false;
        std::memcpy(value.ephemeral.data(), ephemeral_.public_key, value.ephemeral.size());
        value.boot = boot_;
        out = value;
        return true;
    }
    bool fill(std::uint8_t* out, std::size_t size) {
        const auto result = random_.fill(out, size);
        return result.ok() && result.bytes_written == size;
    }

    void on_noise(const qr_join::NoiseFrame& frame) {
        if (phase_ == Phase::idle || frame.scope != scope_ || qr_join::noise_sender(frame.stage) == side_) return;
        hear();
        auto& last = noise_peer_[frame.stage - 1];
        if (last.size) {
            // A repeat: the peer has not seen this board's next Noise message.
            if (last.size == frame.size && std::memcmp(last.bytes.data(), frame.message, frame.size) == 0 &&
                frame.stage == 2 && noise_local_[2].size) follow_ = noise_local_[2];
            return;
        }
        if (side_ == Side::admin && frame.stage == 3 && !noise_local_[1].size) return;
        if (side_ == Side::joiner && !session_) return;  // Noise 2 only after the verified Reply
        if (!noise_.read(frame.message, frame.size)) { fail(); return; }
        std::memcpy(last.bytes.data(), frame.message, frame.size);
        last.size = frame.size;
        if (frame.stage == 3) {
            if (latest_ == Kind::reply) latest_.reset();  // the joiner has the Reply
            return;
        }
        const std::uint8_t reply_stage = frame.stage + 1;
        std::array<std::uint8_t, GroupQrNoiseBinding::kMessageThreeBytes> message{};
        std::size_t size = 0;
        if (!noise_.write(message.data(), message.size(), size) ||
            !qr_join::encode_noise(reply_stage, scope_, message.data(), size, noise_local_[reply_stage - 1])) {
            fail();
            return;
        }
        // Noise 2 follows the Reply when the Reply has already gone out; Noise 3
        // goes at once and again with later admission copies.
        if (reply_stage == 3 || copies_sent_reply_) follow_ = noise_local_[reply_stage - 1];
    }

    void on_qr(const RadioFrame& frame) {
        const auto kind = static_cast<Kind>(frame.bytes[5]);
        if (frame.bytes[6] == static_cast<std::uint8_t>(side_)) return;
        if (phase_ != Phase::idle) hear();
        if (phase_ == Phase::committed || phase_ == Phase::aborted) {
            // A repeat just after this board's own copy crossed it or answers
            // it: two finished boards do not keep answering each other.
            const auto own = index(phase_ == Phase::committed ? Kind::committed : Kind::aborted);
            if (sent_once_[own] && outer_.now() - sent_at_[own] < kCrossedMs) return;
            if (kind == Kind::committed || kind == Kind::aborted) {
                const bool repeat = (kind == Kind::committed && peer_committed_) ||
                                    (kind == Kind::aborted && peer_aborted_);
                if (repeat && session_->accept_receipt(frame)) echo(phase_ == Phase::committed ?
                                                                    Kind::committed : Kind::aborted);
            }
            return;
        }
        if (kind == Kind::start) { on_start(frame); return; }
        if (kind == Kind::reply) { on_reply(frame); return; }
        if (!session_) return;
        switch (kind) {
        case Kind::admission:
            if (peer_admission_) { echo(Kind::admission); return; }
            peer_admission_ = session_->accept_admission(frame);
            // The joiner is past a Noise 3 this admin never got: the Reply
            // again brings it.
            if (peer_admission_ && side_ == Side::admin && !noise_peer_[2].size) copies_.sooner(Kind::reply, kAnswerMs);
            if (peer_admission_) late(kind);
            return;
        case Kind::confirmed:
            if (peer_confirmation_) { echo(Kind::confirmed); return; }
            if (phase_ == Phase::handshake || phase_ == Phase::admission) { keep_early(kind, frame, peer_admission_); return; }
            peer_confirmation_ = session_->accept_confirmation(frame);
            if (peer_confirmation_) { answered(Kind::admission); late(kind); }
            return;
        case Kind::prepared: case Kind::committed: case Kind::aborted: {
            const bool repeat = (kind == Kind::prepared && peer_prepared_) ||
                                (kind == Kind::committed && peer_committed_) ||
                                (kind == Kind::aborted && peer_aborted_);
            if (!repeat && kind != Kind::aborted && !receipt_due(kind)) {
                keep_early(kind, frame, kind == Kind::prepared ? peer_confirmation_ : peer_prepared_);
                return;
            }
            if (!session_->accept_receipt(frame)) return;
            if (repeat) { echo(kind); return; }
            if (kind == Kind::prepared) answered(Kind::confirmed);
            if (kind == Kind::committed) answered(Kind::prepared);
            if (kind == Kind::prepared) { peer_prepared_ = true; late(kind); }
            if (kind == Kind::committed) peer_committed_ = true;
            if (kind == Kind::aborted) peer_aborted_ = true;
            return;
        }
        default:
            return;
        }
    }

    void echo(Kind kind) {
        // No answer for a frame the peer has shown it holds; and two quick ones
        // per frame, so two boards' answers cannot keep each other going.
        if (!local(kind).size || peer_has_[index(kind)]) return;
        echo_ = kind;
        if (quick_answers_[index(kind)] < 2) {
            ++quick_answers_[index(kind)];
            copies_.sooner(kind, kAnswerMs);
        }
    }

    // ---- I-550: turns, early frames and quick answers ----

    void hear() {
        heard_ = true;
        heard_at_ = outer_.now();
    }
    // The peer's accepted next frame shows that it has this board's `kind`.
    void answered(Kind kind) {
        peer_has_[index(kind)] = true;
        if (echo_ == kind) echo_.reset();
    }
    // The joiner goes first, so its frame only now, well after the admin's own,
    // is most likely a repeat: the joiner has not had the admin's either.
    void late(Kind kind) {
        if (side_ == Side::admin && sent_once_[index(kind)] && outer_.now() - sent_at_[index(kind)] >= kAnswerMs)
            echo(kind);
    }
    bool peer_sent(Kind kind) const {
        switch (kind) {
        case Kind::admission: return peer_admission_;
        case Kind::confirmed: return peer_confirmation_;
        case Kind::prepared: return peer_prepared_;
        case Kind::committed: return peer_committed_;
        default: return true;
        }
    }
    // The admin's first copy of a two-way frame waits for the joiner's.
    bool yields(Kind kind, std::uint64_t now) const {
        return side_ == Side::admin && !sent_once_[index(kind)] && !peer_ahead_ && !peer_sent(kind) &&
               now - made_at_[index(kind)] < kYieldMs;
    }
    // Whether this board can use the peer's receipt yet (the session refuses
    // it before that).
    bool receipt_due(Kind kind) {
        return kind == Kind::prepared ? local(Kind::confirmed).size != 0 && peer_confirmation_
                                      : local(Kind::prepared).size != 0 && peer_prepared_;
    }
    static std::size_t early_slot(Kind kind) {
        return kind == Kind::confirmed ? 0 : kind == Kind::prepared ? 1 : 2;
    }
    // Nothing is taken from a kept frame before its checks; the newest copy
    // replaces an older one, so a false frame cannot hold the place.
    void keep_early(Kind kind, const RadioFrame& frame, bool have_the_one_before) {
        auto& kept = early_[early_slot(kind)];
        if (frame.size > kept.bytes.size()) return;
        std::memcpy(kept.bytes.data(), frame.bytes.data(), frame.size);
        kept.size = static_cast<std::uint8_t>(frame.size);
        // Only this board's own approval or next poll is awaited: nothing is missing.
        if (have_the_one_before) return;
        peer_ahead_ = true;
        if (phase_ == Phase::handshake) {
            if (side_ == Side::admin) copies_.sooner(Kind::reply, kAnswerMs);
        } else if (latest_) {
            copies_.sooner(*latest_, kAnswerMs);
        }
    }
    bool take_early() {
        if (!session_ || terminal()) return false;
        for (const auto kind : {Kind::confirmed, Kind::prepared, Kind::committed}) {
            auto& kept = early_[early_slot(kind)];
            if (!kept.size) continue;
            if (kind == Kind::confirmed ? phase_ == Phase::handshake || phase_ == Phase::admission : !receipt_due(kind))
                return false;
            RadioFrame frame{};
            std::memcpy(frame.bytes.data(), kept.bytes.data(), kept.size);
            frame.size = kept.size;
            kept = {};
            peer_ahead_ = false;
            if (!peer_sent(kind)) on_qr(frame);
            return true;
        }
        return false;
    }

    void on_start(const RadioFrame& frame) {
        namespace qr = identity::roster::qr;
        if (side_ != Side::admin) return;
        if (phase_ != Phase::idle) {
            if (start_.size == frame.size &&
                std::memcmp(start_.bytes.data(), frame.bytes.data(), frame.size) == 0) echo(Kind::reply);
            return;
        }
        const auto invites = outer_.issued_invites();
        const auto now = outer_.now();
        std::size_t slot = 0;
        qr::Start start{};
        qr::Fresh mine{};
        RadioFrame reply{};
        if (!qr::resolve_start(frame, invites, signer_.public_key(), now, crypto_, slot) ||
            !qr::verify_start(frame, crypto_, start) || invites[slot].issued == nullptr) return;
        auto timing = invites[slot].timing;
        // The join starts now (the invite was live: resolve_start checked it);
        // from here it runs to its own limit, not the invite's.
        timing.handshake_started = std::max(now, timing.invitation_issued);  // I-444, as on the joiner
        std::uint64_t deadline = 0;
        if (!timing.deadline(deadline) || !fresh(mine) || !qr::sign_reply(frame, mine, crypto_, signer_, reply)) {
            wipe_ephemeral();
            return;
        }
        auto& session = session_.emplace(Side::admin, timing, crypto_, signer_, static_cast<identity::roster::qr::Authority&>(*this));
        if (!session.begin(*invites[slot].issued, frame, reply, invites[slot].route())) {
            // A Start this board cannot use leaves it free for the right one.
            session_.reset();
            wipe_ephemeral();
            return;
        }
        if (!identity_.begin_noise(noise_, Side::admin, start.joiner, ephemeral_, start.scope)) {
            fail();
            return;
        }
        wipe_ephemeral();
        descriptor_ = *invites[slot].issued;
        route_ = invites[slot].route();
        peer_key_ = start.joiner;
        timing_ = timing;
        deadline_ = deadline;
        scope_ = start.scope;
        start_ = frame;
        reply_ = reply;
        remember(reply);
        phase_ = Phase::handshake;
    }

    void on_reply(const RadioFrame& frame) {
        if (side_ != Side::joiner || phase_ == Phase::idle) return;
        if (session_) {
            if (reply_.size == frame.size && std::memcmp(reply_.bytes.data(), frame.bytes.data(), frame.size) == 0) {
                if (noise_local_[2].size) {
                    follow_ = noise_local_[2];
                } else if (!noise_peer_[1].size && noise_local_[0].size) {
                    // I-392: the Reply again and still no Noise 2: the admin
                    // did not get Noise 1 (lost under its own Reply). Again.
                    follow_ = noise_local_[0];
                }
            }
            return;
        }
        auto& session = session_.emplace(Side::joiner, timing_, crypto_, signer_, static_cast<identity::roster::qr::Authority&>(*this));
        if (!session.begin(descriptor_, start_, frame, route_)) { session_.reset(); return; }
        reply_ = frame;
        latest_.reset();  // the admin has the Start
    }

    void finish_abort() {
        RadioFrame out{};
        if (session_ && session_->receipt(Kind::aborted, out)) {
            remember(out);
            phase_ = Phase::aborted;
            follow_.reset();
            noise_.abort();
            return;
        }
        fail();
    }

    // qr::Authority for the Session: the board's trusted ports, plus this
    // join's own Noise result as the verified handshake.
    std::uint64_t now() const override { return outer_.now(); }
    identity::roster::qr::LocalInvites issued_invites() const override { return outer_.issued_invites(); }
    bool fresh_unclaimed(const identity::roster::qr::Nonce& id) const override { return outer_.fresh_unclaimed(id); }
    bool current(const identity::roster::qr::Descriptor& d, const identity::roster::PublicKey& joiner,
                 std::uint32_t epoch) const override {
        return outer_.current(d, joiner, epoch);
    }
    bool approve(identity::roster::qr::Review review, Side side, const identity::roster::qr::Descriptor& d,
                 const identity::roster::PublicKey& peer, const identity::roster::Digest& digest) const override {
        return outer_.approve(review, side, d, peer, digest);
    }
    bool verified_handshake(const identity::roster::Digest& admitted, const identity::roster::Digest& initiator,
                            const identity::roster::Digest& responder,
                            identity::roster::Digest& out) const override {
        return noise_.verified(admitted, initiator, responder, out);
    }
    bool persist(const identity::roster::qr::Retained& value, std::uint64_t deadline) override {
        return outer_.persist(value, deadline);
    }
    bool readback(const identity::roster::qr::Retained& value) const override { return outer_.readback(value); }
    bool successor_readback(const std::uint8_t* bytes, std::size_t size) const override {
        return outer_.successor_readback(bytes, size);
    }
    std::size_t local_name(identity::roster::qr::MemberName& out) const override { return outer_.local_name(out); }
    identity::roster::qr::Compatibility local_compatibility() const override { return outer_.local_compatibility(); }

    const Side side_;
    const identity::roster::RosterCrypto& crypto_;
    const identity::roster::RosterSigner& signer_;
    identity::roster::qr::Authority& outer_;
    GroupQrJoinIdentity& identity_;
    security::SecureRandomSource& random_;
    const identity::roster::BootToken boot_;

    GroupQrNoiseBinding noise_;
    ot_noise_xk_keypair ephemeral_{};
    std::optional<identity::roster::qr::Session> session_;
    identity::roster::qr::Copies copies_;
    identity::roster::qr::Timing timing_{};
    std::uint64_t deadline_{};
    identity::roster::qr::DescriptorBytes descriptor_{};
    identity::roster::qr::Route route_{identity::roster::qr::Route::qr};
    identity::roster::Digest scope_{};
    identity::roster::PublicKey peer_key_{};
    RadioFrame start_{}, reply_{};
    std::array<RadioFrame, 11> local_{};
    std::array<bool, 11> sent_once_{};
    std::array<RadioFrame, 3> noise_local_{};
    std::array<RadioFrame, 3> noise_peer_{};
    std::optional<Kind> latest_, echo_;
    std::optional<RadioFrame> follow_;
    RadioFrame pending_{};
    bool pending_noise_{}, copies_sent_reply_{};
    bool peer_admission_{}, peer_confirmation_{}, peer_prepared_{}, peer_committed_{}, peer_aborted_{};
    static constexpr std::uint64_t kIncompatibleLingerMs = 15000;
    std::uint64_t incompatible_at_{0};
    Phase phase_{Phase::idle};
    Key transmit_{}, receive_{};
    bool keys_split_{false}, keys_staged_{false}, keys_given_{false};
    bool noise_three_sent_{false};
    // I-550. How soon an answer may follow this board's last copy; how long
    // the admin's first copy waits for the joiner's; how recently the peer was
    // heard for a brisk repeat; how close two finished boards' copies crossed.
    static constexpr std::uint64_t kAnswerMs = 600;
    static constexpr std::uint64_t kYieldMs = 1200;
    static constexpr std::uint64_t kHeardMs = 4000;
    static constexpr std::uint64_t kCrossedMs = 1200;
    struct EarlyFrame {
        std::array<std::uint8_t, 168> bytes{};
        std::uint8_t size{};
    };
    std::array<EarlyFrame, 3> early_{};
    std::array<std::uint64_t, 11> made_at_{}, sent_at_{};
    std::array<std::uint8_t, 11> brisk_{}, quick_answers_{};
    std::array<bool, 11> peer_has_{};
    std::uint64_t heard_at_{0};
    bool heard_{false}, peer_ahead_{false};
};

}  // namespace opentrail::security_evaluation
