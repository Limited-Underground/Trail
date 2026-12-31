#include "opentrail/relay_envelope.hpp"

#include <algorithm>
#include <cstring>

#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign.h>

namespace opentrail::delivery::relay {
namespace {

constexpr char kServedDomain[] = "MeshTrail relay served v1";

std::uint64_t get(const std::uint8_t* p, unsigned n) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < n; ++i) value = (value << 8) | p[i];
    return value;
}

void put(std::uint8_t* p, std::uint64_t value, unsigned n) {
    for (unsigned i = 0; i < n; ++i) p[n - 1 - i] = static_cast<std::uint8_t>(value >> (8 * i));
}

void header(std::uint8_t* out, Kind kind, std::uint32_t repeater) {
    out[0] = kMagic0;
    out[1] = kMagic1;
    out[2] = kVersion;
    out[3] = static_cast<std::uint8_t>(kind);
    put(out + 4, repeater, 4);
}

// How many bytes of an OTF5 frame its own signature covers; 0 when it is none.
std::size_t renewal_signed_bytes(radio::ByteView inner) {
    if (!inner.data || inner.size < 8) return 0;
    const auto* p = inner.data;
    if (std::memcmp(p, "OTF5", 4) != 0 || p[4] != 2 || p[7] != 0 || (p[6] != 1 && p[6] != 2)) return 0;
    const bool offer = p[5] == 1 || p[5] == 2;
    if (offer) return inner.size == kRenewalOfferBytes ? kRenewalOfferBytes - kSignatureBytes : 0;
    if (p[5] < 3 || p[5] > 7) return 0;
    return inner.size == kRenewalControlBytes ? kRenewalControlBytes - kSignatureBytes : 0;
}

// Not for equality of secrets: a tag only says whom an announcement serves.
void served_tag(std::uint32_t repeater, std::uint32_t number, const PublicKey& key, std::uint8_t out[4]) {
    std::array<std::uint8_t, sizeof(kServedDomain) + 8 + kPublicKeyBytes> input{};
    std::memcpy(input.data(), kServedDomain, sizeof(kServedDomain));
    put(input.data() + sizeof(kServedDomain), repeater, 4);
    put(input.data() + sizeof(kServedDomain) + 4, number, 4);
    std::memcpy(input.data() + sizeof(kServedDomain) + 8, key.data(), key.size());
    std::array<std::uint8_t, crypto_hash_sha256_BYTES> digest{};
    crypto_hash_sha256(digest.data(), input.data(), input.size());
    std::memcpy(out, digest.data(), 4);
}

}  // namespace

std::uint64_t alias8(const PublicKey& key) { return get(key.data(), 8); }
std::uint32_t alias4(const PublicKey& key) { return static_cast<std::uint32_t>(get(key.data(), 4)); }

bool parse_packet(radio::ByteView inner, PacketFacts& out) {
    if (!inner.data || inner.size < kPacketMinimumBytes || inner.size > kPacketMaximumBytes) return false;
    const auto* p = inner.data;
    if (p[0] != 'O' || p[1] != 'T' || p[2] != 1 || p[5] != kPacketHeaderBytes || p[4] || p[6] || p[7]) return false;
    // The boards send whole messages only (fragment 0 of 1).
    if ((p[3] != 1 && p[3] != 2) || p[8] != 0 || p[9] != 1) return false;
    PacketFacts facts{};
    facts.ack = p[3] == 2;
    const auto epoch = get(p + 10, 4);
    facts.sender = get(p + 14, 8);
    facts.recipient = get(p + 22, 8);
    facts.message_id = static_cast<std::uint32_t>(get(p + 30, 4));
    const auto counter = get(p + 34, 8);
    const auto ciphertext = get(p + 42, 2);
    if (!epoch || !facts.sender || !facts.recipient || facts.sender == facts.recipient || !facts.message_id ||
        !counter || !ciphertext || inner.size != kPacketMinimumBytes + ciphertext ||
        (facts.ack && inner.size != kPacketAckBytes)) return false;
    out = facts;
    return true;
}

Error parse(radio::ByteView frame, View& out) {
    if (!frame.data || frame.size < 2 || frame.data[0] != kMagic0 || frame.data[1] != kMagic1) return Error::not_relay;
    if (frame.size < kHeaderBytes || frame.size > radio::kMaximumFrameBytes) return Error::malformed;
    const auto* p = frame.data;
    if (p[2] > kVersion) return Error::other_version;
    if (p[2] != kVersion) return Error::malformed;
    View view{};
    view.kind = static_cast<Kind>(p[3] & static_cast<std::uint8_t>(~kPassedOn));
    view.passed_on = (p[3] & kPassedOn) != 0;
    view.repeater = static_cast<std::uint32_t>(get(p + 4, 4));
    if (!view.repeater) return Error::malformed;
    switch (view.kind) {
    case Kind::message:
        if (frame.size <= kMessageOverheadBytes) return Error::malformed;
        view.inner = {p + kHeaderBytes, frame.size - kMessageOverheadBytes};
        if (!parse_packet(view.inner, view.packet)) return Error::malformed;
        view.signed_part = {p, frame.size - kSignatureBytes};
        view.signature = {p + frame.size - kSignatureBytes, kSignatureBytes};
        view.sender = static_cast<std::uint32_t>(view.packet.sender >> 32);
        view.recipient = static_cast<std::uint32_t>(view.packet.recipient >> 32);
        break;
    case Kind::renewal: {
        if (frame.size <= kRenewalOverheadBytes) return Error::malformed;
        view.sender = static_cast<std::uint32_t>(get(p + 8, 4));
        view.recipient = static_cast<std::uint32_t>(get(p + 12, 4));
        view.inner = {p + kRenewalOverheadBytes, frame.size - kRenewalOverheadBytes};
        const auto covered = renewal_signed_bytes(view.inner);
        if (!covered || view.sender == view.recipient) return Error::malformed;
        view.signed_part = {view.inner.data, covered};
        view.signature = {view.inner.data + covered, kSignatureBytes};
        break;
    }
    case Kind::announcement:
        if (frame.size < kAnnouncementMinimumBytes) return Error::malformed;
        view.number = static_cast<std::uint32_t>(get(p + 8, 4));
        view.tags = p[12];
        if (view.passed_on || !view.number || view.tags > kMaximumServed || frame.size != kAnnouncementMinimumBytes + 4 * view.tags)
            return Error::malformed;
        view.tag_bytes = p + kAnnouncementMinimumBytes;
        break;
    default:
        return Error::other_version;
    }
    out = view;
    return Error::none;
}

std::size_t message_signing_input(std::uint32_t repeater, radio::ByteView inner,
                                  std::array<std::uint8_t, kSigningInputCapacity>& out) {
    PacketFacts facts{};
    if (!repeater || !parse_packet(inner, facts)) return 0;
    std::memcpy(out.data(), kMessageDomain, kMessageDomainBytes);
    header(out.data() + kMessageDomainBytes, Kind::message, repeater);
    std::memcpy(out.data() + kMessageDomainBytes + kHeaderBytes, inner.data, inner.size);
    return kMessageDomainBytes + kHeaderBytes + inner.size;
}

bool is_message_signing_input(const std::uint8_t* bytes, std::size_t size) {
    constexpr auto fixed = kMessageDomainBytes + kHeaderBytes;
    if (!bytes || size <= fixed || size > kSigningInputCapacity ||
        std::memcmp(bytes, kMessageDomain, kMessageDomainBytes) != 0) return false;
    const auto* p = bytes + kMessageDomainBytes;
    PacketFacts facts{};
    return p[0] == kMagic0 && p[1] == kMagic1 && p[2] == kVersion && p[3] == static_cast<std::uint8_t>(Kind::message) &&
           get(p + 4, 4) != 0 && parse_packet({bytes + fixed, size - fixed}, facts);
}

std::size_t build_message(std::uint32_t repeater, radio::ByteView inner, const Signature& signature,
                          std::uint8_t* out, std::size_t capacity) {
    PacketFacts facts{};
    if (!out || !repeater || !parse_packet(inner, facts) || capacity < kMessageOverheadBytes + inner.size) return 0;
    std::memmove(out + kHeaderBytes, inner.data, inner.size);
    header(out, Kind::message, repeater);
    std::memcpy(out + kHeaderBytes + inner.size, signature.data(), signature.size());
    return kMessageOverheadBytes + inner.size;
}

std::size_t build_renewal(std::uint32_t repeater, const PublicKey& sender, const PublicKey& recipient,
                          radio::ByteView inner, std::uint8_t* out, std::size_t capacity) {
    if (!out || !repeater || alias4(sender) == alias4(recipient) || !renewal_signed_bytes(inner) ||
        capacity < kRenewalOverheadBytes + inner.size) return 0;
    std::memmove(out + kRenewalOverheadBytes, inner.data, inner.size);
    header(out, Kind::renewal, repeater);
    put(out + 8, alias4(sender), 4);
    put(out + 12, alias4(recipient), 4);
    return kRenewalOverheadBytes + inner.size;
}

std::size_t build_announcement(std::uint32_t repeater, std::uint32_t number, const PublicKey* served,
                               std::size_t count, std::uint8_t* out, std::size_t capacity) {
    const auto size = kAnnouncementMinimumBytes + 4 * count;
    if (!out || !repeater || !number || count > kMaximumServed || (count && !served) || capacity < size) return 0;
    header(out, Kind::announcement, repeater);
    put(out + 8, number, 4);
    out[12] = static_cast<std::uint8_t>(count);
    for (std::size_t i = 0; i < count; ++i)
        served_tag(repeater, number, served[i], out + kAnnouncementMinimumBytes + 4 * i);
    return size;
}

bool signature_valid(const View& view, const PublicKey& sender) {
    if (view.signature.size != kSignatureBytes) return false;
    if (view.kind == Kind::renewal) {
        return crypto_sign_verify_detached(view.signature.data, view.signed_part.data, view.signed_part.size,
                                           sender.data()) == 0;
    }
    if (view.kind != Kind::message) return false;
    std::array<std::uint8_t, kSigningInputCapacity> input{};
    const auto size = message_signing_input(view.repeater, view.inner, input);
    return size && crypto_sign_verify_detached(view.signature.data, input.data(), size, sender.data()) == 0;
}

bool names(const View& announcement, const PublicKey& key) {
    if (announcement.kind != Kind::announcement || !announcement.tag_bytes) return false;
    std::uint8_t tag[4];
    served_tag(announcement.repeater, announcement.number, key, tag);
    for (std::size_t i = 0; i < announcement.tags; ++i)
        if (std::memcmp(announcement.tag_bytes + 4 * i, tag, 4) == 0) return true;
    return false;
}

}  // namespace opentrail::delivery::relay
