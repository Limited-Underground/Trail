#pragma once

// Gateway build (D-374): the server's group commands on the phone's own group
// owner (ConfigurationGroupOwner), its storage and its messenger. Nothing here
// signs, stores or sends by itself.

#include "opentrail/companion_group_owner.hpp"
#include "opentrail/gateway_commands.hpp"

namespace opentrail::gateway {

// The group owner acts only for a live, authorized session: today the phone's.
// While the app task runs one server command this stands in for it; at every
// other moment the phone's own authority is passed on unchanged. dev-1 has no
// sign-in of its own (G-1), so only the gateway build may use it.
class ServerAuthority final : public companion::DeviceNameAuthoritySource {
public:
    explicit ServerAuthority(companion::DeviceNameAuthoritySource& phone) : phone_(phone) {}
    [[nodiscard]] companion::DeviceNameAuthority current() noexcept override;
    class Serving {
    public:
        explicit Serving(ServerAuthority& owner) : owner_(owner) { owner_.serving_ = true; }
        ~Serving() { owner_.serving_ = false; }
        Serving(const Serving&) = delete;
        Serving& operator=(const Serving&) = delete;

    private:
        ServerAuthority& owner_;
    };

private:
    companion::DeviceNameAuthoritySource& phone_;
    bool serving_{false};
};

// What the board knows of itself and of a member.
class MemberLinks {
public:
    virtual ~MemberLinks() = default;
    // This board's own member key; false while it is in use for a pairing.
    [[nodiscard]] virtual bool local(MemberKey& out) = 0;
    [[nodiscard]] virtual bool connected(std::uint64_t group, const MemberKey& member) = 0;
    // Seconds since a frame or an answer came from it on this boot.
    [[nodiscard]] virtual std::optional<std::uint32_t> heard_ago_s(std::uint64_t group, const MemberKey& member) = 0;
    // The signal of the last frame received from it, in any group.
    [[nodiscard]] virtual std::optional<Signal> signal(const MemberKey& member) = 0;
#if OPENTRAIL_SERVER_DIRECT
    // Whether it can get private texts; nothing while this link has none.
    [[nodiscard]] virtual std::optional<DirectState> direct(std::uint64_t group, const MemberKey& member) = 0;
    // ok, or why the group has to stay: private texts of its members still have
    // to reach the server (busy), or that cannot be told (unavailable).
    [[nodiscard]] virtual Code may_forget(std::uint64_t group) = 0;
#endif
#if OPENTRAIL_GROUPS_NEARBY
    // The server's admin removed that member just now (not a member's Leave).
    virtual void removed_by_admin(std::uint64_t group, const MemberKey& member) = 0;
#endif
};

class OwnerGroupPort final : public GroupPort {
public:
    // `backend` is the owner as the phone reaches it. `inviter` is the label of
    // an invite that names none.
    OwnerGroupPort(companion::ConfigurationGroupBackend& backend, companion::ConfigurationGroupOwner& owner,
                   ServerAuthority& authority, MemberLinks& links, std::string_view inviter)
        : backend_(backend), owner_(owner), authority_(authority), links_(links), inviter_(inviter) {}
    [[nodiscard]] Code groups(std::array<std::uint64_t, kGroups>& out, std::size_t& count) override;
    [[nodiscard]] Code info(std::uint64_t group, GroupInfo& out) override;
    [[nodiscard]] Code create(std::string_view name, LocationRule rule, std::uint64_t& group) override;
    [[nodiscard]] Code invite(std::uint64_t group, std::string_view label, InviteInfo& out) override;
    [[nodiscard]] Code remove(std::uint64_t group, const MemberKey& member) override;
    [[nodiscard]] Code send(std::uint64_t group, std::string_view text, DeliveryInfo& out) override;
    [[nodiscard]] Code delivery(std::uint64_t group, std::uint32_t number, DeliveryInfo& out) override;
    [[nodiscard]] Code end(std::uint64_t group) override;
    [[nodiscard]] Code forget(std::uint64_t group) override;

private:
    struct Found {
        companion::GroupConfigurationScope scope{};
        companion::GroupConfigurationRosterState state{};
    };
    companion::GroupConfigurationResult execute(const companion::GroupConfigurationCommand& command);
    companion::GroupConfigurationResult read_slot(std::uint8_t slot);
    Code find(std::uint64_t group, Found& out);
    // find(), then the group must be this board's own and active.
    Code own_active(std::uint64_t group, Found& out);

    companion::ConfigurationGroupBackend& backend_;
    companion::ConfigurationGroupOwner& owner_;
    ServerAuthority& authority_;
    MemberLinks& links_;
    std::string_view inviter_;
    // Off the app task's stack.
    identity::roster::Roster roster_{};
    companion::GroupConfigurationCommand command_{};
};

}  // namespace opentrail::gateway
