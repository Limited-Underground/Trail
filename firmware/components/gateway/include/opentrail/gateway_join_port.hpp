#pragma once

// Gateway build with groups nearby: the server's join commands on the board's
// own GroupNearbyBoard and group owner. Nothing here signs, stores or sends by
// itself, and nothing here checks the link: CommandDesk does.

#include "opentrail/companion_group_owner.hpp"
#include "opentrail/gateway_commands.hpp"
#include "opentrail/group_nearby_board.hpp"

namespace opentrail::gateway {

class OwnerJoinPort final : public JoinPort {
public:
    explicit OwnerJoinPort(companion::ConfigurationGroupOwner& owner) : owner_(owner) {}
    // Null until the board's identity can be read: then nothing is available.
    void use(companion::discovery::GroupNearbyBoard* board) { board_ = board; }

    [[nodiscard]] Code discoverable(std::uint64_t group, bool on) override;
    [[nodiscard]] Code requests(std::array<JoinRequest, kJoinRequests>& out, std::size_t& count) override;
    [[nodiscard]] Code approve(std::uint64_t request, std::string_view name, std::uint64_t& group) override;
    [[nodiscard]] Code deny(std::uint64_t request, std::uint64_t& group) override;
    [[nodiscard]] std::optional<bool> is_discoverable(std::uint64_t group) override;
    [[nodiscard]] std::uint64_t waiting(std::size_t index) override;
    [[nodiscard]] JoinState state(std::uint64_t request) override;
    [[nodiscard]] bool invite_lives(const InviteInfo& invite) override;

private:
    companion::ConfigurationGroupOwner& owner_;
    companion::discovery::GroupNearbyBoard* board_{nullptr};
};

}  // namespace opentrail::gateway
