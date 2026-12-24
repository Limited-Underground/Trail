#pragma once

// F9: conversations outside a group on the board (requirement 5; D-230 code
// invite; D-232; D-059 part 2). Link Test builds only: direct frames go over
// the radio only there, like the QR group join (D-170 b, until I-079 is settled).
//
// One app-task owner of the direct catalog and its eight storage scopes, the
// consent owner, the protected app's OTDC commands and the chats' radio side.
// The pairing of a conversation runs in BoardPairingRuntime's direct mode, and
// only on a board with no retained board pair: while the retained-pair
// messaging owner holds the radio and the board identity, a new chat is refused
// and no chat uses the radio (D-232).
//
// Text runs in DirectConversationRadio: one accepted conversation on the radio
// at a time, its keys renewed automatically, its packet lanes in the shared
// pairing storage under the conversation's own scope.

#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/companion_location_owner.hpp"
#include "opentrail/direct_conversation_radio.hpp"
#include "opentrail/phone_approval_authority.hpp"

namespace opentrail::target::heltec_v4_bench {

class BoardPairingRuntime;
class BoardMessagingRuntime;
class HeltecV4Lora;

// App task, once, before Bluetooth starts: the two radio owners and the radio.
void attach_direct_runtime(BoardPairingRuntime& pairing, BoardMessagingRuntime& messaging, HeltecV4Lora& radio,
                           security::SecureRandomSource& random);

// Constructed with the real GATT authority source. Construction performs no I/O.
companion::ConfigurationDirectBackend& companion_direct_backend(
    companion::DeviceNameAuthoritySource& authority);

// D-271: the board's approval slots, shared by the review owners that open
// them and the protected app's OTDC approval commands that answer them. App
// task. Opens nothing before attach (no secure random source yet).
companion::PhoneApprovalAuthority& phone_approvals();

// The chats' radio side, for the app task's radio loop. Valid after attach.
companion::DirectConversationRadio& direct_radio();

// D-271 checkpoint 2 (people nearby): a received radio frame (true if it was
// a discovery frame, consumed), and the next discovery frame to send now.
// direct_discovery_tick runs once per main-loop tick: it makes the owner when
// it can, reloads a changed profile and checks the phone.
void direct_discovery_tick(std::uint64_t now_ms);
bool direct_discovery_on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms);
// answers_only: while a pairing holds the radio (D-306), only a waiting answer.
bool direct_discovery_next_frame(std::uint64_t now_ms, std::uint8_t* out, std::size_t& size,
                                 bool answers_only = false);
// I-287: true only while the discovery frame last given to the radio is still
// wanted (Discoverable on for a reply or request frame, the same phone
// session, the same search for a probe). The radio asks just before it sends.
bool direct_discovery_launch_allowed(std::uint64_t now_ms);

// The live chat's rekey while it holds the board identity, or null. The group
// signers go through it, as they go through the retained-pair messaging owner.
security_evaluation::F5RekeySession* direct_identity_holder();

// Requirement 7 (location audience): true only when an accepted conversation
// has this location scope ID (direct_location_scope_id) and this current
// traffic generation.
bool direct_location_audience(std::uint64_t scope_id, std::uint64_t generation);
// D-286: whether a kept sharing choice's chat is still accepted.
companion::LocationAudienceState direct_location_scope_state(std::uint64_t scope_id);
// D-288: Request location goes to the chat radio through this.
companion::ConfigurationLocationRequests& direct_location_requests();

// App task, after each radio poll: logs the direct location and collected
// receipt counters when they change (counts only, never coordinates or ids).
void log_direct_location();

#if OPENTRAIL_GROUPS_NEARBY
// Groups nearby asks the chats' blocked list. Null before the chats started.
companion::DirectConversationOwner* direct_conversation_owner();
#endif

}  // namespace opentrail::target::heltec_v4_bench
