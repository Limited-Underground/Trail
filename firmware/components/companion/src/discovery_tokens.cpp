#include "opentrail/discovery_tokens.hpp"

#include <cstring>

#include <sodium/crypto_hash_sha256.h>
#include <sodium/utils.h>

namespace opentrail::companion::discovery {
namespace {

using Digest = std::array<std::uint8_t, crypto_hash_sha256_BYTES>;

template <std::size_t N>
void absorb(crypto_hash_sha256_state& state, const std::array<std::uint8_t, N>& bytes) {
    crypto_hash_sha256_update(&state, bytes.data(), bytes.size());
}
void absorb(crypto_hash_sha256_state& state, const char* domain) {
    crypto_hash_sha256_update(&state, reinterpret_cast<const unsigned char*>(domain), std::strlen(domain));
}

Digest heard_digest(const wire::ProbeId& probe, const wire::Token& token) {
    crypto_hash_sha256_state state{};
    crypto_hash_sha256_init(&state);
    absorb(state, kHeardDomain);
    absorb(state, probe);
    absorb(state, token);
    Digest digest{};
    crypto_hash_sha256_final(&state, digest.data());
    return digest;
}

}  // namespace

wire::Token reply_token(const IdentityKey& key, const wire::ProbeId& probe, const wire::Salt& salt) {
    crypto_hash_sha256_state state{};
    crypto_hash_sha256_init(&state);
    absorb(state, kReplyDomain);
    absorb(state, key);
    absorb(state, probe);
    absorb(state, salt);
    Digest digest{};
    crypto_hash_sha256_final(&state, digest.data());
    wire::Token token{};
    std::memcpy(token.data(), digest.data(), token.size());
    sodium_memzero(digest.data(), digest.size());
    return token;
}

bool contact_secret(const ContactHalf& a, const ContactHalf& b, ContactSecret& out) {
    const ContactHalf zero{};
    if (a == zero || b == zero) return false;
    const bool a_first = std::memcmp(a.data(), b.data(), a.size()) <= 0;
    crypto_hash_sha256_state state{};
    crypto_hash_sha256_init(&state);
    absorb(state, kContactDomain);
    absorb(state, a_first ? a : b);
    absorb(state, a_first ? b : a);
    crypto_hash_sha256_final(&state, out.data());
    return true;
}

wire::ProbeId again_probe(const wire::Nonce& nonce) {
    wire::ProbeId probe{};
    std::memcpy(probe.data(), nonce.data(), probe.size());
    return probe;
}

std::uint32_t again_counter(const wire::Nonce& nonce) {
    return (std::uint32_t{nonce[0]} << 24) | (std::uint32_t{nonce[1]} << 16) | (std::uint32_t{nonce[2]} << 8) | nonce[3];
}

wire::Token again_tag(const ContactSecret& secret, const wire::Token& own, const wire::Salt& salt,
                      const wire::Nonce& nonce) {
    crypto_hash_sha256_state state{};
    crypto_hash_sha256_init(&state);
    absorb(state, kAgainDomain);
    absorb(state, secret);
    absorb(state, own);
    absorb(state, salt);
    absorb(state, nonce);
    Digest digest{};
    crypto_hash_sha256_final(&state, digest.data());
    wire::Token tag{};
    std::memcpy(tag.data(), digest.data(), tag.size());
    sodium_memzero(digest.data(), digest.size());
    return tag;
}

bool again_tag_matches(const ContactSecret& secret, const wire::Request& request) {
    const auto expected = again_tag(secret, request.own, request.own_salt, request.nonce);
    return sodium_memcmp(expected.data(), request.target.data(), expected.size()) == 0;
}

bool token_matches(const IdentityKey& key, const wire::ProbeId& probe, const wire::Salt& salt,
                   const wire::Token& token) {
    const auto expected = reply_token(key, probe, salt);
    return sodium_memcmp(expected.data(), token.data(), token.size()) == 0;
}

std::array<std::uint8_t, kHeardBitsPerEntry> heard_bits(const wire::ProbeId& probe, const wire::Token& token) {
    const auto digest = heard_digest(probe, token);
    std::array<std::uint8_t, kHeardBitsPerEntry> bits{};
    for (unsigned i = 0; i < kHeardBitsPerEntry; ++i) bits[i] = digest[i] & 0x7fU;
    return bits;
}

void mark_heard(wire::Filter& filter, const wire::ProbeId& probe, const wire::Token& token) {
    for (const auto bit : heard_bits(probe, token)) filter[bit / 8U] |= static_cast<std::uint8_t>(1U << (bit % 8U));
}

bool heard(const wire::Filter& filter, const wire::ProbeId& probe, const wire::Token& token) {
    for (const auto bit : heard_bits(probe, token)) {
        if ((filter[bit / 8U] & (1U << (bit % 8U))) == 0) return false;
    }
    return true;
}

}  // namespace opentrail::companion::discovery
