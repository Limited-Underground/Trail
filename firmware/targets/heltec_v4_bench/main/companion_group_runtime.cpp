#include "companion_group_runtime.hpp"

#include "esp_log.h"

#include <algorithm>
#include <optional>
#include <string_view>

#include "heltec_enrollment_identity_owner.hpp"
#include "heltec_group_roster_identity.hpp"
#include "opentrail/companion_group_owner.hpp"
#if OPENTRAIL_LORA_LINK_TEST
#include "board_messaging_runtime.hpp"
#include "board_direct_runtime.hpp"
#include "board_pairing_runtime.hpp"
#include "opentrail/companion_location_owner.hpp"
#endif
#include "companion_public_profile_storage.hpp"
#include "opentrail/group_qr_pair_keys.hpp"
#include "pairing_nvs_storage.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
// F8 step 2e: the QR join runtime's latest step (app task only).
companion::GroupJoinProgress g_join_progress{};
GroupMessageHandler g_message_handler = nullptr;
void* g_message_context = nullptr;
MemberAcceptedHandler g_accepted_handler = nullptr;
void* g_accepted_context = nullptr;
LeaveHandler g_leave_handler = nullptr;
void* g_leave_context = nullptr;
GroupRecordsRoomHandler g_room_handler = nullptr;
void* g_room_context = nullptr;
GroupForgetRecordsHandler g_forget_records_handler = nullptr;
void* g_forget_records_context = nullptr;

class BoardGroupPlatform final : public companion::GroupConfigurationPlatform {
public:
    explicit BoardGroupPlatform(CompanionGroupInputs inputs) : inputs_(inputs) {}

    const identity::roster::RosterSigner* prepare() noexcept override {
        auto& signer = signer_.emplace(HeltecGroupRosterSigner::Source{&inputs_, read_key, sign_roster});
        return signer.ready() && rosters.ready() && catalog.ready() && joins.ready() ? &signer : nullptr;
    }

    bool random_invite_id(identity::roster::qr::Nonce& out) noexcept override {
        identity::roster::qr::Nonce bytes{};
        const auto filled = inputs_.entropy.fill(bytes.data(), bytes.size());
        if (!filled.ok() || filled.bytes_written != bytes.size()) return false;
        out = bytes;
        return true;
    }

    const identity::roster::RosterSigner* invite_signer(
        const identity::roster::qr::Descriptor& descriptor) noexcept override {
#if OPENTRAIL_LORA_LINK_TEST
        if (inputs_.pairing && inputs_.pairing->owns_enrollment_identity()) return nullptr;
#endif
        auto& signer = invite_signer_.emplace(
            HeltecInviteSigner::Source{&inputs_, read_key, sign_descriptor}, descriptor);
        return signer.ready() ? &signer : nullptr;
    }

    const identity::roster::RosterSigner* successor_signer(const identity::roster::Roster& previous,
                                                           const identity::roster::Roster& next) noexcept override {
#if OPENTRAIL_LORA_LINK_TEST
        if (inputs_.pairing && inputs_.pairing->owns_enrollment_identity()) return nullptr;
#else
        // A new member's roster N+1 comes only from the QR radio join (Link
        // Test, D-170 b). Ending a group (I-158) is a local signature.
        if (!identity::roster::ended(next)) return nullptr;
#endif
        auto& signer = successor_signer_.emplace(
            HeltecSuccessorSigner::Source{&inputs_, read_key, sign_successor}, previous, next);
        return signer.ready() ? &signer : nullptr;
    }

    companion::GroupJoinProgress join_progress() noexcept override { return g_join_progress; }

    companion::GroupConfigurationResult group_messages(const companion::GroupConfigurationCommand& command) noexcept
        override {
        if (g_message_handler == nullptr) return {command.operation, companion::GroupConfigurationStatus::unavailable};
        return g_message_handler(g_message_context, command);
    }

    bool local_key(identity::roster::PublicKey& out) noexcept { return read_key(&inputs_, out); }

    // I-159: the board identity signs an introduced-pair start or binding
    // (only that exact input; the identity owner checks it), through
    // whichever owner holds the identity.
    bool sign_pair(const std::uint8_t* bytes, std::size_t size, identity::roster::Signature& out) noexcept {
#if OPENTRAIL_LORA_LINK_TEST
        if (inputs_.pairing && inputs_.pairing->owns_enrollment_identity()) return false;
        if (inputs_.messaging && inputs_.messaging->owns_enrollment_identity())
            return inputs_.messaging->sign_qr_join_frame(bytes, size, out);
        // F9: a live direct chat holds it; sign with that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder())
            return direct->sign_qr_join_frame(bytes, size, out);
#endif
        return ::opentrail::targets::heltec_v4_bench::sign_retained_qr_join_frame(bytes, size, out);
    }

    bool request_leave(std::uint64_t group) noexcept override {
        return g_leave_handler != nullptr && g_leave_handler(g_leave_context, group);
    }

    void member_accepted(std::uint64_t group) noexcept override {
        if (g_accepted_handler) g_accepted_handler(g_accepted_context, group);
    }

    void roster_stored(std::uint64_t group) noexcept override {
        if (g_accepted_handler) g_accepted_handler(g_accepted_context, group);
#if OPENTRAIL_LORA_LINK_TEST
        // D-291 item 2: this roster may set the rule Off; the location owner
        // looks on its next pass (not from inside the group owner's call).
        if (auto* location = companion_location_owner_started()) location->group_roster_changed(group);
#endif
    }

    bool local_alias(std::array<char, identity::roster::kMaximumAliasBytes>& out,
                     std::size_t& size) noexcept override {
        return board_public_alias(out, size);
    }

    companion::GroupRecordsRoom group_records_room(const identity::roster::GroupName* groups, std::size_t count,
                                                   const identity::roster::Fingerprint& local) noexcept override {
        return g_room_handler == nullptr ? companion::GroupRecordsRoom::room
                                         : g_room_handler(g_room_context, groups, count, local);
    }

    bool forget_group_records(const identity::roster::GroupName& group, const identity::roster::Fingerprint& local,
                              bool numbers) noexcept override {
        return g_forget_records_handler == nullptr ||
               g_forget_records_handler(g_forget_records_context, group, local, numbers);
    }

    bool wipe_group_pair_keys(std::uint64_t group) noexcept override {
        auto* keys = pair_keys();
        return keys && keys->wipe_group(group) == persistence::GroupQrPairKeyError::none;
    }

    // D-179: the one owner of the pair key records, opened on first use.
    persistence::GroupQrPairKeys* pair_keys() noexcept {
        if (keys_ && keys_ready_) return &*keys_;
        identity::roster::PublicKey local{};
        if (!pair_key_storage.ready() || !read_key(&inputs_, local)) return nullptr;
        auto& keys = keys_.emplace(pair_key_storage, local);
        using Error = persistence::GroupQrPairKeyError;
        const auto opened = keys.reopen();
        keys_ready_ = opened == Error::none || opened == Error::missing;
        return keys_ready_ ? &keys : nullptr;
    }
    // After a failed write the store drops its cache; reopen before the next use.
    void pair_keys_reopen() noexcept { keys_ready_ = false; }

    bool random_group_id(std::uint64_t& out) noexcept override {
        std::array<std::uint8_t, sizeof(std::uint64_t)> bytes{};
        const auto filled = inputs_.entropy.fill(bytes.data(), bytes.size());
        if (!filled.ok() || filled.bytes_written != bytes.size()) return false;
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < bytes.size(); ++i)
            value |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
        out = value;
        return true;
    }

    GroupNvsStorage rosters{GroupNvsStorage::Store::roster};
    GroupNvsStorage catalog{GroupNvsStorage::Store::catalog};
    GroupNvsStorage joins{GroupNvsStorage::Store::join};
    GroupNvsStorage pair_key_storage{GroupNvsStorage::Store::qr_pair_keys};

private:
    static bool sign_descriptor(void* context, const identity::roster::qr::Descriptor& descriptor,
        identity::roster::Signature& signature) {
#if OPENTRAIL_LORA_LINK_TEST
        // First pairing holds the identity alone. The messaging runtime signs
        // the same exact descriptor with its live copy (I-101).
        const auto& inputs = *static_cast<const CompanionGroupInputs*>(context);
        if (inputs.pairing && inputs.pairing->owns_enrollment_identity()) return false;
        if (inputs.messaging && inputs.messaging->owns_enrollment_identity())
            return inputs.messaging->sign_invite_descriptor(descriptor, signature);
        // F9: a live direct chat holds it; sign with that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->sign_invite_descriptor(descriptor, signature);
#else
        (void)context;
#endif
        return ::opentrail::targets::heltec_v4_bench::sign_retained_invite_descriptor(descriptor, signature);
    }

    static bool sign_successor(void* context, const identity::roster::Roster& previous,
                               const identity::roster::Roster& next, identity::roster::Signature& signature) {
#if OPENTRAIL_LORA_LINK_TEST
        const auto& inputs = *static_cast<const CompanionGroupInputs*>(context);
        if (inputs.pairing && inputs.pairing->owns_enrollment_identity()) return false;
        if (inputs.messaging && inputs.messaging->owns_enrollment_identity())
            return inputs.messaging->sign_successor_group_roster(previous, next, signature);
        // F9: a live direct chat holds it; sign with that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->sign_successor_group_roster(previous, next, signature);
#else
        (void)context;
#endif
        return ::opentrail::targets::heltec_v4_bench::sign_retained_successor_group_roster(previous, next, signature);
    }

    static bool read_key(void* context, identity::roster::PublicKey& key) {
#if OPENTRAIL_LORA_LINK_TEST
        const auto& inputs = *static_cast<const CompanionGroupInputs*>(context);
        if (inputs.pairing && inputs.pairing->owns_enrollment_identity()) return false;
        if (inputs.messaging && inputs.messaging->owns_enrollment_identity())
            return inputs.messaging->read_group_roster_key(key);
        // F9: a live direct chat holds it; sign with that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->read_group_roster_key(key);
#else
        (void)context;
#endif
        return ::opentrail::targets::heltec_v4_bench::read_retained_group_roster_key(key);
    }

    static bool sign_roster(void* context, const identity::roster::Roster& roster,
        identity::roster::Signature& signature) {
#if OPENTRAIL_LORA_LINK_TEST
        const auto& inputs = *static_cast<const CompanionGroupInputs*>(context);
        if (inputs.pairing && inputs.pairing->owns_enrollment_identity()) return false;
        if (inputs.messaging && inputs.messaging->owns_enrollment_identity())
            return inputs.messaging->sign_initial_group_roster(roster, signature);
        // F9: a live direct chat holds it; sign with that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->sign_initial_group_roster(roster, signature);
#else
        (void)context;
#endif
        return ::opentrail::targets::heltec_v4_bench::sign_retained_initial_group_roster(roster, signature);
    }

    CompanionGroupInputs inputs_;
    std::optional<HeltecGroupRosterSigner> signer_;
    std::optional<HeltecInviteSigner> invite_signer_;
    std::optional<HeltecSuccessorSigner> successor_signer_;
    std::optional<persistence::GroupQrPairKeys> keys_;
    bool keys_ready_{false};
};

companion::ConfigurationGroupOwner* g_started_owner = nullptr;
BoardGroupPlatform* g_platform = nullptr;

companion::ConfigurationGroupOwner& group_owner(companion::DeviceNameAuthoritySource& authority) {
    static BoardGroupPlatform platform{companion_group_inputs()};
    g_platform = &platform;
    static HeltecGroupRosterCrypto crypto;
    static companion::ConfigurationGroupOwner owner{
        authority, platform.rosters, platform.catalog, platform.joins, crypto, platform};
    g_started_owner = &owner;
    return owner;
}

#if OPENTRAIL_LORA_LINK_TEST
companion::ConfigurationLocationOwner* g_location_owner = nullptr;

class BoardLocationAudiences final : public companion::ConfigurationLocationAudienceSource {
public:
    explicit BoardLocationAudiences(companion::ConfigurationGroupOwner& groups) : groups_(groups) {}

    std::optional<identity::roster::LocationRule> verified_rule(
        const companion::ConfigurationLocationScope& scope) noexcept override {
        // Requirement 7: a direct scope is verified only for an accepted
        // conversation with that location scope ID at its current traffic
        // generation. A direct conversation has no roster rule: off.
        if (scope.kind == companion::ConfigurationLocationKind::direct) {
            if (!direct_location_audience(scope.id, scope.generation)) return std::nullopt;
            return identity::roster::LocationRule::off;
        }
        return groups_.verified_location_rule(scope);
    }
    // D-291: a kept sharing choice ends with its chat or group (or the rule Off).
    companion::LocationAudienceState direct_audience(std::uint64_t scope_id) noexcept override {
        return direct_location_scope_state(scope_id);
    }
    companion::LocationAudienceState group_audience(std::uint64_t group_id) noexcept override {
        return groups_.location_audience(group_id);
    }

private:
    companion::ConfigurationGroupOwner& groups_;
};
#endif

}  // namespace

// D-337 (I-425): each phone command that changes groups (not the reads and
// polls) is logged with its outcome, so a bench log shows Stop Trust, Leave,
// End and the others.
class LoggedGroupBackend final : public companion::ConfigurationGroupBackend {
public:
    explicit LoggedGroupBackend(companion::ConfigurationGroupOwner& owner) : owner_(owner) {}
    bool available() const noexcept override { return owner_.available(); }
    companion::GroupConfigurationResult execute(const companion::DeviceNameContext& context,
                                                const companion::GroupConfigurationCommand& command,
                                                std::uint64_t admitted_ms) noexcept override {
        const auto result = owner_.execute(context, command, admitted_ms);
        using Op = companion::GroupConfigurationOperation;
        switch (command.operation) {
        case Op::create: case Op::stop_trust: case Op::invite: case Op::join: case Op::end_group:
        case Op::accept_member: case Op::forget_group: case Op::leave_group:
            ESP_LOGI("group_cmd", "op=%u status=%u group=%08lx", static_cast<unsigned>(command.operation),
                     static_cast<unsigned>(result.status),
                     static_cast<unsigned long>(command.scope.group_id & 0xffffffffU));
            break;
        default:
            break;
        }
        return result;
    }

private:
    companion::ConfigurationGroupOwner& owner_;
};

companion::ConfigurationGroupBackend& companion_group_backend(
    companion::DeviceNameAuthoritySource& authority) {
    static LoggedGroupBackend logged{group_owner(authority)};
    return logged;
}

companion::ConfigurationGroupOwner* companion_group_owner_started() { return g_started_owner; }

void publish_group_join_progress(const companion::GroupJoinProgress& progress) { g_join_progress = progress; }

persistence::GroupQrPairKeys* companion_group_pair_keys() { return g_platform ? g_platform->pair_keys() : nullptr; }

void companion_group_pair_keys_reopen() {
    if (g_platform) g_platform->pair_keys_reopen();
}

bool companion_group_local_key(identity::roster::PublicKey& out) {
    return g_platform != nullptr && g_platform->local_key(out);
}

void register_group_message_handler(GroupMessageHandler handler, void* context) {
    g_message_context = context;
    g_message_handler = handler;
}

void register_group_records_room_handler(GroupRecordsRoomHandler handler, void* context) {
    g_room_context = context;
    g_room_handler = handler;
}

void register_group_forget_records_handler(GroupForgetRecordsHandler handler, void* context) {
    g_forget_records_context = context;
    g_forget_records_handler = handler;
}

void register_leave_handler(LeaveHandler handler, void* context) {
    g_leave_context = context;
    g_leave_handler = handler;
}

void register_member_accepted_handler(MemberAcceptedHandler handler, void* context) {
    g_accepted_context = context;
    g_accepted_handler = handler;
}

bool companion_group_sign_pair(const std::uint8_t* bytes, std::size_t size, identity::roster::Signature& out) {
    return g_platform != nullptr && g_platform->sign_pair(bytes, size, out);
}

persistence::PersistentKvBackend* companion_group_roster_storage() {
    return g_platform != nullptr && g_platform->rosters.ready() ? &g_platform->rosters : nullptr;
}

persistence::PersistentKvBackend* companion_group_catalog_storage() {
    return g_platform != nullptr && g_platform->catalog.ready() ? &g_platform->catalog : nullptr;
}

#if OPENTRAIL_LORA_LINK_TEST
companion::ConfigurationLocationBackend& companion_location_backend(
    companion::DeviceNameAuthoritySource& authority) {
    static BoardLocationAudiences audiences{group_owner(authority)};
    static companion::ConfigurationLocationOwner owner{authority, audiences};
    g_location_owner = &owner;
    return owner;
}

companion::ConfigurationLocationOwner* companion_location_owner_started() { return g_location_owner; }
#endif

bool board_public_alias(std::array<char, identity::roster::kMaximumAliasBytes>& out, std::size_t& size) {
    size = 0;
    const auto loaded = targets::heltec_v4_bench::companion_public_profile_storage().load();
    if (loaded.status != companion::PublicProfileLoadStatus::present || loaded.value.name_bytes == 0 ||
        loaded.value.name_bytes > loaded.value.name.size()) return false;
    const std::string_view name{reinterpret_cast<const char*>(loaded.value.name.data()), loaded.value.name_bytes};
    const auto length = identity::roster::alias_prefix(name);
    if (length == 0) return false;
    std::copy_n(name.begin(), length, out.begin());
    size = length;
    return true;
}

}  // namespace opentrail::target::heltec_v4_bench
