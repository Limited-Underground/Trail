#pragma once
// D-271 checkpoint 2: what the board's phone saw or set up in people nearby
// (the list, requests, starts, queued frames) belongs to that phone's
// protected connection. When the phone disconnects, or another owner or
// connection takes its place, the board forgets it (BoardDiscovery::phone_gone),
// like the other state of a phone session. Replies to others' probes go on.
// The board calls observe() with its current phone authority on every tick
// (often enough: every 500 ms at most).

#include "opentrail/companion_device_name_owner.hpp"
#include "opentrail/discovery_board.hpp"

namespace opentrail::companion::discovery {

class DiscoveryPhoneWatch {
public:
    enum class Change : std::uint8_t { none, gone, replaced };

    Change observe(const DeviceNameAuthority& now, BoardDiscovery& discovery) {
        const bool linked = now.phase == DeviceNamePhase::connected || now.phase == DeviceNamePhase::ready;
        if (!linked) {
            if (!had_phone_) return Change::none;
            had_phone_ = false;
            discovery.phone_gone();
            return Change::gone;
        }
        const bool replaced = had_phone_ && !same(now.context, phone_);
        phone_ = now.context;
        had_phone_ = true;
        if (replaced) discovery.phone_gone();
        return replaced ? Change::replaced : Change::none;
    }

private:
    // Owner, owner generation, connection and session: any change is another phone session.
    static bool same(const DeviceNameContext& a, const DeviceNameContext& b) {
        return a.device == b.device && a.runtime == b.runtime && a.owner == b.owner &&
               a.owner_generation == b.owner_generation && a.transport_generation == b.transport_generation &&
               a.controller == b.controller && a.session_nonce == b.session_nonce;
    }
    DeviceNameContext phone_{};
    bool had_phone_{false};
};

}  // namespace opentrail::companion::discovery
