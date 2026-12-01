#pragma once

// F9: conversations outside a group on the board (requirement 5; D-230 code
// invite; D-232). Link Test builds only: the pairing frames go over the radio
// only there, like the QR group join (D-170 b, until I-079 is settled).
//
// One app-task owner of the direct catalog and its eight storage scopes, the
// consent owner and the protected app's OTDC commands. The pairing of a
// conversation runs in BoardPairingRuntime's direct mode, and only on a board
// with no retained board pair: while the retained-pair messaging owner holds
// the radio and the board identity, a new chat is refused (D-232).
// Protected text and rekeys of a ready conversation are a later step: until
// then a conversation reaches Accepted, never Ready, and Send is unavailable.

#include "opentrail/companion_configuration_dispatcher.hpp"

namespace opentrail::target::heltec_v4_bench {

class BoardPairingRuntime;
class BoardMessagingRuntime;

// App task, once, before Bluetooth starts: the two radio owners.
void attach_direct_runtime(BoardPairingRuntime& pairing, BoardMessagingRuntime& messaging);

// Constructed with the real GATT authority source. Construction performs no I/O.
companion::ConfigurationDirectBackend& companion_direct_backend(
    companion::DeviceNameAuthoritySource& authority);

}  // namespace opentrail::target::heltec_v4_bench
