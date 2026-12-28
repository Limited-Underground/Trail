#pragma once

#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/companion_group_configuration.hpp"
#include "opentrail/group_roster.hpp"
#include "opentrail/secure_random.hpp"

namespace opentrail::companion { class ConfigurationGroupOwner; class ConfigurationLocationOwner; }
namespace opentrail::gateway { class ServerAuthority; }
namespace opentrail::persistence { class GroupQrPairKeys; class PersistentKvBackend; }

namespace opentrail::target::heltec_v4_bench {

class BoardPairingRuntime;
class BoardMessagingRuntime;

struct CompanionGroupInputs {
    security::SecureRandomSource& entropy;
    BoardPairingRuntime* pairing{nullptr};
    BoardMessagingRuntime* messaging{nullptr};
};

// The app task selects its current enrollment owner and physical entropy source.
CompanionGroupInputs companion_group_inputs();

// Constructed with the real GATT authority source. Work stays on the app task
// and uses the existing factory-reset serialization held by configuration service.
companion::ConfigurationGroupBackend& companion_group_backend(
    companion::DeviceNameAuthoritySource& authority);

// The group owner once the companion runtime has built it, else null. App task
// only (F8 radio join, Link Test).
companion::ConfigurationGroupOwner* companion_group_owner_started();

// D-179: the board's QR-joined pair key records, or null when the storage or
// identity is unavailable. App task only. After a failed store, call
// companion_group_pair_keys_reopen() so the next use reads what was kept.
persistence::GroupQrPairKeys* companion_group_pair_keys();
// F8 step 2e: the QR join runtime publishes its step for the app (app task only).
void publish_group_join_progress(const companion::GroupJoinProgress&);
void companion_group_pair_keys_reopen();
// F8 member messages (app task only): this board's identity public key from
// its current identity owner, false while first pairing holds it.
bool companion_group_local_key(identity::roster::PublicKey&);
// The handler for OTGC 10 to 12 (Link Test: the board's messenger). Without
// one the commands report unavailable.
using GroupMessageHandler = companion::GroupConfigurationResult (*)(void*, const companion::GroupConfigurationCommand&);
void register_group_message_handler(GroupMessageHandler handler, void* context);
// I-159 introduced pairs (app task only). Told when the group owner stored a
// member's acceptance (OTGC 14), a new roster or a group's end.
using MemberAcceptedHandler = void (*)(void*, std::uint64_t group);
void register_member_accepted_handler(MemberAcceptedHandler handler, void* context);
// D-337 (I-425): a member's Leave goes to the group messenger (true once its
// signed leave waits to go to the admin).
using LeaveHandler = bool (*)(void*, std::uint64_t group);
void register_leave_handler(LeaveHandler handler, void* context);
// #549 review: the waiting leave kept across a restart (one at a time), and
// its end (the record goes; D-340 pair keys a Stop Trust left go too).
bool group_leave_keep(std::uint64_t group, std::uint32_t version);
// 1 kept, 0 none, -1 not readable now.
int group_leave_kept(std::uint64_t& group, std::uint32_t& version);
void group_leave_done(std::uint64_t group);
// I-314: wipes a group's QR pair keys (as Stop Trust); true once done.
bool companion_group_wipe_pair_keys(std::uint64_t group);
// #579 review: the group whose admin-side QR join has started and not finished
// (0: none), set by the join runtime every pass; Invite refuses that group.
void group_qr_join_running(std::uint64_t group);
#if OPENTRAIL_GROUPS_NEARBY
// Groups nearby: that group, and whether any join runs (either side), set by
// the join runtime every pass.
std::uint64_t group_admin_join_running();
void group_any_join_running(bool running);
bool group_any_join_running();
#endif
// #549 review: the leave is over because this board is a member again: the
// record goes, pair keys stay.
void group_leave_dropped(std::uint64_t group);
// #549 review: this board completed a QR join of `group`: a kept leave of
// that group goes (record only), and the messenger is told.
void group_join_completed(std::uint64_t group);
using JoinCompletedHandler = void (*)(void*, std::uint64_t group);
void register_join_completed_handler(JoinCompletedHandler handler, void* context);
// I-562: whether a removed member's board has taken its removal. False
// without a handler (no messaging in this build).
bool group_removal_taken(std::uint64_t group, const identity::roster::PublicKey& member);
using RemovalTakenHandler = bool (*)(void*, std::uint64_t group, const identity::roster::PublicKey& member);
void register_removal_taken_handler(RemovalTakenHandler handler, void* context);
// I-199: whether the board's message-number and receive records can serve
// `groups` (its live groups and the one about to be made). Create and Join ask
// before making one. Without a handler (no messaging in this build) there is
// always room.
using GroupRecordsRoomHandler = companion::GroupRecordsRoom (*)(void*, const identity::roster::GroupName* groups,
                                                                std::size_t count,
                                                                const identity::roster::Fingerprint& local);
void register_group_records_room_handler(GroupRecordsRoomHandler handler, void* context);
// I-160: a cleared group's message records are freed (see
// GroupOwnerPlatform::forget_group_records). Without a handler nothing is held.
using GroupForgetRecordsHandler = bool (*)(void*, const identity::roster::GroupName& group,
                                           const identity::roster::Fingerprint& local, bool numbers);
void register_group_forget_records_handler(GroupForgetRecordsHandler handler, void* context);
// Signs an introduced-pair start or binding with the board identity (the
// identity owner refuses any other input); false while first pairing holds it.
bool companion_group_sign_pair(const std::uint8_t* bytes, std::size_t size, identity::roster::Signature& out);
// The group owner's roster and pair index stores (shared, same task), or null
// before the owner exists or while the store is not ready.
persistence::PersistentKvBackend* companion_group_roster_storage();
persistence::PersistentKvBackend* companion_group_catalog_storage();
// I-158: this board's roster alias from its stored public name, cut to a whole
// character within the alias limit. False when no usable name is stored.
bool board_public_alias(std::array<char, identity::roster::kMaximumAliasBytes>& out, std::size_t& size);

#if OPENTRAIL_GATEWAY
// D-374: the group owner for the server's commands (app task only, with the
// factory-reset serialization held, as for a phone command). Null members
// until the companion runtime has built it.
struct GatewayGroups {
    companion::ConfigurationGroupBackend* backend{nullptr};
    companion::ConfigurationGroupOwner* owner{nullptr};
    gateway::ServerAuthority* authority{nullptr};
};
GatewayGroups companion_gateway_groups();
// Told when a roster or a group's end was stored; it must only take note.
void register_gateway_roster_handler(void (*handler)());
#if OPENTRAIL_SERVER_DIRECT
// False: Forget Group is refused, from the phone too.
void register_gateway_forget_check(bool (*check)(std::uint64_t group));
#endif
#endif

#if OPENTRAIL_RADIO_RUNTIME
companion::ConfigurationLocationBackend& companion_location_backend(
    companion::DeviceNameAuthoritySource& authority);
// I-212: the location owner once the companion runtime has built it, else
// null. App task only (group positions over the radio).
companion::ConfigurationLocationOwner* companion_location_owner_started();
#endif

}  // namespace opentrail::target::heltec_v4_bench
