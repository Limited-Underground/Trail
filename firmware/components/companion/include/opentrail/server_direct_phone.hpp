#pragma once

// A member's phone and its board's private texts with a group's server: group
// operations 29 to 33 over the group messenger. Only builds with
// OPENTRAIL_SERVER_DIRECT have it. The caller serializes every call.

#include <optional>

#include "opentrail/companion_server_direct_configuration.hpp"
#include "opentrail/group_member_messenger.hpp"

namespace opentrail::companion {

class ServerDirectPhone final {
public:
    // gateway: the texts belong to the server; its phone gets none of this.
    explicit ServerDirectPhone(bool gateway) : gateway_(gateway) {}

    // `messenger` is null while the board cannot start it. `boot`: a random
    // value of this start of the board, not 0.
    [[nodiscard]] ServerDirectResult execute(GroupMemberMessenger* messenger, const ServerDirectCommand& command,
                                             std::uint32_t boot, std::uint64_t now_ms);
    // What the connected app said; kept until the board could save it.
    void app_shows(bool can) { app_ = can; }
    [[nodiscard]] bool pending() const { return app_.has_value(); }
    void service(GroupMemberMessenger* messenger, std::uint64_t now_ms);

private:
    const bool gateway_;
    std::optional<bool> app_;
};

}  // namespace opentrail::companion
