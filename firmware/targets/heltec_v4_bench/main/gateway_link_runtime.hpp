#pragma once

// Gateway build (D-374, D-385): Wi-Fi station and the dev-0 link to
// Trail-Server. The board forwards the group texts and member positions it
// takes, in the phone's place; nothing else (no keys, frames or storage)
// goes over the link. Built only with OPENTRAIL_GATEWAY.

#include <cstdint>

namespace opentrail::target::heltec_v4_bench {

class BoardGroupMessagesRuntime;

// Starts Wi-Fi (station, the build's network) and the link task. Once, from
// the app task, after the radio runtime is set up.
void start_gateway_link();
// App task, every pass: hands new texts and positions to the link and lets
// the board drop texts the server acknowledged.
void service_gateway_link(std::uint64_t now_ms, BoardGroupMessagesRuntime& messages);

}  // namespace opentrail::target::heltec_v4_bench
