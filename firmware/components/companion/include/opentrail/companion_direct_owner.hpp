#pragma once

#include <cstdint>

#include "opentrail/companion_configuration_dispatcher.hpp"
#include "opentrail/direct_discovery_port.hpp"
#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/direct_traffic_port.hpp"
#include "opentrail/phone_approval_authority.hpp"

namespace opentrail::companion {

// The board's live Bluetooth link for the protected app. 0xffff when none.
class DirectLinkPort {
public:
    virtual ~DirectLinkPort() = default;
    [[nodiscard]] virtual std::uint16_t connection_handle() noexcept = 0;
};

// F9/A6: the protected app's OTDC commands on the board. Serialized app-task
// owner. It binds each command to the live attachment and admission time, then
// asks the DirectConversationOwner, which alone decides consent and storage.
// A binding the app names must be exactly the one the authenticated attempt
// reviewed. Text goes through the board radio route (DirectTrafficPort); with
// none, send and the polls answer unavailable. D-271: the approval operations
// read and answer the board's approval slots for this phone owner; with no
// PhoneApprovalAuthority they answer unavailable. D-271 checkpoint 2: the
// people-nearby operations go to the DirectDiscoveryPort (unavailable without).
class ConfigurationDirectOwner final : public ConfigurationDirectBackend {
public:
    ConfigurationDirectOwner(DeviceNameAuthoritySource& authority, DirectConversationOwner& owner,
                             DirectLinkPort& link, DirectTrafficPort* traffic = nullptr,
                             PhoneApprovalAuthority* approvals = nullptr, DirectDiscoveryPort* discovery = nullptr)
        : authority_(authority), owner_(owner), link_(link), traffic_(traffic), approvals_(approvals),
          discovery_(discovery) {}
    ConfigurationDirectOwner(const ConfigurationDirectOwner&) = delete;
    ConfigurationDirectOwner& operator=(const ConfigurationDirectOwner&) = delete;

    [[nodiscard]] bool available() const noexcept override { return true; }
    void app_features(std::uint64_t features) noexcept override { app_features_ = features; }
    [[nodiscard]] DirectConfigurationResult execute(
        const DeviceNameContext&, const DirectConfigurationCommand&, std::uint64_t admitted_ms) noexcept override;

private:
    [[nodiscard]] DirectConfigurationResult run(const DeviceNameAuthority&, const DirectConfigurationCommand&);
    DirectResult reviewed_exactly(const DeviceNameAuthority&, const DirectConfigurationBinding&);
    [[nodiscard]] DirectConfigurationResult approval(const DeviceNameAuthority&, const DirectConfigurationCommand&);

    DeviceNameAuthoritySource& authority_;
    DirectConversationOwner& owner_;
    DirectLinkPort& link_;
    DirectTrafficPort* traffic_;
    PhoneApprovalAuthority* approvals_;
    DirectDiscoveryPort* discovery_;
    [[nodiscard]] bool app_has(Feature feature) const { return (app_features_ & feature_bit(feature)) != 0; }
    std::uint64_t app_features_{0};
    std::uint64_t delivery_{0};
    std::uint32_t exchange_{0};
};

}  // namespace opentrail::companion
