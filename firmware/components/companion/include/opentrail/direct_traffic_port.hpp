#pragma once

#include <cstddef>
#include <cstdint>

#include "opentrail/companion_direct_configuration.hpp"
#include "opentrail/direct_conversation_owner.hpp"

namespace opentrail::companion {

// One received text for the phone. message_id is the board's receive serial
// for the conversation (the phone's cursor); generation is the current one.
using DirectReceivedText = DirectConfigurationText;
using DirectLocationPin = DirectConfigurationLocation;

// F9: text over the board radio for one accepted conversation (OTDC 11 to 13).
// The phone names the slot and the traffic generation it read; anything else
// answers stale. Received and delivery are the phone's polls (as F8's group
// chat): received returns the first text after the cursor, or busy when there
// is none yet; delivery returns the phase of one sent message id.
// Requirement 7 (OTDC 14): location returns the peer's latest position for the
// conversation, or busy when none is held.
class DirectTrafficPort {
public:
    virtual ~DirectTrafficPort() = default;
    virtual DirectResult send(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                              const std::uint8_t* bytes, std::size_t size) = 0;
    virtual DirectResult received(std::size_t slot, std::uint64_t generation, std::uint32_t after,
                                  DirectReceivedText& out) = 0;
    virtual DirectResult delivery(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                  DirectConfigurationDelivery& out) = 0;
    virtual DirectResult location(std::size_t slot, std::uint64_t generation, DirectLocationPin& out) = 0;
};

}  // namespace opentrail::companion
