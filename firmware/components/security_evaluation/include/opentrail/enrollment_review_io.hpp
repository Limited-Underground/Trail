#pragma once
// Exact review IO data only. These types do not admit a peer or approve a review.
#include <array>
#include <cstdint>
#include "opentrail/enrollment_review_display.hpp"

namespace opentrail::security_evaluation {
enum class InvitationRole : std::uint8_t;
struct FingerprintReviewContext {
    std::array<std::uint8_t,16> boot{};
    std::uint64_t generation{}, request{};
    bool operator==(const FingerprintReviewContext& b) const {
        return boot == b.boot && generation == b.generation && request == b.request;
    }
};
struct FingerprintReviewSample {
    FingerprintReviewContext context{};
    std::uint64_t now_ms{}, display_revision{};
    // D-271: the page with display_revision is approved. Set only by the
    // trusted review owner's approver for that exact visible page, never by
    // a button and never carried over from an earlier page.
    bool approved{};
};
enum class EnrollmentDisplayPurpose { identity_review, transcript_confirmation };
struct FingerprintReviewFrame {
    EnrollmentDisplayPurpose purpose{EnrollmentDisplayPurpose::identity_review};
    // Fixed candidate domain is displayed alongside all 64 hex digits; not an
    // accepted final fingerprint algorithm. Every line fits the 128px OLED.
    std::array<char,17> domain{'O','T','-','I','D','1',' ','E','D','2','5','5','1','9',0};
    std::array<std::array<char,17>,4> digits{};
    InvitationRole local_role{};
    bool peer_page{};
    std::uint64_t revision{};
    std::uint64_t group{};
    // D-271: the full value this page is about (an identity key, or the
    // complete transcript digest); the digits above show only part of a
    // transcript. An approval names this exact value.
    std::array<std::uint8_t,32> subject{};
};
struct EnrollmentDeviceObservation {
    FingerprintReviewContext context{};
    std::uint64_t now_ms{}, lease{}, display_revision{};
    // button_down is the physical button, kept only for the factory-reset
    // handoff. approved is the approver's answer for display_revision (D-271).
    bool button_down{}, reset_pending{}, approved{};
};

// D-271: who approves a review page now that no button press is asked for.
// Implement only in the trusted, serialized application owner (the same one
// that owns the display lease); never in a packet handler. The device IO calls
// shown() after a complete frame is visible under its revision, approved()
// on every observation of that revision, and ended() when the overlay is
// released or preempted. Revisions restart for every lease.
class EnrollmentReviewApprover {
public:
    virtual ~EnrollmentReviewApprover() = default;
    // False refuses the page (the review then ends).
    virtual bool shown(const FingerprintReviewFrame&) = 0;
    virtual bool approved(std::uint64_t revision, std::uint64_t now_ms) = 0;
    // True once the page with this revision can never be approved any more
    // (the phone rejected it, or its slot closed): the review then ends at
    // once instead of waiting for its deadline.
    virtual bool refused(std::uint64_t /*revision*/, std::uint64_t /*now_ms*/) { return false; }
    virtual void ended() = 0;
};

// Pages whose consent is given elsewhere: the QR group join (showing and
// scanning the invitation is the consent, the session's peer is fixed by the
// signed invitation) and the code-started chat (each phone accepts the exact
// authenticated binding before anything is committed). Approves exactly the
// page that is visible, only once it is visible.
class AutomaticReviewApprover final : public EnrollmentReviewApprover {
public:
    bool shown(const FingerprintReviewFrame& frame) override {
        shown_ = frame.revision; return frame.revision != 0;
    }
    bool approved(std::uint64_t revision, std::uint64_t) override {
        return revision != 0 && revision == shown_;
    }
    void ended() override { shown_ = 0; }
private:
    std::uint64_t shown_{};
};

// Implement only in the trusted, serialized application owner. One arbiter owns
// ALL GPIO sampling and display writers. A reset preempts enrollment, invalidates
// its lease/revision, and cannot reuse its held gesture. Packet handlers must not
// implement this interface. Acquiring a lease performs no enrollment approval.
class EnrollmentReviewDeviceIo {
public:
    virtual ~EnrollmentReviewDeviceIo() = default;
    virtual bool observe(EnrollmentDeviceObservation&) = 0;
    // Must return a fresh nonzero exclusive lease, with display revision zero.
    virtual bool acquire(std::uint64_t& lease) = 0;
    // Render every canonical layout row without clipping. Publish the supplied
    // revision only after the complete frame is visible under the same lease.
    virtual bool render(std::uint64_t lease, const FingerprintReviewFrame&,
                        const EnrollmentReviewLayout&) = 0;
    // Remove this overlay (or observe that reset already preempted it). Keep
    // reset input inhibited until a fresh stable release is observed. A failed
    // conceal/restore must not report successful release.
    virtual bool release(std::uint64_t lease) = 0;
};

} // namespace opentrail::security_evaluation
