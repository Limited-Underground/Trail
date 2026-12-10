#pragma once
#include "heltec_startup_display.hpp"
#include "heltec_v4_factory_reset_input.hpp"
#include "opentrail/companion_factory_reset_gesture.hpp"
#include "opentrail/enrollment_review_io.hpp"

namespace opentrail::target::heltec_v4_bench {
// App-task only. Owns every BOOT sample and the existing reset recognizer.
// observe() never reads GPIO/time. Each service tick reads them once; a completed
// review draw explicitly services a fresh post-frame tick before publishing it.
class HeltecEnrollmentInputArbiter final : public security_evaluation::EnrollmentReviewDeviceIo {
public:
    explicit HeltecEnrollmentInputArbiter(StartupDisplayOwner& display) : display_(display) {}
    HeltecEnrollmentInputArbiter(const HeltecEnrollmentInputArbiter&) = delete;
    HeltecEnrollmentInputArbiter& operator=(const HeltecEnrollmentInputArbiter&) = delete;
    [[nodiscard]] bool initialize();
    [[nodiscard]] companion::CompanionFactoryResetGestureEvent poll();
    // Serialized review sampling uses this same input/clock owner between live
    // authority observations. Reset preempts normally; its event stays queued
    // for the app task's existing poll/dispatch path, never discarded here.
    [[nodiscard]] bool service_review_tick();
    [[nodiscard]] companion::CompanionFactoryResetGestureEvent cancel(std::uint64_t generation);
    [[nodiscard]] bool rearm_after_noncommit(std::uint64_t generation);
    [[nodiscard]] std::uint64_t generation() const { return sample_valid_ ? generation_ : 0; }
    [[nodiscard]] companion::CompanionFactoryResetGestureStatus status() const { return gesture_.status(); }

    // A trusted product owner supplies an already-admitted exact context and
    // (D-271) the approver for its pages, bound together so no other owner's
    // approver can answer them. No approver: no page is ever approved.
    [[nodiscard]] bool bind_admitted_context(const security_evaluation::FingerprintReviewContext&,
                                             security_evaluation::EnrollmentReviewApprover* approver = nullptr);
    // Exact trusted context cleanup after the review lease was retired or its
    // acquisition refused. Never cancels reset, draws, or samples input/time.
    [[nodiscard]] bool release_admitted_context(const security_evaluation::FingerprintReviewContext&);
    bool observe(security_evaluation::EnrollmentDeviceObservation&) override;
    bool acquire(std::uint64_t& lease) override;
    bool render(std::uint64_t lease, const security_evaluation::FingerprintReviewFrame&,
                const security_evaluation::EnrollmentReviewLayout&) override;
    bool release(std::uint64_t lease) override;
private:
    using Event = companion::CompanionFactoryResetGestureEvent;
    using Phase = companion::CompanionFactoryResetGesturePhase;
    bool enter();
    bool finish(bool result);
    bool service_tick(bool initial=false);
    void handle_event(Event);
    void retire_review();
    void unbind_approver();
    void invalidate_sample();
    bool reset_pending() const;
    bool idle_for_review() const;
    bool token_current(std::uint64_t) const;
    StartupDisplayOwner& display_;
    security_evaluation::EnrollmentReviewApprover* approver_{nullptr};
    HeltecV4FactoryResetInput input_{};
    companion::CompanionFactoryResetGesture gesture_{};
    security_evaluation::FingerprintReviewContext context_{},last_context_{};
    std::uint64_t now_ms_{},generation_{},consumed_generation_{},lease_{},revision_{},preempted_lease_{};
    Event pending_event_{Event::none};
    bool attempted_{},initialized_{},sample_valid_{},button_down_{},clock_seen_{};
    bool context_bound_{},busy_{},reentry_{},faulted_{},fresh_release_sample_{},preemption_verified_{};
};

// D-271: one review owner's view of the shared input owner, with its own page
// approver. Binding a review context through it binds this approver with it.
class ApprovingReviewInput final : public security_evaluation::EnrollmentReviewDeviceIo {
public:
    ApprovingReviewInput(HeltecEnrollmentInputArbiter& input, security_evaluation::EnrollmentReviewApprover& approver)
        : input_(input), approver_(approver) {}
    ApprovingReviewInput(const ApprovingReviewInput&) = delete;
    ApprovingReviewInput& operator=(const ApprovingReviewInput&) = delete;
    [[nodiscard]] bool bind_admitted_context(const security_evaluation::FingerprintReviewContext& c) {
        return input_.bind_admitted_context(c, &approver_);
    }
    [[nodiscard]] bool release_admitted_context(const security_evaluation::FingerprintReviewContext& c) {
        return input_.release_admitted_context(c);
    }
    [[nodiscard]] bool service_review_tick() { return input_.service_review_tick(); }
    bool observe(security_evaluation::EnrollmentDeviceObservation& o) override { return input_.observe(o); }
    bool acquire(std::uint64_t& lease) override { return input_.acquire(lease); }
    bool render(std::uint64_t lease, const security_evaluation::FingerprintReviewFrame& f,
                const security_evaluation::EnrollmentReviewLayout& l) override { return input_.render(lease, f, l); }
    bool release(std::uint64_t lease) override { return input_.release(lease); }
private:
    HeltecEnrollmentInputArbiter& input_;
    security_evaluation::EnrollmentReviewApprover& approver_;
};
} // namespace opentrail::target::heltec_v4_bench
