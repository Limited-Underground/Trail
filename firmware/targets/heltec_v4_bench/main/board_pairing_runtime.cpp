#include "board_pairing_runtime.hpp"
#include "board_pairing_result.hpp"

#include "companion_nimble_gatt.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "heltec_enrollment_identity_owner.hpp"
#include "opentrail/pairing_recovery_route.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr char kTag[] = "pairing";
}  // namespace

bool BoardPairingRuntime::same_request(const companion::SelectedEnrollmentRequest& a,
                                       const companion::SelectedEnrollmentRequest& r) {
    return r.connection_handle == a.connection_handle &&
           r.delivery_token == a.delivery_token && r.exchange_id == a.exchange_id &&
           r.admitted_ms == a.admitted_ms && r.deadline_ms == a.deadline_ms &&
           r.role == a.role && r.pairing_code == a.pairing_code &&
           r.authority.transport_generation == a.authority.transport_generation &&
           r.authority.session_nonce == a.authority.session_nonce;
}

bool BoardPairingRuntime::same_phone_request(const companion::SelectedEnrollmentRequest& r) const {
    return have_phone_ && same_request(phone_, r);
}

// The session's only authority source: a fresh, locked GATT snapshot, valid
// only while the very phone request this attempt started from is still pending.
// F9: for a direct attempt, the consent owner's pending request governs instead.
companion::DeviceNameAuthority BoardPairingRuntime::current() noexcept {
    companion::SelectedEnrollmentRequest phone{};
    companion::DeviceNameAuthority authority{};
    bool pending = false;
    if (direct_) {
        phone = phone_;
        if (direct_source_ != nullptr) authority = direct_source_->authority(phone_);
        pending = authority.phase == companion::DeviceNamePhase::connected;
    } else {
        pending = companion_pairing_request_snapshot(phone, authority);
    }
    if (authority.now_ms < last_ms_ && clock_seen_) return {};
    clock_seen_ = true;
    last_ms_ = authority.now_ms;
    if (!pending || !same_phone_request(phone)) {
        authority.phase = companion::DeviceNamePhase::unavailable;
    }
    return authority;
}

bool BoardPairingRuntime::start(const companion::SelectedEnrollmentRequest& phone, std::uint64_t now_ms) {
    using security_evaluation::InvitationRole;
    phone_ = phone;
    have_phone_ = true;
    successful_start_ = false;
    saw_peer_ = false;
    sent_any_ = false;
    failure_reason_ = companion::CompanionPairingReason::unavailable;
    if (!companion_pairing_result_claim(phone_)) return false;
    const auto authority = current();
    if (authority.phase != companion::DeviceNamePhase::connected) {
        ESP_LOGW(kTag, "start refused: phone not connected");
        return false;
    }
    // Mirror the exact phone request in this task's owner. Its window is never
    // longer in effect: every tick re-reads the phone's request.
    if (request_.admit(authority, phone.connection_handle, phone.delivery_token, phone.exchange_id,
                       phone.role, phone.pairing_code) != companion::SelectedEnrollmentRequestResult::admitted) {
        ESP_LOGW(kTag, "start refused: phone request not admitted");
        return false;
    }
    if (!mount_storage()) {
        ESP_LOGW(kTag, "start refused: pairing storage not ready");
        failure_reason_ = companion::CompanionPairingReason::storage;
        return false;
    }
    storage_->reset_read_stats();  // I-066: log this attempt's storage cost at its end
    // The session becomes the only owner of the board identity (ot_identity_v1).
    targets::heltec_v4_bench::hand_off_retained_enrollment_identity();
    identity_.emplace();
    device_.emplace(pair_input_);  // D-271: the phone approves the PEER ID page
    companion::DeviceNameAuthoritySource& authority_source = *this;  // private base
    session_.emplace(request_, authority_source, *device_, random_, *identity_,
                     storage_->external(PairingNvsStorage::Store::journal),
                     storage_->external(PairingNvsStorage::Store::binding), *storage_,
                     PairingNvsStorage::kCapacity, kClockDomain,
                     &storage_->external(PairingNvsStorage::Store::boot), nullptr,
                     &storage_->external(PairingNvsStorage::Store::completion), &*storage_);
    // D-110: board pairing signs and expects the longer invitation window.
    if (!session_->set_invitation_window(security_evaluation::kBoardPairingInvitationWindowMs)) {
        ESP_LOGW(kTag, "start refused: invitation window");
        return false;
    }
    const bool initiator = phone.role == companion::CompanionEnrollmentRole::initiator;
    // An interrupted decision is recovered in its original generation. A
    // terminal negative decision is retained before a fresh attempt starts.
    if (!session_->start_pairing(initiator ? InvitationRole::initiator : InvitationRole::responder,
                         phone.pairing_code)) {
        // I-055: name the exact check. 1 repeated, 2 no_request, 3 invalid_setup,
        // 4 retained_preflight, 5 journal_not_empty, 6 retained_records,
        // 7 stale_request, 8 identity, 9 generations, 10 other. For 9, allocator=
        // 1 setup, 2 ledger_init, 3 ledger_read, 4 capacity, 5 stale, 6 ledger_write,
        // 7 destination_read, 8 destination_not_blank, 9 failed_state (I-058).
        ESP_LOGW(kTag, "start refused: session reason=%u allocator=%u",
                 static_cast<unsigned>(session_->start_refusal()),
                 static_cast<unsigned>(session_->generation_failure()));
        return false;
    }
    // The original phone request governs every tick; its deadline bounds the
    // final exchange too (review of I-057).
    adapter_.emplace(*session_, phone.deadline_ms);
    adapter_->stage_saves(true);  // I-255: one durable save per service call
    protocol::pairing::Limits limits{};
    limits.peer_confirmed_completion = true;
    limits.recovery_completion = adapter_->recovery_mode();
    limits.one_step_per_service = true;  // I-255: the main task answers the phone between saves
    coordinator_.emplace(*adapter_, initiator, phone.pairing_code, limits);
    successful_start_ = coordinator_->begin(now_ms);
    return successful_start_;
}

bool BoardPairingRuntime::mount_storage() {
    if (phase_ == Phase::closed) return false;
    if (!storage_) {
        storage_.emplace();
        if (!storage_->ready() || !register_pairing_storage(&*storage_)) {
            storage_.reset();
            return false;
        }
    }
    return storage_->ready();
}

PairingNvsStorage* BoardPairingRuntime::shared_storage() {
    return mount_storage() ? &*storage_ : nullptr;
}

bool BoardPairingRuntime::start_direct(const companion::SelectedEnrollmentRequest& phone, std::size_t slot,
                                       std::uint64_t now_ms) {
    using security_evaluation::InvitationRole;
    phone_ = phone;
    have_phone_ = true;
    direct_ = true;
    direct_slot_ = slot;
    direct_done_.reset();
    direct_failed_.reset();
    direct_declined_.reset();
    peer_declined_ = false;
    code_outcome_.reset();
    by_code_ = !phone.people_nearby;
    old_board_heard_ = false;
    discovery_.begin(direct_source_ != nullptr ? direct_source_->discovery_start(phone) : std::nullopt, now_ms);
    if (discovery_.active()) ESP_LOGI(kTag, "direct start from people nearby: candidates checked against the picked key");
    successful_start_ = false;
    saw_peer_ = false;
    sent_any_ = false;
    failure_reason_ = companion::CompanionPairingReason::unavailable;
    auto* scope = direct_source_ != nullptr ? direct_source_->scope(slot) : nullptr;
    const auto authority = current();
    if (scope == nullptr || authority.phase != companion::DeviceNamePhase::connected) {
        ESP_LOGW(kTag, "direct start refused: request or scope unavailable");
        return false;
    }
    if (request_.admit(authority, phone.connection_handle, phone.delivery_token, phone.exchange_id,
                       phone.role, phone.pairing_code) != companion::SelectedEnrollmentRequestResult::admitted) {
        ESP_LOGW(kTag, "direct start refused: request not admitted");
        return false;
    }
    direct_storage_ = &scope->storage();
    direct_storage_->reset_stats();  // I-255: this attempt's storage costs, logged at its end
    // The session becomes the only owner of the board identity, as for board pairing.
    targets::heltec_v4_bench::hand_off_retained_enrollment_identity();
    identity_.emplace();
    device_.emplace(direct_input_);  // D-271: each phone accepts the binding (direct_consent)
    companion::DeviceNameAuthoritySource& authority_source = *this;  // private base
    // The conversation's own scope holds every pairing record of this attempt.
    session_.emplace(request_, authority_source, *device_, random_, *identity_,
                     scope->external(PairingNvsStorage::Store::journal),
                     scope->external(PairingNvsStorage::Store::binding), *scope,
                     scope->archive_capacity(), kDirectClockDomain,
                     &scope->external(PairingNvsStorage::Store::boot), nullptr,
                     &scope->external(PairingNvsStorage::Store::completion), scope);
    if (!session_->set_invitation_window(security_evaluation::kBoardPairingInvitationWindowMs)) {
        ESP_LOGW(kTag, "direct start refused: invitation window");
        return false;
    }
    const bool initiator = phone.role == companion::CompanionEnrollmentRole::initiator;
    // I-539: the code never goes on air; frames carry a random attempt number.
    std::array<std::uint8_t, 3> attempt{};
    if (by_code_) {
        const auto filled = random_.fill(attempt.data(), attempt.size());
        if (!session_->require_code_proof() || !filled.ok() || filled.bytes_written != attempt.size()) {
            ESP_LOGW(kTag, "direct start refused: no secure random bytes for the code proof");
            return false;
        }
    }
    if (!session_->start_direct_pairing(initiator ? InvitationRole::initiator : InvitationRole::responder,
                                        phone.pairing_code)) {
        ESP_LOGW(kTag, "direct start refused: session reason=%u allocator=%u",
                 static_cast<unsigned>(session_->start_refusal()),
                 static_cast<unsigned>(session_->generation_failure()));
        return false;
    }
    adapter_.emplace(*session_, phone.deadline_ms);
    adapter_->stage_saves(true);  // I-255: one durable save per service call
    protocol::pairing::Limits limits{};
    limits.peer_confirmed_completion = true;
    limits.direct_completion = true;
    limits.code_proof = by_code_;
    limits.one_step_per_service = true;  // I-255: the main task answers the phone between saves
    const std::uint32_t attempt_number = attempt[0] | (std::uint32_t{attempt[1]} << 8) | (std::uint32_t{attempt[2]} << 16);
    coordinator_.emplace(*adapter_, initiator, by_code_ ? attempt_number : phone.pairing_code, limits);
    successful_start_ = coordinator_->begin(now_ms);
    return successful_start_;
}

std::optional<BoardPairingRuntime::DirectEvidence> BoardPairingRuntime::direct_reviewed(
    const companion::SelectedEnrollmentRequest& r) const {
    if (direct_done_ && same_request(direct_done_->request, r)) return direct_done_->evidence;
    if (!same_direct(r) || !session_ || busy_) return std::nullopt;
    const auto reviewed = session_->direct_reviewed();
    // A people-nearby attempt never shows the phone a peer it did not pick.
    if (reviewed && !discovery_.key_allowed(reviewed->peer)) return std::nullopt;
    if (by_code_ && old_board_heard_) return std::nullopt;  // I-539: the code was on air in the clear
    return reviewed;
}

bool BoardPairingRuntime::commit_direct_vote(const companion::SelectedEnrollmentRequest& r,
                                             const DirectEvidence& evidence) {
    if (direct_done_ && same_request(direct_done_->request, r)) return direct_done_->evidence == evidence;
    // DESIGN.md 3.3 "at the end": nothing is committed unless the key the
    // handshake reached is the one picked.
    if (!discovery_.key_allowed(evidence.peer)) return false;
    if (by_code_ && old_board_heard_) return false;
    return same_direct(r) && session_ && !busy_ && session_->commit_direct_vote(evidence);
}

bool BoardPairingRuntime::direct_peer_committed(const companion::SelectedEnrollmentRequest& r,
                                                const DirectEvidence& evidence) const {
    if (direct_done_ && same_request(direct_done_->request, r)) return direct_done_->evidence == evidence;
    return same_direct(r) && session_ && !busy_ && session_->direct_peer_committed(evidence);
}

bool BoardPairingRuntime::direct_failed(const companion::SelectedEnrollmentRequest& r) const {
    return direct_failed_ && same_request(*direct_failed_, r);
}

bool BoardPairingRuntime::decline_direct(const companion::SelectedEnrollmentRequest& r) {
    if (!same_direct(r) || phase_ != Phase::running || lingering_ || !session_ || busy_ || !coordinator_) return false;
    const auto reviewed = session_->direct_reviewed();
    if (!reviewed || !session_->decline_direct_vote(*reviewed)) return false;
    ESP_LOGI(kTag, "direct attempt declined here; the other board is told");
    return true;
}

bool BoardPairingRuntime::direct_declined(const companion::SelectedEnrollmentRequest& r) const {
    return direct_declined_ && same_request(*direct_declined_, r);
}

companion::DirectCodeOutcome BoardPairingRuntime::direct_code_outcome(
    const companion::SelectedEnrollmentRequest& r) const {
    if (code_outcome_ && same_request(code_outcome_->request, r)) return code_outcome_->outcome;
    return same_direct(r) && by_code_ && old_board_heard_
        ? companion::DirectCodeOutcome::other_needs_update : companion::DirectCodeOutcome::none;
}

void BoardPairingRuntime::cancel_direct(const companion::SelectedEnrollmentRequest& r) {
    if (code_outcome_ && same_request(code_outcome_->request, r)) code_outcome_.reset();
    if (direct_done_ && same_request(direct_done_->request, r)) direct_done_.reset();
    if (direct_failed_ && same_request(*direct_failed_, r)) direct_failed_.reset();
    if (direct_declined_ && same_request(*direct_declined_, r)) direct_declined_.reset();
    if (!same_direct(r) || (phase_ != Phase::running && !lingering_)) return;
    // Never re-enter a running service tick; the next tick ends the attempt.
    direct_cancel_requested_ = true;
}

void BoardPairingRuntime::publish_result(companion::CompanionPairingState fallback,
                                        companion::CompanionPairingReason reason) {
    if (direct_) return;  // a conversation's progress is read through OTDC
    const auto record = session_ ? session_->pairing_completion() :
                                  security_evaluation::PairingCompletionSnapshot{};
    const auto projection = project_board_pairing_result(
        record, successful_start_, session_ && session_->pairing_archive_recovery(), fallback, reason);
    companion_pairing_result_publish(phone_, projection.state, projection.reason, projection.peer_short_id);
}

void BoardPairingRuntime::end(Phase result) {
    ended_in_service_ = true;
    const auto end_started_us = esp_timer_get_time();
    if (phone_wait_logged_) {
        ESP_LOGI(kTag, "phone approval wait over: attempt ended");
        phone_wait_logged_ = false;
    }
    if (have_phone_ && !direct_ && result == Phase::failed) {
        const auto state = failure_reason_ == companion::CompanionPairingReason::request_ended
            ? companion::CompanionPairingState::cancelled : companion::CompanionPairingState::failed;
        publish_result(state, failure_reason_);
    }
    if (identity_) {
        // I-068: identity reads served from RAM, and reads that went to NVS.
        const auto s = identity_->read_stats();
        ESP_LOGI(kTag, "identity reads this attempt: cache=%lu nvs=%lu",
                 static_cast<unsigned long>(s.cache_hits), static_cast<unsigned long>(s.nvs_reads));
    }
    if (storage_) {
        // I-066: how many slot reads the RAM cache served, and what reached NVS.
        const auto s = storage_->read_stats();
        ESP_LOGI(kTag, "storage this attempt: reads cache=%lu nvs=%lu nvs_ms=%lu budget_checks=%lu budget_ms=%lu",
                 static_cast<unsigned long>(s.cache_hits), static_cast<unsigned long>(s.nvs_reads),
                 static_cast<unsigned long>(s.nvs_read_ms), static_cast<unsigned long>(s.budget_checks),
                 static_cast<unsigned long>(s.budget_ms));
        // I-418: the pairing namespace's count kept in RAM, against a fresh scan.
        const bool counted = storage_->audit_entries();
        ESP_LOGI(kTag, "pairing entries kept count %s scans=%lu", counted ? "matches" : "DIFFERS (count dropped, rescans)",
                 static_cast<unsigned long>(PairingNvsStorage::entry_scans()));
    }
    if (direct_ && direct_storage_ != nullptr) {
        // I-255: what this direct attempt's saves cost on the main task.
        const auto s = direct_storage_->stats();
        ESP_LOGI(kTag, "direct storage this attempt: reads cache=%lu nvs=%lu nvs_ms=%lu writes=%lu write_ms=%lu "
                 "scans=%lu scan_ms=%lu",
                 static_cast<unsigned long>(s.cache_hits), static_cast<unsigned long>(s.nvs_reads),
                 static_cast<unsigned long>(s.nvs_read_ms), static_cast<unsigned long>(s.writes),
                 static_cast<unsigned long>(s.write_ms), static_cast<unsigned long>(s.scans),
                 static_cast<unsigned long>(s.scan_ms));
    }
    direct_storage_ = nullptr;
    if (direct_ && by_code_) {
        // I-539: every attempt in which the other board could test a code and
        // did not prove the right one counts, also when it just went away or
        // the phone cancelled.
        if (session_ && session_->code_guess_spent()) {
            code_attempts_.spent(last_ms_);
            ESP_LOGW(kTag, "the other board did not prove the code; chats by code allowed=%u",
                     static_cast<unsigned>(code_attempts_.allowed(last_ms_)));
        }
        if (result == Phase::failed && !direct_cancel_requested_) {
            const auto outcome = coordinator_ && coordinator_->reason() == protocol::pairing::FailReason::wrong_code
                ? companion::DirectCodeOutcome::wrong_code : direct_code_outcome(phone_);
            if (outcome != companion::DirectCodeOutcome::none) code_outcome_ = CodeOutcome{phone_, outcome};
        }
    }
    by_code_ = false;
    lingering_ = false;
    coordinator_.reset();
    adapter_.reset();
    if (session_) {
        const bool closed = session_->close();
        const bool quiet = session_->quiescent();
        if (!closed || !quiet) ESP_LOGW(kTag, "session close=%u quiescent=%u", closed, quiet);
    }
    const auto close_started_us = esp_timer_get_time();
    session_.reset();
    const auto close_us = esp_timer_get_time() - close_started_us;
    successful_start_ = false;
    device_.reset();
    identity_.reset();
    if (request_.pending()) (void)request_.cancel_exact(request_.request());
    if (have_phone_ && !direct_) companion_pairing_request_complete(phone_);
    // A direct attempt ends idle: it is not a retained board pair, so the
    // retained-pair messaging owner never starts from it (D-232).
    if (phase_ != Phase::closed) phase_ = direct_ && result == Phase::paired ? Phase::idle : result;
    // The phone's next poll learns that this exact attempt ended (D-271 bench).
    if (direct_ && result == Phase::failed && !direct_cancel_requested_) direct_failed_ = phone_;
    if (direct_ && result == Phase::failed && peer_declined_) direct_declined_ = phone_;
    peer_declined_ = false;
    direct_ = false;
    direct_cancel_requested_ = false;
    discovery_.end();
    // I-418: what ending the attempt cost on the main task.
    ESP_LOGI(kTag, "attempt end took %lu ms (session close %lu ms)",
             static_cast<unsigned long>((esp_timer_get_time() - end_started_us) / 1000),
             static_cast<unsigned long>(close_us / 1000));
}

void BoardPairingRuntime::service(std::uint64_t now_ms, bool radio_ready,
                                  protocol::pairing::FrameBuffer& out, std::size_t& out_size) {
    out_size = 0;
    ended_in_service_ = false;
    if (busy_ || phase_ == Phase::closed) return;
    busy_ = true;
    if (direct_cancel_requested_ && direct_) {
        ESP_LOGI(kTag, "direct attempt cancelled by the phone");
        failure_reason_ = companion::CompanionPairingReason::request_ended;
        end(lingering_ ? Phase::paired : Phase::failed);
        busy_ = false;
        return;
    }
    if (lingering_) {
        // Answer the peer's repeats only; the session is already committed.
        const auto linger_started_us = esp_timer_get_time();
        if (now_ms >= linger_until_ms_ || !coordinator_) {
            end(Phase::paired);
        } else {
            (void)coordinator_->service(now_ms, out, out_size);
            // I-419: the peer needs nothing more (it sent the last frame, or
            // it has been quiet past its repeats): the chat may take the radio.
            if (out_size == 0 && coordinator_->linger_done(now_ms)) {
                ESP_LOGI(kTag, "paired; the other board needs nothing more, linger ended after %llu ms",
                         static_cast<unsigned long long>(now_ms + kLingerMs - linger_until_ms_));
                end(Phase::paired);
            }
        }
        const auto linger_ms = static_cast<unsigned long>((esp_timer_get_time() - linger_started_us) / 1000);
        if (linger_ms >= 200) ESP_LOGW(kTag, "service took %lu ms while answering the peer", linger_ms);
        busy_ = false;
        return;
    }
    if (phase_ != Phase::running) {
        companion::SelectedEnrollmentRequest phone{};
        companion::DeviceNameAuthority authority{};
        // One attempt per admitted product request; never restart the same one.
        if (radio_ready && companion_pairing_request_snapshot(phone, authority) &&
            phone.product_pairing() && !same_phone_request(phone)) {
            if (direct_source_ != nullptr) direct_source_->release_radio();
            phase_ = Phase::running;
            ESP_LOGI(kTag, "start role=%u", static_cast<unsigned>(phone.role));
            if (!start(phone, now_ms)) {
                ESP_LOGW(kTag, "start refused");
                end(Phase::failed);
            }
        }
    }
    if (phase_ != Phase::running && radio_ready && direct_source_ != nullptr) {
        companion::SelectedEnrollmentRequest direct{};
        std::size_t slot = 0;
        if (direct_source_->pending_start(direct, slot)) {
            phase_ = Phase::running;
            ESP_LOGI(kTag, "direct start role=%u slot=%u", static_cast<unsigned>(direct.role),
                     static_cast<unsigned>(slot));
            if (!start_direct(direct, slot, now_ms)) end(Phase::failed);
        }
    }
    if (phase_ == Phase::running && coordinator_) {
        // The phone's request governs every tick (review R2A-3).
        if (current().phase != companion::DeviceNamePhase::connected) {
            ESP_LOGW(kTag, "phone request ended at step=%u", static_cast<unsigned>(coordinator_->step()));
            failure_reason_ = last_ms_ >= phone_.deadline_ms
                ? companion::CompanionPairingReason::timed_out
                : companion::CompanionPairingReason::request_ended;
            if (failure_reason_ == companion::CompanionPairingReason::timed_out &&
                sent_any_ && !saw_peer_) failure_reason_ = companion::CompanionPairingReason::no_reply;
            end(Phase::failed);
            busy_ = false;
            return;
        }
        // A running attempt never waits out a transmit hold (the saved region no
        // longer allows transmit): near the end of the window, a held final
        // exchange can leave one board paired (reviews of I-057; I-059).
        if (!radio_ready) {
            ESP_LOGW(kTag, "transmit no longer allowed at step=%u; attempt ended",
                     static_cast<unsigned>(coordinator_->step()));
            failure_reason_ = companion::CompanionPairingReason::radio_unavailable;
            end(Phase::failed);
            busy_ = false;
            return;
        }
        // I-511: nobody answers this start again: the chat radio opens again.
        if (direct_) {
            if (const auto start = discovery_.gave_up(saw_peer_, now_ms)) {
                ESP_LOGW(kTag, "start again: the other board did not answer; attempt ended");
                failure_reason_ = companion::CompanionPairingReason::no_reply;
                if (direct_source_ != nullptr) direct_source_->discovery_unanswered(*start, now_ms);
                end(Phase::failed);
                busy_ = false;
                return;
            }
        }
        const auto step_before = coordinator_->step();
        const auto started_us = esp_timer_get_time();
        (void)coordinator_->service(now_ms, out, out_size);
        const auto took_ms = static_cast<unsigned long>((esp_timer_get_time() - started_us) / 1000);
        if (took_ms >= 200) {  // I-066: long blocking work on the main task
            ESP_LOGW(kTag, "service took %lu ms at step %u", took_ms, static_cast<unsigned>(step_before));
        }
        // I-324: when a board pair starts and stops waiting for this board's
        // phone to approve the other board (D-271), so the bench log shows
        // whether the phone ever answered. Approved: the steps go on; Cancel
        // or a closed slot: the attempt ends at the review.
        if (!direct_ && phone_approver_.waiting_for_phone() != phone_wait_logged_) {
            phone_wait_logged_ = !phone_wait_logged_;
            ESP_LOGI(kTag, "%s at step=%u", phone_wait_logged_ ? "waiting for the phone's approval"
                                                                : "phone approval wait over",
                     static_cast<unsigned>(coordinator_->step()));
        }
        // Publish a local durable save while peer proof is still in flight.
        // Archived negative replies never project the unrelated current pair.
        if (session_ && !session_->pairing_archive_recovery()) {
            const auto phase = session_->pairing_completion().phase;
            if (phase == security_evaluation::PairingCompletionPhase::committed ||
                phase == security_evaluation::PairingCompletionPhase::peer_confirmed) {
                publish_result(companion::CompanionPairingState::incomplete,
                               companion::CompanionPairingReason::none);
            }
        }
        // A people-nearby attempt that reached another key ends at once.
        if (direct_ && discovery_.active() && session_) {
            const auto reviewed = session_->direct_reviewed();
            if (reviewed && discovery_.reached_other_key(reviewed->peer)) {
                ESP_LOGW(kTag, "people nearby: the handshake reached another key; attempt ended");
                out_size = 0;
                end(Phase::failed);
                busy_ = false;
                return;
            }
        }
        const auto outcome = coordinator_->outcome();
        if (outcome == protocol::pairing::Outcome::paired && direct_ && session_) {
            // Keep the verified result for the phone's Finish after the session closes.
            const auto evidence = session_->direct_reviewed();
            if (evidence && session_->direct_peer_committed(*evidence)) {
                direct_done_ = DirectDone{phone_, *evidence};
                // The request is settled only now, by the key the pairing reached.
                if (direct_source_ != nullptr) {
                    if (const auto settled = discovery_.settle(evidence->peer))
                        direct_source_->discovery_paired(*settled, now_ms);
                }
            }
        }
        if (outcome == protocol::pairing::Outcome::paired) {
            ESP_LOGI(kTag, "paired here; answering the peer for %llu ms",
                     static_cast<unsigned long long>(kLingerMs));
            publish_result(companion::CompanionPairingState::incomplete,
                           companion::CompanionPairingReason::none);
            phase_ = Phase::paired;
            lingering_ = true;
            linger_until_ms_ = now_ms + kLingerMs;
        } else if (outcome == protocol::pairing::Outcome::failed) {
            ESP_LOGW(kTag, "failed reason=%u step=%u", static_cast<unsigned>(coordinator_->reason()),
                     static_cast<unsigned>(coordinator_->step()));
            out_size = 0;
            // I-414: the other board's person declined (its signed abort
            // vote), or this board's person did and the other board was told.
            if (coordinator_->reason() == protocol::pairing::FailReason::peer_declined) {
                ESP_LOGI(kTag, "the other board declined this chat");
                peer_declined_ = true;
            }
            if (coordinator_->reason() == protocol::pairing::FailReason::declined)
                ESP_LOGI(kTag, "declined here; attempt ended after telling the other board");
            if (coordinator_->reason() == protocol::pairing::FailReason::expired) {
                failure_reason_ = sent_any_ && !saw_peer_
                    ? companion::CompanionPairingReason::no_reply : companion::CompanionPairingReason::timed_out;
            }
            end(Phase::failed);
        }
    }
    busy_ = false;
}

void BoardPairingRuntime::sent(bool accepted, std::uint64_t now_ms) {
    if (busy_ || !coordinator_) return;
    coordinator_->sent(accepted, now_ms);
    sent_any_ = sent_any_ || accepted;
}

void BoardPairingRuntime::unsent() {
    if (busy_ || !active() || !coordinator_) return;
    (void)coordinator_->unsent();
}

bool BoardPairingRuntime::queued_launch_allowed(std::uint64_t now_ms) {
    if (busy_ || !active() || !coordinator_) return false;
    // Keep the original phone owner/request valid even during completion linger.
    if (current().phase != companion::DeviceNamePhase::connected) return false;
    // Authority lookup can wait for the GATT lock: sample again after it.
    const auto fresh_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
    if (fresh_ms < now_ms || fresh_ms < last_ms_ ||
        (lingering_ && fresh_ms >= linger_until_ms_)) return false;
    return coordinator_->queued_launch_allowed(fresh_ms);
}

void BoardPairingRuntime::on_receive(const std::uint8_t* data, std::size_t size) {
    if (busy_ || !active() || !coordinator_) return;
    busy_ = true;
    protocol::pairing::Frame frame{};
    if (direct_ && by_code_) {
        // I-539: a hello of older firmware that carries this code in the clear,
        // so whoever proves the code after it may only have heard it: this
        // attempt opens no chat. On air nothing changes, or a stranger could
        // call out codes and learn from the silence which one was right.
        if (!old_board_heard_ && session_ && !session_->code_proven() &&
            protocol::pairing::decode(data, size, phone_.pairing_code, frame,
                                      protocol::pairing::kDirectCompletionVersion) ==
                protocol::pairing::DecodeResult::ok &&
            frame.type == protocol::pairing::FrameType::candidate) {
            old_board_heard_ = true;
            ESP_LOGW(kTag, "a board with older firmware has this code");
        }
        coordinator_->on_receive(data, size);
        saw_peer_ = saw_peer_ || coordinator_->heard_peer();
        busy_ = false;
        return;
    }
    const auto version = direct_ ? protocol::pairing::kDirectCompletionVersion
                                 : protocol::pairing::kCompletionVersion;
    if (protocol::pairing::decode(data, size, phone_.pairing_code, frame, version) ==
        protocol::pairing::DecodeResult::ok) {
        // D-271 (DESIGN.md 3.3, I-280): an attempt started from people nearby
        // takes only a candidate whose key matches the picked commitment. Any
        // other candidate is dropped quietly; the attempt goes on.
        if (direct_ && !discovery_.frame_allowed(frame)) {
            ESP_LOGW(kTag, "people nearby: a candidate with another key was dropped");
            busy_ = false;
            return;
        }
        saw_peer_ = true;
        // A direct attempt has no archived board-pair history to answer.
        if (session_ && !direct_) {
            const auto route = security_evaluation::route_pairing_archive_challenge(*session_, frame, [&] {
                coordinator_.reset();
                adapter_.reset();
                adapter_.emplace(*session_, phone_.deadline_ms);
                protocol::pairing::Limits limits{};
                limits.peer_confirmed_completion = true;
                limits.recovery_completion = true;
                coordinator_.emplace(*adapter_,
                    phone_.role == companion::CompanionEnrollmentRole::initiator, phone_.pairing_code, limits);
                return coordinator_->begin(last_ms_);
            });
            if (route == security_evaluation::PairingArchiveRoute::ignored) {
                busy_ = false;
                return;
            }
            if (route == security_evaluation::PairingArchiveRoute::failed) {
                end(Phase::failed);
                busy_ = false;
                return;
            }
        }
    }
    coordinator_->on_receive(data, size);
    busy_ = false;
}

void BoardPairingRuntime::radio_lost() {
    if (phase_ == Phase::running) {
        ESP_LOGW(kTag, "radio stopped during pairing");
        failure_reason_ = companion::CompanionPairingReason::radio_unavailable;
        end(Phase::failed);
    } else if (lingering_) {
        end(Phase::paired);
    }
}

void BoardPairingRuntime::close() {
    if (phase_ == Phase::closed) return;
    end(Phase::closed);
    phase_ = Phase::closed;
    approvals_.close_all();  // factory reset: no approval survives
    if (storage_) storage_->retire();
    storage_.reset();
}

}  // namespace opentrail::target::heltec_v4_bench
