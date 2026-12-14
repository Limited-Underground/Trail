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
//
// D-295, D-296 (contacts can always start again, also while not discoverable):
// Contact secret  c = SHA-256("MeshTrail contact v1" || lower half || higher half)
//   The two 16-byte halves the two boards of a chat sent each other inside
//   that chat's authenticated session (OTCS), in byte order, so both boards
//   get the same c. Nobody else holds it.
// Again counter   n = the request nonce's first 4 bytes, big-endian (D-304):
//   the asker's request counter for that contact, 1 and up; the other 4
//   bytes are random. The tag covers it, and the target answers only a
//   counter above the highest it accepted from that contact (saved).
// Again probe     P = the request nonce's first 4 bytes
// Again tag       g = SHA-256("MeshTrail again v1" || c || own token || own salt || nonce)[0:10]
//   Sent as the target of a request to start again (kind again, own token
//   = reply token of the asker's key under P and own salt). Only the other
//   board of that contact can make or check it, so nobody else can make a
//   board answer, learn who its contacts are or spend its request budget.

#include <array>
#include <cstdint>

#include "opentrail/discovery_frame.hpp"

namespace opentrail::companion::discovery {

namespace wire = protocol::discovery;
using IdentityKey = std::array<std::uint8_t, 32>;
using ContactHalf = std::array<std::uint8_t, 16>;
using ContactSecret = std::array<std::uint8_t, 32>;

inline constexpr char kReplyDomain[] = "MeshTrail reply v1";
inline constexpr char kHeardDomain[] = "MeshTrail heard v1";
inline constexpr char kContactDomain[] = "MeshTrail contact v1";
inline constexpr char kAgainDomain[] = "MeshTrail again v1";
inline constexpr unsigned kHeardBitsPerEntry = 4;

[[nodiscard]] wire::Token reply_token(const IdentityKey& key, const wire::ProbeId& probe, const wire::Salt& salt);
// Constant-time comparison of the recomputed token with the one received.
[[nodiscard]] bool token_matches(const IdentityKey& key, const wire::ProbeId& probe, const wire::Salt& salt,
                                 const wire::Token& token);
// The four filter bit positions (0..127) of one heard reply.
[[nodiscard]] std::array<std::uint8_t, kHeardBitsPerEntry> heard_bits(const wire::ProbeId& probe,
                                                                     const wire::Token& token);
// D-296: nothing (false) while either half is all zero.
[[nodiscard]] bool contact_secret(const ContactHalf& a, const ContactHalf& b, ContactSecret& out);
[[nodiscard]] wire::ProbeId again_probe(const wire::Nonce& nonce);
// D-304: the request counter carried in an again nonce.
[[nodiscard]] std::uint32_t again_counter(const wire::Nonce& nonce);
[[nodiscard]] wire::Token again_tag(const ContactSecret& secret, const wire::Token& own, const wire::Salt& salt,
                                    const wire::Nonce& nonce);
// Constant-time comparison of the recomputed tag with the request's target.
[[nodiscard]] bool again_tag_matches(const ContactSecret& secret, const wire::Request& request);
void mark_heard(wire::Filter& filter, const wire::ProbeId& probe, const wire::Token& token);
[[nodiscard]] bool heard(const wire::Filter& filter, const wire::ProbeId& probe, const wire::Token& token);

}  // namespace opentrail::companion::discovery
