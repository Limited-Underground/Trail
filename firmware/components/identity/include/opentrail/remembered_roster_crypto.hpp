#pragma once

// I-550: the group owner reopens and verifies a stored roster for every read:
// each page the phone asks for, each look by the group messenger. The records
// must be read each time (they may have changed or ended), but checking the
// same signature over the same bytes again, about 70 ms on the board, always
// gives the same answer. This wrapper remembers answers, never records:
// - a signature that verified, by the digest of the exact signed bytes, the
//   signature and the key. Any other byte is checked in full;
// - a key found usable (its fingerprint is the key itself).
// A refusal is never remembered. RAM only, gone at restart; one app task.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/group_roster.hpp"

namespace opentrail::identity::roster {

class RememberedRosterCrypto final : public RosterCrypto {
public:
    static constexpr std::size_t kSignatures = 8;
    static constexpr std::size_t kKeys = 24;  // four groups of six members

    explicit RememberedRosterCrypto(const RosterCrypto& crypto) : crypto_(crypto) {}
    RememberedRosterCrypto(const RememberedRosterCrypto&) = delete;
    RememberedRosterCrypto& operator=(const RememberedRosterCrypto&) = delete;

    bool verify(const Signature& signature, const std::uint8_t* message, std::size_t size,
                const PublicKey& key) const override {
        Digest digest{};
        if (!crypto_.digest(message, size, digest)) return crypto_.verify(signature, message, size, key);
        for (const auto& kept : signatures_)
            if (kept.used && kept.digest == digest && kept.signature == signature && kept.key == key) return true;
        if (!crypto_.verify(signature, message, size, key)) return false;
        signatures_[next_signature_] = {true, digest, signature, key};
        next_signature_ = (next_signature_ + 1) % signatures_.size();
        return true;
    }

    bool digest(const std::uint8_t* message, std::size_t size, Digest& out) const override {
        return crypto_.digest(message, size, out);
    }

    bool fingerprint(const PublicKey& key, Fingerprint& out) const override {
        for (std::size_t i = 0; i < key_count_; ++i) {
            if (keys_[i] != key) continue;
            out = key;
            return true;
        }
        if (!crypto_.fingerprint(key, out)) return false;
        if (out == key) {
            keys_[next_key_] = key;
            next_key_ = (next_key_ + 1) % keys_.size();
            if (key_count_ < keys_.size()) ++key_count_;
        }
        return true;
    }

private:
    struct Verified {
        bool used{false};
        Digest digest{};
        Signature signature{};
        PublicKey key{};
    };
    const RosterCrypto& crypto_;
    mutable std::array<Verified, kSignatures> signatures_{};
    mutable std::array<PublicKey, kKeys> keys_{};
    mutable std::size_t next_signature_{0}, next_key_{0}, key_count_{0};
};

}  // namespace opentrail::identity::roster
