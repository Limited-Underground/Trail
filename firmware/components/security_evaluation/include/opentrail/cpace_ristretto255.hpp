#pragma once
// CPace, a balanced password-authenticated key exchange, cipher suite
// CPACE-RISTR255-SHA512 of draft-irtf-cfrg-cpace-21 (April 2026), in the
// initiator-responder setting with the key confirmation of its section 10.4
// (HMAC-SHA-512). I-539 (D-272): two boards prove to each other that they know
// the same short code, and neither the code nor anything that lets a listener
// try codes offline goes on air. Every group and hash operation is libsodium's;
// tests/host/cpace_ristretto255_tests.cpp checks the draft's published vectors.

#include <sodium.h>
#include <sodium/crypto_core_ristretto255.h>
#include <sodium/crypto_scalarmult_ristretto255.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::security_evaluation::cpace {

using Point = std::array<std::uint8_t, crypto_core_ristretto255_BYTES>;
using Scalar = std::array<std::uint8_t, crypto_core_ristretto255_SCALARBYTES>;
using Hash = std::array<std::uint8_t, crypto_hash_sha512_BYTES>;
using Tag = std::array<std::uint8_t, crypto_auth_hmacsha512_BYTES>;
using WideRandom = std::array<std::uint8_t, crypto_core_ristretto255_NONREDUCEDSCALARBYTES>;

struct View {
    const std::uint8_t* data{nullptr};
    std::size_t size{0};
};
template <std::size_t N>
View view(const std::array<std::uint8_t, N>& bytes) { return {bytes.data(), N}; }

inline constexpr std::size_t kHashBlockBytes = 128;  // SHA-512 s_in_bytes
inline constexpr std::uint8_t kDsi[] = {'C', 'P', 'a', 'c', 'e', 'R', 'i', 's', 't', 'r',
                                        'e', 't', 't', 'o', '2', '5', '5'};
inline constexpr std::uint8_t kDsiIsk[] = {'C', 'P', 'a', 'c', 'e', 'R', 'i', 's', 't', 'r', 'e',
                                           't', 't', 'o', '2', '5', '5', '_', 'I', 'S', 'K'};
inline constexpr std::uint8_t kDsiMac[] = {'C', 'P', 'a', 'c', 'e', 'M', 'a', 'c'};

namespace detail {
// The draft's prepend_len: the length as unsigned LEB128, then the bytes.
inline std::size_t length_prefix(std::size_t length, std::array<std::uint8_t, 10>& out) {
    std::size_t n = 0;
    do {
        out[n] = static_cast<std::uint8_t>(length & 0x7fU);
        length >>= 7;
        if (length != 0) out[n] |= 0x80U;
        ++n;
    } while (length != 0);
    return n;
}
template <class Update>
bool lv(Update&& update, View value) {
    std::array<std::uint8_t, 10> prefix{};
    return update(prefix.data(), length_prefix(value.size, prefix)) &&
           (value.size == 0 || update(value.data, value.size));
}
class Sha512 {
public:
    Sha512() { ok_ = crypto_hash_sha512_init(&state_) == 0; }
    ~Sha512() { sodium_memzero(&state_, sizeof state_); }
    Sha512(const Sha512&) = delete;
    Sha512& operator=(const Sha512&) = delete;
    bool operator()(const std::uint8_t* data, std::size_t size) {
        return ok_ = ok_ && crypto_hash_sha512_update(&state_, data, size) == 0;
    }
    bool final(Hash& out) { return ok_ && crypto_hash_sha512_final(&state_, out.data()) == 0; }
private:
    crypto_hash_sha512_state state_{};
    bool ok_{false};
};
}  // namespace detail

// calculate_generator: hash of lv_cat(DSI, PRS, zero padding, CI, sid), mapped
// to the group. PRS is the password-related string (the code).
inline bool calculate_generator(View prs, View ci, View sid, Point& out) {
    std::array<std::uint8_t, 10> prefix{};
    const std::size_t used = detail::length_prefix(prs.size, prefix) + prs.size +
                             detail::length_prefix(sizeof kDsi, prefix) + sizeof kDsi + 1;
    const std::array<std::uint8_t, kHashBlockBytes> zeros{};
    const std::size_t padding = used < kHashBlockBytes ? kHashBlockBytes - used : 0;
    detail::Sha512 hash;
    Hash digest{};
    const bool ok = detail::lv(hash, {kDsi, sizeof kDsi}) && detail::lv(hash, prs) &&
                    detail::lv(hash, {zeros.data(), padding}) && detail::lv(hash, ci) && detail::lv(hash, sid) &&
                    hash.final(digest) && crypto_core_ristretto255_from_hash(out.data(), digest.data()) == 0;
    sodium_memzero(digest.data(), digest.size());
    return ok;
}

// scalar_mult_vfy: false for a point that does not decode and for a result
// that is the neutral element; the caller must then abort.
inline bool scalar_mult_vfy(const Scalar& scalar, const Point& point, Point& out) {
    if (crypto_scalarmult_ristretto255(out.data(), scalar.data(), point.data()) == 0 &&
        sodium_is_zero(out.data(), out.size()) == 0) return true;
    sodium_memzero(out.data(), out.size());
    return false;
}

// The intermediate session key with the initiator's message first.
inline bool intermediate_key(View sid, const Point& secret, const Point& share_a, View ad_a, const Point& share_b,
                             View ad_b, Hash& out) {
    detail::Sha512 hash;
    return detail::lv(hash, {kDsiIsk, sizeof kDsiIsk}) && detail::lv(hash, sid) && detail::lv(hash, view(secret)) &&
           detail::lv(hash, view(share_a)) && detail::lv(hash, ad_a) && detail::lv(hash, view(share_b)) &&
           detail::lv(hash, ad_b) && hash.final(out);
}

// Section 10.4: mac_key = H("CPaceMac" || sid || ISK); a party's tag is the MAC
// of the message it sent.
inline bool confirmation_tag(View sid, const Hash& isk, const Point& share, View ad, Tag& out) {
    Hash key{};
    detail::Sha512 hash;
    bool ok = hash(kDsiMac, sizeof kDsiMac) && hash(sid.data, sid.size) && hash(isk.data(), isk.size()) &&
              hash.final(key);
    crypto_auth_hmacsha512_state mac{};
    const auto update = [&mac](const std::uint8_t* data, std::size_t size) {
        return crypto_auth_hmacsha512_update(&mac, data, size) == 0;
    };
    ok = ok && crypto_auth_hmacsha512_init(&mac, key.data(), key.size()) == 0 &&
         detail::lv(update, view(share)) && detail::lv(update, ad) &&
         crypto_auth_hmacsha512_final(&mac, out.data()) == 0;
    sodium_memzero(key.data(), key.size());
    sodium_memzero(&mac, sizeof mac);
    return ok;
}

// One side of one exchange, with empty associated data. Single use: one share
// is made and one peer share is taken; its secrets are wiped on finish,
// failure and destruction.
class Party final {
public:
    Party() = default;
    ~Party() { wipe(); }
    Party(const Party&) = delete;
    Party& operator=(const Party&) = delete;

    // `random`: 64 fresh secure random bytes for the secret scalar.
    bool begin(bool initiator, View code, View channel, const std::array<std::uint8_t, 32>& sid, const WideRandom& random) {
        if (state_ != State::unused) return fail();
        initiator_ = initiator;
        sid_ = sid;
        Point generator{};
        crypto_core_ristretto255_scalar_reduce(scalar_.data(), random.data());
        const bool ok = sodium_is_zero(scalar_.data(), scalar_.size()) == 0 &&
                        calculate_generator(code, channel, view(sid_), generator) &&
                        scalar_mult_vfy(scalar_, generator, share_);
        sodium_memzero(generator.data(), generator.size());
        if (!ok) return fail();
        state_ = State::shared;
        return true;
    }
    const Point& share() const { return share_; }
    // False: the peer's share is not usable; the exchange is over.
    bool receive(const Point& peer) {
        if (state_ != State::shared) return fail();
        Point secret{};
        Hash isk{};
        const auto& a = initiator_ ? share_ : peer;
        const auto& b = initiator_ ? peer : share_;
        const bool ok = scalar_mult_vfy(scalar_, peer, secret) &&
                        intermediate_key(view(sid_), secret, a, {}, b, {}, isk) &&
                        confirmation_tag(view(sid_), isk, share_, {}, own_) &&
                        confirmation_tag(view(sid_), isk, peer, {}, expected_);
        sodium_memzero(secret.data(), secret.size());
        sodium_memzero(isk.data(), isk.size());
        sodium_memzero(scalar_.data(), scalar_.size());
        if (!ok) return fail();
        state_ = State::keyed;
        return true;
    }
    // This side's tag; proves this side knew the code.
    bool tag(Tag& out) const {
        if (state_ != State::keyed && state_ != State::proven) return false;
        out = own_;
        return true;
    }
    // Whether the peer's tag proves it knew the same code. One try.
    bool verify(const Tag& peer) {
        if (state_ != State::keyed) return fail();
        const bool ok = sodium_memcmp(peer.data(), expected_.data(), peer.size()) == 0;
        sodium_memzero(expected_.data(), expected_.size());
        state_ = ok ? State::proven : State::failed;
        return ok;
    }

private:
    enum class State : std::uint8_t { unused, shared, keyed, proven, failed };
    bool fail() {
        wipe();
        state_ = State::failed;
        return false;
    }
    void wipe() {
        sodium_memzero(scalar_.data(), scalar_.size());
        sodium_memzero(own_.data(), own_.size());
        sodium_memzero(expected_.data(), expected_.size());
    }
    State state_{State::unused};
    bool initiator_{false};
    std::array<std::uint8_t, 32> sid_{};
    Scalar scalar_{};
    Point share_{};
    Tag own_{}, expected_{};
};

}  // namespace opentrail::security_evaluation::cpace
