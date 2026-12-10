#pragma once
// D-271 discovery: reply tokens and the "already heard" filter (DESIGN.md 4.2).
//
// Reply token  t = SHA-256("MeshTrail reply v1" || identity key || probe ID || salt)[0:10]
//   A one-time commitment to an identity key. A new salt per reply means two
//   replies of one board cannot be linked by the token (SR-12a). Anyone who
//   holds the key (a contact) can recompute it; nobody else learns the key.
// Heard entry  e = SHA-256("MeshTrail heard v1" || probe ID || t)
//   Bits e[0..3] & 127 are set in the probe's 128-bit filter. Built from the
//   salted tokens of one probe ID, so nobody can test the filter for a
//   particular board (SR-12d).
// Vectors: tests/fixtures/discovery_v1.tsv (generated with Python hashlib).

#include <array>
#include <cstdint>

#include "opentrail/discovery_frame.hpp"

namespace opentrail::companion::discovery {

namespace wire = protocol::discovery;
using IdentityKey = std::array<std::uint8_t, 32>;

inline constexpr char kReplyDomain[] = "MeshTrail reply v1";
inline constexpr char kHeardDomain[] = "MeshTrail heard v1";
inline constexpr unsigned kHeardBitsPerEntry = 4;

[[nodiscard]] wire::Token reply_token(const IdentityKey& key, const wire::ProbeId& probe, const wire::Salt& salt);
// Constant-time comparison of the recomputed token with the one received.
[[nodiscard]] bool token_matches(const IdentityKey& key, const wire::ProbeId& probe, const wire::Salt& salt,
                                 const wire::Token& token);
// The four filter bit positions (0..127) of one heard reply.
[[nodiscard]] std::array<std::uint8_t, kHeardBitsPerEntry> heard_bits(const wire::ProbeId& probe,
                                                                     const wire::Token& token);
void mark_heard(wire::Filter& filter, const wire::ProbeId& probe, const wire::Token& token);
[[nodiscard]] bool heard(const wire::Filter& filter, const wire::ProbeId& probe, const wire::Token& token);

}  // namespace opentrail::companion::discovery
