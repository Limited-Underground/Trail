#pragma once

namespace opentrail::targets::heltec_v4_bench {

// I-499: which members' boards took an ended group's roster
// (opentrail/group_ended_progress.hpp), in default NVS, one fixed blob. Factory
// reset erases the namespace with the other user namespaces. The names equal
// the component's (checked in board_group_messages_runtime.cpp); they are here
// so that the factory reset does not depend on the delivery component.
inline constexpr char kGroupEndedNvsNamespace[] = "ot_grpend_v1";
inline constexpr char kGroupEndedNvsKey[] = "record_v1";

}  // namespace opentrail::targets::heltec_v4_bench
