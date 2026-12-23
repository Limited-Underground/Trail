#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/durable_group_roster.hpp"
#include "opentrail/group_invite_routes.hpp"
#include "opentrail/group_join_claims.hpp"
#if OPENTRAIL_GROUPS_NEARBY
#include "opentrail/group_nearby.hpp"
#endif
#include "opentrail/group_qr_invite.hpp"

namespace opentrail::companion {

class GroupConfigurationPlatform {
public:
    virtual ~GroupConfigurationPlatform() = default;
    // Prepare the current serialized app owner's storage and signer. May read
    // retained records, but must not commission either group namespace.
    [[nodiscard]] virtual const identity::roster::RosterSigner* prepare() noexcept = 0;
    [[nodiscard]] virtual bool random_group_id(std::uint64_t& out) noexcept = 0;
    // F8 Invite. A fresh 128-bit ID from board entropy. The default has none.
    [[nodiscard]] virtual bool random_invite_id(identity::roster::qr::Nonce&) noexcept { return false; }
    // A signer that signs only this exact descriptor with the board identity,
    // or null when the identity is unavailable to the app task.
    [[nodiscard]] virtual const identity::roster::RosterSigner* invite_signer(
        const identity::roster::qr::Descriptor&) noexcept { return nullptr; }
    // F8 QR join, roster N+1. A signer that signs only `next`, and only when
    // `next` is `previous` with exactly one member added by this board as
    // admin, or `previous` ended (I-158 / D-231); null when the identity is
    // unavailable. The default has none.
    // D-179: after Stop Trust is durable, overwrite every kept pair key of that
    // group. False when that could not be confirmed. The default keeps none.
    [[nodiscard]] virtual bool wipe_group_pair_keys(std::uint64_t /*group*/) noexcept { return true; }
    // I-199: whether the board's message-number records and receive histories
    // can serve every one of `groups` (its live groups and the one about to be
    // made) with `local` as sender: each needs a number record and up to five
    // histories, and records are claimed only later (first send, pairing).
    // full: Create and Join refuse with records_full. unavailable: the stores
    // could not be read. The default (no messaging) always has room.
    [[nodiscard]] virtual GroupRecordsRoom group_records_room(const identity::roster::GroupName* /*groups*/,
                                                              std::size_t /*count*/,
                                                              const identity::roster::Fingerprint& /*local*/) noexcept {
        return GroupRecordsRoom::room;
    }
    // I-160: a cleared (forgotten) group's message records go: every receive
    // history `local` holds for `group`, and, when `numbers` is true, its
    // sender-number record too (only for a group `local` can never send in
    // again: ended, or administered by this board). False when that could not
    // be confirmed; the group stays forgotten either way. The default (no
    // messaging) has none.
    [[nodiscard]] virtual bool forget_group_records(const identity::roster::GroupName& /*group*/,
                                                    const identity::roster::Fingerprint& /*local*/,
                                                    bool /*numbers*/) noexcept {
        return true;
    }
    // F8 step 2e: where this board's QR group join is now. The default has none.
    [[nodiscard]] virtual GroupJoinProgress join_progress() noexcept { return {}; }
    // F8 member messages: Send Group Text, Read Group Messages and Group
    // Delivery, answered by the board's messenger. The default has none.
    [[nodiscard]] virtual GroupConfigurationResult group_messages(const GroupConfigurationCommand& command) noexcept {
        return {command.operation, GroupConfigurationStatus::unavailable};
    }
    // I-159: a member's acceptance was stored for `group` (the board's
    // introduced pairs look again at once). The default does nothing.
    virtual void member_accepted(std::uint64_t /*group*/) noexcept {}
    // I-159 review: a new roster or a group's end was stored for `group` (a
    // removed member's introduced pairs end at once). The default does nothing.
    virtual void roster_stored(std::uint64_t /*group*/) noexcept {}
    // D-337 (I-425): a member board's Leave: its group messenger sends the
    // signed leave to the admin. False when it cannot (no such group, no pair
    // with the admin, another leave waiting). The default cannot.
    [[nodiscard]] virtual bool request_leave(std::uint64_t /*group*/) noexcept { return false; }
    // #579 review: true while this admin board's QR join of `group` has
    // started and not finished. A started join may outlive its invite; a new
    // Invite then would take the invite's place and end the running join.
    [[nodiscard]] virtual bool qr_join_running(std::uint64_t /*group*/) noexcept { return false; }
#if OPENTRAIL_GROUPS_NEARBY
    // True while any join runs on this board, in any group and on either side.
    [[nodiscard]] virtual bool any_join_running() noexcept { return false; }
#endif
    // I-158: this board's roster alias, from its public name (cut to a whole
    // character within the alias limit). False when no usable name is set.
    [[nodiscard]] virtual bool local_alias(std::array<char, identity::roster::kMaximumAliasBytes>& /*out*/,
                                           std::size_t& /*size*/) noexcept {
        return false;
    }
    [[nodiscard]] virtual const identity::roster::RosterSigner* successor_signer(
        const identity::roster::Roster& /*previous*/, const identity::roster::Roster& /*next*/) noexcept {
        return nullptr;
    }
};

// Joiner-side outcome of a live Join: the verified invite this board accepted
// and claimed. The QR route fills it today. A later admission route (D-169
// broadcast and PIN) must produce the same verified descriptor before the
// shared handshake and pair activation run; nothing else becomes authority.
struct GroupPendingJoin {
    identity::roster::qr::DescriptorBytes wire{};
    identity::roster::qr::Descriptor descriptor{};
    std::uint64_t deadline_ms{0};
};

class ConfigurationGroupOwner final : public ConfigurationGroupBackend {
public:
    ConfigurationGroupOwner(DeviceNameAuthoritySource& authority,
        persistence::PersistentKvBackend& rosters, persistence::PersistentKvBackend& catalog,
        const identity::roster::RosterCrypto& crypto, GroupConfigurationPlatform& platform)
        : authority_(authority), rosters_(rosters), catalog_(catalog), crypto_(crypto), platform_(platform) {}
    // joins holds the joiner's durable invite claims (ot_group_join). Without
    // it, Join reports unavailable.
    ConfigurationGroupOwner(DeviceNameAuthoritySource& authority,
        persistence::PersistentKvBackend& rosters, persistence::PersistentKvBackend& catalog,
        persistence::PersistentKvBackend& joins,
        const identity::roster::RosterCrypto& crypto, GroupConfigurationPlatform& platform)
        : authority_(authority), rosters_(rosters), catalog_(catalog), joins_(&joins), crypto_(crypto),
          platform_(platform) {}

    [[nodiscard]] bool available() const noexcept override;
    [[nodiscard]] GroupConfigurationResult execute(
        const DeviceNameContext&, const GroupConfigurationCommand&, std::uint64_t admitted_ms) noexcept override;
    [[nodiscard]] std::optional<identity::roster::LocationRule> verified_location_rule(
        const ConfigurationLocationScope& scope) noexcept;
    // D-291: whether this board may still share its location with `group`.
    // gone: it holds no slot for it, left it, was removed or distrusted it, or
    // the rule is Off; unknown while its storage cannot be read.
    [[nodiscard]] LocationAudienceState location_audience(std::uint64_t group) noexcept;

    // The live pending join on this boot, if any and not expired. The radio
    // handshake (next increment) starts only from this.
    [[nodiscard]] const GroupPendingJoin* pending_join(std::uint64_t now_ms) const noexcept;
    // Admin-side invites issued on this boot, for the handshake responder.
    [[nodiscard]] identity::roster::qr::LocalInvites issued_invites() const noexcept { return issued_.view(); }

    // F8 QR join, admin board, roster N+1 (step 2d-2). App task only, outside
    // any phone command. Each acts only on this board's own active group that
    // the descriptor names, at exactly the roster version and digest the
    // invite was issued for.
    // The current signed roster of that group.
    [[nodiscard]] bool qr_join_roster(const identity::roster::qr::Descriptor&,
                                      identity::roster::Roster& out) noexcept;
    // Adds the joiner as roster N+1 under `alias` (empty: "Member N"), signed by this board,
    // commits it and reads it back. `out` receives
    // the exact signed bytes. ok, refused, stale (the roster moved on),
    // unavailable (no signer) or uncertain (storage).
    [[nodiscard]] GroupConfigurationStatus add_qr_join_member(const identity::roster::qr::Descriptor&,
        const identity::roster::PublicKey& joiner, std::string_view alias,
        std::uint8_t* out, std::size_t capacity, std::size_t& size) noexcept;
    // Ends the spent invite once its join is retired, so the next Invite can
    // name roster N+1 (the invite ID is consumed in the QR receipts anyway).
    bool revoke_qr_join_invite(const identity::roster::qr::Descriptor&) noexcept;
    // True when that group's durable roster is exactly these signed bytes.
    [[nodiscard]] bool qr_join_successor_readback(const identity::roster::qr::Descriptor&,
                                                  const std::uint8_t* bytes, std::size_t size) noexcept;
    // The default roster name of a new member: "Member N", with the lowest
    // N from 2 that no current member uses.
    [[nodiscard]] static bool qr_join_member_alias(const identity::roster::Roster&,
                                                   std::array<char, identity::roster::kMaximumAliasBytes>& out,
                                                   std::size_t& size) noexcept;
    // I-158: the joiner's own public name when it is a usable alias that no
    // current member uses (cut to a whole character within the limit);
    // otherwise the default "Member N".
    [[nodiscard]] static bool qr_join_member_alias(const identity::roster::Roster&, std::string_view preferred,
                                                   std::array<char, identity::roster::kMaximumAliasBytes>& out,
                                                   std::size_t& size) noexcept;

#if OPENTRAIL_GROUPS_NEARBY
    // Groups nearby and request to join (docs/security/GROUPS_NEARBY_V1.md).
    // App task only.
    struct NearbyGroup {
        identity::roster::LocationRule rule{identity::roster::LocationRule::off};
        GroupConfigurationLabel name{};
        std::uint8_t members{0};
        [[nodiscard]] bool has_room() const { return members < identity::roster::kMaximumMembers; }
    };
    enum class NearbyGroupState : std::uint8_t {
        active,       // this board administers it; `out` is filled
        not_ours,     // not held here, another board's, ended or distrusted
        unavailable,  // storage or identity not readable now
    };
    [[nodiscard]] NearbyGroupState nearby_group(std::uint64_t group, NearbyGroup& out) noexcept;
    // The name under which `joiner` is listed in that group now (a device that
    // lost the group and asks again keeps its place and name, D-338).
    [[nodiscard]] bool nearby_member_name(std::uint64_t group, const identity::roster::qr::ApprovedJoiner& joiner,
                                          GroupConfigurationLabel& out) noexcept;
    // Approve: signs an invite for that one device, which joins under `name`.
    // Takes back an unused QR invite of the group. ok, busy (a join runs or an
    // approved invite waits, in any group), full, not_found (not this board's
    // active group), invalid (the name is not usable or another member has it)
    // or unavailable (storage or identity).
    [[nodiscard]] discovery::ApproveStatus approve_joiner(std::uint64_t group,
        const identity::roster::qr::ApprovedJoiner& joiner, std::string_view name,
        identity::roster::qr::DescriptorBytes& out) noexcept;
    // A join this board accepted waits to start or runs.
    [[nodiscard]] bool pending_join_now() noexcept { return pending_join(now()) != nullptr; }
    // Joiner: that join has ended, whatever its result. Its invite is used up,
    // so nothing waits for it any more.
    void join_ended(const identity::roster::qr::Nonce& invite_id) noexcept;
    // Takes back the group's approved invite unless its join has started.
    void withdraw_approved(std::uint64_t group) noexcept;
    // Joiner: the invite of an approved request. The same checks as Join, but
    // of route 2 only and without a phone session: the person asked for it.
    [[nodiscard]] GroupConfigurationStatus join_approved(const identity::roster::qr::DescriptorBytes& wire) noexcept;
    // The roster name of the device that joins with this invite: the approved
    // name for an approved invite, else as qr_join_member_alias.
    [[nodiscard]] bool join_member_alias(const identity::roster::qr::Descriptor&, const identity::roster::Roster&,
                                         std::string_view sent,
                                         std::array<char, identity::roster::kMaximumAliasBytes>& out,
                                         std::size_t& size) const noexcept;
#endif

    // F8 member messages, app task only, outside any phone command.
    // The signed roster this board holds for `group`, decoded, with its
    // digest; `owned` is true when this board is its admin. An active roster,
    // or (I-158, D-231) a "group ended" one, which sets `ended`: the admin
    // still delivers it to the members, and nothing else goes.
    [[nodiscard]] bool messaging_roster(std::uint64_t group, identity::roster::Roster& out,
                                        identity::roster::Digest& digest, bool& owned, bool& ended) noexcept;
    // True when this board holds a roster slot for `group` that it administers.
    [[nodiscard]] bool messaging_owns_group(std::uint64_t group) noexcept;
    // I-424: every group this board holds a roster slot for, in any state
    // (active, left, distrusted, ended). False when the slots cannot be read.
    [[nodiscard]] bool messaging_held_groups(std::array<std::uint64_t, kConfigurationGroupSlots>& out,
                                             std::size_t& count) noexcept;
    // D-337 (I-425), admin board: a member's signed leave arrived (checked by
    // the messenger). Signs and stores roster N+1 without `member`, read back,
    // and tells the platform (roster_stored). True once stored, or when the
    // member is no longer listed.
    [[nodiscard]] bool messaging_remove_member(std::uint64_t group, const identity::roster::PublicKey& member) noexcept;
    // Bench 2026-12-21: why the last messaging_remove_member() did what it did,
    // for the board's log.
    enum class RemoveStep : std::uint8_t {
        removed, not_listed, no_signer, not_admin, not_active, bad_roster, no_successor, not_signed, not_stored,
        not_read_back,
    };
    [[nodiscard]] RemoveStep last_remove_step() const noexcept { return last_remove_; }
    // Admin board: the exact signed bytes of its current roster of `group`
    // (active or, I-158, ended).
    [[nodiscard]] std::size_t messaging_signed_roster(std::uint64_t group, std::uint8_t* out,
                                                      std::size_t capacity) noexcept;
    // Member board: a complete roster received over the pair with `admin`.
    // It is checked in memory first (admin signature, this board listed,
    // version 2 or later); only then is a member slot made for the group,
    // and the durable owner checks it again against what it holds. True when
    // the durable roster is now exactly these bytes (accepted or duplicate).
    // I-158: for a group this board already holds, the admin's later roster
    // may also end the group or remove this board; both are kept.
    [[nodiscard]] bool offer_member_roster(std::uint64_t group, const identity::roster::PublicKey& admin,
                                           const std::uint8_t* bytes, std::size_t size) noexcept;

private:
    RemoveStep last_remove_{RemoveStep::removed};
    using Slot = identity::roster::DurableRosterSlot;
    // Opens the shared pair index and reads every slot for this board.
    // `commission` creates a missing index when no slot is in use.
    [[nodiscard]] bool open_slots(const identity::roster::PublicKey& local, bool commission) noexcept;
    [[nodiscard]] const Slot* slot_for(std::uint64_t group) const noexcept;
    using Slots = std::array<Slot, kConfigurationGroupSlots>;

    [[nodiscard]] bool current(const DeviceNameContext&, std::uint64_t admitted_ms) const noexcept;
    [[nodiscard]] bool inspect(const identity::roster::PublicKey&, Slots&);
    [[nodiscard]] identity::roster::DurableRosterError load_snapshot(
        const Slot&, identity::roster::DurableRosterSnapshot&);
    [[nodiscard]] GroupConfigurationResult create(const DeviceNameContext&, std::uint64_t admitted_ms,
        const GroupConfigurationCommand&, const identity::roster::RosterSigner&, const Slots&, bool commission);
    [[nodiscard]] GroupConfigurationResult read(const GroupConfigurationCommand&, const Slots&);
    [[nodiscard]] GroupConfigurationResult leave_group(const DeviceNameContext& context, std::uint64_t admitted_ms,
                                                       const GroupConfigurationCommand& request,
                                                       const identity::roster::RosterSigner& signer, const Slots& slots);
    [[nodiscard]] GroupConfigurationResult stop_trust(
        const DeviceNameContext&, std::uint64_t admitted_ms, const GroupConfigurationCommand&, const Slots&);
    [[nodiscard]] GroupConfigurationResult forget_group(
        const DeviceNameContext&, std::uint64_t admitted_ms, const GroupConfigurationCommand&, const Slots&);
    // I-199: frees pair index places no roster record names any more (a Forget
    // cut after its erase). False when the index could not be read or saved.
    [[nodiscard]] bool release_unheld(const Slots&) noexcept;
    // I-199: ok when the message records can serve the board's live groups and
    // `target`; records_full, unavailable (stores not readable) or uncertain.
    [[nodiscard]] GroupConfigurationStatus records_room(const Slots&, const identity::roster::GroupName& target,
                                                        const identity::roster::Fingerprint& local) noexcept;
    [[nodiscard]] GroupConfigurationResult end_group(
        const DeviceNameContext&, std::uint64_t admitted_ms, const GroupConfigurationCommand&,
        const identity::roster::RosterSigner&, const Slots&);
    [[nodiscard]] GroupConfigurationResult invite(const DeviceNameContext&, std::uint64_t admitted_ms,
        const GroupConfigurationCommand&, const identity::roster::RosterSigner&, const Slots&);
    [[nodiscard]] GroupConfigurationResult read_invite(const GroupConfigurationCommand&);
    [[nodiscard]] GroupConfigurationResult join(const DeviceNameContext&, std::uint64_t admitted_ms,
        const GroupConfigurationCommand&, const identity::roster::RosterSigner&, const Slots&);
    // The checks and the single-use claim that every accepted invite passes,
    // then the pending join. `context` is the phone session that pasted it.
    [[nodiscard]] GroupConfigurationResult accept_invite(const DeviceNameContext* context, std::uint64_t admitted_ms,
        const identity::roster::qr::DescriptorBytes& wire, identity::roster::qr::Route route,
        GroupConfigurationResult result, const identity::roster::RosterSigner&, const Slots&);
    [[nodiscard]] GroupConfigurationResult accept_member(const DeviceNameContext&, std::uint64_t admitted_ms,
        const GroupConfigurationCommand&, const identity::roster::RosterSigner&, const Slots&);
    [[nodiscard]] GroupConfigurationResult stored(GroupConfigurationResult result) noexcept;
    [[nodiscard]] std::uint64_t now() noexcept { return authority_.current().now_ms; }
    [[nodiscard]] identity::roster::DurableRosterError open_qr_group(const identity::roster::qr::Descriptor&,
        identity::roster::DurableRosterSnapshot&);

    // One Join upload at a time, bound to the attachment that started it.
    struct JoinUpload {
        DeviceNameContext context{};
        std::uint16_t received{0}, total{0};
        identity::roster::qr::DescriptorBytes wire{};
    };

    DeviceNameAuthoritySource& authority_;
    persistence::PersistentKvBackend& rosters_;
    persistence::PersistentKvBackend& catalog_;
    persistence::PersistentKvBackend* joins_{nullptr};
    const identity::roster::RosterCrypto& crypto_;
    GroupConfigurationPlatform& platform_;
    // Fixed scratch on the serialized app owner, outside the main-task stack.
    Slots slots_{};
    identity::roster::Roster candidate_{};
    // F8 member messages: an offered roster is checked here before any slot.
    identity::roster::RosterState trial_{};
    // I-158: roster N+1 and its signed bytes, kept off the app task stack (I-149).
    identity::roster::Roster successor_{};
    std::array<std::uint8_t, identity::roster::kMaximumRosterBytes> successor_bytes_{};
    std::optional<persistence::GroupPairIndex> index_;
    std::optional<identity::roster::DurableGroupRoster> roster_;
    std::array<std::uint8_t, identity::roster::kMaximumRosterBytes> roster_bytes_{};
    // Boot-scoped by design: a restart revokes every outstanding invite and
    // any pending join (the claim itself stays durable).
    identity::roster::qr::IssuedInvites issued_{};
    JoinUpload upload_{};
    std::optional<GroupPendingJoin> pending_;
#if OPENTRAIL_GROUPS_NEARBY
    // The names approved with the latest approved invites. One approval runs at
    // a time; the earlier ones are for a join that is still being settled.
    struct ApprovedName {
        identity::roster::qr::Nonce invite_id{};
        std::array<char, identity::roster::kMaximumAliasBytes> name{};
        std::size_t size{0};
    };
    std::array<ApprovedName, 4> approved_names_{};
    std::size_t next_approved_name_{0};
    [[nodiscard]] const ApprovedName* approved_name(const identity::roster::qr::Nonce& invite_id) const noexcept {
        for (const auto& kept : approved_names_) if (kept.size != 0 && kept.invite_id == invite_id) return &kept;
        return nullptr;
    }
#endif
};

} // namespace opentrail::companion
