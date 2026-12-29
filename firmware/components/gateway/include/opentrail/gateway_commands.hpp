#pragma once

// Gateway build (D-374), dev-1: the commands MeshTrail Server sends to its
// gateway board, their results, and the events the board sends when a group
// changes. Contract: docs/firmware/GATEWAY_LINK_COMMANDS.md.
//
// Host-testable: no sockets, no clock, no allocation. The groups themselves are
// behind GroupPort; on the board that is the phone's own group owner
// (gateway_group_port.hpp). Private texts with one member (direct.*) are behind
// DirectPort, only in builds with OPENTRAIL_SERVER_DIRECT. Requests to join from
// people nearby are behind JoinPort, only in builds with
// OPENTRAIL_GROUPS_NEARBY, and only over a secure link.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "opentrail/gateway_link_dev0.hpp"

namespace opentrail::gateway {

inline constexpr std::size_t kCommandBytes = 1000;  // the contract's largest command
inline constexpr std::size_t kResultBytes = 2048;   // the contract's largest result
inline constexpr std::size_t kGroups = 4;
inline constexpr std::size_t kMembers = 6;
inline constexpr std::size_t kGroupNameBytes = 47;
inline constexpr std::size_t kSendBytes = 80;
inline constexpr std::size_t kInviteBytes = 287;

enum class CommandKind : std::uint8_t {
    unsupported, list, create, invite, roster, remove, send, delivery, end, forget,
#if OPENTRAIL_GROUPS_NEARBY
    discoverable, join_list, join_approve, join_deny,
#endif
#if OPENTRAIL_SERVER_DIRECT
    direct_send, direct_delivery, direct_cancel, direct_status, direct_check
#endif
};
enum class LocationRule : std::uint8_t { off = 0, optional = 1, required = 2 };

struct Command {
    CommandKind kind{CommandKind::unsupported};
    // False: a field is missing, malformed or out of range (result `invalid`).
    bool valid{false};
    std::array<char, kServerIdBytes> id{};
    std::uint8_t id_size{0};
    std::uint64_t group{0};
    MemberKey member{};
    LocationRule rule{LocationRule::off};
    std::uint32_t number{0};
#if OPENTRAIL_SERVER_DIRECT
    std::uint32_t chat{0};  // valid commands never have 0
#endif
#if OPENTRAIL_GROUPS_NEARBY
    std::uint64_t request{0};
    bool on{false};
    // It came over a link whose certificate was checked and whose server took
    // our key (LinkGuard::secure). Set by the link, never read from the JSON.
    bool secure{false};
#endif
    // The group's name, the invite's label, the joining person's name or the
    // text to send, as UTF-8.
    std::array<char, kSendBytes> text{};
    std::uint8_t text_size{0};
    [[nodiscard]] std::string_view id_view() const { return {id.data(), id_size}; }
    [[nodiscard]] std::string_view text_view() const { return {text.data(), text_size}; }
};
// False when this is not a command with a usable id: it gets no result.
[[nodiscard]] bool decode_command(const char* json, std::size_t size, Command& out);

enum class Code : std::uint8_t {
    ok, unsupported, invalid, not_found, not_admin, refused, full, busy, unavailable, uncertain
};

// How strongly the gateway received a member's own frame.
struct Signal {
    std::int16_t rssi_dbm{0};
    std::optional<std::int16_t> snr_quarter_db;
    std::uint32_t ago_s{0};
};

#if OPENTRAIL_SERVER_DIRECT
// Whether that member can get private texts from the server.
enum class DirectState : std::uint8_t { unknown, ready, off, app };
#endif

struct MemberInfo {
    MemberKey key{};
    std::array<char, kNameBytes> name{};
    std::uint8_t name_size{0};
    bool admin{false};
    bool self{false};
    bool connected{false};
    std::optional<std::uint32_t> heard_ago_s;
    std::optional<Signal> signal;
#if OPENTRAIL_SERVER_DIRECT
    std::optional<DirectState> direct;  // nothing while this link has no direct messages
#endif
    [[nodiscard]] std::string_view name_view() const { return {name.data(), name_size}; }
};
enum class GroupState : std::uint8_t { active, ended, left };
struct GroupInfo {
    std::uint64_t group{0};
    GroupState state{GroupState::active};
    // Of an active or ended group only.
    std::array<char, kGroupNameBytes> name{};
    std::uint8_t name_size{0};
    LocationRule rule{LocationRule::off};
    bool admin{false};
    std::uint32_t version{0};
    std::array<MemberInfo, kMembers> members{};
    std::uint8_t member_count{0};
#if OPENTRAIL_GROUPS_NEARBY
    std::optional<bool> discoverable;  // this board's own active group, over a secure link
#endif
    [[nodiscard]] std::string_view name_view() const { return {name.data(), name_size}; }
};
struct DeliveryInfo {
    std::uint32_t number{0};
    std::uint8_t total{0}, delivered{0}, failed{0}, no_pair{0};
};
struct InviteInfo {
    std::array<std::uint8_t, kInviteBytes> bytes{};
    std::size_t size{0};
    std::uint32_t expires_in_s{0};
};

// What the board can do with its groups. App task only.
class GroupPort {
public:
    virtual ~GroupPort() = default;
    [[nodiscard]] virtual Code groups(std::array<std::uint64_t, kGroups>& out, std::size_t& count) = 0;
    [[nodiscard]] virtual Code info(std::uint64_t group, GroupInfo& out) = 0;
    [[nodiscard]] virtual Code create(std::string_view name, LocationRule rule, std::uint64_t& group) = 0;
    [[nodiscard]] virtual Code invite(std::uint64_t group, std::string_view label, InviteInfo& out) = 0;
    [[nodiscard]] virtual Code remove(std::uint64_t group, const MemberKey& member) = 0;
    [[nodiscard]] virtual Code send(std::uint64_t group, std::string_view text, DeliveryInfo& out) = 0;
    [[nodiscard]] virtual Code delivery(std::uint64_t group, std::uint32_t number, DeliveryInfo& out) = 0;
    [[nodiscard]] virtual Code end(std::uint64_t group) = 0;
    [[nodiscard]] virtual Code forget(std::uint64_t group) = 0;
};

#if OPENTRAIL_SERVER_DIRECT
enum class DirectReason : std::uint8_t { none, expired, off, removed, ended, cancelled, restarted };
struct DirectDelivery {
    enum class State : std::uint8_t { waiting, delivered, failed };
    State state{State::waiting};
    DirectReason reason{DirectReason::none};  // of a failed one
};
struct DirectStatus {
    DirectState direct{DirectState::unknown};
    std::uint32_t chat{0};  // 0: none yet
    std::uint32_t last_sent{0};
    std::uint8_t waiting{0};
};
// The private texts of this board's own groups. App task only. The desk has
// checked the group and the member before it asks.
class DirectPort {
public:
    virtual ~DirectPort() = default;
    // This link carries direct messages: it is protected and its server takes them.
    [[nodiscard]] virtual bool available() const = 0;
    [[nodiscard]] virtual Code send(std::uint64_t group, const MemberKey& member, std::uint32_t chat,
                                    std::string_view text, std::uint32_t& number) = 0;
    // A sent text by its record, also for a member who is gone.
    [[nodiscard]] virtual Code delivery(std::uint64_t group, const MemberKey& member, std::uint32_t chat,
                                        std::uint32_t number, DirectDelivery& out) = 0;
    [[nodiscard]] virtual Code cancel(std::uint64_t group, const MemberKey& member, std::uint32_t chat,
                                      std::uint32_t number, DirectDelivery& out) = 0;
    [[nodiscard]] virtual Code status(std::uint64_t group, const MemberKey& member, DirectStatus& out) = 0;
    [[nodiscard]] virtual Code check(std::uint64_t group, const MemberKey& member, DirectState& out) = 0;
};

// A text a member wrote to the server. `chat` and `number` name it for good;
// `missing` numbers just before it never arrived.
struct DirectText {
    std::uint64_t group{0};
    MemberKey member{};
    std::string_view name;
    std::uint32_t chat{0}, number{0};
    std::uint8_t missing{0};
    const std::uint8_t* text{nullptr};
    std::size_t size{0};
};
[[nodiscard]] std::size_t direct_text_id(char* out, std::size_t capacity, std::uint32_t chat, std::uint32_t number);
[[nodiscard]] std::size_t encode_direct_text(char* out, std::size_t capacity, const DirectText& text);
[[nodiscard]] std::size_t encode_direct_delivery(char* out, std::size_t capacity, std::string_view id,
                                                 std::uint64_t group, const MemberKey& member, std::uint32_t chat,
                                                 std::uint32_t number, const DirectDelivery& delivery);
[[nodiscard]] std::size_t encode_direct_changed(char* out, std::size_t capacity, std::string_view id,
                                                std::uint64_t group, const MemberKey& member, DirectState direct);
#endif

#if OPENTRAIL_GROUPS_NEARBY
inline constexpr std::size_t kJoinRequests = 3;  // waiting at one time

// A person nearby who asks to join, as the administrator sees them.
struct JoinRequest {
    std::uint64_t request{0};
    std::uint64_t group{0};
    std::array<char, kNameBytes> name{};
    std::uint8_t name_size{0};
    std::array<char, 4> code{};
    std::uint32_t expires_in_s{0};
    bool removed_before{false};
    [[nodiscard]] std::string_view name_view() const { return {name.data(), name_size}; }
};
enum class JoinState : std::uint8_t { open, joined, denied, expired, replaced, failed };

// Groups nearby on this board, for the server's administrator. App task only.
// The desk has checked the link, and for `discoverable` the group.
class JoinPort {
public:
    virtual ~JoinPort() = default;
    [[nodiscard]] virtual Code discoverable(std::uint64_t group, bool on) = 0;
    [[nodiscard]] virtual Code requests(std::array<JoinRequest, kJoinRequests>& out, std::size_t& count) = 0;
    // An empty name keeps the one the request shows.
    [[nodiscard]] virtual Code approve(std::uint64_t request, std::string_view name, std::uint64_t& group) = 0;
    [[nodiscard]] virtual Code deny(std::uint64_t request, std::uint64_t& group) = 0;
    // The rest is asked often and reads no storage while nothing changes.
    // Nothing while the board cannot tell.
    [[nodiscard]] virtual std::optional<bool> is_discoverable(std::uint64_t group) = 0;
    // The waiting requests, oldest first; 0: no more.
    [[nodiscard]] virtual std::uint64_t waiting(std::size_t index) = 0;
    [[nodiscard]] virtual JoinState state(std::uint64_t request) = 0;
    // That exact invite can still be used.
    [[nodiscard]] virtual bool invite_lives(const InviteInfo& invite) = 0;
};

// Tells the server about requests that come and end, and about an invite it
// was given that stopped working early. Each is told once; what the sink has no
// room for is offered again at the next look.
class JoinWatch {
public:
    class Sink {
    public:
        virtual ~Sink() = default;
        // A message still waiting for the server leaves; nothing when it is gone.
        virtual void drop(std::string_view id) = 0;
        [[nodiscard]] virtual bool push(std::string_view id, const char* json, std::size_t size) = 0;
    };
    // The server got this invite of the group just now.
    void invited(std::uint64_t group, const InviteInfo& invite, std::uint64_t now_ms, Sink& sink);
    // True when nothing is left to tell.
    [[nodiscard]] bool look(JoinPort& port, Sink& sink, std::uint64_t now_ms);

private:
    // Three waiting, one approved, and some that ended while there was no room.
    static constexpr std::size_t kTold = 8;
    struct Told {
        std::uint64_t request{0}, group{0};
    };
    struct Invite {
        std::uint64_t group{0};
        InviteInfo info{};
        std::uint64_t until_ms{0};
    };
    std::array<Told, kTold> told_{};
    std::array<Invite, kGroups> invites_{};
    std::array<JoinRequest, kJoinRequests> cards_{};
};
#endif

[[nodiscard]] std::size_t encode_failure(char* out, std::size_t capacity, std::string_view id, Code code);
// The invite as the text a phone shows and scans (V1InviteCodeText).
[[nodiscard]] std::size_t invite_code(char* out, std::size_t capacity, const std::uint8_t* invite, std::size_t size);

// Runs commands one at a time and remembers the last results of those that
// change something, so a repeated id is answered and not run again. About 7 KB:
// kept in PSRAM on the board.
class CommandDesk {
public:
    static constexpr std::size_t kRemembered = 8;
    // The longest one kept is a direct.cancel (checked in gateway_commands.cpp).
    static constexpr std::size_t kRememberedBytes = 288;
    // Writes the result; its size, never 0 for a command with a valid id and
    // kResultBytes of room.
    [[nodiscard]] std::size_t run(const Command& command, GroupPort& port, char* out, std::size_t capacity);
#if OPENTRAIL_SERVER_DIRECT
    // Without one, direct.* is unsupported.
    void serve_direct(DirectPort* direct) { direct_ = direct; }
#endif
#if OPENTRAIL_GROUPS_NEARBY
    // Without one, group.discoverable and join.* are unsupported.
    void serve_joins(JoinPort* joins) { joins_ = joins; }
    // The invite of the last group.invite that was ok.
    [[nodiscard]] const InviteInfo& last_invite() const { return invite_; }
#endif

private:
#if OPENTRAIL_GROUPS_NEARBY
    [[nodiscard]] Code run_join(const Command& command, GroupPort& port, class Writer& w);
    JoinPort* joins_{nullptr};
    std::array<JoinRequest, kJoinRequests> requests_{};
#endif
#if OPENTRAIL_SERVER_DIRECT
    [[nodiscard]] Code run_direct(const Command& command, GroupPort& port, class Writer& w);
    DirectPort* direct_{nullptr};
#endif
    struct Kept {
        std::array<char, kServerIdBytes> id{};
        std::uint8_t id_size{0};
        std::array<char, kRememberedBytes> json{};
        std::uint16_t size{0};
    };
    std::array<Kept, kRemembered> kept_{};
    std::size_t next_{0};
    GroupInfo info_{};
    InviteInfo invite_{};
};

// Commands waiting for the app task, in the order they came. The caller locks.
class CommandQueue {
public:
    static constexpr std::size_t kWaiting = 4;
    enum class Offer : std::uint8_t { kept, busy, ignored };
    // `dev1`: this link's welcome said dev-1. Without it a command is ignored:
    // not run and not answered. `busy`: no room, answer Code::busy.
    [[nodiscard]] Offer offer(const Command& command, bool dev1);
    // The next command; it keeps its place until finish().
    [[nodiscard]] const Command* next() const { return count_ ? &waiting_[0] : nullptr; }
    // Takes the next command off if it is still this one. False when it is not:
    // the link was lost meanwhile, and its result is not sent.
    [[nodiscard]] bool finish(std::string_view id);
    void clear() { count_ = 0; }

private:
    std::array<Command, kWaiting> waiting_{};
    std::size_t count_{0};
};

// The last signal of each member's board, by member key: it is the same board
// in every group. In memory only, so empty after a restart.
class SignalBook {
public:
    static constexpr std::size_t kPlaces = kGroups * (kMembers - 1);
    // A frame the member's keys proved to be its own, as the radio received it.
    // Kept only with an RSSI in the contract's range (-200 to 0 dBm); an SNR out
    // of range (-40 to 40 dB) is left out. The oldest makes room when full.
    void note(const MemberKey& member, std::int16_t rssi_dbm, std::optional<std::int16_t> snr_quarter_db,
              std::uint64_t now_ms);
    [[nodiscard]] std::optional<Signal> find(const MemberKey& member, std::uint64_t now_ms) const;

private:
    struct Place {
        bool used{false};
        MemberKey member{};
        std::int16_t rssi_dbm{0};
        std::optional<std::int16_t> snr_quarter_db;
        std::uint64_t at{0};
    };
    std::array<Place, kPlaces> places_{};
};

enum class EventKind : std::uint8_t { joined, left, ended };
struct GroupEvent {
    EventKind kind{EventKind::joined};
    std::uint64_t group{0};
    std::uint32_t version{0};
    const MemberInfo* member{nullptr};  // joined and left
};
[[nodiscard]] std::size_t encode_event(char* out, std::size_t capacity, std::string_view id, const GroupEvent& event);

// Finds who joined or left since the last look. The first look at a group only
// remembers it: the server reads the groups after every welcome.
class RosterWatch {
public:
    class Sink {
    public:
        virtual ~Sink() = default;
        // False when the event could not be kept: it is offered again.
        [[nodiscard]] virtual bool take(const GroupEvent& event) = 0;
    };
    // True when everything was read and every event taken.
    [[nodiscard]] bool look(GroupPort& port, Sink& sink);
    // I-522: the member's roster name as last read, empty when it has none or
    // the roster was not read.
    [[nodiscard]] std::string_view name_of(std::uint64_t group, const MemberKey& member) const;

private:
    struct Known {
        std::uint64_t group{0};
        bool ended{false};
        std::array<MemberInfo, kMembers> members{};
        std::uint8_t member_count{0};
    };
    std::array<Known, kGroups> known_{};
    GroupInfo info_{};
};

}  // namespace opentrail::gateway
