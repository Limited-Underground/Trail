#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/direct_code_attempts.hpp"
#include "opentrail/discovery_peer_policy.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <map>
#include <utility>

namespace {
using namespace opentrail::companion;
using namespace opentrail::persistence;

const char* scenario = "setup";

void check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::cerr << scenario << " at line " << line << ": " << expression << '\n';
    std::exit(EXIT_FAILURE);
}

#define CHECK(value) check(static_cast<bool>(value), #value, __LINE__)

struct Kv final : PersistentKvBackend {
    enum class Fault { none, write, before_commit, after_commit, readback };
    using Blob = std::array<std::uint8_t, DirectConversationOwner::kCatalogBytes>;
    std::optional<Blob> durable, staged;
    Fault fault{Fault::none};
    unsigned commits{0};
    bool damage_readback{false};

    static bool valid(const char* partition, const char* space, const char* key) {
        return std::strcmp(partition, "ot_state") == 0 &&
            std::strcmp(space, DirectConversationOwner::kNamespace) == 0 &&
            std::strcmp(key, DirectConversationOwner::kCatalogKey) == 0;
    }

    PersistentKvBackendError read_blob(const char* partition, const char* space,
        const char* key, std::uint8_t* output, std::size_t capacity,
        std::size_t& actual_size) override {
        CHECK(valid(partition, space, key));
        actual_size = 0;
        if (!durable) return PersistentKvBackendError::not_found;
        CHECK(capacity >= durable->size());
        CHECK(output != nullptr);
        actual_size = durable->size();
        std::copy(durable->begin(), durable->end(), output);
        if (damage_readback) output[capacity - 1] ^= 1u;
        return PersistentKvBackendError::none;
    }

    PersistentKvBackendError write_blob(const char* partition, const char* space,
        const char* key, const std::uint8_t* data, std::size_t size) override {
        CHECK(valid(partition, space, key));
        CHECK(!staged);
        CHECK(data && size == Blob{}.size());
        if (fault == Fault::write) return PersistentKvBackendError::io_failure;
        staged.emplace();
        std::copy_n(data, size, staged->begin());
        return PersistentKvBackendError::none;
    }

    PersistentKvBackendError erase_key(const char*, const char*, const char*) override {
        CHECK(false); // Retain the catalog sequence when releasing a record.
        return PersistentKvBackendError::invalid_argument;
    }

    PersistentKvBackendError commit(const char* partition, const char* space) override {
        CHECK(valid(partition, space, DirectConversationOwner::kCatalogKey));
        CHECK(staged);
        ++commits;
        if (fault == Fault::before_commit) return PersistentKvBackendError::io_failure;
        durable = staged;
        staged.reset();
        if (fault == Fault::after_commit) return PersistentKvBackendError::io_failure;
        damage_readback = fault == Fault::readback;
        return PersistentKvBackendError::none;
    }

    void restart() {
        staged.reset();
        fault = Fault::none;
        damage_readback = false;
    }
};

struct Pairing final : DirectPairingPort {
    SelectedEnrollmentRequest pending{};
    std::optional<DirectBinding> review;
    std::map<DirectIdentity, std::uint64_t> sessions;
    bool route{true};
    bool peer_vote{false};
    bool local_vote{false};
    const Pairing* peer{nullptr};
    DirectIdentity identity{};
    unsigned votes{0};
    unsigned cancellations{0};
    bool scope_retirement_available{true};
    std::optional<std::pair<std::size_t, DirectBinding>> retired_scope;
    // I-413: the replacement the owner announced (old, new) and whether the
    // old scope was still unretired then.
    std::optional<std::pair<DirectBinding, DirectBinding>> replaced;
    bool replaced_before_retire{false};
    void replacing(const DirectBinding& old_binding, const DirectBinding& fresh) override {
        replaced = {old_binding, fresh};
        replaced_before_retire = !retired_scope || !(retired_scope->second == old_binding);
    }

    bool matches(const SelectedEnrollmentRequest& request) const {
        return pending.exchange_id != 0 && pending.exchange_id == request.exchange_id &&
            pending.delivery_token == request.delivery_token &&
            pending.connection_handle == request.connection_handle &&
            pending.authority.session_nonce == request.authority.session_nonce &&
            pending.pairing_code == request.pairing_code && pending.role == request.role &&
            pending.admitted_ms == request.admitted_ms && pending.deadline_ms == request.deadline_ms;
    }

    std::optional<std::size_t> slot;

    bool begin(const SelectedEnrollmentRequest& request, std::size_t reserved) override {
        if (!route) return false;
        pending = request;
        slot = reserved;
        local_vote = false;
        return true;
    }

    // Synthetic F5 evidence is only issued for the same code, opposite roles
    // and reciprocal, reviewed identities in one direct scope.
    bool linked_attempt() const {
        return peer && review && peer->review && peer->pending.exchange_id &&
            pending.pairing_code == peer->pending.pairing_code &&
            pending.role != peer->pending.role &&
            review->scope == peer->review->scope && review->peer == peer->identity &&
            peer->review->peer == identity;
    }

    std::optional<DirectBinding> reviewed(const SelectedEnrollmentRequest& request) override {
        return matches(request) && (!peer || linked_attempt()) ? review : std::nullopt;
    }

    bool commit_local_vote(const SelectedEnrollmentRequest& request,
                           const DirectBinding& binding) override {
        if (!matches(request) || !review || !(*review == binding)) return false;
        ++votes;
        local_vote = true;
        return true;
    }

    bool peer_committed(const SelectedEnrollmentRequest& request,
                        const DirectBinding& binding) override {
        return matches(request) && review && *review == binding &&
            (peer ? linked_attempt() && peer->local_vote : peer_vote);
    }

    bool attempt_failed{false};
    bool failed(const SelectedEnrollmentRequest& request) override {
        return attempt_failed && matches(request);
    }
    // I-414: the pairing tells the other board of a Decline (decline_sent),
    // and an attempt the other board declined (peer_declined).
    bool can_decline{false}, decline_sent{false}, peer_declined{false};
    bool decline(const SelectedEnrollmentRequest& request) override {
        if (!can_decline || !matches(request)) return false;
        decline_sent = true;
        return true;
    }
    bool declined(const SelectedEnrollmentRequest& request) override {
        return peer_declined && matches(request);
    }
    // I-539
    DirectCodeOutcome outcome{DirectCodeOutcome::none};
    bool attempt_allowed{true};
    DirectCodeOutcome code_outcome(const SelectedEnrollmentRequest& request) override {
        return matches(request) ? outcome : DirectCodeOutcome::none;
    }
    bool code_attempt_allowed() override { return attempt_allowed; }

    void cancel(const SelectedEnrollmentRequest& request) override {
        if (matches(request)) {
            ++cancellations;
            pending = {};
            local_vote = false;
        }
    }

    bool retire_scope(std::size_t slot, const DirectBinding& binding) override {
        if (!scope_retirement_available) return false;
        retired_scope = {slot, binding};
        sessions.erase(binding.scope);
        return true;
    }

    std::uint64_t ready_session(const DirectBinding& binding) const override {
        const auto found = sessions.find(binding.scope);
        return found == sessions.end() ? 0 : found->second;
    }
};

struct Packets final : DirectPacketPort {
    std::map<DirectIdentity, std::uint64_t> claims;
    bool retirement_available{true};
    unsigned retired{0};
    // I-288: a stepped claim takes claim_writes durable writes, one per call
    // (preparing, lane erases, ready); `claiming` is its RAM progress.
    bool stepped{false};
    unsigned claim_writes{3};
    unsigned durable{0};
    std::map<DirectIdentity, std::pair<std::uint64_t, unsigned>> claiming;

    bool claim(const DirectIdentity& scope, std::uint64_t generation) override {
        if (generation == 0 || claims.count(scope)) return false;
        return claims.emplace(scope, generation).second;
    }

    DirectClaimStep claim_step(const DirectIdentity& scope, std::uint64_t generation) override {
        if (!stepped) return DirectPacketPort::claim_step(scope, generation);
        if (generation == 0 || claims.count(scope)) return DirectClaimStep::failed;
        auto found = claiming.find(scope);
        if (found == claiming.end() || found->second.first != generation) {
            found = claiming.insert_or_assign(scope, std::pair<std::uint64_t, unsigned>{generation, 0}).first;
        }
        if (found->second.second < claim_writes) {
            ++found->second.second;
            ++durable;
            return DirectClaimStep::pending;
        }
        claiming.erase(found);
        claims.emplace(scope, generation);
        return DirectClaimStep::done;
    }

    bool quiesce_and_retire(const DirectIdentity& scope, std::uint64_t generation) override {
        if (!retirement_available) return false;
        if (stepped) {
            ++durable;
            const auto half = claiming.find(scope);
            if (half != claiming.end() && half->second.first == generation) claiming.erase(half);
        }
        const auto found = claims.find(scope);
        if (found == claims.end()) return true;
        if (found->second != generation) return false;
        claims.erase(found);
        ++retired;
        return true;
    }
};

// D-295: the trust record's own store (default NVS on the board).
struct TrustStore final : DirectTrustStorage {
    std::optional<std::array<std::uint8_t, DirectTrust::kRecordBytes>> durable;
    bool fail_save{false}, fail_load{false};
    unsigned saves{0};
    Load load(std::uint8_t* out, std::size_t size) override {
        CHECK(size == DirectTrust::kRecordBytes);
        if (fail_load) return Load::failed;
        if (!durable) return Load::absent;
        std::copy(durable->begin(), durable->end(), out);
        return Load::present;
    }
    bool save(const std::uint8_t* bytes, std::size_t size) override {
        CHECK(size == DirectTrust::kRecordBytes);
        if (fail_save) return false;
        durable.emplace();
        std::copy_n(bytes, size, durable->begin());
        ++saves;
        return true;
    }
};

DirectBinding contact(std::uint8_t peer, std::uint8_t scope = 1) {
    DirectBinding binding{};
    binding.peer[0] = peer;
    binding.scope[0] = peer;
    binding.scope[1] = scope;
    return binding;
}

// I-538: the ended chats' own record (default NVS on the board).
struct EndedStore final : DirectEndedChatsStorage {
    std::optional<std::array<std::uint8_t, DirectEndedChats::kRecordBytes>> durable;
    bool fail_save{false}, fail_load{false}, cut{false};
    unsigned saves{0};
    Load load(std::uint8_t* out, std::size_t size) override {
        CHECK(size == DirectEndedChats::kRecordBytes);
        if (fail_load) return Load::failed;
        if (!durable) return Load::absent;
        std::copy(durable->begin(), durable->end(), out);
        return Load::present;
    }
    bool save(const std::uint8_t* bytes, std::size_t size) override {
        CHECK(size == DirectEndedChats::kRecordBytes);
        if (fail_save) return false;
        durable.emplace();
        std::copy_n(bytes, size, durable->begin());
        ++saves;
        return !cut;  // cut: written, but the board stops before it knows
    }
};

// I-538: what the radio side would say about each chat's sharing.
struct Shares final : DirectSharePort {
    std::map<DirectIdentity, bool> needed, known;
    unsigned ended{0};
    bool link_needed(std::size_t, const DirectBinding& b) override { return needed[b.scope]; }
    bool known_to_share(std::size_t, const DirectBinding& b) override { return known[b.scope]; }
    void chat_ended(std::size_t, const DirectBinding&) override { ++ended; }
};

struct Fixture {
    EndedStore ended_store;
    Shares shares;
    std::optional<DirectEndedChats> ended;
    Kv storage;
    Pairing pairing;
    Packets packets;
    TrustStore trust_store;
    std::optional<DirectTrust> trust;
    std::optional<DirectConversationOwner> owner;
    DeviceNameAuthority authority{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 100};
    std::uint32_t exchange{0};
    static constexpr std::uint16_t handle = 9;
    CompanionEnrollmentRole role{CompanionEnrollmentRole::initiator};

    Fixture() {
        trust.emplace(trust_store);
        owner.emplace(storage, pairing, packets);
        owner->bind_trust(&*trust);
        ended.emplace(ended_store);
        owner->bind_ended(&*ended, &shares);
        CHECK(owner->load());
    }

    DirectResult begin(std::uint32_t code = 123456, bool people_nearby = false) {
        ++authority.now_ms;
        ++exchange;
        return owner->begin(authority, handle, exchange, exchange, role, code, people_nearby);
    }

    SelectedEnrollmentRequest review(const DirectBinding& binding, bool people_nearby = false) {
        pairing.review = binding;
        pairing.peer_vote = false;
        CHECK(begin(123456, people_nearby) == DirectResult::ok);
        const auto request = owner->request();
        CHECK(request.pairing_code == 123456 && request.role == role);
        CHECK(pairing.matches(request));
        return request;
    }

    void accept(const DirectBinding& binding) {
        const auto request = review(binding);
        CHECK(owner->accept(authority, request) == DirectResult::ok);
        pairing.peer_vote = true;
        CHECK(owner->finish(authority, request) == DirectResult::ok);
    }

    void restart() {
        owner.reset();
        storage.restart();
        pairing.pending = {};
        pairing.review.reset();
        pairing.peer_vote = false;
        trust.emplace(trust_store);
        owner.emplace(storage, pairing, packets);
        owner->bind_trust(&*trust);
        ended_store.cut = false;
        ended.emplace(ended_store);
        owner->bind_ended(&*ended, &shares);
        CHECK(owner->load());
        ++authority.context.runtime;
        ++authority.context.session_nonce;
    }
};

void route_and_review_are_not_consent() {
    Fixture f;
    CHECK(f.begin(0) != DirectResult::ok);
    CHECK(f.begin(1000000) != DirectResult::ok);
    f.pairing.route = false;
    CHECK(f.begin() != DirectResult::ok);
    f.pairing.route = true;
    CHECK(f.begin() == DirectResult::ok);
    CHECK(f.owner->accept(f.authority, f.owner->request()) != DirectResult::ok);
    CHECK(f.pairing.votes == 0 && f.storage.commits == 0 && f.packets.claims.empty());
}

void consent_and_peer_proof_precede_traffic() {
    Fixture f;
    const auto binding = contact(1);
    const auto request = f.review(binding);
    f.pairing.sessions[binding.scope] = 1;
    CHECK(f.owner->activate(binding) != DirectResult::ok);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    CHECK(f.storage.commits > 0 && f.pairing.votes == 1);
    CHECK(f.owner->activate(binding) != DirectResult::ok);
    CHECK(f.owner->send_generation(binding) == 0);
    CHECK(f.owner->finish(f.authority, request) != DirectResult::ok);
    CHECK(f.packets.claims.empty());

    f.pairing.peer_vote = true;
    f.pairing.review = contact(2);
    CHECK(f.owner->finish(f.authority, request) != DirectResult::ok);
    f.pairing.review = binding;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->send_generation(binding) == 0);
    CHECK(f.owner->activate(binding) == DirectResult::ok);
    const auto generation = f.owner->send_generation(binding);
    CHECK(generation != 0 && f.packets.claims.at(binding.scope) == generation);
    CHECK(f.owner->send_generation(contact(1, 2)) == 0);
    auto another_peer = binding;
    another_peer.peer[0] = 2;
    CHECK(f.owner->send_generation(another_peer) == 0);
}

void paired_owners_require_both_votes() {
    for (const bool decline : {false, true}) {
        Fixture initiator;
        Fixture responder;
        responder.authority.context.owner = 12;
        responder.role = CompanionEnrollmentRole::responder;
        const auto initiator_binding = contact(2);
        auto responder_binding = contact(1);
        responder_binding.scope = initiator_binding.scope;
        initiator.pairing.peer = &responder.pairing;
        responder.pairing.peer = &initiator.pairing;
        initiator.pairing.identity = responder_binding.peer;
        responder.pairing.identity = initiator_binding.peer;
        initiator.pairing.review = initiator_binding;
        responder.pairing.review = responder_binding;

        CHECK(initiator.begin() == DirectResult::ok);
        CHECK(responder.begin() == DirectResult::ok);
        const auto invite = initiator.owner->request();
        const auto join = responder.owner->request();
        CHECK(invite.pairing_code == join.pairing_code);
        CHECK(invite.role == CompanionEnrollmentRole::initiator);
        CHECK(join.role == CompanionEnrollmentRole::responder);
        CHECK(initiator.owner->finish(initiator.authority, invite) != DirectResult::ok);
        CHECK(responder.owner->finish(responder.authority, join) != DirectResult::ok);
        CHECK(initiator.owner->accept(initiator.authority, invite) == DirectResult::ok);
        CHECK(initiator.owner->finish(initiator.authority, invite) != DirectResult::ok);
        CHECK(responder.owner->finish(responder.authority, join) != DirectResult::ok);
        CHECK(initiator.owner->send_generation(initiator_binding) == 0);
        CHECK(responder.owner->send_generation(responder_binding) == 0);

        if (decline) {
            CHECK(responder.owner->decline(responder.authority, join) == DirectResult::ok);
            CHECK(initiator.owner->finish(initiator.authority, invite) != DirectResult::ok);
            CHECK(initiator.owner->activate(initiator_binding) != DirectResult::ok);
            CHECK(responder.owner->activate(responder_binding) != DirectResult::ok);
            CHECK(responder.storage.commits == 0);
            continue;
        }

        CHECK(responder.owner->accept(responder.authority, join) == DirectResult::ok);
        CHECK(initiator.owner->finish(initiator.authority, invite) == DirectResult::ok);
        CHECK(responder.owner->finish(responder.authority, join) == DirectResult::ok);
        CHECK(initiator.owner->activate(initiator_binding) != DirectResult::ok);
        CHECK(responder.owner->activate(responder_binding) != DirectResult::ok);
        // The direct catalog still needs fresh traffic evidence from F5.
        initiator.pairing.sessions[initiator_binding.scope] = 1;
        responder.pairing.sessions[responder_binding.scope] = 1;
        CHECK(initiator.owner->activate(initiator_binding) == DirectResult::ok);
        CHECK(responder.owner->activate(responder_binding) == DirectResult::ok);
        CHECK(initiator.owner->send_generation(initiator_binding) != 0);
        CHECK(responder.owner->send_generation(responder_binding) != 0);
    }
}

void stale_actions_decline_and_expiry() {
    Fixture f;
    const auto binding = contact(1);
    const auto old = f.review(binding);
    CHECK(f.owner->decline(f.authority, old) == DirectResult::ok);
    CHECK(f.pairing.cancellations == 1);
    CHECK(f.owner->accept(f.authority, old) != DirectResult::ok);
    CHECK(f.owner->begin(f.authority, old.connection_handle, old.delivery_token,
                         old.exchange_id, old.role, old.pairing_code) == DirectResult::stale);
    const auto fresh = f.review(binding);
    auto stranger = fresh;
    ++stranger.authority.session_nonce;
    CHECK(f.owner->accept(f.authority, stranger) != DirectResult::ok);
    CHECK(f.owner->finish(f.authority, old) != DirectResult::ok);
    CHECK(f.owner->request().exchange_id == fresh.exchange_id);
    f.authority.now_ms = fresh.deadline_ms;
    CHECK(f.owner->accept(f.authority, fresh) != DirectResult::ok);
    CHECK(f.pairing.votes == 0 && f.storage.commits == 0);

    const auto attached = f.review(binding);
    ++f.authority.context.transport_generation;
    f.owner->observe(f.authority, Fixture::handle);
    CHECK(f.owner->accept(f.authority, attached) != DirectResult::ok);
    CHECK(f.owner->finish(f.authority, attached) != DirectResult::ok);
    CHECK(f.owner->send_generation(binding) == 0);
}

// I-414 (D-323): Decline goes to the other board through the pairing, which
// ends by itself after; the asking board's phone reads "declined", not a
// failure, at its next review or finish.
void a_decline_reaches_the_other_board() {
    Fixture f;
    const auto binding = contact(1);
    // This board declines: the pairing tells the other board; the request
    // stays with it until the attempt ended, and gives nothing more.
    f.pairing.can_decline = true;
    const auto request = f.review(binding);
    CHECK(f.owner->decline(f.authority, request) == DirectResult::ok);
    CHECK(f.pairing.decline_sent && f.pairing.cancellations == 0 && f.owner->request().exchange_id == request.exchange_id);
    DirectBinding out{};
    CHECK(f.owner->review(f.authority, out) == DirectResult::stale);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::stale);
    CHECK(f.owner->decline(f.authority, request) == DirectResult::stale);
    CHECK(f.begin() == DirectResult::busy);  // the attempt is still telling the other board
    f.pairing.attempt_failed = true;          // it ended
    CHECK(f.begin() == DirectResult::ok && f.pairing.cancellations == 1);
    f.pairing.attempt_failed = false;
    f.pairing.can_decline = false;  // a pairing that cannot tell: cancelled as before
    CHECK(f.owner->decline(f.authority, f.owner->request()) == DirectResult::ok && f.pairing.cancellations == 2);
    // The other board declined: review says so (and the request ends).
    (void)f.review(binding);
    f.pairing.attempt_failed = true;
    f.pairing.peer_declined = true;
    CHECK(f.owner->review(f.authority, out) == DirectResult::declined);
    CHECK(f.owner->review(f.authority, out) == DirectResult::stale);
    // After this board's vote: finish says so, and no chat is listed.
    f.pairing.attempt_failed = false;
    f.pairing.peer_declined = false;
    const auto voted = f.review(binding);
    CHECK(f.owner->accept(f.authority, voted) == DirectResult::ok);
    f.pairing.attempt_failed = true;
    f.pairing.peer_declined = true;
    CHECK(f.owner->finish(f.authority, voted) == DirectResult::declined);
    CHECK(f.owner->send_generation(binding) == 0);
    // A failure that is not a Decline still reads refused.
    f.pairing.attempt_failed = false;
    f.pairing.peer_declined = false;

    (void)f.review(contact(2));
    f.pairing.attempt_failed = true;
    CHECK(f.owner->review(f.authority, out) == DirectResult::refused);
}

// I-539: a chat by code ends with what the boards found out about the code,
// and none starts after too many wrong ones.
void a_code_that_was_not_proven() {
    Fixture f;
    DirectBinding out{};
    const auto binding = contact(1);
    // A wrong code ends the request; nothing was offered or stored.
    CHECK(f.begin() == DirectResult::ok);
    CHECK(f.owner->review(f.authority, out) == DirectResult::busy);
    f.pairing.outcome = DirectCodeOutcome::wrong_code;
    f.pairing.attempt_failed = true;
    CHECK(f.owner->review(f.authority, out) == DirectResult::wrong_code);
    CHECK(f.owner->review(f.authority, out) == DirectResult::stale && f.storage.commits == 0);
    // After this board's vote.
    f.pairing.attempt_failed = false;
    f.pairing.outcome = DirectCodeOutcome::none;
    const auto voted = f.review(binding);
    CHECK(f.owner->accept(f.authority, voted) == DirectResult::ok);
    f.pairing.attempt_failed = true;
    f.pairing.outcome = DirectCodeOutcome::wrong_code;
    CHECK(f.owner->finish(f.authority, voted) == DirectResult::wrong_code);
    CHECK(f.owner->send_generation(binding) == 0);
    // Older firmware with this code: said only when the time is over.
    f.pairing.attempt_failed = false;
    f.pairing.review.reset();
    f.pairing.outcome = DirectCodeOutcome::other_needs_update;
    CHECK(f.begin() == DirectResult::ok);
    CHECK(f.owner->review(f.authority, out) == DirectResult::busy);
    f.authority.now_ms = f.owner->request().deadline_ms;
    CHECK(f.owner->review(f.authority, out) == DirectResult::other_needs_update);
    // Or when the attempt itself ended first.
    CHECK(f.begin() == DirectResult::ok);
    f.pairing.attempt_failed = true;
    CHECK(f.owner->review(f.authority, out) == DirectResult::other_needs_update);
    f.pairing.attempt_failed = false;
    f.pairing.outcome = DirectCodeOutcome::none;
    // Too many wrong codes: nothing is admitted until the board allows it.
    f.pairing.attempt_allowed = false;
    CHECK(f.begin() == DirectResult::try_later);
    CHECK(f.owner->review(f.authority, out) == DirectResult::stale);
    f.pairing.attempt_allowed = true;
    CHECK(f.begin() == DirectResult::ok);
    // The limit is on new attempts, not on the one running.
    f.pairing.attempt_allowed = false;
    CHECK(f.begin() == DirectResult::busy);
}

void five_wrong_codes_in_half_an_hour() {
    DirectCodeAttempts attempts;
    constexpr auto window = DirectCodeAttempts::kWindowMs;
    for (std::uint64_t i = 0; i < 5; ++i) {
        CHECK(attempts.allowed(1000 + i * 60000));
        attempts.spent(1000 + i * 60000);
    }
    CHECK(!attempts.allowed(1000 + 4 * 60000) && !attempts.allowed(1000 + window - 1));
    CHECK(!attempts.allowed(0));  // a clock that went back opens nothing
    CHECK(attempts.allowed(1000 + window));  // the first is half an hour old
    attempts.spent(1000 + window);
    CHECK(!attempts.allowed(1000 + window) && attempts.allowed(61000 + window));
    // One that was already running may still count after the limit.
    attempts.spent(1000 + window);
    CHECK(!attempts.allowed(61000 + window) && attempts.allowed(1000 + 2 * window));
}

void interrupted_acceptance_keeps_traffic_closed() {
    for (const auto fault : {Kv::Fault::write, Kv::Fault::before_commit,
                             Kv::Fault::after_commit, Kv::Fault::readback}) {
        Fixture f;
        const auto binding = contact(1);
        const auto request = f.review(binding);
        f.storage.fault = fault;
        CHECK(f.owner->accept(f.authority, request) != DirectResult::ok);
        f.pairing.peer_vote = true;
        f.pairing.sessions[binding.scope] = 1;
        CHECK(f.owner->finish(f.authority, request) != DirectResult::ok);
        CHECK(f.owner->activate(binding) != DirectResult::ok);
        CHECK(f.owner->send_generation(binding) == 0 && f.packets.claims.empty());
        f.restart();
        CHECK(f.owner->send_generation(binding) == 0);
        CHECK(f.owner->activate(binding) != DirectResult::ok);
    }
}

void retained_consent_needs_fresh_session() {
    Fixture f;
    const auto binding = contact(1);
    f.accept(binding);
    CHECK(f.owner->activate(binding) != DirectResult::ok);
    f.pairing.sessions[binding.scope] = 10;
    CHECK(f.owner->activate(binding) == DirectResult::ok);
    const auto original = f.owner->send_generation(binding);
    CHECK(original != 0);

    f.restart();
    CHECK(f.owner->send_generation(binding) == 0);
    CHECK(f.owner->activate(binding) != DirectResult::ok);
    f.pairing.sessions[binding.scope] = 11;
    CHECK(f.owner->activate(binding) == DirectResult::ok);
    const auto fresh = f.owner->send_generation(binding);
    CHECK(fresh > original && f.packets.claims.at(binding.scope) == fresh);
    f.pairing.sessions.erase(binding.scope);
    CHECK(f.owner->send_generation(binding) == 0);
}

void retirement_is_exact_and_persistent() {
    Fixture f;
    const auto ending = contact(1);
    const auto other = contact(2);
    f.accept(ending);
    f.accept(other);
    f.pairing.sessions[ending.scope] = 10;
    f.pairing.sessions[other.scope] = 10;
    CHECK(f.owner->activate(ending) == DirectResult::ok);
    CHECK(f.owner->activate(other) == DirectResult::ok);
    const auto other_generation = f.owner->send_generation(other);
    CHECK(other_generation != 0);
    CHECK(f.owner->end(contact(1, 2)) != DirectResult::ok);
    CHECK(f.owner->send_generation(ending) != 0);

    f.packets.retirement_available = false;
    CHECK(f.owner->end(ending) != DirectResult::ok);
    CHECK(f.owner->send_generation(ending) == 0);
    CHECK(f.packets.claims.count(ending.scope) == 1);
    f.packets.retirement_available = true;
    CHECK(f.owner->end(ending) == DirectResult::ok);
    CHECK(f.packets.claims.count(ending.scope) == 0);
    CHECK(f.owner->send_generation(other) == other_generation);
    CHECK(!f.owner->blocked(ending.peer));
    CHECK(f.owner->activate(ending) != DirectResult::ok);

    const auto successor = contact(1, 2);
    f.accept(successor);
    f.pairing.sessions[successor.scope] = 1;
    CHECK(f.owner->activate(successor) == DirectResult::ok);
    CHECK(f.owner->block(successor) == DirectResult::ok);
    CHECK(f.packets.claims.count(successor.scope) == 0);
    CHECK(f.owner->blocked(successor.peer));
    CHECK(f.owner->send_generation(successor) == 0);
    CHECK(f.owner->send_generation(other) == other_generation);

    f.restart();
    const auto new_scope = contact(1, 3);
    CHECK(f.owner->blocked(successor.peer));
    const auto blocked_request = f.review(new_scope);
    CHECK(f.owner->accept(f.authority, blocked_request) == DirectResult::blocked);
    CHECK(f.owner->unblock(successor.peer) == DirectResult::ok);
    CHECK(!f.owner->blocked(successor.peer));
    CHECK(f.owner->activate(successor) != DirectResult::ok);
    CHECK(f.owner->finish(f.authority, blocked_request) != DirectResult::ok);
    f.accept(new_scope);
    CHECK(f.owner->activate(new_scope) != DirectResult::ok);
}

void interrupted_retirement_reconciles_on_restart() {
    Fixture f;
    const auto binding = contact(1);
    f.accept(binding);
    f.pairing.sessions[binding.scope] = 1;
    CHECK(f.owner->activate(binding) == DirectResult::ok);
    f.packets.retirement_available = false;
    CHECK(f.owner->block(binding) != DirectResult::ok);
    CHECK(f.owner->send_generation(binding) == 0);
    CHECK(f.packets.claims.count(binding.scope) == 1);

    f.packets.retirement_available = true;
    f.restart();
    CHECK(f.packets.claims.count(binding.scope) == 0);
    CHECK(f.owner->blocked(binding.peer));
    CHECK(f.owner->send_generation(binding) == 0);
    CHECK(f.owner->activate(binding) != DirectResult::ok);

    Fixture ambiguous;
    ambiguous.accept(binding);
    ambiguous.pairing.sessions[binding.scope] = 1;
    CHECK(ambiguous.owner->activate(binding) == DirectResult::ok);
    ambiguous.storage.fault = Kv::Fault::after_commit;
    CHECK(ambiguous.owner->block(binding) != DirectResult::ok);
    CHECK(ambiguous.owner->send_generation(binding) == 0);
    CHECK(ambiguous.packets.claims.empty());
    ambiguous.restart();
    CHECK(ambiguous.owner->blocked(binding.peer));
    CHECK(ambiguous.owner->activate(binding) != DirectResult::ok);
}

void accept_uses_the_slot_reserved_at_begin() {
    Fixture f;
    const auto first = contact(1), second = contact(2);
    f.pairing.review = first;
    CHECK(f.begin() == DirectResult::ok && f.pairing.slot == 0u);
    CHECK(f.owner->accept(f.authority, f.owner->request()) == DirectResult::ok);
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, f.owner->request()) == DirectResult::ok);
    f.pairing.peer_vote = false;
    // The second attempt's pairing writes into slot 1. Slot 0 frees up before
    // accept; the conversation still lands where its records are.
    const auto request = f.review(second);
    CHECK(f.pairing.slot == 1u);
    CHECK(f.owner->end(first) == DirectResult::ok);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->scope_slot(second) == 1u);
    // A declined attempt releases its reservation; the next one reserves again.
    CHECK(f.begin() == DirectResult::busy);  // second attempt still pending
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    const auto third = f.review(contact(3));
    CHECK(f.pairing.slot == 0u);
    CHECK(f.owner->decline(f.authority, third) == DirectResult::ok);
    const auto fourth = f.review(contact(4));
    CHECK(f.pairing.slot == 0u);
    CHECK(f.owner->accept(f.authority, fourth) == DirectResult::ok);
    CHECK(f.owner->scope_slot(contact(4)) == 0u);
}
void capacity_reuses_ended_slots_and_preserves_blocks() {
    Fixture full;
    std::uint64_t previous_generation = 0;
    for (std::size_t i = 1; i <= DirectConversationOwner::kConversations; ++i) {
        const auto binding = contact(static_cast<std::uint8_t>(i));
        full.accept(binding);
        CHECK(full.owner->scope_slot(binding) == i - 1);
        CHECK(!full.owner->traffic_grant(binding));
        full.pairing.sessions[binding.scope] = 1;
        CHECK(full.owner->activate(binding) == DirectResult::ok);
        const auto generation = full.owner->send_generation(binding);
        CHECK(generation > previous_generation);
        previous_generation = generation;
    }
    CHECK(full.packets.claims.size() == DirectConversationOwner::kConversations);
    const auto ninth = contact(99);
    // A full board refuses at the code step, before any radio work.
    full.pairing.review = ninth;
    const auto begins = full.pairing.slot;
    CHECK(full.begin() == DirectResult::full);
    CHECK(full.pairing.slot == begins && !full.owner->request().exchange_id);
    CHECK(full.owner->end(contact(1)) == DirectResult::ok);
    full.accept(ninth);
    CHECK(full.owner->scope_slot(ninth) == 0);
    full.pairing.sessions[ninth.scope] = 1;
    CHECK(full.owner->activate(ninth) == DirectResult::ok);
    CHECK(full.owner->send_generation(ninth) > previous_generation);
    CHECK(full.owner->send_generation(contact(1)) == 0);
    CHECK(full.packets.claims.size() == DirectConversationOwner::kConversations);

    Fixture blocks;
    for (std::size_t i = 1; i <= DirectConversationOwner::kBlocked; ++i) {
        const auto binding = contact(static_cast<std::uint8_t>(i));
        blocks.accept(binding);
        CHECK(blocks.owner->block(binding) == DirectResult::ok);
    }
    const auto newest = contact(99);
    blocks.accept(newest);
    CHECK(blocks.owner->block(newest) == DirectResult::full);
    for (std::size_t i = 1; i <= DirectConversationOwner::kBlocked; ++i)
        CHECK(blocks.owner->blocked(contact(static_cast<std::uint8_t>(i)).peer));
    CHECK(blocks.owner->unblock(contact(1).peer) == DirectResult::ok);
    CHECK(blocks.owner->block(newest) == DirectResult::ok);
    blocks.restart();
    CHECK(!blocks.owner->blocked(contact(1).peer));
    CHECK(blocks.owner->blocked(newest.peer));
}

void scope_clear_precedes_slot_reuse() {
    Fixture f;
    const auto first = contact(1);
    const auto neighbor = contact(2);
    f.accept(first);
    f.accept(neighbor);
    f.pairing.sessions[first.scope] = 3;
    f.pairing.sessions[neighbor.scope] = 5;
    CHECK(f.owner->activate(first) == DirectResult::ok);
    CHECK(f.owner->activate(neighbor) == DirectResult::ok);

    const auto grant = f.owner->traffic_grant(first);
    CHECK(grant && grant->slot == 0 && grant->session == 3 &&
          grant->generation == f.owner->send_generation(first));
    CHECK(!f.owner->traffic_grant(contact(1, 2)));

    f.pairing.scope_retirement_available = false;
    CHECK(f.owner->block(first) == DirectResult::unavailable);
    CHECK(!f.owner->traffic_grant(first) && !f.owner->scope_slot(first));
    CHECK(f.packets.claims.count(first.scope) == 0);
    const auto neighbor_grant = f.owner->traffic_grant(neighbor);
    CHECK(neighbor_grant && neighbor_grant->slot == 1);
    f.accept(contact(3));
    CHECK(f.owner->scope_slot(contact(3)) == 2);

    f.pairing.scope_retirement_available = true;
    f.restart();
    CHECK(f.pairing.retired_scope && f.pairing.retired_scope->first == 0 &&
          f.pairing.retired_scope->second == first);
    CHECK(f.owner->blocked(first.peer));
    CHECK(f.owner->scope_slot(neighbor) == 1);
    CHECK(!f.owner->traffic_grant(neighbor));
    f.accept(contact(4));
    CHECK(f.owner->scope_slot(contact(4)) == 0);
}

void catalog_migrates_earlier_rows_once() {
    Fixture f;
    const auto blocked = contact(1);
    const auto retained = contact(2);
    f.accept(blocked);
    f.accept(retained);
    CHECK(f.owner->block(blocked) == DirectResult::ok);
    constexpr std::size_t header = 16;
    constexpr std::size_t row = 81;
    auto& old = *f.storage.durable;
    old[3] = '1';
    std::swap_ranges(old.begin() + header, old.begin() + header + row,
                     old.begin() + header + 8 * row);
    std::swap_ranges(old.begin() + header + row, old.begin() + header + 2 * row,
                     old.begin() + header + 11 * row);
    const auto before = f.storage.commits;
    f.restart();
    CHECK(f.storage.commits == before + 1 && (*f.storage.durable)[3] == '2');
    CHECK(f.owner->blocked(blocked.peer));
    CHECK(f.owner->scope_slot(retained) == 0);
    f.accept(contact(3));
    CHECK(f.owner->scope_slot(contact(3)) == 1);
    const auto migrated = f.storage.commits;
    f.restart();
    CHECK(f.storage.commits == migrated);
    CHECK(f.owner->scope_slot(retained) == 0 && f.owner->scope_slot(contact(3)) == 1);
}

void unwanted_invitation_can_be_blocked_before_consent() {
    // I-105: Block names only the peer the pending authenticated attempt reviewed.
    Fixture f;
    const auto stranger = contact(4);
    CHECK(f.owner->block(stranger) == DirectResult::stale);  // no attempt
    const auto request = f.review(stranger);
    CHECK(f.owner->block(contact(5)) == DirectResult::stale);  // not the reviewed peer
    auto other_scope = stranger;
    other_scope.scope[1] = 9;
    CHECK(f.owner->block(other_scope) == DirectResult::stale);
    const auto commits = f.storage.commits;
    CHECK(f.owner->block(stranger) == DirectResult::ok);
    CHECK(f.storage.commits == commits + 1);
    CHECK(f.pairing.cancellations == 1 && f.pairing.votes == 0);
    CHECK(f.owner->blocked(stranger.peer));
    CHECK(!f.owner->scope_slot(stranger) && f.packets.claims.empty());
    CHECK(f.owner->accept(f.authority, request) != DirectResult::ok);
    CHECK(f.owner->block(stranger) == DirectResult::ok);  // repeat is harmless

    f.restart();
    CHECK(f.owner->blocked(stranger.peer));
    const auto again = f.review(stranger);
    CHECK(f.owner->accept(f.authority, again) == DirectResult::blocked);
    CHECK(f.owner->unblock(stranger.peer) == DirectResult::ok);
    CHECK(!f.owner->blocked(stranger.peer));
    f.accept(stranger);
    CHECK(f.owner->scope_slot(stranger) == 0);

    // The board-wide block list stays bounded.
    Fixture full;
    for (std::uint8_t i = 0; i < DirectConversationOwner::kBlocked; ++i) {
        const auto peer = contact(static_cast<std::uint8_t>(20 + i));
        full.review(peer);
        CHECK(full.owner->block(peer) == DirectResult::ok);
    }
    const auto extra = contact(60);
    full.review(extra);
    CHECK(full.owner->block(extra) == DirectResult::full);
    CHECK(!full.owner->blocked(extra.peer));
}

// I-252: an attempt that dropped after this board's vote leaves a half chat
// (local_accepted) that nothing can finish. A new authenticated, reviewed
// attempt with the same peer replaces it instead of answering stale.
void leftover_half_chat_is_replaced_by_a_new_attempt() {
    const auto drop = [](Fixture& f) {
        ++f.authority.context.transport_generation;
        f.owner->observe(f.authority, Fixture::handle);
    };
    {
        Fixture f;
        const auto leftover = contact(1);
        const auto old = f.review(leftover);
        CHECK(f.owner->accept(f.authority, old) == DirectResult::ok);
        drop(f);
        CHECK(f.owner->finish(f.authority, old) != DirectResult::ok);
        CHECK(f.owner->entry(0).state == DirectEntryState::waiting_for_peer);

        const auto fresh = contact(1, 2);
        const auto request = f.review(fresh);
        CHECK(f.pairing.slot == 1u);
        const auto votes = f.pairing.votes;
        CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
        CHECK(f.pairing.votes == votes + 1);
        CHECK(f.pairing.retired_scope && f.pairing.retired_scope->first == 0 &&
              f.pairing.retired_scope->second == leftover);
        CHECK(f.owner->entry(0).state == DirectEntryState::empty);
        CHECK(!f.owner->scope_slot(leftover));
        CHECK(f.owner->scope_slot(fresh) == 1u);
        CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);  // a repeat is harmless
        f.pairing.peer_vote = true;
        CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
        CHECK(f.owner->entry(1).state == DirectEntryState::accepted);
        f.restart();
        CHECK(f.owner->entry(0).state == DirectEntryState::empty);
        CHECK(f.owner->scope_slot(fresh) == 1u && !f.owner->scope_slot(leftover));
        f.pairing.sessions[fresh.scope] = 1;
        CHECK(f.owner->activate(fresh) == DirectResult::ok);
    }
    {
        // The leftover survives a restart and is still replaced.
        Fixture f;
        const auto leftover = contact(1);
        CHECK(f.owner->accept(f.authority, f.review(leftover)) == DirectResult::ok);
        f.restart();
        CHECK(f.owner->entry(0).state == DirectEntryState::waiting_for_peer);
        const auto request = f.review(contact(1, 2));
        CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
        f.restart();
        CHECK(f.owner->scope_slot(contact(1, 2)) == 1u && !f.owner->scope_slot(leftover));
        CHECK(f.owner->entry(1).state == DirectEntryState::waiting_for_peer);
    }
    {
        // A live chat with the peer is replaced only once both boards commit
        // (bench 2026-12-15: the other side ended or removed it; no dead end).
        // Until then it stays exactly as it was.
        Fixture f;
        const auto live = contact(1);
        f.accept(live);
        const auto request = f.review(contact(1, 2));
        const auto commits = f.storage.commits;
        CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
        CHECK(f.storage.commits == commits && !f.pairing.retired_scope);
        CHECK(f.owner->scope_slot(live) == 0u && f.owner->entry(0).state == DirectEntryState::accepted);
        CHECK(f.owner->finish(f.authority, request) == DirectResult::busy);  // the other board has not committed
    }
    {
        // A blocked peer stays blocked; a leftover with another peer stays.
        Fixture f;
        const auto other = contact(2);
        CHECK(f.owner->accept(f.authority, f.review(other)) == DirectResult::ok);
        drop(f);
        const auto blocked = contact(1);
        f.review(blocked);
        CHECK(f.owner->block(blocked) == DirectResult::ok);
        const auto request = f.review(contact(1, 2));
        CHECK(f.owner->accept(f.authority, request) == DirectResult::blocked);
        CHECK(f.owner->entry(0).state == DirectEntryState::waiting_for_peer);
        CHECK(f.owner->scope_slot(other) == 0u);
    }
    {
        // If the leftover cannot be cleared, nothing is voted and the next
        // start finishes the retirement.
        Fixture f;
        const auto leftover = contact(1);
        CHECK(f.owner->accept(f.authority, f.review(leftover)) == DirectResult::ok);
        drop(f);
        const auto request = f.review(contact(1, 2));
        f.pairing.scope_retirement_available = false;
        const auto votes = f.pairing.votes;
        CHECK(f.owner->accept(f.authority, request) == DirectResult::unavailable);
        CHECK(f.pairing.votes == votes && !f.owner->scope_slot(leftover));
        CHECK(f.owner->entry(0).state == DirectEntryState::ending);
        f.pairing.scope_retirement_available = true;
        f.restart();
        CHECK(f.owner->entry(0).state == DirectEntryState::empty);
        const auto again = f.review(contact(1, 3));
        CHECK(f.owner->accept(f.authority, again) == DirectResult::ok);
    }
    {
        // Both boards kept a half chat; each replaces its own on the retry.
        Fixture initiator;
        Fixture responder;
        responder.authority.context.owner = 12;
        responder.role = CompanionEnrollmentRole::responder;
        initiator.pairing.peer = &responder.pairing;
        responder.pairing.peer = &initiator.pairing;
        const auto a_peer = contact(2), b_peer = contact(1);
        initiator.pairing.identity = b_peer.peer;
        responder.pairing.identity = a_peer.peer;
        for (const std::uint8_t scope : {1, 2}) {
            auto a = a_peer, b = b_peer;
            a.scope[1] = b.scope[1] = scope;
            b.scope[0] = a.scope[0];
            initiator.pairing.review = a;
            responder.pairing.review = b;
            CHECK(initiator.begin() == DirectResult::ok && responder.begin() == DirectResult::ok);
            const auto invite = initiator.owner->request(), join = responder.owner->request();
            CHECK(initiator.owner->accept(initiator.authority, invite) == DirectResult::ok);
            CHECK(responder.owner->accept(responder.authority, join) == DirectResult::ok);
            if (scope == 1) {
                drop(initiator);
                drop(responder);
                continue;
            }
            CHECK(initiator.owner->finish(initiator.authority, invite) == DirectResult::ok);
            CHECK(responder.owner->finish(responder.authority, join) == DirectResult::ok);
            CHECK(initiator.owner->scope_slot(a) == 1u && responder.owner->scope_slot(b) == 1u);
            CHECK(initiator.owner->entry(0).state == DirectEntryState::empty);
            CHECK(responder.owner->entry(0).state == DirectEntryState::empty);
        }
    }
}

// Bench D-271 checkpoint 1 (2026-12-10): the board's attempt failed at its
// review and the phone kept showing "Keep the devices close". The phone's next
// poll now learns that the exact attempt ended, instead of waiting it out.
void failed_attempt_ends_the_request() {
    {
        Fixture f;
        f.pairing.review.reset();
        CHECK(f.begin() == DirectResult::ok);
        const auto request = f.owner->request();
        DirectBinding out{};
        CHECK(f.owner->review(f.authority, out) == DirectResult::busy);
        f.pairing.attempt_failed = true;
        CHECK(f.owner->review(f.authority, out) == DirectResult::refused);
        CHECK(f.pairing.cancellations == 1);
        CHECK(f.owner->review(f.authority, out) == DirectResult::stale);
        CHECK(f.owner->accept(f.authority, request) != DirectResult::ok);
        CHECK(f.pairing.votes == 0 && f.storage.commits == 0 && f.packets.claims.empty());
        f.pairing.attempt_failed = false;
        CHECK(f.begin() == DirectResult::ok);  // a new attempt can start at once
    }
    {
        // After this board's vote, before the other board's commit was proven.
        Fixture f;
        const auto binding = contact(1);
        const auto request = f.review(binding);
        CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
        CHECK(f.owner->finish(f.authority, request) == DirectResult::busy);
        f.pairing.attempt_failed = true;
        CHECK(f.owner->finish(f.authority, request) == DirectResult::refused);
        CHECK(f.pairing.cancellations == 1);
        CHECK(f.owner->finish(f.authority, request) == DirectResult::stale);
        // The half chat stays until a later attempt replaces it (I-252).
        CHECK(f.owner->entry(0).state == DirectEntryState::waiting_for_peer);
        CHECK(!f.owner->traffic_grant(binding) && f.packets.claims.empty());
    }
}

}  // namespace

// I-288: paced, a renewal takes one durable step per call (retire the old
// generation, save the catalog, each step of the packet claim) and grants no
// traffic until the last. A stop between any two steps (restart, or a newer
// session while the conversation was away from the radio) leaves no grant;
// the next activation retires the half-made generation and finishes its own.
unsigned durable(const Fixture& f) { return f.storage.commits + f.packets.durable; }

unsigned paced_activation(Fixture& f, const DirectBinding& binding, unsigned max_calls = 32) {
    unsigned calls = 0;
    for (;;) {
        CHECK(++calls <= max_calls);
        const auto before = durable(f);
        const auto result = f.owner->activate(binding);
        CHECK(durable(f) - before <= 1);
        if (result == DirectResult::busy) {
            CHECK(!f.owner->traffic_grant(binding) && f.owner->send_generation(binding) == 0);
            continue;
        }
        CHECK(result == DirectResult::ok);
        CHECK(durable(f) == before);  // the call that grants writes nothing
        return calls;
    }
}

void paced_activation_takes_one_durable_step_per_call() {
    const auto binding = contact(1);
    {
        Fixture f;
        f.packets.stepped = true;
        f.accept(binding);
        f.owner->set_paced(true);
        f.pairing.sessions[binding.scope] = 1;
        // First activation: catalog save, 3 claim writes, then the grant.
        CHECK(paced_activation(f, binding) == 1 + 3 + 1);
        const auto first = f.owner->send_generation(binding);
        CHECK(first != 0 && f.packets.claims.at(binding.scope) == first);
        // Renewal (a new session): retire, save, 3 claim writes, grant.
        f.pairing.sessions[binding.scope] = 2;
        CHECK(!f.owner->traffic_grant(binding));
        CHECK(paced_activation(f, binding) == 1 + 1 + 3 + 1);
        const auto second = f.owner->send_generation(binding);
        CHECK(second > first && f.packets.claims.at(binding.scope) == second && f.packets.claiming.empty());
        // Unpaced, the same renewal is one call.
        f.owner->set_paced(false);
        f.pairing.sessions[binding.scope] = 3;
        CHECK(f.owner->activate(binding) == DirectResult::ok);
        CHECK(f.owner->send_generation(binding) > second);
    }
    // Stop after each of the renewal's five durable steps.
    for (unsigned cut = 1; cut <= 5; ++cut) {
        for (const bool restart : {true, false}) {
            Fixture f;
            f.packets.stepped = true;
            f.accept(binding);
            f.owner->set_paced(true);
            f.pairing.sessions[binding.scope] = 1;
            (void)paced_activation(f, binding);
            const auto first = f.owner->send_generation(binding);
            f.pairing.sessions[binding.scope] = 2;
            for (unsigned i = 0; i < cut; ++i) CHECK(f.owner->activate(binding) == DirectResult::busy);
            CHECK(!f.owner->traffic_grant(binding));
            if (restart) {
                f.packets.claiming.clear();  // the storage's RAM progress is gone too
                f.restart();
                f.owner->set_paced(true);
            }
            // A newer session (the rekey after a restart, or after the
            // conversation came back to the radio).
            f.pairing.sessions[binding.scope] = 3;
            CHECK(!f.owner->traffic_grant(binding));
            (void)paced_activation(f, binding);
            const auto renewed = f.owner->send_generation(binding);
            CHECK(renewed > first && f.packets.claims.size() == 1 &&
                  f.packets.claims.at(binding.scope) == renewed && f.packets.claiming.empty());
        }
    }
    // Another conversation's activation between the steps does not finish this one.
    {
        Fixture f;
        f.packets.stepped = true;
        const auto other = contact(2);
        f.accept(binding);
        f.accept(other);
        f.owner->set_paced(true);
        f.pairing.sessions[binding.scope] = 1;
        f.pairing.sessions[other.scope] = 1;
        CHECK(f.owner->activate(binding) == DirectResult::busy);  // catalog saved
        CHECK(f.owner->activate(binding) == DirectResult::busy);  // first claim write
        (void)paced_activation(f, other);
        CHECK(!f.owner->traffic_grant(binding));
        // The first conversation starts again from its durable state: its
        // half-made generation is retired before a new one is claimed.
        f.pairing.sessions[binding.scope] = 2;
        (void)paced_activation(f, binding);
        CHECK(f.owner->traffic_grant(binding) && f.owner->traffic_grant(other));
        CHECK(f.packets.claims.size() == 2 && f.packets.claiming.empty());
    }
}

// I-323 (bench 2026-12-11): an End whose packet lanes cannot be retired yet
// stays ending. A restart while it is unfinished keeps the catalog usable for
// every other chat (load used to fail, and then every command answered
// unavailable until the board's state was erased); the board finishes the
// End by itself once the lanes can be retired.
void unfinished_end_keeps_the_catalog() {
    Fixture f;
    const auto ending = contact(1);
    const auto other = contact(2);
    f.accept(ending);
    f.accept(other);
    f.pairing.sessions[ending.scope] = 4;
    f.pairing.sessions[other.scope] = 4;
    CHECK(f.owner->activate(ending) == DirectResult::ok);
    CHECK(f.owner->activate(other) == DirectResult::ok);
    CHECK(!f.owner->retirement_pending());

    f.packets.retirement_available = false;
    CHECK(f.owner->end(ending) == DirectResult::unavailable);
    CHECK(f.owner->entry(0).state == DirectEntryState::ending && f.owner->retirement_pending());
    CHECK(f.packets.claims.count(ending.scope) == 1);
    CHECK(!f.owner->finish_pending_retirements());

    f.restart();  // load() succeeds with the End still unfinished
    CHECK(f.owner->healthy() && f.owner->entry(0).state == DirectEntryState::ending);
    CHECK(f.owner->retirement_pending() && f.packets.claims.count(ending.scope) == 1);
    CHECK(!f.owner->traffic_grant(ending) && f.owner->activate(ending) != DirectResult::ok);
    // The other chat is still there and a new chat takes a free slot.
    CHECK(f.owner->entry(1).state == DirectEntryState::accepted && f.owner->entry(1).binding == other);
    f.accept(contact(3));
    CHECK(f.owner->scope_slot(contact(3)) == 2u);
    // Asking End again while the lanes still cannot be retired changes nothing.
    CHECK(f.owner->end(ending) == DirectResult::unavailable);
    CHECK(f.owner->entry(0).state == DirectEntryState::ending);

    f.packets.retirement_available = true;
    CHECK(f.owner->finish_pending_retirements());
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && !f.owner->retirement_pending());
    CHECK(f.packets.claims.count(ending.scope) == 0);
    CHECK(f.pairing.retired_scope && f.pairing.retired_scope->first == 0 &&
          f.pairing.retired_scope->second == ending);
    f.pairing.sessions[other.scope] = 5;
    CHECK(f.owner->activate(other) == DirectResult::ok && f.owner->traffic_grant(other));
    f.restart();
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && !f.owner->retirement_pending());
}


// D-295: End keeps the trust; Remove (forget) and Block take it; Unblock
// does not give it back. A chat on the board counts as trust by itself.
void trust_follows_end_remove_and_block() {
    Fixture f;
    const auto one = contact(1);
    const auto two = contact(2);
    CHECK(!f.owner->trusted(one.peer));
    f.accept(one);
    CHECK(f.owner->trusted(one.peer) && f.trust->contains(one.peer));
    CHECK(f.owner->end(one) == DirectResult::ok);
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && f.owner->trusted(one.peer));
    f.restart();
    CHECK(f.owner->trusted(one.peer));
    // Remove from contacts: the board forgets the trust, durably.
    CHECK(f.owner->forget(one.peer) == DirectResult::ok);
    CHECK(!f.owner->trusted(one.peer));
    CHECK(f.owner->forget(one.peer) == DirectResult::ok);  // nothing left: still ok
    f.restart();
    CHECK(!f.owner->trusted(one.peer) && !f.trust->contains(one.peer));
    // Refused while a chat with that device is on the board.
    f.accept(two);
    CHECK(f.owner->forget(two.peer) == DirectResult::refused && f.owner->trusted(two.peer));
    // Block takes the trust; Unblock does not give it back.
    CHECK(f.owner->block(two) == DirectResult::ok);
    CHECK(!f.owner->trusted(two.peer) && !f.trust->contains(two.peer));
    CHECK(f.owner->unblock(two.peer) == DirectResult::ok);
    CHECK(!f.owner->trusted(two.peer));
    f.restart();
    CHECK(!f.owner->trusted(two.peer));
    // A blocked device is never trusted, whatever the list says.
    const auto three = contact(3);
    f.accept(three);
    CHECK(f.trust->contains(three.peer));
    f.trust_store.fail_save = true;  // the trust removal after Block fails
    CHECK(f.owner->block(three) == DirectResult::ok);
    CHECK(f.owner->blocked(three.peer) && !f.owner->trusted(three.peer));
    f.trust_store.fail_save = false;
    f.restart();  // the list read again still holds it
    CHECK(f.trust->contains(three.peer) && f.owner->blocked(three.peer) && !f.owner->trusted(three.peer));
    // D-296: Unblock reports OK only once the trust is gone; the block stays otherwise.
    f.trust_store.fail_save = true;
    CHECK(f.owner->unblock(three.peer) == DirectResult::unavailable);
    CHECK(f.owner->blocked(three.peer) && !f.owner->trusted(three.peer));
    f.trust_store.fail_save = false;
    f.restart();
    CHECK(f.owner->blocked(three.peer) && f.trust->contains(three.peer));
    CHECK(f.owner->unblock(three.peer) == DirectResult::ok);
    f.restart();
    CHECK(!f.owner->trusted(three.peer) && !f.trust->contains(three.peer));
    // End trusts the device even when the write after the chat's finish failed.
    const auto four = contact(4);
    f.trust_store.fail_save = true;
    f.accept(four);
    f.trust_store.fail_save = false;
    CHECK(!f.trust->contains(four.peer));
    CHECK(f.owner->end(four) == DirectResult::ok);
    f.restart();
    CHECK(f.trust->contains(four.peer) && f.owner->trusted(four.peer));
    CHECK(f.owner->forget(DirectIdentity{}) == DirectResult::refused);
}

// The first start on this firmware trusts every chat already on the board;
// the trust list stays bounded and never drops a device with a chat here.
void trust_is_seeded_bounded_and_fails_closed() {
    Fixture f;
    f.trust_store.fail_save = true;
    f.accept(contact(1));
    CHECK(!f.trust->contains(contact(1).peer) && f.owner->trusted(contact(1).peer));
    f.trust_store.fail_save = false;
    f.restart();
    CHECK(f.trust->contains(contact(1).peer));
    for (std::uint8_t i = 0; i < DirectTrust::kContacts + 4; ++i) {
        DirectTrustKey key{};
        key[0] = 0x80;
        key[1] = i;
        CHECK(f.trust->add(key, [&](const DirectTrustKey& k) { return f.owner->trusted(k) && k == contact(1).peer; }));
    }
    // I-376: at most kContacts entries (default NVS room on the board).
    CHECK(f.trust->size() == DirectTrust::kContacts && f.trust->contains(contact(1).peer));
    DirectTrustKey oldest{};
    oldest[0] = 0x80;
    CHECK(!f.trust->contains(oldest));  // the oldest without a chat went first
    // Contacts-only is kept, and an unreadable record fails closed.
    CHECK(!f.trust->contacts_only());
    CHECK(f.trust->set_contacts_only(true));
    f.restart();
    CHECK(f.trust->contacts_only());
    CHECK(f.trust->set_contacts_only(false));
    (*f.trust_store.durable)[5] = 1;  // a reserved byte
    f.restart();
    CHECK(!f.trust->healthy() && f.trust->contacts_only() && !f.trust->contains(contact(1).peer));
    CHECK(f.owner->trusted(contact(1).peer));  // its chat still counts
    CHECK(f.trust->set_contacts_only(false));  // a write starts a fresh record
    CHECK(f.trust->healthy() && !f.trust->contacts_only());
    f.trust_store.fail_load = true;
    f.restart();
    CHECK(f.trust->contacts_only());
}

// #457 review: a replacement saves the swap first and retires the old keys
// after. A stop between the two (here: the retirement is not available)
// leaves the new chat listed and the old one marked replaced, with no
// authority; the next start retires it. A blocked device never replaces a
// chat by the code route either.
void a_replacement_survives_a_stop_before_the_old_keys_go() {
    Fixture f;
    const auto old_chat = contact(1, 1);
    const auto new_chat = contact(1, 2);
    f.accept(old_chat);
    auto request = f.review(new_chat);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    f.pairing.peer_vote = true;
    f.pairing.scope_retirement_available = false;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->entry(0).state == DirectEntryState::empty);  // the old row has no authority
    CHECK(f.owner->scope_slot(new_chat) == 1u && !f.owner->scope_slot(old_chat));
    CHECK(f.owner->trusted(new_chat.peer) && !f.owner->blocked(new_chat.peer));
    CHECK(f.owner->retirement_pending());
    // A power cut now: the next start still lists the new chat and retires the old keys.
    f.restart();
    CHECK(f.owner->scope_slot(new_chat) == 1u && f.owner->retirement_pending());
    f.pairing.scope_retirement_available = true;
    f.restart();
    CHECK(!f.owner->retirement_pending());
    CHECK(f.pairing.retired_scope && f.pairing.retired_scope->first == 0 && f.pairing.retired_scope->second == old_chat);
    CHECK(f.owner->scope_slot(new_chat) == 1u && f.owner->entry(0).state == DirectEntryState::empty);
    // The freed slot is used again.
    f.accept(contact(2));
    CHECK(f.owner->scope_slot(contact(2)) == 0u);

    // #458 review: a second replacement while the first one's old keys are
    // still not retired is refused (busy), so the catalog never holds two
    // replaced rows for one device and stays readable after a restart.
    Fixture h;
    h.accept(contact(4, 1));
    auto first = h.review(contact(4, 2));
    CHECK(h.owner->accept(h.authority, first) == DirectResult::ok);
    h.pairing.peer_vote = true;
    h.pairing.scope_retirement_available = false;
    CHECK(h.owner->finish(h.authority, first) == DirectResult::ok && h.owner->retirement_pending());
    auto second = h.review(contact(4, 3));
    CHECK(h.owner->accept(h.authority, second) == DirectResult::busy);
    h.restart();
    CHECK(h.owner->healthy() && h.owner->scope_slot(contact(4, 2)) == 1u);
    // Once the old keys can go, the next replacement goes through.
    h.pairing.scope_retirement_available = true;
    second = h.review(contact(4, 3));
    CHECK(h.owner->accept(h.authority, second) == DirectResult::ok);
    h.pairing.peer_vote = true;
    CHECK(h.owner->finish(h.authority, second) == DirectResult::ok);
    h.restart();
    CHECK(h.owner->healthy() && !h.owner->retirement_pending() && h.owner->scope_slot(contact(4, 3)));

    // A blocked device does not replace anything by code: blocked wins.
    Fixture g;
    g.accept(contact(3, 1));
    CHECK(g.owner->block(contact(3, 1)) == DirectResult::ok);
    const auto code = g.review(contact(3, 2));
    CHECK(g.owner->accept(g.authority, code) == DirectResult::blocked);
    CHECK(g.owner->blocked(contact(3).peer) && !g.owner->scope_slot(contact(3, 2)));
}

// D-309 (I-340): Block from Contacts by the device's key: with a chat it
// blocks that chat; without one it writes the block tombstone for a contact
// (and takes its trust); refused for an unknown key; a later Remove keeps it.
void block_by_key_from_contacts() {
    Fixture f;
    DirectIdentity stranger{};
    stranger[0] = 0x77;
    CHECK(f.owner->block_key(stranger) == DirectResult::refused);  // not known here
    CHECK(f.owner->block_key(DirectIdentity{}) == DirectResult::refused);
    CHECK(!f.owner->blocked(stranger));
    // A contact with no chat (it ended): blocked by key, trust gone.
    const auto one = contact(1);
    f.accept(one);
    CHECK(f.owner->end(one) == DirectResult::ok && f.trust->contains(one.peer));
    CHECK(f.owner->block_key(one.peer) == DirectResult::ok);
    CHECK(f.owner->blocked(one.peer) && !f.owner->trusted(one.peer) && !f.trust->contains(one.peer));
    CHECK(f.owner->block_key(one.peer) == DirectResult::ok);  // already blocked
    // A trust entry left by an earlier failed removal goes with a repeated Block.
    CHECK(f.trust->add(one.peer) && f.trust->contains(one.peer));
    CHECK(f.owner->block_key(one.peer) == DirectResult::ok && !f.trust->contains(one.peer));
    f.restart();
    CHECK(f.owner->blocked(one.peer));
    // Remove from contacts afterwards keeps the block.
    CHECK(f.owner->forget(one.peer) == DirectResult::ok && f.owner->blocked(one.peer));
    // With a chat here: that chat is blocked.
    const auto two = contact(2);
    f.accept(two);
    CHECK(f.trust->contains(two.peer));
    CHECK(f.owner->block_key(two.peer) == DirectResult::ok);
    CHECK(f.owner->blocked(two.peer) && !f.owner->scope_slot(two));
    CHECK(!f.owner->trusted(two.peer) && !f.trust->contains(two.peer));
    // A chat still ending (its End not finished): Block by key turns the End
    // into a Block instead of answering stale for ever.
    const auto three = contact(3);
    f.accept(three);
    f.pairing.scope_retirement_available = false;
    CHECK(f.owner->end(three) == DirectResult::unavailable);
    CHECK(!f.owner->blocked(three.peer) && f.trust->contains(three.peer));
    CHECK(f.owner->block_key(three.peer) == DirectResult::unavailable);  // the lanes still cannot retire
    CHECK(f.owner->blocked(three.peer) && !f.trust->contains(three.peer));
    CHECK(f.owner->block_key(three.peer) == DirectResult::ok);  // asked again: blocked already
    f.pairing.scope_retirement_available = true;
    f.restart();
    CHECK(f.owner->blocked(three.peer) && !f.owner->scope_slot(three));
    const auto four = contact(4);
    f.accept(four);
    f.pairing.scope_retirement_available = false;
    CHECK(f.owner->end(four) == DirectResult::unavailable);
    f.pairing.scope_retirement_available = true;
    CHECK(f.owner->block_key(four.peer) == DirectResult::ok);  // the End finishes as a Block
    CHECK(f.owner->blocked(four.peer) && !f.owner->scope_slot(four) && !f.trust->contains(four.peer));
    f.restart();
    CHECK(f.owner->blocked(four.peer));
    // A full block list.
    const auto blocked_rows = [&] {
        std::size_t n = 0;
        for (std::size_t row = 0; row < DirectConversationOwner::kBlocked; ++row)
            if (f.owner->blocked_peer(row) != DirectIdentity{}) ++n;
        return n;
    };
    for (std::uint8_t i = 0; blocked_rows() < DirectConversationOwner::kBlocked; ++i) {
        DirectTrustKey key{};
        key[0] = 0xa0;
        key[1] = i;
        CHECK(f.trust->add(key));
        CHECK(f.owner->block_key(key) == DirectResult::ok);
    }
    DirectTrustKey last{};
    last[0] = 0xb0;
    CHECK(f.trust->add(last));
    CHECK(f.owner->block_key(last) == DirectResult::full && !f.owner->blocked(last));
}

// D-296: Block is silent and only local. The blocked chat is gone from this
// board's list across a reboot, its device is blocked and untrusted, and no
// contact secret is left to start again with; Unblock makes it a newly
// discovered device even while the other board still holds the old chat.
void blocked_chat_across_reboot_and_unblock() {
    Fixture f;
    discovery::ConversationPeerPolicy policy{*f.owner};
    const auto chat = contact(1);
    f.accept(chat);
    f.pairing.sessions[chat.scope] = 3;
    CHECK(f.owner->activate(chat) == DirectResult::ok && f.owner->traffic_grant(chat));
    DirectTrustHalf mine{}, theirs{};
    mine.fill(0x11);
    theirs.fill(0x22);
    CHECK(f.trust->set_mine(chat.peer, mine) && f.trust->set_theirs(chat.peer, theirs));
    CHECK(policy.contact_secret_for(chat.peer));
    CHECK(f.owner->block(chat) == DirectResult::ok);
    CHECK(f.packets.claims.count(chat.scope) == 0);
    f.restart();
    discovery::ConversationPeerPolicy after{*f.owner};
    CHECK(f.owner->blocked(chat.peer) && !f.owner->trusted(chat.peer) && !f.trust->contains(chat.peer));
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && !f.owner->traffic_grant(chat));
    CHECK(f.owner->activate(chat) != DirectResult::ok);
    CHECK(!after.contact_secret_for(chat.peer));
    // Unblock: nothing is kept, so the old secret starts nothing again.
    CHECK(f.owner->unblock(chat.peer) == DirectResult::ok);
    f.restart();
    discovery::ConversationPeerPolicy fresh{*f.owner};
    CHECK(!f.owner->blocked(chat.peer) && !f.owner->trusted(chat.peer) && !fresh.contact_secret_for(chat.peer));
    CHECK(f.trust->mine(chat.peer) == DirectTrustHalf{} && f.trust->theirs(chat.peer) == DirectTrustHalf{});
    // A new chat (first-time steps) trusts it again, with no halves yet.
    f.accept(contact(1, 2));
    CHECK(f.owner->trusted(chat.peer) && f.trust->mine(chat.peer) == DirectTrustHalf{});
}

// D-296: the contact secret's halves live with the trust entry: kept across a
// restart and End, refused for a device not trusted, gone with Remove.
void contact_secret_halves_follow_the_trust() {
    Fixture f;
    const auto one = contact(1);
    DirectTrustHalf half{};
    half.fill(0x5a);
    CHECK(!f.trust->set_mine(one.peer, half));  // not trusted yet
    f.accept(one);
    CHECK(f.trust->set_mine(one.peer, half));
    auto other = half;
    other[0] = 0x01;
    CHECK(f.trust->set_theirs(one.peer, other));
    f.restart();
    CHECK(f.trust->mine(one.peer) == half && f.trust->theirs(one.peer) == other);
    CHECK(f.owner->end(one) == DirectResult::ok);
    f.restart();
    CHECK(f.trust->mine(one.peer) == half);
    // A new chat with the same device keeps the halves.
    f.accept(contact(1, 2));
    CHECK(f.trust->mine(one.peer) == half && f.trust->theirs(one.peer) == other);
    // A failed save keeps the old half.
    f.trust_store.fail_save = true;
    CHECK(!f.trust->set_theirs(one.peer, half));
    f.trust_store.fail_save = false;
    f.restart();
    CHECK(f.trust->theirs(one.peer) == other);
    CHECK(f.owner->end(contact(1, 2)) == DirectResult::ok && f.owner->forget(one.peer) == DirectResult::ok);
    // D-328 (I-415): Remove keeps the halves of a device with a secret, marked
    // removed: no longer trusted or a contact, across a restart.
    CHECK(!f.owner->trusted(one.peer) && !f.trust->contains(one.peer) && f.trust->removed(one.peer));
    f.restart();
    CHECK(f.trust->mine(one.peer) == half && f.trust->theirs(one.peer) == other && f.trust->removed(one.peer) &&
          !f.trust->contains(one.peer) && !f.owner->trusted(one.peer));
    CHECK(!f.trust->next_sent(one.peer));  // no request to start again goes to it
    // Removing it again changes nothing; a new chat makes it a contact again.
    CHECK(f.owner->forget(one.peer) == DirectResult::ok && f.trust->removed(one.peer));
    f.accept(contact(1, 3));
    CHECK(f.trust->contains(one.peer) && !f.trust->removed(one.peer) && f.trust->mine(one.peer) == half);
    CHECK(f.owner->end(contact(1, 3)) == DirectResult::ok && f.owner->forget(one.peer) == DirectResult::ok);
    // Block takes it away whole.
    CHECK(f.owner->block_key(one.peer) == DirectResult::ok);
    CHECK(!f.trust->removed(one.peer) && f.trust->mine(one.peer) == DirectTrustHalf{});
    CHECK(f.owner->unblock(one.peer) == DirectResult::ok);
    // A removed mark on an empty entry is not a valid record.
    {
        auto bad = *f.trust_store.durable;
        auto& rec = *f.trust_store.durable;
        for (std::size_t i = 0; i < DirectTrust::kTrusted; ++i) {
            auto* entry = rec.data() + DirectTrust::kHeaderBytes + i * DirectTrust::kEntryBytes;
            if (std::all_of(entry, entry + 32, [](std::uint8_t v) { return v == 0; })) {
                rec[12 + i / 8] |= static_cast<std::uint8_t>(1U << (i % 8));
                break;
            }
        }
        f.restart();
        CHECK(!f.trust->healthy());
        rec = bad;
        f.restart();
        CHECK(f.trust->healthy());
    }
    // An empty entry that carries half bytes is not a valid record.
    f.accept(contact(2));
    CHECK(f.trust->set_mine(contact(2).peer, half));
    auto& record = *f.trust_store.durable;
    for (std::size_t i = 0; i < DirectTrust::kTrusted; ++i) {
        auto* entry = record.data() + DirectTrust::kHeaderBytes + i * DirectTrust::kEntryBytes;
        if (std::all_of(entry, entry + 32, [](std::uint8_t v) { return v == 0; })) {
            entry[40] = 1;
            break;
        }
    }
    f.restart();
    CHECK(!f.trust->healthy());
}

// D-295 starting again: the new chat replaces the old one only for exactly
// the same device, only from people nearby, and only
// once both boards committed; until then the old chat is untouched.
void starting_again_replaces_only_the_same_device() {
    Fixture f;
    const auto old_chat = contact(1, 1);
    const auto new_chat = contact(1, 2);
    f.accept(old_chat);
    f.pairing.sessions[old_chat.scope] = 2;
    CHECK(f.owner->activate(old_chat) == DirectResult::ok);
    const auto old_generation = f.owner->send_generation(old_chat);
    CHECK(old_generation != 0);

    // From people nearby: nothing is written before both boards commit.
    auto request = f.review(new_chat, true);
    const auto commits = f.storage.commits;
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    CHECK(f.storage.commits == commits && f.pairing.votes >= 1);
    CHECK(f.owner->entry(0).binding == old_chat && f.owner->entry(1).state == DirectEntryState::empty);
    CHECK(f.owner->finish(f.authority, request) == DirectResult::busy);  // the other board has not committed
    CHECK(f.owner->traffic_grant(old_chat));
    // A restart before the commit leaves the old chat as it was.
    f.restart();
    CHECK(f.owner->entry(0).state == DirectEntryState::accepted && f.owner->entry(0).binding == old_chat);
    CHECK(f.owner->entry(1).state == DirectEntryState::empty);
    // Since the 2026-12-15 bench a chat by code with the same device replaces it
    // too (the other side ended or removed its chat): again nothing is written
    // before both boards commit, and a restart there leaves the old chat.
    request = f.review(new_chat);
    const auto before = f.storage.commits;
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    CHECK(f.storage.commits == before);
    CHECK(f.owner->finish(f.authority, request) == DirectResult::busy);
    f.restart();
    CHECK(f.owner->entry(0).state == DirectEntryState::accepted && f.owner->entry(0).binding == old_chat);
    CHECK(f.owner->entry(1).state == DirectEntryState::empty);

    request = f.review(new_chat, true);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->entry(0).state == DirectEntryState::empty);
    CHECK(f.owner->entry(1).state == DirectEntryState::accepted && f.owner->entry(1).binding == new_chat);
    CHECK(f.packets.claims.count(old_chat.scope) == 0);
    CHECK(f.pairing.retired_scope && f.pairing.retired_scope->first == 0 && f.pairing.retired_scope->second == old_chat);
    // I-413: the owner named the replacement before the old scope was retired,
    // so the chat's sharing choice goes on with the new chat.
    CHECK(f.pairing.replaced && f.pairing.replaced->first == old_chat && f.pairing.replaced->second == new_chat &&
          f.pairing.replaced_before_retire);
    CHECK(f.owner->trusted(new_chat.peer));
    f.restart();
    CHECK(f.owner->entry(1).binding == new_chat && f.owner->entry(0).state == DirectEntryState::empty);

    // Started again once more, from people nearby.
    const auto third = contact(1, 3);
    request = f.review(third, true);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->entry(1).state == DirectEntryState::empty);
    CHECK(f.owner->entry(0).state == DirectEntryState::accepted && f.owner->entry(0).binding == third);

    // An attempt that fails before the commit changes nothing.
    request = f.review(contact(1, 4), true);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    f.pairing.attempt_failed = true;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::refused);
    f.pairing.attempt_failed = false;
    CHECK(f.owner->entry(0).binding == third && f.owner->entry(1).state == DirectEntryState::empty);

    // Ending the chat under an attempt cancels the attempt.
    request = f.review(contact(1, 5), true);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->end(third) == DirectResult::ok);
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, request) != DirectResult::ok);
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && f.owner->entry(1).state == DirectEntryState::empty);

    // Another device never replaces anything: it is a new chat beside it.
    f.accept(contact(1, 6));
    request = f.review(contact(2), true);
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->entry(0).binding == contact(1, 6) && f.owner->entry(1).binding == contact(2));
    // A chat by code with the same device replaces its chat once both commit (bench 2026-12-15: no dead end).
    request = f.review(contact(1, 7));
    CHECK(f.owner->accept(f.authority, request) == DirectResult::ok);
    f.pairing.peer_vote = true;
    CHECK(f.owner->finish(f.authority, request) == DirectResult::ok);
    CHECK(f.owner->entry(1).binding == contact(2) && f.owner->trusted(contact(1).peer));
    bool replaced = false;
    for (std::size_t slot = 0; slot < DirectConversationOwner::kConversations; ++slot) {
        CHECK(!(f.owner->entry(slot).binding == contact(1, 6)));
        replaced = replaced || f.owner->entry(slot).binding == contact(1, 7);
    }
    CHECK(replaced);
}

// D-304: the request counters live with the trust entry: the sent one is
// saved before use, the seen one only rises, both survive a restart, a new
// half from the other board starts the seen one again, and a record of an
// earlier layout fails closed.
void again_counters_are_saved_and_only_rise() {
    Fixture f;
    discovery::ConversationPeerPolicy policy{*f.owner};
    const auto one = contact(1);
    CHECK(!f.trust->next_sent(one.peer) && !f.trust->accept_seen(one.peer, 1));  // not trusted
    f.accept(one);
    CHECK(f.trust->next_sent(one.peer) == std::optional<std::uint32_t>{1});
    CHECK(policy.next_again_counter(one.peer) == std::optional<std::uint32_t>{2});
    CHECK(f.trust->accept_seen(one.peer, 5) && !f.trust->accept_seen(one.peer, 5) &&
          !f.trust->accept_seen(one.peer, 4) && policy.accept_again_counter(one.peer, 6));
    f.restart();
    discovery::ConversationPeerPolicy after{*f.owner};
    CHECK(f.trust->sent(one.peer) == 2 && f.trust->seen(one.peer) == 6);
    CHECK(!after.accept_again_counter(one.peer, 6) && after.accept_again_counter(one.peer, 7));
    // Not saved: the sent counter is not handed out, the seen one not taken.
    f.trust_store.fail_save = true;
    CHECK(!f.trust->next_sent(one.peer) && !f.trust->accept_seen(one.peer, 8));
    f.trust_store.fail_save = false;
    f.restart();
    CHECK(f.trust->sent(one.peer) == 2 && f.trust->seen(one.peer) == 7);
    // A new half from the other board (it made a new entry): seen starts again.
    DirectTrustHalf half{};
    half.fill(0x44);
    CHECK(f.trust->set_theirs(one.peer, half) && f.trust->seen(one.peer) == 0 && f.trust->sent(one.peer) == 2);
    // Blocked or removed: no counters at all.
    CHECK(f.owner->block(one) == DirectResult::ok);
    CHECK(!after.next_again_counter(one.peer) && !after.accept_again_counter(one.peer, 100));
    // I-372: at the largest counter nothing more is handed out (and nothing
    // wraps); the largest seen counter is taken once and nothing follows it.
    const auto two = contact(3);
    f.accept(two);
    auto& rec = *f.trust_store.durable;
    for (std::size_t i = 0; i < DirectTrust::kTrusted; ++i) {
        auto* entry = rec.data() + DirectTrust::kHeaderBytes + i * DirectTrust::kEntryBytes;
        if (std::equal(two.peer.begin(), two.peer.end(), entry)) std::fill(entry + 64, entry + 68, 0xff);
    }
    f.restart();
    CHECK(f.trust->healthy() && f.trust->sent(two.peer) == UINT32_MAX);
    CHECK(!f.trust->next_sent(two.peer) && f.trust->sent(two.peer) == UINT32_MAX);
    CHECK(f.trust->accept_seen(two.peer, UINT32_MAX) && !f.trust->accept_seen(two.peer, UINT32_MAX));
    f.restart();
    CHECK(f.trust->seen(two.peer) == UINT32_MAX && !f.trust->next_sent(two.peer));
    // A new chat after Remove starts both counters again.
    CHECK(f.owner->end(two) == DirectResult::ok && f.owner->forget(two.peer) == DirectResult::ok);
    f.accept(contact(3, 2));
    CHECK(f.trust->sent(two.peer) == 0 && f.trust->seen(two.peer) == 0 &&
          f.trust->next_sent(two.peer) == std::optional<std::uint32_t>{1});
    // A record of the earlier layout (OTT2) fails closed.
    f.accept(contact(2));
    (*f.trust_store.durable)[3] = '2';
    f.restart();
    CHECK(!f.trust->healthy() && f.trust->contacts_only() && !f.trust->contains(contact(2).peer));
}

// D-295: people nearby asks the catalog and the trust list who is behind a
// one-time token; blocked wins; an unreadable catalog fails closed.
void people_nearby_reads_the_catalog_and_trust() {
    namespace dw = opentrail::protocol::discovery;
    Fixture f;
    discovery::ConversationPeerPolicy policy{*f.owner};
    dw::ProbeId probe{1, 2, 3, 4};
    dw::Salt salt{9, 8, 7, 6, 5, 4, 3, 2};
    const auto standing = [&](const DirectBinding& who) {
        return policy.standing(probe, salt, discovery::reply_token(who.peer, probe, salt));
    };
    const auto one = contact(1);
    const auto two = contact(2);
    CHECK(standing(one) == discovery::PeerStanding::unknown);
    f.accept(one);
    f.accept(two);
    CHECK(standing(one) == discovery::PeerStanding::trusted && standing(two) == discovery::PeerStanding::trusted);
    auto other_salt = salt;
    other_salt[0] ^= 1;  // a token is bound to its probe ID and salt
    CHECK(policy.standing(probe, other_salt, discovery::reply_token(one.peer, probe, salt)) ==
          discovery::PeerStanding::unknown);
    CHECK(f.owner->end(two) == DirectResult::ok);
    CHECK(standing(two) == discovery::PeerStanding::trusted);  // the trust list
    CHECK(f.owner->forget(two.peer) == DirectResult::ok);
    CHECK(standing(two) == discovery::PeerStanding::unknown);
    CHECK(f.owner->block(one) == DirectResult::ok);
    CHECK(standing(one) == discovery::PeerStanding::blocked);
    CHECK(!policy.contacts_only());
    CHECK(f.trust->set_contacts_only(true) && policy.contacts_only());
    // D-296: a request to start again names its asker only by the pair's
    // contact secret, and only while that contact is trusted and not blocked.
    const auto five = contact(5);
    f.accept(five);
    CHECK(!policy.contact_secret_for(five.peer));  // no halves yet
    DirectTrustHalf mine{}, theirs{};
    mine.fill(0x31);
    theirs.fill(0x13);
    CHECK(f.trust->set_mine(five.peer, mine));
    CHECK(!policy.contact_secret_for(five.peer));  // only one half
    CHECK(f.trust->set_theirs(five.peer, theirs));
    const auto secret = policy.contact_secret_for(five.peer);
    CHECK(secret);
    discovery::ContactSecret expected{};
    CHECK(discovery::contact_secret(theirs, mine, expected) && *secret == expected);  // either order
    dw::Request again{};
    again.kind = dw::RequestKind::again;
    again.nonce = {1, 2, 3, 4, 5, 6, 7, 8};
    again.own_salt = salt;
    again.own = discovery::reply_token(five.peer, discovery::again_probe(again.nonce), again.own_salt);
    again.target = discovery::again_tag(*secret, again.own, again.own_salt, again.nonce);
    CHECK(policy.again_asker(again) == std::optional<DirectIdentity>{five.peer});
    auto forged = again;
    forged.target = discovery::reply_token(five.peer, discovery::again_probe(again.nonce), again.own_salt);
    CHECK(!policy.again_asker(forged));  // the public key alone makes no tag
    forged = again;
    forged.nonce[7] ^= 1;  // the tag covers the nonce
    CHECK(!policy.again_asker(forged));
    CHECK(f.owner->end(five) == DirectResult::ok);
    CHECK(policy.again_asker(again));  // End keeps the contact
    CHECK(f.owner->forget(five.peer) == DirectResult::ok);
    CHECK(!policy.again_asker(again) && !policy.contact_secret_for(five.peer));
    // D-328 (I-415): removed, its request is still recognized, to be shown to
    // the person; a forged one is not, and each counter is taken once.
    CHECK(policy.removed_asker(again) == std::optional<DirectIdentity>{five.peer});
    CHECK(!policy.removed_asker(forged));
    CHECK(policy.accept_removed_counter(five.peer, 3) && !policy.accept_removed_counter(five.peer, 3));
    CHECK(!policy.accept_again_counter(five.peer, 4) && !policy.is_contact(five.peer));
    CHECK(standing(five) == discovery::PeerStanding::unknown);
    CHECK(f.owner->block_key(five.peer) == DirectResult::ok);  // a removed device can be blocked
    CHECK(!policy.removed_asker(again) && !policy.accept_removed_counter(five.peer, 9));
    // A catalog that cannot be read: every token reads as blocked.
    f.accept(contact(3));
    f.storage.fault = Kv::Fault::write;
    CHECK(f.owner->end(contact(3)) == DirectResult::unavailable && !f.owner->healthy());
    CHECK(standing(contact(4)) == discovery::PeerStanding::blocked);
    // No trust list: no such setting.
    Fixture bare;
    bare.owner->bind_trust(nullptr);
    discovery::ConversationPeerPolicy without{*bare.owner};
    CHECK(!without.contacts_only());
}

// I-376: a record of an earlier build with more than kContacts entries reads
// as it is; each new contact then takes the place of the oldest one without a
// chat, so the list never grows further.
void trust_list_above_the_cap_reads_and_shrinks() {
    TrustStore store;
    std::array<std::uint8_t, DirectTrust::kRecordBytes> record{};
    const char magic[] = {'O', 'T', 'T', '3'};
    std::copy(magic, magic + 4, record.begin());
    constexpr std::uint8_t kOld = DirectTrust::kContacts + 4;
    record[8] = kOld;  // next order (little-endian u32)
    for (std::uint8_t i = 0; i < kOld; ++i) {
        auto* e = record.data() + DirectTrust::kHeaderBytes + i * DirectTrust::kEntryBytes;
        e[0] = 0x90;
        e[1] = i;
        e[72] = static_cast<std::uint8_t>(i + 1);  // order
    }
    store.durable = record;
    DirectTrust trust{store};
    CHECK(trust.load() && trust.healthy() && trust.size() == kOld);
    DirectTrustKey fresh{};
    fresh[0] = 0xa0;
    CHECK(trust.add(fresh, [](const DirectTrustKey&) { return false; }));
    DirectTrustKey oldest{};
    oldest[0] = 0x90;
    CHECK(trust.size() == kOld && trust.contains(fresh) && !trust.contains(oldest));
}

// I-333 (D-365): two chats; the one without the radio (its peer silent, no
// ready session) keeps its generation, so the phone can still send to it.
void a_quiet_chat_keeps_its_generation() {
    Fixture f;
    const auto heard = contact(1), quiet = contact(2);
    f.accept(heard);
    f.accept(quiet);
    CHECK(f.owner->held_generation(quiet) == 0);  // never had keys: not sendable yet
    f.pairing.sessions[heard.scope] = 1;
    f.pairing.sessions[quiet.scope] = 1;
    CHECK(f.owner->activate(heard) == DirectResult::ok && f.owner->activate(quiet) == DirectResult::ok);
    const auto quiet_generation = f.owner->send_generation(quiet);
    CHECK(quiet_generation != 0 && f.owner->held_generation(quiet) == quiet_generation);
    // The radio moved to the other chat: no ready session for the quiet one.
    f.pairing.sessions.erase(quiet.scope);
    CHECK(!f.owner->traffic_grant(quiet) && f.owner->send_generation(quiet) == 0);
    CHECK(f.owner->held_generation(quiet) == quiet_generation);
    CHECK(f.owner->held_generation(heard) == f.owner->send_generation(heard));
    f.restart();
    CHECK(f.owner->held_generation(quiet) == quiet_generation);
    // An ended chat has none.
    CHECK(f.owner->end(quiet) == DirectResult::ok);
    CHECK(f.owner->held_generation(quiet) == 0);
}

// I-538 (D-416): End chat while someone shares location keeps the chat's link
// and marks it ended; nothing shared is the full End.
void ended_chat_keeps_its_link_while_shared() {
    Fixture f;
    const auto a = contact(1), b = contact(2);
    f.accept(a);
    f.accept(b);
    for (const auto& c : {a, b}) {
        f.pairing.sessions[c.scope] = 1;
        CHECK(f.owner->activate(c) == DirectResult::ok);
    }
    // Nobody shares: the keys go at once, and no mark is written.
    CHECK(f.owner->end_chat(b) == DirectResult::ok);
    CHECK(f.owner->entry(1).state == DirectEntryState::empty && f.pairing.retired_scope->second == b);
    CHECK(f.ended_store.saves == 0 && f.shares.ended == 0);
    CHECK(f.owner->end_chat(b) == DirectResult::stale);

    f.shares.needed[a.scope] = true;
    const auto commits = f.storage.commits;
    const auto generation = f.owner->held_generation(a);
    CHECK(f.owner->end_chat(a) == DirectResult::ok);
    CHECK(f.owner->ended(0) && !f.owner->ended(1) && f.shares.ended == 1);
    CHECK(f.owner->entry(0).state == DirectEntryState::accepted && f.owner->entry(0).binding == a);
    CHECK(f.owner->held_generation(a) == generation && f.packets.claims.size() == 1);
    CHECK(f.storage.commits == commits);  // the catalog says nothing an older firmware refuses
    CHECK(f.owner->end_chat(a) == DirectResult::ok && f.shares.ended == 1);  // already ended
    CHECK(f.owner->trusted(a.peer));
    f.restart();
    CHECK(f.owner->ended(0) && f.owner->held_generation(a) == generation);

    // Opened again, by the person or by the other one's text: the same chat.
    auto other = a;
    other.scope[9] ^= 1;
    CHECK(f.owner->reopen(other) == DirectResult::stale && f.owner->ended(0));
    CHECK(f.owner->reopen(a) == DirectResult::ok && !f.owner->ended(0));
    CHECK(f.owner->reopen(a) == DirectResult::stale);
    f.restart();
    CHECK(!f.owner->ended(0) && f.owner->held_generation(a) == generation);
    CHECK(f.owner->end_chat(a) == DirectResult::ok);
    f.owner->text_arrived(0);
    CHECK(!f.owner->ended(0));
    // end (OTDC 7) stays the full End, of an ended chat too.
    CHECK(f.owner->end_chat(a) == DirectResult::ok && f.owner->ended(0));
    CHECK(f.owner->end(a) == DirectResult::ok);
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && !f.owner->ended(0));
    CHECK(f.packets.claims.empty() && f.pairing.retired_scope->second == a);
    // The old mark is not the next chat's in that slot.
    const auto next = contact(3);
    f.accept(next);
    CHECK(f.owner->scope_slot(next) == 0 && !f.owner->ended(0) && !f.owner->peer_shares(0));
}

void ended_chat_across_power_cuts() {
    // The one write of End: never made, then made just before the cut.
    for (const bool written : {false, true}) {
        Fixture f;
        const auto a = contact(1);
        f.accept(a);
        f.shares.needed[a.scope] = true;
        f.ended_store.fail_save = !written;
        f.ended_store.cut = written;
        CHECK(f.owner->end_chat(a) == DirectResult::unavailable);
        CHECK(!f.owner->ended(0) && f.shares.ended == 0);
        f.ended_store.fail_save = false;
        f.restart();
        CHECK(f.owner->ended(0) == written);
        CHECK(f.owner->entry(0).state == DirectEntryState::accepted && f.owner->entry(0).binding == a);
        CHECK(f.owner->end_chat(a) == DirectResult::ok && f.owner->ended(0));
    }
    // The link of an ended chat goes: every stop inside that leaves the chat
    // ended with its link, or ending and finished after the restart.
    for (const auto fault : {Kv::Fault::write, Kv::Fault::before_commit, Kv::Fault::after_commit}) {
        Fixture f;
        const auto a = contact(1);
        f.accept(a);
        f.shares.needed[a.scope] = true;
        CHECK(f.owner->end_chat(a) == DirectResult::ok);
        f.storage.fault = fault;
        CHECK(f.owner->end(a) == DirectResult::unavailable);
        f.restart();
        const auto state = f.owner->entry(0).state;
        CHECK(fault == Kv::Fault::after_commit ? state == DirectEntryState::empty
                                               : state == DirectEntryState::accepted && f.owner->ended(0));
    }
    // A cleared mark that was not saved is made good by the next change.
    Fixture f;
    const auto a = contact(1), b = contact(2);
    f.accept(a);
    f.accept(b);
    f.shares.needed[a.scope] = true;
    CHECK(f.owner->end_chat(a) == DirectResult::ok);
    f.ended_store.fail_save = true;
    f.owner->text_arrived(0);
    CHECK(!f.owner->ended(0));
    f.ended_store.fail_save = false;
    f.owner->set_peer_shares(1, true);
    f.restart();
    CHECK(!f.owner->ended(0) && f.owner->peer_shares(1) && !f.owner->peer_shares(0));
    // A record that cannot be read is not written over; a damaged one marks nothing.
    f.shares.needed[b.scope] = true;
    f.ended_store.fail_load = true;
    f.restart();
    const auto saves = f.ended_store.saves;
    CHECK(!f.owner->peer_shares(1) && f.owner->end_chat(b) == DirectResult::unavailable);
    CHECK(f.ended_store.saves == saves);
    f.ended_store.fail_load = false;
    CHECK(f.owner->end_chat(b) == DirectResult::ok && f.owner->ended(1) && f.owner->peer_shares(1));
    (*f.ended_store.durable)[4] = 2;
    f.restart();
    CHECK(!f.owner->ended(1) && f.owner->entry(1).state == DirectEntryState::accepted);
}

void ended_chat_remove_block_and_places() {
    Fixture f;
    for (std::uint8_t i = 1; i <= DirectConversationOwner::kConversations; ++i) {
        f.accept(contact(i));
        f.shares.needed[contact(i).scope] = true;
    }
    // Remove: an open chat is refused as before, an ended one's link goes.
    CHECK(f.owner->forget(contact(1).peer) == DirectResult::refused);
    CHECK(f.owner->end_chat(contact(1)) == DirectResult::ok);
    CHECK(f.owner->forget(contact(1).peer) == DirectResult::ok);
    CHECK(f.owner->entry(0).state == DirectEntryState::empty && !f.owner->trusted(contact(1).peer));
    CHECK(f.pairing.retired_scope->second == contact(1));
    // Block, both ways.
    CHECK(f.owner->end_chat(contact(2)) == DirectResult::ok && f.owner->end_chat(contact(3)) == DirectResult::ok);
    CHECK(f.owner->block(contact(2)) == DirectResult::ok && f.owner->block_key(contact(3).peer) == DirectResult::ok);
    CHECK(f.owner->blocked(contact(2).peer) && f.owner->blocked(contact(3).peer));
    CHECK(f.owner->entry(1).state == DirectEntryState::empty && f.owner->entry(2).state == DirectEntryState::empty);

    // All eight places taken: an ended chat gives up its place only when
    // neither side is known to share, the one ended first before the others.
    for (std::uint8_t i = 21; i <= 23; ++i) f.accept(contact(i));
    f.pairing.review = contact(99);
    CHECK(f.begin() == DirectResult::full);
    for (const std::uint8_t i : {6, 5, 4}) {
        CHECK(f.owner->end_chat(contact(i)) == DirectResult::ok);
        f.shares.known[contact(i).scope] = true;
    }
    CHECK(f.begin() == DirectResult::full);
    CHECK(f.owner->ended(3) && f.owner->ended(4) && f.owner->ended(5));
    f.shares.known.clear();
    f.shares.known[contact(6).scope] = true;
    f.restart();  // the order outlives a restart
    f.accept(contact(99));
    CHECK(f.owner->scope_slot(contact(99)) == 4 && f.owner->ended(3) && f.owner->ended(5));
}

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"I-333 a quiet chat keeps its generation", &a_quiet_chat_keeps_its_generation},
        {"I-376 a trust list above the cap reads and shrinks", &trust_list_above_the_cap_reads_and_shrinks},
        {"route and review are not consent", &route_and_review_are_not_consent},
        {"consent and peer proof", &consent_and_peer_proof_precede_traffic},
        {"paired owners and peer decline (simulated F5)", &paired_owners_require_both_votes},
        {"stale actions, decline and expiry", &stale_actions_decline_and_expiry},
        {"I-414 a Decline reaches the other board", &a_decline_reaches_the_other_board},
        {"interrupted acceptance", &interrupted_acceptance_keeps_traffic_closed},
        {"fresh session after restart", &retained_consent_needs_fresh_session},
        {"exact persistent retirement", &retirement_is_exact_and_persistent},
        {"interrupted retirement recovery", &interrupted_retirement_reconciles_on_restart},
        {"slot reserved at begin", &accept_uses_the_slot_reserved_at_begin},
        {"bounded capacity", &capacity_reuses_ended_slots_and_preserves_blocks},
        {"scope cleanup before reuse", &scope_clear_precedes_slot_reuse},
        {"earlier catalog rows", &catalog_migrates_earlier_rows_once},
        {"block an unwanted invitation", &unwanted_invitation_can_be_blocked_before_consent},
        {"leftover half chat replaced (I-252)", &leftover_half_chat_is_replaced_by_a_new_attempt},
        {"failed attempt ends the request", &failed_attempt_ends_the_request},
        {"paced activation, one durable step per call (I-288)", &paced_activation_takes_one_durable_step_per_call},
        {"unfinished End keeps the catalog (I-323)", &unfinished_end_keeps_the_catalog},
        {"trust follows End, Remove and Block (D-295)", &trust_follows_end_remove_and_block},
        {"trust seeded, bounded, failing closed (D-295)", &trust_is_seeded_bounded_and_fails_closed},
        {"a blocked chat across a reboot, then Unblock (D-296)", &blocked_chat_across_reboot_and_unblock},
        {"contact secret halves follow the trust (D-296)", &contact_secret_halves_follow_the_trust},
        {"a replacement survives a stop before the old keys go", &a_replacement_survives_a_stop_before_the_old_keys_go},
        {"block by key from Contacts (D-309)", &block_by_key_from_contacts},
        {"again counters are saved and only rise (D-304)", &again_counters_are_saved_and_only_rise},
        {"starting again replaces only the same device (D-295)", &starting_again_replaces_only_the_same_device},
        {"an ended chat keeps its link while shared (I-538)", &ended_chat_keeps_its_link_while_shared},
        {"an ended chat across power cuts (I-538)", &ended_chat_across_power_cuts},
        {"an ended chat: Remove, Block and places (I-538)", &ended_chat_remove_block_and_places},
        {"a code that was not proven (I-539)", &a_code_that_was_not_proven},
        {"five wrong codes in half an hour (I-539)", &five_wrong_codes_in_half_an_hour},
        {"people nearby reads the catalog and trust (D-295)", &people_nearby_reads_the_catalog_and_trust},
    };
    for (const auto& test : tests) {
        scenario = test.first;
        test.second();
    }
    std::cout << "PASS " << std::size(tests) << " direct-conversation owner scenario groups\n";
}
