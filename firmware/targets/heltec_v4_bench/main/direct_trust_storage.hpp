#pragma once

namespace opentrail::companion {
class DirectTrustStorage;
}  // namespace opentrail::companion

namespace opentrail::targets::heltec_v4_bench {

// D-295: the board's trusted devices and the contacts-only choice (identity
// keys of devices this board finished a chat with; D-296: each with its halves
// of the contact secret and D-304 request counters) in default NVS. I-373:
// one small key per used entry plus a header key, so a change rewrites only
// that entry (default NVS is small and shared). Factory reset erases the
// namespace with the other user namespaces, in every build.
inline constexpr char kDirectTrustNvsNamespace[] = "ot_trust_v1";

// Application task only. Every operation uses a fresh handle.
companion::DirectTrustStorage& direct_trust_storage() noexcept;

}  // namespace opentrail::targets::heltec_v4_bench
