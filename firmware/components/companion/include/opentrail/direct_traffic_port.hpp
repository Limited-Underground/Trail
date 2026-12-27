#pragma once

#include <cstddef>
#include <cstdint>

#include "opentrail/companion_direct_configuration.hpp"
#include "opentrail/direct_conversation_owner.hpp"

namespace opentrail::companion {

// One received text for the phone. message_id is the board's receive serial
// for the conversation (the phone's cursor); generation is the current one;
// sender_id is the other phone's message id for the text (I-213).
using DirectReceivedText = DirectConfigurationText;
using DirectLocationPin = DirectConfigurationLocation;

// F9: text over the board radio for one accepted conversation (OTDC 11 to 13).
// The phone names the slot and the traffic generation it read; anything else
// answers stale. Received and delivery are the phone's polls (as F8's group
// chat): received returns the first text after the cursor, or busy when there
// is none yet; delivery returns the phase of one sent message id.
// Requirement 7 (OTDC 14): location returns the peer's latest position for the
// conversation, or busy when none is held.
// I-213 (OTDC 15): collected holds a receipt for the other board saying this
// phone stored the text with that sender id; busy when there is no room yet.
class DirectTrafficPort {
public:
    virtual ~DirectTrafficPort() = default;
    virtual DirectResult send(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                              const std::uint8_t* bytes, std::size_t size) = 0;
    // I-563 (OTDC 32): an urgent text, before every regular text held. A route
    // that holds no texts sends it as any other.
    virtual DirectResult send_first(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                    const std::uint8_t* bytes, std::size_t size) {
        return send(slot, generation, id, bytes, size);
    }
    virtual DirectResult received(std::size_t slot, std::uint64_t generation, std::uint32_t after,
                                  DirectReceivedText& out) = 0;
    virtual DirectResult delivery(std::size_t slot, std::uint64_t generation, std::uint32_t id,
                                  DirectConfigurationDelivery& out) = 0;
    virtual DirectResult location(std::size_t slot, std::uint64_t generation, DirectLocationPin& out) = 0;
    virtual DirectResult collected(std::size_t slot, std::uint64_t generation, std::uint32_t sender_id) = 0;
    // D-287: the other device's own public name, as it sent it inside this
    // conversation's authenticated session, for exactly this slot and binding.
    // False when none is held (none came yet, or an older peer sends none).
    virtual bool peer_name(std::size_t /*slot*/, const DirectBinding& /*binding*/,
                           DirectConfigurationPeerName& /*out*/) const { return false; }
};

}  // namespace opentrail::companion
