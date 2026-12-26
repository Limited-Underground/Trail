// Real-crypto test of first board pairing over a simulated LoRa link
// (V1 F5, step R2a): two EnrollmentCandidateSession instances, each driven by
// a PairingSessionAdapter and a PairingCoordinator, exchange real frames.
// A simulated person approves each page on the board's phone when the board
// shows a key or the transcript (D-271: no button press). Fixture types follow enrollment_candidate_session_tests.cpp.
#include <algorithm>
#include <memory>
#include <string>

#include "product_enrollment_fixture.hpp"
#include "opentrail/enrollment_candidate_session.hpp"
#include "opentrail/pairing_session_adapter.hpp"
#include "opentrail/pairing_completion_archive.hpp"
#include "opentrail/pairing_recovery_route.hpp"
#include "../../firmware/targets/heltec_v4_bench/main/board_pairing_result.hpp"

using namespace product_enrollment_test;
using namespace opentrail::companion;
using opentrail::protocol::pairing::FrameBuffer;
using opentrail::protocol::pairing::Limits;
using opentrail::protocol::pairing::Outcome;
using opentrail::protocol::pairing::PairingCoordinator;

namespace pairing_adapter_test {
struct Authority final : DeviceNameAuthoritySource {
    DeviceNameAuthority value{DeviceNamePhase::connected, {1, 2, 3, 4, 5, 6, 7}, 100};
    DeviceNameAuthority current() noexcept override { return value; }
};
struct Device final : EnrollmentSessionDevicePort {
    Authority& authority;
    FingerprintReviewSample value{};
    FingerprintReviewFrame frame{};
    bool bound{};
    explicit Device(Authority& a) : authority(a) {}
    bool bind_context(const FingerprintReviewContext& c) override {
        if (bound) return false;
        value.context = c; bound = true; return true;
    }
    bool release_context(const FingerprintReviewContext& c) override {
        if (!bound || !(c == value.context)) return false;
        bound = false; return true;
    }
    // D-271: a new page starts unapproved; value.approved is the approver's
    // answer for the page with display_revision. With a real approver bound
    // (as the board's input owner binds it), the device tells it each page
    // once visible, a refused page fails the draw, and every sample carries
    // its answer for the page on screen; otherwise the simulated person sets it.
    EnrollmentReviewApprover* approver{};
    FingerprintReviewSample sample() override {
        value.now_ms = authority.value.now_ms;
        if (approver) value.approved = approver->approved(value.display_revision, value.now_ms);
        return value;
    }
    bool show(const FingerprintReviewFrame& f) override {
        frame = f; value.display_revision = f.revision; value.approved = false;
        return !approver || approver->shown(f);
    }
};
struct CompletionStorage final : persistence::PersistentStorage {
    Storage inner;
    std::function<void(Domain, std::size_t, std::size_t, persistence::StorageByteView)> before_write =
        [](Domain, std::size_t, std::size_t, persistence::StorageByteView) {};
    persistence::StorageReadResult read_slot(Domain domain, std::size_t slot,
        persistence::MutableStorageByteView output) override {
        return inner.read_slot(domain, slot, output);
    }
    Error erase_slot(Domain domain, std::size_t slot) override {
        return inner.erase_slot(domain, slot);
    }
    Error write_slot(Domain domain, std::size_t slot, std::size_t offset,
        persistence::StorageByteView input) override {
        before_write(domain, slot, offset, input);
        return inner.write_slot(domain, slot, offset, input);
    }
    Error sync_slot(Domain domain, std::size_t slot) override {
        return inner.sync_slot(domain, slot);
    }
};
struct Archive final : PairingCompletionArchive {
    std::array<CallbackStorage, 5> generations{};
    persistence::PersistentStorage* archive_storage(std::uint64_t generation) override {
        return generation != 0 && generation < generations.size() ? &generations[generation] : nullptr;
    }
    std::uint64_t archive_capacity() const override { return generations.size() - 1; }
};
// Pairing stores supplied by the caller instead of the board's own (for
// example one direct conversation's scope on the target storage).
struct SessionStores {
    persistence::PersistentStorage *journal{}, *binding{}, *boot{}, *completion{};
    EvaluationGenerationBackend* backend{};
    PairingCompletionArchive* archive{};
    std::uint64_t capacity{};
};
struct Board {
    CallbackStorage identity, journal, binding, boot;
    CompletionStorage completion;
    Backend backend;
    Archive archive;
    security::test_support::FakeSecureRandomSource random;
    Authority authority;
    Device device{authority};
    SelectedEnrollmentRequestOwner request;
    std::optional<EnrollmentCandidateSession> session;
    std::optional<PairingSessionAdapter> adapter;
    InvitationRole role;
    const SessionStores* stores{};
    std::uint64_t clock_base_ms{}, signed_deadline_ms{};
    std::uint32_t session_code{123456};
    // simulated person: one approval per prompt
    bool approving{};
    unsigned approvals{};
    std::uint64_t confirm_after_ms{};
    PairingSessionAdapter::Prompt last_prompt{PairingSessionAdapter::Prompt::none};
    // With a real approver: what this board's phone does on each tick, if anything.
    std::function<void(std::uint64_t)> phone_tap;
    // A board-side filter on received frames (D-271 people-nearby starts): false drops it.
    std::function<bool(const std::uint8_t*, std::size_t)> frame_filter;
    // What the air does to a frame on its way to this board (a forger's copy).
    std::function<void(std::uint8_t*, std::size_t)> frame_rewrite;

    void refill(unsigned seed) {
        std::array<std::uint8_t, 512> bytes{};
        for (unsigned i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::uint8_t>(seed + i);
        CHECK(random.load_bytes(bytes.data(), bytes.size()));
        random.set_state(security::EntropyState::ready);
    }
    void construct() {
        if (stores) {
            session.emplace(request, authority, device, random, identity, *stores->journal, *stores->binding,
                            *stores->backend, stores->capacity, 41, stores->boot, nullptr, stores->completion,
                            stores->archive);
            return;
        }
        session.emplace(request, authority, device, random, identity, journal, binding, backend, 4, 41, &boot, nullptr, &completion, &archive);
    }
    void reconstruct(unsigned seed) {
        adapter.reset();
        // Recreate all volatile owners as after a process/power restart. A
        // prior storage fault may remain the close result after keys and the
        // display lease have nevertheless been released.
        (void)session->close();
        CHECK(session->secrets_cleared() && !device.bound);
        session.reset();
        ++authority.value.context.runtime;
        refill(seed);
        approving = false;
        device.value.approved = false;
        last_prompt = PairingSessionAdapter::Prompt::none;
        construct();
    }

    Board(InvitationRole r, unsigned seed, std::uint64_t now, bool direct = false,
          const SessionStores* supplied = nullptr, std::uint32_t code_proof = 0) : role(r), stores(supplied) {
        authority.value.now_ms = now;
        clock_base_ms = now;
        authority.value.context.device = seed;
        refill(seed);
        // D-085: the phone's role and code arrive with the request.
        const auto phone_role = r == InvitationRole::initiator ? CompanionEnrollmentRole::initiator
                                                               : CompanionEnrollmentRole::responder;
        // I-539: a code to prove (0: the older flow, with the shared test code).
        CHECK(request.admit(authority.value, 8, 9, 10, phone_role, code_proof ? code_proof : 123456) ==
              SelectedEnrollmentRequestResult::admitted);
        construct();
        CHECK(session->set_invitation_window(kBoardPairingInvitationWindowMs));
        if (code_proof) CHECK(session->require_code_proof());
        const auto code = session_code = request.request().pairing_code;
        CHECK(direct ? session->start_direct_pairing(role, code) : session->start(role, code));
        adapter.emplace(*session);
    }
    void open_request(unsigned seed) {
        reconstruct(seed);
        clock_base_ms = authority.value.now_ms + 1000;
        authority.value.now_ms = clock_base_ms;
        authority.value.phase = DeviceNamePhase::connected;
        ++authority.value.context.transport_generation;
        ++authority.value.context.session_nonce;
        const auto phone_role = role == InvitationRole::initiator ? CompanionEnrollmentRole::initiator :
                                                                  CompanionEnrollmentRole::responder;
        CHECK(request.admit(authority.value, 8, 19, 20, phone_role, 123456) ==
              SelectedEnrollmentRequestResult::admitted);
    }
    void recover(unsigned seed) {
        open_request(seed);
        CHECK(session->start_pairing_recovery(role, 123456));
        adapter.emplace(*session);
    }
    void restart_pairing(unsigned seed) {
        open_request(seed);
        CHECK(session->set_invitation_window(kBoardPairingInvitationWindowMs));
        CHECK(session->start_pairing(role, 123456));
        adapter.emplace(*session);
    }
    // Approve the page whenever the board asks the person to look and approve.
    // A page drawn again for the same prompt is approved again, counted once.
    void person(std::uint64_t now) {
        if (device.approver) {  // the board's approver answers, not a person
            if (phone_tap) phone_tap(authority.value.now_ms);
            return;
        }
        const auto p = adapter->prompt();
        if (p != last_prompt) { last_prompt = p; approving = false; device.value.approved = false; return; }
        if (p == PairingSessionAdapter::Prompt::none) return;
        if (p == PairingSessionAdapter::Prompt::transcript && now < confirm_after_ms) return;
        if (!approving) { approving = true; ++approvals; }
        device.value.approved = true;
    }
};

enum class TailFault {
    none, save_failure, withdrawal, final_loss, committed_loss, before_prepared,
    save_failure_a, withdrawal_a, final_loss_a, committed_loss_a,
    partial_save, partial_save_a, write_after_save, write_after_save_a,
};

struct Result {
    Outcome a{}, b{};
    opentrail::protocol::pairing::FailReason reason_a{}, reason_b{};
    std::size_t step_a{}, step_b{};
    unsigned frames_a{}, frames_b{}, approvals_a{}, approvals_b{};
    unsigned prepared_a{}, prepared_b{}, committed_a{}, committed_b{};
    bool ready_a{}, ready_b{}, fault_fired{};
    std::array<std::array<unsigned, 16>, 2> launch_checks{};
    PairingCompletionSnapshot completion_a{}, completion_b{};
};

struct QueuedFrame {
    FrameBuffer bytes{};
    std::size_t size{};
    std::uint64_t deliver_at{};
    bool dropped{};
};

template<class StoragePort>
auto persistent_bytes(const StoragePort& storage) {
    std::array<std::array<std::uint8_t, persistence::kPersistentSlotBytes>,
               persistence::kStorageDomainCount * persistence::kPersistentSlotCount> out{};
    for (std::size_t d = 0; d < persistence::kStorageDomainCount; ++d) {
        for (std::size_t slot = 0; slot < persistence::kPersistentSlotCount; ++slot) {
            out[d * persistence::kPersistentSlotCount + slot] =
                storage.inner.memory.slot_bytes(static_cast<Domain>(d), slot);
        }
    }
    return out;
}

Result drive(Board& a, Board& b, int drop_a = -1, int drop_b = -1,
             std::uint32_t code_b = 123456, TailFault fault = TailFault::none,
             Limits limits = {}, bool check_launch = false,
             const std::function<void(std::uint64_t)>& observe = {},
             const std::function<void(bool board_a, bool after, std::size_t step)>& around = {}) {
    if (!limits.recovery_completion) limits.peer_confirmed_completion = true;
    // I-539: with a code proof the coordinators only get random attempt numbers.
    PairingCoordinator<PairingSessionAdapter> ca(*a.adapter, true, limits.code_proof ? 0x5a1234 : 123456, limits);
    PairingCoordinator<PairingSessionAdapter> cb(*b.adapter, false, limits.code_proof ? 0x3c4321 : code_b, limits);
    CHECK(ca.begin(0));
    CHECK(cb.begin(0));
    Result r;
    int sent_a = 0, sent_b = 0;
    bool observed_paired_a = false, observed_paired_b = false;

    std::array<QueuedFrame, 2> queued{};
    const auto accept = [&](bool from_a, const FrameBuffer& frame, std::size_t size, std::uint64_t now) {
        auto& count = from_a ? sent_a : sent_b;
        namespace pairing = opentrail::protocol::pairing;
        const auto type = static_cast<pairing::FrameType>(frame[2] & 0x0f);
        if (limits.code_proof) {
            pairing::Frame parsed{};
            std::uint32_t tag = 0;
            CHECK(pairing::decode_any(frame.data(), size, tag, parsed, pairing::kCodeProofVersion) ==
                  pairing::DecodeResult::ok);
            CHECK(pairing::decode(frame.data(), size, 123456, parsed, pairing::kDirectCompletionVersion) ==
                  pairing::DecodeResult::bad_version);
            // The code is nowhere in the frame, as a number or as digits.
            const std::uint32_t code = (from_a ? a : b).session_code;
            const std::array<std::uint8_t, 3> number{static_cast<std::uint8_t>(code), static_cast<std::uint8_t>(code >> 8),
                                                     static_cast<std::uint8_t>(code >> 16)};
            const auto digits = std::to_string(code);
            const auto end = frame.begin() + static_cast<std::ptrdiff_t>(size);
            // A small number is found in any frame, and the digits 123456 in
            // the fixture's counting "random" bytes.
            if (code > 99999 && code != 123456) {
                CHECK(std::search(frame.begin(), end, number.begin(), number.end()) == end);
                CHECK(std::search(frame.begin(), end, digits.begin(), digits.end()) == end);
            }
        } else if (limits.direct_completion) {
            pairing::Frame parsed{};
            CHECK(pairing::decode(frame.data(), size, 123456, parsed, pairing::kDirectCompletionVersion) ==
                  pairing::DecodeResult::ok);
            CHECK(pairing::decode(frame.data(), size, 123456, parsed, pairing::kCompletionVersion) ==
                  pairing::DecodeResult::bad_version);
        }
        if (type == opentrail::protocol::pairing::FrameType::clock_mark) {
            EvaluationEnrollmentClockMark mark{};
            pairing_codec::get(frame.data() + opentrail::protocol::pairing::kHeaderBytes, mark);
            auto& board = from_a ? a : b;
            board.signed_deadline_ms = mark.now_ms + board.session->invitation_window_ms();
        }
        if (type == opentrail::protocol::pairing::FrameType::prepared) ++(from_a ? r.prepared_a : r.prepared_b);
        if (type == opentrail::protocol::pairing::FrameType::committed) ++(from_a ? r.committed_a : r.committed_b);
        bool dropped = count++ == (from_a ? drop_a : drop_b);
        const bool target_a = fault == TailFault::save_failure_a || fault == TailFault::withdrawal_a ||
                              fault == TailFault::final_loss_a || fault == TailFault::committed_loss_a ||
                              fault == TailFault::partial_save_a || fault == TailFault::write_after_save_a;
        const bool committed_loss = fault == TailFault::committed_loss || fault == TailFault::committed_loss_a;
        const auto selected_type = fault == TailFault::before_prepared ?
            opentrail::protocol::pairing::FrameType::control : committed_loss ?
            opentrail::protocol::pairing::FrameType::committed : opentrail::protocol::pairing::FrameType::prepared;
        const bool tail_frame = from_a == target_a && type == selected_type;
        if (tail_frame && fault != TailFault::none) {
            const bool lose_prepared = fault == TailFault::final_loss || fault == TailFault::final_loss_a;
            if (lose_prepared || committed_loss) dropped = true;
            if (!r.fault_fired) {
                r.fault_fired = true;
                auto& target = target_a ? a : b;
                if (fault == TailFault::save_failure || fault == TailFault::save_failure_a)
                    target.backend.at(0, EvaluationNamespace::membership).arm(Fault::write_before);
                if (fault == TailFault::partial_save || fault == TailFault::partial_save_a)
                    target.backend.at(0, EvaluationNamespace::membership).arm(Fault::partial_write);
                if (fault == TailFault::write_after_save || fault == TailFault::write_after_save_a)
                    target.backend.at(0, EvaluationNamespace::membership).arm(Fault::write_after);
                if (fault == TailFault::withdrawal || fault == TailFault::withdrawal_a ||
                    fault == TailFault::before_prepared) CHECK(target.request.cancel_exact(target.request.request()));
            }
        }
        if (fault == TailFault::none) {
            auto& target = from_a ? b : a;
            auto heard = frame;
            if (target.frame_rewrite) target.frame_rewrite(heard.data(), size);
            if (!dropped && (!target.frame_filter || target.frame_filter(heard.data(), size)))
                (from_a ? cb : ca).on_receive(heard.data(), size);
            return;
        }
        // Queue acceptance and delivery are distinct. The board may try its
        // durable commit or observe withdrawal while the accepted bytes wait.
        queued[from_a ? 0 : 1] = {frame, size, now + 100, dropped};
    };
    for (std::uint64_t t = 0; t <= limits.attempt_limit_ms + 5000; t += 50) {  // D-110: 300 s
        a.authority.value.now_ms = a.clock_base_ms + t;
        b.authority.value.now_ms = b.clock_base_ms + t;
        a.person(t);
        b.person(t);
        if (observe) observe(t);
        for (std::size_t side = 0; side < queued.size(); ++side) {
            auto& pending = queued[side];
            if (pending.size && t >= pending.deliver_at) {
                if (!pending.dropped) (side == 0 ? cb : ca).on_receive(pending.bytes.data(), pending.size);
                pending = {};
            }
        }
        FrameBuffer buf{};
        std::size_t n = 0;
        if (around) around(true, false, ca.step());
        const bool sent_by_a = ca.service(t, buf, n) && n;
        if (around) around(true, true, ca.step());
        if (sent_by_a) {
            const bool accepted = queued[0].size == 0;
            ca.sent(accepted, t);
            if (accepted && check_launch) {
                // The same fresh test clock reaches the actual coordinator and
                // real session adapter immediately before simulated RF delivery.
                CHECK(ca.queued_launch_allowed(t));
                ++r.launch_checks[0][static_cast<unsigned>(buf[2] & 0x0f)];
            }
            if (accepted) accept(true, buf, n, t);
        }
        if (around) around(false, false, cb.step());
        const bool sent_by_b = cb.service(t, buf, n) && n;
        if (around) around(false, true, cb.step());
        if (sent_by_b) {
            const bool accepted = queued[1].size == 0;
            cb.sent(accepted, t);
            if (accepted && check_launch) {
                // The same fresh test clock reaches the actual coordinator and
                // real session adapter immediately before simulated RF delivery.
                CHECK(cb.queued_launch_allowed(t));
                ++r.launch_checks[1][static_cast<unsigned>(buf[2] & 0x0f)];
            }
            if (accepted) accept(false, buf, n, t);
        }
        // Capture the real success predicate at publication time. Waiting for
        // the peer to expire could otherwise hide an earlier one-sided success
        // when the already committed board's live traffic session later expires.
        if (!limits.recovery_completion && !observed_paired_a && ca.outcome() == Outcome::paired) {
            r.ready_a = a.session->ready();
            observed_paired_a = true;
            if (r.ready_a) CHECK(!a.request.pending());
        }
        if (!limits.recovery_completion && !observed_paired_b && cb.outcome() == Outcome::paired) {
            r.ready_b = b.session->ready();
            observed_paired_b = true;
            if (r.ready_b) CHECK(!b.request.pending());
        }
        if (ca.outcome() != Outcome::running && cb.outcome() != Outcome::running) break;
    }
    r.a = ca.outcome(); r.b = cb.outcome();
    r.reason_a = ca.reason(); r.reason_b = cb.reason();
    r.step_a = ca.step(); r.step_b = cb.step();
    r.completion_a = a.session->pairing_completion();
    r.completion_b = b.session->pairing_completion();
    r.frames_a = static_cast<unsigned>(sent_a); r.frames_b = static_cast<unsigned>(sent_b);
    r.approvals_a = a.approvals; r.approvals_b = b.approvals;

    return r;
}
Result run(int drop_a = -1, int drop_b = -1, std::uint32_t code_b = 123456,
           TailFault fault = TailFault::none,
           std::uint64_t confirm_a_after = 0, std::uint64_t confirm_b_after = 0) {
    Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
    a.confirm_after_ms = confirm_a_after;
    b.confirm_after_ms = confirm_b_after;
    return drive(a, b, drop_a, drop_b, code_b, fault);
}
bool active_membership(Board& board);

unsigned test_direct_pairing_consent() {
    using Evidence = EnrollmentCandidateSession::DirectPairingEvidence;
    enum class ResponderChoice { consent, no_action, cancel };
    unsigned groups = 0;
    for (const auto choice : {ResponderChoice::consent, ResponderChoice::no_action, ResponderChoice::cancel}) {
        Board a(InvitationRole::initiator, 1, 100, true), b(InvitationRole::responder, 81, 50100, true);
        Limits limits{};
        limits.direct_completion = true;
        std::optional<Evidence> proof_a, proof_b;
        std::uint64_t first_vote_at = 0;
        bool responder_acted = false;
        const auto result = drive(a, b, -1, -1, 123456, TailFault::none, limits, false, [&](auto now) {
            if (!proof_a) {
                const auto reviewed_a = a.session->direct_reviewed();
                const auto reviewed_b = b.session->direct_reviewed();
                if (!reviewed_a || !reviewed_b) return;
                CHECK(reviewed_a->scope == reviewed_b->scope && reviewed_a->peer != reviewed_b->peer);
                CHECK(invitation_detail::nonzero(reviewed_a->scope));
                CHECK(invitation_detail::nonzero(reviewed_a->peer));
                CHECK(invitation_detail::nonzero(reviewed_b->peer));
                CHECK(a.session->pairing_completion().phase == PairingCompletionPhase::confirmed);
                CHECK(b.session->pairing_completion().phase == PairingCompletionPhase::confirmed);
                CHECK(!a.session->direct_vote_committed() && !b.session->direct_vote_committed());
                PairingCompletionReceipt receipt{};
                CHECK(!a.session->export_pairing_receipt(PairingCompletionKind::prepared, receipt));
                CHECK(!b.session->export_pairing_receipt(PairingCompletionKind::prepared, receipt));
                CHECK(!a.session->commit_direct_vote(*reviewed_b));
                auto wrong_scope = *reviewed_a;
                ++wrong_scope.scope[0];
                CHECK(!a.session->commit_direct_vote(wrong_scope));
                CHECK(a.session->commit_direct_vote(*reviewed_a));
                CHECK(a.session->direct_vote_committed());
                CHECK(a.session->export_pairing_receipt(PairingCompletionKind::prepared, receipt));
                CHECK(!b.session->receive_pairing_receipt(receipt));
                CHECK(!b.session->direct_vote_committed());
                CHECK(b.session->pairing_completion().phase == PairingCompletionPhase::confirmed);
                proof_a = reviewed_a;
                proof_b = reviewed_b;
                first_vote_at = now;
                return;
            }
            if (choice == ResponderChoice::no_action || responder_acted || now < first_vote_at + 3000) return;
            CHECK(!a.session->direct_peer_committed(*proof_a));
            CHECK(!b.session->direct_peer_committed(*proof_b));
            CHECK(b.session->pairing_completion().phase == PairingCompletionPhase::confirmed);
            if (choice == ResponderChoice::cancel) {
                CHECK(!b.session->cancel());
                // Exercise an authenticated terminal peer refusal using the
                // simulated responder's real retained identity key.
                PairingCompletionReceipt receipt{};
                CHECK(a.session->export_pairing_receipt(PairingCompletionKind::prepared, receipt));
                receipt[1] = static_cast<std::uint8_t>(PairingCompletionKind::aborted);
                receipt[2] = static_cast<std::uint8_t>(b.role);
                const auto message = pairing_receipt_signing_bytes(receipt);
                EnrollmentIdentityStore responder(b.identity, b.random);
                CHECK(responder.load_existing() == EnrollmentIdentityStore::LoadResult::ready);
                std::array<std::uint8_t, 64> signature{};
                CHECK(responder.sign(message.data(), message.size(), signature));
                std::copy(signature.begin(), signature.end(), receipt.begin() + 36);
                CHECK(a.session->receive_pairing_receipt(receipt));
                CHECK(!a.session->direct_vote_committed());
                CHECK(!a.session->export_pairing_receipt(PairingCompletionKind::prepared, receipt));
            } else {
                CHECK(b.session->commit_direct_vote(*proof_b));
            }
            responder_acted = true;
        });
        CHECK(proof_a && proof_b);
        CHECK(result.prepared_a > 0);
        if (choice != ResponderChoice::consent) {
            CHECK(responder_acted == (choice == ResponderChoice::cancel));
            CHECK(result.a == Outcome::failed && result.b == Outcome::failed);
            CHECK(result.prepared_b == 0 && result.committed_a == 0 && result.committed_b == 0);
            CHECK(!a.session->direct_peer_committed(*proof_a));
            CHECK(!b.session->direct_peer_committed(*proof_b));
            CHECK(!active_membership(a) && !active_membership(b));
            const auto completion = persistent_bytes(b.completion);
            if (b.authority.value.now_ms < b.signed_deadline_ms) b.authority.value.now_ms = b.signed_deadline_ms;
            CHECK(!b.session->commit_direct_vote(*proof_b));
            CHECK(persistent_bytes(b.completion) == completion);
            b.open_request(211);
            CHECK(!b.session->start_direct_pairing(b.role, 123456, *proof_b));
            CHECK(persistent_bytes(b.completion) == completion);
            if (choice == ResponderChoice::cancel) {
                CHECK(result.completion_a.phase == PairingCompletionPhase::aborted);
                const auto terminal = persistent_bytes(a.completion);
                a.open_request(171);
                CHECK(!a.session->start_direct_pairing(a.role, 123456, *proof_a));
                CHECK(persistent_bytes(a.completion) == terminal);
            }
            ++groups;
            continue;
        }
        CHECK(responder_acted && result.prepared_b > 0);
        CHECK(result.a == Outcome::paired && result.b == Outcome::paired);
        CHECK(!result.ready_a && !result.ready_b);
        CHECK(a.session->direct_peer_committed(*proof_a));
        CHECK(b.session->direct_peer_committed(*proof_b));
        ++groups;

        // Stored consent still requires a new exact, nonce-bound peer proof.
        auto wrong_scope = *proof_a;
        ++wrong_scope.scope[0];
        const auto completion = persistent_bytes(a.completion);
        a.open_request(151);
        CHECK(!a.session->start_direct_pairing(a.role, 123456, wrong_scope));
        CHECK(persistent_bytes(a.completion) == completion);
        a.open_request(171);
        b.open_request(211);
        CHECK(a.session->start_direct_pairing(a.role, 123456, *proof_a));
        CHECK(b.session->start_direct_pairing(b.role, 123456, *proof_b));
        CHECK(!a.session->direct_reviewed() && !b.session->direct_reviewed());
        CHECK(!a.session->direct_vote_committed() && !b.session->direct_vote_committed());
        CHECK(!a.session->commit_direct_vote(*proof_a));
        CHECK(!a.session->direct_peer_committed(*proof_a));
        a.adapter.emplace(*a.session);
        b.adapter.emplace(*b.session);
        limits.recovery_completion = true;
        const auto recovered = drive(a, b, -1, -1, 123456, TailFault::none, limits);
        CHECK(recovered.a == Outcome::paired && recovered.b == Outcome::paired);
        CHECK(recovered.prepared_a == 0 && recovered.prepared_b == 0);
        CHECK(a.session->direct_peer_committed(*proof_a));
        CHECK(b.session->direct_peer_committed(*proof_b));
        CHECK(!a.session->ready() && !b.session->ready());
        CHECK(persistent_bytes(a.completion) == completion);
        ++groups;
    }
    return groups;
}

// I-414 (bench 2026-12-17, step 17): a Decline on a chat by code was never
// sent back; the asking board waited for the other vote until its code ran
// out (3½ minutes). The declining board now sends its signed abort vote, for
// this pairing's transaction, in place of its prepared vote; the other board
// ends at once (peer_declined), whether or not it already voted. An abort
// that is not signed for this pairing (forged, or replayed from an earlier
// one) is ignored and changes nothing.
unsigned test_direct_decline() {
    using Evidence = EnrollmentCandidateSession::DirectPairingEvidence;
    using opentrail::protocol::pairing::FailReason;
    enum class Case { after_vote, before_vote, forged, replayed };
    unsigned groups = 0;
    PairingCompletionReceipt earlier_abort{};
    bool have_earlier = false;
    for (const auto c : {Case::after_vote, Case::before_vote, Case::forged, Case::replayed}) {
        // The replayed case is another pairing (its own transaction).
        const unsigned seed = c == Case::replayed ? 2 : 1;
        Board a(InvitationRole::initiator, seed, 100, true), b(InvitationRole::responder, 80 + seed, 50100, true);
        Limits limits{};
        limits.direct_completion = true;
        if (c == Case::forged) limits.attempt_limit_ms = 45000;  // A waits out its (shortened) window
        std::optional<Evidence> proof_a, proof_b;
        std::uint64_t reviewed_at = 0, declined_at = 0, told_at = 0;
        bool b_acted = false;
        unsigned aborts_heard = 0;
        a.frame_filter = [&](const std::uint8_t* frame, std::size_t size) {
            if ((frame[2] & 0x0f) == static_cast<std::uint8_t>(opentrail::protocol::pairing::FrameType::prepared) &&
                size == opentrail::protocol::pairing::kHeaderBytes + 100 &&
                frame[opentrail::protocol::pairing::kHeaderBytes + 1] ==
                    static_cast<std::uint8_t>(PairingCompletionKind::aborted)) {
                ++aborts_heard;
                if (c == Case::after_vote && !have_earlier) {
                    std::copy(frame + opentrail::protocol::pairing::kHeaderBytes,
                              frame + opentrail::protocol::pairing::kHeaderBytes + 100, earlier_abort.begin());
                    have_earlier = true;
                }
            }
            return true;
        };
        if (c == Case::forged) {
            // Every abort A hears has one signature byte changed on the way.
            a.frame_rewrite = [&](std::uint8_t* frame, std::size_t size) {
                if ((frame[2] & 0x0f) == static_cast<std::uint8_t>(opentrail::protocol::pairing::FrameType::prepared) &&
                    size == opentrail::protocol::pairing::kHeaderBytes + 100 &&
                    frame[opentrail::protocol::pairing::kHeaderBytes + 1] ==
                        static_cast<std::uint8_t>(PairingCompletionKind::aborted))
                    frame[opentrail::protocol::pairing::kHeaderBytes + 40] ^= 0x01;
            };
        }
        const auto result = drive(a, b, -1, -1, 123456, TailFault::none, limits, false, [&](auto now) {
            if (!proof_a) {
                const auto reviewed_a = a.session->direct_reviewed();
                const auto reviewed_b = b.session->direct_reviewed();
                if (!reviewed_a || !reviewed_b) return;
                proof_a = reviewed_a;
                proof_b = reviewed_b;
                reviewed_at = now;
                if (c == Case::replayed) {
                    // An abort signed for the earlier pairing: ignored, and A goes on.
                    CHECK(have_earlier && !a.session->receive_peer_decline(earlier_abort));
                    CHECK(a.session->direct_reviewed() && !a.session->direct_peer_declined());
                }
                if (c != Case::before_vote) CHECK(a.session->commit_direct_vote(*proof_a));
                if (c == Case::replayed) CHECK(b.session->commit_direct_vote(*proof_b));
                return;
            }
            if (b_acted && !told_at && a.session->direct_peer_declined()) told_at = now;
            if (c == Case::replayed || b_acted || now < reviewed_at + 3000) return;
            // B's person declines: never a second vote after it.
            CHECK(!b.session->decline_direct_vote(*proof_a));  // not the pair B reviewed
            CHECK(b.session->decline_direct_vote(*proof_b) && b.session->direct_declined());
            CHECK(!b.session->commit_direct_vote(*proof_b));
            declined_at = now;
            b_acted = true;
        });
        CHECK(proof_a && proof_b);
        if (c == Case::replayed) {
            CHECK(result.a == Outcome::paired && result.b == Outcome::paired);
            ++groups;
            continue;
        }
        CHECK(b_acted && declined_at != 0);
        CHECK(result.b == Outcome::failed && result.reason_b == FailReason::declined);
        CHECK(result.completion_b.phase == PairingCompletionPhase::aborted && result.prepared_b > 0);
        CHECK(aborts_heard > 0 && result.committed_a == 0 && result.committed_b == 0);
        CHECK(!active_membership(a) && !active_membership(b));
        if (c == Case::forged) {
            // A never took the changed vote: it waited out its window.
            CHECK(result.a == Outcome::failed && result.reason_a != FailReason::peer_declined);
            CHECK(!a.session->direct_peer_declined());
        } else {
            CHECK(result.a == Outcome::failed && result.reason_a == FailReason::peer_declined);
            CHECK(a.session->direct_peer_declined() && result.completion_a.phase == PairingCompletionPhase::aborted);
            // Told within seconds, not at the end of the code's window.
            CHECK(told_at != 0 && told_at - declined_at < 10000);
            std::fprintf(stderr, "I-414 %s: the asking board was told %llu ms after the Decline\n",
                         c == Case::after_vote ? "after its vote" : "before its vote",
                         static_cast<unsigned long long>(told_at - declined_at));
        }
        ++groups;
    }
    return groups;
}

// I-539: a chat by code. Nothing is offered for review before the other board
// proved the same code over this handshake; one attempt tests one code.
unsigned test_code_proof() {
    namespace pairing = opentrail::protocol::pairing;
    using pairing::FailReason;
    unsigned groups = 0;
    const auto proof_frame = [](const std::uint8_t* frame) {
        return (frame[2] & 0x0f) == static_cast<std::uint8_t>(pairing::FrameType::code_proof);
    };
    struct Seen {
        Result result{};
        bool reviewed_a{}, reviewed_b{}, voted{};
        std::uint64_t ended_a{};
    };
    // Both phones accept as soon as their board says the code is proven.
    const auto attempt = [&](Board& a, Board& b, int drop_a = -1, int drop_b = -1, std::uint64_t window = 60000) {
        Limits limits{};
        limits.direct_completion = limits.code_proof = limits.one_step_per_service = true;
        limits.attempt_limit_ms = window;
        Seen seen;
        bool vote_a = false, vote_b = false;
        seen.result = drive(a, b, drop_a, drop_b, 123456, TailFault::none, limits, false, [&](std::uint64_t now) {
            if (a.session->wrong_code() && !seen.ended_a) seen.ended_a = now;
            if (!vote_a) if (const auto r = a.session->direct_reviewed()) {
                CHECK(a.session->code_proven());
                seen.reviewed_a = vote_a = a.session->commit_direct_vote(*r);
                CHECK(vote_a);
            }
            if (!vote_b) if (const auto r = b.session->direct_reviewed()) {
                CHECK(b.session->code_proven());
                seen.reviewed_b = vote_b = b.session->commit_direct_vote(*r);
                CHECK(vote_b);
            }
        });
        return seen;
    };
    const auto board_a = [](std::uint32_t code) { return std::make_unique<Board>(InvitationRole::initiator, 1, 100, true, nullptr, code); };
    const auto board_b = [](std::uint32_t code) { return std::make_unique<Board>(InvitationRole::responder, 81, 50100, true, nullptr, code); };
    const auto paired = [](const Seen& s) {
        return s.result.a == Outcome::paired && s.result.b == Outcome::paired && s.reviewed_a && s.reviewed_b;
    };
    unsigned frames_a = 0, frames_b = 0;
    for (const std::uint32_t code : {482913U, 1U, 999999U}) {
        const auto a = board_a(code), b = board_b(code);
        const auto seen = attempt(*a, *b);
        CHECK(paired(seen) && !a->session->code_guess_spent() && !b->session->code_guess_spent());
        frames_a = seen.result.frames_a;
        frames_b = seen.result.frames_b;
        ++groups;
    }
    // Any single lost frame is repeated.
    for (unsigned lost = 0; lost < frames_a + frames_b; ++lost) {
        const auto a = board_a(482913), b = board_b(482913);
        CHECK(paired(attempt(*a, *b, lost < frames_a ? static_cast<int>(lost) : -1,
                             lost < frames_a ? -1 : static_cast<int>(lost - frames_a))));
    }
    ++groups;
    const auto refused = [](Board& a, Board& b, const Seen& s) {
        CHECK(s.result.a == Outcome::failed && s.result.b == Outcome::failed);
        CHECK(!s.reviewed_a && !s.reviewed_b && !a.session->direct_reviewed() && !b.session->direct_reviewed());
        CHECK(s.result.completion_a.phase == PairingCompletionPhase::none &&
              s.result.completion_b.phase == PairingCompletionPhase::none);
        CHECK(s.result.prepared_a + s.result.prepared_b == 0 && !active_membership(a) && !active_membership(b));
    };
    {
        // Another code: both boards say so within seconds, and it counts as a
        // spent guess on both. The next attempt on the same boards pairs.
        const auto a = board_a(482913), b = board_b(482914);
        const auto seen = attempt(*a, *b);
        refused(*a, *b, seen);
        CHECK(seen.result.reason_a == FailReason::wrong_code && seen.result.reason_b == FailReason::wrong_code);
        CHECK(a->session->code_guess_spent() && b->session->code_guess_spent() && seen.ended_a != 0);
        for (auto* board : {a.get(), b.get()}) {
            board->open_request(board == a.get() ? 5 : 95);
            board->session_code = 123456;
            CHECK(board->session->set_invitation_window(kBoardPairingInvitationWindowMs));
            CHECK(board->session->require_code_proof() && board->session->start_direct_pairing(board->role, 123456));
            board->adapter.emplace(*board->session);
        }
        CHECK(paired(attempt(*a, *b)));
        ++groups;
    }
    // The other board goes away. It could test a code only if it got this
    // board's tag: the responder's first answer, not the initiator's share.
    for (const bool initiator_gone : {false, true}) {
        const auto a = board_a(482913), b = board_b(482913);
        unsigned heard = 0;
        // Gone: B hears A's share but never the tag after it, or A hears nothing back.
        b->frame_filter = [&](const std::uint8_t* f, std::size_t) {
            return !initiator_gone || !proof_frame(f) || f[pairing::kHeaderBytes] == 1;
        };
        a->frame_filter = [&](const std::uint8_t* f, std::size_t) {
            if (proof_frame(f)) ++heard;
            return initiator_gone || !proof_frame(f);
        };
        const auto seen = attempt(*a, *b);
        CHECK(heard > 0 && !seen.reviewed_b && !b->session->direct_reviewed() && b->session->code_guess_spent());
        CHECK(!a->session->code_guess_spent() && seen.result.a == Outcome::failed && seen.result.b == Outcome::failed);
        CHECK(seen.result.prepared_b == 0 && !active_membership(*a) && !active_membership(*b));
        ++groups;
    }
    // One changed bit anywhere in a proof frame never passes.
    for (const int step : {1, 2, 3}) {
        for (const std::size_t at : {0U, 1U, 2U, 3U, 4U, 35U, 36U, 99U}) {
            const auto a = board_a(482913), b = board_b(482913);
            auto& target = step == 2 ? *a : *b;
            target.frame_rewrite = [&](std::uint8_t* f, std::size_t) {
                if (proof_frame(f) && f[pairing::kHeaderBytes] == step) f[pairing::kHeaderBytes + at] ^= 1;
            };
            const auto seen = attempt(*a, *b);
            CHECK(seen.result.a != Outcome::paired && seen.result.b != Outcome::paired);
            CHECK(!target.session->code_proven() && !target.session->direct_reviewed() && !active_membership(target));
        }
        ++groups;
    }
    {
        // A session that must prove the code offers no review in the older
        // flow, whose coordinator never carries the proof, and never recovers
        // an earlier attempt's vote.
        const auto a = board_a(123456), b = board_b(123456);
        Limits older{};
        older.direct_completion = true;
        older.attempt_limit_ms = 60000;
        bool reviewed = false;
        const auto r = drive(*a, *b, -1, -1, 123456, TailFault::none, older, false, [&](auto) {
            reviewed = reviewed || a->session->direct_reviewed() || b->session->direct_reviewed();
        });
        CHECK(!reviewed && r.a == Outcome::failed && r.b == Outcome::failed && r.prepared_a + r.prepared_b == 0);
        const auto retained = board_a(123456);
        retained->open_request(7);
        CHECK(retained->session->require_code_proof());
        CHECK(!retained->session->start_direct_pairing(InvitationRole::initiator, 123456,
                                                       EnrollmentCandidateSession::DirectPairingEvidence{}));
        ++groups;
    }
    return groups;
}

// I-255: staged saves (one durable stage per call, one step per service call)
// must give the same outcomes as the one-call saves.
void stage(Board& a, Board& b, bool staged) {
    a.adapter->stage_saves(staged);
    b.adapter->stage_saves(staged);
}

unsigned test_recoverable_tail(bool staged = false) {
    unsigned groups = 0;
    for (const auto fault : {TailFault::save_failure, TailFault::withdrawal,
                             TailFault::final_loss, TailFault::committed_loss,
                             TailFault::save_failure_a, TailFault::withdrawal_a,
                             TailFault::final_loss_a, TailFault::committed_loss_a,
                             TailFault::partial_save, TailFault::partial_save_a,
                             TailFault::write_after_save, TailFault::write_after_save_a}) {
        Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
        stage(a, b, staged);
        Limits paced{};
        paced.one_step_per_service = staged;
        const auto initial = drive(a, b, -1, -1, 123456, fault, paced);
        CHECK(initial.fault_fired);
        if (fault != TailFault::committed_loss && fault != TailFault::committed_loss_a)
            CHECK(!initial.ready_a && !initial.ready_b);
        CHECK(initial.completion_a.phase != PairingCompletionPhase::none);
        CHECK(initial.completion_b.phase != PairingCompletionPhase::none);
        CHECK(initial.completion_a.transaction == initial.completion_b.transaction);
        const auto approvals_a = a.approvals;
        const auto approvals_b = b.approvals;
        a.backend.at(0, EvaluationNamespace::membership).inner.clear();
        b.backend.at(0, EvaluationNamespace::membership).inner.clear();
        a.recover(171);
        b.recover(211);
        Limits limits{};
        limits.recovery_completion = true;
        const auto repaired = drive(a, b, -1, -1, 123456, TailFault::none, limits);
        const auto expected_phase = fault == TailFault::final_loss_a ? PairingCompletionPhase::aborted :
                                                                      PairingCompletionPhase::peer_confirmed;
        if (repaired.completion_a.phase != expected_phase || repaired.completion_b.phase != expected_phase) {
            std::cerr << "recovery fault=" << static_cast<int>(fault)
                      << " outcomes=" << static_cast<int>(repaired.a) << '/' << static_cast<int>(repaired.b)
                      << " phases=" << static_cast<int>(repaired.completion_a.phase)
                      << '/' << static_cast<int>(repaired.completion_b.phase) << '\n';
        }
        if (fault == TailFault::final_loss_a) {
            // B never received A's vote, so B can only issue an authenticated
            // Abort after its original confirmation window has expired.
            CHECK(repaired.completion_a.phase == PairingCompletionPhase::aborted);
            CHECK(repaired.completion_b.phase == PairingCompletionPhase::aborted);
            CHECK(!active_membership(a) && !active_membership(b));
        } else {
            CHECK(repaired.a == Outcome::paired && repaired.b == Outcome::paired);
            CHECK(repaired.completion_a.phase == PairingCompletionPhase::peer_confirmed);
            CHECK(repaired.completion_b.phase == PairingCompletionPhase::peer_confirmed);
        }
        CHECK(repaired.completion_a.transaction == initial.completion_a.transaction);
        CHECK(repaired.completion_b.transaction == initial.completion_b.transaction);
        CHECK(repaired.completion_a.generation == initial.completion_a.generation);
        CHECK(repaired.completion_b.generation == initial.completion_b.generation);
        CHECK(repaired.completion_a.peer == initial.completion_a.peer);
        CHECK(repaired.completion_b.peer == initial.completion_b.peer);
        CHECK(a.approvals == approvals_a && b.approvals == approvals_b);
        // Recovered public commitment cannot restore the previous traffic keys.
        for (auto* board : {&a, &b}) {
            EvaluationRecord output{};
            output.group = 919;
            CHECK(!board->session->send_status(1, output));
            CHECK(output.group == 919 && board->session->secrets_cleared());
        }
        ++groups;
    }
    return groups;
}

// I-255: with staged saves a request can end between two commit stages (the
// phone withdraws, or its deadline passes). The records are then as after a
// power cut at that point: the attempt fails and the existing recovery (the
// board's next "Pair two boards" start routes into it, in the same boot or
// after a restart) finishes the pairing on both boards.
unsigned test_staged_commit_interruption() {
    unsigned groups = 0;
    for (const bool deadline : {false, true})
    for (const bool on_a : {true, false}) {
        for (unsigned after_stage = 1; after_stage <= 3; ++after_stage) {
            Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
            stage(a, b, true);
            Limits paced{};
            paced.one_step_per_service = true;
            auto& target = on_a ? a : b;
            unsigned seen = 0;
            bool withdrawn = false;
            const auto initial = drive(a, b, -1, -1, 123456, TailFault::none, paced, false, [&](std::uint64_t) {
                if (withdrawn || target.session->pairing_completion().phase != PairingCompletionPhase::completing)
                    return;
                if (++seen < after_stage) return;  // one stage per tick on the target
                if (deadline) {
                    target.clock_base_ms += 400000;  // past the 300 s request deadline
                } else {
                    CHECK(target.request.cancel_exact(target.request.request()));
                }
                withdrawn = true;
            });
            CHECK(withdrawn);
            CHECK(on_a ? initial.a == Outcome::failed : initial.b == Outcome::failed);
            CHECK(!(on_a ? initial.ready_a : initial.ready_b));
            const auto stopped = on_a ? initial.completion_a.phase : initial.completion_b.phase;
            // Inside the commit, or (deadline after stage 3) committed with its
            // Committed receipt never sent, as after a lost final frame.
            CHECK(stopped == PairingCompletionPhase::completing ||
                  (deadline && after_stage == 3 && stopped == PairingCompletionPhase::committed));
            a.recover(171);
            b.recover(211);
            Limits limits{};
            limits.recovery_completion = true;
            const auto repaired = drive(a, b, -1, -1, 123456, TailFault::none, limits);
            CHECK(repaired.a == Outcome::paired && repaired.b == Outcome::paired);
            CHECK(repaired.completion_a.phase == PairingCompletionPhase::peer_confirmed);
            CHECK(repaired.completion_b.phase == PairingCompletionPhase::peer_confirmed);
            CHECK(repaired.completion_a.transaction == initial.completion_a.transaction);
            CHECK(active_membership(a) && active_membership(b));
            ++groups;
        }
    }
    return groups;
}

bool active_membership(Board& board) {
    PeerMembershipStore store(board.backend.at(0, EvaluationNamespace::membership));
    CHECK(store.initialize());
    if (store.empty()) return false;
    PeerMembership member{};
    CHECK(store.read(member));
    return member.state == MembershipState::active;
}

unsigned test_abort_recovery_and_new_attempt() {
    Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
    const auto initial = drive(a, b, -1, -1, 123456, TailFault::before_prepared);
    CHECK(initial.fault_fired && !initial.ready_a && !initial.ready_b);
    CHECK(initial.completion_a.phase == PairingCompletionPhase::prepared);
    CHECK(initial.completion_b.phase == PairingCompletionPhase::confirmed);
    a.recover(171);
    b.recover(211);
    Limits recovery{};
    recovery.recovery_completion = true;
    const auto stopped = drive(a, b, -1, -1, 123456, TailFault::none, recovery);
    if (stopped.completion_a.phase != PairingCompletionPhase::aborted ||
        stopped.completion_b.phase != PairingCompletionPhase::aborted) {
        std::cerr << "abort recovery phases=" << static_cast<int>(stopped.completion_a.phase)
                  << '/' << static_cast<int>(stopped.completion_b.phase) << '\n';
    }
    CHECK(stopped.completion_a.phase == PairingCompletionPhase::aborted);
    CHECK(stopped.completion_b.phase == PairingCompletionPhase::aborted);
    CHECK(!active_membership(a) && !active_membership(b));
    CHECK(!stopped.ready_a && !stopped.ready_b);
    a.restart_pairing(181);
    b.restart_pairing(221);
    const auto next = drive(a, b);
    if (!next.ready_a || !next.ready_b) {
        std::cerr << "fresh-after-abort outcomes=" << static_cast<int>(next.a) << '/' << static_cast<int>(next.b)
                  << " reasons=" << static_cast<int>(next.reason_a) << '/' << static_cast<int>(next.reason_b)
                  << " steps=" << next.step_a << '/' << next.step_b
                  << " phases=" << static_cast<int>(next.completion_a.phase) << '/'
                  << static_cast<int>(next.completion_b.phase)
                  << " frames=" << next.frames_a << '/' << next.frames_b << '\n';
    }
    CHECK(next.ready_a && next.ready_b);
    CHECK(next.completion_a.generation > initial.completion_a.generation);
    CHECK(next.completion_b.generation > initial.completion_b.generation);
    CHECK(next.completion_a.transaction != initial.completion_a.transaction);
    CHECK(next.completion_b.transaction != initial.completion_b.transaction);
    for (auto* board : {&a, &b}) {
        PairingCompletionArchiveRecord archived(board->archive.generations[1]);
        PairingCompletionArchiveEntry retained{};
        CHECK(archived.initialize() && archived.load(retained));
        CHECK(retained.generation == 1 && retained.group == 123456);
        CHECK(std::memcmp(retained.receipt.data() + 4, initial.completion_a.transaction.data(), 32) == 0);
    }
    // An old pending peer can still obtain the terminal negative decision after
    // a new pairing. Fresh challenges bind the historical reply to this contact.
    a.recover(191);
    b.recover(231);
    const auto current_a = persistent_bytes(a.completion);
    const auto current_b = persistent_bytes(b.completion);
    // Exercise the same routing/restart boundary as BoardPairingRuntime.
    std::optional<PairingCoordinator<PairingSessionAdapter>> coordinator_a, coordinator_b;
    unsigned restarts = 0;
    for (auto* board : {&a, &b}) {
        std::array<std::uint8_t, 48> payload{};
        std::memcpy(payload.data(), initial.completion_a.transaction.data(), 32);
        payload[32] = 1;
        opentrail::protocol::pairing::Frame frame{
            opentrail::protocol::pairing::FrameType::recovery_challenge, payload.data(), payload.size()};
        auto restart = [&] {
            ++restarts;
            board->adapter.emplace(*board->session, board->request.request().deadline_ms);
            auto& coordinator = board == &a ? coordinator_a : coordinator_b;
            coordinator.emplace(*board->adapter, board->role == InvitationRole::initiator, 123456, recovery);
            return coordinator->begin(board->authority.value.now_ms);
        };
        payload[0] ^= 1;
        CHECK(route_pairing_archive_challenge(*board->session, frame, restart) == PairingArchiveRoute::ignored);
        CHECK(!board->session->failed() && board->request.pending());
        payload[0] ^= 1;
        CHECK(route_pairing_archive_challenge(*board->session, frame, restart) == PairingArchiveRoute::selected);
        CHECK(board->session->pairing_archive_recovery());
        CHECK(route_pairing_archive_challenge(*board->session, frame, restart) == PairingArchiveRoute::current);
    }
    CHECK(restarts == 2);
    std::array<std::uint8_t, 48> challenge_a{}, challenge_b{};
    CHECK(a.session->export_pairing_challenge(challenge_a));
    CHECK(b.session->export_pairing_challenge(challenge_b));
    CHECK(std::memcmp(challenge_a.data(), initial.completion_a.transaction.data(), 32) == 0);
    CHECK(std::memcmp(challenge_b.data(), initial.completion_b.transaction.data(), 32) == 0);
    CHECK(a.session->receive_pairing_challenge(challenge_b));
    CHECK(b.session->receive_pairing_challenge(challenge_a));
    std::array<std::uint8_t, 164> response_a{}, response_b{};
    CHECK(a.session->export_pairing_recovery_response(response_a));
    CHECK(b.session->export_pairing_recovery_response(response_b));
    CHECK(response_a[1] == static_cast<std::uint8_t>(PairingCompletionKind::prepared));
    CHECK(response_b[1] == static_cast<std::uint8_t>(PairingCompletionKind::aborted));
    CHECK(a.session->receive_pairing_recovery_response(response_b));
    CHECK(b.session->receive_pairing_recovery_response(response_a));
    CHECK(persistent_bytes(a.completion) == current_a && persistent_bytes(b.completion) == current_b);
    CHECK(a.session->pairing_completion().transaction == next.completion_a.transaction);
    CHECK(b.session->pairing_completion().transaction == next.completion_b.transaction);
    return 2;
}

unsigned test_initial_descriptor_save_failure() {
    unsigned groups = 0;
    for (const bool fail_a : {false, true}) {
      for (const auto cleanup_fault : {Fault::none, Fault::write_before, Fault::write_after, Fault::partial_write}) {
        Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
        auto& failed = fail_a ? a : b;
        auto& peer = fail_a ? b : a;
        // Leave one payload slot on media, with no valid first marker.
        failed.completion.inner.arm(Fault::write_before, 2);
        const auto stopped = drive(a, b);
        CHECK(!stopped.ready_a && !stopped.ready_b);
        CHECK(stopped.prepared_a == 0 && stopped.prepared_b == 0);
        failed.completion.inner.clear();
        PairingCompletionJournal restored(failed.completion);
        CHECK(restored.initialize() && restored.snapshot().phase == PairingCompletionPhase::none);
        // A new owner request tombstones only the exact never-sent-C1 public
        // candidate. The other board's intact Confirmed can only vote Abort.
        failed.open_request(171);
        if (cleanup_fault != Fault::none) {
            failed.journal.arm(cleanup_fault, 2);
            CHECK(!failed.session->start_pairing(failed.role, 123456));
            CHECK(failed.session->pairing_completion().phase == PairingCompletionPhase::aborted);
            failed.journal.inner.clear();
            failed.open_request(181);
        }
        CHECK(failed.session->start_pairing(failed.role, 123456));
        CHECK(!active_membership(failed) && !active_membership(peer));
        peer.recover(211);
        CHECK(peer.session->pairing_completion().phase == PairingCompletionPhase::aborted);
        a.restart_pairing(191);
        b.restart_pairing(231);
        const auto next = drive(a, b);
        CHECK(next.ready_a && next.ready_b);
        CHECK(next.completion_a.phase == PairingCompletionPhase::peer_confirmed);
        CHECK(next.completion_b.phase == PairingCompletionPhase::peer_confirmed);
        ++groups;
      }
    }
    return groups;
}

unsigned test_repeated_descriptor_save_failure() {
    unsigned groups = 0;
    for (const bool fail_a : {false, true}) {
        Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
        (void)drive(a, b, -1, -1, 123456, TailFault::before_prepared);
        a.recover(171); b.recover(211);
        Limits recovery{}; recovery.recovery_completion = true;
        const auto aborted = drive(a, b, -1, -1, 123456, TailFault::none, recovery);
        CHECK(aborted.completion_a.phase == PairingCompletionPhase::aborted);
        CHECK(aborted.completion_b.phase == PairingCompletionPhase::aborted);
        a.restart_pairing(181); b.restart_pairing(221);
        auto& failed = fail_a ? a : b;
        auto& peer = fail_a ? b : a;
        failed.completion.inner.arm(Fault::partial_write, 2);
        const auto stopped = drive(a, b);
        CHECK(!stopped.ready_a && !stopped.ready_b && stopped.prepared_a == 0 && stopped.prepared_b == 0);
        failed.completion.inner.clear();
        failed.open_request(191);
        CHECK(failed.session->set_invitation_window(kBoardPairingInvitationWindowMs));
        CHECK(failed.session->start_pairing(failed.role, 123456));
        failed.adapter.emplace(*failed.session);
        peer.recover(231);
        CHECK(peer.session->pairing_completion().phase == PairingCompletionPhase::aborted);
        peer.restart_pairing(241);
        const auto next = drive(a, b);
        if (!next.ready_a || !next.ready_b)
            std::cerr << "repeat descriptor fault side=" << fail_a
                      << " outcomes=" << static_cast<int>(next.a) << '/' << static_cast<int>(next.b)
                      << " reasons=" << static_cast<int>(next.reason_a) << '/' << static_cast<int>(next.reason_b)
                      << " steps=" << next.step_a << '/' << next.step_b << '\n';
        CHECK(next.ready_a && next.ready_b);
        ++groups;
    }
    return groups;
}

unsigned test_vote_deadline_reservation() {
    unsigned groups = 0;
    for (const bool outer_deadline : {false, true}) {
        for (const bool inside_marker : {false, true}) {
            Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
            const auto bound = outer_deadline ? b.clock_base_ms + 50000 : 0;
            if (outer_deadline) b.adapter.emplace(*b.session, bound);
            bool crossed = false;
            b.completion.before_write = [&](Domain domain, std::size_t slot, std::size_t offset,
                                            persistence::StorageByteView bytes) {
                const auto header = b.completion.inner.memory.slot_bytes(static_cast<Domain>(0), slot);
                if (crossed || header[6] != static_cast<std::uint8_t>(PairingCompletionPhase::prepared) ||
                    static_cast<unsigned>(domain) != 4) return;
                const bool body = offset == 0 && bytes.size == 60;
                const bool marker = offset == 60 && bytes.size == 4 && bytes.data[0] != 0;
                if ((inside_marker && !marker) || (!inside_marker && !body)) return;
                const auto deadline = outer_deadline ? bound : b.signed_deadline_ms;
                CHECK(deadline != 0 && b.authority.value.now_ms < deadline);
                b.clock_base_ms += deadline - b.authority.value.now_ms;
                b.authority.value.now_ms = deadline;
                crossed = true;
            };
            const auto stopped = drive(a, b);
            CHECK(crossed && !stopped.ready_a && !stopped.ready_b);
            CHECK(stopped.prepared_b == 0 && stopped.committed_b == 0);
            b.completion.before_write = [](Domain, std::size_t, std::size_t, persistence::StorageByteView) {};
            PairingCompletionJournal restored(b.completion);
            CHECK(restored.initialize());
            CHECK(restored.locally_prepared() == inside_marker);
            if (!inside_marker) CHECK(restored.snapshot().phase == PairingCompletionPhase::confirmed);
            ++groups;
        }
    }
    return groups;
}

unsigned test_recovery_rejects_other_transaction_journal() {
    Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
    const auto initial = drive(a, b, -1, -1, 123456, TailFault::final_loss);
    CHECK(initial.fault_fired);
    Board other_a(InvitationRole::initiator, 1, 100), other_b(InvitationRole::responder, 81, 50100);
    // Both boards retain the same identity keys but issue another invitation.
    other_a.refill(41);
    other_b.refill(121);
    const auto other = drive(other_a, other_b);
    CHECK(other.ready_a && other.ready_b);
    CHECK(other.completion_a.peer == initial.completion_a.peer);
    CHECK(other.completion_a.transaction != initial.completion_a.transaction);
    CHECK(other.completion_a.generation == initial.completion_a.generation);
    (void)a.session->close();
    a.journal.inner.memory = other_a.journal.inner.memory;
    const auto membership = persistent_bytes(a.backend.at(0, EvaluationNamespace::membership));
    a.open_request(171);
    if (!a.session->start_pairing_recovery(a.role, 123456)) {
        CHECK(persistent_bytes(a.backend.at(0, EvaluationNamespace::membership)) == membership);
        return 1;
    }
    a.adapter.emplace(*a.session);
    b.recover(211);
    Limits recovery{};
    recovery.recovery_completion = true;
    const auto refused = drive(a, b, -1, -1, 123456, TailFault::none, recovery);
    CHECK(refused.committed_a == 0);
    CHECK(refused.completion_a.phase != PairingCompletionPhase::peer_confirmed);
    CHECK(persistent_bytes(a.backend.at(0, EvaluationNamespace::membership)) == membership);
    return 1;
}

unsigned test_recovery_rejects_mixed_public_bank(bool foreign) {
    Board a(InvitationRole::initiator,1,100),b(InvitationRole::responder,81,50100);
    const auto initial=drive(a,b,-1,-1,123456,TailFault::save_failure_a);
    CHECK(initial.fault_fired && !initial.ready_a && !initial.ready_b);
    const auto selected=a.journal.inner.memory.slot_bytes(Domain::configuration,1);
    CHECK(selected[5]==2 && authority_detail::get(selected.data()+8,8)==2);
    if(foreign) {
        Board other_a(InvitationRole::initiator,1,100),other_b(InvitationRole::responder,81,50100);
        other_a.refill(41);other_b.refill(121);
        const auto other=drive(other_a,other_b,-1,-1,123456,TailFault::save_failure_a);
        CHECK(other.fault_fired && other.completion_a.transaction!=initial.completion_a.transaction);
        for(unsigned d=0;d<5;++d) {
            const auto domain=static_cast<Domain>(d);auto bytes=other_a.journal.inner.memory.slot_bytes(domain,0);
            if(d==0) bytes[60]=0x17; // Complete canonical stage-1 bank, not its retired marker.
            CHECK(a.journal.inner.memory.erase_slot(domain,0)==Error::none &&
                  a.journal.inner.memory.write_slot(domain,0,0,{bytes.data(),bytes.size()})==Error::none);
        }
    } else {
        auto bytes=a.journal.inner.memory.slot_bytes(Domain::configuration,0);bytes[0]='X';
        CHECK(a.journal.inner.memory.erase_slot(Domain::configuration,0)==Error::none &&
              a.journal.inner.memory.write_slot(Domain::configuration,0,0,{bytes.data(),bytes.size()})==Error::none);
    }
    const auto journal=persistent_bytes(a.journal);
    const auto membership=persistent_bytes(a.backend.at(0,EvaluationNamespace::membership));
    a.open_request(171);
    if(a.session->start_pairing_recovery(a.role,123456)) {
        a.adapter.emplace(*a.session);b.recover(211);Limits recovery{};recovery.recovery_completion=true;
        const auto result=drive(a,b,-1,-1,123456,TailFault::none,recovery);
        std::cerr << "M1 real " << (foreign?"foreign":"corrupt")
                  << " ready=" << result.ready_a << " committed=" << result.committed_a
                  << " journal_changed=" << (persistent_bytes(a.journal)!=journal)
                  << " membership_changed=" << (persistent_bytes(a.backend.at(0,EvaluationNamespace::membership))!=membership) << '\n';
        CHECK(!result.ready_a && result.committed_a==0);
    }
    CHECK(persistent_bytes(a.journal)==journal);
    CHECK(persistent_bytes(a.backend.at(0,EvaluationNamespace::membership))==membership);
    return 1;
}

unsigned test_recovery_rejects_aborted_public_state() {
    Board a(InvitationRole::initiator,1,100),b(InvitationRole::responder,81,50100);
    const auto initial=drive(a,b,-1,-1,123456,TailFault::save_failure_a);CHECK(initial.fault_fired);
    auto header=a.journal.inner.memory.slot_bytes(Domain::configuration,1);CHECK(header[5]==2);header[5]=4;
    std::array<std::uint8_t,272> data{};std::memcpy(data.data(),header.data(),16);
    for(unsigned d=1;d<5;++d) {
        const auto bytes=a.journal.inner.memory.slot_bytes(static_cast<Domain>(d),1);
        std::memcpy(data.data()+16+(d-1)*64,bytes.data(),64);
    }
    crypto_hash_sha256(header.data()+16,data.data(),data.size());
    authority_detail::put(header.data()+56,authority_detail::checksum(header),4);
    CHECK(a.journal.inner.memory.erase_slot(Domain::configuration,1)==Error::none &&
          a.journal.inner.memory.write_slot(Domain::configuration,1,0,{header.data(),header.size()})==Error::none);
    EnrollmentCommitCoordinator ordinary(a.journal);CHECK(ordinary.initialize() && ordinary.state()==EnrollmentJournalState::aborted);
    const auto journal=persistent_bytes(a.journal);const auto membership=persistent_bytes(a.backend.at(0,EvaluationNamespace::membership));
    a.open_request(171);
    if(a.session->start_pairing_recovery(a.role,123456)) {
        a.adapter.emplace(*a.session);b.recover(211);Limits recovery{};recovery.recovery_completion=true;
        const auto result=drive(a,b,-1,-1,123456,TailFault::none,recovery);
        std::cerr << "M1 real aborted committed=" << result.committed_a
                  << " journal_changed=" << (persistent_bytes(a.journal)!=journal)
                  << " membership_changed=" << (persistent_bytes(a.backend.at(0,EvaluationNamespace::membership))!=membership) << '\n';
        CHECK(!result.ready_a && result.committed_a==0);
    }
    CHECK(persistent_bytes(a.journal)==journal && persistent_bytes(a.backend.at(0,EvaluationNamespace::membership))==membership);return 1;
}

unsigned test_pending_pairing_blocks_retained_entrypoints() {
    unsigned groups = 0;
    for (const bool recovery_entrypoint : {false, true}) {
        Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
        // Legacy retained admission would accept A's complete local write set.
        // Its missing peer commit proof must still require D-112 recovery.
        const auto initial = drive(a, b, -1, -1, 123456, TailFault::committed_loss);
        CHECK(initial.fault_fired && initial.completion_a.phase == PairingCompletionPhase::committed);
        const auto completion = persistent_bytes(a.completion);
        a.open_request(171);
        CHECK(!(recovery_entrypoint ? a.session->start_recovery(a.role, 123456) :
                                     a.session->start_rekey(a.role, 123456)));
        CHECK(persistent_bytes(a.completion) == completion);
        CHECK(a.session->secrets_cleared());
        ++groups;
    }
    return groups;
}

unsigned test_recovery_freshness() {
    unsigned groups = 0;
    for (const bool replay : {false, true}) {
        Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
        const auto initial = drive(a, b, -1, -1, 123456, TailFault::final_loss);
        CHECK(initial.fault_fired && !initial.ready_a && !initial.ready_b);
        a.recover(171);
        b.recover(211);
        std::array<std::uint8_t, 48> challenge_a{}, challenge_b{};
        CHECK(a.session->export_pairing_challenge(challenge_a));
        CHECK(b.session->export_pairing_challenge(challenge_b));
        CHECK(a.session->receive_pairing_challenge(challenge_b));
        CHECK(b.session->receive_pairing_challenge(challenge_a));
        std::array<std::uint8_t, 164> response{};
        CHECK(b.session->export_pairing_recovery_response(response));
        if (replay) {
            a.recover(181);
            b.recover(221);
            std::array<std::uint8_t, 48> fresh_a{}, fresh_b{};
            CHECK(a.session->export_pairing_challenge(fresh_a));
            CHECK(b.session->export_pairing_challenge(fresh_b));
            CHECK(fresh_a != challenge_a && fresh_b != challenge_b);
            CHECK(a.session->receive_pairing_challenge(fresh_b));
            CHECK(b.session->receive_pairing_challenge(fresh_a));
        } else {
            response.back() ^= 1;
        }
        const auto before = persistent_bytes(a.completion);
        const auto phase = a.session->pairing_completion().phase;
        CHECK(!a.session->receive_pairing_recovery_response(response));
        CHECK(persistent_bytes(a.completion) == before);
        CHECK(a.session->pairing_completion().phase == phase);
        CHECK(a.session->secrets_cleared());
        ++groups;
    }
    return groups;
}
unsigned test_real_session_queued_launch_gates() {
    using opentrail::protocol::pairing::FrameType;
    Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
    const auto r = drive(a, b, -1, -1, 123456, TailFault::none, Limits{}, true);
    CHECK(r.a == Outcome::paired && r.b == Outcome::paired);
    CHECK(r.ready_a && r.ready_b && r.approvals_a == 3 && r.approvals_b == 3);
    CHECK(r.completion_a.phase == PairingCompletionPhase::peer_confirmed &&
          r.completion_b.phase == PairingCompletionPhase::peer_confirmed);
    for (unsigned side = 0; side < 2; ++side) {
        unsigned queried = 0;
        for (const auto count : r.launch_checks[side]) queried += count;
        CHECK(queried == (side == 0 ? r.frames_a : r.frames_b));
        for (const auto type : {FrameType::candidate, FrameType::control,
                                FrameType::prepared, FrameType::committed}) {
            CHECK(r.launch_checks[side][static_cast<unsigned>(type)] > 0);
        }
    }
    return 1;
}

unsigned test_failed_recovery_does_not_publish_saved_result() {
    using State = opentrail::companion::CompanionPairingState;
    using Reason = opentrail::companion::CompanionPairingReason;
    using opentrail::target::heltec_v4_bench::project_board_pairing_result;
    Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
    const auto paired = drive(a, b);
    CHECK(paired.ready_a && paired.ready_b);
    CHECK(paired.completion_a.phase == PairingCompletionPhase::peer_confirmed);
    const auto peer = static_cast<std::uint16_t>(
        (static_cast<unsigned>(paired.completion_a.peer[30]) << 8) | paired.completion_a.peer[31]);
    const auto verified = project_board_pairing_result(
        paired.completion_a, true, false, State::failed, Reason::storage);
    CHECK(verified.state == State::paired_both && verified.reason == Reason::none &&
          verified.peer_short_id == peer);
    auto local = paired.completion_a;
    local.phase = PairingCompletionPhase::committed;
    const auto verified_local = project_board_pairing_result(
        local, true, false, State::failed, Reason::storage);
    CHECK(verified_local.state == State::paired_local && verified_local.reason == Reason::none &&
          verified_local.peer_short_id == peer);
    const auto archived = project_board_pairing_result(
        paired.completion_a, true, true, State::failed, Reason::storage);
    CHECK(archived.state == State::failed && archived.reason == Reason::storage && archived.peer_short_id == 0);

    // Recovery loads its cached durable observation before validating identity.
    // A failed start leaves that old phase visible; it must not become a result
    // for the newly admitted phone action.
    a.open_request(171);
    a.identity.arm(Fault::read_error);
    CHECK(!a.session->start_pairing(a.role, 123456));
    const auto unverified = a.session->pairing_completion();
    CHECK(unverified.phase == PairingCompletionPhase::peer_confirmed);
    CHECK(unverified.peer == paired.completion_a.peer);
    const auto refused = project_board_pairing_result(
        unverified, false, false, State::failed, Reason::storage);
    CHECK(refused.state == State::failed && refused.reason == Reason::storage && refused.peer_short_id == 0);
    CHECK(a.session->secrets_cleared() && !a.request.pending());
    return 1;
}
}  // namespace pairing_adapter_test

#ifndef OPENTRAIL_PAIRING_ADAPTER_FIXTURE_ONLY
#include "opentrail/phone_review_approver.hpp"
#include "opentrail/discovery_pairing_filter.hpp"

namespace pairing_adapter_test {
// Bench D-271 checkpoint 1 (2026-12-10): the initiator failed at its first
// review step (FailReason::local_failed, step 2, right after R(candidate)) in
// code chats and in "Pair two boards", because the review refused a page its
// approver had approved as soon as it was shown. Both boards here run the real
// coordinator scripts (initiator: S candidate, R candidate, L review, ...) with
// the board's real approvers bound, so pages are approved exactly as on the
// board: F9 with AutomaticReviewApprover, F5 with PhoneReviewApprover and each
// phone approving its board's PEER ID slot as it reads it.
unsigned test_real_approvers_through_the_review(bool paced = false) {
    using Evidence = EnrollmentCandidateSession::DirectPairingEvidence;
    const auto tap = [](PhoneApprovalAuthority& slots, Board& board, std::uint64_t now_ms) {
        const ApprovalOwner who{board.authority.value.context.owner, board.authority.value.context.owner_generation};
        const auto view = slots.pending(who, now_ms);
        if (!view) return;
        CHECK(view->kind == ApprovalKind::board_pair && view->peer != ApprovalKey{});
        CHECK(slots.approve(who, {view->attempt, view->kind, view->peer, view->value}, now_ms) ==
              ApprovalAnswer::approved);
        ++board.approvals;
    };
    unsigned groups = 0;
    for (const bool direct : {true, false}) {
        // Approvers outlive the boards that sample them.
        security::test_support::FakeSecureRandomSource random_a, random_b;
        for (auto* random : {&random_a, &random_b}) {
            std::array<std::uint8_t, 256> bytes{};
            for (unsigned i = 0; i < bytes.size(); ++i)
                bytes[i] = static_cast<std::uint8_t>(i * 13 + (random == &random_a ? 3 : 5));
            CHECK(random->load_bytes(bytes.data(), bytes.size()));
            random->set_state(security::EntropyState::ready);
        }
        PhoneApprovalAuthority slots_a(random_a), slots_b(random_b);
        AutomaticReviewApprover automatic_a, automatic_b;
        std::optional<PhoneReviewApprover> phone_a, phone_b;
        Board a(InvitationRole::initiator, 1, 100, direct), b(InvitationRole::responder, 81, 50100, direct);
        if (direct) {
            a.device.approver = &automatic_a;
            b.device.approver = &automatic_b;
        } else {
            phone_a.emplace(slots_a, a.authority);
            phone_b.emplace(slots_b, b.authority);
            a.device.approver = &*phone_a;
            b.device.approver = &*phone_b;
            a.phone_tap = [&](std::uint64_t now) { tap(slots_a, a, now); };
            b.phone_tap = [&](std::uint64_t now) { tap(slots_b, b, now); };
        }
        Limits limits{};
        limits.direct_completion = direct;
        // I-255: as on the board, one step and one durable save per call.
        stage(a, b, paced);
        limits.one_step_per_service = paced;
        std::optional<Evidence> proof_a, proof_b;
        const auto result = drive(a, b, -1, -1, 123456, TailFault::none, limits, false, [&](auto) {
            if (!direct || proof_a) return;
            const auto reviewed_a = a.session->direct_reviewed();
            const auto reviewed_b = b.session->direct_reviewed();
            if (!reviewed_a || !reviewed_b) return;
            CHECK(a.session->commit_direct_vote(*reviewed_a));
            CHECK(b.session->commit_direct_vote(*reviewed_b));
            proof_a = reviewed_a;
            proof_b = reviewed_b;
        });
        if (result.reason_a != opentrail::protocol::pairing::FailReason::none ||
            result.reason_b != opentrail::protocol::pairing::FailReason::none) {
            std::cerr << (direct ? "direct" : "board pair") << ": reason a=" << static_cast<unsigned>(result.reason_a)
                      << " step " << result.step_a << ", b=" << static_cast<unsigned>(result.reason_b)
                      << " step " << result.step_b << '\n';
        }
        CHECK(result.reason_a == opentrail::protocol::pairing::FailReason::none &&
              result.reason_b == opentrail::protocol::pairing::FailReason::none);
        CHECK(result.a == Outcome::paired && result.b == Outcome::paired);
        if (direct) {
            CHECK(proof_a && proof_b);
            CHECK(a.session->direct_peer_committed(*proof_a));
            CHECK(b.session->direct_peer_committed(*proof_b));
            CHECK(result.approvals_a == 0 && result.approvals_b == 0);  // nobody taps anything
        } else {
            CHECK(result.ready_a && result.ready_b);
            CHECK(result.approvals_a == 1 && result.approvals_b == 1);  // one phone tap each: PEER ID
        }
        ++groups;
    }
    return groups;
}
}  // namespace pairing_adapter_test

namespace pairing_adapter_test {
// Bench 2026-12-11 (Portfolio I-324): "Pair two boards" with both phones
// showing Approve; the approval never completed. Both boards run the real
// coordinator scripts with the board's PhoneReviewApprover, and each phone
// answers its board's PEER ID slot exactly as the app does (read the slot,
// approve or reject it). Covered here:
// - the phones approve seconds apart and half a minute apart, either board
//   first; the board that approved first has sent its offer (type 2) long
//   before the other board's approval, and the pairing still completes;
// - a phone that never reads its slot: the board waits at its review (step 2)
//   with the slot open, the other board's offers in its inbox, until its
//   phone rejects (Cancel); then it ends at once with local_failed, step 2.
//   On the bench every board-A attempt ended this way: its phone sent no
//   approval command at all until Cancel.
unsigned test_board_pair_phone_approvals_apart() {
    unsigned groups = 0;
    using opentrail::protocol::pairing::FailReason;
    struct Plan {
        std::uint64_t delay_a, delay_b;  // after each board's slot is first seen
        bool a_rejects;                  // A's phone never approves: it rejects at reject_ms
    };
    constexpr std::uint64_t kNever = ~std::uint64_t{0};
    constexpr std::uint64_t kRejectMs = 120000;
    for (const Plan plan : {Plan{3000, 0, false}, Plan{0, 3000, false}, Plan{35000, 0, false},
                            Plan{0, 35000, false}, Plan{kNever, 0, true}}) {
        security::test_support::FakeSecureRandomSource random_a, random_b;
        for (auto* random : {&random_a, &random_b}) {
            std::array<std::uint8_t, 256> bytes{};
            for (unsigned i = 0; i < bytes.size(); ++i)
                bytes[i] = static_cast<std::uint8_t>(i * 17 + (random == &random_a ? 7 : 11));
            CHECK(random->load_bytes(bytes.data(), bytes.size()));
            random->set_state(security::EntropyState::ready);
        }
        PhoneApprovalAuthority slots_a(random_a), slots_b(random_b);
        std::optional<PhoneReviewApprover> phone_a, phone_b;
        Board a(InvitationRole::initiator, 1, 100, false), b(InvitationRole::responder, 81, 50100, false);
        phone_a.emplace(slots_a, a.authority);
        phone_b.emplace(slots_b, b.authority);
        a.device.approver = &*phone_a;
        b.device.approver = &*phone_b;
        std::optional<std::uint64_t> seen_a, seen_b, approved_a, approved_b, rejected_a;
        unsigned offers_to_a_before_approval = 0;
        const auto phone = [&](PhoneApprovalAuthority& slots, Board& board, std::uint64_t now, std::uint64_t delay,
                               std::optional<std::uint64_t>& seen, std::optional<std::uint64_t>& approved,
                               bool rejects) {
            const ApprovalOwner who{board.authority.value.context.owner, board.authority.value.context.owner_generation};
            const auto view = slots.pending(who, now);
            if (!view) return;
            CHECK(view->kind == ApprovalKind::board_pair && view->peer != ApprovalKey{});
            if (!seen) seen = now;
            if (rejects) {
                if (now < *seen + kRejectMs) return;
                CHECK(slots.reject(who, view->attempt, now) == ApprovalAnswer::rejected);
                rejected_a = now;
                return;
            }
            if (now < *seen + delay) return;
            CHECK(slots.approve(who, {view->attempt, view->kind, view->peer, view->value}, now) ==
                  ApprovalAnswer::approved);
            approved = now;
            ++board.approvals;
        };
        a.phone_tap = [&](std::uint64_t now) { phone(slots_a, a, now, plan.delay_a, seen_a, approved_a, plan.a_rejects); };
        b.phone_tap = [&](std::uint64_t now) { phone(slots_b, b, now, plan.delay_b, seen_b, approved_b, false); };
        // Board A's radio: count B's offers (type 2) heard before A's phone approved.
        a.frame_filter = [&](const std::uint8_t* frame, std::size_t size) {
            if (size > 2 && (frame[2] & 0x0f) == 2 && !approved_a) ++offers_to_a_before_approval;
            return true;
        };
        Limits limits{};
        stage(a, b, true);  // as on the board: one step and one durable save per call (I-255)
        limits.one_step_per_service = true;
        const auto result = drive(a, b, -1, -1, 123456, TailFault::none, limits, false);
        if (plan.a_rejects) {
            // A waited at its review with the slot open until its phone's Cancel.
            CHECK(seen_a && rejected_a && *rejected_a >= *seen_a + kRejectMs && !approved_a);
            CHECK(approved_b && offers_to_a_before_approval > 0);
            CHECK(result.a == Outcome::failed && result.reason_a == FailReason::local_failed && result.step_a == 2);
            CHECK(result.b != Outcome::paired);
        } else {
            if (result.reason_a != FailReason::none || result.reason_b != FailReason::none) {
                std::cerr << "I-324 plan a=" << plan.delay_a << " b=" << plan.delay_b << ": reason a="
                          << static_cast<unsigned>(result.reason_a) << " step " << result.step_a
                          << ", b=" << static_cast<unsigned>(result.reason_b) << " step " << result.step_b << '\n';
            }
            CHECK(result.a == Outcome::paired && result.b == Outcome::paired);
            CHECK(result.ready_a && result.ready_b && result.approvals_a == 1 && result.approvals_b == 1);
            CHECK(approved_a && approved_b);
            // The joiner approved first: its offer was waiting at A before A's approval.
            if (plan.delay_a > plan.delay_b) CHECK(offers_to_a_before_approval > 0);
        }
        ++groups;
    }
    return groups;
}
}  // namespace pairing_adapter_test

namespace pairing_adapter_test {
// D-271 checkpoint 2 (DESIGN.md 3.3, Portfolio I-280): a direct pairing
// started from people nearby keeps to the picked key, through the same guard
// the board's pairing runtime uses (DiscoveryPairingGuard).
// - The start names the real peer: the boards pair and the request is settled once.
// - The start names any other key (several, not one flipped bit): the real
//   peer's candidates are dropped at the first frame; nothing is reached,
//   shown, committed or settled.
// - I-281: a forger's copy of a candidate carrying the picked key passes the
//   first frame, but the handshake's possession proof fails: no pairing and
//   nothing settled.
// - An attempt ended on another key never settles afterwards.
unsigned test_people_nearby_starts_keep_to_the_picked_key() {
    namespace d = opentrail::companion::discovery;
    namespace pairing = opentrail::protocol::pairing;
    unsigned groups = 0;
    // A plain run tells the boards' keys (the same seeds give the same keys).
    const auto keys_of = [](std::uint8_t seed_b) {
        Board a(InvitationRole::initiator, 1, 100, true), b(InvitationRole::responder, seed_b, 50100, true);
        Limits limits{};
        limits.direct_completion = true;
        std::pair<d::IdentityKey, d::IdentityKey> keys{};
        bool voted = false;
        (void)drive(a, b, -1, -1, 123456, TailFault::none, limits, false, [&](auto) {
            if (voted) return;
            const auto ra = a.session->direct_reviewed();
            const auto rb = b.session->direct_reviewed();
            if (!ra || !rb) return;
            keys = {rb->peer, ra->peer};
            CHECK(a.session->commit_direct_vote(*ra) && b.session->commit_direct_vote(*rb));
            voted = true;
        });
        CHECK(voted && keys.first != d::IdentityKey{} && keys.second != d::IdentityKey{});
        return keys;
    };
    const auto keys_ab = keys_of(81);
    const auto key_a = keys_ab.first;
    const auto key_b = keys_ab.second;
    const auto key_c = keys_of(83).second;  // a third board
    CHECK(key_c != key_b);
    const auto start_for = [](const d::IdentityKey& key, std::uint8_t salt_byte) {
        d::PairingStart s{};
        s.probe = {1, 2, 3, 4};
        s.peer_salt.fill(salt_byte);
        s.peer_token = d::reply_token(key, s.probe, s.peer_salt);
        return s;
    };
    // The guard on its own: an attempt that reached another key ends and never settles.
    {
        d::DiscoveryPairingGuard guard;
        guard.begin(start_for(key_b, 0x30));
        CHECK(guard.active() && guard.reached_other_key(key_c) && !guard.reached_other_key(key_b));
        CHECK(!guard.key_allowed(key_c) && !guard.settle(key_c));
        guard.end();
        CHECK(!guard.active() && !guard.settle(key_b) && !guard.settle(key_c));
        guard.begin(start_for(key_b, 0x30));
        CHECK(guard.settle(key_b) && !guard.settle(key_b));  // once
        guard.begin(std::nullopt);  // a plain code pairing: nothing to check, nothing to settle
        CHECK(guard.key_allowed(key_c) && !guard.reached_other_key(key_c) && !guard.settle(key_c));
        ++groups;
    }
    {
        // I-511: only a start again nobody has answered is given up, after
        // kAgainUnansweredMs; a first chat waits for the person as before.
        constexpr auto wait = d::DiscoveryPairingGuard::kAgainUnansweredMs;
        d::DiscoveryPairingGuard guard;
        auto start = start_for(key_b, 0x30);
        guard.begin(start, 1000);
        CHECK(!guard.gave_up(false, 1000 + 10 * wait));
        start.again = true;
        guard.begin(start, 1000);
        CHECK(!guard.gave_up(false, 1000 + wait - 1) && !guard.gave_up(false, 0));
        CHECK(guard.gave_up(false, 1000 + wait) && !guard.gave_up(true, 1000 + 10 * wait));
        guard.begin(std::nullopt, 1000);
        CHECK(!guard.gave_up(false, 1000 + 10 * wait));
        ++groups;
    }
    enum class Case { right, wrong, forged };
    std::vector<std::pair<Case, d::IdentityKey>> cases{{Case::right, key_b}};
    {
        auto inverted = key_b;
        for (auto& byte : inverted) byte = static_cast<std::uint8_t>(~byte);
        d::IdentityKey pattern{};
        for (std::size_t i = 0; i < pattern.size(); ++i) pattern[i] = static_cast<std::uint8_t>(i * 37 + 11);
        auto flipped = key_b;
        flipped[5] ^= 0x40;
        for (const auto& wrong : {flipped, inverted, pattern, key_a, key_c}) cases.push_back({Case::wrong, wrong});
    }
    cases.push_back({Case::forged, key_b});
    for (const auto& one : cases) {
        const auto kind = one.first;
        const auto& picked = one.second;
        // The forged case: the peer is the third board; the air rewrites its
        // candidate to carry the picked board's key.
        Board a(InvitationRole::initiator, 1, 100, true),
            b(InvitationRole::responder, kind == Case::forged ? 83 : 81, 50100, true);
        Limits limits{};
        limits.direct_completion = true;
        d::DiscoveryPairingGuard guard_a, guard_b;
        guard_a.begin(start_for(picked, 0x31));
        guard_b.begin(start_for(key_a, 0x32));
        unsigned dropped = 0, settled = 0;
        const auto filter = [&dropped](d::DiscoveryPairingGuard& guard) {
            return [&dropped, &guard](const std::uint8_t* bytes, std::size_t size) {
                pairing::Frame frame{};
                if (pairing::decode(bytes, size, 123456, frame, pairing::kDirectCompletionVersion) !=
                    pairing::DecodeResult::ok) return true;
                const bool allowed = guard.frame_allowed(frame);
                if (!allowed) ++dropped;
                return allowed;
            };
        };
        a.frame_filter = filter(guard_a);
        b.frame_filter = filter(guard_b);
        if (kind == Case::forged) {
            a.frame_rewrite = [&key_b](std::uint8_t* bytes, std::size_t size) {
                pairing::Frame frame{};
                if (pairing::decode(bytes, size, 123456, frame, pairing::kDirectCompletionVersion) !=
                        pairing::DecodeResult::ok || frame.type != pairing::FrameType::candidate) return;
                std::copy(key_b.begin(), key_b.end(), bytes + pairing::kHeaderBytes + d::kCandidateKeyOffset);
            };
        }
        bool voted = false, ended = false;
        std::optional<d::IdentityKey> reached;
        const auto result = drive(a, b, -1, -1, 123456, TailFault::none, limits, false, [&](auto) {
            const auto ra = a.session->direct_reviewed();
            // As the runtime: an attempt that reached another key ends at once.
            if (ra && guard_a.reached_other_key(ra->peer)) {
                guard_a.end();
                ended = true;
            }
            if (voted) return;
            const auto rb = b.session->direct_reviewed();
            if (!ra || !rb || ended) return;
            // The end check: each side only shows and commits the picked key.
            CHECK(guard_a.key_allowed(ra->peer) && guard_b.key_allowed(rb->peer));
            CHECK(a.session->commit_direct_vote(*ra) && b.session->commit_direct_vote(*rb));
            reached = ra->peer;
            voted = true;
        });
        // As the runtime at a paired outcome: settle by the key the pairing reached, once.
        if (result.a == Outcome::paired && reached) {
            if (guard_a.settle(*reached)) ++settled;
            CHECK(!guard_a.settle(*reached));
        }
        if (kind == Case::right) {
            CHECK(voted && dropped == 0 && !ended && settled == 1);
            CHECK(result.a == Outcome::paired && result.b == Outcome::paired);
        } else {
            if (kind == Case::wrong) CHECK(dropped > 0);
            if (kind == Case::forged) CHECK(dropped == 0);  // the copy carries the picked key
            CHECK(!voted && settled == 0);
            CHECK(result.a != Outcome::paired);
            const auto ra = a.session->direct_reviewed();
            CHECK(!ra || !guard_a.key_allowed(ra->peer) || ended);
        }
        ++groups;
    }
    return groups;
}
}  // namespace pairing_adapter_test

int main(int argc, char** argv) {
    // Named regressions allow each current one-sided outcome to be observed
    // independently while the completion protocol is under implementation.
    if (argc == 2) {
        const std::string name = argv[1];
        if (name == "vote-deadline" || name == "journal-mismatch" || name == "pending-entrypoints") {
            unsigned count = 0;
            if (name == "vote-deadline") count = pairing_adapter_test::test_vote_deadline_reservation();
            if (name == "journal-mismatch") count = pairing_adapter_test::test_recovery_rejects_other_transaction_journal();
            if (name == "pending-entrypoints") count = pairing_adapter_test::test_pending_pairing_blocks_retained_entrypoints();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if(name=="m1-aborted") {
            const auto count=pairing_adapter_test::test_recovery_rejects_aborted_public_state();
            std::cout << "PASS " << count << " pairing session adapter groups\n";return 0;
        }
        if(name=="m1-corrupt" || name=="m1-foreign") {
            const auto count=pairing_adapter_test::test_recovery_rejects_mixed_public_bank(name=="m1-foreign");
            std::cout << "PASS " << count << " pairing session adapter groups\n";return 0;
        }
        if (name == "direct-decline") {
            const auto count = pairing_adapter_test::test_direct_decline();
            std::cout << "PASS " << count << " direct pairing session adapter groups\n";
            return 0;
        }
        if (name == "code-proof") {
            const auto count = pairing_adapter_test::test_code_proof();
            std::cout << "PASS " << count << " code proof pairing session adapter groups\n";
            return 0;
        }
        if (name == "direct-consent") {
            const auto count = pairing_adapter_test::test_direct_pairing_consent();
            std::cout << "PASS " << count << " direct pairing session adapter groups\n";
            return 0;
        }
        if (name == "real-approvers") {
            const auto count = pairing_adapter_test::test_real_approvers_through_the_review() +
                pairing_adapter_test::test_real_approvers_through_the_review(true);
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "approvals-apart") {
            const auto count = pairing_adapter_test::test_board_pair_phone_approvals_apart();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "launch-gate") {
            const auto count = pairing_adapter_test::test_real_session_queued_launch_gates();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "result-projection") {
            const auto count = pairing_adapter_test::test_failed_recovery_does_not_publish_saved_result();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "abort-recovery") {
            const auto count = pairing_adapter_test::test_abort_recovery_and_new_attempt();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "staged") {
            const auto count = pairing_adapter_test::test_recoverable_tail(true) +
                               pairing_adapter_test::test_staged_commit_interruption();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "recovery" || name == "recovery-freshness") {
            const auto count = name == "recovery" ? pairing_adapter_test::test_recoverable_tail() :
                                                   pairing_adapter_test::test_recovery_freshness();
            std::cout << "PASS " << count << " pairing session adapter groups\n";
            return 0;
        }
        if (name == "late-confirm-a" || name == "late-confirm-b") {
            const bool a_late = name == "late-confirm-a";
            const auto deadline = opentrail::protocol::pairing::Limits{}.attempt_limit_ms;
            const auto r = pairing_adapter_test::run(-1, -1, 123456,
                pairing_adapter_test::TailFault::none, a_late ? deadline : 0, a_late ? 0 : deadline);
            CHECK(!r.ready_a && !r.ready_b);
            CHECK((a_late ? r.approvals_a : r.approvals_b) == 3);  // the late approval confirms nothing
            std::cout << "PASS 1 pairing session adapter groups\n";
            return 0;
        }
        const auto fault = name == "save-failure" ? pairing_adapter_test::TailFault::save_failure :
                           name == "withdrawal" ? pairing_adapter_test::TailFault::withdrawal :
                           pairing_adapter_test::TailFault::final_loss;
        CHECK(name == "save-failure" || name == "withdrawal" || name == "final-loss");
        const auto r = pairing_adapter_test::run(-1, -1, 123456, fault);
        CHECK(r.fault_fired);
        std::cout << name << " ready=" << r.ready_a << '/' << r.ready_b << '\n';
        CHECK(!r.ready_a && !r.ready_b);
        std::cout << "PASS 1 pairing session adapter groups\n";
        return 0;
    }
    using namespace pairing_adapter_test;
    unsigned groups = 0;
    {
        // Real sessions pair over the simulated link: own key, peer key and
        // transcript each take one phone approval on each board.
        const auto r = run();
        CHECK(r.a == Outcome::paired && r.b == Outcome::paired);
        CHECK(r.ready_a && r.ready_b);
        CHECK(r.approvals_a == 3 && r.approvals_b == 3);
        CHECK(r.frames_a == 12 && r.frames_b == 9);
        CHECK(r.completion_a.phase == PairingCompletionPhase::peer_confirmed);
        CHECK(r.completion_b.phase == PairingCompletionPhase::peer_confirmed);
        CHECK(r.completion_a.transaction == r.completion_b.transaction);
        CHECK(invitation_detail::nonzero(r.completion_a.peer) && invitation_detail::nonzero(r.completion_b.peer));
        ++groups;
    }
    {
        // A lost frame early (A's candidate) and late (B's last control).
        const auto early = run(0, -1);
        CHECK(early.a == Outcome::paired && early.b == Outcome::paired);
        const auto late = run(-1, 7);
        CHECK(late.a == Outcome::paired && late.b == Outcome::paired);
        ++groups;
    }
    {
        // A board with a different code never hears the other: no pairing.
        const auto r = run(-1, -1, 654321);
        CHECK(r.a == Outcome::failed && r.b == Outcome::failed);
        ++groups;
    }
    {
        // Review of I-057: time left is bounded by the original phone request the
        // board still enforces, which can end before the session's own copy.
        Board a(InvitationRole::initiator, 1, 100);
        std::uint64_t plain = 0, bounded = 0;
        CHECK(a.adapter->remaining_ms(0, plain));
        PairingSessionAdapter outer(*a.session, 100 + 50000);
        CHECK(outer.remaining_ms(0, bounded));
        CHECK(bounded == 50000 && plain > bounded);
        a.authority.value.now_ms = 100 + 60000;
        CHECK(outer.remaining_ms(0, bounded) && bounded == 0);
        std::uint64_t later = 0;
        CHECK(a.adapter->remaining_ms(0, later) && later == plain - 60000);
        ++groups;
    }
    {
        // Session reconstruction releases volatile state and keeps the same
        // identity, journal, binding, boot and generation media for recovery.
        Board a(InvitationRole::initiator, 1, 100);
        const auto identity = persistent_bytes(a.identity);
        const auto journal = persistent_bytes(a.journal);
        const auto binding = persistent_bytes(a.binding);
        const auto boot = persistent_bytes(a.boot);
        const auto completion = persistent_bytes(a.completion);
        const auto generation = persistent_bytes(a.backend.at(0, EvaluationNamespace::membership));
        a.reconstruct(171);
        CHECK(persistent_bytes(a.identity) == identity && persistent_bytes(a.journal) == journal);
        CHECK(persistent_bytes(a.binding) == binding && persistent_bytes(a.boot) == boot);
        CHECK(persistent_bytes(a.completion) == completion);
        CHECK(persistent_bytes(a.backend.at(0, EvaluationNamespace::membership)) == generation);
        CHECK(!a.device.bound && a.session->secrets_cleared());
        ++groups;
    }
    for (const bool a_late : {false, true}) {
        // The simulated person approves the transcript only once the original
        // request has expired (D-271: that late approval is still given, on
        // the code page still shown). It confirms nothing, and the peer's
        // confirmation is insufficient.
        const auto deadline = Limits{}.attempt_limit_ms;
        const auto r = run(-1, -1, 123456, TailFault::none, a_late ? deadline : 0, a_late ? 0 : deadline);
        CHECK(!r.ready_a && !r.ready_b);
        CHECK((a_late ? r.approvals_a : r.approvals_b) == 3);
        ++groups;
    }
    for (const auto fault : {TailFault::save_failure, TailFault::withdrawal, TailFault::final_loss}) {
        const auto r = run(-1, -1, 123456, fault);
        CHECK(r.fault_fired);
        CHECK(!r.ready_a && !r.ready_b);
        ++groups;
    }
    {
        // I-255: staged saves pair exactly as one-call saves do.
        Board a(InvitationRole::initiator, 1, 100), b(InvitationRole::responder, 81, 50100);
        stage(a, b, true);
        Limits paced{};
        paced.one_step_per_service = true;
        const auto r = drive(a, b, -1, -1, 123456, TailFault::none, paced);
        CHECK(r.a == Outcome::paired && r.b == Outcome::paired && r.ready_a && r.ready_b);
        CHECK(r.approvals_a == 3 && r.approvals_b == 3 && r.frames_a == 12 && r.frames_b == 9);
        CHECK(r.completion_a.phase == PairingCompletionPhase::peer_confirmed);
        CHECK(r.completion_b.phase == PairingCompletionPhase::peer_confirmed);
        CHECK(r.completion_a.transaction == r.completion_b.transaction);
        ++groups;
    }
    groups += test_direct_pairing_consent();
    groups += test_direct_decline();
    groups += test_code_proof();
    groups += test_people_nearby_starts_keep_to_the_picked_key();
    groups += test_real_approvers_through_the_review();
    groups += test_real_approvers_through_the_review(true);
    groups += test_board_pair_phone_approvals_apart();
    groups += test_recoverable_tail();
    groups += test_recoverable_tail(true);
    groups += test_staged_commit_interruption();
    groups += test_recovery_freshness();
    groups += test_abort_recovery_and_new_attempt();
    groups += test_vote_deadline_reservation();
    groups += test_initial_descriptor_save_failure();
    groups += test_repeated_descriptor_save_failure();
    groups += test_recovery_rejects_other_transaction_journal();
    groups += test_recovery_rejects_mixed_public_bank(false);
    groups += test_recovery_rejects_mixed_public_bank(true);
    groups += test_recovery_rejects_aborted_public_state();
    groups += test_pending_pairing_blocks_retained_entrypoints();
    groups += test_failed_recovery_does_not_publish_saved_result();
    groups += test_real_session_queued_launch_gates();
    std::cout << "PASS " << groups << " pairing session adapter groups\n";
    return 0;
}
#endif
