#pragma once

namespace opentrail::companion {
class ConfigurationLocationSharingStorage;
}  // namespace opentrail::companion

namespace opentrail::targets::heltec_v4_bench {

// D-291 item 1: the person's location sharing choices (chat and group scope
// IDs, no positions) in default NVS, one fixed blob. Factory reset erases the
// namespace with the other user namespaces, in every build (a Link Test image
// may have written it).
inline constexpr char kCompanionLocationSharingNvsNamespace[] = "ot_locshare_v1";
inline constexpr char kCompanionLocationSharingNvsKey[] = "record_v1";

// Link Test only. Application task only. Every operation uses a fresh handle.
companion::ConfigurationLocationSharingStorage& companion_location_sharing_storage() noexcept;

}  // namespace opentrail::targets::heltec_v4_bench
