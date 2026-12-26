#pragma once
// LoRa framing for first board pairing (V1 F5, step R2a; D-076, D-085).
//
// Framing only: magic, version, message type, the pairing code and an exact
// payload size per type. It carries public enrollment-session messages, never
// private keys. Every received payload stays untrusted input for the
// enrollment session, which authenticates it. The pairing code is not a secret
// and not authentication: it only lets a board ignore frames from a different
// pairing attempt nearby, so they never reach (and terminate) its session.
//
// Layout: 'O' 'P' | version (high nibble) and type (low nibble) |
//         pairing code, 3 bytes little-endian | payload (exact size per type).
// The signed invitation (188 + 64 bytes) travels as two frames, so the largest
// frame is 6 + 188 = 194 bytes, under the product radio's 255-byte MTU.
//
// Version 4 (I-539), chats by code: the code is a secret the two boards prove to
// each other (code_proof), so it never goes on air. The 3 bytes hold a routing
// tag instead: in a candidate its sender's role and random attempt number, in
// every later frame a mix of both candidates' tags. It is not authentication.

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::protocol::pairing {

inline constexpr std::uint8_t kMagic0 = 'O';
inline constexpr std::uint8_t kMagic1 = 'P';
inline constexpr std::uint8_t kVersion = 1;
inline constexpr std::uint8_t kCompletionVersion = 2;
inline constexpr std::uint8_t kDirectCompletionVersion = 3;
inline constexpr std::uint8_t kCodeProofVersion = 4;

constexpr bool completion_version(std::uint8_t version) {
    return version == kCompletionVersion || version == kDirectCompletionVersion || version == kCodeProofVersion;
}
inline constexpr std::size_t kHeaderBytes = 6;
inline constexpr std::uint32_t kCodeMin = 1;
inline constexpr std::uint32_t kCodeMax = 999999;
// Version 4 tags: 24 bits; the top bit of a candidate's tag is its role.
inline constexpr std::uint32_t kTagMask = 0xffffff;
inline constexpr std::uint32_t kInitiatorTag = 0x800000;

// The tag of every frame after the candidates.
constexpr std::uint32_t attempt_tag(std::uint32_t initiator_tag, std::uint32_t responder_tag) {
    return (initiator_tag ^ ((responder_tag << 7) | ((responder_tag & kTagMask) >> 17))) & kTagMask;
}

enum class FrameType : std::uint8_t {
    candidate = 1,             // version u32, profile u32, public identity 32
    offer = 2,                 // enrollment offer
    possession = 3,            // possession signature 64
    clock_mark = 4,            // clock mark
    invitation_payload = 5,    // invitation payload 188
    invitation_signature = 6,  // issuer's invitation signature 64
    invitation_cosign = 7,     // responder's signature over the invitation 64
    handshake = 8,             // version, step, length u16, payload 128
    control = 9,               // control record
    status = 10,               // status record
    prepared = 11,             // durable, identity-signed decision
    committed = 12,            // durable public membership receipt
    recovery_challenge = 13,   // transaction and fresh nonce
    recovery_response = 14,    // durable decision bound to both fresh nonces
    code_proof = 15,           // version 4: step, result, 2 zero, CPace share 32, tag 64
};

// Exact payload size for each type; 0 means unknown type.
inline constexpr std::size_t payload_bytes(FrameType type) {
    switch (type) {
        case FrameType::candidate: return 4 + 4 + 32;
        case FrameType::offer: return 4 + 1 + 8 + 32 + (16 + 8 + 8) + 32;
        case FrameType::possession: return 64;
        case FrameType::clock_mark: return 4 + (16 + 8 + 8) + 8;
        case FrameType::invitation_payload: return 188;
        case FrameType::invitation_signature: return 64;
        case FrameType::invitation_cosign: return 64;
        case FrameType::handshake: return 1 + 1 + 2 + 128;
        case FrameType::control: return 8 + 8 + 4 + 32 + 32 + 24;
        case FrameType::status: return 8 + 8 + 4 + 32 + 32 + 24;
        case FrameType::prepared:
        case FrameType::committed: return 100;
        case FrameType::recovery_challenge: return 48;
        case FrameType::recovery_response: return 164;
        case FrameType::code_proof: return 4 + 32 + 64;
    }
    return 0;
}

inline constexpr std::size_t kMaxPayloadBytes = 188;
inline constexpr std::size_t kMaxFrameBytes = kHeaderBytes + kMaxPayloadBytes;
using FrameBuffer = std::array<std::uint8_t, kMaxFrameBytes>;

inline constexpr bool code_valid(std::uint32_t code) {
    return code >= kCodeMin && code <= kCodeMax;
}

// Which types a version carries.
inline constexpr bool type_allowed(FrameType type, std::uint8_t version) {
    if (payload_bytes(type) == 0) return false;
    if (type == FrameType::code_proof) return version == kCodeProofVersion;
    return static_cast<unsigned>(type) <= 10 || completion_version(version);
}
// The 3 header bytes: a pairing code, or in version 4 a routing tag.
inline constexpr bool routing_valid(std::uint32_t code, std::uint8_t version) {
    return version == kCodeProofVersion ? code <= kTagMask : code_valid(code);
}
inline void put_routing(std::uint32_t code, FrameBuffer& out) {
    out[3] = static_cast<std::uint8_t>(code & 0xffU);
    out[4] = static_cast<std::uint8_t>((code >> 8) & 0xffU);
    out[5] = static_cast<std::uint8_t>((code >> 16) & 0xffU);
}

// Builds one frame. Refuses an unknown type, invalid code, null payload or a
// payload whose size is not exactly the size for its type.
inline bool encode(FrameType type, std::uint32_t code,
                   const std::uint8_t* payload, std::size_t size,
                   FrameBuffer& out, std::size_t& out_size, std::uint8_t version = kVersion) {
    const auto expected = payload_bytes(type);
    if (expected == 0 || size != expected || payload == nullptr ||
        !routing_valid(code, version) || (version != kVersion && !completion_version(version)) ||
        !type_allowed(type, version)) {
        return false;
    }
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = static_cast<std::uint8_t>((version << 4) |
                                       static_cast<std::uint8_t>(type));
    put_routing(code, out);
    for (std::size_t i = 0; i < size; ++i) out[kHeaderBytes + i] = payload[i];
    out_size = kHeaderBytes + size;
    return true;
}

struct Frame {
    FrameType type{};
    const std::uint8_t* payload{nullptr};  // points into the received buffer
    std::size_t size{0};
};

enum class DecodeResult : std::uint8_t {
    ok,
    not_pairing,      // other LoRa traffic: wrong magic or too short
    bad_version,
    bad_type,
    bad_size,
    other_attempt,    // well-formed, but a different pairing code: ignore
};

// Accepts only an exact frame of this version; `code` gets its 3 routing bytes.
inline DecodeResult decode_any(const std::uint8_t* data, std::size_t size, std::uint32_t& code, Frame& out,
                               std::uint8_t version) {
    if (data == nullptr || size < kHeaderBytes || data[0] != kMagic0 ||
        data[1] != kMagic1) {
        return DecodeResult::not_pairing;
    }
    if ((data[2] >> 4) != version || (version != kVersion && !completion_version(version))) return DecodeResult::bad_version;
    const auto type = static_cast<FrameType>(data[2] & 0x0fU);
    const auto expected = payload_bytes(type);
    if (!type_allowed(type, version)) return DecodeResult::bad_type;
    if (size != kHeaderBytes + expected) return DecodeResult::bad_size;
    code = static_cast<std::uint32_t>(data[3]) | (static_cast<std::uint32_t>(data[4]) << 8) |
           (static_cast<std::uint32_t>(data[5]) << 16);
    out = {type, data + kHeaderBytes, expected};
    return DecodeResult::ok;
}

// Accepts only an exact, current-version frame for this pairing code (or tag).
inline DecodeResult decode(const std::uint8_t* data, std::size_t size,
                           std::uint32_t expected_code, Frame& out, std::uint8_t version = kVersion) {
    Frame frame{};
    std::uint32_t code = 0;
    const auto result = decode_any(data, size, code, frame, version);
    if (result != DecodeResult::ok) return result;
    if (!routing_valid(expected_code, version) || code != expected_code) return DecodeResult::other_attempt;
    out = frame;
    return DecodeResult::ok;
}

}  // namespace opentrail::protocol::pairing
