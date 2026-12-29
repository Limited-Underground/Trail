#pragma once
// Groups nearby and request to join (docs/security/GROUPS_NEARBY_V1.md):
// who answers a search for groups, the admin board's request desk, and the
// joiner board's one request. RAM only; a restart forgets all of it. App task
// only; no radio here: the caller transmits what these return.
//
//   joiner (GroupJoinAsker)              admin (GroupJoinDesk)
//     request, with a commitment  --->
//                                 <---   check, the admin's one-time key
//     reveal, the joiner's key    --->
//          both boards have the code; the admin compares and decides
//                                 <---   sealed answer
//
// What carries the security, each with a test that fails without it
// (tests/host/group_nearby_mutants.py): the commitment is checked before a
// card appears; a request gets one check, and a joiner takes one; new requests
// are counted when the check is sent; one answer is sealed per request, then
// its key is wiped; the invite must come from the admin whose reply was picked;
// and it works for the approved device only (qr::resolve_start).
//
// Time: a monotonic millisecond clock. If it steps back, the latest time seen
// is used, so no limit or deadline restarts (as discovery_owner.hpp).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/discovery_owner.hpp"
#include "opentrail/group_nearby_crypto.hpp"
#include "opentrail/group_qr_invite.hpp"

namespace opentrail::companion::discovery {

namespace qr = identity::roster::qr;
using GroupId = std::uint64_t;

inline constexpr std::size_t kNearbyGroups = 4;
inline constexpr std::size_t kHeardGroups = 12;
inline constexpr std::size_t kWaitingJoins = 3;
inline constexpr std::size_t kNewJoinsPerWindow = 6;
// The invite's first bytes never change (magic, version, route 2, member,
// zero), so a sealed answer leaves them out and carries the hidden value.
inline constexpr std::size_t kInviteConstantBytes = 8;
inline constexpr std::size_t kInviteLabelMaxBytes = 39;
static_assert(sizeof(HiddenValue) + qr::kDescriptorBaseBytes + kInviteLabelMaxBytes - kInviteConstantBytes ==
              wire::kJoinBodyMaxBytes);

// What this board knows about the device behind a one-time token.
class NearbyPolicy {
public:
    virtual ~NearbyPolicy() = default;
    [[nodiscard]] virtual bool blocked(const wire::ProbeId&, const wire::Salt&, const wire::Token&) = 0;
    [[nodiscard]] virtual bool blocked_key(const IdentityKey&) = 0;
    // This admin removed that device from that group before (D-400: shown marked).
    [[nodiscard]] virtual bool removed_before(GroupId, const wire::ProbeId&, const wire::Salt&, const wire::Token&) = 0;
};

struct GroupReplyLimits {
    std::uint64_t gap_ms{15000};  // per group, between first replies
    std::uint64_t window_ms{3600000};
    unsigned per_window{40};      // all groups together, at most kMaxRepliesPerWindow
    unsigned reserve{10};         // of those, only for repeats
    unsigned repeats_per_probe{2};
    std::uint64_t recent_ms{300000};
    unsigned slots{24};
};

struct SentGroupReply {
    GroupId group{0};
    wire::GroupReply frame{};
    HiddenValue hidden{};
};

// The admin board's answers. A group is here only while it is discoverable,
// active and has room. GroupJoinDesk sets the groups, so that a change also
// ends the requests made under the old one.
class GroupResponder {
public:
    struct Reply {
        wire::GroupReply frame{};
        std::uint8_t slot{0};
    };
    struct Replies {
        std::array<Reply, kNearbyGroups> at{};
        std::size_t count{0};
    };
    GroupResponder(security::SecureRandomSource& random, const IdentityKey& identity, NearbyPolicy& policy,
                   GroupReplyLimits limits = {})
        : random_(random), identity_(identity), policy_(policy), limits_(limits) {}
    GroupResponder(const GroupResponder&) = delete;
    GroupResponder& operator=(const GroupResponder&) = delete;

    [[nodiscard]] bool has_group(GroupId group) const;
    [[nodiscard]] Replies on_probe(const wire::Probe& probe, std::uint64_t now_ms);
    [[nodiscard]] std::optional<SentGroupReply> recent(const wire::Token& token, std::uint64_t now_ms) const;

private:
    friend class GroupJoinDesk;
    [[nodiscard]] bool shows(GroupId group, const std::uint8_t* name, std::size_t size, std::uint8_t rule) const;
    // A changed name or rule forgets the replies sent with the old one.
    bool set_group(GroupId group, const std::uint8_t* name, std::size_t size, std::uint8_t rule);
    // Its sent tokens are forgotten, so no request can name them.
    void clear_group(GroupId group);
    // The hourly budget stays: a reset must not buy more airtime.
    void reset();
    struct Group {
        GroupId id{0};
        std::uint8_t rule{0};
        wire::Name<wire::kGroupNameMaxBytes> name{};
        std::optional<std::uint64_t> last_first_ms{};
    };
    // A sent reply without its name and rule, which are the group's.
    struct Kept {
        std::uint64_t sent_ms{0};
        wire::ProbeId probe{};
        wire::Salt salt{};
        wire::Token token{};
        HiddenValue hidden{};
        std::uint8_t group{0};  // index + 1; 0 is empty
        std::uint8_t repeats{0};
    };
    struct Sent {
        std::uint64_t at{0};
        bool used{false}, first{false};
    };
    wire::GroupReply frame_of(const Kept& kept) const;
    void forget(std::size_t index);
    std::uint64_t seen(std::uint64_t now_ms) const { return now_ms > latest_ms_ ? now_ms : latest_ms_; }
    bool live(const Kept& r, std::uint64_t now_ms) const;
    unsigned count(std::uint64_t now_ms, bool firsts_only) const;
    void record(std::uint64_t now_ms, bool first);
    bool draw_slot(std::uint8_t& slot);
    bool answer(std::size_t index, const wire::Probe& probe, std::uint64_t now_ms, Reply& out);

    security::SecureRandomSource& random_;
    const IdentityKey identity_;
    NearbyPolicy& policy_;
    const GroupReplyLimits limits_;
    std::array<Group, kNearbyGroups> groups_{};
    std::array<Kept, kRecentReplies> recent_{};
    std::array<Sent, kMaxRepliesPerWindow> sent_{};
    std::size_t next_sent_{0};
    std::size_t first_group_{0};  // rotates, so a short budget serves every group in turn
    std::uint64_t latest_ms_{0};
};

struct JoinLimits {
    std::uint64_t request_ms{300000};    // D-110: the admin's time to answer
    std::uint64_t window_ms{600000};
    unsigned new_per_window{6};          // at most kNewJoinsPerWindow; sets the odds of a matching code
    unsigned unrevealed_per_group{2};
    std::uint64_t reveal_ms{10000};      // how long an unrevealed request holds a place
    std::uint64_t again_ms{1000};        // least time between two copies of one answer or check
    std::uint64_t repeat_ms{3000};
    unsigned quick_copies{4};
    std::uint64_t slow_reveal_ms{30000};
    std::uint64_t answer_grace_ms{15000};
};

enum class ApproveStatus : std::uint8_t { ok, busy, full, not_found, invalid, unavailable };

// The board's invite signer and store. Before issuing it checks that the group
// is active and has room and that this board runs no join in any group (it runs
// one at a time), and takes back an unused QR invite. The invite is signed with
// both times at `now` and bound to `joiner`. Both calls may lead back into the
// desk (a group that ends, a device that is blocked).
class JoinInviteIssuer {
public:
    virtual ~JoinInviteIssuer() = default;
    [[nodiscard]] virtual ApproveStatus issue(GroupId, const qr::ApprovedJoiner& joiner, std::uint64_t now_ms,
                                              qr::DescriptorBytes& out) = 0;
    // Takes back the group's approved invite if its join has not started.
    virtual void withdraw(GroupId) = 0;
};

// Random, so a late answer to an old card never reaches another one, not even
// after a restart. Never zero.
using JoinRequestId = std::uint64_t;

struct WaitingJoin {
    JoinRequestId id{0};
    GroupId group{0};
    wire::Name<wire::kRequestNameMaxBytes> name{};
    JoinCode code{};
    std::uint32_t remaining_ms{0};
    bool removed_before{false};
    qr::ApprovedJoiner device{};  // to recognise a member that asks again
};

// What became of a request that was on a card. `started`: the approved device's
// join began; whether it ended well is not the desk's to know.
enum class JoinOutcome : std::uint8_t {
    unknown,   // never on a card, or too long ago
    open,      // on a card, or approved and still answered
    started,
    denied,
    expired,   // not answered in time, or approved and the device never came
    replaced,  // made under the group's old name or location rule
    failed,    // the group stopped taking requests, the device was blocked, or the board's owner changed
};

class GroupJoinDesk {
public:
    GroupJoinDesk(security::SecureRandomSource& random, GroupResponder& responder, NearbyPolicy& policy,
                  JoinInviteIssuer& issuer, JoinLimits limits = {})
        : random_(random), responder_(responder), policy_(policy), issuer_(issuer), limits_(limits) {}
    GroupJoinDesk(const GroupJoinDesk&) = delete;
    GroupJoinDesk& operator=(const GroupJoinDesk&) = delete;
    ~GroupJoinDesk() { reset(); }

    // Discoverable on, or a new name or rule, which ends the requests made
    // under the old one. False, and the group is not discoverable, for an
    // invalid name or rule or a fifth group.
    bool set_group(GroupId group, const std::uint8_t* name, std::size_t size, std::uint8_t rule);

    // The check to send for this request (kind join), if any.
    [[nodiscard]] std::optional<wire::JoinCheck> on_request(const wire::Request& request, std::uint64_t now_ms);
    // The new card's number when this reveal completes a request.
    std::optional<JoinRequestId> on_reveal(const wire::JoinReveal& reveal, std::uint64_t now_ms);

    // Waiting cards, oldest first; nothing past the last one.
    [[nodiscard]] std::optional<WaitingJoin> waiting(std::size_t index, std::uint64_t now_ms);
    [[nodiscard]] ApproveStatus approve(JoinRequestId id, std::uint64_t now_ms);
    bool deny(JoinRequestId id, std::uint64_t now_ms);

    struct Outcome {
        JoinOutcome how{JoinOutcome::unknown};
        GroupId group{0};
        qr::ApprovedJoiner device{};  // of one that has ended or started
    };
    // The last kNewJoinsPerWindow that ended are remembered.
    [[nodiscard]] Outcome outcome(JoinRequestId id, std::uint64_t now_ms);

    // The approved device's Start was accepted: the answer stops.
    void join_started(GroupId group);
    // Discoverable off, full or ended.
    void group_off(GroupId group);
    // After a device was blocked.
    void blocked_changed();
    // An answer to transmit now.
    [[nodiscard]] std::optional<wire::JoinAnswer> next_answer(std::uint64_t now_ms);
    // Also turns every group off.
    void reset();

private:
    enum class State : std::uint8_t { empty, checked, shown, issuing, approved, denied, done };
    struct Entry {
        State state{State::empty};
        JoinRequestId id{0};
        std::uint32_t order{0};  // of the card
        GroupId group{0};
        wire::ProbeId probe{};
        HiddenValue hidden{};
        SentFrame reply{}, request_sent{}, check_sent{};
        wire::Request request{};
        wire::JoinCheck check{};
        wire::JoinKey secret{};
        AnswerKey key{};
        JoinCode code{};
        bool removed_before{false};
        std::uint64_t started_ms{0};
        std::uint64_t deadline_ms{0};      // the admin's, then the answer's
        std::uint64_t remembered_ms{0};    // its copies are ignored until then
        std::uint64_t next_check_ms{0}, next_answer_ms{0}, answered_ms{0};
        unsigned answers{0};
        bool answer_due{false};
        wire::JoinAnswer answer{};
    };
    std::uint64_t observe(std::uint64_t now_ms);
    void expire(std::uint64_t now_ms);
    static void clear(Entry& entry);
    static void retire(Entry& entry);  // over, but its copies are still ignored
    bool draw_id(JoinRequestId& id);
    void end_requests(GroupId group, JoinOutcome how);
    // Before the entry goes. Only for one that was on a card; the first word stays.
    void note(const Entry& entry, JoinOutcome how);
    Entry* find(JoinRequestId id, State state);
    bool finish(Entry& entry, JoinVerdict verdict, const std::uint8_t* body, std::size_t size, std::uint64_t now_ms);

    security::SecureRandomSource& random_;
    GroupResponder& responder_;
    NearbyPolicy& policy_;
    JoinInviteIssuer& issuer_;
    const JoinLimits limits_;
    // One place per request the window lets in: an entry never outlives the
    // window (5 minutes to answer and 3 for the invite), so none is pushed out.
    std::array<Entry, kNewJoinsPerWindow> entries_{};
    std::array<std::optional<std::uint64_t>, kNewJoinsPerWindow> taken_{};
    std::uint32_t next_order_{1};
    std::uint64_t latest_ms_{0};
    struct Over {
        JoinRequestId id{0};
        Outcome outcome{};
    };
    std::array<Over, kNewJoinsPerWindow> over_{};
    std::size_t next_over_{0};
};

// The person's search for groups. The board's probe limits are the prober's.
class GroupSearch {
public:
    explicit GroupSearch(DiscoveryProber& prober) : prober_(prober) {}
    bool start();
    void stop();
    [[nodiscard]] std::optional<wire::Probe> next_probe(std::uint64_t now_ms);
    bool on_reply(const wire::GroupReply& reply);
    [[nodiscard]] std::size_t heard_count() const { return count_; }
    [[nodiscard]] const wire::GroupReply& heard_group(std::size_t index) const { return heard_[index]; }

private:
    DiscoveryProber& prober_;
    bool searching_{false};
    wire::Filter filter_{};
    std::array<wire::GroupReply, kHeardGroups> heard_{};
    std::size_t count_{0};
};

enum class AskStatus : std::uint8_t {
    none,
    asking,        // no check yet
    code_ready,    // the code is shown; the admin decides
    approved,      // the invite is ready to take
    not_approved,  // "Request ended. Ask the group's admin."
    no_answer,
    failed,
};

class GroupJoinAsker {
public:
    GroupJoinAsker(security::SecureRandomSource& random, const IdentityKey& identity, NearbyPolicy& policy,
                   const identity::roster::RosterCrypto& crypto, JoinLimits limits = {})
        : random_(random), identity_(identity), policy_(policy), crypto_(crypto), limits_(limits) {}
    GroupJoinAsker(const GroupJoinAsker&) = delete;
    GroupJoinAsker& operator=(const GroupJoinAsker&) = delete;
    ~GroupJoinAsker() { cancel(); }

    // Ask one group that was heard, whose name and location rule the person
    // saw. False when a request is running, the group takes no requests of
    // this kind, or the name is not usable.
    bool ask(const wire::GroupReply& group, const std::uint8_t* name, std::size_t size, std::uint64_t now_ms);
    void on_check(const wire::JoinCheck& check, std::uint64_t now_ms);
    void on_answer(const wire::JoinAnswer& answer, std::uint64_t now_ms);
    // The frame to transmit now, if any.
    [[nodiscard]] bool next_frame(std::uint64_t now_ms, SentFrame& out);
    [[nodiscard]] AskStatus status(std::uint64_t now_ms);
    // Until this request ends by itself.
    [[nodiscard]] std::uint64_t remaining_ms(std::uint64_t now_ms) {
        now_ms = observe(now_ms);
        return now_ms < deadline_ms_ ? deadline_ms_ - now_ms : 0;
    }
    // Empty until both boards have it.
    [[nodiscard]] const JoinCode& code() const { return code_; }
    // Once, while approved and at most as long as an invite lives.
    bool take_invite(std::uint64_t now_ms, qr::DescriptorBytes& out);
    void cancel();

private:
    std::uint64_t observe(std::uint64_t now_ms);
    void end(AskStatus status);
    bool accept_invite(const std::array<std::uint8_t, wire::kJoinBodyMaxBytes>& body, std::size_t size);

    security::SecureRandomSource& random_;
    const IdentityKey identity_;
    NearbyPolicy& policy_;
    const identity::roster::RosterCrypto& crypto_;
    const JoinLimits limits_;
    AskStatus status_{AskStatus::none};
    wire::GroupReply group_{};
    wire::Request request_{};
    SentFrame reply_sent_{}, request_sent_{}, reveal_sent_{};
    wire::JoinKey secret_{}, public_{};
    AnswerKey key_{};
    JoinCode code_{};
    qr::DescriptorBytes invite_{};
    std::uint64_t deadline_ms_{0}, next_ms_{0}, latest_ms_{0};
    unsigned reveals_{0};
};

}  // namespace opentrail::companion::discovery
