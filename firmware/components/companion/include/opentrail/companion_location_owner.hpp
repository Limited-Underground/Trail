#pragma once

#include <array>
#include <optional>

#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/v1_location_sharing.hpp"
#include "opentrail/v1_location_stays_on.hpp"

namespace opentrail::companion {

// The board supplies the rule only for the exact verified active scope. The
// app provides a scope reference, never the roster rule or direct authority.
class ConfigurationLocationAudienceSource {
public:
    virtual ~ConfigurationLocationAudienceSource() = default;
    [[nodiscard]] virtual std::optional<location::v1::GroupRule> verified_rule(
        const ConfigurationLocationScope& scope) noexcept = 0;
    // D-291: gone for a chat that is no longer accepted (End, Block, erased),
    // and for a group this board left, was removed from, or whose rule is Off.
    [[nodiscard]] virtual LocationAudienceState direct_audience(std::uint64_t scope_id) noexcept {
        (void)scope_id;
        return LocationAudienceState::unknown;
    }
    [[nodiscard]] virtual LocationAudienceState group_audience(std::uint64_t group_id) noexcept {
        (void)group_id;
        return LocationAudienceState::unknown;
    }
};

// D-291 item 1: the sharing choices kept across restarts (one fixed record,
// location::v1::kSharingRecordBytes, no coordinates).
class ConfigurationLocationSharingStorage {
public:
    // failed: the store could not be read now (tried again later);
    // corrupt: a record is there but it is not one this board wrote.
    enum class Load : std::uint8_t { absent, present, failed, corrupt };
    virtual ~ConfigurationLocationSharingStorage() = default;
    [[nodiscard]] virtual Load load(std::uint8_t* out, std::size_t size) noexcept = 0;
    [[nodiscard]] virtual bool save(const std::uint8_t* bytes, std::size_t size) noexcept = 0;
    // Removes the record (every choice off after a restart). Used when an off
    // cannot be written, so it can never come back by itself.
    [[nodiscard]] virtual bool clear() noexcept { return false; }
};

// Request location (D-288, D-291 item 3): the chat radio's side, named by a
// chat's location scope ID.
enum class LocationRequestResult : std::uint8_t { sent, not_sharing, too_soon, unavailable };
class ConfigurationLocationRequests {
public:
    virtual ~ConfigurationLocationRequests() = default;
    // Queues a request to the other device of that chat, or says why not.
    [[nodiscard]] virtual LocationRequestResult request_location(std::uint64_t scope_id, std::uint64_t now_ms) = 0;
    // kConfigurationLocationPeerShares and kConfigurationLocationRequestOut.
    [[nodiscard]] virtual std::uint8_t peer_flags(std::uint64_t scope_id, std::uint64_t now_ms) = 0;
};

// Serialized app-task owner. Lease, fixes and positions use bounded RAM and
// never go to the catalog, event log or retained inbox. Only the person's
// sharing choices (scope IDs) are stored.
class ConfigurationLocationOwner final : public ConfigurationLocationBackend {
public:
    // A gone chat or group is looked for, and a failed write tried again, at
    // most this often (the group check reads the roster store; sending to a
    // group this board left already stops at once on the roster checks).
    // I-418 (bench 2026-12-19): each look reads the group's roster for every
    // kept group choice (about 230 ms of a pass every 10 s on the bench). A
    // stored roster (group_roster_changed) and an ended chat look at once, so
    // this period is a safety net and the retry of a failed write. Bench
    // 2026-12-20: about 210 ms a minute at 60 s: 10 minutes now.
    static constexpr std::uint64_t kMaintainMs = 600000;

    struct Diagnostics {
        std::uint32_t loads{0}, load_failures{0}, writes{0}, write_failures{0}, pruned{0}, cleared{0};
        std::uint32_t carried{0};  // I-413: choices that went on with a chat started again
    };

    ConfigurationLocationOwner(DeviceNameAuthoritySource& authority,
                               ConfigurationLocationAudienceSource& audiences)
        : authority_(authority), audiences_(audiences) {}

    // Stays on (D-286 to D-288). Without storage the choices last until restart.
    void bind_sharing(ConfigurationLocationSharingStorage* storage, location::v1::BoardFixSource* board) noexcept {
        storage_ = storage;
        board_ = board;
    }
    // Request location for chats; without it a request is unavailable.
    void bind_requests(ConfigurationLocationRequests* requests) noexcept { requests_ = requests; }

    [[nodiscard]] ConfigurationLocationResult execute(
        const DeviceNameContext& context, const ConfigurationLocationCommand& command,
        std::uint64_t admitted_ms) noexcept override;
    void observe(const DeviceNameContext* ready_context, std::uint64_t now_ms) noexcept override;
    // App task, every loop pass: reads the stored choices (again after a
    // failed read), drops a choice whose chat or group is gone (D-291 item 2:
    // a group's rule set to Off) and retries an unfinished write.
    void maintain(std::uint64_t now_ms) noexcept;
    // A roster of this group was stored (its rule may now be Off): the next
    // maintain looks at once.
    void group_roster_changed(std::uint64_t group_id) noexcept {
        if (group_id != 0) look_now_ = true;
    }

    // I-212 and D-286: what this board shares with `group_id` now. Today's app
    // lease gives a frame naming the roster it consented under; a kept choice
    // gives a frame with roster_version 0 (the messenger names its roster).
    [[nodiscard]] location::v1::Share group_share(std::uint64_t group_id, std::uint64_t now_ms) noexcept;
    // Requirement 7 and D-286: the same for one direct conversation, named by
    // its location scope ID. A lease needs its exact traffic generation; a kept
    // choice holds across new keys.
    [[nodiscard]] location::v1::Share direct_share(std::uint64_t scope_id, std::uint64_t generation,
                                                   std::uint64_t now_ms) noexcept;
    // End or Block: the chat's phone lease goes at once; its kept choice is
    // left as it is (D-335, D-346) and lapses with the chat at the next upkeep.
    void conversation_ended(std::uint64_t scope_id) noexcept;
    // I-413 (D-286): a chat started again with the same device: a choice on
    // for the old chat is on for the new one (saved), before the old one's End.
    void conversation_replaced(std::uint64_t from_scope_id, std::uint64_t to_scope_id) noexcept;
    // The freshest own fix: the board's GNSS first, then a phone fix.
    [[nodiscard]] std::optional<location::v1::OwnFix> own_fix(std::uint64_t now_ms) noexcept;
    [[nodiscard]] bool shares(location::v1::ScopeKind kind, std::uint64_t id) noexcept {
        return known() && choices_.on(kind, id);
    }
    [[nodiscard]] const Diagnostics& diagnostics() const { return diagnostics_; }

private:
    struct Entry {
        ConfigurationLocationScope scope{};
        location::v1::Audience audience{};
        location::v1::SharingLease sharing;
        std::uint64_t wire_lease{};
        // A stopped or expired lease cannot admit the same phone sample as fresh.
        std::uint64_t newest_sample{};
    };
    // The phone's latest fix for kept choices (no lease). Its sample numbers
    // rise within one Bluetooth attachment.
    struct PhoneFix {
        bool held{false};
        location::v1::Coordinates position{};
        std::uint32_t age_ms{};
        std::uint64_t admitted_ms{};
        std::uint64_t sample{};
        std::uint64_t attachment{};
    };

    static constexpr std::size_t kDirectSlots = 8;

    [[nodiscard]] Entry* entry_for(const ConfigurationLocationScope& scope, bool allow_new);
    [[nodiscard]] ConfigurationLocationResult execute_stays_on(const DeviceNameContext& context,
                                                               const ConfigurationLocationCommand& command,
                                                               std::uint64_t admitted_ms) noexcept;
    [[nodiscard]] std::uint8_t flags(const ConfigurationLocationScope& scope, std::uint64_t now_ms) noexcept;
    // Any off: the kept choice ends here. False when it could not be made
    // durable yet (retried; the phone is told unavailable and sends it again).
    bool turn_off(ConfigurationLocationKind kind, std::uint64_t id) noexcept;
    // Reads the stored choices once; true once known. Never writes over a
    // record it has not read.
    bool try_load() noexcept;
    // The choices are known (read, or no storage); no storage access.
    [[nodiscard]] bool known() noexcept {
        if (!loaded_ && storage_ == nullptr) (void)try_load();
        return loaded_;
    }
    [[nodiscard]] bool save() noexcept;
    void clear_attachment();

    DeviceNameAuthoritySource& authority_;
    ConfigurationLocationAudienceSource& audiences_;
    ConfigurationLocationSharingStorage* storage_{nullptr};
    location::v1::BoardFixSource* board_{nullptr};
    ConfigurationLocationRequests* requests_{nullptr};
    std::array<Entry, kConfigurationGroupSlots> groups_{};
    std::array<Entry, kDirectSlots> directs_{};
    std::optional<DeviceNameContext> attachment_;
    std::uint64_t last_now_ms_{};
    std::uint64_t next_lease_{};
    location::v1::SharingChoices choices_{};
    // Offs asked for before the stored choices could be read: applied on read.
    std::array<location::v1::SharingEntry, location::v1::kSharingEntries> pending_off_{};
    bool pending_overflow_{false};
    bool look_now_{false};
    PhoneFix phone_{};
    Diagnostics diagnostics_{};
    std::uint64_t next_maintain_ms_{0};
    bool loaded_{false};
    bool dirty_{false};
};

}  // namespace opentrail::companion
