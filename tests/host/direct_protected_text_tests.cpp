// Simulated transport and ESP NVS. Both boards use real direct pairing, F5
// rekey and Packet-v1. Board A uses the native D-163 catalog and packet lanes.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wreturn-type"
#define main f5_status_regression_fixture_main
#include "f5_rekey_status_tests.cpp"
#undef main
#pragma GCC diagnostic pop

#include "direct_nvs_storage.hpp"
#include "opentrail/air_frame_version.hpp"
#include "opentrail/companion_direct_owner.hpp"
#include "opentrail/direct_text_session.hpp"
#include "opentrail/direct_conversation_radio.hpp"
#include "opentrail/discovery_peer_policy.hpp"
#include "opentrail/repeater_relay.hpp"

#include <optional>
#include <cstring>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

namespace fake {
void reset();
std::size_t changes();
extern std::size_t gets, stats, scans, sets, erases, commits;  // I-255 per-call work
std::size_t entries(const std::string& space);
}

// Before the I-255 read cache, the commit call alone read about 2,100 NVS items.
constexpr std::size_t kMaxReadsPerCall = 150;

// I-255: count the public-key operations each pairing call makes (linked with --wrap).
namespace crypto_count {
std::size_t verifies = 0, signs = 0, dh = 0;
}
extern "C" {
int __real_crypto_sign_verify_detached(const unsigned char*, const unsigned char*, unsigned long long,
                                       const unsigned char*);
int __wrap_crypto_sign_verify_detached(const unsigned char* sig, const unsigned char* m, unsigned long long n,
                                       const unsigned char* pk) {
    ++crypto_count::verifies;
    return __real_crypto_sign_verify_detached(sig, m, n, pk);
}
int __real_crypto_sign_detached(unsigned char*, unsigned long long*, const unsigned char*, unsigned long long,
                                const unsigned char*);
int __wrap_crypto_sign_detached(unsigned char* sig, unsigned long long* siglen, const unsigned char* m,
                                unsigned long long n, const unsigned char* sk) {
    ++crypto_count::signs;
    return __real_crypto_sign_detached(sig, siglen, m, n, sk);
}
int __real_crypto_scalarmult_curve25519(unsigned char*, const unsigned char*, const unsigned char*);
int __wrap_crypto_scalarmult_curve25519(unsigned char* q, const unsigned char* n, const unsigned char* p) {
    ++crypto_count::dh;
    return __real_crypto_scalarmult_curve25519(q, n, p);
}
int __real_crypto_scalarmult_curve25519_base(unsigned char*, const unsigned char*);
int __wrap_crypto_scalarmult_curve25519_base(unsigned char* q, const unsigned char* n) {
    ++crypto_count::dh;
    return __real_crypto_scalarmult_curve25519_base(q, n);
}
}

namespace direct_text_test {
namespace target = opentrail::target::heltec_v4_bench;
using namespace opentrail::companion;
using f5_test::active_case;
using Packet = f5_test::Packet;
using Rekey = f5_test::Rekey;
using Board = f5_test::Board;
using Side = f5_test::Side;
using Owner = DirectConversationOwner;
using Native = target::PairingNvsStorage;
using Store = Native::Store;
using Error = persistence::PersistentKvBackendError;
using Text = DirectTextSession;
using Ticket = SelectedEnrollmentRequest;
constexpr auto kPurpose = EnrollmentCandidateSession::kDirectPairingGroup;

radio::ByteView view(const Packet& packet) { return {packet.data(), packet.size()}; }

class MemoryCatalog final : public persistence::PersistentKvBackend {
public:
    Error read_blob(const char*, const char*, const char*, std::uint8_t* bytes,
                    std::size_t capacity, std::size_t& size) override {
        size = value_ ? value_->size() : 0;
        if (!value_) return Error::not_found;
        CHECK(capacity == size);
        std::copy(value_->begin(), value_->end(), bytes);
        return Error::none;
    }
    Error write_blob(const char*, const char*, const char*, const std::uint8_t* bytes,
                     std::size_t size) override {
        CHECK(!staged_ && size == Owner::kCatalogBytes);
        staged_.emplace();
        std::copy_n(bytes, size, staged_->data());
        return Error::none;
    }
    Error erase_key(const char*, const char*, const char*) override { return Error::invalid_argument; }
    Error commit(const char*, const char*) override {
        CHECK(staged_);
        value_.swap(staged_);
        staged_.reset();
        return Error::none;
    }
private:
    using Record = std::array<std::uint8_t, Owner::kCatalogBytes>;
    std::optional<Record> value_, staged_;
};

class QueuedRadio final : public radio::RadioTransport {
public:
    std::size_t mtu() const override { return 163; }
    radio::TransportStatus status() const override {
        radio::TransportStatus result{};
        result.mtu_bytes = mtu();
        result.state = radio::RadioState::idle;
        result.transmit_queue_depth = queued ? 1 : 0;
        return result;
    }
    radio::SendResult send(radio::ByteView frame, std::uint64_t) override {
        if (queued) return {radio::RadioError::queue_full, 0};
        queued.emplace(frame.data, frame.data + frame.size);
        return {radio::RadioError::none, frame.size};
    }
    radio::SendResult send_as(radio::ByteView frame, std::uint64_t now, radio::AirPriority priority) override {
        const auto sent = send(frame, now);
        if (sent.accepted()) asked = priority;
        return sent;
    }
    radio::AirPriority asked{};  // how soon the queued frame may go (I-633)
    radio::ReceiveResult receive(radio::MutableByteView) override { return {}; }
    void service(std::uint64_t) override {}
    Packet launch(Text& session, std::uint64_t now) {
        CHECK(queued);
        CHECK(session.frame_eligible(view(*queued), now));
        auto frame = *queued;
        queued.reset();
        return frame;
    }
    std::optional<Packet> queued;
};

class PacketClaims final : public DirectPacketPort, public DirectTextStoragePort {
public:
    PacketClaims(QueuedRadio& radio, Native* native) : radio_(radio), native_(native) {}
    bool claim(const DirectIdentity& scope, std::uint64_t generation) override {
        CHECK(!generation_);
        if (native_) {
            claim_ = native_->claim_packets(scope, generation);
            if (!claim_) return false;
            constexpr std::array<Store, 4> lanes{Store::packet_data_tx, Store::packet_ack_tx,
                                                Store::packet_data_rx, Store::packet_ack_rx};
            for (std::size_t i = 0; i < lanes.size(); ++i)
                views_[i].emplace(*native_, lanes[i], *claim_);
        }
        scope_ = scope;
        generation_ = generation;
        return true;
    }
    bool quiesce_and_retire(const DirectIdentity& scope, std::uint64_t generation) override {
        if (!generation_) return !native_ || native_->retire_packets(scope, generation);
        if (scope != scope_ || generation != generation_) return false;
        if (consumer_) consumer_->close();
        radio_.queued.reset();
        for (auto& lane : views_) lane.reset();
        claim_.reset();
        generation_ = 0;
        return !native_ || native_->retire_packets(scope, generation);
    }
    Lanes packet_lanes(std::size_t slot, const DirectIdentity& scope, std::uint64_t generation) override {
        ++borrows;
        if (!scope_slot || *scope_slot != slot || scope != scope_ || generation != generation_) return {};
        Lanes result{};
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] = native_ ? static_cast<persistence::PersistentStorage*>(&*views_[i]) : &memory_[i];
        return result;
    }
    void bind(Text& session) { consumer_ = &session; }
    std::optional<std::size_t> scope_slot;
    unsigned borrows{};
private:
    QueuedRadio& radio_;
    Native* native_;
    Text* consumer_{};
    DirectIdentity scope_{};
    std::uint64_t generation_{};
    std::optional<Native::PacketClaim> claim_;
    std::array<std::optional<Native::PacketView>, 4> views_{};
    std::array<CallbackStorage, 4> memory_{};
};

class AuthenticatedPairing final : public DirectPairingPort {
public:
    AuthenticatedPairing(Side& side, target::DirectNvsStorage* native_scope)
        : side_(side), native_scope_(native_scope) {}
    bool begin(const Ticket& ticket, std::size_t slot) override {
        return slot < target::DirectNvsStorage::kScopeCount && side_.board.request.pending() && exact(ticket);
    }
    std::optional<DirectBinding> reviewed(const Ticket& ticket) override {
        if (!exact(ticket)) return std::nullopt;
        const auto proof = side_.board.session->direct_reviewed();
        if (!proof) return std::nullopt;
        return DirectBinding{proof->peer, proof->scope};
    }
    bool commit_local_vote(const Ticket& ticket, const DirectBinding& binding) override {
        return exact(ticket) && side_.board.session->commit_direct_vote({binding.peer, binding.scope});
    }
    bool peer_committed(const Ticket& ticket, const DirectBinding& binding) override {
        return exact(ticket) && side_.board.session->direct_peer_committed({binding.peer, binding.scope});
    }
    bool failed(const Ticket&) override { return false; }
    void cancel(const Ticket&) override { (void)side_.board.session->cancel(); }
    bool retire_scope(std::size_t slot, const DirectBinding&) override {
        if (side_.rekey) side_.rekey->retire_traffic();
        return !native_scope_ || native_scope_->clear_scope(slot);
    }
    std::uint64_t ready_session(const DirectBinding& binding) const override {
        if (!side_.rekey || !side_.rekey->ready_for_scope(binding.peer, binding.scope, kPurpose)) return 0;
        return side_.rekey->active_generation();
    }
    void open_rekey(std::size_t slot) {
        auto& board = side_.board;
        side_.refill_entropy();
        auto& evidence = board.backend.at(0, EvaluationNamespace::enrollment);
        side_.trust_view.emplace(board.journal, evidence, board.binding, board.completion,
                                 f5_test::local_identity(board));
        auto* native = native_scope_ ? native_scope_->scope(slot) : nullptr;
        persistence::PersistentStorage& state = native ? native->external(Store::f5_state) : side_.state;
        persistence::PersistentStorage& tail = native ? native->external(Store::f5_state_tail) : side_.tail;
        side_.rekey.emplace(Rekey::Stores{board.identity, board.journal,
            board.backend.at(0, EvaluationNamespace::membership), evidence, board.binding, state, tail},
            board.random, kPurpose, &Side::clock, &side_,
            Rekey::Trust{&Side::trust, &side_, &Side::seed_allowed, &Side::trust_guard});
        CHECK(side_.rekey->initialize());
    }
private:
    bool exact(const Ticket& ticket) const {
        // The underlying fixture drives the exact local code/role/context.
        // Retain its request handle for post-handshake admission, since F5 consumes it.
        const auto& current = side_.board.authority.value;
        const auto role = side_.board.role == InvitationRole::initiator
            ? CompanionEnrollmentRole::initiator : CompanionEnrollmentRole::responder;
        return ticket.connection_handle == 8 && ticket.delivery_token == 9 &&
            ticket.exchange_id == 10 && ticket.pairing_code == f5_test::pairing_code &&
            ticket.role == role && ticket.authority == current.context;
    }
    Side& side_;
    target::DirectNvsStorage* native_scope_;
};

void begin(Owner& owner, Board& board) {
    const auto role = board.role == InvitationRole::initiator
        ? CompanionEnrollmentRole::initiator : CompanionEnrollmentRole::responder;
    CHECK(owner.load());
    CHECK(owner.begin(board.authority.value, 8, 9, 10, role, f5_test::pairing_code) == DirectResult::ok);
}

void expect_text(Text& session, const Packet& expected, std::uint32_t id, std::uint64_t now) {
    const auto received = session.take_received(now);
    CHECK(received && received->identity.message_id == id && received->identity.counter);
    CHECK(received->size == expected.size());
    CHECK(std::equal(expected.begin(), expected.end(), received->bytes.begin()));
    CHECK(!session.take_received(now));
}

Packet offer(Text& session, QueuedRadio& radio, std::uint32_t id, const Packet& text, std::uint64_t now) {
    CHECK(!radio.queued);
    CHECK(session.send_text(id, view(text), now));
    CHECK(!radio.queued && session.send_state() == Text::SendState::queued);
    session.service(now);
    CHECK(radio.queued);
    auto changed = *radio.queued;
    changed.back() ^= 1;
    CHECK(!session.frame_eligible(view(changed), now));
    return radio.launch(session, now);
}

// The direct pairing writes its live records, completion included, into the
// conversation's own scope on the target storage, and End clears them.
void native_scope_pairing(bool code_proof) {
    f5_test::active_case = "direct pairing over a native conversation scope";
    fake::reset();
    target::DirectNvsStorage native;
    CHECK(native.ready());
    auto& scope = *native.scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    // I-539: a chat by code, as the board makes it, proves the code first.
    const std::uint32_t proof = code_proof ? f5_test::pairing_code : 0;
    MemoryCatalog catalog_a, catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores, proof);
    Board board_b(InvitationRole::responder, 81, 50100, true, nullptr, proof);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio radio_a, radio_b;
    PacketClaims lanes_a(radio_a, nullptr), lanes_b(radio_b, nullptr);
    AuthenticatedPairing pairing_a(a, &native), pairing_b(b, nullptr);
    Owner owner_a(catalog_a, pairing_a, lanes_a), owner_b(catalog_b, pairing_b, lanes_b);
    begin(owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    limits.code_proof = code_proof;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(!code_proof || (board_a.session->code_proven() && board_b.session->code_proven()));
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a.scope_slot(*binding_a) == std::optional<std::size_t>{0});
    {
        PairingCompletionJournal live(scope.external(Store::completion));
        CHECK(live.initialize() && live.snapshot().phase == PairingCompletionPhase::peer_confirmed);
        CHECK(live.snapshot().peer == binding_a->peer && live.snapshot().transaction == binding_a->scope);
    }
    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    CHECK(owner_a.end(*binding_a) == DirectResult::ok && !owner_a.scope_slot(*binding_a));
    PairingCompletionJournal cleared(scope.external(Store::completion));
    CHECK(cleared.initialize() && cleared.snapshot().phase == PairingCompletionPhase::none);
}


// I-255: board A's pairing records live in a native conversation scope, as on
// the board. Every coordinator service call is measured: NVS reads, durable
// writes and erases, full scans of the partition and signature checks. At the
// 2026-12-09 bench the call that took the peer's Prepared receipt, committed
// and made the Committed receipt blocked the main task for 6 s.
struct CallCost {
    std::size_t reads{}, writes{}, scans{}, verifies{};
};
struct PairingCost {
    CallCost largest{}, total{}, accept{};  // accept: the phone's Accept on board A
    std::size_t calls{};
    bool paired{};
    std::optional<std::size_t> tracked, actual;
};

PairingCost measure_native_scope_pairing(bool one_step) {
    fake::reset();
    target::DirectNvsStorage native;
    CHECK(native.ready());
    auto& scope = *native.scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_a, catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    board_a.adapter->stage_saves(one_step);  // as the board runtime sets both
    board_b.adapter->stage_saves(one_step);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio radio_a, radio_b;
    PacketClaims lanes_a(radio_a, nullptr), lanes_b(radio_b, nullptr);
    AuthenticatedPairing pairing_a(a, &native), pairing_b(b, nullptr);
    Owner owner_a(catalog_a, pairing_a, lanes_a), owner_b(catalog_b, pairing_b, lanes_b);
    begin(owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a;
    Limits limits{};
    limits.direct_completion = true;
    limits.one_step_per_service = one_step;
    native.reset_stats();
    PairingCost cost;
    CallCost at{};
    std::size_t at_step = 0;
    const auto now = [] {
        return CallCost{fake::gets, fake::sets + fake::erases, fake::scans, crypto_count::verifies};
    };

    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            const auto accept_at = now();
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            const auto accepted = now();
            cost.accept = {accepted.reads - accept_at.reads, accepted.writes - accept_at.writes,
                           accepted.scans - accept_at.scans, accepted.verifies - accept_at.verifies};
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
        }, [&](bool board, bool after, std::size_t step) {
            if (!board) return;  // board B keeps its records in host memory
            if (!after) { at = now(); at_step = step; return; }
            const auto n = now();
            const CallCost call{n.reads - at.reads, n.writes - at.writes, n.scans - at.scans,
                                n.verifies - at.verifies};
            if (call.writes >= 10) {
                std::fprintf(stderr, "I-255 %s call at step %zu->%zu: writes=%zu reads=%zu verifies=%zu\n",
                             one_step ? "paced" : "old", at_step, step, call.writes, call.reads, call.verifies);
            }
            ++cost.calls;
            cost.largest.reads = std::max(cost.largest.reads, call.reads);
            cost.largest.writes = std::max(cost.largest.writes, call.writes);
            cost.largest.scans = std::max(cost.largest.scans, call.scans);
            cost.largest.verifies = std::max(cost.largest.verifies, call.verifies);
            cost.total.reads += call.reads;
            cost.total.writes += call.writes;
            cost.total.scans += call.scans;
            cost.total.verifies += call.verifies;
        });
    cost.paired = result.a == Outcome::paired && result.b == Outcome::paired && binding_a.has_value();
    cost.tracked = native.tracked_entries();
    cost.actual = fake::entries(target::DirectNvsStorage::kNamespace);
    const auto stats = native.stats();
    CHECK(stats.writes == cost.total.writes + cost.accept.writes && stats.scans <= 1);
    return cost;
}

void native_scope_pairing_bounded() {
    f5_test::active_case = "I-255: one pairing step per call, bounded storage work";
    const auto before = measure_native_scope_pairing(false);
    const auto after = measure_native_scope_pairing(true);
    std::fprintf(stderr, "I-255 largest call: before reads=%zu writes=%zu scans=%zu verifies=%zu; "
                 "after reads=%zu writes=%zu scans=%zu verifies=%zu (calls %zu, total reads %zu writes %zu scans %zu)\n",
                 before.largest.reads, before.largest.writes, before.largest.scans, before.largest.verifies,
                 after.largest.reads, after.largest.writes, after.largest.scans, after.largest.verifies,
                 after.calls, after.total.reads, after.total.writes, after.total.scans);
    std::fprintf(stderr, "I-255 accept: reads=%zu writes=%zu scans=%zu verifies=%zu\n", after.accept.reads,
                 after.accept.writes, after.accept.scans, after.accept.verifies);
    CHECK(before.paired && after.paired);
    // The same records are written either way.
    CHECK(before.total.writes == after.total.writes);
    // Old pacing: one call took the Prepared receipt, committed and made the
    // Committed receipt (12 + 38 writes and erases).
    CHECK(before.largest.writes >= 50);
    // One step and one durable save per call: no call makes more than one
    // record save (18 writes: the confirmed code's evidence, binding and
    // completion records), was 50.
    CHECK(after.largest.writes <= 18 && after.largest.verifies <= 6);
    CHECK(after.largest.reads <= kMaxReadsPerCall);
    // The partition is scanned at most once per attempt, not twice per write.
    CHECK(after.total.scans <= 1 && after.largest.scans <= 1);
    // The tracked count is the namespace's real entry count.
    CHECK(after.tracked && after.tracked == after.actual);
    CHECK(before.tracked && before.tracked == before.actual);
}

// I-255 (review of PR #408): with staged saves a chat attempt can stop between
// commit stages, on the phone's cancel or its deadline. Board A keeps its
// records in a native conversation scope. Neither board then has a chat (both
// finishes refused, the phone is told the attempt failed), A's row is the
// half chat that End chat or a new attempt with the same device (I-252)
// retires, that clears every record of the scope, and the same scope then
// pairs a full chat.
void native_scope_interrupted_commit() {
    for (const bool deadline : {false, true}) {
        for (unsigned after_stage = 1; after_stage <= 3; ++after_stage) {
            f5_test::active_case = deadline ? "I-255: deadline between commit stages (native scope)"
                                            : "I-255: cancel between commit stages (native scope)";
            fake::reset();
            target::DirectNvsStorage native;
            CHECK(native.ready());
            auto& scope = *native.scope(0);
            const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
                &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
                &scope, &scope, scope.archive_capacity()};
            const auto attempt = [&](bool interrupt) {
                MemoryCatalog catalog_a, catalog_b;
                Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
                Board board_b(InvitationRole::responder, 81, 50100, true);
                board_a.adapter->stage_saves(true);
                board_b.adapter->stage_saves(true);
                Side a(board_a, 31), b(board_b, 131);
                QueuedRadio radio_a, radio_b;
                PacketClaims lanes_a(radio_a, nullptr), lanes_b(radio_b, nullptr);
                AuthenticatedPairing pairing_a(a, &native), pairing_b(b, nullptr);
                Owner owner_a(catalog_a, pairing_a, lanes_a), owner_b(catalog_b, pairing_b, lanes_b);
                begin(owner_a, board_a);
                begin(owner_b, board_b);
                const auto ticket_a = owner_a.request(), ticket_b = owner_b.request();
                std::optional<DirectBinding> binding_a, binding_b;
                Limits limits{};
                limits.direct_completion = true;
                limits.one_step_per_service = true;
                unsigned seen = 0;
                bool stopped = false;
                const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
                    pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
                        if (!binding_a) {
                            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
                            if (!review_a || !review_b) return;
                            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
                            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
                            binding_a = review_a;
                            binding_b = review_b;
                            return;
                        }
                        if (!interrupt || stopped ||
                            board_a.session->pairing_completion().phase != PairingCompletionPhase::completing) return;
                        if (++seen < after_stage) return;  // one commit stage per tick
                        if (deadline) board_a.clock_base_ms += 400000;  // past the request deadline
                        else CHECK(board_a.request.cancel_exact(board_a.request.request()));
                        stopped = true;
                    });
                CHECK(binding_a && binding_b);
                if (!interrupt) {
                    CHECK(result.a == Outcome::paired && result.b == Outcome::paired);
                    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
                    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
                    return;
                }
                CHECK(stopped && result.a == Outcome::failed);
                // Stopped inside the commit, or (deadline after stage 3) with the commit
                // done and its Committed receipt never sent: the public journal was
                // already committed, so the completion record says so.
                CHECK(result.completion_a.phase == PairingCompletionPhase::completing ||
                      (deadline && after_stage == 3 && result.completion_a.phase == PairingCompletionPhase::committed));
                // No chat on either board: A never sends its Committed receipt.
                CHECK(!board_a.session->direct_peer_committed({binding_a->peer, binding_a->scope}));
                CHECK(!board_b.session->direct_peer_committed({binding_b->peer, binding_b->scope}));
                CHECK(owner_a.finish(board_a.authority.value, ticket_a) != DirectResult::ok);
                CHECK(owner_b.finish(board_b.authority.value, ticket_b) != DirectResult::ok);
                // End chat on A's half chat clears every record of its scope.
                board_a.adapter.reset();
                (void)board_a.session->close();
                board_a.session.reset();
                CHECK(owner_a.end(*binding_a) == DirectResult::ok && !owner_a.scope_slot(*binding_a));
                PairingCompletionJournal cleared(scope.external(Store::completion));
                CHECK(cleared.initialize() && cleared.snapshot().phase == PairingCompletionPhase::none);
                CHECK(native.tracked_entries() == fake::entries(target::DirectNvsStorage::kNamespace));
            };
            attempt(true);
            attempt(false);  // the cleared scope pairs a full chat
            CHECK(native.tracked_entries() == fake::entries(target::DirectNvsStorage::kNamespace));
        }
    }
}

void exercise() {
    fake::reset();
    Native native_packets;
    target::DirectNvsStorage native_catalog;
    CHECK(native_packets.ready() && native_catalog.ready());
    MemoryCatalog host_catalog;
    Board board_a(InvitationRole::initiator, 1, 100, true);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio radio_a, radio_b;
    PacketClaims lanes_a(radio_a, &native_packets), lanes_b(radio_b, nullptr);
    AuthenticatedPairing pairing_a(a, &native_catalog), pairing_b(b, nullptr);
    Owner owner_a(native_catalog, pairing_a, lanes_a), owner_b(host_catalog, pairing_b, lanes_b);
    begin(owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a, binding_b;

    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(review_a->scope == review_b->scope && review_a->peer != review_b->peer);
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    lanes_a.scope_slot = owner_a.scope_slot(*binding_a);
    lanes_b.scope_slot = owner_b.scope_slot(*binding_b);
    CHECK(lanes_a.scope_slot && *lanes_a.scope_slot < target::DirectNvsStorage::kScopeCount && lanes_b.scope_slot);

    pairing_a.open_rekey(*lanes_a.scope_slot);
    pairing_b.open_rekey(*lanes_b.scope_slot);
    f5_test::finish(a, b, f5_test::start(a), 2);
    CHECK(a.rekey->ready_for_scope(binding_a->peer, binding_a->scope, kPurpose));
    CHECK(!a.rekey->ready_for_scope(binding_b->peer, binding_a->scope, kPurpose));
    CHECK(!a.rekey->ready_for_scope(binding_a->peer, binding_a->scope, f5_test::pairing_code));
    auto other_scope = *binding_a;
    ++other_scope.scope[0];
    CHECK(!a.rekey->ready_for_scope(binding_a->peer, other_scope.scope, kPurpose));

    // A valid fresh cryptographic session cannot bypass the durable bilateral owner gate.
    f5_test::active_case = "local consent alone blocks packet views and text";
    const auto before = fake::changes();
    Text premature(owner_a, *binding_a, *a.rekey, lanes_a, radio_a);
    CHECK(!premature.start(a.now, a.now + 60000));
    CHECK(owner_a.activate(*binding_a) != DirectResult::ok);
    CHECK(!owner_a.traffic_grant(*binding_a) && lanes_a.borrows == 0 && fake::changes() == before);
    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    CHECK(owner_a.activate(*binding_a) == DirectResult::ok && owner_b.activate(*binding_b) == DirectResult::ok);
    const auto grant = owner_a.traffic_grant(*binding_a);
    CHECK(grant && grant->slot == *lanes_a.scope_slot && grant->session == a.rekey->active_generation());
    CHECK(!owner_a.traffic_grant(other_scope));

    f5_test::active_case = "scoped Packet-v1 bilateral text, ACK and replay";
    Text text_a(owner_a, *binding_a, *a.rekey, lanes_a, radio_a),
         text_b(owner_b, *binding_b, *b.rekey, lanes_b, radio_b);
    lanes_a.bind(text_a);
    lanes_b.bind(text_b);
    CHECK(text_a.start(a.now, a.now + 60000) && text_b.start(b.now, b.now + 60000));
    const Packet long_text(90, 'a'), peer_text{'B', 0x20, 0xf0, 0x9f, 0x9a, 0xb2, 0x0a};
    auto invalid = Packet(91, 'x');
    const auto initialized = fake::changes();
    CHECK(!text_a.send_text(1, view(invalid), a.now) && fake::changes() == initialized && !radio_a.queued);
    CHECK(text_a.send_text(3, view(long_text), a.now));
    const auto before_ingress = fake::changes();
    active_case = "peer B submits and launches text";
    const auto from_b = offer(text_b, radio_b, 2, peer_text, b.now);
    invalid = from_b;
    invalid.back() ^= 1;
    CHECK(text_a.receive(view(invalid), a.now) == Text::Ingress::refused && fake::changes() == before_ingress);
    CHECK(text_a.receive(view(from_b), a.now) == Text::Ingress::delivered);
    CHECK(fake::changes() > before_ingress);
    expect_text(text_a, peer_text, 2, a.now);
    text_a.service(a.now);
    // The earlier DATA is still pending when these ACKs reach the shared queue.
    // ACK retains the exact launch identity until it leaves the transport.
    active_case = "board A launches an ACK before its queued DATA";
    const auto ack_a = radio_a.launch(text_a, a.now);
    CHECK(ack_a[3] == static_cast<std::uint8_t>(protocol::v1::Type::ack));
    CHECK(text_a.send_state() == Text::SendState::queued);
    CHECK(text_b.receive(view(ack_a), b.now) == Text::Ingress::acknowledged);
    CHECK(text_b.send_state() == Text::SendState::acknowledged);
    const auto received = fake::changes();
    CHECK(text_a.receive(view(from_b), a.now) == Text::Ingress::duplicate);
    CHECK(!text_a.take_received(a.now) && fake::changes() == received);
    text_a.service(a.now);
    active_case = "board A launches the cached duplicate ACK";
    CHECK(radio_a.launch(text_a, a.now) == ack_a);

    // An ACK-required send rejected as busy follows its regular retry interval.
    a.now += 3999;
    text_a.service(a.now);
    CHECK(!radio_a.queued);
    ++a.now;
    text_a.service(a.now);
    active_case = "board A launches the deferred DATA";
    const auto from_a = radio_a.launch(text_a, a.now);
    CHECK(from_a.size() == 158 && text_b.receive(view(from_a), b.now) == Text::Ingress::delivered);
    expect_text(text_b, long_text, 3, b.now);
    text_b.service(b.now);
    active_case = "peer B launches its ACK";
    const auto ack_b = radio_b.launch(text_b, b.now);
    CHECK(text_a.receive(view(ack_b), a.now) == Text::Ingress::acknowledged);

    f5_test::active_case = "requirement 7: a direct location frame on the same lease";
    namespace loc = location::v1;
    const auto scope_id = direct_location_scope_id(binding_a->scope);
    CHECK(scope_id != 0 && scope_id == text_b.location_scope() && scope_id == text_a.location_scope());
    std::uint64_t little = 0;
    for (int i = 7; i >= 0; --i) little = (little << 8) | binding_a->scope[static_cast<std::size_t>(i)];
    CHECK(scope_id == little);
    const loc::Frame here{{loc::ScopeKind::direct, scope_id, 0, {}}, loc::Event::position, {515000, -1250000}, 1500};
    auto wrong = here;
    wrong.scope.id ^= 1;
    const auto quiet = fake::changes();
    CHECK(!text_b.send_location(kDirectLocationIdBit | 1, wrong, b.now));
    CHECK(!text_b.send_location(1, here, b.now));  // the phone's ID space
    CHECK(!text_b.send_text(kDirectLocationIdBit | 9, view(peer_text), b.now));
    CHECK(fake::changes() == quiet && !radio_b.queued && text_b.send_state() == Text::SendState::acknowledged);
    CHECK(text_b.send_location(kDirectLocationIdBit | 1, here, b.now) && text_b.location_in_flight());
    // One DATA at a time: text and another position wait.
    CHECK(!text_b.send_text(9, view(peer_text), b.now));
    CHECK(!text_b.send_location(kDirectLocationIdBit | 2, here, b.now));
    text_b.service(b.now);
    const auto position_b = radio_b.launch(text_b, b.now);
    CHECK(text_a.receive(view(position_b), a.now) == Text::Ingress::delivered);
    const auto got = text_a.take_received(a.now);
    CHECK(got && got->kind == Text::Payload::location && got->size == 0 &&
          got->location.event == loc::Event::position && got->location.scope.id == scope_id &&
          got->location.position.latitude_e4 == 515000 && got->location.position.longitude_e4 == -1250000 &&
          got->location.fix_age_ms == 1500 && (got->identity.message_id & kDirectLocationIdBit));
    CHECK(!text_a.take_received(a.now));
    text_a.service(a.now);
    const auto ack_position = radio_a.launch(text_a, a.now);
    CHECK(text_b.receive(view(ack_position), b.now) == Text::Ingress::location_acknowledged);
    // The earlier text's state is untouched by the position's ACK.
    CHECK(!text_b.location_in_flight() && text_b.send_state() == Text::SendState::acknowledged);

    f5_test::active_case = "requirement 7: a lost location frame ends only itself";
    const loc::Frame stopped{{loc::ScopeKind::direct, scope_id, 0, {}}, loc::Event::stop, {}, 0};
    CHECK(text_b.send_location(kDirectLocationIdBit | 2, stopped, b.now));
    text_b.service(b.now);
    (void)radio_b.launch(text_b, b.now);  // never heard
    b.now += 4000;
    text_b.service(b.now);
    CHECK(!text_b.location_in_flight() && text_b.send_state() == Text::SendState::acknowledged && b.rekey->ready());
    CHECK(!radio_b.queued);

    f5_test::active_case = "I-213: text, location and receipt ID spaces never meet";
    static_assert(direct_text_id(1) && direct_text_id(0x7fffffffU) && !direct_text_id(0) &&
                  !direct_text_id(kDirectLocationIdBit | 1));
    static_assert(direct_location_id(kDirectLocationIdBit | 1) && direct_location_id(0xbfffffffU) &&
                  !direct_location_id(kDirectLocationIdBit) && !direct_location_id(kDirectReceiptIdBase | 1) &&
                  !direct_location_id(7));
    static_assert(direct_receipt_id(kDirectReceiptIdBase | 1) && direct_receipt_id(0xffffffffU) &&
                  !direct_receipt_id(kDirectReceiptIdBase) && !direct_receipt_id(0xbfffffffU) && !direct_receipt_id(7));
    static_assert((kDirectLocationIdBit | (kDirectIdSequenceLimit - 1)) < kDirectReceiptIdBase);
    for (std::uint32_t id : {1U, 0x7fffffffU, 0x80000001U, 0xbfffffffU, 0xc0000001U, 0xffffffffU})
        CHECK(int{direct_text_id(id)} + int{direct_location_id(id)} + int{direct_receipt_id(id)} == 1);

    f5_test::active_case = "I-213: the receipt frame names exactly one scope and one text id";
    std::array<std::uint8_t, direct_receipt::frame_bytes> receipt_frame{};
    const protocol::v1::View receipt_view{receipt_frame.data(), receipt_frame.size()};
    CHECK(direct_receipt::encode(scope_id, 0x01020304U, {receipt_frame.data(), receipt_frame.size()}) == 20);
    CHECK(receipt_frame[0] == 'O' && receipt_frame[1] == 'T' && receipt_frame[2] == 'C' && receipt_frame[3] == 'R' &&
          receipt_frame[4] == 1 && receipt_frame[5] == 1 && receipt_frame[16] == 1 && receipt_frame[19] == 4);
    CHECK(direct_receipt::decode(receipt_view, scope_id) == std::optional<std::uint32_t>{0x01020304U});
    CHECK(!direct_receipt::decode(receipt_view, scope_id ^ 1) && !direct_receipt::decode(receipt_view, 0));
    CHECK(!direct_receipt::decode({receipt_frame.data(), receipt_frame.size() - 1}, scope_id));
    CHECK(!otxt::decode(receipt_view).data);
    loc::Frame not_location{};
    CHECK(!loc::decode_frame(receipt_frame.data(), receipt_frame.size(), not_location));
    for (std::size_t i = 0; i < 8; ++i) {
        auto damaged = receipt_frame;
        damaged[i] ^= 1;
        CHECK(!direct_receipt::decode({damaged.data(), damaged.size()}, scope_id));
    }
    auto board_id = receipt_frame;
    board_id[16] = 0x80;
    CHECK(!direct_receipt::decode({board_id.data(), board_id.size()}, scope_id));
    std::array<std::uint8_t, direct_receipt::frame_bytes> unused{};
    CHECK(direct_receipt::encode(scope_id, 0, {unused.data(), unused.size()}) == 0 &&
          direct_receipt::encode(scope_id, kDirectLocationIdBit, {unused.data(), unused.size()}) == 0 &&
          direct_receipt::encode(0, 1, {unused.data(), unused.size()}) == 0 &&
          direct_receipt::encode(scope_id, 1, {unused.data(), unused.size() - 1}) == 0);

    f5_test::active_case = "I-213: a collected receipt on the same lease, ACKed, never a text";
    const auto no_receipt = fake::changes();
    CHECK(!text_b.send_receipt(kDirectLocationIdBit | 3, 4, b.now));  // location space
    CHECK(!text_b.send_receipt(3, 4, b.now));                         // phone space
    CHECK(!text_b.send_receipt(kDirectReceiptIdBase | 1, 0, b.now));
    CHECK(!text_b.send_receipt(kDirectReceiptIdBase | 1, kDirectLocationIdBit | 4, b.now));
    CHECK(!text_b.send_location(kDirectReceiptIdBase | 1, here, b.now));
    CHECK(fake::changes() == no_receipt && !radio_b.queued && !text_b.data_waiting());
    CHECK(text_b.send_receipt(kDirectReceiptIdBase | 1, 3, b.now) && text_b.receipt_in_flight() &&
          text_b.data_waiting());
    // One DATA at a time: text, a position and another receipt wait.
    CHECK(!text_b.send_text(9, view(peer_text), b.now));
    CHECK(!text_b.send_location(kDirectLocationIdBit | 3, here, b.now));
    CHECK(!text_b.send_receipt(kDirectReceiptIdBase | 2, 4, b.now));
    text_b.service(b.now);
    const auto receipt_b = radio_b.launch(text_b, b.now);
    CHECK(text_a.receive(view(receipt_b), a.now) == Text::Ingress::delivered);
    const auto receipt = text_a.take_received(a.now, false);  // taken even when the inbox is full
    CHECK(receipt && receipt->kind == Text::Payload::receipt && receipt->collected_id == 3 && receipt->size == 0 &&
          receipt->identity.message_id == (kDirectReceiptIdBase | 1));
    CHECK(!text_a.take_received(a.now));
    text_a.service(a.now);
    const auto ack_receipt = radio_a.launch(text_a, a.now);
    CHECK(text_b.receive(view(ack_receipt), b.now) == Text::Ingress::receipt_acknowledged);
    CHECK(!text_b.receipt_in_flight() && !text_b.data_waiting() &&
          text_b.send_state() == Text::SendState::acknowledged && b.rekey->ready());

    f5_test::active_case = "D-287: the name frame names exactly one scope; the public-name rules apply";
    const std::uint8_t ana[] = {'A', 'n', 'a'};
    std::array<std::uint8_t, direct_name::max_frame_bytes> name_frame{};
    CHECK(direct_name::encode(scope_id, ana, sizeof ana, {name_frame.data(), name_frame.size()}) == 19);
    CHECK(name_frame[0] == 'O' && name_frame[1] == 'T' && name_frame[2] == 'N' && name_frame[3] == 'M' &&
          name_frame[4] == 1 && name_frame[5] == 1 && name_frame[6] == 3 && name_frame[7] == 0 &&
          name_frame[15] == static_cast<std::uint8_t>(scope_id) && name_frame[16] == 'A' && name_frame[18] == 'a');
    const protocol::v1::View name_view{name_frame.data(), 19};
    const auto decoded_name = direct_name::decode(name_view, scope_id);
    CHECK(decoded_name && decoded_name->size == 3 && std::equal(ana, ana + 3, decoded_name->bytes.begin()));
    CHECK(!direct_name::decode(name_view, scope_id ^ 1) && !direct_name::decode(name_view, 0));
    CHECK(!direct_name::decode({name_frame.data(), 18}, scope_id) && !direct_name::decode({name_frame.data(), 20}, scope_id));
    for (std::size_t i = 0; i < 16; ++i) {
        auto damaged = name_frame;
        damaged[i] ^= 1;
        CHECK(!direct_name::decode({damaged.data(), 19}, scope_id));
    }
    // Never a receipt, a text or a position.
    CHECK(!direct_receipt::decode(name_view, scope_id) && !otxt::decode(name_view).data);
    CHECK(!loc::decode_frame(name_frame.data(), 19, not_location));
    const auto passes = [&](const std::vector<std::uint8_t>& name) {
        std::array<std::uint8_t, direct_name::max_frame_bytes> frame{};
        const auto size = direct_name::encode(scope_id, name.data(), name.size(), {frame.data(), frame.size()});
        return size != 0 && direct_name::decode({frame.data(), size}, scope_id).has_value() &&
               direct_name::valid(name.data(), name.size());
    };
    CHECK(passes({'A', 'n', 'a'}) && passes({'A', 'n', 'a', ' ', 'R', '.'}));
    CHECK(passes({0xd0, 0x90, 'n', 'a'}));                    // a Cyrillic A is a letter (the app compares skeletons)
    CHECK(!passes({'A', 0xe2, 0x80, 0x8b, 'n', 'a'}));        // a zero-width space
    CHECK(!passes({'A', 0xe2, 0x80, 0xae, 'n', 'a'}));        // a direction override
    CHECK(!passes({'A', 0x07}) && !passes({'A', 0x7f}));       // controls
    CHECK(!passes({' ', 'A'}) && !passes({'A', ' '}));         // leading or trailing space
    CHECK(!passes({'A', 0xc3}) && !passes({'A', 0xc0, 0x80})); // broken or overlong UTF-8
    CHECK(passes(std::vector<std::uint8_t>(40, 'x')) && !passes(std::vector<std::uint8_t>(41, 'x')));  // 40 characters
    std::vector<std::uint8_t> wide;
    for (int i = 0; i < 14; ++i) wide.insert(wide.end(), {0xe6, 0x97, 0xa5});  // 14 three-byte characters
    CHECK(passes(wide));
    wide.insert(wide.end(), {0xe6, 0x97, 0xa5});  // 45 bytes: more than the frame and the read hold
    std::array<std::uint8_t, direct_name::max_frame_bytes + 4> big{};
    CHECK(direct_name::encode(scope_id, wide.data(), wide.size(), {big.data(), big.size()}) == 0);
    // This board's own name: the whole stored name must pass, then it is fitted.
    CHECK(direct_name::own(ana, sizeof ana).size == 3);
    const std::uint8_t stored_hidden[] = {'A', 0xe2, 0x80, 0x8b, 'n', 'a'};
    CHECK(direct_name::own(stored_hidden, sizeof stored_hidden).size == 0);
    CHECK(direct_name::own(nullptr, 3).size == 0 && direct_name::own(ana, 0).size == 0);
    const auto fitted = direct_name::own(wide.data(), wide.size());  // 15 characters, 45 bytes
    CHECK(fitted.size == 42 && std::equal(wide.begin(), wide.begin() + 42, fitted.bytes.begin()));
    const std::vector<std::uint8_t> forty(40, 'x');
    CHECK(direct_name::own(forty.data(), forty.size()).size == 40);

    f5_test::active_case = "D-287: a name on the same lease, ACKed, never a text";
    const auto no_name = fake::changes();
    CHECK(!text_b.send_name(3, ana, sizeof ana, b.now));                         // phone space
    CHECK(!text_b.send_name(kDirectLocationIdBit | 3, ana, sizeof ana, b.now));  // location space
    CHECK(!text_b.send_name(kDirectReceiptIdBase | 2, ana, 0, b.now));
    CHECK(!text_b.send_name(kDirectReceiptIdBase | 2, wide.data(), wide.size(), b.now));
    CHECK(fake::changes() == no_name && !radio_b.queued && !text_b.data_waiting());
    CHECK(text_b.send_name(kDirectReceiptIdBase | 2, ana, sizeof ana, b.now) && text_b.name_in_flight() &&
          text_b.data_waiting());
    // One DATA at a time: text and a receipt wait.
    CHECK(!text_b.send_text(9, view(peer_text), b.now) && !text_b.send_receipt(kDirectReceiptIdBase | 3, 4, b.now));
    text_b.service(b.now);
    const auto name_b = radio_b.launch(text_b, b.now);
    CHECK(text_a.receive(view(name_b), a.now) == Text::Ingress::delivered);
    const auto got_name = text_a.take_received(a.now, false);  // taken even when the inbox is full
    CHECK(got_name && got_name->kind == Text::Payload::name && got_name->size == 3 &&
          std::equal(ana, ana + 3, got_name->bytes.begin()) &&
          got_name->identity.message_id == (kDirectReceiptIdBase | 2));
    CHECK(!text_a.take_received(a.now));
    text_a.service(a.now);
    const auto ack_name = radio_a.launch(text_a, a.now);
    CHECK(text_b.receive(view(ack_name), b.now) == Text::Ingress::name_acknowledged);
    CHECK(!text_b.name_in_flight() && !text_b.data_waiting() &&
          text_b.send_state() == Text::SendState::acknowledged && b.rekey->ready());

    // As a board on older firmware refuses every name: no ACK, the lease goes
    // on, and the sender is never told the other board stopped answering.
    f5_test::active_case = "D-287: a name outside the rules is refused before any ACK; only it ends";
    CHECK(text_b.send_name(kDirectReceiptIdBase | 4, stored_hidden, sizeof stored_hidden, b.now));
    for (int copy = 0; copy < Text::kDeliveryAttempts; ++copy) {
        text_b.service(b.now);
        const auto refused_name = radio_b.launch(text_b, b.now);
        const auto unchanged = fake::changes();
        CHECK(text_a.receive(view(refused_name), a.now) == Text::Ingress::refused);
        CHECK(!text_a.take_received(a.now) && fake::changes() == unchanged);
        text_a.service(a.now);
        CHECK(!radio_a.queued);  // no ACK
        b.now += Text::kAttemptIntervalMs;
    }
    text_b.service(b.now);
    CHECK(!text_b.name_in_flight() && !text_b.data_waiting() && !text_b.take_unanswered());
    CHECK(text_b.send_state() == Text::SendState::acknowledged && b.rekey->ready() && !radio_b.queued);

    f5_test::active_case = "durable block cancels stale queued DATA and refuses authenticated ingress";
    const auto late_b = offer(text_b, radio_b, 4, peer_text, b.now);
    CHECK(text_a.send_text(5, view(long_text), a.now));
    text_a.service(a.now);
    CHECK(radio_a.queued && text_a.frame_eligible(view(*radio_a.queued), a.now));
    const auto stale = *radio_a.queued;
    CHECK(owner_a.block(*binding_a) == DirectResult::ok && owner_a.blocked(binding_a->peer));
    CHECK(!radio_a.queued && !text_a.frame_eligible(view(stale), a.now));
    const auto blocked = fake::changes();
    CHECK(text_a.receive(view(late_b), a.now) == Text::Ingress::refused);
    CHECK(!text_a.send_text(6, view(long_text), a.now) && !text_a.take_received(a.now));
    CHECK(fake::changes() == blocked && !owner_a.traffic_grant(*binding_a));
    CHECK(owner_a.unblock(binding_a->peer) == DirectResult::ok);
    CHECK(owner_a.activate(*binding_a) != DirectResult::ok);
    CHECK(!owner_a.traffic_grant(*binding_a) && !text_a.frame_eligible(view(stale), a.now));

    // B's unanswered DATA hits the existing delivery deadline. I-320: only
    // that DATA ends (reported once); the F5 lease and its keys stay, nothing
    // stays queued, and the next text is taken on the same keys.
    b.now += 30000;
    text_b.service(b.now);
    CHECK(text_b.send_state() == Text::SendState::unanswered && !text_b.data_waiting() && b.rekey->ready());
    CHECK(text_b.take_unanswered() && !text_b.take_unanswered());
    CHECK(!radio_b.queued && text_b.send_text(7, view(peer_text), b.now));
    CHECK(text_b.send_state() == Text::SendState::queued);
}

// ---- F9 text: the board's chat radio over real scopes, rekey and Packet-v1 ----

// An endless deterministic random source, distinct per board.
class EndlessRandom final : public opentrail::security::SecureRandomSource {
public:
    explicit EndlessRandom(std::uint8_t seed) : seed_(seed) {}
    opentrail::security::EntropyState state() const override { return opentrail::security::EntropyState::ready; }
    opentrail::security::RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        for (std::size_t i = 0; i < size; ++i) {
            if (used_ == block_.size()) {
                std::array<std::uint8_t, 9> input{seed_};
                for (unsigned k = 0; k < 8; ++k) input[k + 1] = static_cast<std::uint8_t>(counter_ >> (8 * k));
                ++counter_;
                crypto_hash_sha256(block_.data(), input.data(), input.size());
                used_ = 0;
            }
            out[i] = block_[used_++];
        }
        return {opentrail::security::RandomFillError::none, size};
    }
private:
    std::uint8_t seed_;
    std::uint64_t counter_{0};
    std::array<std::uint8_t, 32> block_{};
    std::size_t used_{32};
};

// Read-only live (generation 0) records of one namespace, as the board lends them.
class LiveView final : public persistence::PersistentStorage {
public:
    LiveView(EvaluationGenerationBackend& backend, EvaluationNamespace space) : backend_(backend), space_(space) {}
    persistence::StorageReadResult read_slot(persistence::StorageDomain d, std::size_t s,
                                             persistence::MutableStorageByteView out) override {
        return backend_.read(0, space_, d, s, out);
    }
    persistence::StorageError erase_slot(persistence::StorageDomain, std::size_t) override { return denied; }
    persistence::StorageError write_slot(persistence::StorageDomain, std::size_t, std::size_t,
                                         persistence::StorageByteView) override { return denied; }
    persistence::StorageError sync_slot(persistence::StorageDomain, std::size_t) override { return denied; }
private:
    static constexpr auto denied = persistence::StorageError::invalid_argument;
    EvaluationGenerationBackend& backend_;
    EvaluationNamespace space_;
};

// The board side of the chat radio over the test boards. Board A lends its
// native D-163 scope and native packet inventory; board B its memory stores.
class BoardRadioPort final : public DirectRadioPort {
public:
    BoardRadioPort(Side& side, QueuedRadio& radio, target::DirectNvsStorage* scopes, Native* packets)
        : side_(side), radio_(radio), scopes_(scopes), packets_(packets) {}
    std::uint64_t now_ms() override { return side_.now; }
    bool scope_stores(std::size_t slot, DirectScopeStores& out) override {
        // I-191: a port may lend another side's memory stores (another chat).
        auto& board = lend ? lend->board : side_.board;
        if (scopes_) {
            auto* scope = scopes_->scope(slot);
            if (!scope) return false;
            membership_.emplace(*scope, EvaluationNamespace::membership);
            evidence_.emplace(*scope, EvaluationNamespace::enrollment);
            out = {&scope->external(Store::journal), &scope->external(Store::binding),
                   &scope->external(Store::completion), &*membership_, &*evidence_,
                   &scope->external(Store::f5_state), &scope->external(Store::f5_state_tail)};
            return true;
        }
        membership_.emplace(board.backend, EvaluationNamespace::membership);
        evidence_.emplace(board.backend, EvaluationNamespace::enrollment);
        auto& lent = lend ? *lend : side_;
        out = {&board.journal, &board.binding, &board.completion, &*membership_, &*evidence_,
               &lent.state, &lent.tail};
        return true;
    }
    persistence::PersistentStorage* acquire_identity() override {
        if (held) return nullptr;
        held = true;
        return &side_.board.identity;
    }
    void release_identity() override { held = false; }
    bool claim_lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        for (auto& lane : views_) lane.reset();
        claim_.reset();
        generation_ = 0;
        if (packets_) {
            claim_ = packets_->claim_packets(scope, generation);
            if (!claim_) return false;
            constexpr std::array<Store, 4> lanes{Store::packet_data_tx, Store::packet_ack_tx,
                                                Store::packet_data_rx, Store::packet_ack_rx};
            for (std::size_t i = 0; i < lanes.size(); ++i) views_[i].emplace(*packets_, lanes[i], *claim_);
        } else {
            for (auto& lane : memory_) lane = CallbackStorage{};
            owners_seen_.push_back(scope);
        }
        scope_ = scope;
        generation_ = generation;
        ++claims;
        return true;
    }
    // I-288: as the board composes it, the real storage's claim in steps.
    DirectClaimStep claim_lanes_step(const DirectIdentity& scope, std::uint64_t generation) override {
        if (!packets_) return DirectRadioPort::claim_lanes_step(scope, generation);
        for (auto& lane : views_) lane.reset();
        claim_.reset();
        generation_ = 0;
        std::optional<Native::PacketClaim> claimed;
        const auto step = packets_->claim_packets_step(scope, generation, 0, claimed);
        if (step == Native::PacketClaimStep::pending) return DirectClaimStep::pending;
        if (step != Native::PacketClaimStep::done || !claimed) return DirectClaimStep::failed;
        claim_ = claimed;
        constexpr std::array<Store, 4> lanes{Store::packet_data_tx, Store::packet_ack_tx,
                                            Store::packet_data_rx, Store::packet_ack_rx};
        for (std::size_t i = 0; i < lanes.size(); ++i) views_[i].emplace(*packets_, lanes[i], *claim_);
        scope_ = scope;
        generation_ = generation;
        ++claims;
        return DirectClaimStep::done;
    }
    DirectTextStoragePort::Lanes lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        if (!generation_ || scope != scope_ || generation != generation_) return {};
        DirectTextStoragePort::Lanes result{};
        for (std::size_t i = 0; i < result.size(); ++i)
            result[i] = packets_ ? static_cast<persistence::PersistentStorage*>(&*views_[i]) : &memory_[i];
        return result;
    }
    bool retire_lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        ++retires;
        // I-323: the lanes cannot be retired now (on the bench the packet
        // inventory was held by the board pair's failed boot probe, I-321).
        if (retire_fails) return false;
        if (generation_ && scope == scope_ && generation == generation_) {
            for (auto& lane : views_) lane.reset();
            generation_ = 0;
            if (!packets_) return true;
            const bool retired = packets_->retire_packets(*claim_);
            claim_.reset();
            return retired;
        }
        return !packets_ || packets_->retire_packets(scope, generation);
    }
    bool lanes_absent(const DirectIdentity& scope) override {
        if (packets_) return packets_->packet_owner_absent(scope);
        return std::find(owners_seen_.begin(), owners_seen_.end(), scope) == owners_seen_.end();
    }
    void discard_queued() override { radio_.queued.reset(); }

    bool held{false}, retire_fails{false};
    unsigned claims{0}, retires{0};
    // I-191: the memory stores this port lends instead of its own side's.
    Side* lend{nullptr};
private:
    Side& side_;
    QueuedRadio& radio_;
    target::DirectNvsStorage* scopes_;
    Native* packets_;
    std::optional<LiveView> membership_, evidence_;
    std::optional<Native::PacketClaim> claim_;
    std::array<std::optional<Native::PacketView>, 4> views_{};
    std::array<CallbackStorage, 4> memory_{};
    std::vector<DirectIdentity> owners_seen_;
    DirectIdentity scope_{};
    std::uint64_t generation_{0};
};

// The consent owner's pairing port: the fixture's authenticated pairing, with
// the fresh session read from the chat radio, as the board composes it.
class RadioPairing final : public DirectPairingPort {
public:
    RadioPairing(AuthenticatedPairing& pairing, target::DirectNvsStorage* scopes)
        : pairing_(pairing), scopes_(scopes) {}
    void bind(DirectConversationRadio& radio) { radio_ = &radio; }
    bool begin(const Ticket& t, std::size_t slot) override { return pairing_.begin(t, slot); }
    std::optional<DirectBinding> reviewed(const Ticket& t) override { return pairing_.reviewed(t); }
    bool commit_local_vote(const Ticket& t, const DirectBinding& b) override { return pairing_.commit_local_vote(t, b); }
    bool peer_committed(const Ticket& t, const DirectBinding& b) override { return pairing_.peer_committed(t, b); }
    bool failed(const Ticket& t) override { return pairing_.failed(t); }
    void cancel(const Ticket& t) override { pairing_.cancel(t); }
    bool retire_scope(std::size_t slot, const DirectBinding&) override {
        if (radio_) radio_->release_slot(slot);
        return !scopes_ || scopes_->clear_scope(slot);
    }
    std::uint64_t ready_session(const DirectBinding& binding) const override {
        return radio_ ? radio_->ready_session(binding) : 0;
    }
private:
    AuthenticatedPairing& pairing_;
    target::DirectNvsStorage* scopes_;
    DirectConversationRadio* radio_{};
};

struct Air {
    DirectConversationRadio& a;
    DirectConversationRadio& b;
    QueuedRadio& qa;
    QueuedRadio& qb;
    Side& sa;
    Side& sb;
    bool b_on{true};
    unsigned frames{0};
    unsigned a_frames{0};  // D-296: frames board A put on the air
    // I-288: board A's renewal passes (one durable activation step each) and
    // the most flash writes and erases any of them made.
    std::size_t renewal_passes{0}, renewal_max_writes{0}, renewal_activations{0};
    // Step passes (the activation not finished yet) and final passes (it
    // finished and the text session started), each with its most writes.
    std::size_t step_passes{0}, step_max_writes{0}, final_passes{0}, final_max_writes{0};
    // D-284: key renewal STARTs board A put on the air.
    unsigned a_starts{0};
    // The last Packet-v1 DATA board B put on the air (for a replay).
    std::optional<Packet> b_last_data{};
    // D-287: board A's Packet-v1 DATA never reaches B (as a board on older
    // firmware refuses a name frame: no ACK). Other frames still go.
    bool drop_a_data{false};
    // I-335 (bench 2026-12-13): every frame reaches the other board this long
    // after it went on the air (0: in the same tick). With a chat each board's
    // loop pass took about a second, so a frame was read about 2 s after it
    // was queued and a DATA's ACK came back 4.6 to 4.8 s after the DATA.
    std::uint64_t latency_ms{0};
    // The next this many copies of board A's Packet-v1 DATA are lost (sent
    // while B was itself transmitting).
    unsigned lose_a_data{0};
    // I-350: the next copies of each F5 handshake kind (index 1 to 7, from
    // either board) that are lost, and how many were.
    std::array<unsigned, 8> lose_kind{};
    // I-511: out of reach (nothing arrives), and the share of frames lost at a
    // weak signal, in percent, from its own repeatable random numbers.
    bool out_of_reach{false};
    unsigned weak_percent{0};
    std::uint32_t weak_seed{1};
    // I-511: packets are lost until a new handshake is answered.
    bool lose_packets_until_answer{false};
    unsigned lost_handshake{0};
    struct InFlight {
        std::uint64_t due{};
        bool to_b{};
        Packet frame;
    };
    std::vector<InFlight> flying{};
    // D-353: the last start offer that went on the air, for the newer-version check.
    std::optional<Packet> last_start_offer{};

    static bool start_offer(const Packet& frame) {
        return frame.size() > 5 && std::memcmp(frame.data(), "OTF5", 4) == 0 && frame[5] == 1;
    }
    static bool packet_data(const Packet& frame) {
        return frame.size() > 4 && frame[0] == 'O' && frame[1] == 'T' && frame[2] == 1 &&
               frame[3] == static_cast<std::uint8_t>(protocol::v1::Type::data);
    }
    bool lost(bool from_a, const Packet& frame) {
        if (out_of_reach) return true;
        if (lose_packets_until_answer) {
            if (frame.size() > 5 && std::memcmp(frame.data(), "OTF5", 4) == 0) {
                if (frame[5] == 2) lose_packets_until_answer = false;
            } else {
                return true;
            }
        }
        if (weak_percent) {
            weak_seed = weak_seed * 1664525U + 1013904223U;
            if ((weak_seed >> 16) % 100 < weak_percent) return true;
        }
        if (frame.size() > 5 && std::memcmp(frame.data(), "OTF5", 4) == 0 && frame[5] < lose_kind.size() &&
            lose_kind[frame[5]] != 0) {
            --lose_kind[frame[5]];
            ++lost_handshake;
            return true;
        }
        if (from_a && lose_a_data && packet_data(frame)) {
            --lose_a_data;
            return true;
        }
        return false;
    }
    // True when a frame went on the air.
    bool hop(DirectConversationRadio& from, QueuedRadio& queue, DirectConversationRadio* to, bool from_a) {
        if (!queue.queued) return false;
        const auto frame = *queue.queued;
        if (from.launch_allowed()) {
            queue.queued.reset();
            from.queue_drained();
            ++frames;
            if (from_a) ++a_frames;
            if (start_offer(frame)) last_start_offer = frame;
            // #584 review: every real frame (OTF5, pair packets) is a known
            // family at the version this firmware speaks.
            const auto air_version = opentrail::protocol::air::classify(frame.data(), frame.size());
            CHECK((air_version.family == opentrail::protocol::air::Family::f5_rekey ||
                   air_version.family == opentrail::protocol::air::Family::pair_packet) && !air_version.newer());
            const bool gone = !to || lost(from_a, frame);
            if (!gone) {
                if (latency_ms == 0) (void)to->on_receive(frame.data(), frame.size());
                else flying.push_back(InFlight{sa.now + latency_ms, from_a, frame});
            }
            return true;
        }
        queue.queued.reset();
        from.launch_dropped();
        from.queue_drained();
        return false;
    }
    void land() {
        for (std::size_t i = 0; i < flying.size();) {
            if (flying[i].due > sa.now) {
                ++i;
                continue;
            }
            const auto in = flying[i];
            flying.erase(flying.begin() + static_cast<std::ptrdiff_t>(i));
            if (!in.to_b) (void)a.on_receive(in.frame.data(), in.frame.size());
            else if (b_on) (void)b.on_receive(in.frame.data(), in.frame.size());
        }
    }
    void tick(std::uint64_t step_ms) {
        sa.now += step_ms;
        sb.now += step_ms;
        land();
        const auto steps = a.activation_steps();
        const auto completed = a.activations_completed();
        const auto writes = fake::sets + fake::erases;
        a.service(true, !qa.queued);
        if (a.activation_steps() != steps) {
            const auto made = fake::sets + fake::erases - writes;
            ++renewal_passes;
            renewal_max_writes = std::max(renewal_max_writes, made);
            if (a.activations_completed() == completed) {
                ++step_passes;
                step_max_writes = std::max(step_max_writes, made);
            } else {
                ++final_passes;
                final_max_writes = std::max(final_max_writes, made);
            }
        }
        if (b_on) b.service(true, !qb.queued);
        const bool a_start = qa.queued && start_offer(*qa.queued);
        const bool a_dropped = drop_a_data && qa.queued && packet_data(*qa.queued);
        if (hop(a, qa, b_on && !a_dropped ? &b : nullptr, true) && a_start) ++a_starts;
        if (b_on && qb.queued && qb.queued->size() > 4 && (*qb.queued)[0] == 'O' && (*qb.queued)[1] == 'T' &&
            (*qb.queued)[2] == 1 && (*qb.queued)[3] == static_cast<std::uint8_t>(protocol::v1::Type::data))
            b_last_data = *qb.queued;
        if (b_on) hop(b, qb, &a, false);
    }
    // Runs until both have the conversation Ready, or the time runs out.
    bool until_ready(DirectConversationOwner& oa, const DirectBinding& ba, DirectConversationOwner& ob,
                     const DirectBinding& bb, std::uint64_t limit_ms) {
        for (std::uint64_t spent = 0; spent < limit_ms; spent += 100) {
            tick(100);
            if (oa.traffic_grant(ba) && ob.traffic_grant(bb)) {
                // Let the last handshake copies settle.
                for (int i = 0; i < 30; ++i) tick(100);
                return oa.traffic_grant(ba) && ob.traffic_grant(bb);
            }
        }
        return false;
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t spent = 0; spent < ms; spent += 100) tick(100);
    }
    // A quiet stretch: both clocks jump, then the last 3 s run tick by tick.
    void skip(std::uint64_t ms) {
        const std::uint64_t ticked = ms < 3000 ? ms : 3000;
        sa.now += ms - ticked;
        sb.now += ms - ticked;
        run(ticked);
    }
};

// Requirement 7 and D-286: the board's location owner as the chat radio sees
// it. kept: the person's kept choice (any generation); otherwise today's app
// lease, only for the exact generation the test sets. has_fix false: sharing
// is on but no fresh fix is held.
class FakeLocation final : public DirectLocationSource {
public:
    location::v1::Share direct_share(std::uint64_t scope_id, std::uint64_t generation, std::uint64_t) override {
        ++asked;
        asked_scope = scope_id;
        asked_generation = generation;
        if (!known) return {false, std::nullopt, location::v1::Source::none, false};
        if (!sharing || scope_id != scope || (!kept && generation != this->generation)) return {};
        location::v1::Share share{true, std::nullopt, location::v1::Source::board};
        if (has_fix)
            share.frame = location::v1::Frame{{location::v1::ScopeKind::direct, scope, 0, {}},
                                              location::v1::Event::position, {latitude, -1278}, 2000};
        return share;
    }
    void conversation_ended(std::uint64_t scope_id) override { ended = scope_id; }
    bool sharing{false}, kept{false}, has_fix{true}, known{true};
    std::uint64_t scope{0}, generation{0}, asked_scope{0}, asked_generation{0}, ended{0};
    std::int32_t latitude{515074};
    unsigned asked{0};
};

std::uint64_t generation(DirectConversationOwner& owner, const DirectBinding& binding) {
    const auto grant = owner.traffic_grant(binding);
    return grant ? grant->generation : 0;
}

void radio_conversation() {
    f5_test::active_case = "chat radio: pairing over a native scope";
    fake::reset();
    Native native_packets;
    target::DirectNvsStorage native;
    CHECK(native_packets.ready() && native.ready());
    auto& scope = *native.scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(1), random_b(2);
    BoardRadioPort port_a(a, queue_a, &native, &native_packets), port_b(b, queue_b, nullptr, nullptr);
    DirectConversationRadio radio_a(port_a, queue_a, random_a);
    auto radio_b = std::make_unique<DirectConversationRadio>(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &native), pairing_b(fixture_b, nullptr);
    Owner owner_a(native, pairing_a, radio_a);
    auto owner_b = std::make_unique<Owner>(catalog_b, pairing_b, *radio_b);
    radio_a.bind(owner_a);
    owner_a.set_paced(true);  // I-288: board A renews as the board runtime does
    radio_b->bind(*owner_b);
    pairing_a.bind(radio_a);
    pairing_b.bind(*radio_b);
    begin(owner_a, board_a);
    begin(*owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b->request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b->accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b->finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a.scope_slot(*binding_a), slot_b = *owner_b->scope_slot(*binding_b);
    CHECK(slot_a == 0);

    f5_test::active_case = "chat radio: not allowed means no radio and no identity";
    radio_a.service(false, true);
    CHECK(!radio_a.live_slot() && !port_a.held && !queue_a.queued);

    f5_test::active_case = "chat radio: keys renewed by themselves after Finish (D-059)";
    a.now = 200000;
    b.now = 200000;
    Air air{radio_a, *radio_b, queue_a, queue_b, a, b};
    CHECK(air.until_ready(owner_a, *binding_a, *owner_b, *binding_b, 30000));
    CHECK(radio_a.live_slot() == std::optional<std::size_t>{slot_a} && port_a.held && radio_a.holds_identity());
    CHECK(radio_a.identity_holder() != nullptr);
    CHECK(port_a.claims == 1 && port_b.claims == 1);
    // I-288: board A's first activation took its durable steps one pass each
    // (catalog save, claim preparing, claim ready), then the pass that starts the text.
    std::fprintf(stderr, "I-288 board A first activation: passes=%zu most writes in a pass=%zu\n",
                 air.renewal_passes, air.renewal_max_writes);
    CHECK(air.renewal_passes == 4);
    const auto gen_a = generation(owner_a, *binding_a), gen_b = generation(*owner_b, *binding_b);
    CHECK(gen_a && gen_b);
    CHECK(!native_packets.packet_owner_absent(binding_a->scope));

    f5_test::active_case = "D-353: a start offer of a newer OTF5 version is ignored, not routed";
    CHECK(air.last_start_offer.has_value());
    if (air.last_start_offer) {
        auto newer = *air.last_start_offer;
        newer[4] = 3;
        const auto live_b = radio_b->live_slot();
        CHECK(!radio_b->on_receive(newer.data(), newer.size()));
        CHECK(radio_b->live_slot() == live_b);
    }

    f5_test::active_case = "chat radio: phone text A to B, delivered";
    const Packet hello{'h', 'e', 'l', 'l', 'o'};
    DirectReceivedText in{};
    DirectConfigurationDelivery phase{};
    CHECK(radio_a.send(slot_a, gen_a + 1, 7, hello.data(), hello.size()) == DirectResult::stale);
    CHECK(radio_a.send(slot_a, gen_a, 0, hello.data(), hello.size()) == DirectResult::refused);
    CHECK(radio_b->received(slot_b, gen_b, 0, in) == DirectResult::busy);
    CHECK(radio_a.send(slot_a, gen_a, 7, hello.data(), hello.size()) == DirectResult::ok);
    CHECK(radio_a.send(slot_a, gen_a, 8, hello.data(), hello.size()) == DirectResult::busy);
    CHECK(radio_a.delivery(slot_a, gen_a, 7, phase) == DirectResult::ok && phase == DirectConfigurationDelivery::queued);
    CHECK(radio_a.delivery(slot_a, gen_a, 99, phase) == DirectResult::refused);
    air.run(3000);
    CHECK(radio_b->received(slot_b, gen_b, 0, in) == DirectResult::ok);
    CHECK(in.slot == slot_b && in.generation == gen_b && in.message_id == 1 && in.size == hello.size());
    CHECK(std::equal(hello.begin(), hello.end(), in.bytes.begin()));
    CHECK(radio_b->received(slot_b, gen_b, 1, in) == DirectResult::busy);
    CHECK(radio_b->received(slot_b, gen_b + 1, 0, in) == DirectResult::stale);
    CHECK(radio_a.delivery(slot_a, gen_a, 7, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);

    f5_test::active_case = "I-411: the chat works while the other board is heard on its keys";
    // B heard A's text, A heard B's ACK: each holds a working chat with the
    // other for a minute after it last heard it, then none.
    CHECK(radio_b->live_peer(b.now) == std::optional<DirectIdentity>{binding_b->peer});
    CHECK(radio_a.live_peer(a.now) == std::optional<DirectIdentity>{binding_a->peer});
    CHECK(!radio_a.live_peer(a.now + DirectConversationRadio::kLiveChatHeardMs));
    CHECK(!radio_b->live_peer(b.now + DirectConversationRadio::kLiveChatHeardMs));

    f5_test::active_case = "I-396: chat pass step times";
    CHECK((radio_a.take_step_times() == std::array<std::uint32_t, DirectConversationRadio::kSteps>{}));
    static std::int64_t fake_us = 0;
    radio_a.set_step_clock(+[]() -> std::int64_t { return fake_us += 1000; });
    radio_a.service(true, true);
    const auto steps = radio_a.take_step_times();
    // Each step the pass reached took one tick of the fake clock (1000 us).
    CHECK(steps[static_cast<std::size_t>(DirectConversationRadio::Step::owner)] == 1000);
    CHECK(steps[static_cast<std::size_t>(DirectConversationRadio::Step::rekey)] == 1000);
    CHECK(steps[static_cast<std::size_t>(DirectConversationRadio::Step::text_session)] == 1000);
    CHECK((radio_a.take_step_times() == std::array<std::uint32_t, DirectConversationRadio::kSteps>{}));
    radio_a.set_step_clock(nullptr);

    f5_test::active_case = "I-396: an idle chat pass reads the conversation's records once";
    {
        // Board A's scope records, as slot reads (RAM copies or NVS): the
        // step clock counts them. On the 2026-12-16 bench every check of the
        // rekey session read them again, about 16 ms each, and an idle pass
        // took about 200 ms; now its first check reads them, the rest of the
        // pass does not.
        static target::DirectNvsStorage* counted = nullptr;
        counted = &native;
        radio_a.service(true, true);
        radio_a.set_step_clock(+[]() -> std::int64_t {
            const auto st = counted->stats();
            return static_cast<std::int64_t>(st.cache_hits) + st.nvs_reads;
        });
        native.reset_stats();
        radio_a.service(true, true);
        const auto reads = radio_a.take_step_times();
        radio_a.set_step_clock(nullptr);
        const auto at = [&](DirectConversationRadio::Step step) { return reads[static_cast<std::size_t>(step)]; };
        const auto st = native.stats();
        const auto total = st.cache_hits + st.nvs_reads;
        std::fprintf(stderr, "I-396 idle chat pass: scope slot reads=%u (rekey %u, text setup %u, text session %u)\n",
                     total, at(DirectConversationRadio::Step::rekey), at(DirectConversationRadio::Step::text_setup),
                     at(DirectConversationRadio::Step::text_session));
        CHECK(at(DirectConversationRadio::Step::rekey) > 0);
        CHECK(at(DirectConversationRadio::Step::text_setup) == 0);
        CHECK(at(DirectConversationRadio::Step::text_session) == 0);
        CHECK(total == at(DirectConversationRadio::Step::rekey));
        // The pass ended with service: a check after it reads them again.
        native.reset_stats();
        CHECK(radio_a.ready_session(*binding_a) != 0);
        CHECK(native.stats().cache_hits + native.stats().nvs_reads == total);
    }

    f5_test::active_case = "chat radio: a queued copy past its delivery time never launches";
    CHECK(radio_a.send(slot_a, gen_a, 12, hello.data(), hello.size()) == DirectResult::ok);
    for (int i = 0; i < 20 && !queue_a.queued; ++i) {
        a.now += 100;
        radio_a.service(true, true);
    }
    CHECK(queue_a.queued && radio_a.launch_allowed());
    a.now += 31000;
    CHECK(!radio_a.launch_allowed());
    queue_a.queued.reset();
    radio_a.launch_dropped();
    radio_a.queue_drained();
    b.now = a.now;  // the clocks only move forward
    for (std::uint64_t spent = 0; spent < 150000 && !(generation(owner_a, *binding_a) > gen_a &&
                                                      generation(*owner_b, *binding_b) > gen_b); spent += 100)
        air.tick(100);
    const auto gen_a1 = generation(owner_a, *binding_a), gen_b1 = generation(*owner_b, *binding_b);
    CHECK(gen_a1 > gen_a && gen_b1 > gen_b);
    // The send never left: after the keys renew, the phone reads it as failed.
    CHECK(radio_a.delivery(slot_a, gen_a1, 12, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::failed);
    air.run(3000);

    f5_test::active_case = "chat radio: phone text B to A, two in a row, cursor";
    const Packet one{'1'}, two{'2', '2'};
    CHECK(radio_b->send(slot_b, gen_b1, 3, one.data(), one.size()) == DirectResult::ok);
    air.run(3000);
    CHECK(radio_b->send(slot_b, gen_b1, 4, two.data(), two.size()) == DirectResult::ok);
    air.run(3000);
    CHECK(radio_a.received(slot_a, gen_a1, 0, in) == DirectResult::ok && in.message_id == 1 && in.size == 1);
    CHECK(radio_a.received(slot_a, gen_a1, in.message_id, in) == DirectResult::ok && in.message_id == 2 &&
          in.size == 2);
    CHECK(radio_a.received(slot_a, gen_a1, in.message_id, in) == DirectResult::busy);
    CHECK(radio_b->delivery(slot_b, gen_b1, 4, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);

    f5_test::active_case = "requirement 7: the location audience is the exact scope ID and generation";
    const auto scope_id = direct_location_scope_id(binding_a->scope);
    CHECK(scope_id != 0 && scope_id == direct_location_scope_id(binding_b->scope));
    CHECK(direct_location_audience(owner_a, scope_id, gen_a1));
    CHECK(!direct_location_audience(owner_a, scope_id, gen_a));       // an earlier generation
    CHECK(!direct_location_audience(owner_a, scope_id, gen_a1 + 1));  // not yet
    CHECK(!direct_location_audience(owner_a, scope_id ^ 1, gen_a1));  // another scope ID
    CHECK(!direct_location_audience(owner_a, 0, gen_a1) && !direct_location_audience(owner_a, scope_id, 0));

    f5_test::active_case = "requirement 7, D-288: A's position goes at once, then every 5 minutes";
    FakeLocation where_a;
    where_a.scope = scope_id;
    where_a.generation = gen_a1;
    radio_a.bind_location(&where_a);
    DirectLocationPin pin{};
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::busy);
    air.run(3000);
    CHECK(where_a.asked && where_a.asked_scope == scope_id && where_a.asked_generation == gen_a1);
    // No lease: no position. This chat was there when A's radio started, so B
    // may hold one from before: one stop (I-537).
    CHECK(radio_a.location_counters().sent == 0 && radio_a.location_counters().stops == 1);
    where_a.sharing = true;
    air.run(3000);
    CHECK(radio_a.location_counters().sent == 1 && radio_b->location_counters().received == 1);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok);
    CHECK(pin.slot == slot_b && pin.generation == gen_b1 && pin.current && pin.age_seconds >= 2 &&
          pin.age_seconds < 6 && pin.latitude_e4 == 515074 && pin.longitude_e4 == -1278);
    CHECK(radio_b->location(slot_b, gen_b1 + 1, pin) == DirectResult::stale);
    // Location frames never enter the phone's text records: no delivery entry,
    // no inbox entry, and a phone text ID with the top bit is refused.
    CHECK(radio_a.delivery(slot_a, gen_a1, kDirectLocationIdBit | 1, phase) == DirectResult::refused);
    CHECK(radio_b->received(slot_b, gen_b1, 1, in) == DirectResult::busy);
    CHECK(radio_a.send(slot_a, gen_a1, kDirectLocationIdBit | 5, hello.data(), hello.size()) ==
          DirectResult::refused);
    air.run(60000);
    CHECK(radio_a.location_counters().sent == 1);  // not at today's 60 s
    air.skip(DirectConversationRadio::kLocationIntervalMs - 60000 + 3000);
    CHECK(radio_a.location_counters().sent == 2 && radio_b->location_counters().received == 2);
    CHECK(radio_a.location_counters().sent_board == 2);

    f5_test::active_case = "D-286: sharing on with no fix sends nothing, not even a stop";
    where_a.has_fix = false;
    air.skip(DirectConversationRadio::kLocationIntervalMs + 3000);
    CHECK(radio_a.location_counters().sent == 2 && radio_a.location_counters().stops == 1);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok);  // the pin there only ages
    where_a.has_fix = true;
    air.run(3000);  // a fix again, the interval long past: at once
    CHECK(radio_a.location_counters().sent == 3 && radio_b->location_counters().received == 3);

    f5_test::active_case = "requirement 7: a stop clears the pin; text goes before a new position";
    where_a.sharing = false;
    air.run(3000);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::busy);
    const auto sent_before = radio_a.location_counters().sent;
    air.run(3000);
    CHECK(radio_a.location_counters().sent == sent_before);  // one stop, then quiet
    CHECK(radio_a.send(slot_a, gen_a1, 20, hello.data(), hello.size()) == DirectResult::ok);
    where_a.sharing = true;  // the lease starts again while a text waits
    air.tick(100);
    CHECK(radio_a.location_counters().sent == sent_before);
    air.run(3000);
    CHECK(radio_a.delivery(slot_a, gen_a1, 20, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    CHECK(radio_a.location_counters().sent == sent_before + 1);
    CHECK(radio_b->received(slot_b, gen_b1, 1, in) == DirectResult::ok && in.size == hello.size());

    f5_test::active_case = "requirement 7: a phone text waits while a position is in flight";
    where_a.sharing = false;
    air.run(3000);  // the stop
    where_a.sharing = true;
    a.now += 100;
    radio_a.service(true, false);  // the position is queued in the session, not on air
    CHECK(radio_a.has_work());
    CHECK(radio_a.send(slot_a, gen_a1, 21, hello.data(), hello.size()) == DirectResult::busy);
    air.run(9000);  // its single attempt waits for the next send slot, then ends
    CHECK(radio_a.send(slot_a, gen_a1, 21, hello.data(), hello.size()) == DirectResult::ok);
    air.run(3000);

    f5_test::active_case = "D-286: stop wins at launch; a queued position never goes";
    // The interval passes, A queues its next position, and the person turns
    // sharing off before the radio launches it.
    a.now += DirectConversationRadio::kLocationIntervalMs;
    b.now += DirectConversationRadio::kLocationIntervalMs;
    const auto received_before = radio_b->location_counters().received;
    const auto sent_mid = radio_a.location_counters().sent;
    radio_a.service(true, true);  // the position goes into the session after its own frames
    radio_a.service(true, true);  // and to the radio on the next pass
    CHECK(queue_a.queued.has_value() && radio_a.location_counters().sent == sent_mid + 1);
    where_a.sharing = false;
    air.tick(100);
    CHECK(radio_a.location_counters().dropped_at_launch == 1 && radio_b->location_counters().received == received_before);
    air.run(12000);  // the single attempt ends (no key renewal), then one stop clears B's pin
    CHECK(radio_a.location_counters().stops >= 2 && radio_b->location(slot_b, gen_b1, pin) == DirectResult::busy);
    CHECK(!radio_a.renewing_beside_live_keys() && generation(owner_a, *binding_a) == gen_a1);
    where_a.sharing = true;
    air.run(3000);

    f5_test::active_case = "D-286: stop holds back only the position, never an ACK A owes B";
    a.now += DirectConversationRadio::kLocationIntervalMs;
    b.now += DirectConversationRadio::kLocationIntervalMs;
    radio_a.service(true, true);
    radio_a.service(true, true);  // A's next position waits in A's queue
    CHECK(queue_a.queued.has_value());
    CHECK(radio_b->send(slot_b, gen_b1, 30, hello.data(), hello.size()) == DirectResult::ok);
    air.tick(100);            // A's position reaches B; B's text reaches A, which owes an ACK
    where_a.sharing = false;  // turned off while A's position waits for its own ACK
    air.run(2000);            // before B's second attempt (4 s): the first ACK got through
    CHECK(radio_b->delivery(slot_b, gen_b1, 30, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    air.run(10000);
    CHECK(!radio_b->renewing_beside_live_keys() && radio_b->unanswered_total() == 0);
    where_a.sharing = true;
    air.run(3000);

    f5_test::active_case = "D-288: a pin is current to 12.5 min, old to 20 min, then gone";
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok && pin.current);
    where_a.has_fix = false;  // A has no fresh fix: nothing goes, B keeps the pin
    air.skip(DirectConversationRadio::kStalePinMs - 150000);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok && pin.current);  // today's 150 s: still current
    air.skip(150000);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok && !pin.current && pin.age_seconds >= 750 &&
          pin.age_seconds < 1200);
    air.skip(DirectConversationRadio::kRemovePinMs - DirectConversationRadio::kStalePinMs);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::busy);
    where_a.has_fix = true;
    air.run(3000);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok && pin.current);

    f5_test::active_case = "I-538: a lost stop ends only itself, and goes again";
    const auto stops_mid = radio_a.location_counters().stops;
    air.b_on = false;
    where_a.sharing = false;
    air.run(5000);
    CHECK(owner_a.traffic_grant(*binding_a) && generation(owner_a, *binding_a) == gen_a1);
    air.b_on = true;
    air.run(5000);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::ok);  // not yet repeated
    air.run(DirectConversationRadio::kStopRetryMs);
    CHECK(radio_b->location(slot_b, gen_b1, pin) == DirectResult::busy);
    CHECK(radio_a.location_counters().stops == stops_mid + 2);
    radio_a.bind_location(nullptr);

    f5_test::active_case = "chat radio: B restarts; keys renewed again, new generation";
    radio_b->close();
    CHECK(!port_b.held && !queue_b.queued);
    owner_b.reset();
    radio_b = std::make_unique<DirectConversationRadio>(port_b, queue_b, random_b);
    owner_b = std::make_unique<Owner>(catalog_b, pairing_b, *radio_b);
    radio_b->bind(*owner_b);
    pairing_b.bind(*radio_b);
    Air air2{radio_a, *radio_b, queue_a, queue_b, a, b};
    CHECK(owner_b->load() && !owner_b->traffic_grant(*binding_b));
    f5_test::active_case = "I-333 (D-365): a chat without keys yet holds the phone's texts, in order";
    // B restarted: its chat has no radio session yet. It stays sendable under
    // its last generation; the texts wait and go once A is heard.
    const Packet held_1{'h', '1'}, held_2{'h', '2', '2'};
    const auto a_cursor = [&] {  // what A's phone has already read
        DirectReceivedText last{};
        std::uint32_t after = 0;
        while (radio_a.received(slot_a, gen_a1, after, last) == DirectResult::ok) after = last.message_id;
        return after;
    }();
    CHECK(radio_b->send(slot_b, gen_b1, 20, held_1.data(), held_1.size()) == DirectResult::ok);
    CHECK(radio_b->send(slot_b, gen_b1, 21, held_2.data(), held_2.size()) == DirectResult::ok);
    CHECK(radio_b->send(slot_b, gen_b1, 21, held_2.data(), held_2.size()) == DirectResult::ok);  // a repeat
    CHECK(radio_b->send(slot_b, gen_b1 + 1, 22, held_2.data(), held_2.size()) == DirectResult::stale);
    CHECK(radio_b->delivery(slot_b, gen_b1, 20, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::queued);
    for (std::uint64_t spent = 0; spent < 150000 && !(generation(owner_a, *binding_a) > gen_a1 &&
                                                      generation(*owner_b, *binding_b)); spent += 100)
        air2.tick(100);
    CHECK(air2.until_ready(owner_a, *binding_a, *owner_b, *binding_b, 1000));
    const auto gen_a2 = generation(owner_a, *binding_a), gen_b2 = generation(*owner_b, *binding_b);
    CHECK(gen_a2 > gen_a1 && gen_b2 > gen_b1);
    // I-288: board A's renewal, one durable step per pass: retire, catalog,
    // preparing, one erase per used lane key, ready, then the text start.
    std::fprintf(stderr, "I-288 board A renewal: passes=%zu most writes in a pass=%zu\n",
                 air2.renewal_passes, air2.renewal_max_writes);
    CHECK(air2.renewal_passes >= 5);
    // No pass makes more than the text start's 12 writes (its counter and
    // replay records, now on a pass of its own); the claim's erases and saves
    // used to run in that same pass.
    // Every step pass makes at most one flash write or erase; only the final
    // pass, which starts the text session, makes more (12, I-319).
    std::fprintf(stderr, "I-288 board A step passes=%zu most writes=%zu; final passes=%zu most writes=%zu\n",
                 air.step_passes + air2.step_passes, std::max(air.step_max_writes, air2.step_max_writes),
                 air.final_passes + air2.final_passes, std::max(air.final_max_writes, air2.final_max_writes));
    CHECK(air.step_max_writes <= 1 && air2.step_max_writes <= 1);
    CHECK(air.final_max_writes <= 12 && air2.final_max_writes <= 12);
    air2.run(8000);
    CHECK(radio_a.received(slot_a, gen_a2, a_cursor, in) == DirectResult::ok && in.size == held_1.size() &&
          std::equal(held_1.begin(), held_1.end(), in.bytes.begin()));
    CHECK(radio_a.received(slot_a, gen_a2, in.message_id, in) == DirectResult::ok && in.size == held_2.size() &&
          std::equal(held_2.begin(), held_2.end(), in.bytes.begin()));
    CHECK(radio_a.received(slot_a, gen_a2, in.message_id, in) == DirectResult::busy);  // the repeat went once
    CHECK(radio_b->delivery(slot_b, gen_b2, 20, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    CHECK(radio_b->delivery(slot_b, gen_b2, 21, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    CHECK(radio_a.send(slot_a, gen_a1, 9, hello.data(), hello.size()) == DirectResult::stale);
    CHECK(radio_a.send(slot_a, gen_a2, 9, hello.data(), hello.size()) == DirectResult::ok);
    air2.run(3000);
    CHECK(radio_b->received(slot_b, gen_b2, 0, in) == DirectResult::ok && in.size == hello.size());
    CHECK(radio_a.delivery(slot_a, gen_a2, 9, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);

    f5_test::active_case = "requirement 7: today's app lease still needs its exact generation";
    FakeLocation where_b;
    where_b.scope = scope_id;
    where_b.generation = gen_b1;  // a lease given under the old generation
    where_b.sharing = true;
    radio_b->bind_location(&where_b);
    air2.run(3000);
    CHECK(where_b.asked_generation == gen_b2 && radio_b->location_counters().sent == 0);
    where_b.generation = gen_b2;
    air2.run(3000);
    CHECK(radio_b->location_counters().sent == 1 && radio_a.location_counters().received >= 1);
    CHECK(radio_a.location(slot_a, gen_a2, pin) == DirectResult::ok && pin.current);
    // D-286: from here B's sharing is the person's kept choice, not a lease.
    where_b.kept = true;

    f5_test::active_case = "chat radio: peer gone; the send ends failed, never delivered";
    air2.b_on = false;
    CHECK(radio_a.send(slot_a, gen_a2, 10, hello.data(), hello.size()) == DirectResult::ok);
    air2.run(40000);
    // I-320: only that text ends; the chat stays Ready on the same keys, and
    // B's last position stays (it ages as any pin does).
    CHECK(radio_a.delivery(slot_a, gen_a2, 10, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::failed);
    CHECK(generation(owner_a, *binding_a) == gen_a2 && radio_a.renewing_beside_live_keys());
    CHECK(radio_a.location(slot_a, gen_a2, pin) == DirectResult::ok);
    air2.b_on = true;
    for (std::uint64_t spent = 0; spent < 150000 && !(generation(owner_a, *binding_a) > gen_a2 &&
                                                      generation(*owner_b, *binding_b) > gen_b2); spent += 100)
        air2.tick(100);
    const auto gen_a3 = generation(owner_a, *binding_a);
    CHECK(gen_a3 > gen_a2);
    // D-286: sharing and the pin outlive new keys. B's kept choice holds at the
    // new generation (its 5-minute interval runs on), and A still shows B.
    air2.run(3000);
    CHECK(radio_a.location(slot_a, gen_a3, pin) == DirectResult::ok);
    const auto b_sent = radio_b->location_counters().sent;
    const auto a_received = radio_a.location_counters().received;
    air2.skip(DirectConversationRadio::kLocationIntervalMs + 3000);
    CHECK(radio_b->location_counters().sent > b_sent && radio_a.location_counters().received > a_received);
    CHECK(where_b.asked_generation == generation(*owner_b, *binding_b));
    CHECK(radio_a.location(slot_a, gen_a3, pin) == DirectResult::ok && pin.current);

    f5_test::active_case = "D-288: Request location gets one answer; a second within 60 s is refused";
    using Request = DirectConversationRadio::LocationRequest;
    FakeLocation asker;  // A does not share itself
    asker.scope = scope_id;
    radio_a.bind_location(&asker);
    auto peer = radio_a.peer_location(scope_id, a.now);
    CHECK(peer.shares && !peer.asked);
    air2.skip(60000);  // B's next position is minutes away
    const auto b_sent0 = radio_b->location_counters().sent;
    CHECK(radio_a.request_location(scope_id ^ 1, a.now) == Request::unavailable);  // not this chat
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    CHECK(radio_a.peer_location(scope_id, a.now).asked);
    air2.run(3000);
    CHECK(radio_a.location_counters().requests_sent == 1 && radio_b->location_counters().requests_received == 1);
    CHECK(radio_b->location_counters().requests_answered == 1 && radio_b->location_counters().sent == b_sent0 + 1);
    CHECK(radio_a.location(slot_a, gen_a3, pin) == DirectResult::ok && pin.current && pin.age_seconds < 6);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::too_soon);  // answered, still within 60 s
    air2.skip(50000);
    CHECK(radio_b->location_counters().sent == b_sent0 + 1);  // the answer restarted B's interval
    CHECK(radio_a.request_location(scope_id, a.now) == Request::too_soon);
    air2.skip(10000);  // past 60 s
    CHECK(!radio_a.peer_location(scope_id, a.now).asked);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    air2.run(3000);
    CHECK(radio_b->location_counters().requests_answered == 2);

    f5_test::active_case = "D-288: the other board answers within 45 s of a fix, at most once a minute";
    where_b.has_fix = false;
    air2.skip(61000);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    air2.run(3000);  // B holds the request; no fix, no answer yet
    CHECK(radio_b->location_counters().requests_received == 3 && radio_b->location_counters().requests_answered == 2);
    air2.skip(37000);
    where_b.has_fix = true;  // a fix about 40 s after the request
    air2.run(2000);
    CHECK(radio_b->location_counters().requests_answered == 3);
    air2.skip(20000);  // A may ask again (60 s since its request); B answered 20 s ago
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    air2.run(3000);
    CHECK(radio_b->location_counters().requests_received == 4 && radio_b->location_counters().requests_refused == 1 &&
          radio_b->location_counters().requests_answered == 3);
    // I-412 (bench 2026-12-17): no fix until the 45 s are over: B answers
    // "no position right now" (it used to send nothing, and the asking phone
    // was never told). A late fix sends no second answer.
    where_b.has_fix = false;
    air2.skip(61000);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    air2.run(3000);
    CHECK(!radio_a.peer_location(scope_id, a.now).no_fix);
    air2.skip(46000);
    where_b.has_fix = true;
    air2.run(3000);
    CHECK(radio_b->location_counters().requests_received == 5 && radio_b->location_counters().requests_answered == 3);
    CHECK(radio_b->location_counters().requests_answered_none == 1 && radio_a.location_counters().none_received == 1);
    peer = radio_a.peer_location(scope_id, a.now);
    CHECK(peer.no_fix && peer.shares && peer.asked);
    CHECK(radio_a.location(slot_a, gen_a3, pin) == DirectResult::ok);  // B's earlier position stays
    air2.skip(20000);  // the request's minute is over; the answer still shows
    peer = radio_a.peer_location(scope_id, a.now);
    CHECK(peer.no_fix && !peer.asked);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);  // a new request clears it
    CHECK(!radio_a.peer_location(scope_id, a.now).no_fix);
    air2.run(3000);  // within a minute of B's last answer: refused, as any second answer
    CHECK(radio_b->location_counters().requests_refused == 2 && radio_b->location_counters().requests_answered == 3);
    air2.skip(61000);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    air2.run(3000);  // B has a fix now: a position answers
    CHECK(radio_b->location_counters().requests_answered == 4 && radio_b->location_counters().requests_answered_none == 1);
    CHECK(!radio_a.peer_location(scope_id, a.now).no_fix && radio_a.location_counters().none_received == 1);

    f5_test::active_case = "D-288: a request is refused when the other does not share";
    air2.skip(61000);
    // B turns sharing off; A asks before B's stop reaches it.
    where_b.sharing = false;
    CHECK(radio_a.request_location(scope_id, a.now) == Request::sent);
    air2.run(200);  // both frames into their sessions, then on air: the request meets B not sharing
    CHECK(radio_b->location_counters().requests_received == 8 && radio_b->location_counters().requests_refused == 3);
    air2.run(3000);
    CHECK(radio_a.location(slot_a, gen_a3, pin) == DirectResult::busy);  // B's stop cleared it
    air2.skip(61000);
    CHECK(radio_a.request_location(scope_id, a.now) == Request::not_sharing);
    CHECK(!radio_a.peer_location(scope_id, a.now).shares);
    CHECK(radio_b->location_counters().requests_answered == 4 && radio_b->location_counters().requests_answered_none == 1);
    radio_a.bind_location(nullptr);
    radio_b->bind_location(nullptr);

    f5_test::active_case = "I-213: received names the sender id; a resend before collection is kept once";
    const auto gen_b3 = generation(*owner_b, *binding_b);
    CHECK(gen_b3 > gen_b2);
    std::uint32_t cursor_a = 0, cursor_b = 0;
    while (radio_a.received(slot_a, gen_a3, cursor_a, in) == DirectResult::ok) cursor_a = in.message_id;
    while (radio_b->received(slot_b, gen_b3, cursor_b, in) == DirectResult::ok) cursor_b = in.message_id;
    const Packet note{'n', 'o', 't', 'e'};
    CHECK(radio_b->send(slot_b, gen_b3, 60, note.data(), note.size()) == DirectResult::ok);
    air2.run(3000);
    CHECK(radio_b->delivery(slot_b, gen_b3, 60, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    // The app resends the same id until the receipt comes; the record is reused.
    CHECK(radio_b->send(slot_b, gen_b3, 60, note.data(), note.size()) == DirectResult::ok);
    CHECK(radio_b->delivery(slot_b, gen_b3, 60, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::queued);
    air2.run(3000);
    CHECK(radio_b->delivery(slot_b, gen_b3, 60, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    CHECK(radio_a.received(slot_a, gen_a3, cursor_a, in) == DirectResult::ok && in.sender_id == 60 &&
          in.size == note.size() && std::equal(note.begin(), note.end(), in.bytes.begin()));
    cursor_a = in.message_id;
    CHECK(radio_a.received(slot_a, gen_a3, cursor_a, in) == DirectResult::busy);  // one copy

    f5_test::active_case = "I-213: collected goes back as a receipt; the sender reads collected";
    CHECK(radio_a.collected(slot_a, gen_a3 + 1, 60) == DirectResult::stale);
    CHECK(radio_a.collected(slot_a, gen_a3, 0) == DirectResult::refused);
    CHECK(radio_a.collected(slot_a, gen_a3, kDirectLocationIdBit | 60) == DirectResult::refused);
    CHECK(radio_a.collected(slot_a, gen_a3, kDirectReceiptIdBase | 60) == DirectResult::refused);
    CHECK(radio_a.receipts_waiting() == 0);
    CHECK(radio_a.collected(slot_a, gen_a3, 60) == DirectResult::ok);
    CHECK(radio_a.collected(slot_a, gen_a3, 60) == DirectResult::ok && radio_a.receipts_waiting() == 1);
    const auto receipts_sent = radio_a.receipt_counters().sent;
    air2.run(3000);
    CHECK(radio_a.receipts_waiting() == 0 && radio_a.receipt_counters().sent == receipts_sent + 1);
    CHECK(radio_b->receipt_counters().received == 1);
    CHECK(radio_b->delivery(slot_b, gen_b3, 60, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::collected);
    // A receipt is never a text on either side; the lease carries on.
    CHECK(radio_a.received(slot_a, gen_a3, cursor_a, in) == DirectResult::busy);
    CHECK(radio_b->received(slot_b, gen_b3, cursor_b, in) == DirectResult::busy);
    CHECK(generation(owner_a, *binding_a) == gen_a3 && generation(*owner_b, *binding_b) == gen_b3);

    f5_test::active_case = "I-213: a collected send is not sent again; a resend's ACK never undoes collected";
    const auto frames_before = air2.frames;
    CHECK(radio_b->send(slot_b, gen_b3, 60, note.data(), note.size()) == DirectResult::ok);
    air2.run(3000);
    CHECK(air2.frames == frames_before);
    CHECK(radio_b->delivery(slot_b, gen_b3, 60, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::collected);
    CHECK(radio_b->send(slot_b, gen_b3, 61, note.data(), note.size()) == DirectResult::ok);
    air2.run(3000);
    CHECK(radio_a.received(slot_a, gen_a3, cursor_a, in) == DirectResult::ok && in.sender_id == 61);
    cursor_a = in.message_id;
    CHECK(radio_b->send(slot_b, gen_b3, 61, note.data(), note.size()) == DirectResult::ok);  // a resend
    CHECK(radio_a.collected(slot_a, gen_a3, 61) == DirectResult::ok);                       // crossing it
    air2.run(3000);
    CHECK(radio_b->delivery(slot_b, gen_b3, 61, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::collected);
    air2.run(3000);
    CHECK(radio_b->delivery(slot_b, gen_b3, 61, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::collected);
    // The resent copy met the first one still on the board: nothing new.
    CHECK(radio_a.received(slot_a, gen_a3, cursor_a, in) == DirectResult::busy);

    f5_test::active_case = "I-213: text goes before a receipt; a receipt with no record makes one";
    CHECK(radio_a.collected(slot_a, gen_a3, 62) == DirectResult::ok);
    CHECK(radio_a.send(slot_a, gen_a3, 70, hello.data(), hello.size()) == DirectResult::ok);
    air2.tick(100);
    CHECK(radio_a.receipts_waiting() == 1);
    CHECK(radio_a.send(slot_a, gen_a3, 71, hello.data(), hello.size()) == DirectResult::busy);
    air2.run(3000);
    CHECK(radio_a.delivery(slot_a, gen_a3, 70, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    CHECK(radio_a.receipts_waiting() == 0);
    // B never sent 62 (as after a restart): it now has a collected record.
    CHECK(radio_b->delivery(slot_b, gen_b3, 62, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::collected);
    CHECK(radio_b->received(slot_b, gen_b3, cursor_b, in) == DirectResult::ok && in.sender_id == 70);
    cursor_b = in.message_id;

    f5_test::active_case = "I-213: an unACKed receipt stays queued and goes again once B answers";
    air2.b_on = false;
    constexpr auto kReceipts = DirectConversationRadio::kReceipts;
    for (std::uint32_t id = 80; id < 80 + kReceipts; ++id)
        CHECK(radio_a.collected(slot_a, gen_a3, id) == DirectResult::ok);
    CHECK(radio_a.collected(slot_a, gen_a3, 99) == DirectResult::busy && radio_a.receipts_waiting() == kReceipts);
    CHECK(radio_a.collected(slot_a, gen_a3, 80) == DirectResult::ok);  // already held
    air2.run(40000);
    // I-320: the unanswered receipt ends only itself, as a text does; the
    // chat stays Ready and all eight wait while B does not answer (their
    // attempts are kept for when it does).
    CHECK(generation(owner_a, *binding_a) == gen_a3 && radio_a.receipts_waiting() == kReceipts);
    CHECK(radio_a.collected(slot_a, gen_a3, 81) == DirectResult::ok);  // already held
    air2.b_on = true;
    for (std::uint64_t spent = 0; spent < 150000 && !(generation(owner_a, *binding_a) > gen_a3 &&
                                                      generation(*owner_b, *binding_b) > gen_b3); spent += 100)
        air2.tick(100);
    const auto gen_a4 = generation(owner_a, *binding_a), gen_b4 = generation(*owner_b, *binding_b);
    CHECK(gen_a4 > gen_a3 && gen_b4 > gen_b3);
    air2.run(20000);
    CHECK(radio_a.receipts_waiting() == 0 && radio_a.receipt_counters().dropped == 0);
    for (std::uint32_t id = 80; id < 80 + kReceipts; ++id)
        CHECK(radio_b->delivery(slot_b, gen_b4, id, phase) == DirectResult::ok &&
              phase == DirectConfigurationDelivery::collected);
    CHECK(radio_b->received(slot_b, gen_b4, cursor_b, in) == DirectResult::busy);

    f5_test::active_case = "I-213: End clears the waiting receipts";
    air2.b_on = false;
    CHECK(radio_a.collected(slot_a, gen_a4, 90) == DirectResult::ok && radio_a.receipts_waiting() == 1);

    f5_test::active_case = "I-418: a chat opened in a pass starts its keys on the next pass";
    {
        // Bench 2026-12-17 late: opening the chat and the first renewal's
        // durable start shared one pass (700 to 960 ms). The opening pass now
        // ends after the open, which is timed in its three parts.
        const auto at = [](const auto& times, DirectConversationRadio::Step step) {
            return times[static_cast<std::size_t>(step)];
        };
        static std::int64_t open_us = 0;
        radio_a.set_step_clock(+[]() -> std::int64_t { return open_us += 1000; });
        radio_a.service(false, false);  // the radio stops: the chat closes
        CHECK(!radio_a.live_slot());
        (void)radio_a.take_step_times();
        radio_a.service(true, true);
        CHECK(radio_a.live_slot() == std::optional<std::size_t>{slot_a});
        const auto opening = radio_a.take_step_times();
        CHECK(at(opening, DirectConversationRadio::Step::open_identity) == 1000);
        CHECK(at(opening, DirectConversationRadio::Step::open_trust) == 1000);
        CHECK(at(opening, DirectConversationRadio::Step::open_rekey) == 1000);
        CHECK(at(opening, DirectConversationRadio::Step::rekey) == 0 && at(opening, DirectConversationRadio::Step::renew) == 0);
        CHECK(at(opening, DirectConversationRadio::Step::text_setup) == 0 && !radio_a.has_work());
        radio_a.service(true, true);
        const auto next = radio_a.take_step_times();
        CHECK(at(next, DirectConversationRadio::Step::rekey) == 1000);
        CHECK(at(next, DirectConversationRadio::Step::open_identity) == 0);
        radio_a.set_step_clock(nullptr);
    }

    f5_test::active_case = "chat radio: End stops the chat, frees the identity and the lanes";
    const auto retires = port_a.retires;
    CHECK(owner_a.end(*binding_a) == DirectResult::ok);
    CHECK(!radio_a.live_slot() && !port_a.held && !radio_a.identity_holder() && !queue_a.queued);
    CHECK(radio_a.receipts_waiting() == 0);
    CHECK(port_a.retires > retires);
    radio_a.service(true, true);
    CHECK(!radio_a.live_slot() && !port_a.held);
    CHECK(radio_a.send(slot_a, gen_a2, 11, hello.data(), hello.size()) == DirectResult::stale);
}


// I-288 (coordinator review of #424): board A's renewal stopped after each of
// its passes, over the real owner, chat radio and storage. Two stops: board A
// restarts (its radio, owner and both storages are rebuilt from the same
// flash, so the storage's RAM progress is gone too), or the chat leaves the
// radio (a fresh F5 session object when it comes back). Either way the chat
// comes back only on a newer F5 session (the rekey reserves its allocation
// durably before use) and a newer generation; the half-made one gives no
// lanes; texts then go both ways; every step pass makes at most one write.
void radio_renewal_cut_at_each_pass(bool restart) {
    f5_test::active_case = restart ? "I-288: renewal stopped after each pass, then board A restarts"
                                   : "I-288: renewal stopped after each pass, then the chat leaves the radio";
    fake::reset();
    std::optional<Native> native_packets;
    std::optional<target::DirectNvsStorage> native;
    native_packets.emplace();
    native.emplace();
    CHECK(native_packets->ready() && native->ready());
    auto& scope = *native->scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(3), random_b(4);
    BoardRadioPort port_a(a, queue_a, &*native, &*native_packets), port_b(b, queue_b, nullptr, nullptr);
    auto radio_a = std::make_unique<DirectConversationRadio>(port_a, queue_a, random_a);
    DirectConversationRadio radio_b(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &*native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &*native), pairing_b(fixture_b, nullptr);
    auto owner_a = std::make_unique<Owner>(*native, pairing_a, *radio_a);
    Owner owner_b(catalog_b, pairing_b, radio_b);
    radio_a->bind(*owner_a);
    owner_a->set_paced(true);
    radio_b.bind(owner_b);
    pairing_a.bind(*radio_a);
    pairing_b.bind(radio_b);
    begin(*owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a->request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a->accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a->finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a->scope_slot(*binding_a), slot_b = *owner_b.scope_slot(*binding_b);
    a.now = 200000;
    b.now = 200000;
    auto air = std::make_unique<Air>(Air{*radio_a, radio_b, queue_a, queue_b, a, b});
    CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 30000));
    std::size_t step_max = air->step_max_writes, renewals = 0, longest = 0;

    // Board A restarts: its radio, owner and both storages go and come back
    // from the same flash (the partition is admitted again, so every RAM
    // progress is gone).
    const auto restart_a = [&] {
        step_max = std::max(step_max, air->step_max_writes);
        air.reset();
        radio_a->close();
        queue_a.queued.reset();
        owner_a.reset();
        radio_a.reset();
        native.reset();
        native_packets.reset();
        native_packets.emplace();
        native.emplace();
        CHECK(native_packets->ready() && native->ready());
        radio_a = std::make_unique<DirectConversationRadio>(port_a, queue_a, random_a);
        owner_a = std::make_unique<Owner>(*native, pairing_a, *radio_a);
        radio_a->bind(*owner_a);
        owner_a->set_paced(true);
        pairing_a.bind(*radio_a);
        CHECK(owner_a->load() && !owner_a->traffic_grant(*binding_a));
        air = std::make_unique<Air>(Air{*radio_a, radio_b, queue_a, queue_b, a, b});
    };
    // Texts both ways on the current generations, delivered.
    std::uint32_t next_id = 100;
    const Packet note{'c', 'u', 't'};
    const auto got = [](DirectConversationRadio& radio, std::size_t slot, std::uint64_t gen, std::uint32_t sender) {
        DirectReceivedText in{};
        std::uint32_t cursor = 0;
        for (int i = 0; i < 64 && radio.received(slot, gen, cursor, in) == DirectResult::ok; ++i) {
            if (in.sender_id == sender) return true;
            cursor = in.message_id;
        }
        return false;
    };
    const auto texts_both_ways = [&] {
        const auto gen_a = generation(*owner_a, *binding_a), gen_b = generation(owner_b, *binding_b);
        CHECK(gen_a && gen_b);
        DirectConfigurationDelivery phase{};
        const auto id_a = next_id++, id_b = next_id++;
        CHECK(radio_a->send(slot_a, gen_a, id_a, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(radio_a->delivery(slot_a, gen_a, id_a, phase) == DirectResult::ok &&
              phase == DirectConfigurationDelivery::delivered);
        CHECK(got(radio_b, slot_b, gen_b, id_a));
        CHECK(radio_b.send(slot_b, gen_b, id_b, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(radio_b.delivery(slot_b, gen_b, id_b, phase) == DirectResult::ok &&
              phase == DirectConfigurationDelivery::delivered);
        CHECK(got(*radio_a, slot_a, gen_a, id_b));
    };
    texts_both_ways();

    for (std::size_t cut = 1;; ++cut) {
        bool any = false;
        {
            const auto gen_before = generation(*owner_a, *binding_a);
            const auto session_before = radio_a->ready_session(*binding_a);
            // The peer goes away: A's text goes unanswered and A renews the
            // keys beside the live ones (I-320) until B answers.
            air->b_on = false;
            CHECK(radio_a->send(slot_a, gen_before, next_id++, note.data(), note.size()) == DirectResult::ok);
            air->run(40000);
            CHECK(generation(*owner_a, *binding_a) == gen_before && radio_a->renewing_beside_live_keys());
            air->b_on = true;
            const auto steps = radio_a->activation_steps();
            auto base = steps;
            std::size_t carried = 0;  // passes before a restart (the new radio counts from 0)
            const auto renewed = [&] { return generation(*owner_a, *binding_a) > gen_before; };
            for (std::uint64_t spent = 0; spent < 150000 && radio_a->activation_steps() - steps < cut &&
                                          !renewed(); spent += 100)
                air->tick(100);
            // Not renewed yet: stopped after exactly `cut` passes. Renewed:
            // the renewal finished within them (its last pass), nothing to stop.
            const bool stopped = !renewed();
            if (stopped) {
                CHECK(radio_a->activation_steps() - steps == cut);
                any = true;
                const auto half = owner_a->entry(slot_a);
                CHECK(half.state == DirectEntryState::accepted);
                if (restart) {
                    carried = radio_a->activation_steps() - base;
                    restart_a();
                    base = radio_a->activation_steps();
                } else {
                    radio_a->close();  // the chat leaves the radio; it comes back on the next pick
                    queue_a.queued.reset();
                }
            }
            for (std::uint64_t spent = 0; spent < 200000 && !(generation(*owner_a, *binding_a) &&
                                                              generation(owner_b, *binding_b)); spent += 100)
                air->tick(100);
            ++renewals;
            longest = std::max(longest, carried + (radio_a->activation_steps() - base));
            CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 30000));
            const auto gen_after = generation(*owner_a, *binding_a);
            CHECK(gen_after > gen_before);
            CHECK(radio_a->ready_session(*binding_a) > session_before);
            // The old generation's lanes are gone; only the new one has them.
            CHECK(port_a.lanes(binding_a->scope, gen_before)[0] == nullptr);
            texts_both_ways();
        }
        if (!any) break;  // the renewal finished in fewer passes than this cut
        CHECK(cut < 32);
    }
    step_max = std::max(step_max, air->step_max_writes);
    std::fprintf(stderr, "I-288 cut at each pass (%s): renewals=%zu most passes=%zu most writes in a step pass=%zu\n",
                 restart ? "restart" : "leave", renewals, longest, step_max);
    CHECK(renewals >= 10 && step_max <= 1);
}


// Bench 2026-12-11 (D-271 checkpoint 1 rerun), over board A's real packet
// inventory and chat scopes:
// - I-321: board B was switched off and on during a chat and never opened it
//   again. At boot the board pair's owner (BoardMessagingRuntime::begin) asks
//   whether a board pair's F5 history is left; it counted the chat's packet
//   records as that history, failed, and kept the radio for a pair the board
//   does not have. Its question is board_pair_history_absent.
// - I-322: board A gives up a text to an unreachable peer within seconds and
//   never answers busy for longer; once the peer is back, Need assistance goes.
// - I-323: End works whatever the radio is doing, and an End that could not
//   finish is finished by the board after a restart, by itself.
// D-296: a memory trust record for each board.
struct MemoryTrustStore final : DirectTrustStorage {
    std::optional<std::array<std::uint8_t, DirectTrust::kRecordBytes>> durable;
    Load load(std::uint8_t* out, std::size_t) override {
        if (!durable) return Load::absent;
        std::copy(durable->begin(), durable->end(), out);
        return Load::present;
    }
    bool save(const std::uint8_t* bytes, std::size_t size) override {
        durable.emplace();
        std::copy_n(bytes, size, durable->begin());
        return true;
    }
};

// I-538: a memory record of the ended chats.
struct MemoryEndedStore final : DirectEndedChatsStorage {
    std::optional<std::array<std::uint8_t, DirectEndedChats::kRecordBytes>> durable;
    Load load(std::uint8_t* out, std::size_t) override {
        if (!durable) return Load::absent;
        std::copy(durable->begin(), durable->end(), out);
        return Load::present;
    }
    bool save(const std::uint8_t* bytes, std::size_t size) override {
        durable.emplace();
        std::copy_n(bytes, size, durable->begin());
        return true;
    }
};

// D-295, D-296: inside a live chat the two boards give each other their halves
// of the contact secret (so a contact can start again without a search), and
// Block is silent: A sends nothing at all, B's chat stays as it was and B's
// texts simply go unanswered ("Messages aren't getting through").
void radio_contact_secret_and_silent_block() {
    f5_test::active_case = "D-296: a chat between A and B";
    fake::reset();
    std::optional<Native> native_packets;
    std::optional<target::DirectNvsStorage> native;
    native_packets.emplace();
    native.emplace();
    CHECK(native_packets->ready() && native->ready());
    CHECK(native_packets->board_pair_history_absent());
    auto& scope = *native->scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    MemoryTrustStore trust_store_a, trust_store_b;
    DirectTrust trust_a(trust_store_a), trust_b(trust_store_b);
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(5), random_b(6);
    BoardRadioPort port_a(a, queue_a, &*native, &*native_packets), port_b(b, queue_b, nullptr, nullptr);
    auto radio_a = std::make_unique<DirectConversationRadio>(port_a, queue_a, random_a);
    DirectConversationRadio radio_b(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &*native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &*native), pairing_b(fixture_b, nullptr);
    auto owner_a = std::make_unique<Owner>(*native, pairing_a, *radio_a);
    Owner owner_b(catalog_b, pairing_b, radio_b);
    owner_a->bind_trust(&trust_a);
    owner_b.bind_trust(&trust_b);
    radio_a->bind(*owner_a);
    owner_a->set_paced(true);
    radio_b.bind(owner_b);
    pairing_a.bind(*radio_a);
    pairing_b.bind(radio_b);
    begin(*owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a->request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a->accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a->finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a->scope_slot(*binding_a), slot_b = *owner_b.scope_slot(*binding_b);
    const auto key_a = binding_b->peer, key_b = binding_a->peer;
    CHECK(trust_a.contains(key_b) && trust_b.contains(key_a));
    CHECK(trust_a.mine(key_b) == DirectTrustHalf{} && trust_b.mine(key_a) == DirectTrustHalf{});
    a.now = 200000;
    b.now = 200000;
    auto air = std::make_unique<Air>(Air{*radio_a, radio_b, queue_a, queue_b, a, b});
    // I-373 (bench 2026-12-14): both boards also have a public name, as on the bench.
    CHECK(radio_a->set_own_name(reinterpret_cast<const std::uint8_t*>("Ana"), 3));
    CHECK(radio_b.set_own_name(reinterpret_cast<const std::uint8_t*>("camp b"), 6));
    CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 30000));
    air->run(20000);

    f5_test::active_case = "D-296: each board holds both halves, the same contact secret";
    CHECK(trust_a.mine(key_b) != DirectTrustHalf{} && trust_b.mine(key_a) != DirectTrustHalf{});
    CHECK(trust_a.mine(key_b) != trust_b.mine(key_a));
    CHECK(trust_a.theirs(key_b) == trust_b.mine(key_a) && trust_b.theirs(key_a) == trust_a.mine(key_b));
    // I-373: within the first lease, after the names, each board sent its half once and got the other's.
    CHECK(radio_a->secret_counters().sent == 1 && radio_a->secret_counters().received == 1);
    CHECK(radio_b.secret_counters().sent == 1 && radio_b.secret_counters().received == 1);
    CHECK(radio_a->secret_counters().unsaved == 0 && radio_a->secret_counters().not_trusted == 0);
    CHECK(radio_a->name_counters().sent == 1 && radio_b.name_counters().sent == 1);
    {
        discovery::ConversationPeerPolicy policy_a(*owner_a), policy_b(owner_b);
        const auto secret_a = policy_a.contact_secret_for(key_b), secret_b = policy_b.contact_secret_for(key_a);
        CHECK(secret_a && secret_b && *secret_a == *secret_b);
    }

    std::uint32_t next_id = 300;
    const Packet note{'h', 'i'};
    const auto got = [](DirectConversationRadio& radio, std::size_t slot, std::uint64_t gen, std::uint32_t sender) {
        DirectReceivedText in{};
        std::uint32_t cursor = 0;
        for (int i = 0; i < 64 && radio.received(slot, gen, cursor, in) == DirectResult::ok; ++i) {
            if (in.sender_id == sender) return true;
            cursor = in.message_id;
        }
        return false;
    };
    {
        const auto gen_a = generation(*owner_a, *binding_a), gen_b = generation(owner_b, *binding_b);
        const auto id = next_id++;
        CHECK(radio_b.send(slot_b, gen_b, id, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(got(*radio_a, slot_a, gen_a, id));
    }

    f5_test::active_case = "D-296: A blocks; A puts nothing on the air for B again";
    const auto gen_b = generation(owner_b, *binding_b);
    CHECK(owner_a->block(*binding_a) == DirectResult::ok);
    CHECK(owner_a->blocked(binding_a->peer) && !owner_a->traffic_grant(*binding_a));
    const auto a_before = air->a_frames;
    air->run(1000);
    CHECK(owner_a->entry(slot_a).state == DirectEntryState::empty && !radio_a->live_slot());
    CHECK(!trust_a.contains(key_b));
    // B's chat is untouched: still there, and B may still send. Its text
    // goes unanswered, as after End.
    CHECK(owner_b.entry(slot_b).state == DirectEntryState::accepted && owner_b.entry(slot_b).binding == *binding_b);
    const auto id = next_id++;
    CHECK(radio_b.send(slot_b, gen_b, id, note.data(), note.size()) == DirectResult::ok);
    air->run(120000);
    DirectConfigurationDelivery phase{};
    CHECK(radio_b.delivery(slot_b, gen_b, id, phase) != DirectResult::ok ||
          phase != DirectConfigurationDelivery::delivered);
    air->run(200000);
    CHECK(air->a_frames == a_before);  // nothing at all from A: no answer, no notice
    CHECK(owner_b.entry(slot_b).state == DirectEntryState::accepted && owner_b.entry(slot_b).binding == *binding_b);
    CHECK(trust_b.contains(key_a) && trust_b.mine(key_a) != DirectTrustHalf{});
}


void radio_restart_unreachable_and_end() {
    f5_test::active_case = "I-321: before any chat, no board-pair history";
    fake::reset();
    std::optional<Native> native_packets;
    std::optional<target::DirectNvsStorage> native;
    native_packets.emplace();
    native.emplace();
    CHECK(native_packets->ready() && native->ready());
    CHECK(native_packets->board_pair_history_absent());
    auto& scope = *native->scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(5), random_b(6);
    BoardRadioPort port_a(a, queue_a, &*native, &*native_packets), port_b(b, queue_b, nullptr, nullptr);
    auto radio_a = std::make_unique<DirectConversationRadio>(port_a, queue_a, random_a);
    DirectConversationRadio radio_b(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &*native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &*native), pairing_b(fixture_b, nullptr);
    auto owner_a = std::make_unique<Owner>(*native, pairing_a, *radio_a);
    Owner owner_b(catalog_b, pairing_b, radio_b);
    radio_a->bind(*owner_a);
    owner_a->set_paced(true);
    radio_b.bind(owner_b);
    pairing_a.bind(*radio_a);
    pairing_b.bind(radio_b);
    begin(*owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a->request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a->accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a->finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a->scope_slot(*binding_a), slot_b = *owner_b.scope_slot(*binding_b);
    a.now = 200000;
    b.now = 200000;
    auto air = std::make_unique<Air>(Air{*radio_a, radio_b, queue_a, queue_b, a, b});
    CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 30000));

    // Board A restarts as the board does: radio, consent owner and both
    // storages go and come back from the same flash.
    MemoryEndedStore ended_store_a;
    std::optional<DirectEndedChats> ended_a;
    const auto restart_a = [&] {
        air.reset();
        radio_a->close();
        queue_a.queued.reset();
        owner_a.reset();
        radio_a.reset();
        native.reset();
        native_packets.reset();
        native_packets.emplace();
        native.emplace();
        CHECK(native_packets->ready() && native->ready());
        radio_a = std::make_unique<DirectConversationRadio>(port_a, queue_a, random_a);
        owner_a = std::make_unique<Owner>(*native, pairing_a, *radio_a);
        radio_a->bind(*owner_a);
        owner_a->set_paced(true);
        pairing_a.bind(*radio_a);
        ended_a.emplace(ended_store_a);
        owner_a->bind_ended(&*ended_a, &*radio_a);
        CHECK(owner_a->load());
        air = std::make_unique<Air>(Air{*radio_a, radio_b, queue_a, queue_b, a, b});
    };
    {
        // I-537 (bench 2026-12-26): A shared, restarted, then turned sharing
        // off: B kept A's last position until its age limit.
        FakeLocation where_a;
        where_a.scope = direct_location_scope_id(binding_a->scope);
        where_a.sharing = where_a.kept = true;
        DirectLocationPin pin{};
        const auto b_holds = [&] {
            return radio_b.location(slot_b, generation(owner_b, *binding_b), pin) == DirectResult::ok;
        };
        const auto share_then_restart = [&] {
            where_a.sharing = where_a.has_fix = where_a.known = true;
            air->run(3000);
            CHECK(b_holds());
            restart_a();
            radio_a->bind_location(&where_a);
        };
        const auto ready_again = [&] {
            CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 150000));
            air->run(5000);
        };
        radio_a->bind_location(&where_a);

        f5_test::active_case = "I-537: sharing turned off after a restart: B is told, once";
        share_then_restart();
        where_a.has_fix = false;  // as on the bench: no position had gone yet
        ready_again();
        CHECK(b_holds() && radio_a->location_counters().stops == 0);
        where_a.sharing = false;
        air->run(3000);
        CHECK(!b_holds() && radio_a->location_counters().stops == 1);
        air->run(20000);
        CHECK(radio_a->location_counters().stops == 1);

        f5_test::active_case = "I-537: sharing already off when A starts: B is told";
        share_then_restart();
        where_a.sharing = false;
        ready_again();
        CHECK(!b_holds() && radio_a->location_counters().stops == 1);

        f5_test::active_case = "I-537: choices not read yet are not an off";
        share_then_restart();
        where_a.known = false;
        ready_again();
        CHECK(b_holds() && radio_a->location_counters().stops == 0);
        where_a.known = true;
        where_a.sharing = true;
        air->run(3000);
        CHECK(b_holds() && radio_a->location_counters().stops == 0 && radio_a->location_counters().sent == 1);

        f5_test::active_case = "I-537: off since before the start and past the age limit: no stop";
        share_then_restart();
        where_a.known = false;
        ready_again();
        air->skip(DirectConversationRadio::kRemovePinMs);
        CHECK(!b_holds());
        where_a.known = true;
        where_a.sharing = false;
        air->run(3000);
        CHECK(radio_a->location_counters().stops == 0);

        // I-538: still on after the start, without a fix, then off: B is told
        // however long it took (it keeps an ended chat's link until then).
        f5_test::active_case = "I-538: shared on after a restart, no fix: B still hears the stop";
        share_then_restart();
        where_a.has_fix = false;
        ready_again();
        air->skip(DirectConversationRadio::kRemovePinMs);
        where_a.sharing = false;
        air->run(3000);
        CHECK(radio_a->location_counters().stops == 1);

        f5_test::active_case = "I-538: A ended the chat while B shares, then restarted: the link stays";
        FakeLocation where_b;
        where_b.scope = where_a.scope;
        where_b.sharing = where_b.kept = true;
        radio_b.bind_location(&where_b);
        air->run(3000);
        CHECK(radio_a->location(slot_a, generation(*owner_a, *binding_a), pin) == DirectResult::ok);
        CHECK(owner_a->end_chat(*binding_a) == DirectResult::ok && owner_a->ended(slot_a));
        restart_a();
        radio_a->bind_location(&where_a);
        CHECK(owner_a->ended(slot_a) && owner_a->peer_shares(slot_a));
        ready_again();
        air->skip(DirectConversationRadio::kLocationIntervalMs);
        CHECK(owner_a->ended(slot_a) &&
              radio_a->location(slot_a, generation(*owner_a, *binding_a), pin) == DirectResult::ok);
        CHECK(owner_a->reopen(*binding_a) == DirectResult::ok);
        where_b.sharing = false;
        air->run(10000);
        CHECK(owner_a->entry(slot_a).state == DirectEntryState::accepted && !owner_a->peer_shares(slot_a));
        radio_b.bind_location(nullptr);
        restart_a();  // the cases below start from a restarted board without sharing
        CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 150000));
    }
    std::uint32_t next_id = 300;
    const Packet note{'h', 'i'};
    const Packet assistance{'N', 'e', 'e', 'd', ' ', 'a', 's', 's', 'i', 's', 't', 'a', 'n', 'c', 'e'};
    const auto got = [](DirectConversationRadio& radio, std::size_t slot, std::uint64_t gen, std::uint32_t sender) {
        DirectReceivedText in{};
        std::uint32_t cursor = 0;
        for (int i = 0; i < 64 && radio.received(slot, gen, cursor, in) == DirectResult::ok; ++i) {
            if (in.sender_id == sender) return true;
            cursor = in.message_id;
        }
        return false;
    };
    const auto delivered = [&](DirectConversationRadio& from, Owner& owner, const DirectBinding& binding,
                               std::size_t slot, std::uint32_t id) {
        DirectConfigurationDelivery phase{};
        return from.delivery(slot, generation(owner, binding), id, phase) == DirectResult::ok &&
               phase == DirectConfigurationDelivery::delivered;
    };
    const auto texts_both_ways = [&] {
        const auto gen_a = generation(*owner_a, *binding_a), gen_b = generation(owner_b, *binding_b);
        CHECK(gen_a && gen_b);
        const auto id_a = next_id++, id_b = next_id++;
        CHECK(radio_a->send(slot_a, gen_a, id_a, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(delivered(*radio_a, *owner_a, *binding_a, slot_a, id_a) && got(radio_b, slot_b, gen_b, id_a));
        CHECK(radio_b.send(slot_b, gen_b, id_b, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(delivered(radio_b, owner_b, *binding_b, slot_b, id_b) && got(*radio_a, slot_a, gen_a, id_b));
    };
    texts_both_ways();

    f5_test::active_case = "I-321: board A restarts with its chat open; the board pair leaves it the radio";
    const auto gen_before = generation(*owner_a, *binding_a);
    restart_a();
    // The chat's live claim is in the shared packet inventory. The old global
    // question counts it (the bench board refused to start); the board pair's
    // own question does not.
    CHECK(!native_packets->f5_packet_footprint_absent());
    CHECK(native_packets->board_pair_history_absent());
    // A board pair's first seed checks only its own packet owner.
    Native::PacketOwner pair_owner{};
    pair_owner.fill(0x5a);
    CHECK(native_packets->board_pair_seed_allowed(pair_owner));
    CHECK(!native_packets->board_pair_seed_allowed(binding_a->scope));
    for (std::uint64_t spent = 0; spent < 150000 && !(generation(*owner_a, *binding_a) > gen_before &&
                                                      generation(owner_b, *binding_b)); spent += 100)
        air->tick(100);
    CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 30000));
    CHECK(radio_a->live_slot() == std::optional<std::size_t>{slot_a} && port_a.held);
    texts_both_ways();

    f5_test::active_case = "I-322: B goes away; A gives up its text within 13 s and never holds the lane";
    const auto gen_away = generation(*owner_a, *binding_a), gen_b_away = generation(owner_b, *binding_b);
    air->b_on = false;
    const auto first = next_id++, second = next_id++, help = next_id++;
    CHECK(radio_a->send(slot_a, gen_away, first, note.data(), note.size()) == DirectResult::ok);
    // Three minutes away. Whatever A answers, a busy never lasts longer than
    // the text's own attempts (three since I-335, 4 s apart, then 4 s for the
    // last one's ACK).
    std::uint64_t busy_run = 0, longest_busy = 0;
    bool second_taken = false;
    for (std::uint64_t spent = 0; spent < 180000; spent += 100) {
        const auto gen_now = generation(*owner_a, *binding_a);
        const auto answer = second_taken ? DirectResult::stale
                                         : radio_a->send(slot_a, gen_now ? gen_now : gen_away, second,
                                                         note.data(), note.size());
        if (answer == DirectResult::ok) second_taken = true;
        busy_run = answer == DirectResult::busy ? busy_run + 100 : 0;
        longest_busy = std::max(longest_busy, busy_run);
        air->tick(100);
    }
    std::fprintf(stderr, "I-322 peer away 180 s: longest busy run=%llu ms\n",
                 static_cast<unsigned long long>(longest_busy));
    CHECK(longest_busy > 0 && longest_busy <= Text::kDeliveryAttempts * Text::kAttemptIntervalMs + 500);
    // I-320: the chat stays Ready on the same keys; A renews them beside it until B answers.
    CHECK(generation(*owner_a, *binding_a) == gen_away && radio_a->renewing_beside_live_keys());
    air->b_on = true;
    for (std::uint64_t spent = 0; spent < 200000 && !(generation(*owner_a, *binding_a) > gen_away &&
                                                      generation(owner_b, *binding_b) > gen_b_away); spent += 100)
        air->tick(100);
    CHECK(air->until_ready(*owner_a, *binding_a, owner_b, *binding_b, 30000));
    const auto gen_back = generation(*owner_a, *binding_a);
    CHECK(gen_back > gen_away);
    DirectConfigurationDelivery phase{};
    CHECK(radio_a->delivery(slot_a, gen_back, first, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::failed);  // the phone resends it (D-264)
    CHECK(radio_a->send(slot_a, gen_back, help, assistance.data(), assistance.size()) == DirectResult::ok);
    air->run(3000);
    CHECK(delivered(*radio_a, *owner_a, *binding_a, slot_a, help));
    CHECK(got(radio_b, slot_b, generation(owner_b, *binding_b), help));

    f5_test::active_case = "I-323: an End that cannot finish stays ending; after a restart the board finishes it";
    port_a.retire_fails = true;
    restart_a();
    CHECK(owner_a->end(*binding_a) == DirectResult::unavailable);
    CHECK(owner_a->entry(slot_a).state == DirectEntryState::ending && owner_a->retirement_pending());
    // Restarted while the End is unfinished and the lanes still cannot be
    // retired: the catalog stays usable (it used to refuse everything).
    restart_a();
    CHECK(owner_a->healthy() && owner_a->entry(slot_a).state == DirectEntryState::ending);
    air->run(6000);
    CHECK(owner_a->entry(slot_a).state == DirectEntryState::ending && !radio_a->live_slot());
    // The lanes can be retired again: the board finishes the End by itself.
    port_a.retire_fails = false;
    air->run(6000);
    CHECK(owner_a->entry(slot_a).state == DirectEntryState::empty && !owner_a->retirement_pending());
    CHECK(!radio_a->live_slot() && !port_a.held && !queue_a.queued);
    CHECK(port_a.lanes(binding_a->scope, gen_back)[0] == nullptr);
    // A retired chat claim is not board-pair history either.
    CHECK(native_packets->board_pair_history_absent());

    f5_test::active_case = "I-323: End while B's radio is busy with a text A no longer answers";
    const auto gen_b = generation(owner_b, *binding_b);
    CHECK(gen_b && radio_b.send(slot_b, gen_b, next_id++, note.data(), note.size()) == DirectResult::ok);
    air->tick(100);
    CHECK(radio_b.has_work());
    CHECK(owner_b.end(*binding_b) == DirectResult::ok);
    CHECK(owner_b.entry(slot_b).state == DirectEntryState::empty);
    CHECK(!radio_b.live_slot() && !port_b.held && !queue_b.queued && !radio_b.has_work());
    air->run(3000);
    CHECK(!queue_a.queued && !queue_b.queued);
}

// Bench 2026-12-11 PM (D-271 checkpoint 1 rerun, pack bc6179a9), I-320 and
// I-322: boards A and B had a Ready chat. B was held off (no radio), the
// Note20 sent one text through A, and A's one unanswered text ended the
// chat's keys: A answered the phone's read with ACCEPTED ("Setting up a
// secure connection") and every send with stale, so for six minutes neither
// a second text (the D-276 pause needs two unanswered) nor a quick status
// (Need assistance included) could go. B was then restarted.
// Now an unanswered text ends only that text. The chat stays Ready on the
// keys both boards still share, each send is taken (busy only while one
// text waits for its ACK), and A's key renewal offers go on beside it as
// before (D-284) until B answers one.
void radio_silent_peer() {
    f5_test::active_case = "I-320: pairing over a native scope";
    fake::reset();
    std::optional<Native> native_packets;
    std::optional<target::DirectNvsStorage> native;
    native_packets.emplace();
    native.emplace();
    CHECK(native_packets->ready() && native->ready());
    auto& scope = *native->scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(7), random_b(8);
    BoardRadioPort port_a(a, queue_a, &*native, &*native_packets), port_b(b, queue_b, nullptr, nullptr);
    DirectConversationRadio radio_a(port_a, queue_a, random_a);
    auto radio_b = std::make_unique<DirectConversationRadio>(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &*native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &*native), pairing_b(fixture_b, nullptr);
    Owner owner_a(*native, pairing_a, radio_a);
    auto owner_b = std::make_unique<Owner>(catalog_b, pairing_b, *radio_b);
    radio_a.bind(owner_a);
    owner_a.set_paced(true);
    radio_b->bind(*owner_b);
    pairing_a.bind(radio_a);
    pairing_b.bind(*radio_b);
    begin(owner_a, board_a);
    begin(*owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b->request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b->accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b->finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a.scope_slot(*binding_a), slot_b = *owner_b->scope_slot(*binding_b);
    a.now = 200000;
    b.now = 200000;
    auto air = std::make_unique<Air>(Air{radio_a, *radio_b, queue_a, queue_b, a, b});
    CHECK(air->until_ready(owner_a, *binding_a, *owner_b, *binding_b, 30000));

    // Board B restarts as the bench board did (held in download mode, then
    // reset): its radio and consent owner come back from the same storage
    // with no keys in RAM.
    const auto restart_b = [&] {
        air.reset();
        radio_b->close();
        queue_b.queued.reset();
        owner_b.reset();
        radio_b.reset();
        radio_b = std::make_unique<DirectConversationRadio>(port_b, queue_b, random_b);
        owner_b = std::make_unique<Owner>(catalog_b, pairing_b, *radio_b);
        radio_b->bind(*owner_b);
        pairing_b.bind(*radio_b);
        CHECK(owner_b->load() && !owner_b->traffic_grant(*binding_b));
        air = std::make_unique<Air>(Air{radio_a, *radio_b, queue_a, queue_b, a, b});
    };
    std::uint32_t next_id = 500;
    const Packet note{'o', 'n', ' ', 'm', 'y', ' ', 'w', 'a', 'y'};
    const Packet okay{'I', '\'', 'm', ' ', 'O', 'K'};
    const Packet assistance{'N', 'e', 'e', 'd', ' ', 'a', 's', 's', 'i', 's', 't', 'a', 'n', 'c', 'e'};
    const auto got = [](DirectConversationRadio& radio, std::size_t slot, std::uint64_t gen, std::uint32_t sender) {
        DirectReceivedText in{};
        std::uint32_t cursor = 0;
        for (int i = 0; i < 64 && radio.received(slot, gen, cursor, in) == DirectResult::ok; ++i) {
            if (in.sender_id == sender) return true;
            cursor = in.message_id;
        }
        return false;
    };
    const auto phase_of = [&](std::uint64_t gen, std::uint32_t id) {
        DirectConfigurationDelivery phase{};
        return radio_a.delivery(slot_a, gen, id, phase) == DirectResult::ok ? phase
                                                                            : DirectConfigurationDelivery{};
    };
    // The phone as the app drives a send (D-264): a text the board gave up,
    // or one taken under keys that have since changed, goes again with the
    // same id; a busy answer is tried again on the next poll.
    const auto deliver = [&](std::uint32_t id, const Packet& text, std::uint64_t limit_ms) {
        std::uint64_t taken_under = 0;
        for (std::uint64_t spent = 0; spent < limit_ms; spent += 100) {
            const auto gen = generation(owner_a, *binding_a);
            const auto phase = gen && gen == taken_under ? phase_of(gen, id) : DirectConfigurationDelivery{};
            if (phase == DirectConfigurationDelivery::delivered) return true;
            if (gen && (gen != taken_under || phase == DirectConfigurationDelivery::failed) &&
                radio_a.send(slot_a, gen, id, text.data(), text.size()) == DirectResult::ok)
                taken_under = gen;
            air->tick(100);
        }
        return false;
    };
    {
        const auto gen_a = generation(owner_a, *binding_a), gen_b = generation(*owner_b, *binding_b);
        const auto id_a = next_id++, id_b = next_id++;
        CHECK(radio_a.send(slot_a, gen_a, id_a, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(phase_of(gen_a, id_a) == DirectConfigurationDelivery::delivered && got(*radio_b, slot_b, gen_b, id_a));
        CHECK(radio_b->send(slot_b, gen_b, id_b, note.data(), note.size()) == DirectResult::ok);
        air->run(3000);
        CHECK(got(radio_a, slot_a, gen_a, id_b));
    }

    f5_test::active_case = "I-320: B goes silent; A's one unanswered text leaves the chat Ready on the same keys";
    const auto gen_ready = generation(owner_a, *binding_a);
    CHECK(gen_ready != 0);
    air->b_on = false;
    const auto first = next_id++;
    CHECK(radio_a.send(slot_a, gen_ready, first, note.data(), note.size()) == DirectResult::ok);
    // The bench phone read ACCEPTED within about 20 s.
    air->run(20000);
    CHECK(generation(owner_a, *binding_a) == gen_ready);
    CHECK(owner_a.entry(slot_a).state == DirectEntryState::accepted);  // with a grant: READY on the wire
    // The board gave this attempt up; the phone resends it (D-264) and counts it (D-276).
    CHECK(phase_of(gen_ready, first) == DirectConfigurationDelivery::failed);

    f5_test::active_case = "I-320: a second text is taken on the same keys and also goes unanswered";
    const auto second = next_id++;
    CHECK(radio_a.send(slot_a, gen_ready, second, note.data(), note.size()) == DirectResult::ok);
    CHECK(phase_of(gen_ready, second) == DirectConfigurationDelivery::queued);
    air->run(15000);
    CHECK(phase_of(gen_ready, second) == DirectConfigurationDelivery::failed);
    CHECK(generation(owner_a, *binding_a) == gen_ready);

    f5_test::active_case = "review: a replayed DATA from B does not end the renewal beside the live keys";
    CHECK(air->b_last_data && radio_a.renewing_beside_live_keys());
    (void)radio_a.on_receive(air->b_last_data->data(), air->b_last_data->size());  // A's cached duplicate
    CHECK(radio_a.renewing_beside_live_keys());

    f5_test::active_case = "I-419: B silent, no text waiting: A's unanswered START leaves room for people nearby";
    // Bench 2026-12-17 late: the renewal's START went unanswered for about two
    // minutes and has_work() held every people-nearby frame and beacon, so
    // the request to start again waited. Between the START's copies the radio
    // is free for them now; nothing queued or in flight is ever passed over.
    {
        std::uint64_t working = 0, lending = 0;
        for (std::uint64_t spent = 0; spent < 60000; spent += 100) {
            air->tick(100);
            if (radio_a.has_work()) ++working;
            if (radio_a.only_unanswered_start()) {
                ++lending;
                CHECK(radio_a.has_work() && !radio_a.frame_queued() && radio_a.renewing_beside_live_keys());
            }
        }
        std::fprintf(stderr, "I-419 B silent 60 s: A working %llu of 600 ticks, free for people nearby %llu\n",
                     static_cast<unsigned long long>(working), static_cast<unsigned long long>(lending));
        CHECK(working > 300 && lending * 10 >= working * 9);
    }

    f5_test::active_case = "I-322: quick statuses, Need assistance included, are taken while B is silent";
    const auto status = next_id++, help = next_id++;
    CHECK(radio_a.send(slot_a, gen_ready, status, okay.data(), okay.size()) == DirectResult::ok);
    // One text waits for its ACK at a time: busy, never stale, then taken
    // within one text's delivery time (30 s; a renewal offer on the air can
    // push one of its three attempts back by its 4 s retry interval).
    CHECK(radio_a.send(slot_a, gen_ready, help, assistance.data(), assistance.size()) == DirectResult::busy);
    std::uint64_t waited = 0;
    DirectResult help_answer = DirectResult::busy;
    while (waited < 30000 && (help_answer = radio_a.send(slot_a, gen_ready, help, assistance.data(),
                                                         assistance.size())) == DirectResult::busy) {
        air->tick(100);
        waited += 100;
    }
    std::fprintf(stderr, "I-322 B silent: Need assistance taken after %llu ms (answer %u)\n",
                 static_cast<unsigned long long>(waited), static_cast<unsigned>(help_answer));
    CHECK(waited <= 30000 && phase_of(gen_ready, help) == DirectConfigurationDelivery::queued);

    f5_test::active_case = "I-320/D-284: three minutes silent; Ready throughout, renewal offers as before";
    // The phone keeps sending (its resends): no answer is ever stale or
    // unavailable, a busy lasts at most one text's delivery time (30 s; a
    // renewal offer on the air can push an attempt back), and the chat keeps
    // its generation. A's renewal offers go on about every 5 s (D-284).
    const auto starts_before = air->a_starts;
    std::uint64_t busy_run = 0, longest_busy = 0, taken = 0;
    std::uint32_t resend = first;
    for (std::uint64_t spent = 0; spent < 180000; spent += 100) {
        CHECK(generation(owner_a, *binding_a) == gen_ready);
        const auto answer = radio_a.send(slot_a, gen_ready, resend, note.data(), note.size());
        CHECK(answer == DirectResult::ok || answer == DirectResult::busy);
        if (answer == DirectResult::ok) {
            ++taken;
            resend = resend == first ? second : first;
        }
        busy_run = answer == DirectResult::busy ? busy_run + 100 : 0;
        longest_busy = std::max(longest_busy, busy_run);
        air->tick(100);
    }
    const auto starts = air->a_starts - starts_before;
    std::fprintf(stderr, "I-320 B silent 180 s: texts taken=%llu longest busy=%llu ms renewal offers=%u\n",
                 static_cast<unsigned long long>(taken), static_cast<unsigned long long>(longest_busy), starts);
    CHECK(taken >= 10 && longest_busy <= 30000);
    CHECK(starts >= 24);
    CHECK(phase_of(gen_ready, help) == DirectConfigurationDelivery::failed);

    f5_test::active_case = "I-320: B back without a restart: the held text is delivered";
    air->b_on = true;
    CHECK(deliver(first, note, 120000));
    CHECK(got(*radio_b, slot_b, generation(*owner_b, *binding_b), first));
    CHECK(air->until_ready(owner_a, *binding_a, *owner_b, *binding_b, 120000));
    CHECK(!radio_a.only_unanswered_start());  // I-419: B answered; nothing to lend

    f5_test::active_case = "bench: B silent, then restarted; the chat renews and the held texts go";
    const auto gen_before_restart = generation(owner_a, *binding_a);
    air->b_on = false;
    const auto held = next_id++, help_again = next_id++;
    CHECK(radio_a.send(slot_a, gen_before_restart, held, note.data(), note.size()) == DirectResult::ok);
    air->run(20000);
    CHECK(generation(owner_a, *binding_a) == gen_before_restart);
    CHECK(phase_of(gen_before_restart, held) == DirectConfigurationDelivery::failed);
    restart_b();
    air->b_on = true;
    CHECK(deliver(held, note, 200000));
    CHECK(generation(owner_a, *binding_a) > gen_before_restart);
    CHECK(got(*radio_b, slot_b, generation(*owner_b, *binding_b), held));
    CHECK(deliver(help_again, assistance, 20000));
    CHECK(got(*radio_b, slot_b, generation(*owner_b, *binding_b), help_again));

    f5_test::active_case = "review: three more renewals in a row; none rests the chat (retired lease slots freed)";
    // F5 keeps two lease slots. Without freeing the retired one, the third
    // handoff in one radio session found no slot, failed and rested the chat
    // for 60 s before it renewed again.
    for (int round = 1; round <= 3; ++round) {
        const auto gen_before = generation(owner_a, *binding_a);
        restart_b();
        std::uint64_t took = 0;
        while (took < 60000 && !(generation(owner_a, *binding_a) > gen_before && generation(*owner_b, *binding_b))) {
            air->tick(100);
            took += 100;
        }
        std::fprintf(stderr, "renewal %d after B's restart: %llu ms\n", round, static_cast<unsigned long long>(took));
        CHECK(took < 30000);
        CHECK(deliver(next_id++, okay, 20000));
    }
}

// I-335 and I-350 (bench 2026-12-13, Trail main a5684ad4): two boards side by
// side with the timing the bench measured. `late-ack`: a frame is read about
// 2.3 s after it went (a loop pass of about a second on each board), so an
// ACK comes back 4.6 s after its DATA, and the first copy of a text is lost
// to the other board transmitting. The text must be delivered, never
// reported unanswered, and start no key renewal. `renewal-loss`: a renewal
// beside the live keys whose handshake loses three copies of one frame in a
// row (each kind in turn), as a board busy for a few seconds misses them. From the CONFIRM on the old keys are gone, so the time each
// board has no keys (the phone reads "accepted": "Setting up") must stay a
// few seconds, not the attempt's 60 s.
void radio_bench_air(bool renewal) {
    f5_test::active_case = "bench air: pairing over a native scope";
    fake::reset();
    std::optional<Native> native_packets;
    std::optional<target::DirectNvsStorage> native;
    native_packets.emplace();
    native.emplace();
    CHECK(native_packets->ready() && native->ready());
    auto& scope = *native->scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(7), random_b(8);
    BoardRadioPort port_a(a, queue_a, &*native, &*native_packets), port_b(b, queue_b, nullptr, nullptr);
    DirectConversationRadio radio_a(port_a, queue_a, random_a), radio_b(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &*native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &*native), pairing_b(fixture_b, nullptr);
    Owner owner_a(*native, pairing_a, radio_a), owner_b(catalog_b, pairing_b, radio_b);
    radio_a.bind(owner_a);
    owner_a.set_paced(true);
    radio_b.bind(owner_b);
    owner_b.set_paced(true);
    pairing_a.bind(radio_a);
    pairing_b.bind(radio_b);
    begin(owner_a, board_a);
    begin(owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b.request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b.accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b.finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a.scope_slot(*binding_a), slot_b = *owner_b.scope_slot(*binding_b);
    a.now = 200000;
    b.now = 200000;
    Air air{radio_a, radio_b, queue_a, queue_b, a, b};
    CHECK(air.until_ready(owner_a, *binding_a, owner_b, *binding_b, 30000));
    // Let both names go (D-287) so only the frames under test are on the air.
    air.run(10000);
    // I-353: with the chat Ready, each pass checks the keys about 13 times and
    // each check reads 70 records of the chat's scope. Board A's real storage
    // serves all of them from its RAM copy: 3 s of passes read no NVS (with 48
    // copies, 910 of 1,820 reads per pass went to NVS).
    {
        const auto before = native->stats();
        air.run(3000);
        const auto after = native->stats();
        std::fprintf(stderr, "I-353: 3 s of a Ready chat on board A: %lu cached reads, %lu NVS reads\n",
                     static_cast<unsigned long>(after.cache_hits - before.cache_hits),
                     static_cast<unsigned long>(after.nvs_reads - before.nvs_reads));
        CHECK(after.cache_hits > before.cache_hits && after.nvs_reads == before.nvs_reads);
    }

    std::uint32_t next_id = 900;
    const Packet note{'o', 'f', 'f', 'l', 'i', 'n', 'e', ' ', '1'};
    const auto got = [](DirectConversationRadio& radio, std::size_t slot, std::uint64_t gen, std::uint32_t sender) {
        DirectReceivedText in{};
        std::uint32_t cursor = 0;
        for (int i = 0; i < 64 && radio.received(slot, gen, cursor, in) == DirectResult::ok; ++i) {
            if (in.sender_id == sender) return true;
            cursor = in.message_id;
        }
        return false;
    };
    const auto phase_of = [&](std::uint64_t gen, std::uint32_t id) {
        DirectConfigurationDelivery phase{};
        return radio_a.delivery(slot_a, gen, id, phase) == DirectResult::ok ? phase
                                                                            : DirectConfigurationDelivery{};
    };

    if (!renewal) {
        f5_test::active_case = "I-335: bench timing, first copy lost: the text is delivered, no renewal";
        air.latency_ms = 2300;
        for (int round = 0; round < 3; ++round) {
            const auto gen_a = generation(owner_a, *binding_a), gen_b = generation(owner_b, *binding_b);
            const auto unanswered = radio_a.unanswered_total();
            const auto starts = air.a_starts;
            const auto id = next_id++;
            air.lose_a_data = 1;
            CHECK(radio_a.send(slot_a, gen_a, id, note.data(), note.size()) == DirectResult::ok);
            std::uint64_t took = 0;
            while (took < 20000 && phase_of(gen_a, id) != DirectConfigurationDelivery::delivered) {
                air.tick(100);
                took += 100;
            }
            air.run(5000);
            std::fprintf(stderr, "I-335 round %d: delivered after %llu ms, unanswered %u, renewal offers %u\n",
                         round, static_cast<unsigned long long>(took),
                         radio_a.unanswered_total() - unanswered, air.a_starts - starts);
            CHECK(phase_of(gen_a, id) == DirectConfigurationDelivery::delivered);
            CHECK(got(radio_b, slot_b, gen_b, id));
            CHECK(radio_a.unanswered_total() == unanswered && !radio_a.renewing_beside_live_keys());
            CHECK(air.a_starts == starts && generation(owner_a, *binding_a) == gen_a);
        }

        f5_test::active_case = "I-335: bench timing, B answers A's text and its own text both ways";
        const auto gen_a = generation(owner_a, *binding_a), gen_b = generation(owner_b, *binding_b);
        const auto from_b = next_id++;
        CHECK(radio_b.send(slot_b, gen_b, from_b, note.data(), note.size()) == DirectResult::ok);
        air.run(15000);
        CHECK(got(radio_a, slot_a, gen_a, from_b));
        DirectConfigurationDelivery phase_b{};
        CHECK(radio_b.delivery(slot_b, gen_b, from_b, phase_b) == DirectResult::ok &&
              phase_b == DirectConfigurationDelivery::delivered);
        CHECK(radio_b.unanswered_total() == 0 && radio_a.unanswered_total() == 0);
        return;
    }

    // A text whose every copy B never hears (as when B was busy): the chat
    // stays Ready and A renews its keys beside the live ones (I-320); B keeps
    // its keys and answers the renewal.
    for (unsigned kind = 2; kind <= 7; ++kind) {
        f5_test::active_case = "I-350: a renewal beside live keys loses three copies of one handshake frame";
        const auto gen_a = generation(owner_a, *binding_a), gen_b = generation(owner_b, *binding_b);
        CHECK(gen_a && gen_b);
        air.drop_a_data = true;
        CHECK(radio_a.send(slot_a, gen_a, next_id++, note.data(), note.size()) == DirectResult::ok);
        std::uint64_t waited = 0;
        while (waited < 30000 && !radio_a.renewing_beside_live_keys()) {
            air.tick(100);
            waited += 100;
        }
        CHECK(radio_a.renewing_beside_live_keys());
        air.drop_a_data = false;
        air.lose_kind = {};
        air.lose_kind[kind] = 3;
        air.lost_handshake = 0;
        // Until both boards have new keys, count the time each has none.
        std::uint64_t spent = 0, keyless_a = 0, keyless_b = 0;
        while (spent < 120000 && !(generation(owner_a, *binding_a) > gen_a && generation(owner_b, *binding_b) > gen_b)) {
            air.tick(100);
            spent += 100;
            if (!generation(owner_a, *binding_a)) keyless_a += 100;
            if (!generation(owner_b, *binding_b)) keyless_b += 100;
        }
        std::fprintf(stderr, "I-350 kind %u (%u copies lost): renewed after %llu ms, A without keys %llu ms, "
                     "B without keys %llu ms\n", kind, air.lost_handshake, static_cast<unsigned long long>(spent),
                     static_cast<unsigned long long>(keyless_a), static_cast<unsigned long long>(keyless_b));
        CHECK(air.lost_handshake == 3);
        CHECK(generation(owner_a, *binding_a) > gen_a && generation(owner_b, *binding_b) > gen_b);
        // The paced activation alone takes about 13 passes (I-288).
        CHECK(keyless_a <= 12000 && keyless_b <= 12000);
        CHECK(spent <= 30000);
        // The chat carries text again both ways on the new keys.
        air.run(15000);
        const auto now_a = generation(owner_a, *binding_a), now_b = generation(owner_b, *binding_b);
        const auto id = next_id++;
        CHECK(radio_a.send(slot_a, now_a, id, note.data(), note.size()) == DirectResult::ok);
        air.run(5000);
        CHECK(phase_of(now_a, id) == DirectConfigurationDelivery::delivered && got(radio_b, slot_b, now_b, id));
    }
}


// I-191: a chat goes on the radio (and so renews its keys) only when its
// scope's verified D-112 record names exactly that chat. Board B also made a
// chat with board C (same board identity, other stores); when B's port lends
// that chat's stores for B's chat with A, the record reads fine but names the
// other chat, so the radio does not open it, holds no identity and sends
// nothing. B's own stores open it.
// Two boards paired with each other (memory stores), as the I-191 and I-511 tests use them.
struct Chat {
    Board x, y;
    Side sx, sy;
    QueuedRadio qx, qy;
    EndlessRandom rx, ry;
    BoardRadioPort px, py;
    DirectConversationRadio radio_x, radio_y;
    AuthenticatedPairing fx, fy;
    RadioPairing pairing_x, pairing_y;
    MemoryCatalog cx, cy;
    Owner owner_x, owner_y;
    std::optional<DirectBinding> binding_x, binding_y;
    // `fresh`: other random bytes after the identities are made, so the same two
    // boards pair again under another scope.
    Chat(unsigned x_seed, unsigned y_seed, unsigned entropy, unsigned fresh = 0)
        : x(InvitationRole::initiator, x_seed, 100, true), y(InvitationRole::responder, y_seed, 50100, true),
          sx(x, 31), sy(y, 131), rx(entropy), ry(entropy + 1), px(sx, qx, nullptr, nullptr),
          py(sy, qy, nullptr, nullptr), radio_x(px, qx, rx), radio_y(py, qy, ry), fx(sx, nullptr),
          fy(sy, nullptr), pairing_x(fx, nullptr), pairing_y(fy, nullptr), owner_x(cx, pairing_x, radio_x),
          owner_y(cy, pairing_y, radio_y) {
        radio_x.bind(owner_x);
        radio_y.bind(owner_y);
        pairing_x.bind(radio_x);
        pairing_y.bind(radio_y);
        if (fresh != 0) {
            x.refill(x_seed + fresh);
            y.refill(y_seed + fresh);
        }
        begin(owner_x, x);
        begin(owner_y, y);
        const auto ticket_x = owner_x.request(), ticket_y = owner_y.request();
        Limits limits{};
        limits.direct_completion = true;
        const auto result = pairing_adapter_test::drive(x, y, -1, -1, f5_test::pairing_code,
            pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
                if (binding_x) return;
                const auto review_x = pairing_x.reviewed(ticket_x), review_y = pairing_y.reviewed(ticket_y);
                if (!review_x || !review_y) return;
                CHECK(owner_x.accept(x.authority.value, ticket_x) == DirectResult::ok);
                CHECK(owner_y.accept(y.authority.value, ticket_y) == DirectResult::ok);
                binding_x = review_x;
                binding_y = review_y;
            });
        CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_x && binding_y);
        CHECK(owner_x.finish(x.authority.value, ticket_x) == DirectResult::ok);
        CHECK(owner_y.finish(y.authority.value, ticket_y) == DirectResult::ok);
        for (auto* board : {&x, &y}) {
            board->adapter.reset();
            (void)board->session->close();
            board->session.reset();
        }
    }
};

// I-511 (walk 2026-12-26): board Y was out of reach, both boards kept running,
// and three texts wait on board X. Back in contact Y also asks to start the
// chat again every 4 s for the first 90 s, as it did on the walk. Returns how
// long the last text took to be delivered.
struct Return {
    std::uint64_t delivered_ms{0};
    std::uint64_t sessions{0};
};
Return back_in_reach(Chat& chat, Air& air, std::uint32_t first_id, const std::function<void()>& contact) {
    const auto slot = *chat.owner_x.scope_slot(*chat.binding_x);
    const Packet note{'b', 'a', 'c', 'k'};
    std::array<bool, 3> done{};
    const auto slot_y = *chat.owner_y.scope_slot(*chat.binding_y);
    std::uint32_t cursor = 0;
    const auto phones = [&] {
        // Phone Y collects what arrived, so its board has room for the next.
        DirectReceivedText in{};
        if (const auto gen_y = generation(chat.owner_y, *chat.binding_y))
            while (chat.radio_y.received(slot_y, gen_y, cursor, in) == DirectResult::ok) cursor = in.message_id;
        // Phone X sends each text and sends a failed one again (same id).
        // During a key change they wait on the board.
        const auto live_gen = generation(chat.owner_x, *chat.binding_x);
        const auto gen = live_gen ? live_gen : chat.owner_x.held_generation(*chat.binding_x);
        if (gen == 0) return;
        for (std::uint32_t i = 0; i < done.size(); ++i) {
            if (done[i]) continue;
            DirectConfigurationDelivery phase{};
            const auto known = chat.radio_x.delivery(slot, gen, first_id + i, phase) == DirectResult::ok;
            if (known && phase == DirectConfigurationDelivery::delivered) done[i] = true;
            else if (!known || phase == DirectConfigurationDelivery::failed)
                (void)chat.radio_x.send(slot, gen, first_id + i, note.data(), note.size());
        }
    };
    air.out_of_reach = true;
    for (unsigned i = 0; i < 1500; ++i) {  // 150 s
        air.tick(100);
        if (i % 10 == 0) phones();
    }
    CHECK(!done[0] && !done[1] && !done[2]);
    air.out_of_reach = false;
    contact();
    Return result{};
    auto last = generation(chat.owner_x, *chat.binding_x);
    std::uint64_t spent = 0;
    while (spent < 240000 && !(done[0] && done[1] && done[2])) {
        air.tick(100);
        spent += 100;
        if (spent % 1000 == 0) phones();
        if (spent < 90000 && spent % 4000 == 0) chat.radio_x.asked_again(chat.binding_x->peer, chat.sx.now);
        const auto gen = generation(chat.owner_x, *chat.binding_x);
        if (gen && gen != last) {
            last = gen;
            ++result.sessions;
        }
    }
    result.delivered_ms = spent;
    air.weak_percent = 0;
    air.lose_kind = {};
    air.run(70000);  // settle before the next round
    return result;
}

void radio_back_in_reach() {
    f5_test::active_case = "I-511: back in reach, each handshake frame lost";
    Chat chat(1, 81, 7);
    chat.sx.now = chat.sy.now = 200000;
    Air air{chat.radio_x, chat.radio_y, chat.qx, chat.qy, chat.sx, chat.sy};
    air.latency_ms = 300;
    CHECK(chat.radio_x.set_own_name(reinterpret_cast<const std::uint8_t*>("Ana"), 3));
    CHECK(chat.radio_y.set_own_name(reinterpret_cast<const std::uint8_t*>("Bo"), 2));
    CHECK(air.until_ready(chat.owner_x, *chat.binding_x, chat.owner_y, *chat.binding_y, 30000));
    air.run(20000);
    std::uint32_t id = 100;
    std::uint64_t worst = 0;
    // Kind 8: the seventh frame ten times, as when its board is hardly heard.
    for (unsigned kind = 0; kind <= 8; ++kind) {
        const auto result = back_in_reach(chat, air, id, [&] {
            // Both quick copies; of the last frame more, as at a weak signal.
            air.lose_packets_until_answer = kind != 0;
            if (kind != 0) air.lose_kind[std::min(kind, 7U)] = kind == 8 ? 10 : kind == 7 ? 4 : 2;
        });
        id += 10;
        std::fprintf(stderr, "I-511 kind %u lost: three texts after %llu ms, %llu key changes\n", kind,
                     static_cast<unsigned long long>(result.delivered_ms),
                     static_cast<unsigned long long>(result.sessions));
        worst = std::max(worst, result.delivered_ms);
        // One key change is enough: the other board's requests add none.
        CHECK(result.sessions <= 1);
    }
    CHECK(worst <= 60000);
    constexpr unsigned kRounds = 40;
    for (unsigned percent : {20U, 40U}) {
        std::uint64_t total = 0, most = 0;
        unsigned late = 0;
        for (unsigned round = 0; round < kRounds; ++round) {
            const auto result = back_in_reach(chat, air, id, [&] {
                air.weak_percent = percent;
                air.weak_seed = 1 + percent * 100 + round;
            });
            id += 10;
            total += result.delivered_ms;
            most = std::max(most, result.delivered_ms);
            late += result.delivered_ms > 120000 ? 1U : 0U;
        }
        std::fprintf(stderr, "I-511 %u%% of all frames lost: mean %llu ms, worst %llu ms, %u of %u over 2 minutes\n",
                     percent, static_cast<unsigned long long>(total / kRounds),
                     static_cast<unsigned long long>(most), late, kRounds);
        CHECK(late <= (percent == 20 ? 0U : kRounds / 10));
    }
}

// MeshTrail Repeater (#281): two boards, and a repeater both of them hear.
struct RepeaterAir {
    Chat& chat;
    delivery::RepeaterRelay* repeater{nullptr};
    bool in_reach{true};  // the two boards hear each other
    unsigned direct{0}, relayed{0}, keys{0}, keys_relayed{0};  // frames the boards sent
    unsigned loss_percent{0};  // of every frame, on every path
    std::uint32_t seed{1};
    std::function<void(const Packet&)> spy{};  // hears every frame the boards send
    // True: the radio gave this frame up on a busy channel, it never left.
    std::function<bool(const Packet&, radio::AirPriority)> busy{};
    bool step1_y{false};  // board Y has step 1 firmware: it reads no relayed renewal
    std::uint32_t passed{0};
    std::optional<Packet> copy{};  // the repeater's, one tick later

    void leave(DirectConversationRadio& from, QueuedRadio& queue, DirectConversationRadio& to) {
        if (!queue.queued) return;
        const auto frame = *queue.queued;
        const bool allowed = from.launch_allowed();
        const bool given_up = allowed && busy && busy(frame, queue.asked);
        queue.queued.reset();
        if (given_up) from.launch_busy();
        if (!allowed || given_up) from.launch_dropped();
        from.queue_drained();
        if (!allowed || given_up) return;
        CHECK(frame.size() <= 255);
        const bool relayed_keys = frame[1] == 'R' && frame[3] == 2;
        if (relayed_keys) ++keys_relayed;
        else if (frame[1] == 'R') ++relayed;
        else if (frame.size() > 4 && std::memcmp(frame.data(), "OTF5", 4) == 0) ++keys;
        else ++direct;
        if (spy) spy(frame);
        if (in_reach && !lost() && hears(to, frame)) (void)to.on_receive(frame.data(), frame.size());
        if (repeater && !lost()) (void)repeater->on_frame({frame.data(), frame.size()}, chat.sx.now);
    }
    bool lost() {
        seed = seed * 1103515245U + 12345U;
        return (seed >> 16) % 100 < loss_percent;
    }
    [[nodiscard]] bool hears(const DirectConversationRadio& to, const Packet& frame) const {
        return !(step1_y && &to == &chat.radio_y && frame[1] == 'R' && (frame[3] & 0x7F) == 2);
    }
    // Both boards have keys of a later generation than these; how long it took.
    std::optional<std::uint64_t> renewed(std::uint64_t gen_x, std::uint64_t gen_y, std::uint64_t limit_ms) {
        for (std::uint64_t t = 0; t < limit_ms; t += 100) {
            if (generation(chat.owner_x, *chat.binding_x) > gen_x && generation(chat.owner_y, *chat.binding_y) > gen_y)
                return t;
            tick();
        }
        return std::nullopt;
    }
    void tick() {
        chat.sx.now += 100;
        chat.sy.now += 100;
        if (copy) {
            if (!lost()) (void)chat.radio_x.on_receive(copy->data(), copy->size());
            if (!lost() && hears(chat.radio_y, *copy)) (void)chat.radio_y.on_receive(copy->data(), copy->size());
            copy.reset();
        }
        chat.radio_x.service(true, !chat.qx.queued);
        chat.radio_y.service(true, !chat.qy.queued);
        leave(chat.radio_x, chat.qx, chat.radio_y);
        leave(chat.radio_y, chat.qy, chat.radio_x);
        if (!repeater) return;
        const auto next = repeater->next(chat.sx.now);
        if (!next.size) return;
        copy.emplace(next.data, next.data + next.size);
        repeater->sent(chat.sx.now);
        passed = repeater->counters().sent;
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 100) tick();
    }
    // Sends one text and returns how long until its sender knew it arrived;
    // nothing when it failed. The other phone gets it exactly once.
    std::optional<std::uint64_t> text(bool from_x, std::uint32_t id) {
        auto& from = from_x ? chat.radio_x : chat.radio_y;
        auto& to = from_x ? chat.radio_y : chat.radio_x;
        auto& owner = from_x ? chat.owner_x : chat.owner_y;
        auto& other = from_x ? chat.owner_y : chat.owner_x;
        const auto& binding = from_x ? *chat.binding_x : *chat.binding_y;
        const auto& other_binding = from_x ? *chat.binding_y : *chat.binding_x;
        const auto slot = *owner.scope_slot(binding), other_slot = *other.scope_slot(other_binding);
        const auto gen = generation(owner, binding), other_gen = generation(other, other_binding);
        // The largest text, so the relayed frame is the largest too.
        std::array<std::uint8_t, kDirectConfigurationMaxTextBytes> note{};
        note.fill('m');
        CHECK(gen && other_gen && from.send(slot, gen, id, note.data(), note.size()) == DirectResult::ok);
        DirectConfigurationDelivery phase{};
        std::uint64_t spent = 0;
        do {
            tick();
            spent += 100;
            CHECK(from.delivery(slot, gen, id, phase) == DirectResult::ok && spent < 40000);
        } while (phase == DirectConfigurationDelivery::queued);
        unsigned got = 0;
        DirectReceivedText in{};
        auto& after = from_x ? cursor_y : cursor_x;
        while (to.received(other_slot, other_gen, after, in) == DirectResult::ok) {
            after = in.message_id;
            ++got;
        }
        const bool delivered = phase == DirectConfigurationDelivery::delivered;
        CHECK(got == (delivered ? 1U : 0U));
        run(3000);
        return delivered ? std::optional<std::uint64_t>{spent} : std::nullopt;
    }
    std::uint32_t cursor_x{0}, cursor_y{0};
};

void radio_through_a_repeater() {
    f5_test::active_case = "a text and its confirmation through one repeater";
    Chat chat(1, 81, 7);
    chat.sx.now = chat.sy.now = 200000;
    RepeaterAir air{chat};
    const auto ready = [&] {
        for (int i = 0; i < 600 && !(chat.owner_x.traffic_grant(*chat.binding_x) &&
                                     chat.owner_y.traffic_grant(*chat.binding_y)); ++i) air.tick();
        air.run(20000);
        return chat.owner_x.traffic_grant(*chat.binding_x) && chat.owner_y.traffic_grant(*chat.binding_y);
    };
    CHECK(ready());
    delivery::RepeaterRelay repeater(0x51A7C0DE);
    CHECK(repeater.serve(f5_test::local_identity(chat.x)) && repeater.serve(f5_test::local_identity(chat.y)));

    // The switch off, as in every ordinary build: a repeater changes nothing.
    air.repeater = &repeater;
    air.run(20000);
    CHECK(air.text(true, 1) && air.text(false, 1));
    CHECK(air.relayed == 0 && chat.radio_x.relay_counters() == DirectConversationRadio::RelayCounters{});
    air.in_reach = false;
    CHECK(!air.text(true, 2) && air.relayed == 0);
    air.in_reach = true;
    air.run(80000);
    CHECK(ready());

    // On, but no repeater near: everything directly, as before.
    air.repeater = nullptr;
    chat.radio_x.use_repeater(true);
    chat.radio_y.use_repeater(true);
    CHECK(air.text(true, 3) && air.text(false, 3) && air.relayed == 0);
    // A repeater there, both in reach: still directly.
    air.repeater = &repeater;
    air.run(65000);
    CHECK(chat.radio_x.repeater_there(chat.sx.now) && chat.radio_y.repeater_there(chat.sy.now));
    CHECK(air.text(true, 4) && air.text(false, 4) && air.relayed == 0 && air.passed == 0);

    // Out of each other's reach: the second attempt goes through the repeater.
    air.in_reach = false;
    const auto first = air.text(true, 5);
    CHECK(first && *first >= 4000 && *first <= 5500);
    CHECK(chat.radio_x.via_repeater(chat.sx.now) && chat.radio_y.via_repeater(chat.sy.now));
    CHECK(air.passed == 2 && air.relayed == 2);  // the text and its confirmation, once each
    // From now on at once, both ways.
    const auto next = air.text(true, 6), back = air.text(false, 6);
    CHECK(next && *next <= 1000 && back && *back <= 1000);
    CHECK(air.passed == 6);
    // Nobody accepted a frame twice, and nothing went unsigned.
    CHECK(chat.radio_x.relay_counters().not_signed == 0 && chat.radio_x.relay_counters().from_sender == 0);

    // In reach again: hearing the other board itself ends it.
    air.in_reach = true;
    CHECK(air.text(true, 7));
    CHECK(!chat.radio_x.via_repeater(chat.sx.now) && !chat.radio_y.via_repeater(chat.sy.now));
    CHECK(chat.radio_y.relay_counters().from_sender > 0 && chat.radio_y.relay_counters().copies > 0);
    const auto relayed = air.relayed;
    CHECK(air.text(true, 8) && air.text(false, 8) && air.relayed == relayed);

    // The bench switch: in reach, but only the repeater's copies are taken.
    chat.radio_x.bench_relay_only(true);
    chat.radio_y.bench_relay_only(true);
    const auto slow = air.text(true, 9), quick = air.text(false, 9);
    CHECK(slow && *slow >= 4000 && quick && *quick <= 1000);
    CHECK(chat.radio_x.relay_counters().bench_ignored > 0 && chat.radio_y.relay_counters().bench_ignored > 0);
    // And without the repeater nothing gets through.
    air.repeater = nullptr;
    CHECK(!air.text(true, 10));
    CHECK(repeater.counters().by_result[static_cast<std::size_t>(delivery::RepeaterRelay::Result::bad_signature)] == 0);
}

// A board restarts: its radio and owner are made anew over the same storage, so
// keys, the known repeater and the way to its contact are gone.
template <typename Port, typename Pairing>
void restart(DirectConversationRadio& radio, Owner& owner, Port& port, QueuedRadio& queue, EndlessRandom& random,
             MemoryCatalog& catalog, Pairing& pairing) {
    radio.close();
    queue.queued.reset();
    owner.~Owner();
    radio.~DirectConversationRadio();
    new (&radio) DirectConversationRadio(port, queue, random);
    new (&owner) Owner(catalog, pairing, radio);
    radio.bind(owner);
    pairing.bind(radio);
    CHECK(owner.load());
    radio.use_repeater(true);
}

// Without a repeater the switch changes nothing: the same two boards send the
// same bytes at the same times through a restart and texts, on or off.
void no_repeater_no_difference() {
    f5_test::active_case = "I-630: no repeater near, the switch on or off";
    using Sent = std::vector<std::pair<std::uint64_t, Packet>>;
    const auto session = [](bool on) {
        fake::reset();
        Chat chat(1, 81, 7);
        chat.sx.now = chat.sy.now = 200000;
        RepeaterAir air{chat};
        Sent sent;
        air.spy = [&](const Packet& frame) { sent.emplace_back(chat.sx.now, frame); };
        chat.radio_x.use_repeater(on);
        chat.radio_y.use_repeater(on);
        CHECK(air.renewed(0, 0, 60000));
        air.run(20000);
        const auto gen_x = generation(chat.owner_x, *chat.binding_x), gen_y = generation(chat.owner_y, *chat.binding_y);
        restart(chat.radio_x, chat.owner_x, chat.px, chat.qx, chat.rx, chat.cx, chat.pairing_x);
        chat.radio_x.use_repeater(on);
        air.cursor_x = 0;
        air.loss_percent = 20;
        CHECK(air.renewed(gen_x, gen_y, 240000));
        air.loss_percent = 0;
        air.run(90000);
        CHECK(air.text(true, 1) && air.text(false, 1));
        CHECK(air.relayed == 0 && air.keys_relayed == 0);
        return sent;
    };
    const auto off = session(false), on = session(true);
    CHECK(off.size() > 20 && off == on);
}

// REPEATER_RELAY_ENVELOPE_V1.md: key renewals through the repeater (I-630).
void renewals_through_a_repeater() {
    using Counters = DirectConversationRadio::RelayCounters;
    using Result = delivery::RepeaterRelay::Result;
    f5_test::active_case = "I-630: keys renewed through one repeater";
    Chat chat(1, 81, 7);
    chat.sx.now = chat.sy.now = 200000;
    RepeaterAir air{chat};
    const auto gens = [&] {
        return std::pair{generation(chat.owner_x, *chat.binding_x), generation(chat.owner_y, *chat.binding_y)};
    };
    const auto restart_x = [&] {
        restart(chat.radio_x, chat.owner_x, chat.px, chat.qx, chat.rx, chat.cx, chat.pairing_x);
        air.cursor_x = 0;  // its received texts are numbered anew
    };
    const auto restart_y = [&] {
        restart(chat.radio_y, chat.owner_y, chat.py, chat.qy, chat.ry, chat.cy, chat.pairing_y);
        air.cursor_y = 0;  // its received texts are numbered anew
    };
    CHECK(air.renewed(0, 0, 60000));
    air.run(20000);

    // No repeater near: the switch changes no frame and no time.
    chat.radio_x.use_repeater(true);
    chat.radio_y.use_repeater(true);
    auto before = gens();
    restart_x();
    CHECK(air.renewed(before.first, before.second, 60000));
    air.run(20000);
    CHECK(air.keys_relayed == 0 && chat.radio_y.relay_counters() == Counters{});

    delivery::RepeaterRelay repeater(0x51A7C0DE);
    CHECK(repeater.serve(f5_test::local_identity(chat.x)) && repeater.serve(f5_test::local_identity(chat.y)));
    air.repeater = &repeater;
    air.run(65000);
    std::uint32_t id = 1;

    // The boards hear only the repeater; each restarts once, then both.
    air.in_reach = false;
    std::vector<Packet> captured;
    air.spy = [&](const Packet& frame) {
        if (frame[1] == 'R' && frame[3] == 2) captured.push_back(frame);
    };
    for (unsigned round = 0; round < 3; ++round) {
        before = gens();
        if (round != 1) restart_x();
        if (round != 0) restart_y();
        const auto took = air.renewed(before.first, before.second, 180000);
        std::fprintf(stderr, "I-630 only the repeater, restart %s: new keys after %llu ms\n",
                     round == 0 ? "X" : round == 1 ? "Y" : "both", static_cast<unsigned long long>(took.value_or(0)));
        CHECK(took && *took <= 90000);  // up to a minute until the next announcement
        air.run(20000);
        const auto there = air.text(true, id), back = air.text(false, id);
        ++id;
        // The renewal already showed the way: no direct attempt first.
        CHECK(there && back && *there <= 1000 && *back <= 1000);
    }
    air.spy = nullptr;
    CHECK(!captured.empty() && repeater.counters().by_result[static_cast<std::size_t>(Result::bad_signature)] == 0);

    // Forged and old renewals: a changed byte is never passed on; one taken
    // earlier, or sent as the repeater's copy, changes no keys.
    f5_test::active_case = "I-630: forged and repeated renewal frames";
    before = gens();
    const auto passed_before = repeater.counters().sent;
    for (const auto& frame : captured) {
        for (const std::size_t at : {std::size_t{20}, frame.size() - 70, frame.size() - 1}) {
            auto forged = frame;
            forged[at] ^= 1;
            chat.sx.now += 3000;
            chat.sy.now += 3000;
            CHECK(repeater.on_frame({forged.data(), forged.size()}, chat.sx.now) != Result::passed_on);
            forged[3] |= 0x80;
            (void)chat.radio_x.on_receive(forged.data(), forged.size());
            (void)chat.radio_y.on_receive(forged.data(), forged.size());
        }
        auto old = frame;
        old[3] |= 0x80;
        (void)chat.radio_x.on_receive(old.data(), old.size());
        (void)chat.radio_y.on_receive(old.data(), old.size());
        CHECK(gens() == before);
    }
    CHECK(repeater.counters().sent == passed_before);
    air.run(90000);
    CHECK(gens().first >= before.first && air.text(true, id) && air.text(false, id));
    ++id;

    // Frames lost on every path, the repeater's too.
    for (const unsigned percent : {20U, 40U}) {
        f5_test::active_case = "I-630: renewals through the repeater with lost frames";
        std::uint64_t most = 0, total = 0;
        constexpr unsigned kRounds = 20;
        for (unsigned round = 0; round < kRounds; ++round) {
            before = gens();
            air.seed = percent * 1000 + round;
            air.loss_percent = percent;
            (round & 1) != 0 ? restart_y() : restart_x();
            const auto took = air.renewed(before.first, before.second, 900000);
            CHECK(took);
            most = std::max(most, took.value_or(900000));
            total += took.value_or(900000);
            air.loss_percent = 0;
            air.run(90000);
        }
        std::fprintf(stderr, "I-630 %u%% of all frames lost: mean %llu ms, worst %llu ms\n", percent,
                     static_cast<unsigned long long>(total / kRounds), static_cast<unsigned long long>(most));
        CHECK(most <= (percent == 20 ? 240000U : 600000U));
    }
    CHECK(air.text(true, id) && air.text(false, id));
    ++id;

    // In reach with a repeater there: new keys as quickly as without one, and
    // the direct answers end the way through the repeater.
    f5_test::active_case = "I-630: in reach, with a repeater";
    air.in_reach = true;
    before = gens();
    restart_x();
    const auto near = air.renewed(before.first, before.second, 60000);
    CHECK(near && *near <= 15000);
    air.run(20000);
    CHECK(air.text(true, id) && !chat.radio_x.via_repeater(chat.sx.now) && !chat.radio_y.via_repeater(chat.sy.now));
    ++id;

    // The contact has step 1 firmware: relayed renewals are nothing to it, the
    // direct copies still bring new keys.
    f5_test::active_case = "I-630: a contact that reads no relayed renewal";
    air.step1_y = true;
    for (unsigned round = 0; round < 4; ++round) {
        air.run(65000);
        before = gens();
        (round & 1) != 0 ? restart_y() : restart_x();
        const auto took = air.renewed(before.first, before.second, 60000);
        CHECK(took && *took <= 30000);
    }
    air.run(20000);
    CHECK(air.text(true, id) && air.text(false, id));
    ++id;
    air.step1_y = false;

    // The repeater goes away: directly again, at the latest when it is given up.
    f5_test::active_case = "I-630: the repeater is gone";
    air.repeater = nullptr;
    before = gens();
    restart_y();
    CHECK(air.renewed(before.first, before.second, 60000));

    // The bench switch: renewals too are taken only from the repeater.
    f5_test::active_case = "I-630: bench switch";
    air.run(20000);
    chat.radio_x.bench_relay_only(true);
    chat.radio_y.bench_relay_only(true);
    before = gens();
    restart_x();
    chat.radio_x.bench_relay_only(true);
    CHECK(!air.renewed(before.first, before.second, 120000));
    air.repeater = &repeater;
    CHECK(air.renewed(before.first, before.second, 240000));
}

// I-633 with the repeater: a relayed frame has its chat frame's priority, and one
// the radio gave up on a busy channel is no attempt and no step towards the
// repeater.
void priorities_through_a_repeater() {
    using P = radio::AirPriority;
    f5_test::active_case = "I-633: priorities through one repeater";
    fake::reset();
    Chat chat(1, 81, 7);
    chat.sx.now = chat.sy.now = 200000;
    RepeaterAir air{chat};
    const auto relayed = [](const Packet& f) { return f[1] == 'R'; };
    const auto inner = [&](const Packet& f) {  // the chat frame inside
        if (!relayed(f)) return f;
        return f[3] == 2 ? Packet(f.begin() + 16, f.end()) : Packet(f.begin() + 8, f.end() - 64);
    };
    const auto keys = [](const Packet& f) { return f.size() > 5 && std::memcmp(f.data(), "OTF5", 4) == 0 ? f[5] : 0; };
    const auto data = [](const Packet& f) {
        return f[0] == 'O' && f[1] == 'T' && f[3] == static_cast<std::uint8_t>(protocol::v1::Type::data);
    };
    CHECK(air.renewed(0, 0, 60000));
    delivery::RepeaterRelay repeater(0x51A7C0DE);
    CHECK(repeater.serve(f5_test::local_identity(chat.x)) && repeater.serve(f5_test::local_identity(chat.y)));
    chat.radio_x.use_repeater(true);
    chat.radio_y.use_repeater(true);
    air.repeater = &repeater;
    air.run(65000);
    air.in_reach = false;

    // Every copy that did not leave is made up for: the direct one first, then
    // the relayed one, 4 s after the direct one left.
    std::vector<std::pair<std::uint64_t, bool>> left;
    unsigned refused_direct = 0, refused_relayed = 0;
    air.busy = [&](const Packet& f, P) {
        if (!data(inner(f))) return false;
        auto& refused = relayed(f) ? refused_relayed : refused_direct;
        if (refused < 5) {
            ++refused;
            return true;
        }
        left.emplace_back(chat.sx.now, relayed(f));
        return false;
    };
    CHECK(air.text(true, 1));
    CHECK(refused_direct == 5 && refused_relayed == 5);
    CHECK(left.size() == 2 && !left[0].second && left[1].second);
    const auto between = left[1].first - left[0].first;
    CHECK(between >= 4000 && between <= 5500);

    // Keys through the repeater, every frame given up once in each form.
    f5_test::active_case = "I-633: key renewal through one repeater on a busy channel";
    unsigned starts = 0, answers = 0, confirmations = 0, texts = 0;
    std::vector<Packet> seen;
    air.busy = [&](const Packet& f, P asked) {
        const auto chat_frame = inner(f);
        if (const auto kind = keys(chat_frame); kind != 0) {
            CHECK(asked == (kind == 1 ? P::normal : P::prompt));
            if (relayed(f)) ++(kind == 1 ? starts : answers);
            if (std::find(seen.begin(), seen.end(), f) == seen.end()) {
                seen.push_back(f);
                return true;
            }
        } else if (data(chat_frame)) {
            CHECK(asked == P::normal || asked == P::background);
            if (relayed(f)) ++texts;
        } else {
            CHECK(asked == P::prompt);
            if (relayed(f)) ++confirmations;
        }
        return false;
    };
    const auto gen_x = generation(chat.owner_x, *chat.binding_x), gen_y = generation(chat.owner_y, *chat.binding_y);
    restart(chat.radio_x, chat.owner_x, chat.px, chat.qx, chat.rx, chat.cx, chat.pairing_x);
    air.cursor_x = 0;
    const auto took = air.renewed(gen_x, gen_y, 180000);
    CHECK(took && *took <= 90000);
    air.run(20000);
    CHECK(air.text(true, 2) && air.text(false, 2));
    CHECK(starts > 0 && answers > 0 && confirmations > 0 && texts > 0);

    // "Need assistance" through the repeater is urgent like the direct one.
    f5_test::active_case = "I-633: need assistance through one repeater";
    unsigned urgent = 0;
    air.busy = [&](const Packet& f, P asked) {
        if (data(inner(f)) && asked == P::urgent && relayed(f)) ++urgent;
        return false;
    };
    const auto slot = *chat.owner_x.scope_slot(*chat.binding_x);
    const auto gen = generation(chat.owner_x, *chat.binding_x);
    const Packet help{'h'};
    DirectResult taken = DirectResult::busy;
    for (int i = 0; i < 100 && taken != DirectResult::ok; ++i) {
        taken = chat.radio_x.send_first(slot, gen, 3, help.data(), help.size());
        if (taken != DirectResult::ok) air.tick();
    }
    air.run(2000);
    DirectConfigurationDelivery phase{};
    CHECK(chat.radio_x.delivery(slot, gen, 3, phase) == DirectResult::ok &&
          phase != DirectConfigurationDelivery::queued && phase != DirectConfigurationDelivery::failed);
    CHECK(urgent == 1);
}

void radio_scope_names_another_chat() {
    namespace se = opentrail::security_evaluation;
    f5_test::active_case = "I-191: chats A-B and C-B, same identity on B";
    fake::reset();
    auto ab = std::make_unique<Chat>(1, 81, 1);
    auto cb = std::make_unique<Chat>(5, 81, 11);
    CHECK(ab->binding_y && cb->binding_y && ab->binding_y->scope != cb->binding_y->scope);
    CHECK(f5_test::local_identity(ab->y) == f5_test::local_identity(cb->y));
    // B's record for its chat with C reads under B's identity and names that chat.
    {
        se::F5PairingTrustView view(cb->y.journal, cb->y.backend.at(0, EvaluationNamespace::enrollment),
                                    cb->y.binding, cb->y.completion, f5_test::local_identity(ab->y));
        se::InvitationKey named{};
        CHECK(view.read(named) && named == cb->binding_y->scope);
        view.retire();
    }

    f5_test::active_case = "I-191: the record names another chat: not opened";
    auto& b = *ab;
    const auto slot = *b.owner_y.scope_slot(*b.binding_y);
    CHECK(b.owner_y.entry(slot).state == DirectEntryState::accepted);
    b.py.lend = &cb->sy;
    b.sy.now = 200000;
    for (int i = 0; i < 3; ++i) {
        b.radio_y.service(true, true);
        b.sy.now += 1000;
    }
    CHECK(!b.radio_y.live_slot() && !b.radio_y.holds_identity() && !b.py.held && !b.qy.queued);
    CHECK(b.py.claims == 0);

    f5_test::active_case = "I-191: its own record: opened";
    b.py.lend = nullptr;
    b.sy.now += DirectConversationRadio::kSlotRestMs + 1000;
    b.radio_y.service(true, true);
    CHECK(b.radio_y.live_slot() == std::optional<std::size_t>{slot} && b.radio_y.holds_identity() && b.py.held);
    b.radio_y.service(false, true);
    CHECK(!b.radio_y.live_slot() && !b.py.held);
}

// I-538 (D-416): End chat while someone shares location. The chat's link
// carries positions and "stopped" on; it goes when both sides have stopped.
void radio_ended_chat_keeps_sharing() {
    struct Talk {
        Chat c;
        MemoryEndedStore store_x, store_y;
        DirectEndedChats ended_x{store_x}, ended_y{store_y};
        FakeLocation where_x, where_y;
        Air air;
        std::size_t slot_x, slot_y;
        std::uint32_t next_id{500};
        explicit Talk(unsigned seed)
            : c(seed, seed + 80, seed), air{c.radio_x, c.radio_y, c.qx, c.qy, c.sx, c.sy},
              slot_x(*c.owner_x.scope_slot(*c.binding_x)), slot_y(*c.owner_y.scope_slot(*c.binding_y)) {
            c.owner_x.bind_ended(&ended_x, &c.radio_x);
            c.owner_y.bind_ended(&ended_y, &c.radio_y);
            for (auto* where : {&where_x, &where_y}) {
                where->scope = direct_location_scope_id(c.binding_x->scope);
                where->kept = true;
            }
            c.radio_x.bind_location(&where_x);
            c.radio_y.bind_location(&where_y);
            c.sx.now = c.sy.now = 200000;
            CHECK(air.until_ready(c.owner_x, *c.binding_x, c.owner_y, *c.binding_y, 30000));
            air.run(3000);
            // Chats from before the start get one stop (I-537): not counted here.
            stops_before = c.radio_x.location_counters().stops;
        }
        std::uint32_t stops_before{0};
        std::uint32_t stops_x() const { return c.radio_x.location_counters().stops - stops_before; }
        std::uint64_t gen_x() { return generation(c.owner_x, *c.binding_x); }
        std::uint64_t gen_y() { return generation(c.owner_y, *c.binding_y); }
        bool x_sees_y() {
            DirectLocationPin pin{};
            return c.radio_x.location(slot_x, gen_x(), pin) == DirectResult::ok;
        }
        bool y_sees_x() {
            DirectLocationPin pin{};
            return c.radio_y.location(slot_y, gen_y(), pin) == DirectResult::ok;
        }
        bool gone_x() { return c.owner_x.entry(slot_x).state == DirectEntryState::empty; }
        bool gone_y() { return c.owner_y.entry(slot_y).state == DirectEntryState::empty; }
        DirectResult send_x() {
            const Packet note{'h', 'i'};
            return c.radio_x.send(slot_x, gen_x(), next_id++, note.data(), note.size());
        }
        DirectResult send_y() {
            const Packet note{'y', 'o'};
            return c.radio_y.send(slot_y, gen_y(), next_id++, note.data(), note.size());
        }
        DirectResult end_x() { return c.owner_x.end_chat(*c.binding_x); }
        DirectResult end_y() { return c.owner_y.end_chat(*c.binding_y); }
        bool x_reads() {
            DirectReceivedText in{};
            return c.radio_x.received(slot_x, gen_x(), 0, in) == DirectResult::ok;
        }
    };

    fake::reset();
    {
        f5_test::active_case = "I-538: nobody shares: the keys go at once";
        auto t = std::make_unique<Talk>(1);
        CHECK(t->end_x() == DirectResult::ok && t->gone_x() && !t->c.radio_x.live_slot() && !t->c.px.held);
    }
    {
        f5_test::active_case = "I-538: only I share: positions go on after End";
        auto t = std::make_unique<Talk>(2);
        t->where_x.sharing = true;
        t->air.run(3000);
        CHECK(t->y_sees_x());
        CHECK(t->end_x() == DirectResult::ok && t->c.owner_x.ended(t->slot_x) && t->send_x() == DirectResult::stale);
        const auto sent = t->c.radio_x.location_counters().sent;
        for (int i = 0; i < 6; ++i) t->air.skip(DirectConversationRadio::kLocationIntervalMs);
        CHECK(t->c.radio_x.location_counters().sent >= sent + 5 && t->y_sees_x());
        CHECK(t->c.owner_x.ended(t->slot_x));

        f5_test::active_case = "I-538: the other person writes: the chat opens again with that text";
        CHECK(t->send_y() == DirectResult::ok);
        t->air.run(3000);
        CHECK(!t->c.owner_x.ended(t->slot_x) && t->x_reads() && t->send_x() == DirectResult::ok);
        t->air.run(5000);

        f5_test::active_case = "I-538: a text not read yet goes with End; so does one waiting";
        CHECK(t->send_y() == DirectResult::ok);
        t->air.run(3000);
        CHECK(t->end_x() == DirectResult::ok && !t->x_reads());

        f5_test::active_case = "I-538: a text collected before End that comes again opens nothing";
        t->c.owner_x.text_arrived(t->slot_x);
        const auto id = t->next_id++;
        const Packet again{'o', 'k'};
        const auto send_again = [&] {
            CHECK(t->c.radio_y.send(t->slot_y, t->gen_y(), id, again.data(), again.size()) == DirectResult::ok);
            t->air.run(1500);
        };
        send_again();
        CHECK(t->x_reads());
        const auto receipts = t->c.radio_x.receipt_counters().sent;
        CHECK(t->c.radio_x.collected(t->slot_x, t->gen_x(), id) == DirectResult::ok);
        t->air.lose_a_data = 100;  // no receipt arrives
        t->air.run(3000);
        CHECK(t->end_x() == DirectResult::ok);
        t->air.lose_a_data = 0;
        send_again();
        CHECK(t->c.owner_x.ended(t->slot_x) && !t->x_reads());
        t->air.run(60000);
        CHECK(t->c.owner_x.ended(t->slot_x) && t->c.radio_x.receipt_counters().sent > receipts);
        DirectConfigurationDelivery phase{};
        CHECK(t->c.radio_y.delivery(t->slot_y, t->gen_y(), id, phase) == DirectResult::ok &&
              phase == DirectConfigurationDelivery::collected);

        f5_test::active_case = "I-538: my Stop: one stopped, then the link goes";
        t->where_x.sharing = false;
        t->air.run(2000);
        CHECK(!t->y_sees_x() && t->stops_x() == 1 && !t->gone_x());
        t->air.run(DirectConversationRadio::kEndedSettleMs + 3000);
        CHECK(t->gone_x() && !t->c.px.held && t->stops_x() == 1);
        CHECK(t->c.owner_y.entry(t->slot_y).state == DirectEntryState::accepted);
    }
    {
        f5_test::active_case = "I-538: only the other shares; its stop is lost twice";
        auto t = std::make_unique<Talk>(3);

        t->where_x.sharing = true;
        t->air.run(3000);
        CHECK(t->y_sees_x() && t->end_y() == DirectResult::ok && t->c.owner_y.ended(t->slot_y));
        t->where_x.sharing = false;
        t->air.lose_a_data = 2;
        t->air.run(DirectConversationRadio::kStopRetryMs + 10000);
        CHECK(t->c.owner_y.ended(t->slot_y) && t->stops_x() == 2);
        t->air.run(DirectConversationRadio::kStopRetryMs + 10000);
        CHECK(t->gone_y() && t->stops_x() == 3);
        t->air.run(2 * DirectConversationRadio::kStopRetryMs);
        CHECK(t->stops_x() == 3);
    }
    {
        f5_test::active_case = "I-538: both share and both end; each Stop ends one side";
        auto t = std::make_unique<Talk>(4);
        t->where_x.sharing = t->where_y.sharing = true;
        t->air.run(6000);
        CHECK(t->x_sees_y() && t->y_sees_x());
        CHECK(t->end_x() == DirectResult::ok && t->end_y() == DirectResult::ok);
        t->air.skip(DirectConversationRadio::kLocationIntervalMs);
        CHECK(t->x_sees_y() && t->y_sees_x());
        t->where_x.sharing = false;
        t->air.run(20000);
        CHECK(!t->y_sees_x() && t->x_sees_y() && t->c.owner_x.ended(t->slot_x) && t->c.owner_y.ended(t->slot_y));
        // A Stop taken back at once finds the link.
        t->where_y.sharing = false;
        t->air.run(1000);
        t->where_y.sharing = true;
        t->air.run(20000);
        CHECK(t->x_sees_y() && t->c.owner_x.ended(t->slot_x));
        t->where_y.sharing = false;
        t->air.run(20000);
        CHECK(t->gone_x() && t->gone_y());
    }
    {
        f5_test::active_case = "I-538: the other board is away when I stop: at most the age limit";
        auto t = std::make_unique<Talk>(5);
        t->where_x.sharing = true;
        t->air.run(3000);
        CHECK(t->end_x() == DirectResult::ok);
        t->air.b_on = false;
        t->where_x.sharing = false;
        for (std::uint64_t spent = 0; spent <= DirectConversationRadio::kRemovePinMs + 60000 && !t->gone_x();
             spent += 1000)
            t->air.tick(1000);
        CHECK(t->gone_x() && t->stops_x() <= DirectConversationRadio::kStopAttempts);
        // The choices cannot be read: nothing is known, the link stays.
        auto u = std::make_unique<Talk>(6);
        u->where_x.known = false;
        CHECK(u->end_x() == DirectResult::ok && u->c.owner_x.ended(u->slot_x));
        u->air.run(20000);
        CHECK(u->c.owner_x.ended(u->slot_x));
        u->where_x.known = true;
        u->air.run(10000);
        CHECK(u->gone_x());
    }
}

// I-511 (range walk 2026-12-23): three boards, a chat between each two. A
// board's one radio serves one chat at a time over its own records of each.
class HubPort final : public DirectRadioPort {
public:
    HubPort(QueuedRadio& queue, std::array<BoardRadioPort*, 2> ports, std::array<DirectIdentity, 2> scopes)
        : queue_(queue) {
        for (std::size_t i = 0; i < 2; ++i) lend(i, ports[i], scopes[i]);
    }
    void lend(std::size_t slot, BoardRadioPort* port, const DirectIdentity& scope) {
        ports_[slot] = port;
        scopes_[slot] = scope;
    }
    std::uint64_t now_ms() override { return now; }
    bool scope_stores(std::size_t slot, DirectScopeStores& out) override {
        return slot < ports_.size() && ports_[slot] && (last_ = slot, ports_[slot]->scope_stores(0, out));
    }
    persistence::PersistentStorage* acquire_identity() override {
        ++opens;
        held_ = last_;
        return ports_[held_]->acquire_identity();
    }
    void release_identity() override { ports_[held_]->release_identity(); }
    bool claim_lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        ++claims;
        auto* port = of(scope);
        return port != nullptr && port->claim_lanes(scope, generation);
    }
    DirectTextStoragePort::Lanes lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        auto* port = of(scope);
        return port ? port->lanes(scope, generation) : DirectTextStoragePort::Lanes{};
    }
    bool retire_lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        auto* port = of(scope);
        return port != nullptr && port->retire_lanes(scope, generation);
    }
    bool lanes_absent(const DirectIdentity& scope) override {
        auto* port = of(scope);
        return port != nullptr && port->lanes_absent(scope);
    }
    void discard_queued() override { queue_.queued.reset(); }
    std::uint64_t now{200000};
    unsigned claims{0}, opens{0};
private:
    BoardRadioPort* of(const DirectIdentity& scope) {
        for (std::size_t i = 0; i < scopes_.size(); ++i) if (ports_[i] && scopes_[i] == scope) return ports_[i];
        return nullptr;
    }
    QueuedRadio& queue_;
    std::array<BoardRadioPort*, Owner::kConversations> ports_{};
    std::array<DirectIdentity, Owner::kConversations> scopes_{};
    std::size_t last_{0}, held_{0};
};

// Puts chats that are already paired into one board's catalog.
class PairedChats final : public DirectPairingPort {
public:
    bool begin(const Ticket&, std::size_t) override { return true; }
    std::optional<DirectBinding> reviewed(const Ticket&) override { return binding; }
    bool commit_local_vote(const Ticket&, const DirectBinding&) override { return true; }
    bool peer_committed(const Ticket&, const DirectBinding&) override { return true; }
    bool failed(const Ticket&) override { return false; }
    void cancel(const Ticket&) override {}
    bool retire_scope(std::size_t, const DirectBinding&) override { return true; }
    std::uint64_t ready_session(const DirectBinding& b) const override { return radio ? radio->ready_session(b) : 0; }
    std::optional<DirectBinding> binding;
    DirectConversationRadio* radio{nullptr};
};

struct Hub {
    QueuedRadio queue;
    HubPort port;
    EndlessRandom random;
    DirectConversationRadio radio;
    PairedChats pairing;
    MemoryCatalog catalog;
    Owner owner;
    std::array<DirectBinding, 2> chats;
    std::array<std::size_t, 2> at{0, 1};  // the catalog slot of each chat
    bool pairing_now{false};  // a pairing holds the radio
    std::uint32_t next_delivery{20};
    // The phone: each text goes again until the other board has it.
    struct Text { std::size_t slot; std::uint32_t id; std::uint64_t asked_ms; bool done; std::uint64_t done_ms; };
    std::vector<Text> texts;
    std::uint64_t next_phone_ms{0};
    std::array<std::vector<std::uint32_t>, 2> arrived;  // the other phones' message ids, as read

    Hub(Board& authority, std::array<BoardRadioPort*, 2> ports, std::array<DirectBinding, 2> bindings, unsigned seed)
        : port(queue, ports, {bindings[0].scope, bindings[1].scope}), random(static_cast<std::uint8_t>(seed)),
          radio(port, queue, random), owner(catalog, pairing, radio), chats(bindings) {
        pairing.radio = &radio;
        radio.bind(owner);
        CHECK(owner.load());
        const auto& now = authority.authority.value;
        for (std::uint32_t i = 0; i < 2; ++i) {
            pairing.binding = bindings[i];
            CHECK(owner.begin(now, 8, 9 + i, 10 + i, CompanionEnrollmentRole::initiator, f5_test::pairing_code) ==
                  DirectResult::ok);
            const auto ticket = owner.request();
            CHECK(owner.accept(now, ticket) == DirectResult::ok);
            CHECK(owner.finish(now, ticket) == DirectResult::ok);
            CHECK(owner.scope_slot(bindings[i]) == std::optional<std::size_t>{i});
        }
        owner.set_paced(true);
        const std::uint8_t name[] = {'H', static_cast<std::uint8_t>('0' + seed % 10)};
        CHECK(radio.set_own_name(name, sizeof name));
    }
    // D-306: the chat starts again with the same board: new keys replace it.
    void paired_again(Board& authority, std::size_t chat, BoardRadioPort& with, const DirectBinding& binding) {
        const auto& now = authority.authority.value;
        const auto delivery = next_delivery++;
        pairing.binding = binding;
        CHECK(owner.begin(now, 8, delivery, delivery + 1, CompanionEnrollmentRole::initiator,
                          f5_test::pairing_code) == DirectResult::ok);
        const auto ticket = owner.request();
        CHECK(owner.accept(now, ticket) == DirectResult::ok);
        CHECK(owner.finish(now, ticket) == DirectResult::ok);
        const auto slot = owner.scope_slot(binding);
        CHECK(slot && *slot != at[1 - chat]);
        at[chat] = *slot;
        chats[chat] = binding;
        port.lend(*slot, &with, binding.scope);
    }
    void text(std::size_t slot, std::uint32_t id) { texts.push_back({slot, id, port.now, false, 0}); }
    bool all_done() const {
        return std::all_of(texts.begin(), texts.end(), [](const Text& t) { return t.done; });
    }
    void phone() {
        if (port.now < next_phone_ms) return;
        next_phone_ms = port.now + 1000;
        for (std::size_t slot = 0; slot < 2; ++slot) {
            // One text of each chat at a time, oldest first, as the app sends.
            const auto next = std::find_if(texts.begin(), texts.end(),
                                           [&](const Text& t) { return t.slot == slot && !t.done; });
            const auto grant = owner.traffic_grant(chats[slot]);
            const auto gen = grant ? grant->generation : owner.held_generation(chats[slot]);
            if (gen == 0) continue;
            // The other phone's texts are read, and each is said collected.
            DirectReceivedText in{};
            for (std::uint32_t after = 0; radio.received(at[slot], gen, after, in) == DirectResult::ok;) {
                after = in.message_id;
                arrived[slot].push_back(in.sender_id);
                (void)radio.collected(at[slot], gen, in.sender_id);
            }
            if (next == texts.end()) continue;
            DirectConfigurationDelivery phase{};
            const auto known = radio.delivery(at[slot], gen, next->id, phase);
            if (known == DirectResult::ok && (phase == DirectConfigurationDelivery::delivered ||
                                              phase == DirectConfigurationDelivery::collected)) {
                next->done = true;
                next->done_ms = port.now;
            } else if (known != DirectResult::ok || phase == DirectConfigurationDelivery::failed) {
                const Packet bytes{'t', static_cast<std::uint8_t>(next->id)};
                (void)radio.send(at[slot], gen, next->id, bytes.data(), bytes.size());
            }
        }
    }
};

struct Trio {
    std::array<Hub*, 3> hubs;
    std::array<bool, 3> in_range{true, true, true};
    unsigned loss_percent{0};
    std::uint32_t noise{12345};
    struct InFlight { std::uint64_t due; std::size_t from; Packet frame; };
    std::vector<InFlight> flying{};
    // Sees each frame before it goes; false: it does not leave the radio.
    std::function<bool(std::size_t, const Packet&, radio::AirPriority)> on_launch{};
    // What each board's radio did when it left a chat: by its own choice right
    // after that chat's START, before an answer could come (early), or with new
    // keys not in use yet (unused_keys).
    struct Watch {
        std::optional<std::size_t> live{};
        std::optional<std::uint64_t> start_ms{};
        std::optional<unsigned> claims_at_last_frame{};
        bool handshake{false};
    };
    std::array<Watch, 3> watched{};
    unsigned early{0}, unused_keys{0};
    // Key changes each board started: its START frames, copies not counted.
    std::array<unsigned, 3> new_starts{};
    std::array<Packet, 3> last_start{};
    static unsigned rekey_kind(const Packet& frame) {
        return frame.size() > 5 && std::memcmp(frame.data(), "OTF5", 4) == 0 ? frame[5] : 0U;
    }
    // A handshake frame this board sent, or took.
    void saw_frame(std::size_t i, const Packet& frame, bool sent) {
        const auto kind = rekey_kind(frame);
        if (kind == 0) return;
        auto& w = watched[i];
        if (kind == 7) {
            if (w.handshake) w.claims_at_last_frame = hubs[i]->port.claims;
            w.handshake = false;
        } else if (kind <= 4) {  // later kinds are also repeated after the keys are in use
            w.handshake = true;
        }
        if (sent && kind == 1) {
            w.start_ms = hubs[i]->port.now;
            if (frame != last_start[i]) ++new_starts[i];
            last_start[i] = frame;
        } else {
            w.start_ms.reset();
        }
    }
    void watch(std::size_t i, bool own_choice) {
        auto& w = watched[i];
        const auto live = hubs[i]->radio.live_slot();
        if (live == w.live) return;
        if (w.live) {
            if (own_choice && w.start_ms && hubs[i]->port.now - *w.start_ms < DirectConversationRadio::kStartAnswerMs) ++early;
            if (w.claims_at_last_frame && *w.claims_at_last_frame == hubs[i]->port.claims) ++unused_keys;
        }
        w = Watch{};
        w.live = live;
    }
    bool lost() {
        noise = noise * 1103515245U + 12345U;
        return (noise >> 16) % 100 < loss_percent;
    }
    void tick() {
        for (auto* h : hubs) h->port.now += 200;
        const auto now = hubs[0]->port.now;
        for (std::size_t i = 0; i < flying.size();) {
            if (flying[i].due > now) { ++i; continue; }
            const auto in = flying[i];
            flying.erase(flying.begin() + static_cast<std::ptrdiff_t>(i));
            for (std::size_t to = 0; to < 3; ++to)
                if (to != in.from && in_range[to] && in_range[in.from] && !lost()) {
                    const bool taken = hubs[to]->radio.on_receive(in.frame.data(), in.frame.size());
                    watch(to, false);
                    // Boards answer true for any offer; the later kinds only when it was theirs.
                    if (taken && rekey_kind(in.frame) > 2) saw_frame(to, in.frame, false);
                }
        }
        for (std::size_t i = 0; i < 3; ++i) {
            auto& h = *hubs[i];
            h.radio.service(!h.pairing_now, !h.queue.queued);
            watch(i, true);
            h.phone();
            if (!h.queue.queued) continue;
            const auto frame = *h.queue.queued;
            bool go = h.radio.launch_allowed();
            h.queue.queued.reset();
            if (go && on_launch) go = on_launch(i, frame, h.queue.asked);
            if (!go) h.radio.launch_dropped();
            h.radio.queue_drained();
            if (go) {
                saw_frame(i, frame, true);
                flying.push_back({now + 400, i, frame});
            }
        }
    }
    void run(std::uint64_t ms) { for (std::uint64_t t = 0; t < ms; t += 200) tick(); }
    // Until every phone's texts are delivered: how long it took.
    std::uint64_t until_delivered(std::uint64_t limit_ms) {
        std::uint64_t spent = 0;
        const auto done = [&] { return std::all_of(hubs.begin(), hubs.end(), [](Hub* h) { return h->all_done(); }); };
        for (; spent < limit_ms && !done(); spent += 200) tick();
        return done() ? spent : limit_ms + 1;
    }
    unsigned claims() const { return hubs[0]->port.claims + hubs[1]->port.claims + hubs[2]->port.claims; }
};

void radio_three_boards_after_a_walk() {
    f5_test::active_case = "I-511: three boards, a chat between each two";
    fake::reset();
    auto ab = std::make_unique<Chat>(1, 81, 1);
    auto cb = std::make_unique<Chat>(5, 81, 11);
    auto ca = std::make_unique<Chat>(5, 1, 21);
    auto a = std::make_unique<Hub>(ab->x, std::array{&ab->px, &ca->py}, std::array{*ab->binding_x, *ca->binding_y}, 41);
    auto b = std::make_unique<Hub>(ab->y, std::array{&ab->py, &cb->py}, std::array{*ab->binding_y, *cb->binding_y}, 42);
    auto c = std::make_unique<Hub>(cb->x, std::array{&cb->px, &ca->px}, std::array{*cb->binding_x, *ca->binding_x}, 43);
    Trio air{{a.get(), b.get(), c.get()}};
    constexpr std::uint64_t kUsableMs = 120000;
    const auto report = [&](const char* what, std::uint64_t ms) {
        std::fprintf(stderr, "I-511 %s: %llu ms, lane claims so far %u\n", what,
                     static_cast<unsigned long long>(ms), air.claims());
    };

    f5_test::active_case = "I-511: every chat's text arrives though each board serves one chat at a time";
    a->text(0, 1); a->text(1, 2); b->text(0, 3); b->text(1, 4); c->text(0, 5); c->text(1, 6);
    auto took = air.until_delivered(600000);
    report("six chats' first texts", took);
    CHECK(took <= 300000);

    f5_test::active_case = "I-511: board A out of range for minutes, then a clean radio";
    air.in_range[0] = false;
    for (std::uint32_t i = 0; i < 4; ++i) a->text(0, 10 + i);
    b->text(0, 20);
    air.run(6 * 60000);
    CHECK(!a->all_done() && !b->all_done());
    air.in_range[0] = true;
    took = air.until_delivered(600000);
    report("texts after the walk", took);
    CHECK(took <= kUsableMs);

    f5_test::active_case = "I-511: texts right after the recovery, from both sides, the others busy";
    a->text(0, 30); b->text(0, 31); b->text(1, 32); c->text(1, 33);
    took = air.until_delivered(600000);
    report("texts right after", took);
    CHECK(took <= 180000);

    f5_test::active_case = "I-511: a third of the frames lost for minutes, both sides sending";
    air.loss_percent = 33;
    for (std::uint32_t i = 0; i < 3; ++i) { a->text(0, 40 + i); b->text(0, 50 + i); }
    air.run(5 * 60000);
    air.loss_percent = 0;
    took = air.until_delivered(600000);
    report("after the lossy minutes", took);
    CHECK(took <= kUsableMs);

    f5_test::active_case = "I-511: with nothing to send, no chat takes the radio from another";
    air.run(3 * 60000);
    const auto settled = air.claims();
    air.run(10 * 60000);
    report("ten idle minutes", 600000);
    CHECK(air.claims() == settled);

    f5_test::active_case = "I-511: a START that names no chat here closes nothing";
    Packet stranger(140, 0x5a);
    std::memcpy(stranger.data(), "OTF5", 4);
    stranger[4] = opentrail::protocol::air::kF5RekeyVersion;
    stranger[5] = 1;
    for (int i = 0; i < 8; ++i) stranger[8 + i] = static_cast<std::uint8_t>(kPurpose >> (56 - 8 * i));
    const auto opens = a->port.opens;
    const auto live = a->radio.live_slot();
    (void)a->radio.on_receive(stranger.data(), stranger.size());
    CHECK(a->port.opens == opens && a->radio.live_slot() == live && live);

    f5_test::active_case = "I-511: the radio stays for a START's answer and for new keys";
    air.early = air.unused_keys = 0;
    // Texts for both chats of every board, so each radio always has another
    // chat that wants it. (Ids stay below 128: they are the texts' bytes.)
    for (std::uint32_t round = 0; round < 11; ++round) {
        air.in_range = {true, round % 3 == 1, round % 3 == 2};
        a->text(0, 60 + round * 6); a->text(1, 61 + round * 6);
        b->text(0, 62 + round * 6); b->text(1, 63 + round * 6);
        c->text(0, 64 + round * 6); c->text(1, 65 + round * 6);
        air.run(150000 + round * 7000);
        air.in_range = {true, true, true};
        CHECK(air.until_delivered(600000) <= 600000);
    }
    std::fprintf(stderr, "I-511 radio left too early: %u after a START, %u with unused new keys\n", air.early,
                 air.unused_keys);
    CHECK(air.early == 0 && air.unused_keys == 0);
}

}  // namespace direct_text_test

namespace direct_text_test {

// D-287: what each phone reads (OTDC 6), through the board's real OTDC backend
// and the wire codec both ways, as the app receives it. Nullopt: no name.
// I-511: board A holds texts for contacts who are away. When B comes back its
// text goes soon, whichever chat had the radio, and the tries stay few.
void radio_held_text_after_a_while_away() {
    f5_test::active_case = "I-511: a held text goes soon after its contact is back";
    fake::reset();
    auto ab = std::make_unique<Chat>(1, 81, 1);
    auto cb = std::make_unique<Chat>(5, 81, 11);
    auto ca = std::make_unique<Chat>(5, 1, 21);
    auto a = std::make_unique<Hub>(ab->x, std::array{&ab->px, &ca->py}, std::array{*ab->binding_x, *ca->binding_y}, 41);
    auto b = std::make_unique<Hub>(ab->y, std::array{&ab->py, &cb->py}, std::array{*ab->binding_y, *cb->binding_y}, 42);
    auto c = std::make_unique<Hub>(cb->x, std::array{&cb->px, &ca->px}, std::array{*cb->binding_x, *ca->binding_x}, 43);
    Trio air{{a.get(), b.get(), c.get()}};
    a->text(0, 1); a->text(1, 2); b->text(0, 3); b->text(1, 4); c->text(0, 5); c->text(1, 6);
    CHECK(air.until_delivered(600000) <= 600000);
    std::uint32_t id = 10;
    // One text for B while the chat with C is idle, then texts for both.
    for (const bool both : {false, true}) {
        std::uint64_t worst = 0;
        for (unsigned round = 0; round < 16; ++round) {
            air.in_range = {true, true, true};
            CHECK(air.until_delivered(600000) <= 600000);
            air.run(60000);
            air.in_range = {true, false, false};
            a->text(0, id++);
            const auto text = a->texts.size() - 1;
            if (both) a->text(1, id++);
            const auto from = air.new_starts[0];
            constexpr std::uint64_t kAwayMs = 400000;
            air.run(kAwayMs + round * 13000);
            CHECK(!a->texts[text].done);
            CHECK((air.new_starts[0] - from) * 60000 <= 4 * (kAwayMs + round * 13000) + 2 * 60000);
            const auto back = a->port.now;
            air.in_range[1] = true;
            while (!a->texts[text].done && a->port.now - back < 600000) air.tick();
            worst = std::max(worst, a->port.now - back);
        }
        std::fprintf(stderr, "I-511 held text, %s: worst %llu ms after the contact is back\n",
                     both ? "both contacts away" : "one text", static_cast<unsigned long long>(worst));
        CHECK(worst <= (both ? 35000U : 45000U));
    }
}

// I-511 (bench 2026-12-25): a chat started again waited 35 s, because the
// other chat of that board got the radio first. The board does not know that a
// text waits: without keys it is still in the phone.
void radio_paired_chat_goes_first() {
    f5_test::active_case = "I-511: the chat just paired gets the radio first";
    fake::reset();
    std::vector<std::unique_ptr<Chat>> again;  // the boards below use them: gone last
    auto ab = std::make_unique<Chat>(1, 81, 1);
    auto cb = std::make_unique<Chat>(5, 81, 11);
    auto ca = std::make_unique<Chat>(5, 1, 21);
    auto a = std::make_unique<Hub>(ab->x, std::array{&ab->px, &ca->py}, std::array{*ab->binding_x, *ca->binding_y}, 41);
    auto b = std::make_unique<Hub>(ab->y, std::array{&ab->py, &cb->py}, std::array{*ab->binding_y, *cb->binding_y}, 42);
    auto c = std::make_unique<Hub>(cb->x, std::array{&cb->px, &ca->px}, std::array{*cb->binding_x, *ca->binding_x}, 43);
    Trio air{{a.get(), b.get(), c.get()}};
    a->text(0, 1); a->text(1, 2); b->text(1, 3);
    CHECK(air.until_delivered(600000) <= 300000);
    // Board A serves board B when the pairing takes the radio.
    air.run(60000);
    a->text(0, 4);
    CHECK(air.until_delivered(120000) <= 120000);
    CHECK(a->radio.live_slot() == std::optional<std::size_t>{a->at[0]});

    const auto pair_again = [&](std::uint8_t entropy, bool with_b) -> Chat& {
        again.push_back(std::make_unique<Chat>(1, 81, entropy, entropy));
        auto& chat = *again.back();
        CHECK(chat.binding_x->peer == a->chats[0].peer && chat.binding_x->scope != a->chats[0].scope);
        a->paired_again(ab->x, 0, chat.px, *chat.binding_x);
        if (with_b) b->paired_again(ab->y, 0, chat.py, *chat.binding_y);
        return chat;
    };

    f5_test::active_case = "I-511: A pairs again with B while C wants its turn too";
    a->pairing_now = b->pairing_now = true;
    a->text(0, 5);
    c->text(1, 6);
    air.run(19000);
    (void)pair_again(31, true);
    a->pairing_now = false;
    const auto paired_at = a->port.now;
    air.run(6000);  // board B still answers the pairing (bench: 6.6 s)
    b->pairing_now = false;
    CHECK(air.until_delivered(300000) <= 300000);
    const auto done = [](const Hub& h, std::uint32_t id) {
        const auto text = std::find_if(h.texts.begin(), h.texts.end(), [&](const Hub::Text& t) { return t.id == id; });
        CHECK(text != h.texts.end() && text->done);
        return text->done_ms;
    };
    const auto to_b = done(*a, 5) - paired_at, from_c = done(*c, 6) - paired_at;
    std::fprintf(stderr, "I-511 after pairing again: text to B %llu ms, C's text %llu ms\n",
                 static_cast<unsigned long long>(to_b), static_cast<unsigned long long>(from_c));
    CHECK(to_b <= 20000);
    CHECK(from_c <= 120000);

    f5_test::active_case = "I-511: a chat that keeps pairing again does not starve the others";
    air.run(DirectConversationRadio::kPairedTurnEveryMs);
    air.in_range[1] = false;  // B is never there, so each first turn lasts its full time
    c->text(1, 7);
    const auto from = a->port.now;
    for (std::uint8_t i = 0; i < 10; ++i) {
        a->pairing_now = true;
        air.run(1000);
        (void)pair_again(static_cast<std::uint8_t>(41 + i), false);
        a->pairing_now = false;
        air.run(24000);
    }
    const auto starved = done(*c, 7) - from;
    std::fprintf(stderr, "I-511 while A pairs again every 25 s: C's text %llu ms\n",
                 static_cast<unsigned long long>(starved));
    CHECK(starved <= DirectConversationRadio::kPairedTurnEveryMs);
}

// I-563 (D-428, OTDC 32): an urgent text goes before the texts the board holds.
void radio_urgent_text_first() {
    using Phase = DirectConfigurationDelivery;
    using Ids = std::vector<std::uint32_t>;
    f5_test::active_case = "I-563: three boards, a chat between each two";
    fake::reset();
    auto ab = std::make_unique<Chat>(1, 81, 1);
    auto cb = std::make_unique<Chat>(5, 81, 11);
    auto ca = std::make_unique<Chat>(5, 1, 21);
    auto a = std::make_unique<Hub>(ab->x, std::array{&ab->px, &ca->py}, std::array{*ab->binding_x, *ca->binding_y}, 41);
    auto b = std::make_unique<Hub>(ab->y, std::array{&ab->py, &cb->py}, std::array{*ab->binding_y, *cb->binding_y}, 42);
    auto c = std::make_unique<Hub>(cb->x, std::array{&cb->px, &ca->px}, std::array{*cb->binding_x, *ca->binding_x}, 43);
    Trio air{{a.get(), b.get(), c.get()}};
    a->text(0, 1); a->text(1, 2);
    CHECK(air.until_delivered(600000) <= 300000);
    // Board A's texts below are sent by hand. Its chat 0 is with board B
    // (B's chat 0), its chat 1 with board C (C's chat 1).
    const auto gen = [&](std::size_t chat) { return a->owner.held_generation(a->chats[chat]); };
    const auto send = [&](std::size_t chat, std::uint32_t id, bool first) {
        const Packet bytes{'t', static_cast<std::uint8_t>('a' + id % 26)};
        return first ? a->radio.send_first(a->at[chat], gen(chat), id, bytes.data(), bytes.size())
                     : a->radio.send(a->at[chat], gen(chat), id, bytes.data(), bytes.size());
    };
    const auto phase = [&](std::size_t chat, std::uint32_t id) {
        Phase out{};
        CHECK(a->radio.delivery(a->at[chat], gen(chat), id, out) == DirectResult::ok);
        return out;
    };
    const auto there = [&](std::size_t chat) -> Ids& { return chat == 0 ? b->arrived[0] : c->arrived[1]; };
    const auto until = [&](std::uint64_t limit_ms, const std::function<bool()>& done) {
        for (std::uint64_t spent = 0; spent < limit_ms; spent += 200) {
            if (done()) return true;
            air.tick();
        }
        return false;
    };
    const auto collected = [&](std::size_t chat, std::uint32_t id) { return phase(chat, id) == Phase::collected; };

    f5_test::active_case = "I-563: urgent before held; the held ones read failed and go again later";
    CHECK(a->radio.live_slot());
    const std::size_t other = *a->radio.live_slot() == a->at[0] ? 1 : 0;
    there(other).clear();
    CHECK(send(other, 101, false) == DirectResult::ok && send(other, 102, false) == DirectResult::ok);
    CHECK(send(other, 110, true) == DirectResult::ok);
    CHECK(phase(other, 101) == Phase::failed && phase(other, 102) == Phase::failed);
    CHECK(phase(other, 110) == Phase::queued);
    CHECK(until(300000, [&] { return collected(other, 110); }));
    CHECK(there(other) == Ids{110});
    for (const std::uint32_t id : {101U, 102U}) {
        CHECK(send(other, id, false) == DirectResult::ok);
        CHECK(until(60000, [&] { return collected(other, id); }));
    }
    CHECK((there(other) == Ids{110, 101, 102}));

    f5_test::active_case = "I-563: all places full: the newest regular text gives way, an urgent one never";
    there(0).clear();
    there(1).clear();
    a->pairing_now = true;  // neither chat has the radio
    air.run(1000);
    for (std::uint32_t id = 201; id <= 204; ++id) CHECK(send(0, id, false) == DirectResult::ok);
    CHECK(send(0, 205, false) == DirectResult::busy && send(1, 205, false) == DirectResult::busy);
    CHECK(send(1, 210, true) == DirectResult::ok);
    CHECK(phase(0, 204) == Phase::failed && phase(0, 203) == Phase::queued);
    CHECK(send(1, 210, true) == DirectResult::ok);  // the answer was lost: no second place
    CHECK(phase(0, 203) == Phase::queued);
    CHECK(send(1, 211, true) == DirectResult::ok);  // two urgent texts in one chat
    CHECK(phase(0, 203) == Phase::failed && phase(0, 202) == Phase::queued && phase(1, 210) == Phase::queued);
    CHECK(send(0, 202, true) == DirectResult::ok);  // a held text made urgent keeps its place
    CHECK(phase(0, 201) == Phase::failed && phase(0, 202) == Phase::queued);
    CHECK(send(0, 213, true) == DirectResult::ok);
    CHECK(send(1, 214, true) == DirectResult::busy && send(0, 215, false) == DirectResult::busy);
    CHECK(phase(1, 210) == Phase::queued && phase(1, 211) == Phase::queued && phase(0, 202) == Phase::queued);
    a->pairing_now = false;
    CHECK(until(600000, [&] {
        return collected(1, 210) && collected(1, 211) && collected(0, 202) && collected(0, 213);
    }));
    air.run(60000);
    CHECK((there(0) == Ids{202, 213} && there(1) == Ids{210, 211}));

    f5_test::active_case = "I-563: a text on the air ends first; its ACK is not the urgent one's";
    CHECK(until(60000, [&] { return a->radio.live_slot().has_value(); }));
    const std::size_t live = *a->radio.live_slot() == a->at[0] ? 0 : 1;
    there(live).clear();
    CHECK(until(60000, [&] { return send(live, 301, false) == DirectResult::ok; }));
    CHECK(send(live, 302, false) == DirectResult::busy);
    CHECK(send(live, 310, true) == DirectResult::ok && send(live, 310, true) == DirectResult::ok);
    CHECK(until(20000, [&] { return phase(live, 301) != Phase::queued; }));
    CHECK(phase(live, 301) == Phase::delivered && phase(live, 310) == Phase::queued);
    CHECK(until(60000, [&] { return phase(live, 310) == Phase::delivered || collected(live, 310); }));
    CHECK(until(60000, [&] { return collected(live, 310); }));
    CHECK((there(live) == Ids{301, 310}));

    f5_test::active_case = "I-563: the phone missed the answer: on the air or collected, it goes once";
    there(live).clear();
    CHECK(until(60000, [&] { return send(live, 401, true) == DirectResult::ok && phase(live, 401) == Phase::queued; }));
    CHECK(send(live, 401, true) == DirectResult::ok);
    CHECK(until(60000, [&] { return collected(live, 401); }));
    CHECK(send(live, 401, true) == DirectResult::ok && collected(live, 401));
    air.run(30000);
    CHECK(there(live) == Ids{401} && collected(live, 401));

    f5_test::active_case = "I-563: the other board has it but its ACK was lost";
    there(live).clear();
    auto& peer = live == 0 ? *b : *c;
    CHECK(send(live, 501, true) == DirectResult::ok);
    CHECK(until(20000, [&] {
        peer.next_phone_ms = 0;
        return !there(live).empty();
    }));
    air.in_range[0] = false;
    CHECK(until(60000, [&] { return phase(live, 501) != Phase::queued; }));
    CHECK(phase(live, 501) == Phase::failed);  // nothing told this board that it arrived
    CHECK(send(live, 501, true) == DirectResult::ok);
    air.in_range[0] = true;
    CHECK(until(300000, [&] {
        if (phase(live, 501) == Phase::failed) (void)send(live, 501, true);
        return collected(live, 501);
    }));
    for (int i = 0; i < 300; ++i) {
        air.tick();
        CHECK(collected(live, 501));  // stays so: no copy goes again
    }
    // The other phone knows a second copy by its id.
    CHECK(std::all_of(there(live).begin(), there(live).end(), [](std::uint32_t id) { return id == 501; }));
}

// I-633: how soon each frame of a private chat may go, and a frame the radio
// gave up on a busy channel is no attempt.
void radio_air_priorities() {
    using P = radio::AirPriority;
    f5_test::active_case = "I-633: priorities of a private chat";
    fake::reset();
    auto ab = std::make_unique<Chat>(1, 81, 1);
    auto cb = std::make_unique<Chat>(5, 81, 11);
    auto ca = std::make_unique<Chat>(5, 1, 21);
    auto a = std::make_unique<Hub>(ab->x, std::array{&ab->px, &ca->py}, std::array{*ab->binding_x, *ca->binding_y}, 41);
    auto b = std::make_unique<Hub>(ab->y, std::array{&ab->py, &cb->py}, std::array{*ab->binding_y, *cb->binding_y}, 42);
    auto c = std::make_unique<Hub>(cb->x, std::array{&cb->px, &ca->px}, std::array{*cb->binding_x, *ca->binding_x}, 43);
    Trio air{{a.get(), b.get(), c.get()}};
    const auto data = [](const Packet& f) {
        return f.size() > 3 && f[0] == 'O' && f[1] == 'T' && f[3] == static_cast<std::uint8_t>(protocol::v1::Type::data);
    };
    unsigned starts = 0, answers = 0, confirmations = 0;
    air.on_launch = [&](std::size_t, const Packet& f, P asked) {
        if (const auto kind = Trio::rekey_kind(f); kind != 0) {
            CHECK(asked == (kind == 1 ? P::normal : P::prompt));
            ++(kind == 1 ? starts : answers);
        } else if (data(f)) {
            CHECK(asked == P::normal || asked == P::background);
        } else {
            CHECK(asked == P::prompt);
            ++confirmations;
        }
        return true;
    };
    a->text(0, 1);
    CHECK(air.until_delivered(600000) <= 300000);
    CHECK(starts > 0 && answers > 0 && confirmations > 0);
    const auto chat = [&] { return a->radio.live_slot() && *a->radio.live_slot() == a->at[0]; };
    for (int i = 0; i < 3000 && !chat(); ++i) air.tick();
    CHECK(chat());
    air.run(5000);

    f5_test::active_case = "I-633: need assistance in a private chat, on a channel that stays busy";
    const auto gen = a->owner.held_generation(a->chats[0]);
    const Packet bytes{'h'};
    unsigned urgent = 0, left = 0;
    air.on_launch = [&](std::size_t i, const Packet& f, P asked) {
        if (i != 0 || !data(f) || asked != P::urgent) return true;
        if (++urgent <= 8) {
            a->radio.launch_busy();
            return false;
        }
        ++left;
        return true;
    };
    CHECK(!a->radio.urgent_waiting());
    DirectResult taken = DirectResult::busy;
    for (int i = 0; i < 100 && taken != DirectResult::ok; ++i) {
        taken = a->radio.send_first(a->at[0], gen, 601, bytes.data(), bytes.size());
        if (taken != DirectResult::ok) air.tick();
    }
    CHECK(taken == DirectResult::ok && a->radio.urgent_waiting());
    DirectConfigurationDelivery phase{};
    for (int i = 0; i < 60; ++i) {
        air.tick();
        CHECK(a->radio.delivery(a->at[0], gen, 601, phase) == DirectResult::ok);
        if (phase == DirectConfigurationDelivery::delivered || phase == DirectConfigurationDelivery::collected) break;
    }
    CHECK(phase == DirectConfigurationDelivery::delivered || phase == DirectConfigurationDelivery::collected);
    CHECK(urgent == 9 && left == 1 && !a->radio.urgent_waiting());
}

// I-563: held texts are in RAM only. After a restart the phone sends again.
void radio_urgent_text_and_restart() {
    using Phase = DirectConfigurationDelivery;
    f5_test::active_case = "I-563: board X restarts while it holds an urgent text";
    fake::reset();
    Chat chat(1, 81, 7);
    chat.sx.now = chat.sy.now = 200000;
    std::vector<std::uint32_t> arrived;
    std::uint32_t cursor = 0;
    const auto slot_x = *chat.owner_x.scope_slot(*chat.binding_x), slot_y = *chat.owner_y.scope_slot(*chat.binding_y);
    const auto read_y = [&] {
        DirectReceivedText in{};
        const auto gen = chat.owner_y.held_generation(*chat.binding_y);
        while (chat.radio_y.received(slot_y, gen, cursor, in) == DirectResult::ok) {
            cursor = in.message_id;
            arrived.push_back(in.sender_id);
            CHECK(chat.radio_y.collected(slot_y, gen, in.sender_id) == DirectResult::ok);
        }
    };
    const Packet help{'h', 'e', 'l', 'p'};
    const auto first = [&](DirectConversationRadio& radio, Owner& owner, std::uint32_t id) {
        return radio.send_first(slot_x, owner.held_generation(*chat.binding_x), id, help.data(), help.size());
    };
    const auto phase = [&](DirectConversationRadio& radio, Owner& owner, std::uint32_t id, Phase& out) {
        return radio.delivery(slot_x, owner.held_generation(*chat.binding_x), id, out);
    };
    Phase out{};
    {
        Air air{chat.radio_x, chat.radio_y, chat.qx, chat.qy, chat.sx, chat.sy};
        CHECK(air.until_ready(chat.owner_x, *chat.binding_x, chat.owner_y, *chat.binding_y, 30000));
        air.run(20000);
        // This one is on the other board, not yet read by its phone.
        CHECK(first(chat.radio_x, chat.owner_x, 1) == DirectResult::ok);
        air.run(3000);
        CHECK(phase(chat.radio_x, chat.owner_x, 1, out) == DirectResult::ok && out == Phase::delivered);
    }
    chat.radio_x.service(false, false);
    CHECK(first(chat.radio_x, chat.owner_x, 2) == DirectResult::ok);
    CHECK(phase(chat.radio_x, chat.owner_x, 2, out) == DirectResult::ok && out == Phase::queued);
    chat.radio_x.close();

    DirectConversationRadio radio(chat.px, chat.qx, chat.rx);
    Owner owner(chat.cx, chat.pairing_x, radio);
    radio.bind(owner);
    chat.pairing_x.bind(radio);
    CHECK(owner.load());
    // Not failed and not delivered: the board does not know them any more.
    CHECK(phase(radio, owner, 1, out) == DirectResult::refused && phase(radio, owner, 2, out) == DirectResult::refused);
    CHECK(first(radio, owner, 2) == DirectResult::ok && first(radio, owner, 1) == DirectResult::ok);
    CHECK(first(radio, owner, 2) == DirectResult::ok);
    Air air{radio, chat.radio_y, chat.qx, chat.qy, chat.sx, chat.sy};
    const auto collected = [&](std::uint32_t id) {
        return phase(radio, owner, id, out) == DirectResult::ok && out == Phase::collected;
    };
    for (unsigned i = 0; i < 3000 && !(collected(1) && collected(2)); ++i) {
        air.tick(100);
        // Y's phone comes back once both have arrived again.
        if (phase(radio, owner, 1, out) == DirectResult::ok && out == Phase::delivered) read_y();
    }
    CHECK(collected(1) && collected(2));
    air.run(20000);
    read_y();
    CHECK((arrived == std::vector<std::uint32_t>{1, 2}));  // each once
}

class PhoneLink final : public DirectLinkPort {
public:
    std::uint16_t connection_handle() noexcept override { return 8; }
};

std::optional<std::string> phone_read_name(ConfigurationDirectOwner& phone, Board& board, std::size_t slot,
                                           DirectConfigurationState expected) {
    DirectConfigurationCommand command{DirectConfigurationOperation::read};
    command.slot = static_cast<std::uint8_t>(slot);
    const auto result = phone.execute(board.authority.value.context, command, board.authority.value.now_ms);
    CHECK(result.status == DirectConfigurationStatus::ok && result.slot == slot && result.state == expected);
    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{};
    const auto encoded = encode_direct_configuration_result(result, bytes.data(), bytes.size());
    CHECK(encoded.encoded() && encoded.encoded_bytes == std::size_t{84} + result.peer_name.size);
    const auto decoded = decode_direct_configuration_result(bytes.data(), encoded.encoded_bytes);
    CHECK(decoded.decoded() && decoded.value.peer_name.size == result.peer_name.size &&
          decoded.value.binding == result.binding);
    if (decoded.value.peer_name.size == 0) return std::nullopt;
    const auto& name = decoded.value.peer_name;
    return std::string(name.bytes.begin(), name.bytes.begin() + name.size);
}

std::optional<std::string> held_name(const DirectConversationRadio& radio, std::size_t slot,
                                     const DirectBinding& binding) {
    DirectConfigurationPeerName name{};
    if (!radio.peer_name(slot, binding, name)) return std::nullopt;
    return std::string(name.bytes.begin(), name.bytes.begin() + name.size);
}

bool own(DirectConversationRadio& radio, const char* name) {
    return radio.set_own_name(reinterpret_cast<const std::uint8_t*>(name), std::strlen(name));
}

// D-287 (DESIGN.md 3.4): two boards pair by code and each sends its own public
// name inside the chat's authenticated session; each board keeps the other's
// and each phone reads it. A board on older firmware sends none and never ACKs
// ours: nothing else changes. A name outside the rules is never sent.
void radio_peer_name() {
    f5_test::active_case = "D-287: pairing over a native scope";
    fake::reset();
    Native native_packets;
    target::DirectNvsStorage native;
    CHECK(native_packets.ready() && native.ready());
    auto& scope = *native.scope(0);
    const pairing_adapter_test::SessionStores stores{&scope.external(Store::journal),
        &scope.external(Store::binding), &scope.external(Store::boot), &scope.external(Store::completion),
        &scope, &scope, scope.archive_capacity()};
    MemoryCatalog catalog_b;
    Board board_a(InvitationRole::initiator, 1, 100, true, &stores);
    Board board_b(InvitationRole::responder, 81, 50100, true);
    Side a(board_a, 31), b(board_b, 131);
    QueuedRadio queue_a, queue_b;
    EndlessRandom random_a(1), random_b(2);
    BoardRadioPort port_a(a, queue_a, &native, &native_packets), port_b(b, queue_b, nullptr, nullptr);
    DirectConversationRadio radio_a(port_a, queue_a, random_a);
    auto radio_b = std::make_unique<DirectConversationRadio>(port_b, queue_b, random_b);
    AuthenticatedPairing fixture_a(a, &native), fixture_b(b, nullptr);
    RadioPairing pairing_a(fixture_a, &native), pairing_b(fixture_b, nullptr);
    Owner owner_a(native, pairing_a, radio_a);
    auto owner_b = std::make_unique<Owner>(catalog_b, pairing_b, *radio_b);
    radio_a.bind(owner_a);
    owner_a.set_paced(true);
    radio_b->bind(*owner_b);
    pairing_a.bind(radio_a);
    pairing_b.bind(*radio_b);
    PhoneLink link;
    ConfigurationDirectOwner phone_a(board_a.authority, owner_a, link, &radio_a);
    auto phone_b = std::make_unique<ConfigurationDirectOwner>(board_b.authority, *owner_b, link, radio_b.get());
    begin(owner_a, board_a);
    begin(*owner_b, board_b);
    const auto ticket_a = owner_a.request(), ticket_b = owner_b->request();
    std::optional<DirectBinding> binding_a, binding_b;
    Limits limits{};
    limits.direct_completion = true;
    const auto result = pairing_adapter_test::drive(board_a, board_b, -1, -1, f5_test::pairing_code,
        pairing_adapter_test::TailFault::none, limits, false, [&](std::uint64_t) {
            if (binding_a) return;
            const auto review_a = pairing_a.reviewed(ticket_a), review_b = pairing_b.reviewed(ticket_b);
            if (!review_a || !review_b) return;
            CHECK(owner_a.accept(board_a.authority.value, ticket_a) == DirectResult::ok);
            CHECK(owner_b->accept(board_b.authority.value, ticket_b) == DirectResult::ok);
            binding_a = review_a;
            binding_b = review_b;
        });
    CHECK(result.a == Outcome::paired && result.b == Outcome::paired && binding_a && binding_b);
    CHECK(owner_a.finish(board_a.authority.value, ticket_a) == DirectResult::ok);
    CHECK(owner_b->finish(board_b.authority.value, ticket_b) == DirectResult::ok);
    board_a.adapter.reset();
    (void)board_a.session->close();
    board_a.session.reset();
    board_b.adapter.reset();
    (void)board_b.session->close();
    board_b.session.reset();
    const auto slot_a = *owner_a.scope_slot(*binding_a), slot_b = *owner_b->scope_slot(*binding_b);
    // Before any session: the phone reads the chat without a name.
    CHECK(!phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::accepted));

    f5_test::active_case = "D-287: a name outside the rules is never this board's chat name";
    CHECK(!own(radio_a, "A\xe2\x80\x8bna") && !radio_a.has_own_name());  // a zero-width space
    CHECK(!own(radio_a, " Ana") && !own(radio_a, "") && !radio_a.has_own_name());
    CHECK(own(radio_a, "Ana") && radio_a.has_own_name());

    // Board B is on older firmware: it has no name to send and refuses A's
    // (here: A's DATA never reaches it, so A never gets an ACK).
    f5_test::active_case = "D-287: an older peer sends no name and never ACKs ours; nothing else changes";
    a.now = 200000;
    b.now = 200000;
    Air air{radio_a, *radio_b, queue_a, queue_b, a, b};
    air.drop_a_data = true;
    CHECK(air.until_ready(owner_a, *binding_a, *owner_b, *binding_b, 30000));
    const auto gen_a = generation(owner_a, *binding_a), gen_b = generation(*owner_b, *binding_b);
    CHECK(gen_a && gen_b);
    air.run(3 * (Text::kDeliveryAttempts * Text::kAttemptIntervalMs + DirectConversationRadio::kNameRetryMs) + 10000);
    CHECK(radio_a.name_counters().unanswered == DirectConversationRadio::kNameAttempts &&
          radio_a.name_counters().sent == 0 && radio_b->name_counters().received == 0);
    // The chat stays Ready on the same keys; an unanswered name is no sign the
    // other board stopped answering, so no renewal starts beside the live keys.
    CHECK(generation(owner_a, *binding_a) == gen_a && generation(*owner_b, *binding_b) == gen_b);
    CHECK(!radio_a.renewing_beside_live_keys() && radio_a.unanswered_total() == 0);
    CHECK(!held_name(radio_a, slot_a, *binding_a) && !held_name(*radio_b, slot_b, *binding_b));
    CHECK(!phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::ready));
    CHECK(!phone_read_name(*phone_b, board_b, slot_b, DirectConfigurationState::ready));
    // A gave up for this lease: nothing more goes on the air.
    air.drop_a_data = false;
    const auto quiet = air.frames;
    air.run(60000);
    CHECK(air.frames == quiet && radio_a.name_counters().unanswered == DirectConversationRadio::kNameAttempts);
    // Texts are untouched.
    const Packet hello{'h', 'e', 'l', 'l', 'o'};
    DirectReceivedText in{};
    DirectConfigurationDelivery phase{};
    CHECK(radio_a.send(slot_a, gen_a, 7, hello.data(), hello.size()) == DirectResult::ok);
    air.run(3000);
    CHECK(radio_a.delivery(slot_a, gen_a, 7, phase) == DirectResult::ok &&
          phase == DirectConfigurationDelivery::delivered);
    CHECK(radio_b->received(slot_b, gen_b, 0, in) == DirectResult::ok && in.size == hello.size());
    CHECK(!held_name(*radio_b, slot_b, *binding_b));

    f5_test::active_case = "D-287: a name set later goes on the live session; A keeps it, A's phone reads it";
    CHECK(own(*radio_b, "Bob"));
    air.run(3000);
    CHECK(radio_b->name_counters().sent == 1 && radio_a.name_counters().received == 1);
    CHECK(held_name(radio_a, slot_a, *binding_a) == std::optional<std::string>{"Bob"});
    CHECK(phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::ready) ==
          std::optional<std::string>{"Bob"});
    // Only for exactly this chat: another slot or binding has none.
    auto other = *binding_a;
    other.peer[0] ^= 1;
    CHECK(!held_name(radio_a, slot_a, other) && !held_name(radio_a, (slot_a + 1) % Owner::kConversations, *binding_a));
    CHECK(generation(owner_a, *binding_a) == gen_a);

    f5_test::active_case = "D-287: B restarts; on the new keys each board sends its name; both phones read them";
    radio_b->close();
    phone_b.reset();
    owner_b.reset();
    radio_b = std::make_unique<DirectConversationRadio>(port_b, queue_b, random_b);
    owner_b = std::make_unique<Owner>(catalog_b, pairing_b, *radio_b);
    radio_b->bind(*owner_b);
    pairing_b.bind(*radio_b);
    phone_b = std::make_unique<ConfigurationDirectOwner>(board_b.authority, *owner_b, link, radio_b.get());
    CHECK(own(*radio_b, "Bob"));  // the board sets it again at start
    Air air2{radio_a, *radio_b, queue_a, queue_b, a, b};
    CHECK(owner_b->load() && !owner_b->traffic_grant(*binding_b));
    for (std::uint64_t spent = 0; spent < 150000 && !(generation(owner_a, *binding_a) > gen_a &&
                                                      generation(*owner_b, *binding_b)); spent += 100)
        air2.tick(100);
    CHECK(air2.until_ready(owner_a, *binding_a, *owner_b, *binding_b, 1000));
    air2.run(5000);
    const auto gen_a2 = generation(owner_a, *binding_a), gen_b2 = generation(*owner_b, *binding_b);
    CHECK(gen_a2 > gen_a && gen_b2 > gen_b);
    CHECK(held_name(*radio_b, slot_b, *binding_b) == std::optional<std::string>{"Ana"});
    CHECK(held_name(radio_a, slot_a, *binding_a) == std::optional<std::string>{"Bob"});
    CHECK(phone_read_name(*phone_b, board_b, slot_b, DirectConfigurationState::ready) ==
          std::optional<std::string>{"Ana"});
    CHECK(phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::ready) ==
          std::optional<std::string>{"Bob"});
    CHECK(radio_a.name_counters().sent == 1 && radio_b->name_counters().sent == 1);
    // Once each per lease: nothing more goes.
    const auto settled = air2.frames;
    air2.run(60000);
    CHECK(air2.frames == settled);

    f5_test::active_case = "D-287: a later name replaces the held one; the phone decides what it shows";
    CHECK(own(*radio_b, "Bobby"));
    air2.run(3000);
    CHECK(phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::ready) ==
          std::optional<std::string>{"Bobby"});

    // Review of the D-287 change: the ACK for the old name must not count for the new one.
    f5_test::active_case = "D-287: a name changed while the old one waits for its ACK still goes on this lease";
    CHECK(own(*radio_b, "Rob"));
    air2.tick(100);  // "Rob" reaches A; A's ACK goes on the next pass
    CHECK(held_name(radio_a, slot_a, *binding_a) == std::optional<std::string>{"Rob"});
    CHECK(own(*radio_b, "Robin"));
    air2.run(3000);
    CHECK(held_name(radio_a, slot_a, *binding_a) == std::optional<std::string>{"Robin"});
    CHECK(phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::ready) ==
          std::optional<std::string>{"Robin"});
    CHECK(own(*radio_b, "Robin"));  // the same name again: nothing goes
    const auto same = air2.frames;
    air2.run(10000);
    CHECK(air2.frames == same);
    // A name B can no longer use: B sends nothing; A keeps the last one.
    CHECK(!own(*radio_b, "Bo\xe2\x80\x8e""b") && !radio_b->has_own_name());  // a direction mark
    air2.run(10000);
    CHECK(air2.frames == same && held_name(radio_a, slot_a, *binding_a) == std::optional<std::string>{"Robin"});

    f5_test::active_case = "D-287: End forgets the held name";
    CHECK(owner_a.end(*binding_a) == DirectResult::ok);
    CHECK(!held_name(radio_a, slot_a, *binding_a));
    CHECK(phone_read_name(phone_a, board_a, slot_a, DirectConfigurationState::empty) == std::nullopt);
}

}  // namespace direct_text_test

int main(int argc, char** argv) {
    // I-288: the stop-after-each-pass runs are separate cases (each takes
    // about 40 s on the host): `cut-restart` and `cut-leave`.
    // I-321, I-322, I-323 (bench 2026-12-11): restart with a chat open, the
    // peer away, End. A case of its own (about 20 s on the host).
    // I-320, I-322 (bench 2026-12-11 PM): the peer silent, then restarted.
    // D-287: the chat name exchange inside the session, with an older peer.
    // I-335, I-350 (bench 2026-12-13): late ACKs and lost renewal frames.
    if (argc == 2 && (std::strcmp(argv[1], "late-ack") == 0 || std::strcmp(argv[1], "renewal-loss") == 0)) {
        direct_text_test::radio_bench_air(std::strcmp(argv[1], "renewal-loss") == 0);
        std::cout << "PASS 1 direct protected text groups (" << argv[1] << ")\n";
        return 0;
    }
    // D-296: the contact secret's halves, and Block sends nothing.
    if (argc == 2 && std::strcmp(argv[1], "silent-block") == 0) {
        direct_text_test::radio_contact_secret_and_silent_block();
        std::cout << "PASS 1 direct protected text groups (silent-block)\n";
        return 0;
    }
    // MeshTrail Repeater: two boards that hear only a repeater.
    if (argc == 2 && std::strcmp(argv[1], "repeater") == 0) {
        direct_text_test::radio_through_a_repeater();
        direct_text_test::no_repeater_no_difference();
        direct_text_test::renewals_through_a_repeater();
        direct_text_test::priorities_through_a_repeater();
        std::cout << "PASS 4 direct protected text groups (repeater)\n";
        return 0;
    }
    // I-191: the scope's verified record names another chat.
    if (argc == 2 && std::strcmp(argv[1], "scope-mismatch") == 0) {
        direct_text_test::radio_scope_names_another_chat();
        std::cout << "PASS 1 direct protected text groups (scope-mismatch)\n";
        return 0;
    }
    // I-511: back in reach with frames lost and texts waiting.
    if (argc == 2 && std::strcmp(argv[1], "back-in-reach") == 0) {
        direct_text_test::radio_back_in_reach();
        std::cout << "PASS 1 direct protected text groups (back-in-reach)\n";
        return 0;
    }
    // I-511: three boards sharing their radios after a range walk.
    if (argc == 2 && std::strcmp(argv[1], "three-boards") == 0) {
        direct_text_test::radio_three_boards_after_a_walk();
        std::cout << "PASS 1 direct protected text groups (three-boards)\n";
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "held-text-back") == 0) {
        direct_text_test::radio_held_text_after_a_while_away();
        std::cout << "PASS 1 direct protected text groups (held-text-back)\n";
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "paired-first") == 0) {
        direct_text_test::radio_paired_chat_goes_first();
        std::cout << "PASS 1 direct protected text groups (paired-first)\n";
        return 0;
    }
    // I-563: an urgent text goes before the texts the board holds.
    if (argc == 2 && std::strcmp(argv[1], "urgent-first") == 0) {
        direct_text_test::radio_urgent_text_first();
        direct_text_test::radio_urgent_text_and_restart();
        direct_text_test::radio_air_priorities();
        std::cout << "PASS 3 direct protected text groups (urgent-first)\n";
        return 0;
    }
    // I-538: End chat while someone shares location.
    if (argc == 2 && std::strcmp(argv[1], "ended-share") == 0) {
        direct_text_test::radio_ended_chat_keeps_sharing();
        std::cout << "PASS 1 direct protected text groups (ended-share)\n";
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "peer-name") == 0) {
        direct_text_test::radio_peer_name();
        std::cout << "PASS 1 direct protected text groups (peer-name)\n";
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "silent-peer") == 0) {
        direct_text_test::radio_silent_peer();
        std::cout << "PASS 1 direct protected text groups (silent-peer)\n";
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "restart-end") == 0) {
        direct_text_test::radio_restart_unreachable_and_end();
        std::cout << "PASS 1 direct protected text groups (restart-end)\n";
        return 0;
    }
    if (argc == 2 && (std::strcmp(argv[1], "cut-restart") == 0 || std::strcmp(argv[1], "cut-leave") == 0)) {
        direct_text_test::radio_renewal_cut_at_each_pass(std::strcmp(argv[1], "cut-restart") == 0);
        std::cout << "PASS 1 direct protected text groups (" << argv[1] << ")\n";
        return 0;
    }
    if (argc != 1) return 2;
    direct_text_test::native_scope_pairing_bounded();
    direct_text_test::native_scope_interrupted_commit();
    direct_text_test::native_scope_pairing(false);
    direct_text_test::native_scope_pairing(true);
    direct_text_test::exercise();
    direct_text_test::radio_conversation();
    std::cout << "PASS 7 direct protected text groups\n";
    return 0;
}
