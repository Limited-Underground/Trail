#pragma once

// Gateway build (D-374), dev-1: the commands MeshTrail Server sends to its
// gateway board, their results, and the events the board sends when a group
// changes. Contract: docs/firmware/GATEWAY_LINK_COMMANDS.md.
//
// Host-testable: no sockets, no clock, no allocation. The groups themselves are
// behind GroupPort; on the board that is the phone's own group owner
// (gateway_group_port.hpp).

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

enum class CommandKind : std::uint8_t { unsupported, list, create, invite, roster, remove, send, delivery, end, forget };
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
    // The group's name, the invite's label or the text to send, as UTF-8.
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

struct MemberInfo {
    MemberKey key{};
    std::array<char, kNameBytes> name{};
    std::uint8_t name_size{0};
    bool admin{false};
    bool self{false};
    bool connected{false};
    std::optional<std::uint32_t> heard_ago_s;
    std::optional<Signal> signal;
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

[[nodiscard]] std::size_t encode_failure(char* out, std::size_t capacity, std::string_view id, Code code);
// The invite as the text a phone shows and scans (V1InviteCodeText).
[[nodiscard]] std::size_t invite_code(char* out, std::size_t capacity, const std::uint8_t* invite, std::size_t size);

// Runs commands one at a time and remembers the last results of those that
// change something, so a repeated id is answered and not run again. About 6 KB:
// kept in PSRAM on the board.
class CommandDesk {
public:
    static constexpr std::size_t kRemembered = 8;
    static constexpr std::size_t kRememberedBytes = 256;
    // Writes the result; its size, never 0 for a command with a valid id and
    // kResultBytes of room.
    [[nodiscard]] std::size_t run(const Command& command, GroupPort& port, char* out, std::size_t capacity);

private:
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
