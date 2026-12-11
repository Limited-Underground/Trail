#pragma once

#include <cstdint>

#include "opentrail/companion_direct_configuration.hpp"

namespace opentrail::companion {

// D-271 checkpoint 2: the board's people-nearby owner answers OTDC search,
// heard, ask, outgoing, requests, answer and start (BoardDiscovery).
class DirectDiscoveryPort {
public:
    virtual ~DirectDiscoveryPort() = default;
    [[nodiscard]] virtual DirectConfigurationResult discovery(const DirectConfigurationCommand&,
                                                              std::uint64_t now_ms) = 0;
    // D-271: a people-nearby start with this role (initiator: this board
    // starts the pairing) and code is waiting now. A begin for one is refused without it.
    [[nodiscard]] virtual bool start_waiting(bool initiator, std::uint32_t code, std::uint64_t now_ms) = 0;
};

}  // namespace opentrail::companion
