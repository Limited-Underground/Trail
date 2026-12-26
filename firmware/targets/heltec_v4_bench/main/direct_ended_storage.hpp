#pragma once

namespace opentrail::companion {
class DirectEndedChatsStorage;
}  // namespace opentrail::companion

namespace opentrail::targets::heltec_v4_bench {

// I-538: which ended chats still carry location (scope tags and flags, no
// positions, keys or names) in default NVS, one fixed blob. Factory reset
// erases the namespace with the other user namespaces, in every build.
inline constexpr char kDirectEndedNvsNamespace[] = "ot_ended_v1";
inline constexpr char kDirectEndedNvsKey[] = "record_v1";

// Application task only. Every operation uses a fresh handle.
companion::DirectEndedChatsStorage& direct_ended_storage() noexcept;

}  // namespace opentrail::targets::heltec_v4_bench
