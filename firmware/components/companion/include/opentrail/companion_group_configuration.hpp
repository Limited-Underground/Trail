#pragma once
#include "opentrail/companion_configuration_codec.hpp"

namespace opentrail::companion {

inline constexpr std::uint8_t kConfigurationGroupCommandKind = 0x0b;
inline constexpr std::uint8_t kConfigurationGroupResultKind = 0x8f;

inline constexpr std::size_t kConfigurationGroupSlots = 4;
inline constexpr std::size_t kConfigurationRosterFragmentBytes = 42;
inline constexpr std::size_t kConfigurationGroupRosterBytes = 584;  // I-158 roster format 2
inline constexpr std::size_t kConfigurationInviteIdBytes = 16;
// qr::kDescriptorBaseBytes, and that plus the longest label (qr::kNameBytes).
inline constexpr std::size_t kConfigurationInviteMinimumBytes = 167;
inline constexpr std::size_t kConfigurationInviteBytes = 287;
inline constexpr std::size_t kConfigurationInviteFragmentBytes = 96;
// The Invite command carries its label after the scope in the 128-byte body.
inline constexpr std::size_t kConfigurationInviteLabelBytes = 47;

enum class GroupConfigurationOperation : std::uint8_t {
    discover = 1, create = 2, stop_trust = 3, read_roster = 4,
    // F8 live Invite and Join, QR route. Invite issues a boot-scoped signed
    // invite on the admin board, Read Invite pages it out, and Join pages a
    // scanned invite into the joiner board, which verifies and claims it once.
    invite = 5, read_invite = 6, join = 7,
    // F8 step 2e: what the board's QR join is doing now, for the app to show.
    join_progress = 8,
    // I-158 / D-231: the admin board ends the group for everyone. It signs and
    // keeps the "group ended" roster (resent to members over F8's group pair
    // channel). Scope in, the ended roster's scope out.
    end_group = 9,
    // F8 member messages: send a text to the group, read received texts in
    // order, and read the delivery of a sent text.
    // I-158 (D-231): Group Delivery with number 0 asks an admin board how far
    // its ended group's roster went (delivered of total members with a pair).
    send_group_text = 10, read_group_messages = 11, group_delivery = 12,
    // I-212: one member position this board received for a group (by index).
    read_group_locations = 13,
    // I-159 introduced pairs: this person's one tap accepting a newer member
    // (D-059), and the pair state of every other member of a group.
    accept_member = 14, group_pairs = 15,
    // I-199 / D-307: a group gone from this board (removed here, or this board
    // removed by its admin) is forgotten and its place freed. Scope in (as
    // Read Roster reported it), the same scope out. Message numbers and
    // receive histories stay, so a rejoin continues them.
    forget_group = 16,
    // D-337 (I-425): a member board asks its group's admin to take it off the
    // roster (a signed leave over the pair with the admin). Scope in, the same
    // scope out once the request waits to go. The admin's roster N+1 then
    // reaches this board, which shows the group as removed.
    leave_group = 17,
    // D-377 part 3: for each other member of a group, how many of its texts
    // this board still expects (missing from its numbers and not answered
    // "gone" by that member's board). Group in; the Group Pairs layout out,
    // each entry's byte the count (at most 255) instead of the pair state.
    group_coming = 18,
    // I-501: whether this board is the group's administrator. Group in; the
    // same group and one byte (0 or 1) out, in any roster state (active,
    // distrusted or ended). Read-only.
    group_admin = 19,
};
inline constexpr std::size_t kConfigurationGroupTextBytes = 80;
inline constexpr std::size_t kConfigurationSenderAliasBytes = 8;
// The step a board's QR group join is at. The app tells the person what to do;
// it never shows the comparison values, which stay on the boards' screens.
enum class GroupJoinStep : std::uint8_t {
    none = 0,          // no join on this board
    waiting = 1,       // looking for the other device over the radio
    review_ids = 2,    // this device's screen shows MY ID and PEER ID
    review_code = 3,   // this device's screen shows the 8-character code
    waiting_peer = 4,  // confirmed here; waiting for the other device's person
    saving = 5,        // keeping the decision on this device
    joined = 6,        // done: committed on this device
    cancelled = 7,     // ended by a person before it was kept
    failed = 8,        // ended without a decision (time limit, radio, storage)
    // D-353: ended because the two boards are outside each other's version
    // window: the phone says which board to update.
    update_this_device = 9,   // this board is too old for the other board
    update_other_device = 10, // the other board is too old for this board
};
enum class GroupJoinSide : std::uint8_t { none = 0, joiner = 1, admin = 2 };
struct GroupJoinProgress {
    GroupJoinStep step{GroupJoinStep::none};
    GroupJoinSide side{GroupJoinSide::none};
    std::uint64_t group_id{0};
    bool operator==(const GroupJoinProgress& other) const {
        return step == other.step && side == other.side && group_id == other.group_id;
    }
};
enum class GroupConfigurationStatus : std::uint8_t {
    ok = 0, unavailable = 1, refused = 2, stale = 3, uncertain = 4, missing = 5,
    // I-199: Create or Join only. The board has no message-number or receive
    // records left for another group (they are kept for groups it held before).
    records_full = 6,
};
// I-199: whether the board's message records can serve a set of groups.
enum class GroupRecordsRoom : std::uint8_t { room, full, unavailable };

enum class GroupConfigurationRosterState : std::uint8_t {
    none = 0, active = 1, distrusted = 2,
    ended = 3,  // I-158 / D-231: the admin ended the group
};

struct GroupConfigurationScope {
    std::array<std::uint8_t, 32> admin{};
    std::uint64_t group_id{0};
    std::array<std::uint8_t, 32> roster_digest{};
    bool operator==(const GroupConfigurationScope& other) const {
        return admin == other.admin && group_id == other.group_id && roster_digest == other.roster_digest;
    }
    bool operator!=(const GroupConfigurationScope& other) const {
        return !(*this == other);
    }
};

struct GroupConfigurationReadRequest {
    std::uint8_t slot{0};
    GroupConfigurationRosterState state{GroupConfigurationRosterState::none};
    std::uint16_t offset{0};
};

struct GroupConfigurationRosterFragment {
    std::uint8_t slot{0};
    GroupConfigurationRosterState state{GroupConfigurationRosterState::none};
    std::uint16_t offset{0};
    std::uint16_t total_bytes{0};
    std::uint8_t size{0};
    std::array<std::uint8_t, kConfigurationRosterFragmentBytes> bytes{};
};

// Invite paging. Read Invite names the invite ID and offset; Join carries
// offset, total and the bytes; both results echo offset and total. Pages are
// kConfigurationInviteFragmentBytes, except a shorter last page.
struct GroupConfigurationInvitePage {
    std::array<std::uint8_t, kConfigurationInviteIdBytes> invite_id{};
    std::uint16_t offset{0};
    std::uint16_t total_bytes{0};
    std::uint8_t size{0};
    std::array<std::uint8_t, kConfigurationInviteFragmentBytes> bytes{};
};

struct GroupConfigurationLabel {
    std::uint8_t size{0};
    std::array<std::uint8_t, kConfigurationInviteLabelBytes> bytes{};
    bool operator==(const GroupConfigurationLabel& other) const {
        return size == other.size && bytes == other.bytes;
    }
};

// Send Group Text: group and text. Read Group Messages: `after`, the last
// serial the phone has (0 for the oldest kept). Group Delivery: group and
// number.
// Accept Member (I-159): group and the member (first 8 bytes of its key).
// Group Pairs: group only.
struct GroupConfigurationTextCommand {
    std::uint64_t group_id{0};
    std::uint32_t number{0};
    std::uint32_t after{0};
    std::uint8_t size{0};
    std::array<std::uint8_t, kConfigurationGroupTextBytes> bytes{};
    std::array<std::uint8_t, kConfigurationSenderAliasBytes> member{};
    bool operator==(const GroupConfigurationTextCommand& o) const {
        return group_id == o.group_id && number == o.number && after == o.after && size == o.size &&
               bytes == o.bytes && member == o.member;
    }
};
// Send Group Text result: the number given and how many members it goes to.
// Group Delivery result: the same group and number with the counts so far.
struct GroupConfigurationDelivery {
    std::uint64_t group_id{0};
    std::uint32_t number{0};
    std::uint8_t total{0};      // members with a pair, sent to
    std::uint8_t delivered{0};  // acknowledged by their boards
    std::uint8_t failed{0};     // gave up after the retries
    std::uint8_t no_pair{0};    // other members with no pair yet
    bool operator==(const GroupConfigurationDelivery& o) const {
        return group_id == o.group_id && number == o.number && total == o.total && delivered == o.delivered &&
               failed == o.failed && no_pair == o.no_pair;
    }
};
// Read Group Messages result: one received text. `boot` changes when the
// board restarts (serials start again and earlier texts are gone).
struct GroupConfigurationMessage {
    std::uint32_t boot{0}, serial{0};
    std::uint64_t group_id{0};
    std::array<std::uint8_t, kConfigurationSenderAliasBytes> sender{};  // first 8 bytes of its public key
    std::uint32_t number{0};
    bool conflict{false};          // the same number came with other content
    std::uint8_t missing_before{0};  // numbers from this sender not received before this one
    std::uint8_t size{0};
    std::array<std::uint8_t, kConfigurationGroupTextBytes> bytes{};
    bool operator==(const GroupConfigurationMessage& o) const {
        return boot == o.boot && serial == o.serial && group_id == o.group_id && sender == o.sender &&
               number == o.number && conflict == o.conflict && missing_before == o.missing_before &&
               size == o.size && bytes == o.bytes;
    }
};

// Read Group Locations result (I-212): the index-th of `count` member
// positions the board holds for the group. Coordinates in 1e-4 degrees, the
// age in whole seconds (fix age when sent plus time since received).
struct GroupConfigurationLocation {
    std::uint64_t group_id{0};
    std::uint8_t index{0}, count{0};
    std::array<std::uint8_t, kConfigurationSenderAliasBytes> member{};  // first 8 bytes of its public key
    bool stale{false};
    std::int32_t latitude_e4{0}, longitude_e4{0};
    std::uint32_t age_s{0};
    bool operator==(const GroupConfigurationLocation& o) const {
        return group_id == o.group_id && index == o.index && count == o.count && member == o.member &&
               stale == o.stale && latitude_e4 == o.latitude_e4 && longitude_e4 == o.longitude_e4 &&
               age_s == o.age_s;
    }
};

// I-159: the pair state of one other member, as the app shows it.
enum class GroupPairState : std::uint8_t {
    none = 0,           // no pair is made with this member (not listed any more)
    connected = 1,      // texts and positions reach this member
    needs_your_ok = 2,  // a newer member waits for this person's tap
    waiting = 3,        // waiting for the other member (their tap, or in range)
    connecting = 4,     // a handshake is running
    failed = 5,         // the board could not keep the pair's records; retried
};
inline constexpr std::size_t kConfigurationGroupPairEntries = 5;
// Group Pairs result: every other member of the group, in roster order.
// Accept Member result: the same group and member (count 1, state ignored).
struct GroupConfigurationPairs {
    std::uint64_t group_id{0};
    std::uint8_t count{0};
    struct Entry {
        std::array<std::uint8_t, kConfigurationSenderAliasBytes> member{};  // first 8 bytes of its key
        GroupPairState state{GroupPairState::none};
        std::uint8_t coming{0};  // Group Coming only (D-377 part 3)
        bool operator==(const Entry& o) const { return member == o.member && state == o.state && coming == o.coming; }
    };
    std::array<Entry, kConfigurationGroupPairEntries> entries{};
    bool admin{false};  // Group Admin only (I-501): this board administers the group
    bool operator==(const GroupConfigurationPairs& o) const {
        return group_id == o.group_id && count == o.count && entries == o.entries && admin == o.admin;
    }
};

struct GroupConfigurationCommand {
    GroupConfigurationOperation operation{GroupConfigurationOperation::discover};
    std::uint8_t location_rule{0};
    GroupConfigurationScope scope{};
    // Offset zero opens a read by slot. Continuations pin scope and state.
    GroupConfigurationReadRequest read{};
    // Invite: label shown to the joiner. Create: the group's name (optional,
    // kept in the signed roster). Read Invite and Join: page.
    GroupConfigurationLabel label{};
    GroupConfigurationInvitePage invite{};
    // Member message operations only. Read Group Locations: group_id, and the
    // index in `after`.
    GroupConfigurationTextCommand text{};
};

struct GroupConfigurationResult {
    GroupConfigurationOperation operation{GroupConfigurationOperation::discover};
    GroupConfigurationStatus status{GroupConfigurationStatus::unavailable};
    GroupConfigurationScope scope{};
    GroupConfigurationRosterFragment fragment{};
    // Invite: ID and total. Read Invite: page. Join: offset and total, plus
    // the invite ID and scope once the last page is accepted.
    GroupConfigurationInvitePage invite{};
    // Join Progress only.
    GroupJoinProgress progress{};
    // Send Group Text and Group Delivery.
    GroupConfigurationDelivery delivery{};
    // Read Group Messages.
    GroupConfigurationMessage message{};
    // Read Group Locations.
    GroupConfigurationLocation location{};
    // Accept Member and Group Pairs (I-159).
    GroupConfigurationPairs pairs{};
};

[[nodiscard]] ConfigurationEncodeResult encode_group_configuration_command(
    const GroupConfigurationCommand&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<GroupConfigurationCommand> decode_group_configuration_command(
    const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_group_configuration_result(
    const GroupConfigurationResult&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<GroupConfigurationResult> decode_group_configuration_result(
    const std::uint8_t*, std::size_t);

} // namespace opentrail::companion
