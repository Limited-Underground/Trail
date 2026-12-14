#pragma once
// D-295: people nearby asks the board's chat catalog and trust list who is
// behind a one-time token (DiscoveryPeerPolicy). Blocked first: a device on
// the block list, or with a Block still being finished, is blocked whatever
// else is known about it. Then trusted (DirectConversationOwner::trusted: a
// finished chat here or the trust list). A catalog that cannot be read fails
// closed: every token reads as blocked, so nothing is answered or held.
// Up to kBlocked + kConversations + kTrusted token checks per question (SHA-256
// each); the callers ask only for requests and probes that passed their own
// cheaper checks. App task only.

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

private:
    DirectConversationOwner& owner_;
};

}  // namespace opentrail::companion::discovery
