#pragma once
#include "opentrail/companion_configuration_codec.hpp"
#include "opentrail/companion_compatibility.hpp"
#include "opentrail/companion_device_name_owner.hpp"
#include "opentrail/companion_group_configuration.hpp"
// Not defined: off. This file must not need the identity component.
#if OPENTRAIL_GROUPS_NEARBY
#include "opentrail/companion_group_nearby_configuration.hpp"
#endif
#if OPENTRAIL_SERVER_DIRECT
#include "opentrail/companion_server_direct_configuration.hpp"
#endif
#include "opentrail/companion_direct_configuration.hpp"
#include "opentrail/companion_location_codec.hpp"
#include "opentrail/companion_region_owner.hpp"
#include "opentrail/companion_public_profile_owner.hpp"
#include "opentrail/oled_time_admission.hpp"

namespace opentrail::companion {
class ConfigurationBaseHandler {
public:
    virtual ~ConfigurationBaseHandler() = default;
    // Application-owner context only. Must use the existing semantic/coordinator
    // authority checks; true means a complete validated corresponding response.
    [[nodiscard]] virtual bool execute(const DeviceNameContext&, const ConfigurationFrame& request,
        ConfigurationFrame& response) = 0;
    // Optional, app-task-owned source. Success returns one canonical OTDP record
    // with its cache age stamped using the request's monotonic clock.
    virtual bool read_device_parameters(std::uint64_t,
        std::array<std::uint8_t, kConfigurationParametersRecordBytes>&) { return false; }
};
enum class ConfigurationDispatchCode { accepted, responded, replayed, busy, rejected,
    unauthorized, stale, conflict, no_result, no_pending, contained, output_too_small };
// Optional evaluation backend. All calls run on the serialized application
// owner, outside GATT locks. Construction performs no SDK or storage I/O.
class ConfigurationConfirmationBackend {
public:
    virtual ~ConfigurationConfirmationBackend() = default;
    [[nodiscard]] virtual bool execute(const DeviceNameContext&, const ConfigurationFrame&,
        ConfigurationFrame&) = 0;
    virtual void observe() = 0;
    [[nodiscard]] virtual bool close() = 0;
};
// All calls run on the application owner. The backend must independently bind the
// live attachment and original admission time at mutation, and confirm the durable write before returning ok.
// Stop Trust requires an exact current roster and must retire the group's live pairs.
class ConfigurationGroupBackend {
public:
    virtual ~ConfigurationGroupBackend() = default;
    [[nodiscard]] virtual bool available() const noexcept = 0;
    // I-515: the owner's phone asked whether this board can manage groups and
    // available() said no. The one place where the backend may make what a new
    // board still lacks (its identity); available() is asked again afterwards.
    // Never called for a server command, a poll or any other group command.
    virtual void prepare_for_phone(const DeviceNameContext&) noexcept {}
    [[nodiscard]] virtual GroupConfigurationResult execute(
        const DeviceNameContext&, const GroupConfigurationCommand&, std::uint64_t admitted_ms) noexcept = 0;
};
// Runs on the same externally serialized app owner as configuration.
class ConfigurationLocationBackend {
public:
    virtual ~ConfigurationLocationBackend() = default;
    [[nodiscard]] virtual ConfigurationLocationResult execute(
        const DeviceNameContext&, const ConfigurationLocationCommand&, std::uint64_t admitted_ms) noexcept = 0;
    virtual void observe(const DeviceNameContext* ready_context, std::uint64_t now_ms) noexcept = 0;
};
// Conversations outside a group (F9/A6). Runs on the same serialized app owner.
// The backend binds the live attachment and admission time itself, answers only
// the exact operation (and slot for reads), and confirms durable writes before ok.
class ConfigurationDirectBackend {
public:
    virtual ~ConfigurationDirectBackend() = default;
    [[nodiscard]] virtual bool available() const noexcept = 0;
    [[nodiscard]] virtual DirectConfigurationResult execute(
        const DeviceNameContext&, const DirectConfigurationCommand&, std::uint64_t admitted_ms) noexcept = 0;
    // I-538: the feature bits the app of this session named (0: none yet),
    // told before every execute, so an older app never reads what it lacks.
    virtual void app_features(std::uint64_t) noexcept {}
};
struct ConfigurationDispatchResult {
    ConfigurationDispatchCode code{ConfigurationDispatchCode::rejected};
    std::size_t bytes{0};
    std::array<std::uint8_t,kConfigurationRecordBytes> record{};
};

// One externally serialized application owner. submit copies bytes without I/O;
// execute runs storage only on the application task, never the GATT callback.
// Caller reserves one complete indication/queue result before submit and prevents
// concurrent/reentrant calls for the entire execution. No asynchronous driver is
// provided. The source must prove encrypted/authenticated/app-authorized normal
// session and selected0.2 profile: CONNECTED here is NOT a raw BLE connection.
// A successful validated base snapshot establishes this dispatcher's Ready gate.
class ConfigurationDispatcher final {
public:
    ConfigurationDispatcher(DeviceNameAuthoritySource&, DeviceNamePersistence&, ConfigurationBaseHandler&,
        RegionPersistence* region = nullptr, std::uint8_t selected_minor = 2,
        ConfigurationConfirmationBackend* confirmation = nullptr, PublicProfilePersistence* public_profile = nullptr,
        ConfigurationGroupBackend* group = nullptr, ConfigurationLocationBackend* location = nullptr,
        ConfigurationDirectBackend* direct = nullptr);
    ConfigurationDispatcher(const ConfigurationDispatcher&) = delete;
    ConfigurationDispatcher& operator=(const ConfigurationDispatcher&) = delete;
    [[nodiscard]] ConfigurationDispatchResult submit(const DeviceNameContext&, const std::uint8_t*,
        std::size_t, std::size_t response_capacity, std::optional<std::uint64_t> admitted_ms = std::nullopt);
    [[nodiscard]] ConfigurationDispatchResult execute();
    void observe();
    [[nodiscard]] time::OledClockReading clock();
    [[nodiscard]] DeviceNamePayload confirmed_name() const { return confirmed_name_; }
    // I-407: the last public profile command (Discoverable and the name
    // people nearby see), for the bench log: what the phone asked and what
    // came back. No name bytes. `count` grows with each such command.
    struct PublicProfileTrace {
        std::uint32_t count{0};
        DeviceNameKind request{DeviceNameKind::read};
        bool request_visible{false};
        std::uint64_t request_revision{0};
        bool answered{false};  // false: no answer (authority lost, or the owner gave none)
        DeviceNameKind result{DeviceNameKind::read};
        DeviceNameReason reason{DeviceNameReason::none};
        bool result_visible{false};
        std::uint64_t result_revision{0};
    };
    [[nodiscard]] PublicProfileTrace public_profile_trace() const { return profile_trace_; }
    // D-353: the feature bits this board advertises (Protocol Info and the
    // compatibility answer) and the oldest app step it serves. Set once by the
    // target before the first session.
    void set_compatibility(std::uint64_t features, std::uint16_t oldest_app_step = kOldestAppStep) {
        device_features_ = features;
        if (oldest_app_step != 0) oldest_app_step_ = oldest_app_step;
    }
#if OPENTRAIL_GROUPS_NEARBY
    // Group operations 20 to 28 (groups nearby). Set once by the target before
    // the first session; without it they answer unavailable.
    void set_group_nearby(ConfigurationGroupNearbyBackend& backend) { group_nearby_ = &backend; }
#endif
#if OPENTRAIL_SERVER_DIRECT
    // Group operations 29 to 33 (private texts with a server), in the same way.
    void set_server_direct(ConfigurationServerDirectBackend& backend) { server_direct_ = &backend; }
#endif
    // D-353: the app's compatibility for the current session, if it said it.
    [[nodiscard]] bool app_compatibility(CompatibilityRequest& out) const {
        if (!app_known_ || !(app_context_ == authority_.context)) return false;
        out = app_;
        return true;
    }
    [[nodiscard]] ConfigurationRegionPayload confirmed_region() const {
        return region_owner_ ? region_owner_->confirmed() : ConfigurationRegionPayload{0x81};
    }
    [[nodiscard]] bool ready() const { return ready_; }
    [[nodiscard]] bool lifecycle(const DeviceNameContext&, DeviceNameLifecycle);
private:
    class NameSource final : public DeviceNameAuthoritySource {
    public:
        explicit NameSource(ConfigurationDispatcher& owner) : owner_(owner) {}
        DeviceNameAuthority current() noexcept override;
    private: ConfigurationDispatcher& owner_;
    };
    class TimeSource final : public time::OledTimeAuthoritySource {
    public:
        explicit TimeSource(ConfigurationDispatcher& owner) : owner_(owner) {}
        time::OledTimeAuthority current() noexcept override;
    private: ConfigurationDispatcher& owner_;
    };
    [[nodiscard]] bool refresh();
    [[nodiscard]] ConfigurationDispatchResult finish(const ConfigurationFrame*);
    [[nodiscard]] ConfigurationDispatchResult execute_parameters(
        const ConfigurationFrame&, ConfigurationFrame&);
    DeviceNameAuthoritySource& source_;
    ConfigurationBaseHandler& base_;
    ConfigurationConfirmationBackend* confirmation_;
    ConfigurationGroupBackend* group_;
    ConfigurationLocationBackend* location_;
    ConfigurationDirectBackend* direct_;
#if OPENTRAIL_GROUPS_NEARBY
    ConfigurationGroupNearbyBackend* group_nearby_{nullptr};
#endif
#if OPENTRAIL_SERVER_DIRECT
    ConfigurationServerDirectBackend* server_direct_{nullptr};
#endif
    NameSource name_source_;
    TimeSource time_source_;
    DeviceNameOwner name_owner_;
    std::optional<RegionOwner> region_owner_;
    std::optional<PublicProfileOwner> public_profile_owner_;
    std::uint8_t selected_minor_{2};
    time::OledTimeAdmissionOwner time_owner_;
    DeviceNameAuthority authority_{};
    bool observed_{false}, contained_{false}, ready_{false}, pending_{false};
    bool holding_time_{false}, terminal_{false};
    std::uint64_t challenge_{0}, issued_ms_{0};
    std::uint64_t request_admitted_ms_{0};
    DeviceNameContext sequence_context_{}, request_context_{};
    DeviceNameContext blocked_context_{};
    enum class Block { none, session, owner };
    Block block_{Block::none};
    std::uint32_t last_exchange_{0};
    std::size_t request_bytes_{0};
    bool location_exchange_{false};
    std::array<std::uint8_t,kConfigurationRecordBytes> request_{};
    ConfigurationDispatchResult cached_{};
    DeviceNamePayload confirmed_name_{};
    PublicProfileTrace profile_trace_{};
    std::array<std::uint8_t, kConfigurationParametersRecordBytes> parameters_record_{};
    std::uint32_t parameters_exchange_{0};
    std::uint64_t parameters_admitted_ms_{0};
    // D-353: the app's step and features, per session (context).
    std::uint64_t device_features_{0};
    std::uint16_t oldest_app_step_{kOldestAppStep};
    CompatibilityRequest app_{};
    DeviceNameContext app_context_{};
    bool app_known_{false};
    [[nodiscard]] bool app_in_window() const;
    [[nodiscard]] bool held_text_read(const ConfigurationFrame&) const;
    [[nodiscard]] ConfigurationDispatchResult compatibility_answer(const ConfigurationFrame&, ConfigurationFrame&,
                                                                   CompatibilityStatus);
};
} // namespace opentrail::companion
