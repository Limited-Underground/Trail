#include "opentrail/group_nearby_crypto.hpp"

#include <algorithm>
#include <cstring>

#include <sodium/crypto_aead_chacha20poly1305.h>
#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_kdf_hkdf_sha256.h>
#include <sodium/crypto_scalarmult_curve25519.h>
#include <sodium/utils.h>

namespace opentrail::companion::discovery {
namespace {

class Hash {
public:
    explicit Hash(const char* domain) {
        crypto_hash_sha256_init(&state_);
        crypto_hash_sha256_update(&state_, reinterpret_cast<const unsigned char*>(domain), std::strlen(domain));
    }
    template <std::size_t N>
    Hash& add(const std::array<std::uint8_t, N>& bytes) {
        crypto_hash_sha256_update(&state_, bytes.data(), bytes.size());
        return *this;
    }
    Hash& add(const SentFrame& frame) {
        crypto_hash_sha256_update(&state_, &frame.size, 1);
        crypto_hash_sha256_update(&state_, frame.bytes.data(), frame.size);
        return *this;
    }
    JoinDigest digest() {
        JoinDigest out{};
        crypto_hash_sha256_final(&state_, out.data());
        sodium_memzero(&state_, sizeof state_);
        return out;
    }
    template <class Array>
    Array first() {
        const auto full = digest();
        Array out{};
        std::copy_n(full.begin(), out.size(), out.begin());
        return out;
    }

private:
    crypto_hash_sha256_state state_{};
};

using CipherNonce = std::array<std::uint8_t, crypto_aead_chacha20poly1305_IETF_NPUBBYTES>;

// One key seals one answer; the nonce only keeps the two verdicts apart.
CipherNonce cipher_nonce(JoinVerdict verdict) {
    CipherNonce nonce{};
    nonce.back() = static_cast<std::uint8_t>(verdict);
    return nonce;
}

using Associated = std::array<std::uint8_t, wire::kHeaderBytes + wire::kTokenBytes>;
Associated associated(const wire::Token& joiner) {
    Associated out{};
    wire::detail::group_header(out.data(), wire::kJoinAnswerType);
    std::copy(joiner.begin(), joiner.end(), out.begin() + wire::kHeaderBytes);
    return out;
}

static_assert(crypto_aead_chacha20poly1305_IETF_ABYTES == wire::kJoinTagBytes);
static_assert(crypto_aead_chacha20poly1305_IETF_KEYBYTES == sizeof(AnswerKey));

}  // namespace

wire::Token group_token(const IdentityKey& admin, const wire::ProbeId& probe, const wire::Salt& salt,
                        const HiddenValue& hidden) {
    return Hash(kGroupReplyDomain).add(admin).add(probe).add(salt).add(hidden).first<wire::Token>();
}

wire::Nonce join_commitment(const wire::Token& group, const wire::Token& joiner, const wire::Salt& joiner_salt,
                            const wire::JoinKey& key) {
    return Hash(kJoinCommitDomain).add(group).add(joiner).add(joiner_salt).add(key).first<wire::Nonce>();
}

wire::JoinPrefix request_hash(const SentFrame& request) {
    JoinDigest digest{};
    crypto_hash_sha256(digest.data(), request.bytes.data(), request.size);
    wire::JoinPrefix out{};
    std::copy_n(digest.begin(), out.size(), out.begin());
    return out;
}

JoinDigest join_transcript(const SentFrame& reply, const SentFrame& request, const SentFrame& check,
                           const SentFrame& reveal) {
    return Hash(kJoinTranscriptDomain).add(reply).add(request).add(check).add(reveal).digest();
}

JoinCode join_code(const JoinDigest& transcript) {
    static constexpr char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    static_assert(sizeof kAlphabet == 33);
    const auto digest = Hash(kJoinCodeDomain).add(transcript).digest();
    const std::uint32_t bits = (std::uint32_t{digest[0]} << 12U) | (std::uint32_t{digest[1]} << 4U) | (digest[2] >> 4U);
    return {kAlphabet[(bits >> 15U) & 31U], kAlphabet[(bits >> 10U) & 31U], kAlphabet[(bits >> 5U) & 31U],
            kAlphabet[bits & 31U], '\0'};
}

bool join_public_key(const wire::JoinKey& secret, wire::JoinKey& out) {
    return crypto_scalarmult_curve25519_base(out.data(), secret.data()) == 0;
}

bool join_answer_key(const wire::JoinKey& own_secret, const wire::JoinKey& peer, const JoinDigest& transcript,
                     AnswerKey& out) {
    std::array<std::uint8_t, crypto_scalarmult_curve25519_BYTES> shared{};
    std::array<std::uint8_t, crypto_kdf_hkdf_sha256_KEYBYTES> prk{};
    AnswerKey key{};
    const bool ok = crypto_scalarmult_curve25519(shared.data(), own_secret.data(), peer.data()) == 0 &&
                    sodium_is_zero(shared.data(), shared.size()) == 0 &&
                    crypto_kdf_hkdf_sha256_extract(prk.data(), transcript.data(), transcript.size(), shared.data(),
                                                   shared.size()) == 0 &&
                    crypto_kdf_hkdf_sha256_expand(key.data(), key.size(), kJoinAnswerInfo, sizeof(kJoinAnswerInfo) - 1,
                                                  prk.data()) == 0;
    if (ok) out = key;
    wipe(shared);
    wipe(prk);
    wipe(key);
    return ok;
}

bool seal_answer(const AnswerKey& key, JoinVerdict verdict, const wire::Token& joiner, const std::uint8_t* body,
                 std::size_t size, wire::JoinAnswer& out) {
    if (size > wire::kJoinBodyMaxBytes || (body == nullptr && size != 0)) return false;
    const auto nonce = cipher_nonce(verdict);
    const auto header = associated(joiner);
    wire::JoinAnswer answer{};
    answer.joiner = joiner;
    unsigned long long length = 0;
    if (crypto_aead_chacha20poly1305_ietf_encrypt(answer.sealed.data(), &length, body, size, header.data(),
                                                  header.size(), nullptr, nonce.data(), key.data()) != 0 ||
        length != size + wire::kJoinTagBytes) return false;
    answer.sealed_size = static_cast<std::uint8_t>(length);
    out = answer;
    return true;
}

bool open_answer(const AnswerKey& key, JoinVerdict verdict, const wire::JoinAnswer& answer,
                 std::array<std::uint8_t, wire::kJoinBodyMaxBytes>& body, std::size_t& size) {
    size = 0;
    if (answer.sealed_size < wire::kJoinTagBytes || answer.sealed_size > answer.sealed.size()) return false;
    const auto nonce = cipher_nonce(verdict);
    const auto header = associated(answer.joiner);
    unsigned long long length = 0;
    if (crypto_aead_chacha20poly1305_ietf_decrypt(body.data(), &length, nullptr, answer.sealed.data(),
                                                  answer.sealed_size, header.data(), header.size(), nonce.data(),
                                                  key.data()) != 0) {
        wipe(body);
        return false;
    }
    size = static_cast<std::size_t>(length);
    return true;
}

bool same_bytes(const std::uint8_t* a, const std::uint8_t* b, std::size_t size) { return sodium_memcmp(a, b, size) == 0; }
void wipe(void* bytes, std::size_t size) { sodium_memzero(bytes, size); }

}  // namespace opentrail::companion::discovery
