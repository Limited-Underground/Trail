#pragma once
// I-159: introduced pairs between two members of one group
// (GROUP_PAIRWISE_V1.md, "Introduced pairs", "Restart and rekey",
// "Recovery of interrupted pairs"; implementation order step 2 on the board).
//
// The admin's signed roster vouches for every member. Two members who are not
// the admin set up their own pair over the radio, with no in-person step:
// - the newer member (by its "added in" roster version) starts the first
//   handshake and the older member's board answers it: since D-375
//   (2026-12-22) no member taps to accept another, the admin-signed roster is
//   the consent (D-059 part 4 had asked the older member for one tap);
// - after a restart or recovery each pair rekeys on its own, with no tap
//   (D-059): either side may start, the higher epoch wins a crossing;
// - the handshake, epochs, crossing rules and every check against the roster
//   are GroupState's (group_pair.hpp); the durable history, activation intent
//   and the four Packet-v1 lanes of each binding are GroupPairRecords'.
//   This class only carries their messages over the radio, keeps the fresh
//   ephemeral secrets, derives the pair's keys and hands a committed pair to
//   the messenger as a link.
//
// Radio frames (one per message, raw, at most 219 bytes; integers big-endian):
//   header    = "OTGP" | version 1 | kind | group ID (8) | sender fingerprint
//               prefix (8) | recipient fingerprint prefix (8) | epoch (4)
//   start     = header | purpose (1) | roster version (4) | roster digest (32) |
//               lifetime ms (4) | ephemeral (32) | challenge (32) | boot token
//               (16) | initiator signature over the start (64)
//   reply     = header | ephemeral (32) | challenge (32) | boot token (16) |
//               responder signature over the binding (64)
//   confirm   = header | initiator signature over the binding (64)
//   activated = header | activation tag (16)
// The receiver rebuilds the full signed values from its own roster: the
// admin fingerprint from the group, the full fingerprints of both members.
// A prefix that names no member of this board's roster is ignored.
//
// Keys: the binding both identities signed pins both X25519 ephemerals.
//   shared     = X25519(own ephemeral secret, peer ephemeral)
//   transcript = SHA-256(binding bytes)
//   prk        = HKDF-SHA256-Extract(salt = transcript, shared)
//   okm        = HKDF-SHA256-Expand(prk, "OpenTrail introduced group pair keys v1", 96)
//              = initiator-to-responder key | responder-to-initiator key | activation key
//   tag        = HKDF-SHA256-Expand(activation key, "OpenTrail introduced group pair activated v1", 16)
// The keys live in memory only and are never kept across a restart (the
// design's rule for introduced pairs); the next boot rekeys.
//
// Activation: the responder commits when the initiator's confirm verifies
// (both identities have then signed the full binding, its own fresh challenge
// included), then sends the activation tag. The initiator commits when the tag
// matches, which proves the responder derived the same keys. A lost confirm or
// tag is repeated when the peer repeats its earlier message; an initiator with
// no tag after 60 seconds gives up and starts a rekey (never resumes).
//
// One instance, on the app task. Nothing here is thread safe.
#include <array>
#include <cstdint>
#include <optional>

#include "opentrail/durable_group_roster.hpp"
#include "opentrail/group_pair.hpp"
#include "opentrail/group_pair_channel.hpp"
#include "opentrail/group_pair_records.hpp"
#include "opentrail/radio_transport.hpp"

namespace opentrail::companion {

namespace introduced_wire {
inline constexpr std::array<std::uint8_t, 4> kMagic{'O', 'T', 'G', 'P'};
inline constexpr std::uint8_t kVersion = 1;
enum class Kind : std::uint8_t { start = 1, reply = 2, confirm = 3, activated = 4 };
inline constexpr std::size_t kPrefixBytes = 8;
inline constexpr std::size_t kTagBytes = 16;
inline constexpr std::size_t kHeaderBytes = 4 + 1 + 1 + 8 + kPrefixBytes + kPrefixBytes + 4;
inline constexpr std::size_t kStartBytes = kHeaderBytes + 1 + 4 + identity::roster::kDigestBytes + 4 +
    identity::roster::kEphemeralBytes + identity::roster::kChallengeBytes + identity::roster::kBootTokenBytes +
    identity::roster::kSignatureBytes;
inline constexpr std::size_t kReplyBytes = kHeaderBytes + identity::roster::kEphemeralBytes +
    identity::roster::kChallengeBytes + identity::roster::kBootTokenBytes + identity::roster::kSignatureBytes;
inline constexpr std::size_t kConfirmBytes = kHeaderBytes + identity::roster::kSignatureBytes;
inline constexpr std::size_t kActivatedBytes = kHeaderBytes + kTagBytes;
inline constexpr std::size_t kMaximumFrameBytes = kStartBytes;
// The Heltec radio cap is 236 bytes per payload (D-137).
static_assert(kHeaderBytes == 34 && kStartBytes == 219 && kReplyBytes == 178 && kConfirmBytes == 98 &&
              kActivatedBytes == 50 && kMaximumFrameBytes <= 236);
}  // namespace introduced_wire

// What the app shows for one other member of a group (OTGC 15).
enum class IntroducedPairState : std::uint8_t {
    none = 0,           // not an introduced pair of this board (the admin, itself, not listed)
    connected = 1,      // keys on this boot: texts and positions reach this member
    needs_your_ok = 2,  // no longer reported (D-375: no member taps); kept so the value stays reserved
    waiting = 3,        // waiting for the other member's board to be in range
    connecting = 4,     // a handshake is running
    failed = 5,         // storage refused or failed; retried later
};

class IntroducedPairsPort {
public:
    virtual ~IntroducedPairsPort() = default;
    // This board's identity public key, false while unavailable.
    [[nodiscard]] virtual bool local(identity::roster::PublicKey& out) = 0;
    [[nodiscard]] virtual const identity::roster::RosterCrypto& crypto() = 0;
    // A signer for introduced-pair start and binding inputs only, with this
    // board's identity; null while the identity is held elsewhere.
    [[nodiscard]] virtual const identity::roster::RosterSigner* signer() = 0;
    // Cryptographically strong bytes, or false.
    [[nodiscard]] virtual bool random(std::uint8_t* out, std::size_t size) = 0;
    // The board's roster and pair index stores (shared with the group owner,
    // used on the same task), and the introduced pair records and lanes.
    [[nodiscard]] virtual persistence::PersistentKvBackend& rosters() = 0;
    [[nodiscard]] virtual persistence::PersistentKvBackend& catalog() = 0;
    [[nodiscard]] virtual persistence::PersistentKvBackend& pair_records() = 0;
};

class GroupIntroducedPairs final {
public:
    static constexpr std::size_t kGroups = 4;
    static constexpr std::size_t kPeers = identity::roster::kMaximumPeers;  // other non-admin members
    static constexpr std::size_t kLinks = kGroups * kPeers;
    static_assert(kPeers == 4 && kLinks == 16);
    // How often each held roster is checked against its store (a roster or
    // consent written by the group owner shows up here within this time).
    static constexpr std::uint64_t kReloadMs = 10000;
    // A start, a confirm or a tag is sent again this often while it waits.
    static constexpr std::uint64_t kResendMs = 6000;
    // After a start's 60-second lifetime ends unanswered, the next start waits
    // this long; each further unanswered round doubles the wait, up to
    // kMaximumStartGapMs. A roster change, a tap (invalidate()) or any frame
    // heard from that member brings it back to kStartGapMs (I-159 review).
    static constexpr std::uint64_t kStartGapMs = 20000;
    static constexpr std::uint64_t kMaximumStartGapMs = 600000;
    // A rekey after a restart: the board with the higher fingerprint waits
    // this long first, so two restarted boards rarely cross.
    static constexpr std::uint64_t kRekeyDelayMs = 8000;
    // Storage failures and refused records are tried again after this long.
    static constexpr std::uint64_t kFailureRetryMs = 30000;
    static constexpr std::size_t kOutbox = 4;

    // A committed introduced pair, for the messenger. The lane storage stays
    // valid until the listener hears that this index ends.
    struct Link {
        std::uint64_t group{0};
        identity::roster::PublicKey peer{};
        identity::roster::PublicKey admin{};
        std::uint32_t epoch{0};
        identity::roster::Digest transaction{};  // the binding transcript
        GroupPairChannel::Key transmit{}, receive{};
        bool local_is_initiator{false};
        GroupPairChannel::Lanes lanes{};
    };
    struct Counters {
        std::uint32_t starts{0}, replies{0}, confirms{0}, activations{0}, committed{0}, refused{0},
            storage_errors{0}, frames_sent{0}, frames_dropped{0}, groups_loaded{0};
    };
    // Told before a link's lanes go away (rekey, roster change, reset).
    using LinkEnding = void (*)(void* context, std::size_t index);

    GroupIntroducedPairs(IntroducedPairsPort& port, radio::RadioTransport& radio);
    ~GroupIntroducedPairs();
    GroupIntroducedPairs(const GroupIntroducedPairs&) = delete;
    GroupIntroducedPairs& operator=(const GroupIntroducedPairs&) = delete;

    void set_listener(LinkEnding ending, void* context) {
        ending_ = ending;
        ending_context_ = context;
    }

    // Radio: true when the frame was an introduced-pair frame (taken or refused).
    bool on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms);
    void service(std::uint64_t now_ms);
    // A roster or a member's acceptance changed: check the stores on the next poll.
    // Unanswered starts go back to the shortest gap.
    void invalidate() {
        reload_at_ = 0;
        calm_ = true;
    }

    // The committed link at `index` (group slot * kPeers + peer slot). The
    // lane storage is checked and filled only when `lanes` is true (it reads
    // the stored lanes); without it only the names, keys and transcript.
    [[nodiscard]] bool link(std::size_t index, Link& out, bool lanes = true);
    // The messenger opened this link's lanes: later opens are not blank.
    void link_opened(std::size_t index, const identity::roster::Digest& transaction);
    [[nodiscard]] IntroducedPairState state(std::uint64_t group, const identity::roster::PublicKey& member);
    // True only while a frame waits to be sent (the waits between starts and
    // resends do not hold back other radio traffic).
    [[nodiscard]] bool has_work() const { return outbox_.front().used; }
    // The wait after the current or next unanswered start (tests).
    [[nodiscard]] std::uint64_t start_gap(std::size_t index) const;
    // Drops every link, secret and attempt (radio loss, factory reset, close).
    void reset();
    [[nodiscard]] const Counters& counters() const { return counters_; }

private:
    using Secret = std::array<std::uint8_t, 32>;
    using Tag = std::array<std::uint8_t, introduced_wire::kTagBytes>;
    enum class Stage : std::uint8_t { none, activating, committed };
    struct Answer {
        bool live{false};
        identity::roster::Ephemeral ephemeral{};
        Secret secret{};
        std::uint64_t at{0};
    };
    struct Peer {
        bool used{false};
        identity::roster::PublicKey key{};
        identity::roster::Fingerprint fingerprint{};
        std::uint32_t added{0};
        bool peer_newer{false};  // added after this board: it starts, this board answers (needs consent)
        // One of holders_, or null.
        persistence::GroupPairRecords* records{nullptr};
        bool hydrated{false};
        bool failed{false};
        std::uint64_t retry_at{0};
        // Own start (initiator).
        bool own{false};
        std::array<std::uint8_t, introduced_wire::kStartBytes> start_frame{};
        Secret own_secret{};
        identity::roster::Ephemeral own_ephemeral{};
        std::uint64_t own_started{0}, own_sent{0}, next_start{0};
        std::uint64_t gap{kStartGapMs};  // after the next unanswered start
        // Answers awaiting a confirm (responder), one per GroupState pending slot.
        std::array<Answer, identity::roster::kAnswersPerWindow> answers{};
        // The binding being activated or committed.
        Stage stage{Stage::none};
        std::uint64_t binding{0};
        std::uint32_t epoch{0};
        bool initiator{false};
        identity::roster::Digest transcript{};
        GroupPairChannel::Key transmit{}, receive{};
        Tag tag{};
        identity::roster::Signature reply_signature{}, confirm_signature{};
        std::uint64_t activate_until{0}, resend_at{0};
        bool lanes_started{false};
    };
    struct Group {
        std::size_t slot{0};
        std::uint64_t id{0};
        identity::roster::PublicKey admin{};
        identity::roster::Fingerprint admin_fingerprint{};
        std::uint32_t minimum_version{1};
        bool active{false};
        identity::roster::Digest digest{};
        std::uint32_t version{0};
        std::uint32_t local_added{0};
        std::optional<identity::roster::DurableGroupRoster> roster;
        std::optional<identity::roster::GroupState> state;
        std::array<Peer, kPeers> peers{};
    };
    struct Outgoing {
        bool used{false};
        std::uint8_t size{0};
        std::array<std::uint8_t, introduced_wire::kMaximumFrameBytes> bytes{};
    };
    class Random final : public identity::roster::RandomSource {
    public:
        explicit Random(IntroducedPairsPort& port) : port_(port) {}
        bool fill(std::uint8_t* out, std::size_t size) override { return port_.random(out, size); }
    private:
        IntroducedPairsPort& port_;
    };
    struct Header {
        introduced_wire::Kind kind{};
        std::uint64_t group{0};
        std::array<std::uint8_t, introduced_wire::kPrefixBytes> sender{}, recipient{};
        std::uint32_t epoch{0};
    };

    void sync(std::uint64_t now_ms);
    void open_group(std::size_t slot, const identity::roster::DurableRosterSlot& found, std::uint64_t now_ms);
    void refresh_group(Group& group, std::uint64_t now_ms);
    void sync_peers(Group& group, std::uint64_t now_ms);
    bool add_peer(Group& group, Peer& peer, std::uint64_t now_ms);
    void drop_peer(Group& group, std::size_t index);
    void drop_group(std::size_t slot);
    void end_link(Group& group, std::size_t index);
    void forget_binding(Peer& peer);
    // A new records owner for `peer` in a free holder (never null: one holder
    // more than peers), and its release.
    [[nodiscard]] persistence::GroupPairRecords* hold(Group& group, Peer& peer);
    void release(persistence::GroupPairRecords*& records);
    // A verified new binding's owner replaces the peer's (its link ends).
    void adopt(Group& group, Peer& peer, persistence::GroupPairRecords* staged);
    void calm(Peer& peer, std::uint64_t now_ms);
    void serve_peer(Group& group, std::size_t index, std::uint64_t now_ms);
    void begin_start(Group& group, Peer& peer, std::uint64_t now_ms);
    [[nodiscard]] bool derive(Peer& peer, const identity::roster::VerifiedPairBinding& proof, const Secret& secret);
    [[nodiscard]] bool commit(Group& group, Peer& peer);

    void on_start(Group& group, Peer& peer, const Header& header, const std::uint8_t* body, std::uint64_t now_ms);
    void on_reply(Group& group, Peer& peer, const Header& header, const std::uint8_t* body, std::uint64_t now_ms);
    void on_confirm(Group& group, Peer& peer, const Header& header, const std::uint8_t* body, std::uint64_t now_ms);
    void on_activated(Group& group, Peer& peer, const Header& header, const std::uint8_t* body);

    [[nodiscard]] std::size_t header(std::uint8_t* out, introduced_wire::Kind kind, const Group& group,
                                     const Peer& peer, std::uint32_t epoch) const;
    void queue(const std::uint8_t* bytes, std::size_t size);
    void send_reply(const Group& group, const Peer& peer, std::uint32_t epoch, const identity::roster::PairReply& reply);
    void send_confirm(const Group& group, const Peer& peer);
    void send_activated(const Group& group, const Peer& peer);
    void pump(std::uint64_t now_ms);
    [[nodiscard]] Group* group_for(std::uint64_t id);
    [[nodiscard]] Peer* peer_for(Group& group, const std::array<std::uint8_t, introduced_wire::kPrefixBytes>& prefix,
                                 std::size_t& index);
    [[nodiscard]] static std::size_t link_index(const Group& group, std::size_t peer) {
        return group.slot * kPeers + peer;
    }

    IntroducedPairsPort& port_;
    radio::RadioTransport& radio_;
    Random random_;
    LinkEnding ending_{nullptr};
    void* ending_context_{nullptr};
    identity::roster::PublicKey local_{};
    identity::roster::Fingerprint local_fingerprint_{};
    bool have_local_{false};
    identity::roster::BootToken boot_{};
    bool have_boot_{false};
    std::optional<persistence::GroupPairIndex> index_;
    std::array<std::optional<Group>, kGroups> groups_{};
    std::array<Outgoing, kOutbox> outbox_{};
    // Records owners (about 1.7 KB each), kept off the app task stack
    // (I-149): one per peer plus a spare, so a new binding is checked in its
    // own owner while the committed one keeps its lanes until it verifies.
    std::array<std::optional<persistence::GroupPairRecords>, kLinks + 1> holders_{};
    // Roster bytes, kept off the app task stack (I-149).
    std::array<std::uint8_t, identity::roster::kMaximumRosterBytes> roster_scratch_{};
    std::uint64_t reload_at_{0};
    bool calm_{false};
    Counters counters_{};
};

}  // namespace opentrail::companion
