#pragma once

// Board check and V4.3 radio hold for the Heltec V4 bench target (D-371).
// See heltec_board_selection.hpp for what differs between the boards.

#include "heltec_board_selection.hpp"

namespace opentrail::target::heltec_v4_bench {

struct BoardCheck {
    heltec_v43::IdentityProbe probe{};
    heltec_v43::BoardIdentity identity{heltec_v43::BoardIdentity::unidentified};
    bool radio_allowed{false};
};

// V4.3 build: drives Vfem enable, CSD, CTX and the SX1262 reset low (the
// radio-off hold of the V4.3 radio-off image), as the bootloader hook already
// did. The first thing app_main does. Nothing on a V4.2 build.
void apply_board_radio_hold();

// Runs the V4.3 CSD probe (heltec_v43::probe_board) before the radio starts.
// On a V4.3 build the probe ends in the full V4.3 hold; on a V4.2 build it
// touches GPIO2 and GPIO7 only and leaves both driven low (front end off).
[[nodiscard]] BoardCheck run_board_check();

}  // namespace opentrail::target::heltec_v4_bench
