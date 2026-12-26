#pragma once

namespace opentrail::targets::heltec_v4_bench {

// Which of this board's groups people nearby can find (Discoverable for
// groups, docs/security/GROUPS_NEARBY_V1.md), in default NVS, one fixed blob
// of up to four group IDs. Only a build with OPENTRAIL_GROUPS_NEARBY writes
// it; every build erases the namespace at factory reset, so none stays behind
// after a change of image.
inline constexpr char kGroupNearbyNvsNamespace[] = "ot_grpnear_v1";
inline constexpr char kGroupNearbyNvsKey[] = "record_v1";
// The devices the admin removed, one record per group ("removed_0" to
// "removed_3"), in the same namespace. Not in ot_state: a build that does not
// know a namespace there refuses the whole partition.
inline constexpr char kGroupNearbyRemovedNvsKey[] = "removed_";
// Entries left for the contact list and the other records there. With less,
// a removal is remembered only until the next restart.
inline constexpr unsigned kGroupNearbyFreeEntries = 40;

}  // namespace opentrail::targets::heltec_v4_bench
