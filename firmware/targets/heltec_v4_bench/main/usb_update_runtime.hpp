#pragma once

// Signed USB update on the Heltec V4 board (A11 step 3): the ESP-IDF side of
// firmware/components/update (opentrail/usb_update.hpp). Built only with
// OPENTRAIL_USB_UPDATE (on in every V1 production build).

#include <cstdint>

namespace opentrail::target::heltec_v4_bench {

// Starts the console reader task that runs update sessions, and reads this
// boot's trial state. Call once, early in app_main.
void start_usb_update();

// Trial boot of an updated image: the boot self-check result, the runtime
// being up, and a tick from the main loop (confirm, or roll back).
void usb_update_self_check(bool passed);
void usb_update_runtime_started();
void usb_update_tick(std::uint64_t uptime_ms);

}  // namespace opentrail::target::heltec_v4_bench
