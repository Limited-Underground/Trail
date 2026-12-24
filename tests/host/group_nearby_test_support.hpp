#pragma once
// Shared by the groups nearby tests: real pinned libsodium behind the board's
// ports, a repeatable random source, and a blocked list.
#include "opentrail/group_nearby.hpp"
#include "opentrail/group_qr_join_conversation.hpp"

#include <sodium/crypto_core_ed25519.h>
#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
using namespace opentrail::companion::discovery;
namespace w = opentrail::protocol::discovery;
namespace r = opentrail::identity::roster;
namespace sec = opentrail::security;
using opentrail::security_evaluation::GroupQrJoinConversation;
using opentrail::security_evaluation::GroupQrJoinIdentity;
using opentrail::security_evaluation::GroupQrNoiseBinding;

const char* scenario = "setup";
unsigned groups_passed = 0;
void check(bool ok, const char* expression, int line) {
    if (ok) return;
    std::cerr << "FAIL " << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}
#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

struct Random final : sec::SecureRandomSource {
    std::uint64_t s;
    std::vector<std::array<std::uint8_t, 32>> keys;  // every 32-byte draw: the one-time secrets
    explicit Random(std::uint64_t seed) : s(seed * 0x9e3779b97f4a7c15ULL + 7) {}
    sec::EntropyState state() const override { return sec::EntropyState::ready; }
    sec::RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        for (std::size_t i = 0; i < size; ++i) {
            s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
            out[i] = static_cast<std::uint8_t>((s * 0x2545f4914f6cdd1dULL) >> 56);
        }
        if (size == 32) { keys.emplace_back(); std::copy_n(out, 32, keys.back().begin()); }
        return {sec::RandomFillError::none, size};
    }
};

struct Crypto final : r::RosterCrypto {
    bool verify(const r::Signature& sig, const std::uint8_t* p, std::size_t n, const r::PublicKey& key) const override {
        return crypto_core_ed25519_is_valid_point(key.data()) == 1 &&
               crypto_sign_verify_detached(sig.data(), p, n, key.data()) == 0;
    }
    bool digest(const std::uint8_t* p, std::size_t n, r::Digest& out) const override {
        return crypto_hash_sha256(out.data(), p, n) == 0;
    }
    bool fingerprint(const r::PublicKey& key, r::Fingerprint& out) const override {
        if (crypto_core_ed25519_is_valid_point(key.data()) != 1) return false;
        out = key;
        return true;
    }
};
const Crypto crypto;

struct Identity final : r::RosterSigner, GroupQrJoinIdentity {
    r::PublicKey key{};
    std::array<std::uint8_t, 64> secret{};
    explicit Identity(std::uint8_t tag) {
        std::array<std::uint8_t, 32> seed{};
        for (std::size_t i = 0; i < seed.size(); ++i) seed[i] = static_cast<std::uint8_t>(tag + i * 17 + 1);
        CHECK(crypto_sign_seed_keypair(key.data(), secret.data(), seed.data()) == 0);
    }
    const r::PublicKey& public_key() const override { return key; }
    bool sign(const std::uint8_t* p, std::size_t n, r::Signature& sig) const override {
        return crypto_sign_detached(sig.data(), nullptr, p, n, secret.data()) == 0;
    }
    bool begin_noise(GroupQrNoiseBinding& binding, qr::Side side, const r::PublicKey& peer,
                     const ot_noise_xk_keypair& ephemeral, const r::Digest& scope) override {
        ot_noise_xk_keypair local{};
        const bool ok = GroupQrNoiseBinding::x25519_static(secret, local) &&
                        binding.begin(side, local, peer, ephemeral, scope);
        sodium_memzero(&local, sizeof local);
        return ok;
    }
};

struct Policy final : NearbyPolicy {
    std::vector<IdentityKey> blocks, removed;
    static bool any(const std::vector<IdentityKey>& keys, const w::ProbeId& p, const w::Salt& s, const w::Token& t) {
        return std::any_of(keys.begin(), keys.end(), [&](const IdentityKey& k) { return token_matches(k, p, s, t); });
    }
    bool blocked(const w::ProbeId& p, const w::Salt& s, const w::Token& t) override { return any(blocks, p, s, t); }
    bool blocked_key(const IdentityKey& k) override {
        return std::find(blocks.begin(), blocks.end(), k) != blocks.end();
    }
    bool removed_before(GroupId, const w::ProbeId& p, const w::Salt& s, const w::Token& t) override {
        return any(removed, p, s, t);
    }
};

r::BootToken boot(std::uint8_t tag) {
    r::BootToken out{};
    out.fill(tag);
    return out;
}
}  // namespace
