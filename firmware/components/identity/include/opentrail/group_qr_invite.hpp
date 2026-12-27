#pragma once

// D-163 host-only QR invitation contract. Raw signed radio frames and durable
// authority are distinct. No target adapter or transport is selected here.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "opentrail/group_pair.hpp"

namespace opentrail::identity::roster::qr {

inline constexpr std::size_t kRadioLimit = 236;
inline constexpr std::size_t kHeaderBytes = 8;
inline constexpr std::size_t kStartBytes = 220;
inline constexpr std::size_t kReplyBytes = 184;
inline constexpr std::size_t kBindingBytes = 104;
// I-158: an admission frame also carries the sender's public name for the
// roster: length (1, 0..32) then the name, zero-padded to 32 bytes.
// D-353 (V1 version check, B2): then the sender's protocol step (u16), the
// oldest partner step it serves (u16) and its feature bits (u64), all inside
// the signature.
inline constexpr std::size_t kCompatibilityBytes = 2 + 2 + 8;
inline constexpr std::size_t kAdmissionBytes = kBindingBytes + 1 + kMaximumAliasBytes + kCompatibilityBytes;
using MemberName = std::array<std::uint8_t, kMaximumAliasBytes>;
inline constexpr std::size_t kReceiptBytes = 168;
inline constexpr std::size_t kRecoveryChallengeBytes = 152;
inline constexpr std::size_t kRecoveryReplyBytes = 200;
inline constexpr std::size_t kDescriptorBaseBytes = 167;
inline constexpr std::size_t kNameBytes = 120;
inline constexpr std::size_t kNameUnits = 40;
inline constexpr std::size_t kInvites = 4;
inline constexpr std::uint64_t kRequestMs = 300000;
inline constexpr std::uint64_t kInviteMs = 180000;
// Bench 2026-12-21 (owner rule): the invite's 3 minutes bound only the start of
// a join (the admin accepting the joiner's Start). A join that has started runs
// to its own limit, kJoinMs from its start, never shorter than the invite's.
inline constexpr std::uint64_t kJoinMs = 180000;
inline constexpr std::uint64_t kFirstCreationMs = 15000;
inline constexpr std::uint64_t kLaterCreationMs = 10000;
inline constexpr std::uint64_t kFirstCopyMs = 6500;
inline constexpr std::uint64_t kLaterCopyMs = 3000;
// I-392 (bench 2026-12-16): both boards repeated on nearly the same fixed
// rhythm, so one board's frame kept going out while the other transmitted,
// and the joiner went quiet after its fourth copy. A repeat now waits its
// spacing plus a random jitter (below kCopyJitterMs, from the board's random
// source), and after the quick copies a frame keeps going every kSlowCopyMs
// until the join's own deadline.
inline constexpr std::uint64_t kCopyJitterMs = 1000;
inline constexpr std::uint64_t kSlowCopyMs = 8000;

enum class Side : std::uint8_t { joiner = 1, admin = 2 };
enum class Kind : std::uint8_t {
    start = 1, reply = 2, admission = 3, confirmed = 4, prepared = 5,
    committed = 6, aborted = 7, recovery_challenge = 8, recovery_prepared = 9,
    recovery_committed = 10, recovery_aborted = 11,
};
enum class Review : std::uint8_t { fingerprints, transcript };
// How an invite reaches the joiner (the descriptor's route byte). qr: scanned
// or pasted. approved: sent sealed over the radio after the admin approved a
// request to join (docs/security/GROUPS_NEARBY_V1.md). 3 is kept for PIN. A
// caller names the one route it expects; nothing here accepts "either".
enum class Route : std::uint8_t { qr = 1, approved = 2 };

using Nonce = std::array<std::uint8_t, 16>;
struct RadioFrame {
    std::array<std::uint8_t, kRadioLimit> bytes{};
    std::size_t size{};
};
struct DescriptorBytes {
    std::array<std::uint8_t, kDescriptorBaseBytes + kNameBytes> bytes{};
    std::size_t size{};
};
struct Descriptor {
    PublicKey admin{};
    std::uint64_t group{};
    std::uint32_t roster_version{};
    Digest roster_digest{};
    Nonce invite_id{};
    LocationRule rule{LocationRule::off};
    std::array<std::uint8_t, kNameBytes> label{};
    std::uint8_t label_bytes{};
    Route route{Route::qr};
};
struct Fresh {
    Ephemeral ephemeral{};
    Challenge challenge{};
    BootToken boot{};
};
struct Start {
    Digest scope{};
    std::uint32_t epoch{};
    PublicKey joiner{};
    Fresh fresh{};
};
struct Reply {
    Digest start_hash{};
    Fresh fresh{};
};
struct Decision {
    Digest scope{}, transaction{}, manifest{};
    Side side{};
    Kind kind{};
};
struct PublicState {
    PublicKey joiner{}, admin{};
    Digest roster_digest{}, transcript{};
    Nonce invite_id{};
    std::uint64_t group{};
    std::uint32_t roster_version{}, epoch{};
    LocationRule rule{};
};
struct Retained {
    Decision decision{};
    PublicState state{};
    PublicKey local{}, peer{};
};
struct Timing {
    std::uint64_t request_started{}, invitation_issued{};
    // When this board started the join's handshake (the joiner opening it, the
    // admin accepting its Start); zero for an invite not yet used. It must lie
    // inside the invite's window, and then extends the deadline to at least
    // kJoinMs after it.
    std::uint64_t handshake_started{};
    bool deadline(std::uint64_t& out) const;
};
// The one device an approved invite is for: the token it asked with, which
// commits to its identity key (discovery reply token: SHA-256 of "MeshTrail
// reply v1", key, probe ID and salt, first 10 bytes).
struct ApprovedJoiner {
    std::array<std::uint8_t, 4> probe{};
    std::array<std::uint8_t, 8> salt{};
    std::array<std::uint8_t, 10> token{};
};
bool approved_joiner_matches(const ApprovedJoiner&, const PublicKey& joiner, const RosterCrypto&);
struct LocalInvite {
    const DescriptorBytes* issued{};
    Timing timing{};
    // Set for an approved invite and only for one: its route must be
    // Route::approved, and only this device's Start resolves to it.
    const ApprovedJoiner* joiner{};
    [[nodiscard]] Route route() const { return joiner != nullptr ? Route::approved : Route::qr; }
};
using LocalInvites = std::array<LocalInvite, kInvites>;

// Codec only. Signing bytes does not insert a locally issued invitation.
bool issue_descriptor(const Descriptor&, const RosterCrypto&, const RosterSigner&, DescriptorBytes&);
// Refuses an invite of any route but `expected`.
bool verify_descriptor(const DescriptorBytes&, const RosterCrypto&, Descriptor&, Route expected = Route::qr);
bool scope_digest(const DescriptorBytes&, const PublicKey& joiner, const RosterCrypto&, Digest&,
                  Route expected = Route::qr);
bool sign_start(const Start&, const RosterCrypto&, const RosterSigner&, RadioFrame&);
bool verify_start(const RadioFrame&, const RosterCrypto&, Start&);
bool resolve_start(const RadioFrame&, const LocalInvites&,
                   const PublicKey& admin, std::uint64_t now, const RosterCrypto&, std::size_t& slot);
bool sign_reply(const RadioFrame& start, const Fresh&, const RosterCrypto&, const RosterSigner&, RadioFrame&);
bool verify_reply(const RadioFrame&, const PublicKey& admin, const RosterCrypto&, Reply&);
bool verify_receipt(const RadioFrame&, const PublicKey& signer, const RosterCrypto&, Decision&);
bool public_manifest(const PublicState&, const Digest& scope, const RosterCrypto&, Digest&);
// True only for the exact signing input of a QR session frame: one of the
// frame domains followed by that frame's unsigned bytes. Never a descriptor
// or a roster. A board signer for the radio join signs nothing else.
bool frame_signing_input(const std::uint8_t* bytes, std::size_t size);

// Boot-scoped authorized issuer owned by the admin's trusted local port.
// Its caller supplies a new, unique 128-bit ID from board entropy. The codec
// rejects zero but cannot attest entropy or establish uniqueness across boot.
class IssuedInvites {
public:
    bool issue(const Descriptor&, Timing, std::uint64_t now, const RosterCrypto&,
               const RosterSigner&, DescriptorBytes&, const ApprovedJoiner* joiner = nullptr);
    bool revoke(const DescriptorBytes&);
    LocalInvites view() const;
private:
    struct Entry {
        DescriptorBytes wire{};
        Timing timing{};
        std::uint64_t group{};
        std::optional<ApprovedJoiner> joiner{};
    };
    std::array<Entry, kInvites> entries_{};
    std::uint64_t last_{};
    bool busy_{};
};

// A scheduler may retry only the first exact local frame of each phase.
// Admission is checked afresh immediately before a send; queued work alone
// does not spend a copy. This is a host policy model, with no radio callbacks.
// I-392: `jitter_ms` (below kCopyJitterMs) is added to the wait before the
// next copy of that frame; after the quick copies (70 for a start, 4 for the
// others) a frame other than the start may still go every kSlowCopyMs.
class Copies {
public:
    bool offer(const RadioFrame& frame, const Timing&, std::uint64_t now);
    bool accepted(const RadioFrame& frame, const Timing&, std::uint64_t now, std::uint64_t jitter_ms = 0);
    // I-550: the peer is there and needs this frame: its next copy may go
    // `wait_ms` after the last one instead of the usual spacing. Only for a
    // frame that has gone out before, kSoonerCopies times per frame at most
    // (whatever the peer sends), and beside the quick copies, not from them.
    static constexpr unsigned kSoonerCopies = 8;
    void sooner(Kind kind, std::uint64_t wait_ms);
private:
    std::uint64_t spacing(std::size_t index, Kind kind, Side side) const;
    std::array<std::optional<std::uint64_t>, 11> sooner_{};
    std::array<unsigned, 11> sooner_used_{};
    std::array<RadioFrame, 11> frame_{};
    std::array<unsigned, 11> accepted_{};
    std::array<std::uint64_t, 11> accepted_at_{};
    std::array<std::uint64_t, 11> jitter_{};
    std::optional<Timing> timing_;
    std::uint64_t last_{};
};

// These are trusted local ports. A radio/phone payload cannot provide these
// observations. Review binds the exact frame and the current display lease.
// Persist must refuse a late positive marker after payload readback, preserve
// exact prior records across uncertainty, and atomically consume the original
// invite ID independently of the derived scope and candidate peer. A later
// retained phase may only advance the same exact transaction and identities.
// The host adapter exercises failure/readback cuts.
// D-353: a board's protocol step, the oldest partner step it serves and its
// feature bits (docs/protocol/COMPATIBILITY.md). V1: step 1, oldest 1.
struct Compatibility {
    std::uint16_t step{1};
    std::uint16_t oldest_step{1};
    std::uint64_t features{0};
};
// Whether two boards are inside each other's window.
enum class Window : std::uint8_t {
    ok = 0,
    partner_too_old = 1,  // the other board's step is below this board's oldest
    self_too_old = 2,     // this board's step is below the other board's oldest
};
[[nodiscard]] constexpr Window window_of(const Compatibility& local, const Compatibility& peer) {
    if (peer.step < local.oldest_step) return Window::partner_too_old;
    if (local.step < peer.oldest_step) return Window::self_too_old;
    return Window::ok;
}

class Authority {
public:
    virtual ~Authority() = default;
    virtual std::uint64_t now() const = 0;
    virtual LocalInvites issued_invites() const = 0;
    virtual bool fresh_unclaimed(const Nonce&) const = 0;
    // Validate the exact locally issued or accepted invite, current roster,
    // authoritative pair epoch under this local owner. Consuming an invite
    // may preserve the already-running exact transaction's authorization only.
    virtual bool current(const Descriptor&, const PublicKey& joiner, std::uint32_t epoch) const = 0;
    virtual bool approve(Review, Side, const Descriptor&, const PublicKey& peer, const Digest&) const = 0;
    virtual bool verified_handshake(const Digest& origin, const Digest& initiator_key,
                                    const Digest& responder_key, Digest& out) const = 0;
    virtual bool persist(const Retained&, std::uint64_t original_deadline) = 0;
    virtual bool readback(const Retained&) const = 0;
    virtual bool successor_readback(const std::uint8_t*, std::size_t) const = 0;
    // I-158: this board's name for the roster, a valid alias of 1..32 bytes,
    // or 0 for none. Sent in this board's admission frame.
    virtual std::size_t local_name(MemberName& /*out*/) const { return 0; }
    // D-353: this board's step, oldest partner step and feature bits, sent in
    // its admission frame.
    virtual Compatibility local_compatibility() const { return {}; }
};

class Session {
public:
    Session(Side, Timing, const RosterCrypto&, const RosterSigner&, Authority&);
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    bool begin(const DescriptorBytes&, const RadioFrame& start, const RadioFrame& reply, Route = Route::qr);
    bool admission(RadioFrame& out);
    bool accept_admission(const RadioFrame&);
    bool enter_transcript();
    bool confirmation(RadioFrame& out);
    bool accept_confirmation(const RadioFrame&);
    bool receipt(Kind, RadioFrame& out);
    bool accept_receipt(const RadioFrame&);

    // Admin's proposal is still not membership. Membership evidence requires
    // the exact verified signed successor and the authoritative readback.
    bool successor(const Roster& current, std::string_view alias, Roster& out);
    // I-158: the name the peer signed into its admission frame (empty if none
    // or not yet received). Display text only: it grants nothing.
    [[nodiscard]] std::string_view peer_name() const {
        return {reinterpret_cast<const char*>(peer_name_.data()), peer_name_bytes_};
    }
    // D-353: the peer's step, oldest step and features from its admission
    // (zero until received), and whether the two boards are in each other's
    // window. An admission outside the window is refused (not accepted).
    [[nodiscard]] const Compatibility& peer_compatibility() const { return peer_compatibility_; }
    [[nodiscard]] Window window() const { return window_; }
    bool membership(const Roster& previous, std::string_view alias,
                    const std::uint8_t* signed_successor, std::size_t bytes);
    // #546 review: the join's transaction and pair epoch, once the transcript
    // is entered (zero before), for keeping its pair keys before the prepared
    // receipt.
    [[nodiscard]] const Digest& transaction() const { return transaction_; }
    [[nodiscard]] std::uint32_t epoch() const { return epoch_; }

private:
    class Operation {
    public:
        explicit Operation(Session& owner) : owner_(owner), entered_(!owner.busy_) {
            if (entered_) owner_.busy_ = true;
            else owner_.failed_ = true;
        }
        Operation(const Operation&) = delete;
        Operation& operator=(const Operation&) = delete;
        ~Operation() { if (entered_) owner_.busy_ = false; }
        explicit operator bool() const { return entered_; }
    private:
        Session& owner_;
        bool entered_;
    };
    bool live(std::uint64_t reserve = 1);
    bool local_binding(Kind, const Digest&, RadioFrame&);
    bool peer_binding(Kind, const Digest&, const RadioFrame&);
    bool shape_successor(const Roster&, std::string_view, Roster&);
    bool decision(Kind, Decision& out) const;
    Retained retained(const Decision&) const;
    const Side local_;
    const Timing timing_;
    const RosterCrypto& crypto_;
    const RosterSigner& signer_;
    Authority& authority_;
    Descriptor descriptor_{};
    PublicKey joiner_{}, local_key_{}, peer_{};
    Digest scope_{}, origin_{}, transcript_{}, manifest_{}, transaction_{};
    PublicState state_{};
    Fresh initiator_{}, responder_{};
    std::uint32_t epoch_{};
    std::uint64_t deadline_{}, last_{};
    RadioFrame local_admission_{}, local_confirmation_{}, peer_admission_frame_{}, peer_confirmation_frame_{};
    std::optional<Decision> local_decision_, peer_decision_;
    RadioFrame staged_receipt_{}, peer_receipt_{};
    Digest successor_digest_{};
    MemberName peer_name_{};
    std::uint8_t peer_name_bytes_{};
    Compatibility peer_compatibility_{0, 0, 0};
    Window window_{Window::ok};
    bool active_{}, failed_{}, busy_{}, peer_admission_{}, peer_confirmation_{}, membership_complete_{};
};

// Recovery authenticates retained evidence only. It provides no Session rearm
// and no authority to start a roster change or new invitation after reboot.
class RecoveryProbe {
public:
    RecoveryProbe(const Retained&, const RosterCrypto&, const RosterSigner&, Authority&);
    RecoveryProbe(const RecoveryProbe&) = delete;
    RecoveryProbe& operator=(const RecoveryProbe&) = delete;
    bool challenge(const Nonce&, RadioFrame&);
    bool observe(const RadioFrame&, Kind& peer_stage);
private:
    const Retained retained_;
    const RosterCrypto& crypto_;
    const RosterSigner& signer_;
    Authority& authority_;
    RadioFrame pending_{};
    bool consumed_{};
};
bool recovery_reply(const Retained& retained, const RadioFrame& challenge,
                    const Nonce&, const RosterCrypto&, const RosterSigner&, Authority&, RadioFrame&);

}  // namespace opentrail::identity::roster::qr
