#include "opentrail/relay_envelope.hpp"

#include <cstring>

namespace opentrail::delivery::relay {
namespace {

std::uint64_t get(const std::uint8_t* p, unsigned n) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < n; ++i) value = (value << 8) | p[i];
    return value;
}

void put(std::uint8_t* p, std::uint64_t value, unsigned n) {
    for (unsigned i = 0; i < n; ++i) {
        p[n - 1 - i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

bool overlap(const void* a, std::size_t n, const void* b, std::size_t m) {
    const auto x = reinterpret_cast<std::uintptr_t>(a);
    const auto y = reinterpret_cast<std::uintptr_t>(b);
    return n && m && (x <= y ? y - x < n : x - y < m);
}

std::uint64_t mix(std::uint64_t value) {
    // SplitMix64 finalizer: spreads every input bit; not a security function.
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

}  // namespace

EnvelopeError parse_public_packet_header(radio::ByteView inner, PublicPacketHeader& out) {
    if (!inner.data) return EnvelopeError::invalid_argument;
    if (inner.size < kPacketMinimumBytes || inner.size > kMaximumInnerBytes) {
        return EnvelopeError::bounds;
    }
    const auto* p = inner.data;
    // Same order and rules as protocol::v1::decode_frame, minus the keyed
    // context: magic, reserved bytes and header length, then the version.
    if (p[0] != 0x4F || p[1] != 0x54 || p[5] != kPacketHeaderBytes || p[4] || p[6] || p[7]) {
        return EnvelopeError::malformed;
    }
    if (p[2] != 1) return EnvelopeError::unsupported_version;
    PublicPacketHeader h{};
    if (p[3] != static_cast<std::uint8_t>(PacketType::data) &&
        p[3] != static_cast<std::uint8_t>(PacketType::ack)) {
        return EnvelopeError::malformed;
    }
    h.type = static_cast<PacketType>(p[3]);
    h.fragment_index = p[8];
    h.fragment_count = p[9];
    h.epoch = static_cast<std::uint32_t>(get(p + 10, 4));
    h.sender_alias = get(p + 14, 8);
    h.recipient_alias = get(p + 22, 8);
    h.message_id = static_cast<std::uint32_t>(get(p + 30, 4));
    h.counter = get(p + 34, 8);
    h.ciphertext_bytes = static_cast<std::uint16_t>(get(p + 42, 2));
    if (!h.epoch || !h.sender_alias || !h.recipient_alias ||
        h.sender_alias == h.recipient_alias || !h.counter || !h.message_id ||
        h.fragment_count < 1 || h.fragment_count > kPacketMaximumFragments ||
        h.fragment_index >= h.fragment_count) {
        return EnvelopeError::malformed;
    }
    if (h.ciphertext_bytes == 0 || h.ciphertext_bytes > kPacketMaximumCiphertextBytes) {
        return EnvelopeError::bounds;
    }
    if (h.type == PacketType::ack &&
        (h.fragment_index || h.fragment_count != 1 ||
         h.ciphertext_bytes != kPacketAckCiphertextBytes)) {
        return EnvelopeError::malformed;
    }
    if (inner.size != kPacketMinimumBytes + h.ciphertext_bytes) {
        return EnvelopeError::malformed;
    }
    // The non-final-fragment length rule depends on the sender's MTU, which
    // the relay does not know; the recipient's decode_frame still applies it.
    out = h;
    return EnvelopeError::none;
}

EnvelopeParse parse_envelope(radio::ByteView frame) {
    EnvelopeParse result{};
    if (!frame.data) return result;
    if (frame.size > radio::kMaximumFrameBytes) {
        result.error = EnvelopeError::bounds;
        return result;
    }
    if (frame.size < 2 || frame.data[0] != kMagic0 || frame.data[1] != kMagic1) {
        result.error = EnvelopeError::not_envelope;
        return result;
    }
    if (frame.size < kOverheadBytes + kPacketMinimumBytes) {
        result.error = EnvelopeError::bounds;
        return result;
    }
    if (frame.data[2] != kVersion) {
        result.error = EnvelopeError::unsupported_version;
        return result;
    }
    if (frame.data[3] != static_cast<std::uint8_t>(ProofKind::sender_identity_signature)) {
        result.error = EnvelopeError::unsupported_proof;
        return result;
    }
    const std::size_t inner_bytes = frame.data[4];
    if (frame.size != kOverheadBytes + inner_bytes) {
        result.error = EnvelopeError::malformed;
        return result;
    }
    const radio::ByteView inner{frame.data + kEnvelopeHeaderBytes, inner_bytes};
    PublicPacketHeader header{};
    const auto inner_error = parse_public_packet_header(inner, header);
    if (inner_error != EnvelopeError::none) {
        result.error = inner_error;
        return result;
    }
    result.view.signed_part = {frame.data, kEnvelopeHeaderBytes + inner_bytes};
    result.view.inner = inner;
    result.view.tag = {inner.data + inner.size - kPacketTagBytes, kPacketTagBytes};
    result.view.signature = {frame.data + kEnvelopeHeaderBytes + inner_bytes, kSignatureBytes};
    result.view.header = header;
    result.error = EnvelopeError::none;
    return result;
}

std::size_t signing_input(std::uint64_t group, radio::ByteView signed_part,
                          std::uint8_t* out, std::size_t capacity) {
    if (!group || !signed_part.data || !out ||
        signed_part.size < kEnvelopeHeaderBytes + kPacketMinimumBytes ||
        signed_part.size > kEnvelopeHeaderBytes + kMaximumInnerBytes) {
        return 0;
    }
    const std::size_t total = kSignatureDomainBytes + 8 + signed_part.size;
    if (capacity < total || overlap(out, total, signed_part.data, signed_part.size)) return 0;
    std::memcpy(out, kSignatureDomain, kSignatureDomainBytes);
    put(out + kSignatureDomainBytes, group, 8);
    std::memcpy(out + kSignatureDomainBytes + 8, signed_part.data, signed_part.size);
    return total;
}

EnvelopeBuild build_envelope(std::uint64_t group, radio::ByteView inner,
                             EnvelopeSigner& signer, std::uint8_t* out,
                             std::size_t capacity) {
    EnvelopeBuild result{};
    if (!group || !inner.data || !out) return result;
    PublicPacketHeader header{};
    const auto inner_error = parse_public_packet_header(inner, header);
    if (inner_error != EnvelopeError::none) {
        result.error = inner_error;
        return result;
    }
    const std::size_t total = kOverheadBytes + inner.size;
    if (capacity < total) {
        result.error = EnvelopeError::bounds;
        return result;
    }
    if (overlap(out, total, inner.data, inner.size)) return result;
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = kVersion;
    out[3] = static_cast<std::uint8_t>(ProofKind::sender_identity_signature);
    out[4] = static_cast<std::uint8_t>(inner.size);
    std::memcpy(out + kEnvelopeHeaderBytes, inner.data, inner.size);
    std::array<std::uint8_t, kSigningInputCapacity> input{};
    const auto input_bytes = signing_input(
        group, {out, kEnvelopeHeaderBytes + inner.size}, input.data(), input.size());
    Signature signature{};
    if (!input_bytes || !signer.sign({input.data(), input_bytes}, signature)) {
        std::memset(out, 0, total);
        return result;
    }
    std::memcpy(out + kEnvelopeHeaderBytes + inner.size, signature.data(), kSignatureBytes);
    result.error = EnvelopeError::none;
    result.size = total;
    return result;
}

std::uint32_t frame_identity(const EnvelopeView& view) {
    const auto& h = view.header;
    std::uint64_t value = mix(h.recipient_alias);
    value = mix(value ^ h.counter);
    value = mix(value ^ (static_cast<std::uint64_t>(h.message_id) << 16) ^
                (static_cast<std::uint64_t>(h.fragment_index) << 8) ^
                static_cast<std::uint64_t>(h.type));
    if (view.tag.data && view.tag.size == kPacketTagBytes) {
        // The AEAD tag separates distinct frames that share header values
        // (for example two scopes between the same pair); a retry keeps it.
        value = mix(value ^ get(view.tag.data, 8));
        value = mix(value ^ get(view.tag.data + 8, 8));
    }
    const auto folded = static_cast<std::uint32_t>(value ^ (value >> 32));
    return folded ? folded : 1U;
}

std::uint64_t alias_of(const PublicKey& key) { return get(key.data(), 8); }

}  // namespace opentrail::delivery::relay
