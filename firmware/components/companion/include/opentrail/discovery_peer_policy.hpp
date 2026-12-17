#pragma once
// D-296: and which contact's secret tags a request to start again
// (again_asker: one SHA-256 per trusted entry with a secret), and the secret
// for starting again with a contact (contact_secret_for).
//
// D-295: people nearby asks the board's chat catalog and trust list who is
// behind a one-time token (DiscoveryPeerPolicy). Blocked first: a device on
// the block list, or with a Block still being finished, is blocked whatever
// else is known about it. Then trusted (DirectConversationOwner::trusted: a
// finished chat here or the trust list). A catalog that cannot be read fails
// closed: every token reads as blocked, so nothing is answered or held.
// Up to kBlocked + kConversations + kTrusted token checks per question (SHA-256
// each); the callers ask only for requests and probes that passed their own
// cheaper checks. App task only.

#include <sodium/utils.h>

#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/discovery_requests.hpp"
#include "opentrail/discovery_tokens.hpp"

namespace opentrail::companion::discovery {

class ConversationPeerPolicy final : public DiscoveryPeerPolicy {
public:
    explicit ConversationPeerPolicy(DirectConversationOwner& owner) : owner_(owner) {}

    PeerStanding standing(const wire::ProbeId& probe, const wire::Salt& salt, const wire::Token& token) override {
        if (!owner_.load()) return PeerStanding::blocked;
        const auto matches = [&](const DirectIdentity& key) {
            return key != DirectIdentity{} && token_matches(key, probe, salt, token);
        };
        for (std::size_t row = 0; row < DirectConversationOwner::kBlocked; ++row)
            if (matches(owner_.blocked_peer(row))) return PeerStanding::blocked;
        for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
            const auto entry = owner_.entry(slot);
            if (entry.state == DirectEntryState::empty || !matches(entry.binding.peer)) continue;
            if (owner_.blocked(entry.binding.peer)) return PeerStanding::blocked;
            return owner_.trusted(entry.binding.peer) ? PeerStanding::trusted : PeerStanding::unknown;
        }
        if (auto* trust = owner_.trust(); trust != nullptr && trust->load()) {
            for (std::size_t i = 0; i < DirectTrust::kTrusted; ++i) {
                const auto key = trust->key(i);
                if (matches(key)) return owner_.trusted(key) ? PeerStanding::trusted : PeerStanding::unknown;
            }
        }
        return PeerStanding::unknown;
    }

    // No trust list means no such setting; an unreadable one reads as on.
    bool contacts_only() override {
        auto* trust = owner_.trust();
        if (trust == nullptr) return false;
        (void)trust->load();
        return trust->contacts_only();
    }

    std::optional<IdentityKey> contact_secret_for(const IdentityKey& peer, ContactSecret& out) {
        auto* trust = owner_.trust();
        if (trust == nullptr || !owner_.load() || !trust->load() || owner_.blocked(peer) || !owner_.trusted(peer) ||
            !trust->contains(peer) || !contact_secret(trust->mine(peer), trust->theirs(peer), out))
            return std::nullopt;
        return peer;
    }

    std::optional<ContactSecret> contact_secret_for(const IdentityKey& peer) override {
        ContactSecret secret{};
        if (!contact_secret_for(peer, secret)) return std::nullopt;
        return secret;
    }

    bool is_contact(const IdentityKey& peer) override {
        auto* trust = owner_.trust();
        return trust != nullptr && owner_.load() && trust->load() && !owner_.blocked(peer) && owner_.trusted(peer) &&
               trust->contains(peer);
    }

    std::optional<std::uint32_t> next_again_counter(const IdentityKey& peer) override {
        auto* trust = owner_.trust();
        if (!is_contact(peer)) return std::nullopt;
        return trust->next_sent(peer);
    }

    bool accept_again_counter(const IdentityKey& peer, std::uint32_t counter) override {
        auto* trust = owner_.trust();
        return is_contact(peer) && trust->accept_seen(peer, counter);
    }

    std::optional<IdentityKey> again_asker(const wire::Request& request) override {
        auto* trust = owner_.trust();
        if (trust == nullptr || !owner_.load() || !trust->load()) return std::nullopt;
        for (std::size_t i = 0; i < DirectTrust::kTrusted; ++i) {
            const auto key = trust->key(i);
            ContactSecret secret{};
            if (key == IdentityKey{} || !contact_secret_for(key, secret)) continue;
            const bool match = again_tag_matches(secret, request);
            sodium_memzero(secret.data(), secret.size());
            if (match) return key;
        }
        return std::nullopt;
    }

    // D-328 (I-415): a removed device (not blocked) whose kept secret tags this request.
    std::optional<IdentityKey> removed_asker(const wire::Request& request) override {
        auto* trust = owner_.trust();
        if (trust == nullptr || !owner_.load() || !trust->load()) return std::nullopt;
        for (std::size_t i = 0; i < DirectTrust::kTrusted; ++i) {
            const auto key = trust->key(i);
            if (key == IdentityKey{} || !trust->removed(key) || owner_.blocked(key)) continue;
            ContactSecret secret{};
            if (!contact_secret(trust->mine(key), trust->theirs(key), secret)) continue;
            const bool match = again_tag_matches(secret, request);
            sodium_memzero(secret.data(), secret.size());
            if (match) return key;
        }
        return std::nullopt;
    }
    bool accept_removed_counter(const IdentityKey& peer, std::uint32_t counter) override {
        auto* trust = owner_.trust();
        return trust != nullptr && owner_.load() && trust->load() && trust->removed(peer) && !owner_.blocked(peer) &&
               trust->accept_seen(peer, counter);
    }

private:
    DirectConversationOwner& owner_;
};

}  // namespace opentrail::companion::discovery
