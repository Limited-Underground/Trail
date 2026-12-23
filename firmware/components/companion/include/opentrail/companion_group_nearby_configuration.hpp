#pragma once
// Groups nearby and request to join, phone commands
// (docs/security/GROUPS_NEARBY_V1.md). They are group operations 20 to 28:
// the same frame kinds (0x0b, 0x8f) and 8-byte header as
// companion_group_configuration.hpp ('OTGC', version 1, operation, status,
// zero), with their own bodies, little-endian. Built only with
// OPENTRAIL_GROUPS_NEARBY; without it these operations stay unknown.
//
//   op                 command body                 result body (status ok)
//   20 discoverable    group 8, action 1            group 8, on 1, shown 1
//   21 search          action 1 (1 start, 0 stop)   searching 1
//   22 read found      index 1                      index 1, count 1, searching 1, present 1,
//                                                   [token 10, rule 1, name length 1, name]
//   23 ask             token 10                     token 10
//   24 ask status      -                            state 1, rule 1, code 4, token 10,
//                                                   seconds left 2, group 8, admin 32
//   25 cancel ask      -                            -
//   26 read request    index 1                      index 1, count 1, present 1, flags 1,
//                                                   [request 8, group 8, code 4,
//                                                    seconds left 2, name length 1, name]
//   27 approve         request 8, name length 1,    request 8, group 8
//                      name (none: the name shown)
//   28 deny            request 8                    request 8, group 8
//
// Any other status is the header alone.

#include "opentrail/companion_configuration_codec.hpp"
#include "opentrail/companion_device_name_owner.hpp"

namespace opentrail::companion {

enum class GroupNearbyOperation : std::uint8_t {
    discoverable = 20, search = 21, read_found = 22, ask = 23, ask_status = 24, cancel_ask = 25,
    read_request = 26, approve = 27, deny = 28,
};

// The numbers of GroupConfigurationStatus, then the new ones.
enum class GroupNearbyStatus : std::uint8_t {
    ok = 0, unavailable = 1, refused = 2, stale = 3, uncertain = 4, missing = 5, records_full = 6,
    busy = 7,          // another join runs or an approved device is on its way; up to 3 minutes
    full = 8,          // the group, or this board's four places for groups
    invalid_name = 9,  // not usable, or another member has it
};

enum class GroupNearbyAction : std::uint8_t { off = 0, on = 1, read = 2 };

// Whether people nearby can see a discoverable group now.
enum class GroupNearbyShown : std::uint8_t {
    no = 0, yes = 1,
    name_not_usable = 2,  // no name, or one that cannot be shown nearby
    group_full = 3,
};

enum class GroupAskState : std::uint8_t {
    none = 0,
    asking = 1,
    code_ready = 2,      // compare the code with the group's admin
    joining = 3,         // approved; Join Progress (operation 8) shows the rest
    not_approved = 4,    // "Request ended. Ask the group's admin."
    no_answer = 5,
    failed = 6,
    already_member = 7,  // this device already holds that group
    no_place = 8,        // four groups already, or no message records left
};

inline constexpr std::size_t kGroupNearbyTokenBytes = 10;
inline constexpr std::size_t kGroupNearbyNameBytes = 32;
inline constexpr std::size_t kGroupNearbyCodeBytes = 4;

struct GroupNearbyName {
    std::uint8_t size{0};
    std::array<std::uint8_t, kGroupNearbyNameBytes> bytes{};
    bool operator==(const GroupNearbyName& o) const { return size == o.size && bytes == o.bytes; }
};

struct GroupNearbyCommand {
    GroupNearbyOperation operation{GroupNearbyOperation::discoverable};
    std::uint64_t group{0};
    GroupNearbyAction action{GroupNearbyAction::off};
    std::uint8_t index{0};
    std::array<std::uint8_t, kGroupNearbyTokenBytes> token{};
    std::uint64_t request{0};
    GroupNearbyName name{};
};

struct GroupNearbyResult {
    GroupNearbyOperation operation{GroupNearbyOperation::discoverable};
    GroupNearbyStatus status{GroupNearbyStatus::unavailable};
    std::uint64_t group{0};
    std::uint64_t request{0};
    bool on{false};
    GroupNearbyShown shown{GroupNearbyShown::no};
    bool searching{false};
    std::uint8_t index{0}, count{0};
    bool present{false};
    std::array<std::uint8_t, kGroupNearbyTokenBytes> token{};
    std::uint8_t rule{0};
    GroupNearbyName name{};
    GroupAskState ask{GroupAskState::none};
    std::array<char, kGroupNearbyCodeBytes> code{};  // zero until both boards have it
    std::uint16_t seconds_left{0};
    std::array<std::uint8_t, 32> admin{};
    bool removed_before{false};
    bool already_member{false};  // `name` is then the member's name in the group
};

// Runs on the serialized app owner, as ConfigurationGroupBackend.
class ConfigurationGroupNearbyBackend {
public:
    virtual ~ConfigurationGroupNearbyBackend() = default;
    [[nodiscard]] virtual GroupNearbyResult execute(const DeviceNameContext&, const GroupNearbyCommand&) noexcept = 0;
};

// True for a group payload of one of these operations, valid or not.
[[nodiscard]] bool is_group_nearby_payload(const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_group_nearby_command(const GroupNearbyCommand&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<GroupNearbyCommand> decode_group_nearby_command(const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_group_nearby_result(const GroupNearbyResult&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<GroupNearbyResult> decode_group_nearby_result(const std::uint8_t*, std::size_t);
// The answer belongs to that command.
[[nodiscard]] bool group_nearby_result_matches(const GroupNearbyCommand&, const GroupNearbyResult&);

}  // namespace opentrail::companion
