#pragma once
// The radio frames of the MeshTrail Repeater (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md).
// All integers big endian. Every frame starts
//   'O' 'R' | version (1) | kind | repeater ID (4)
// and continues, per kind:
//   1 message:      the exact Packet-v1 frame | the sender's signature (64)
//   2 key renewal:  sender (4) | recipient (4) | the exact OTF5 frame, which
//                   already ends in its sender's signature
//   3 announcement: number (4) | count (1) | count tags (4 each)
// In kinds 1 and 2 the repeater sets kPassedOn in the kind byte of the copy it
// sends, and nothing else changes. So a repeater never passes a frame on twice
// and a board can tell the repeater's copy from the sender's own. The bit is not
// signed: it only steers, and proves nothing.
//
// A message's signature is the sender's Ed25519 identity signature over
// kMessageDomain (with its NUL) and every frame byte before the signature, with
// kPassedOn clear. It
// names no group and no key generation. The repeater ID in it means another
// repeater never passes the same frame on.
//
// Nothing here holds a secret or keeps state.
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/radio_transport.hpp"

namespace opentrail::delivery::relay {

inline constexpr std::uint8_t kMagic0 = 0x4F;  // 'O'
inline constexpr std::uint8_t kMagic1 = 0x52;  // 'R'
inline constexpr std::uint8_t kVersion = 1;

enum class Kind : std::uint8_t { message = 1, renewal = 2, announcement = 3 };

inline constexpr std::uint8_t kPassedOn = 0x80;

inline constexpr std::size_t kHeaderBytes = 8;
inline constexpr std::size_t kSignatureBytes = 64;
inline constexpr std::size_t kPublicKeyBytes = 32;
inline constexpr std::size_t kMessageOverheadBytes = kHeaderBytes + kSignatureBytes;
inline constexpr std::size_t kRenewalOverheadBytes = kHeaderBytes + 8;

// Packet-v1 facts (protocol/src/packet_v1.cpp), read without keys.
inline constexpr std::size_t kPacketHeaderBytes = 44;
inline constexpr std::size_t kPacketTagBytes = 16;
inline constexpr std::size_t kPacketMinimumBytes = kPacketHeaderBytes + kPacketTagBytes;
inline constexpr std::size_t kPacketAckBytes = kPacketMinimumBytes + 8;
// The most a board sends or accepts (DirectTextSession, GroupPairChannel).
inline constexpr std::size_t kPacketMaximumBytes = 163;
// F5RekeySession: kinds 1 and 2 sign their first 172 bytes, 3 to 7 their first 40.
inline constexpr std::size_t kRenewalOfferBytes = 236;
inline constexpr std::size_t kRenewalControlBytes = 104;

inline constexpr std::size_t kMaximumServed = 16;
inline constexpr std::size_t kAnnouncementMinimumBytes = kHeaderBytes + 5;
inline constexpr std::size_t kAnnouncementMaximumBytes = kAnnouncementMinimumBytes + 4 * kMaximumServed;

static_assert(kMessageOverheadBytes + kPacketMaximumBytes == 235);
static_assert(kRenewalOverheadBytes + kRenewalOfferBytes == 252);
static_assert(kRenewalOverheadBytes + kRenewalOfferBytes <= radio::kMaximumFrameBytes);

inline constexpr char kMessageDomain[] = "MeshTrail relay message v1";
inline constexpr std::size_t kMessageDomainBytes = sizeof(kMessageDomain);
inline constexpr std::size_t kSigningInputCapacity =
    kMessageDomainBytes + kHeaderBytes + kPacketMaximumBytes;

using PublicKey = std::array<std::uint8_t, kPublicKeyBytes>;
using Signature = std::array<std::uint8_t, kSignatureBytes>;

enum class Error : std::uint8_t {
    none = 0,
    not_relay,      // not 'O' 'R': anything else on the air
    other_version,  // a newer version or kind: ignored, never parsed
    malformed,
};

struct PacketFacts {
    bool ack{false};
    std::uint64_t sender{0};     // the first 8 bytes of the sender's key
    std::uint64_t recipient{0};
    std::uint32_t message_id{0};
};

struct View {
    Kind kind{Kind::message};
    std::uint32_t repeater{0};
    // message and renewal
    bool passed_on{false};          // the repeater's copy
    radio::ByteView inner{};        // the exact inner frame
    radio::ByteView signed_part{};  // what the signature covers (a message's without the domain)
    radio::ByteView signature{};
    PacketFacts packet{};           // message
    std::uint32_t sender{0}, recipient{0};  // the first 4 bytes of each key, both kinds
    // announcement
    std::uint32_t number{0};
    std::size_t tags{0};
    const std::uint8_t* tag_bytes{nullptr};
};

// Views point into `frame`.
[[nodiscard]] Error parse(radio::ByteView frame, View& out);
// The clear header of one whole Packet-v1 frame as the boards send it.
[[nodiscard]] bool parse_packet(radio::ByteView inner, PacketFacts& out);

// What a sender signs for `inner` through `repeater`; its size, 0 when refused.
[[nodiscard]] std::size_t message_signing_input(std::uint32_t repeater, radio::ByteView inner,
                                                std::array<std::uint8_t, kSigningInputCapacity>& out);
// True only for exactly such an input: the identity signs nothing else for a relay.
[[nodiscard]] bool is_message_signing_input(const std::uint8_t* bytes, std::size_t size);

// Each writes one whole frame and returns its size, 0 when refused.
[[nodiscard]] std::size_t build_message(std::uint32_t repeater, radio::ByteView inner, const Signature& signature,
                                        std::uint8_t* out, std::size_t capacity);
[[nodiscard]] std::size_t build_renewal(std::uint32_t repeater, const PublicKey& sender, const PublicKey& recipient,
                                        radio::ByteView inner, std::uint8_t* out, std::size_t capacity);
[[nodiscard]] std::size_t build_announcement(std::uint32_t repeater, std::uint32_t number, const PublicKey* served,
                                             std::size_t count, std::uint8_t* out, std::size_t capacity);

// The sender's signature on a message or a renewal frame.
[[nodiscard]] bool signature_valid(const View& view, const PublicKey& sender);
// The announcement names this key.
[[nodiscard]] bool names(const View& announcement, const PublicKey& key);

[[nodiscard]] std::uint64_t alias8(const PublicKey& key);
[[nodiscard]] std::uint32_t alias4(const PublicKey& key);

}  // namespace opentrail::delivery::relay
