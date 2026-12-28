#include "companion_group_runtime.hpp"

#include "esp_log.h"
#include "esp_timer.h"
#include "group_leave_storage.hpp"
#include "nvs.h"
#include "opentrail/configuration_store.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

#include "companion_nimble_runtime.hpp"
#include "first_enrollment_identity.hpp"
#include "heltec_enrollment_identity_owner.hpp"
#include "heltec_group_roster_identity.hpp"
#include "opentrail/companion_group_owner.hpp"
#include "opentrail/remembered_roster_crypto.hpp"
#if OPENTRAIL_RADIO_RUNTIME
#include "board_messaging_runtime.hpp"
#include "board_direct_runtime.hpp"
#include "board_pairing_runtime.hpp"
#if OPENTRAIL_GROUPS_NEARBY
#include "board_group_nearby_runtime.hpp"
#endif
#include "opentrail/companion_location_owner.hpp"
#endif
#include "companion_public_profile_storage.hpp"
#if OPENTRAIL_GATEWAY
#include "opentrail/gateway_group_port.hpp"
#endif
#include "opentrail/group_qr_pair_keys.hpp"
#include "pairing_nvs_storage.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {

// ---- D-337 review (#549): the member board's waiting leave, kept in NVS ----
// 'O' 'T' 'L' 'V', format 1, flags (bit 0: a Stop Trust left the group's pair
// keys for the leave, D-340), group u64, version u32, CRC-32 over the rest.
constexpr std::size_t kLeaveRecordBytes = 4 + 1 + 1 + 8 + 4 + 4;
struct KeptLeave {
    std::uint64_t group{0};
    std::uint32_t version{0};
    bool keys_held{false};
};

void put_le(std::uint8_t* out, std::uint64_t value, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) out[i] = static_cast<std::uint8_t>(value >> (8 * i));
}
std::uint64_t get_le(const std::uint8_t* in, std::size_t n) {
    std::uint64_t value = 0;
    for (std::size_t i = n; i > 0; --i) value = (value << 8) | in[i - 1];
    return value;
}

// #549 review: absent, kept, or not readable now (read again later).
enum class LeaveLoad : std::uint8_t { absent, kept, unavailable };
LeaveLoad load_leave_state(KeptLeave& out);

bool load_leave(KeptLeave& out) { return load_leave_state(out) == LeaveLoad::kept; }

LeaveLoad load_leave_state(KeptLeave& out) {
    out = {};
    nvs_handle_t handle = 0;
    const auto opened =
        nvs_open(::opentrail::targets::heltec_v4_bench::kGroupLeaveNvsNamespace, NVS_READONLY, &handle);
    if (opened == ESP_ERR_NVS_NOT_FOUND) return LeaveLoad::absent;
    if (opened != ESP_OK) return LeaveLoad::unavailable;
    std::array<std::uint8_t, kLeaveRecordBytes> record{};
    std::size_t size = record.size();
    const auto read = nvs_get_blob(handle, ::opentrail::targets::heltec_v4_bench::kGroupLeaveNvsKey, record.data(),
                                   &size);
    nvs_close(handle);
    if (read == ESP_ERR_NVS_NOT_FOUND) return LeaveLoad::absent;
    if (read != ESP_OK && read != ESP_ERR_NVS_INVALID_LENGTH) return LeaveLoad::unavailable;
    // A record of another shape is not one this board kept: none.
    if (read != ESP_OK || size != record.size() || record[0] != 'O' || record[1] != 'T' || record[2] != 'L' ||
        record[3] != 'V' || record[4] != 1 || (record[5] & ~1U) != 0 ||
        get_le(record.data() + 18, 4) != persistence::configuration_crc32({record.data(), 18}))
        return LeaveLoad::absent;
    out.keys_held = (record[5] & 1U) != 0;
    out.group = get_le(record.data() + 6, 8);
    out.version = static_cast<std::uint32_t>(get_le(record.data() + 14, 4));
    return out.group != 0 && out.version != 0 ? LeaveLoad::kept : LeaveLoad::absent;
}

bool save_leave(const KeptLeave& leave) {
    std::array<std::uint8_t, kLeaveRecordBytes> record{'O', 'T', 'L', 'V', 1};
    record[5] = leave.keys_held ? 1 : 0;
    put_le(record.data() + 6, leave.group, 8);
    put_le(record.data() + 14, leave.version, 4);
    put_le(record.data() + 18, persistence::configuration_crc32({record.data(), 18}), 4);
    nvs_handle_t handle = 0;
    if (nvs_open(::opentrail::targets::heltec_v4_bench::kGroupLeaveNvsNamespace, NVS_READWRITE, &handle) != ESP_OK)
        return false;
    const auto written = nvs_set_blob(handle, ::opentrail::targets::heltec_v4_bench::kGroupLeaveNvsKey,
                                      record.data(), record.size());
    const auto committed = written == ESP_OK ? nvs_commit(handle) : written;
    nvs_close(handle);
    return committed == ESP_OK;
}

bool erase_leave() {
    nvs_handle_t handle = 0;
    const auto opened =
        nvs_open(::opentrail::targets::heltec_v4_bench::kGroupLeaveNvsNamespace, NVS_READWRITE, &handle);
    if (opened == ESP_ERR_NVS_NOT_FOUND) return true;
    if (opened != ESP_OK) return false;
    const auto erased = nvs_erase_key(handle, ::opentrail::targets::heltec_v4_bench::kGroupLeaveNvsKey);
    const auto committed = erased == ESP_OK || erased == ESP_ERR_NVS_NOT_FOUND ? nvs_commit(handle) : erased;
    nvs_close(handle);
    return committed == ESP_OK;
}
// F8 step 2e: the QR join runtime's latest step (app task only).
companion::GroupJoinProgress g_join_progress{};
GroupMessageHandler g_message_handler = nullptr;
void* g_message_context = nullptr;
MemberAcceptedHandler g_accepted_handler = nullptr;
void* g_accepted_context = nullptr;
#if OPENTRAIL_GATEWAY
void (*g_gateway_roster_handler)() = nullptr;
#if OPENTRAIL_SERVER_DIRECT
bool (*g_gateway_forget_check)(std::uint64_t group) = nullptr;
#endif
gateway::ServerAuthority* g_server_authority = nullptr;
companion::ConfigurationGroupBackend* g_logged_backend = nullptr;
#endif
std::uint64_t g_qr_join_running = 0;  // #579 review: app task only
#if OPENTRAIL_GROUPS_NEARBY
bool g_any_join_running = false;
#endif
LeaveHandler g_leave_handler = nullptr;
void* g_leave_context = nullptr;
JoinCompletedHandler g_join_completed_handler = nullptr;
void* g_join_completed_context = nullptr;
RemovalTakenHandler g_removal_taken_handler = nullptr;
void* g_removal_taken_context = nullptr;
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

    // I-515: a new board gets its identity here, when its owner's phone asks
    // about groups; before that, groups and joins were "unavailable" until the
    // first board pairing. Never from prepare(), which background reads use.
    void ensure_identity() noexcept {
#if OPENTRAIL_RADIO_RUNTIME
        const bool held = (inputs_.pairing && inputs_.pairing->owns_enrollment_identity()) ||
                          (inputs_.messaging && inputs_.messaging->owns_enrollment_identity()) ||
                          ::opentrail::target::heltec_v4_bench::direct_identity_holder() != nullptr;
#else
        constexpr bool held = false;
#endif
        if (!rosters.ready()) return;  // keeps ot_state mounted for the check of its records
        namespace boards = ::opentrail::targets::heltec_v4_bench;
        const auto result = boards::ensure_owned_enrollment_identity(inputs_.entropy, held);
        if (result != boards::FirstIdentity::kept)
            ESP_LOGI("group_cmd", "board identity: %s", boards::first_identity_name(result));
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
#if OPENTRAIL_RADIO_RUNTIME
        if (inputs_.pairing && inputs_.pairing->owns_enrollment_identity()) return nullptr;
#endif
        auto& signer = invite_signer_.emplace(
            HeltecInviteSigner::Source{&inputs_, read_key, sign_descriptor}, descriptor);
        return signer.ready() ? &signer : nullptr;
    }

    const identity::roster::RosterSigner* successor_signer(const identity::roster::Roster& previous,
                                                           const identity::roster::Roster& next) noexcept override {
#if OPENTRAIL_RADIO_RUNTIME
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
#if OPENTRAIL_RADIO_RUNTIME
        if (inputs_.pairing && inputs_.pairing->owns_enrollment_identity()) return false;
        if (inputs_.messaging && inputs_.messaging->owns_enrollment_identity())
            return inputs_.messaging->sign_qr_join_frame(bytes, size, out);
        // F9: a live direct chat holds it; sign with that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder())
            return direct->sign_qr_join_frame(bytes, size, out);
#endif
        return ::opentrail::targets::heltec_v4_bench::sign_retained_qr_join_frame(bytes, size, out);
    }

    bool qr_join_running(std::uint64_t group) noexcept override {
        return group != 0 && g_qr_join_running == group;
    }

#if OPENTRAIL_GROUPS_NEARBY
    bool any_join_running() noexcept override { return g_any_join_running; }
#endif

    bool request_leave(std::uint64_t group) noexcept override {
        return g_leave_handler != nullptr && g_leave_handler(g_leave_context, group);
    }

    void member_accepted(std::uint64_t group) noexcept override {
        if (g_accepted_handler) g_accepted_handler(g_accepted_context, group);
    }

    void roster_stored(std::uint64_t group) noexcept override {
        if (g_accepted_handler) g_accepted_handler(g_accepted_context, group);
#if OPENTRAIL_GROUPS_NEARBY
        group_nearby_groups_changed();
#endif
#if OPENTRAIL_GATEWAY
        if (g_gateway_roster_handler) g_gateway_roster_handler();
#endif
#if OPENTRAIL_RADIO_RUNTIME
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
        // D-340: a leave still waiting for this group keeps the pair keys it
        // goes over; they go once the admin acknowledges it (group_leave_done).
        KeptLeave leave{};
        if (load_leave(leave) && leave.group == group) {
            leave.keys_held = true;
            return save_leave(leave);
        }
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
#if OPENTRAIL_RADIO_RUNTIME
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
#if OPENTRAIL_RADIO_RUNTIME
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
#if OPENTRAIL_RADIO_RUNTIME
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
#if OPENTRAIL_RADIO_RUNTIME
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
    static HeltecGroupRosterCrypto checks;
    static identity::roster::RememberedRosterCrypto crypto{checks};  // I-550
#if OPENTRAIL_GATEWAY
    // The owner sees the phone's authority, or the server's while the app task
    // runs one of its commands.
    static gateway::ServerAuthority server{authority};
    g_server_authority = &server;
    static companion::ConfigurationGroupOwner owner{
        server, platform.rosters, platform.catalog, platform.joins, crypto, platform};
#else
    static companion::ConfigurationGroupOwner owner{
        authority, platform.rosters, platform.catalog, platform.joins, crypto, platform};
#endif
    g_started_owner = &owner;
    return owner;
}

#if OPENTRAIL_RADIO_RUNTIME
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
    void prepare_for_phone(const companion::DeviceNameContext& phone) noexcept override {
        // Only for the phone that owns this board, and only once that is saved:
        // an identity on a board without an owner stops its next start.
        if (phone.owner_generation == 0 || phone.owner_generation != companion_owner_generation() ||
            companion_app_factory_reset_blocks_protected_access() || g_platform == nullptr) return;
        g_platform->ensure_identity();
    }
    companion::GroupConfigurationResult execute(const companion::DeviceNameContext& context,
                                                const companion::GroupConfigurationCommand& command,
                                                std::uint64_t admitted_ms) noexcept override {
        const auto started_us = esp_timer_get_time();
#if OPENTRAIL_GATEWAY && OPENTRAIL_SERVER_DIRECT
        // Its members' private texts still have to reach the server.
        const bool may = command.operation != companion::GroupConfigurationOperation::forget_group ||
                         g_gateway_forget_check == nullptr || g_gateway_forget_check(command.scope.group_id);
        const auto result = may ? owner_.execute(context, command, admitted_ms)
                                : companion::GroupConfigurationResult{command.operation,
                                                                      companion::GroupConfigurationStatus::refused};
#else
        const auto result = owner_.execute(context, command, admitted_ms);
#endif
        // I-550: a phone command holds the main loop, and with it the radio.
        if (const auto took_ms = (esp_timer_get_time() - started_us) / 1000; took_ms >= 200)
            ESP_LOGI("group_cmd", "slow op=%u ms=%lu", static_cast<unsigned>(command.operation),
                     static_cast<unsigned long>(took_ms));
        using Op = companion::GroupConfigurationOperation;
        switch (command.operation) {
        case Op::create: case Op::stop_trust: case Op::invite: case Op::join: case Op::end_group:
        case Op::accept_member: case Op::forget_group: case Op::leave_group:
            ESP_LOGI("group_cmd", "op=%u status=%u group=%08lx", static_cast<unsigned>(command.operation),
                     static_cast<unsigned>(result.status),
                     static_cast<unsigned long>(command.scope.group_id & 0xffffffffU));
#if OPENTRAIL_GROUPS_NEARBY
            group_nearby_groups_changed();
#endif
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
#if OPENTRAIL_GATEWAY
    g_logged_backend = &logged;
#endif
    return logged;
}

#if OPENTRAIL_GATEWAY
GatewayGroups companion_gateway_groups() { return {g_logged_backend, g_started_owner, g_server_authority}; }
void register_gateway_roster_handler(void (*handler)()) { g_gateway_roster_handler = handler; }
#if OPENTRAIL_SERVER_DIRECT
void register_gateway_forget_check(bool (*check)(std::uint64_t group)) { g_gateway_forget_check = check; }
#endif
#endif

companion::ConfigurationGroupOwner* companion_group_owner_started() { return g_started_owner; }

void publish_group_join_progress(const companion::GroupJoinProgress& progress) { g_join_progress = progress; }

persistence::GroupQrPairKeys* companion_group_pair_keys() { return g_platform ? g_platform->pair_keys() : nullptr; }

// I-314: the same wipe as Stop Trust and Clear (a leave still waiting keeps
// the keys it goes over, D-340).
bool companion_group_wipe_pair_keys(std::uint64_t group) {
    return g_platform != nullptr && g_platform->wipe_group_pair_keys(group);
}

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

bool group_leave_keep(std::uint64_t group, std::uint32_t version) {
    if (group == 0 || version == 0) return false;
    KeptLeave leave{};
    leave.group = group;
    leave.version = version;
    return save_leave(leave);
}

int group_leave_kept(std::uint64_t& group, std::uint32_t& version) {
    KeptLeave leave{};
    const auto loaded = load_leave_state(leave);
    if (loaded != LeaveLoad::kept) return loaded == LeaveLoad::absent ? 0 : -1;
    group = leave.group;
    version = leave.version;
    return 1;
}

void group_qr_join_running(std::uint64_t group) { g_qr_join_running = group; }
#if OPENTRAIL_GROUPS_NEARBY
std::uint64_t group_admin_join_running() { return g_qr_join_running; }
void group_any_join_running(bool running) { g_any_join_running = running; }
bool group_any_join_running() { return g_any_join_running; }
#endif

void group_leave_done(std::uint64_t group) {
    KeptLeave leave{};
    if (!load_leave(leave) || leave.group != group) return;
    if (leave.keys_held) {
        auto* keys = companion_group_pair_keys();
        if (keys == nullptr || keys->wipe_group(group) != persistence::GroupQrPairKeyError::none) {
            companion_group_pair_keys_reopen();
            return;  // the record stays: the keys go on the next acknowledgement or restart
        }
    }
    (void)erase_leave();
}

void group_leave_dropped(std::uint64_t group) {
    KeptLeave leave{};
    if (load_leave(leave) && leave.group == group) (void)erase_leave();
}

void group_join_completed(std::uint64_t group) {
    group_leave_dropped(group);
    if (g_join_completed_handler) g_join_completed_handler(g_join_completed_context, group);
}

void register_join_completed_handler(JoinCompletedHandler handler, void* context) {
    g_join_completed_context = context;
    g_join_completed_handler = handler;
}

bool group_removal_taken(std::uint64_t group, const identity::roster::PublicKey& member) {
    return g_removal_taken_handler != nullptr && g_removal_taken_handler(g_removal_taken_context, group, member);
}

void register_removal_taken_handler(RemovalTakenHandler handler, void* context) {
    g_removal_taken_context = context;
    g_removal_taken_handler = handler;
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

#if OPENTRAIL_RADIO_RUNTIME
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
