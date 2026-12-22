#pragma once

#include <cstdint>

#include "opentrail/companion_authorization_persistence.hpp"
#include "production_storage_policy.hpp"

namespace opentrail::target::heltec_v4_bench {

enum class CompanionAuthorizationStorageProbeError : std::uint8_t {
    none = 0,
    nvs_encryption_not_configured,
    protected_nvs_partition_missing,
    nvs_hmac_key_protection_not_configured,
    nvs_hmac_key_id_not_selected,
    nvs_hmac_key_purpose_mismatch,
    nvs_hmac_key_not_read_protected,
    nvs_hmac_key_unusable,
};

struct CompanionAuthorizationStorageProbeConfiguration {
    bool nvs_encryption_configured{false};
    bool nvs_hmac_key_protection_configured{false};
    int nvs_hmac_key_id{-1};
};

struct CompanionAuthorizationStorageProbeSnapshot {
    CompanionAuthorizationStorageProbeError error{
        CompanionAuthorizationStorageProbeError::
            nvs_encryption_not_configured};
    bool protected_nvs_partition_present{false};
    bool nvs_hmac_key_id_selected{false};
    bool nvs_hmac_key_purpose_verified{false};
    bool nvs_hmac_key_read_protected{false};
    bool nvs_hmac_key_operational{false};

    [[nodiscard]] constexpr bool accepted() const {
        return error == CompanionAuthorizationStorageProbeError::none;
    }
};

// Read-only target seam. Implementations may inspect only coarse partition and
// key-admission facts. They must not initialize or open NVS, expose key output,
// program eFuses, or mutate persistent state.
class CompanionAuthorizationStorageReadOnlyProbePort {
public:
    virtual ~CompanionAuthorizationStorageReadOnlyProbePort() = default;

    [[nodiscard]] virtual bool protected_nvs_partition_present() = 0;
    [[nodiscard]] virtual bool hmac_key_has_expected_purpose(
        std::uint8_t key_id) = 0;
    [[nodiscard]] virtual bool hmac_key_is_read_protected(
        std::uint8_t key_id) = 0;
    [[nodiscard]] virtual bool hmac_key_is_operational(
        std::uint8_t key_id) = 0;
};

[[nodiscard]] CompanionAuthorizationStorageProbeSnapshot
probe_companion_authorization_storage(
    const CompanionAuthorizationStorageProbeConfiguration& configuration,
    CompanionAuthorizationStorageReadOnlyProbePort& port);

// Runtime probe for the pinned target configuration. It performs no NVS
// initialization/open/write and no eFuse programming.
[[nodiscard]] CompanionAuthorizationStorageProbeSnapshot
companion_authorization_storage_probe();

[[nodiscard]] opentrail::companion::
    CompanionAuthorizationTargetSecurityEvidence
companion_authorization_storage_security_evidence();

[[nodiscard]] opentrail::companion::
    CompanionAuthorizationTargetSecurityEvidence
companion_authorization_storage_security_evidence(
    const CompanionAuthorizationStorageProbeConfiguration& configuration,
    CompanionAuthorizationStorageReadOnlyProbePort& port);

[[nodiscard]] opentrail::companion::
    CompanionAuthorizationTargetAdmissionError
companion_authorization_storage_preflight();

// The preflight result the ordinary storage runs with. The OAP0 protected
// authorization store is not implemented, so admission stops at its first
// missing piece: NVS encryption in every bench build, and (A11 step 2) the
// protected store's own verification in a V1 production build, whose
// ordinary storage runs under NVS encryption.
inline constexpr opentrail::companion::CompanionAuthorizationTargetAdmissionError
    kOrdinaryStorageAdmission =
        kNvsEncrypted
            ? opentrail::companion::CompanionAuthorizationTargetAdmissionError::protected_nvs_not_verified
            : opentrail::companion::CompanionAuthorizationTargetAdmissionError::nvs_encryption_not_configured;

// Deterministic in-memory reboot check plus exact closed-target preflight. It
// starts no controller, service, advertiser, NVS backend, or peripheral.
[[nodiscard]] bool run_companion_authorization_storage_self_check();

// A11 step 2: the boot self-check for this build's ordinary storage. A bench
// build runs the full check above (its first gate is NVS encryption off). A
// V1 production build, whose ordinary storage runs under NVS encryption,
// checks that the closed-target preflight stops exactly where expected. The
// in-memory reboot part of the full check is component logic, identical in
// every build; bench builds and the host tests run it.
[[nodiscard]] inline bool run_ordinary_storage_self_check() {
    if constexpr (kNvsEncrypted) {
        return companion_authorization_storage_preflight() == kOrdinaryStorageAdmission;
    } else {
        return run_companion_authorization_storage_self_check();
    }
}

}  // namespace opentrail::target::heltec_v4_bench
