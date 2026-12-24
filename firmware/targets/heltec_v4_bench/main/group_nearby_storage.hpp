#pragma once

namespace opentrail::targets::heltec_v4_bench {

// Which of this board's groups people nearby can find (Discoverable for
// groups, docs/security/GROUPS_NEARBY_V1.md), in default NVS, one fixed blob
// of up to four group IDs. Only a build with OPENTRAIL_GROUPS_NEARBY writes
// it; every build erases the namespace at factory reset, so none stays behind
// after a change of image.
inline constexpr char kGroupNearbyNvsNamespace[] = "ot_grpnear_v1";
inline constexpr char kGroupNearbyNvsKey[] = "record_v1";

}  // namespace opentrail::targets::heltec_v4_bench
