#pragma once
// MeshTrail Repeater relay envelope v1: a HOST CANDIDATE, not a selected wire
// format (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md). Nothing on a board
// builds or sends it; the P1-Pro target does not compile it.
//
// Layout (all integers big endian):
//   'O' 'R' | version (1) | proof kind (1) | inner length (1) |
//   inner Packet-v1 frame, exact and opaque | sender signature (64)
// Signature input = kSignatureDomain (with its NUL) | group ID (8) |
//   every envelope byte before the signature.
//
// The proof is the sender's Ed25519 identity signature. A relay checks it with
// public keys from the admin-signed group roster only; it never holds a
// private, agreement, traffic or ACK key and never opens the inner frame.
// The signature algorithm itself is injected (RelaySignatureVerifier), so this
// code carries no cryptographic library.
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/radio_transport.hpp"

namespace opentrail::delivery::relay {

inline constexpr std::uint8_t kMagic0 = 0x4F;  // 'O'
inline constexpr std::uint8_t kMagic1 = 0x52;  // 'R'
inline constexpr std::uint8_t kVersion = 1;

enum class ProofKind : std::uint8_t { sender_identity_signature = 1 };

inline constexpr std::size_t kEnvelopeHeaderBytes = 5;
inline constexpr std::size_t kSignatureBytes = 64;
inline constexpr std::size_t kPublicKeyBytes = 32;
inline constexpr std::size_t kOverheadBytes = kEnvelopeHeaderBytes + kSignatureBytes;
inline constexpr std::size_t kMaximumInnerBytes =
    radio::kMaximumFrameBytes - kOverheadBytes;
static_assert(kMaximumInnerBytes == 186);

// Packet-v1 public header facts (firmware/components/protocol/src/packet_v1.cpp).
// The relay reads them without keys; host tests cross-check against the codec.
inline constexpr std::size_t kPacketHeaderBytes = 44;
inline constexpr std::size_t kPacketTagBytes = 16;
inline constexpr std::size_t kPacketMinimumBytes = kPacketHeaderBytes + kPacketTagBytes;
inline constexpr std::size_t kPacketMaximumCiphertextBytes = 195;
inline constexpr std::size_t kPacketMaximumFragments = 16;
inline constexpr std::size_t kPacketAckCiphertextBytes = 8;

inline constexpr char kSignatureDomain[] = "MeshTrail relay envelope v1";
inline constexpr std::size_t kSignatureDomainBytes = sizeof(kSignatureDomain);
inline constexpr std::size_t kSigningInputCapacity =
    kSignatureDomainBytes + 8 + kEnvelopeHeaderBytes + kMaximumInnerBytes;

using PublicKey = std::array<std::uint8_t, kPublicKeyBytes>;
using Signature = std::array<std::uint8_t, kSignatureBytes>;

enum class EnvelopeError : std::uint8_t {
    none = 0,
    invalid_argument,
    not_envelope,         // not 'O' 'R' (raw Packet-v1, F5 pairing, anything else)
    unsupported_version,
    unsupported_proof,
    malformed,            // envelope or inner Packet-v1 public header breaks a rule
    bounds,
};

enum class PacketType : std::uint8_t { data = 1, ack = 2 };

struct PublicPacketHeader {
    PacketType type{PacketType::data};
    std::uint32_t epoch{0};
    std::uint64_t sender_alias{0};
    std::uint64_t recipient_alias{0};
    std::uint32_t message_id{0};
    std::uint64_t counter{0};
    std::uint8_t fragment_index{0};
    std::uint8_t fragment_count{1};
    std::uint16_t ciphertext_bytes{0};
};

struct EnvelopeView {
    radio::ByteView signed_part{};  // envelope header and inner frame
    radio::ByteView inner{};        // exact Packet-v1 frame
    radio::ByteView tag{};          // Packet-v1 AEAD tag inside `inner`
    radio::ByteView signature{};
    PublicPacketHeader header{};
};

struct EnvelopeParse {
    EnvelopeError error{EnvelopeError::invalid_argument};
    EnvelopeView view{};
};

// Keyless parse; allocates nothing and keeps no state.
[[nodiscard]] EnvelopeParse parse_envelope(radio::ByteView frame);
[[nodiscard]] EnvelopeError parse_public_packet_header(
    radio::ByteView inner, PublicPacketHeader& out);

// Writes the signature input; returns its size, or 0 on a bad argument.
[[nodiscard]] std::size_t signing_input(
    std::uint64_t group, radio::ByteView signed_part,
    std::uint8_t* out, std::size_t capacity);

// Endpoint side (host tests and a future sender): wraps an exact inner frame.
class EnvelopeSigner {
public:
    virtual ~EnvelopeSigner() = default;
    [[nodiscard]] virtual bool sign(radio::ByteView input, Signature& out) noexcept = 0;
};

struct EnvelopeBuild {
    EnvelopeError error{EnvelopeError::invalid_argument};
    std::size_t size{0};
};

[[nodiscard]] EnvelopeBuild build_envelope(
    std::uint64_t group, radio::ByteView inner, EnvelopeSigner& signer,
    std::uint8_t* out, std::size_t capacity);

// Replay identity for the Repeater's duplicate window: one value per distinct
// frame. Fragments of one message and DATA/ACK of one exchange differ; an exact
// endpoint retry (same retained bytes) gives the same value. Never zero.
[[nodiscard]] std::uint32_t frame_identity(const EnvelopeView& view);

// Alias rule of the V1 group pairs: the first eight identity key bytes, big
// endian (GroupPairChannel, group_pair_channel.cpp).
[[nodiscard]] std::uint64_t alias_of(const PublicKey& key);

}  // namespace opentrail::delivery::relay
