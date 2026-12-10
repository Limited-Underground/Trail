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
};

}  // namespace opentrail::companion
