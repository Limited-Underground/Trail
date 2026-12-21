#pragma once

namespace opentrail::targets::heltec_v4_bench {

// D-337 review (#549): a member board's waiting group leave (the group, the
// roster version it signs, and whether a Stop Trust left the admin pair's keys
// for it, D-340) in default NVS, one fixed blob. Factory reset erases the
// namespace with the other user namespaces.
inline constexpr char kGroupLeaveNvsNamespace[] = "ot_grpleave_v1";
inline constexpr char kGroupLeaveNvsKey[] = "record_v1";

}  // namespace opentrail::targets::heltec_v4_bench
