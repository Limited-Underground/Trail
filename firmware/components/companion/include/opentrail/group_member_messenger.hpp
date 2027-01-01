#pragma once
// F8 member messages (GROUP_PAIRWISE_V1.md, "Member messages on the board").
//
// A group text is sent once to each other member over that member's own pair
// link (GroupPairChannel). On V1 boards the only pairs are the QR-joined ones
// (D-179): the admin has one with every joined member, and each member has
// one with the admin. I-159 adds introduced pairs between two members
// (GroupIntroducedPairs): once committed they are links like the others, so a
// member's text reaches every member it has a pair with; the result says how
// many members have no pair yet. There is no relaying.
//
// Inside each DATA plaintext the first byte names the content:
//   3  group text: the 14-byte group header and 1 to 80 bytes of UTF-8;
//   5  group position (I-212): a location::v1 group frame (OTLP) naming the
//      group, the roster version and digest, and either the sender's position
//      and fix age or "stopped";
//   6  roster piece: roster version (4), total size (2), offset (2), bytes.
// The admin board sends its current signed roster to each member over the
// pair, in order, one piece at a time, until each piece is acknowledged. The
// member offers the complete roster to its durable roster owner, which checks
// the admin signature and the chain. A partial roster is never used.
//
// Receiving (the admission gate runs before the replay floor moves, so a
// refused frame gets no ACK and its sender tries again):
// - texts only from a member of this board's current roster, with this board
//   on it too, naming no newer roster and no other roster of the same version;
// - roster pieces only on a member board, from the pair with the admin;
// - positions only from a member of this board's current roster, with this
//   board on it too, naming exactly that roster, and only while its location
//   rule is not off;
// - each text is shown once per sender and number (GroupReceiveState), with
//   missing numbers and conflicts reported.
//
// One instance, on the app task, owns every group pair link. Nothing here is
// thread safe. The port supplies identity, rosters, kept pair keys and
// storage; it is the only authority the messenger has.
#include <array>
#include <cstdint>
#include <optional>

#include "opentrail/group_frame.hpp"
#include "opentrail/group_member_leave.hpp"
#include "opentrail/group_introduced_pairs.hpp"
#include "opentrail/group_kept_inbox.hpp"
#include "opentrail/group_ended_progress.hpp"
#include "opentrail/group_kept_outbox.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/group_pair_channel.hpp"
#include "opentrail/group_qr_pair_keys.hpp"
#include "opentrail/group_qr_pair_lanes.hpp"
#include "opentrail/group_receive_state.hpp"
#include "opentrail/v1_location_frame.hpp"
#include "opentrail/v1_location_stays_on.hpp"

// Direct messages between a server's board and one member
// (docs/security/SERVER_DIRECT_MESSAGES_V1.md): not in a normal build.
#ifndef OPENTRAIL_SERVER_DIRECT
#define OPENTRAIL_SERVER_DIRECT 0
#endif
#if OPENTRAIL_SERVER_DIRECT
#include "opentrail/server_direct.hpp"
#endif

namespace opentrail::companion {

namespace group_member_wire {
inline constexpr std::uint8_t kText = 3;
inline constexpr std::uint8_t kPosition = 5;
inline constexpr std::uint8_t kRosterPiece = 6;
// D-377 part 3 (kind 7 is the leave): "want", a receiver asking the sender
// for a number missing from its window; "gone", the sender's answer when it
// no longer keeps that text. Both are the kind and the number (4 bytes); the
// pair names the group and the two members.
inline constexpr std::uint8_t kWant = 8;
inline constexpr std::uint8_t kGone = 9;
inline constexpr std::size_t kGapPlaintext = 1 + 4;
inline constexpr std::size_t kRosterHeader = 1 + 4 + 2 + 2;
inline constexpr std::size_t kRosterPieceBytes = GroupPairChannel::kPlaintextBytes - kRosterHeader;
inline constexpr std::size_t kTextPlaintext = 1 + delivery::kGroupFrameHeaderBytes + delivery::kGroupBodyMaxBytes;
inline constexpr std::size_t kPositionPlaintext = 1 + location::v1::kMaximumLocationFrameBytes;
static_assert(kLeavePlaintext <= GroupPairChannel::kPlaintextBytes &&
              kLeaveSignatureBytes == identity::roster::kSignatureBytes);
static_assert(kRosterPieceBytes == 94 && kTextPlaintext == 95 && kTextPlaintext <= GroupPairChannel::kPlaintextBytes);
static_assert(kPositionPlaintext == 65 && kPositionPlaintext <= GroupPairChannel::kPlaintextBytes);
}  // namespace group_member_wire

// This board's view of one group, from its durable roster.
struct GroupMemberView {
    identity::roster::PublicKey admin{};
    std::uint32_t version{0};
    identity::roster::Digest digest{};
    identity::roster::LocationRule rule{identity::roster::LocationRule::off};
    std::size_t member_count{0};
    std::array<identity::roster::PublicKey, identity::roster::kMaximumMembers> members{};
    // The roster version each member was added in (its current membership).
    std::array<std::uint32_t, identity::roster::kMaximumMembers> added_in{};
    // I-158 (D-231): the admin ended the group. The admin board still delivers
    // this roster to each member; no text or position goes or is taken, and a
    // "stopped" still goes so the others' pins clear.
    bool ended{false};
};

class GroupMessengerPort {
public:
    virtual ~GroupMessengerPort() = default;
    // This board's identity public key, or false while unavailable.
    [[nodiscard]] virtual bool local(identity::roster::PublicKey& out) = 0;
    [[nodiscard]] virtual bool fingerprint(const identity::roster::PublicKey&, identity::roster::Fingerprint&) = 0;
    // The kept QR pair at a fixed position (GroupQrPairKeys::at).
    [[nodiscard]] virtual bool pair_at(std::size_t group_slot, std::size_t peer_slot, std::uint64_t& group,
                                       persistence::GroupQrPairKeys::Entry& out) = 0;
    // I-518: whether the QR pair records can be read now. While false, a pair
    // `pair_at` does not find has not ended: it and its waiting texts stay, and
    // the next refresh asks again.
    [[nodiscard]] virtual bool pairs_readable() { return true; }
    // I-518: a waiting text will not reach `members` more members, and why
    // (for the board's log; never the text itself).
    enum class TextDrop : std::uint8_t {
        pair_ended,          // the pair with that member ended or was replaced
        left_group,          // the roster no longer lists that member
        group_ended,         // the admin ended the group
        added_again,         // removed and added again after the text was written
        expired,             // waited kSentLifetimeMs
        expired_unreadable,  // the same, with the pair records unreadable at the end
        evicted,             // newer texts needed its place
        cleared,             // Clear or Stop Trust
    };
    virtual void text_dropped(std::uint64_t group, std::uint32_t number, unsigned members, TextDrop reason) {
        (void)group, (void)number, (void)members, (void)reason;
    }
    // F12: records in that pair's key record that its four lanes have started
    // (GroupQrPairKeys::mark_lanes_started). True once kept.
    [[nodiscard]] virtual bool mark_lanes_started(std::size_t group_slot, std::size_t peer_slot,
                                                  const identity::roster::Digest& transaction) = 0;
    // True when this board is the admin of that group (it holds a roster slot
    // it created). Read from slot metadata; grants nothing by itself.
    [[nodiscard]] virtual bool owns_group(std::uint64_t group) = 0;
    // The active roster this board holds for that group; false when none.
    [[nodiscard]] virtual bool view(std::uint64_t group, GroupMemberView& out) = 0;
    // Admin board: the exact signed bytes of its current roster of that group.
    [[nodiscard]] virtual std::size_t signed_roster(std::uint64_t group, std::uint8_t* out, std::size_t capacity) = 0;
    // Member board: a complete roster received from that group's admin.
    // True once it is this board's durable roster (accepted or a duplicate).
    [[nodiscard]] virtual bool offer_roster(std::uint64_t group, const identity::roster::PublicKey& admin,
                                            const std::uint8_t* bytes, std::size_t size) = 0;
    [[nodiscard]] virtual persistence::PersistentKvBackend& lane_storage() = 0;
    // I-524: a microsecond clock for frame_times(); 0 when the platform has none.
    [[nodiscard]] virtual std::int64_t clock_us() { return 0; }
    [[nodiscard]] virtual persistence::PersistentKvBackend& number_storage() = 0;
    [[nodiscard]] virtual persistence::PersistentKvBackend& receive_storage() = 0;
    // I-212 and D-286: whether this board shares with that group (the person's
    // kept choice, or today's app lease) and its position when it has a fresh
    // fix. A lease frame names the roster the phone consented under; a frame
    // with roster_version 0 takes the roster this board holds when it goes.
    [[nodiscard]] virtual location::v1::Share position(std::uint64_t group, std::uint64_t now_ms) {
        (void)group;
        (void)now_ms;
        return {};
    }
    // I-159: the committed introduced pair at `index` (GroupIntroducedPairs::link),
    // with its lane storage only when `lanes` is true. The default has none.
    [[nodiscard]] virtual bool introduced_at(std::size_t index, bool lanes, GroupIntroducedPairs::Link& out) {
        (void)index;
        (void)lanes;
        (void)out;
        return false;
    }
    // The messenger opened that link's lanes (later opens are not blank).
    virtual void introduced_opened(std::size_t index, const identity::roster::Digest& transaction) {
        (void)index;
        (void)transaction;
    }
    // D-337 (I-425): sign a leave body with this board's identity.
    [[nodiscard]] virtual bool sign_leave(const std::uint8_t* body, std::size_t size,
                                          identity::roster::Signature& out) {
        (void)body;
        (void)size;
        (void)out;
        return false;
    }
    // D-337: check a member's leave signature.
    [[nodiscard]] virtual bool verify_leave(const identity::roster::PublicKey& member, const std::uint8_t* body,
                                            std::size_t size, const identity::roster::Signature& signature) {
        (void)member;
        (void)body;
        (void)size;
        (void)signature;
        return false;
    }
    // D-337, admin board: sign and store roster N+1 without `member`. True once
    // stored (or when the member is no longer listed).
    [[nodiscard]] virtual bool remove_member(std::uint64_t group, const identity::roster::PublicKey& member) {
        (void)group;
        (void)member;
        return false;
    }
    // D-337 review: a member board's waiting leave is kept across a restart (one
    // at a time): the group and the roster version it signs. True once kept.
    [[nodiscard]] virtual bool keep_leave(std::uint64_t group, std::uint32_t version) {
        (void)group;
        (void)version;
        return false;
    }
    // The kept leave, if any (unavailable: the store could not be read now).
    enum class KeptLeave : std::uint8_t { none, kept, unavailable };
    [[nodiscard]] virtual KeptLeave kept_leave(std::uint64_t& group, std::uint32_t& version) {
        (void)group;
        (void)version;
        return KeptLeave::none;
    }
    // The admin acknowledged the leave (or it is no longer needed): the kept
    // record goes, and (D-340) pair keys a Stop Trust left for the leave go too.
    virtual void leave_done(std::uint64_t group) { (void)group; }
    // #549 review: the leave is over because this board is a member again (a
    // newer membership): the kept record goes, and pair keys a Stop Trust left
    // for it stay (they may already be the new join's).
    virtual void leave_dropped(std::uint64_t group) { (void)group; }
    // I-504: a received text was kept for the phone under `serial` (for the
    // board's log; never the text itself).
    virtual void text_kept(std::uint64_t group, const identity::roster::PublicKey& sender, std::uint32_t number,
                           std::uint32_t serial) {
        (void)group, (void)sender, (void)number, (void)serial;
    }
    // D-377 part 1 (I-465): where received texts are kept until the phone
    // collects them (GroupKeptInbox). Null keeps them in RAM only, as before.
    [[nodiscard]] virtual persistence::PersistentKvBackend* inbox_storage() { return nullptr; }
    // D-377 part 2: where sent texts are kept until every recipient confirmed
    // them (GroupKeptOutbox). Null keeps them in RAM only.
    [[nodiscard]] virtual persistence::PersistentKvBackend* outbox_storage() { return nullptr; }
    // I-499: where an ended group's progress is kept (GroupEndedProgress).
    // Null keeps it in RAM only.
    [[nodiscard]] virtual persistence::PersistentKvBackend* ended_storage() { return nullptr; }
#if OPENTRAIL_SERVER_DIRECT
    // Where private texts with a server are kept. False: this board does not
    // have the feature, and their kinds stay unknown.
    struct DirectParts {
        persistence::PersistentKvBackend* inbox{nullptr};
        persistence::PersistentKvBackend* outbox{nullptr};
        persistence::PersistentKvBackend* state{nullptr};
        bool gateway{false};  // this board may be a server's board
    };
    [[nodiscard]] virtual bool direct_parts(DirectParts& out) {
        (void)out;
        return false;
    }
    [[nodiscard]] virtual bool direct_random(std::uint8_t* out, std::size_t size) {
        (void)out, (void)size;
        return false;
    }
#endif
    // I-314: a member board holds the admin's "group ended" roster and the
    // admin has gone quiet on that pair (it has the member's ACK): the
    // group's pair keys can go. True once they are gone.
    [[nodiscard]] virtual bool wipe_ended_group_keys(std::uint64_t group) {
        (void)group;
        return false;
    }
};

class GroupMemberMessenger final {
public:
    // QR-joined pairs first (GroupQrPairKeys positions), then introduced pairs
    // (GroupIntroducedPairs positions, I-159).
    static constexpr std::size_t kQrPairs =
        persistence::GroupQrPairKeys::kGroups * persistence::GroupQrPairKeys::kPeers;
    static constexpr std::size_t kIntroducedPairs = GroupIntroducedPairs::kLinks;
    static constexpr std::size_t kPairs = kQrPairs + kIntroducedPairs;
    static_assert(kPairs <= 64, "delivery masks hold one bit per pair position");
    static constexpr std::size_t kLive = 3;      // pair links open at once
    // D-377 part 2: sent texts kept until every recipient confirmed them, at
    // most kSentPerGroup per group, each for kSentLifetimeMs of running time.
    static constexpr std::size_t kSent = delivery::GroupKeptOutbox::kSlots;
    static constexpr std::size_t kSentPerGroup = delivery::GroupKeptOutbox::kPerGroup;
    static constexpr std::uint32_t kSentLifetimeMs = delivery::GroupKeptOutbox::kLifetimeMs;
    static constexpr std::size_t kInbox = 16;    // received texts kept for the phone
    static constexpr std::uint64_t kRefreshMs = 2000;
    // I-418 (bench 2026-12-19/20): each roster view reads and verifies the
    // group's roster on the board (with the admin question beside it), about
    // 250 ms per group; with three groups every 10 s that was an 830 ms pass.
    // Every roster the board stores calls invalidate() (the group owner's
    // roster_stored), so this period is only a safety net. Bench 2026-12-20:
    // at 60 s each board still had one ~0.9 s pass a minute (views 675-710 ms,
    // the admin question 223-240 ms with four groups): 10 minutes now.
    static constexpr std::uint64_t kViewMs = 600000;
    static constexpr std::uint64_t kRetryMs = 15000;
    // I-537: after a restart the "stopped" goes to one member at a time; each
    // may open that member's link (about 700 ms on the board).
    static constexpr std::uint64_t kRestartStopGapMs = 2000;
    // I-212 positions (GROUP_PAIRWISE_V1.md rules 4 and 6): the first at once,
    // then one per interval while sharing is on and there is a fresh fix (none:
    // nothing goes); one "stopped" when it ends. D-288: every 5 minutes.
    // D-059 part 3 as amended by D-313 (I-338): a member not heard from (no
    // authentic frame or ACK) for kSilentMs gets one position per
    // kSilentCheckInMs only, so two members who were out of range of each
    // other find each other again by themselves; the full rate comes back as
    // soon as it is heard. A "stopped" still goes (it ends what that member
    // may hold).
    static constexpr std::uint64_t kPositionIntervalMs = location::v1::kShareIntervalMs;
    static constexpr std::uint64_t kSilentMs = 600000;
    static constexpr std::uint64_t kSilentCheckInMs = 1800000;
    // I-533: texts to a member that left a round unanswered also go on a timer,
    // because a member that is near but has nothing to send is never heard. A
    // round sends the oldest waiting text only (up to 4 frames in 20 s). The
    // waits start again when the member is heard or a new text is sent; after
    // the last one it is one round per kTextTryMs, or per kSilentCheckInMs once
    // the member is silent for kSilentMs (as D-313 for positions).
    static constexpr std::array<std::uint32_t, 3> kFirstTextTriesMs{60000, 120000, 300000};
    static constexpr std::uint64_t kTextTryMs = 600000;
    // I-633: "Need assistance" is tried again this soon while the member was
    // heard within kSilentMs. The member list, sent again after every
    // unanswered text, used to find such a member; it no longer goes each time.
    static constexpr std::uint64_t kUrgentTryMs = 30000;
    static constexpr std::uint64_t kDoubtGapMs = 2000;
    // One timed round at a time on the whole board, and this long after an
    // unanswered one: silent members never take more than one of the kLive
    // links, and people-nearby frames get their turn between rounds.
    static constexpr std::uint64_t kTextTryGapMs = 30000;
    // D-377 part 3: the missing numbers asked for per member (newest first),
    // each at most once per kAskIntervalMs and only from a member heard
    // within kSilentMs; "gone" answers waiting to go per pair.
    static constexpr std::size_t kAsks = 8;
    static constexpr std::uint64_t kAskIntervalMs = 600000;
    // D-481: the texts an urgent one passed follow it within seconds; numbers
    // still missing after this long are asked for.
    static constexpr std::uint64_t kPassedTextsMs = 120000;
    static constexpr std::size_t kGoneQueue = 4;
    // I-314: a member's pair keys of an ended group go once nothing has come
    // from the admin on that pair for this long after the end was seen (an
    // admin missing the member's ACK sends the roster again within kRetryMs,
    // and the member must still answer it).
    static constexpr std::uint64_t kEndedQuietMs = 120000;
    // A received position shows as current until kStalePinMs old, as stale
    // until kRemovePinMs, then is dropped (D-288: 2.5 and 4 intervals).
    static constexpr std::uint32_t kStalePinMs = location::v1::kSharedStalePinMs;
    static constexpr std::uint32_t kRemovePinMs = location::v1::kSharedRemovePinMs;

    // not_taken: surely not kept and never sent, so it may be sent again.
    // uncertain: storing it failed after a possible write, so a restart may
    // still find and send it.
    enum class Status : std::uint8_t { ok, unavailable, refused, missing, not_taken, uncertain };
    struct SendResult {
        Status status{Status::unavailable};
        std::uint32_t number{0};
        std::uint8_t recipients{0};  // members with a pair, sent to
        std::uint8_t no_pair{0};     // other members without a pair yet
    };
    struct Delivery {
        std::uint8_t delivered{0}, total{0}, failed{0}, no_pair{0};
    };
    struct Inbound {
        std::uint32_t serial{0};
        std::uint64_t group{0};
        identity::roster::PublicKey sender{};
        std::uint32_t number{0};
        bool conflict{false};
        std::uint8_t missing_before{0};
        std::uint8_t size{0};
        std::array<std::uint8_t, delivery::kGroupBodyMaxBytes> text{};
    };
    struct Counters {
        std::uint32_t sent{0}, delivered{0}, failed{0}, received{0}, refused{0}, rosters_sent{0},
            rosters_received{0}, storage_errors{0}, positions_sent{0}, positions_received{0},
            positions_dropped_at_launch{0};
        // I-537: "stopped" sent for a position that went before a restart (not
        // in positions_sent).
        std::uint32_t restart_stops{0};
        // D-337: leave requests sent and acknowledged (member), taken (admin).
        std::uint32_t leaves_sent{0}, leaves_acknowledged{0}, leaves_taken{0};
        // D-377 (I-465): texts refused (no ACK) because every kept slot holds
        // a text the phone has not collected; the sender tries again.
        std::uint32_t inbox_full{0};
        // D-377 part 2: unanswered text rounds (the text waits until the
        // member is heard or its next timed try, I-533), texts given up (24 h) and evicted, and kept texts
        // read back after a restart.
        std::uint32_t text_waits{0}, texts_expired{0}, texts_evicted{0}, texts_restored{0};
        std::uint32_t texts_no_place{0};  // D-481: only urgent texts still waiting were kept
        // D-377 part 3: "want" asks sent and taken, texts sent again for one,
        // and "gone" answers sent and taken.
        std::uint32_t wants_sent{0}, wants_received{0}, resent_on_want{0}, gone_sent{0}, gone_received{0};
        // I-524: pair links opened (flash: about 700 ms each on the board).
        std::uint32_t links_opened{0};
    };
    // I-524: where the last on_receive() spent its time on pair links, in
    // microseconds (port clock_us). Opening a link: its lanes read and checked,
    // a first pair's receive history, both send counters, both receive floors.
    // Then the frame itself: `receive` in all, of which `admit` is taking the
    // plaintext (a text is kept there).
    struct FrameTimes {
        std::int64_t lanes{0}, history{0}, receive{0}, admit{0};
        GroupPairChannel::OpenTimes opening{};
    };
    // A member's last received position (I-212).
    struct Pin {
        std::uint64_t group{0};
        identity::roster::PublicKey member{};
        location::v1::Coordinates position{};
        std::uint32_t age_ms{0};  // fix age when sent plus time since received
        std::uint64_t heard_at{0};  // when this board received it
        bool stale{false};
    };

    GroupMemberMessenger(GroupMessengerPort& port, radio::RadioTransport& radio);
    GroupMemberMessenger(const GroupMemberMessenger&) = delete;
    GroupMemberMessenger& operator=(const GroupMemberMessenger&) = delete;

    // Phone commands (app task).
    [[nodiscard]] SendResult send_text(std::uint64_t group, const std::uint8_t* text, std::size_t size,
                                       std::uint64_t now_ms);
    [[nodiscard]] std::optional<Delivery> delivery(std::uint64_t group, std::uint32_t number) const;
    // I-158 (D-231), admin board: how far the "group ended" roster went. total
    // counts the members with a pair, delivered those whose boards took it
    // (I-499: kept across a restart), no_pair the other members. Nothing unless this board is the
    // admin of an ended group.
    [[nodiscard]] std::optional<Delivery> end_progress(std::uint64_t group);
    // The oldest kept text with a serial above `after`.
    [[nodiscard]] bool next_inbound(std::uint32_t after, Inbound& out) const;
    // D-377 (I-465): the phone holds every text up to `after`; with kept
    // storage, those leave it. Serials grow across restarts there.
    void collect_inbound(std::uint32_t after);
    // I-160: Clear drops the group's kept texts. False when they could not go.
    [[nodiscard]] bool forget_inbound(std::uint64_t group);
    // D-377 part 2: Clear and Stop Trust drop the group's kept sent texts too.
    [[nodiscard]] bool forget_outbound(std::uint64_t group);
#if OPENTRAIL_SERVER_DIRECT
    // Private texts with a server: null while the board cannot have them.
    // direct_with() names the chat with `member`, or with the group's
    // administrator when that is null; the pair must be there now.
    [[nodiscard]] ServerDirect* direct(std::uint64_t now_ms);
    [[nodiscard]] std::optional<ServerDirect::Chat> direct_with(std::uint64_t group,
                                                                const identity::roster::PublicKey* member);
    // Gateway: the chat of the `index`-th QR pair, when this board runs its group
    // and the member is in it now.
    [[nodiscard]] std::optional<ServerDirect::Chat> direct_member_at(std::size_t index);
    static constexpr std::size_t kDirectPlaces = ServerDirect::kPlaces;
    // Clear: that group's private texts and state go. Nothing while the records
    // were not opened (nullopt): the caller erases them in storage itself.
    [[nodiscard]] std::optional<bool> forget_direct(std::uint64_t group);
#endif
    // D-377 part 3: how many numbers from `member` this board still expects
    // in `group`: missing from its window and not answered "gone". Nothing
    // when there is no pair with it or its history cannot be read.
    [[nodiscard]] std::optional<std::uint32_t> coming(std::uint64_t group, const identity::roster::PublicKey& member);
    // I-212: the members of `group` whose position this board holds, in pair
    // order; `index` picks one. Only positions under this board's current
    // roster, with a location rule that is not off.
    [[nodiscard]] std::size_t pin_count(std::uint64_t group, std::uint64_t now_ms);
    [[nodiscard]] bool pin_at(std::uint64_t group, std::size_t index, std::uint64_t now_ms, Pin& out);
    // Gateway build (D-374): the index-th position this board holds in any
    // group, under the same rules.
    [[nodiscard]] bool any_pin_at(std::size_t index, std::uint64_t now_ms, Pin& out);
    // Gateway build (D-414): the index-th member and group whose last word was
    // "stopped", until it shares there again or the pair ends. A position that
    // only got old or was dropped at its age limit is not one.
    struct Stop {
        std::uint64_t group{0};
        identity::roster::PublicKey member{};
        std::uint64_t heard_at{0};
    };
    [[nodiscard]] bool any_stop_at(std::size_t index, std::uint64_t now_ms, Stop& out);

    // Radio: true when a group pair link took the frame.
    bool on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms);
    void service(std::uint64_t now_ms);
    // Drops every link and all memory state (Stop Trust, factory reset, radio loss).
    void reset();
    // I-159: the introduced link at `index` is ending (rekey, roster change):
    // its link closes now, before its lanes go away.
    void introduced_ending(std::size_t index);
    // True when this board has a pair (QR-joined or introduced) with `member` in `group`.
    [[nodiscard]] bool paired(std::uint64_t group, const identity::roster::PublicKey& member);
    // I-562: whether this removed member's board has taken its removal since
    // this board started (administrator's board).
    [[nodiscard]] bool removal_taken(std::uint64_t group, const identity::roster::PublicKey& member) const {
        for (const auto& pair : pairs_)
            if (pair.used && !pair.introduced && pair.group == group && pair.peer == member) return pair.removal_taken;
        return false;
    }
    // Gateway build (D-374): when a frame or an acknowledgement last came from
    // `member` on this boot, over any pair with it in `group`; 0 for never.
    [[nodiscard]] std::uint64_t last_heard(std::uint64_t group, const identity::roster::PublicKey& member) const {
        std::uint64_t at = 0;
        for (const auto& p : pairs_)
            if (p.used && p.heard && p.group == group && p.peer == member && p.heard_at > at) at = p.heard_at;
        return at;
    }
    // Gateway build (I-514): the member whose frame on_receive(..., now_ms) has
    // just taken as authentic; false when that frame was no member's.
    [[nodiscard]] bool heard_from(std::uint64_t now_ms, identity::roster::PublicKey& member) const {
        for (const auto& p : pairs_)
            if (p.used && p.heard && p.heard_at == now_ms) {
                member = p.peer;
                return true;
            }
        return false;
    }
    // D-337 (I-425), member board: ask the admin to take this board off the
    // group's roster. The request goes to the admin's pair (ahead of texts and
    // positions) until acknowledged; the admin's roster N+1 then reaches this
    // board, which holds the group as left. False when the board holds no such
    // group as a member, or another leave is waiting.
    enum class LeaveState : std::uint8_t { none, waiting, acknowledged };
    [[nodiscard]] bool request_leave(std::uint64_t group);
    [[nodiscard]] LeaveState leave_state(std::uint64_t group) const;
    // #549 review: this board completed a QR join of `group` (a rejoin keeps
    // its added_in): a waiting leave of that group is over.
    void join_completed(std::uint64_t group);
    // A roster or a pair key changed: look again on the next poll.
    void invalidate() {
        refresh_at_ = 0;
        views_at_ = 0;
    }
    [[nodiscard]] bool has_work() const;
    [[nodiscard]] const Counters& counters() const { return counters_; }
    [[nodiscard]] const FrameTimes& frame_times() const { return frame_times_; }
    // The radio took a frame from this messenger's current pair (called by the
    // port's radio when it accepts a frame). data: a Packet-v1 DATA, which is
    // that pair's flight; an ACK the board owes is never held back.
    void frame_taken(bool data);
    // I-633, asked while the messenger hands a frame to the radio: how soon it
    // may go. Known to this board only.
    [[nodiscard]] radio::AirPriority air_priority(bool data) const;
    // "Need assistance" that could go now waits for the radio.
    [[nodiscard]] bool urgent_waiting();
    // The frame taken last found the channel busy for too long and never left.
    void frame_unsent(std::uint64_t now_ms);
    void queue_drained() {
        queued_position_.reset();
        taken_pair_.reset();
    }
    // Asked before every launch: a position goes only while this board still
    // shares with that group under a rule that allows it (stop wins).
    [[nodiscard]] bool launch_allowed();

private:
    // direct: a notice, an answer or a private text. Its own kind, so that it
    // never counts for the group text with the same number.
    enum class Flight : std::uint8_t { none, text, roster, position, leave, want, gone, direct };
    struct Pair {
        bool used{false};
        bool introduced{false};  // I-159: a pair between two members
        std::uint64_t group{0};
        identity::roster::PublicKey peer{};
        identity::roster::PublicKey admin{};
        identity::roster::Digest transaction{};
        bool local_is_admin{false};
        // Admin side: the roster version fully delivered on this boot.
        std::uint32_t roster_done{0};
        // I-562: its board took a roster that no longer lists it, so its pair
        // is not needed for telling it any more.
        bool removal_taken{false};
        std::uint32_t roster_version{0};
        std::uint16_t roster_offset{0};
        Flight flight{Flight::none};
        std::uint32_t flight_id{0}, flight_number{0};
        std::uint16_t flight_bytes{0};
        std::uint64_t retry_at{0};
        // I-212 positions to this member.
        bool position_live{false};  // its board holds a position from us (acknowledged)
        bool position_maybe{false}; // a position went out; it may hold one
        // I-537: kept from before this start: its board may show a position
        // from then, until one position or stop goes (or kRemovePinMs passes).
        bool from_before{false};
        bool flight_stop{false};
        std::uint64_t position_at{0};  // last position sent (attempted)
        std::uint64_t heard_at{0};     // last authentic frame or ACK from it
        // D-377 part 2: a text round to it went unanswered when heard_at was
        // held_heard; its texts wait until it is heard again or, I-533, until
        // text_try_at. text_tries: rounds unanswered since then.
        bool texts_held{false};
        std::uint8_t text_tries{0};
        std::uint64_t held_heard{0};
        std::uint64_t text_try_at{0};
        // D-377 part 3, receiving: whether a frame from it was heard (not
        // only the pair seen), its missing numbers asked for, and whether its
        // window changed since they were read.
        bool heard{false};
        struct Ask {
            std::uint32_t number{0};
            std::uint64_t asked_at{0};  // 0: not asked yet
            bool gone{false};
        };
        std::array<Ask, kAsks> asks{};
        bool gaps_dirty{true};
        std::uint64_t asks_wait_until{0};  // D-481: an urgent text passed others that follow
        // Sending: numbers it asked for that this board no longer keeps.
        std::array<std::uint32_t, kGoneQueue> gone_queue{};
        // I-158 review: a roster this silent member did not take waits until
        // this time (one try per kSilentCheckInMs; a frame heard from it ends
        // the wait), so an ended group's roster to a member that cleared it or
        // is away does not go every kRetryMs for ever.
        std::uint64_t roster_retry_at{0};
        // I-633: when the text round under way began, when the last one ended
        // unanswered (0: none since a confirmed text), the unanswered ones in a
        // row, the member list a text was confirmed under, the one already sent
        // again because of its first unanswered text, and whether the list goes
        // once more only to be sure.
        std::uint64_t text_started{0};
        std::uint64_t missed_at{0};
        std::uint8_t texts_missed{0};
        std::uint32_t roster_proven{0};
        std::uint32_t roster_doubted{0};
        bool roster_again{false};
        // I-314 (member side): when this board first saw the group ended, and
        // when it may next try to wipe the group's pair keys.
        std::uint64_t ended_seen{0}, ended_wipe_at{0};
        // Its last position received here.
        bool pin{false};
        std::uint64_t pin_roster{0};  // roster version it named
        location::v1::Coordinates pin_position{};
        std::uint32_t pin_age_ms{0};
        std::uint64_t pin_at{0};
        // Its last word was "stopped", received at pin_at.
        bool pin_stopped{false};
    };
    struct Live {
        Live(GroupMemberMessenger& messenger, std::size_t pair_index) : owner(messenger), pair(pair_index) {}
        GroupMemberMessenger& owner;
        const std::size_t pair;
        // QR-joined pairs only; an introduced pair's lanes are its records'.
        std::optional<persistence::GroupQrPairLanes> lanes;
        std::optional<GroupPairChannel> channel;
        std::uint64_t used_at{0};
    };
    struct Sent {
        bool used{false};
        std::uint64_t group{0};
        std::uint32_t number{0};
        std::uint32_t version{0};  // the roster version it was written under
        std::uint64_t recipients{0}, delivered{0}, failed{0};  // bit per pair position
        std::uint8_t no_pair{0};
        std::uint8_t size{0};
        std::uint32_t order{0};
        bool urgent{false};  // D-481: read from its words, also after a restart
        std::array<std::uint8_t, group_member_wire::kTextPlaintext> plain{};
        // D-377 part 2: which pair (and peer) each recipient bit is, so a
        // kept text read back after a restart reaches the same members only;
        // and its running-time age (age_ms when kept_at was now).
        std::uint8_t count{0};
        std::array<std::uint8_t, delivery::GroupKeptOutbox::kRecipients> positions{};
        std::array<std::array<std::uint8_t, delivery::GroupKeptOutbox::kPeerPrefixBytes>,
                   delivery::GroupKeptOutbox::kRecipients> peers{};
        std::uint32_t age_ms{0};
        std::uint64_t kept_at{0};
    };
    struct Assembly {  // member side, one per group record
        std::uint64_t group{0};
        std::uint32_t version{0};
        std::uint16_t total{0}, received{0};
        std::array<std::uint8_t, identity::roster::kMaximumRosterBytes> bytes{};
    };
    struct Numbers {
        std::uint64_t group{0};
        std::optional<delivery::GroupMessageNumbers> owner;
    };

    static bool admit(void* context, protocol::v1::View plain);
#if OPENTRAIL_SERVER_DIRECT
    static_assert(ServerDirect::kPlaces == kQrPairs);
    [[nodiscard]] ServerDirect::Place direct_place(std::size_t pair);
    void sync_direct(std::uint64_t now_ms);
    [[nodiscard]] bool group_work_due(std::uint64_t now_ms);
    [[nodiscard]] bool pump_direct(std::size_t pair, std::uint64_t now_ms);
#endif
    [[nodiscard]] bool roster_due(const Pair& state, const GroupMemberView& view, bool held,
                                  std::uint64_t now_ms) const;
    [[nodiscard]] Sent* text_due(std::size_t pair);
    [[nodiscard]] bool admit_plain(std::size_t pair, protocol::v1::View plain);
    // D-377 (I-465): a text is checked, numbered and kept before its ACK.
    [[nodiscard]] bool take_text(std::size_t pair, protocol::v1::View plain);
    // D-377 part 3.
    [[nodiscard]] bool missing_numbers(const Pair& state, std::array<std::uint32_t, delivery::kGroupInboxWindow>& out,
                                       std::size_t& count);
    void check_gaps(std::size_t pair);
    void take_want(std::size_t pair, std::uint32_t number);
    [[nodiscard]] bool send_gap(std::size_t pair, Live& live, std::uint64_t now_ms);
    [[nodiscard]] delivery::GroupKeptInbox* kept_inbox();
    void delivered(std::size_t pair, protocol::v1::View plain);
    [[nodiscard]] bool provision_history(const Pair& state);
    void refresh(std::uint64_t now_ms);
    void forget_pair(std::size_t index);
    [[nodiscard]] bool cached_view(std::uint64_t group, GroupMemberView& out);
    [[nodiscard]] bool group_name(std::uint64_t group, const GroupMemberView& view, identity::roster::GroupName& out);
    [[nodiscard]] Live* live_for(std::size_t pair, std::uint64_t now_ms, bool evict);
    [[nodiscard]] GroupPairChannel::Keys link_keys(const persistence::GroupQrPairKeys::Entry& entry,
                                                   std::uint64_t group, bool local_is_admin) const;
    [[nodiscard]] GroupPairChannel::Keys link_keys(const GroupIntroducedPairs::Link& link) const;
    // I-524: whether a closed link's kept keys authenticate this frame.
    [[nodiscard]] bool frame_is_from(std::size_t pair, protocol::v1::View frame);
    [[nodiscard]] bool open_qr(Live& live, Pair& state, std::size_t pair);
    [[nodiscard]] bool open_introduced(Live& live, Pair& state, std::size_t pair);
    void drop_live(std::size_t index);
    void finish(std::size_t pair, bool acknowledged);
    void pump(std::size_t pair, std::uint64_t now_ms);
    [[nodiscard]] bool send_roster_piece(std::size_t pair, Live& live, std::uint64_t now_ms);
    [[nodiscard]] bool position_due(std::size_t pair, const GroupMemberView& view, std::uint64_t now_ms,
                                    std::optional<location::v1::Frame>& frame);
    [[nodiscard]] bool pin_current(const Pair& state, std::uint64_t now_ms);
    [[nodiscard]] Sent* sent_for(std::uint64_t group, std::uint32_t number);
    [[nodiscard]] const Sent* sent_for(std::uint64_t group, std::uint32_t number) const;
    [[nodiscard]] std::size_t claim_sent(std::uint64_t group, bool urgent) const;
    // D-377 part 2: the kept sent texts (loaded once, after a restart too).
    [[nodiscard]] delivery::GroupKeptOutbox* kept_outbox();
    [[nodiscard]] delivery::GroupEndedProgress* ended_progress();
    void restore_sent(std::uint64_t now_ms);
    void persist(std::size_t index);
    void expire_sent(std::uint64_t now_ms);
    // I-518: these recipients (bits) will not get it; stored and logged.
    void drop_text(std::size_t index, std::uint64_t recipients, GroupMessengerPort::TextDrop reason);
    // I-518: finds each waiting text's members among the current pairs, and
    // drops it only for members confirmed gone.
    void settle_sent();
    [[nodiscard]] static bool texts_unheard(const Pair& state) {
        return state.texts_held && state.heard_at == state.held_heard;
    }
    [[nodiscard]] bool texts_wait(const Pair& state) const {
        return texts_unheard(state) && (now_ms_ < state.text_try_at || timed_pair_ || now_ms_ < timed_free_at_);
    }
    [[nodiscard]] Assembly* assembly_for(std::uint64_t group);
    [[nodiscard]] std::optional<std::uint32_t> next_number(std::uint64_t group, const identity::roster::GroupName&);
    void push_inbound(std::uint64_t group, const identity::roster::PublicKey& sender, std::uint32_t number,
                      bool conflict, std::uint32_t missing, const std::uint8_t* text, std::size_t size);

    GroupMessengerPort& port_;
    radio::RadioTransport& radio_;
    std::array<Pair, kPairs> pairs_{};
    // I-537: when the kept pairs were first read after this start.
    std::optional<std::uint64_t> started_ms_;
    std::uint64_t next_restart_stop_ms_{0};
    std::array<std::optional<Live>, kLive> live_{};
    std::array<Sent, kSent> sent_{};
    std::array<Inbound, kInbox> inbox_{};
    std::optional<delivery::GroupKeptInbox> kept_;
    std::optional<delivery::GroupKeptOutbox> kept_out_;
    std::optional<delivery::GroupEndedProgress> ended_;
#if OPENTRAIL_SERVER_DIRECT
    std::optional<ServerDirect> direct_;
#endif
    bool sent_restored_{false};
    // I-533: the pair whose timed text round is in flight, and when the next
    // timed round may start.
    std::optional<std::size_t> timed_pair_;
    std::uint64_t timed_free_at_{0};
    std::array<Assembly, persistence::GroupQrPairKeys::kGroups> assemblies_{};
    std::array<Numbers, persistence::GroupQrPairKeys::kGroups> numbers_{};
    struct ViewCache {
        std::uint64_t group{0};
        bool held{false};
        GroupMemberView view{};
    };
    std::array<ViewCache, persistence::GroupQrPairKeys::kGroups> views_{};
    // D-337: the one leave this board asks for at a time. `version` is the
    // roster version it signs (kept with it across a restart); `removed` is set
    // once this board's roster no longer lists it, so a later roster that lists
    // it again (a rejoin) clears the leave.
    struct Leave {
        std::uint32_t version{0};
        bool removed{false};
        bool loaded{false};
        std::uint64_t group{0};
        LeaveState state{LeaveState::none};
    } leave_{};
    bool send_leave(std::size_t pair, Live& live, std::uint64_t now_ms);
    void follow_leave();
    void wipe_ended_keys(std::uint64_t now_ms);
    bool leave_body(std::uint64_t group, const identity::roster::PublicKey& admin,
                    const identity::roster::PublicKey& member, std::uint32_t version,
                    std::array<std::uint8_t, group_member_wire::kLeaveBodyBytes>& out) const;
    // I-418 (bench 2026-12-19): whether this board administers each group,
    // kept with the views (read again every kViewMs or after invalidate()).
    // Asking on every refresh opened the board's group catalog and roster
    // slots for each group every 2 s, and the group part of a main-loop pass
    // grew with each group joined (about 600 to 780 ms with four).
    std::array<std::pair<std::uint64_t, bool>, persistence::GroupQrPairKeys::kGroups> owned_{};
    std::array<std::uint8_t, identity::roster::kMaximumRosterBytes> roster_scratch_{};
    identity::roster::PublicKey local_{};
    bool have_local_{false};      // known since the last reset (local_)
    bool local_readable_{false};  // and readable at the last refresh
    bool pairs_readable_{false};
    bool views_blind_{false};  // a view was asked for without the identity
    std::uint64_t refresh_at_{0}, views_at_{0}, now_ms_{0};
    std::uint32_t next_id_{1}, next_serial_{1}, inbox_head_{0};
    std::uint32_t sent_clock_{0};
    Counters counters_{};
    FrameTimes frame_times_{};
    [[nodiscard]] GroupPairChannel::Clock clock() {
        return {[](void* port) { return static_cast<GroupMessengerPort*>(port)->clock_us(); }, &port_};
    }
    // The pair whose link is handing frames to the radio now, and the
    // position DATA the radio holds (which pair, group and member it was for).
    std::optional<std::size_t> handing_;
    struct QueuedPosition {
        std::size_t pair{};
        std::uint64_t group{};
        identity::roster::PublicKey peer{};
    };
    std::optional<QueuedPosition> queued_position_;
    std::optional<std::size_t> taken_pair_;  // whose DATA the radio took last
    [[nodiscard]] bool urgent_for(std::size_t pair) const;
};

}  // namespace opentrail::companion
