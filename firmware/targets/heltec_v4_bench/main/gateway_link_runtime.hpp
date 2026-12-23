#pragma once

// Gateway build (D-374, D-385): Wi-Fi station and the development link to
// Trail-Server. The board forwards the group texts and member positions it
// takes, in the phone's place, and runs the server's group commands (dev-1,
// docs/firmware/GATEWAY_LINK_COMMANDS.md). No keys, frames or storage go over
// the link. Built only with OPENTRAIL_GATEWAY.

#include <cstdint>

namespace opentrail::target::heltec_v4_bench {

class BoardGroupMessagesRuntime;

// Starts Wi-Fi (station, the build's network) and the link task. Once, from
// the app task, after the radio runtime is set up.
void start_gateway_link();
// App task, every pass: hands new texts and positions to the link and lets
// the board drop texts the server acknowledged; then runs at most one waiting
// server command.
void service_gateway_link(std::uint64_t now_ms, BoardGroupMessagesRuntime& messages);

}  // namespace opentrail::target::heltec_v4_bench
