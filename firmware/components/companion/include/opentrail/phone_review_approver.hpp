#pragma once
// D-271: the review pages of a board pairing ("Pair two boards") are approved
// by the board's own phone, not by a button (DESIGN.md 3.2).
// - MY ID page: nothing to consent to; approved once it is visible.
// - PEER ID page: opens an approval slot naming the full peer key; approved
//   only when the phone approves exactly that slot.
// - COMPARE CODE page: approved once visible, but only after this review's
//   PEER ID page was approved by the phone. The handshake reached exactly the
//   key the phone approved, so a second phone tap would add nothing (SR-22).
// Trusted app-task owner (the same one that owns the review display lease).
#include <cstdint>

#include "opentrail/companion_device_name_owner.hpp"
#include "opentrail/enrollment_review_io.hpp"
#include "opentrail/phone_approval_authority.hpp"

namespace opentrail::companion {

class PhoneReviewApprover final : public security_evaluation::EnrollmentReviewApprover {
public:
    PhoneReviewApprover(PhoneApprovalAuthority& authority, DeviceNameAuthoritySource& owner,
                        ApprovalKind kind = ApprovalKind::board_pair)
        : authority_(authority), owner_(owner), kind_(kind) {}
    PhoneReviewApprover(const PhoneReviewApprover&) = delete;
    PhoneReviewApprover& operator=(const PhoneReviewApprover&) = delete;
    ~PhoneReviewApprover() override { ended(); }

    bool shown(const security_evaluation::FingerprintReviewFrame& frame) override {
        using Purpose = security_evaluation::EnrollmentDisplayPurpose;
        close_slot();
        shown_ = 0;
        if (frame.revision == 0) return false;
        if (frame.purpose == Purpose::identity_review && !frame.peer_page) {
            local_ = frame.subject;
            peer_approved_ = false;
            return automatic(frame.revision);
        }
        if (frame.purpose == Purpose::transcript_confirmation)
            return peer_approved_ ? automatic(frame.revision) : false;
        // PEER ID: the phone must approve this exact peer for this owner. A new
        // PEER page forgets any earlier PEER approval, so a COMPARE CODE page
        // only ever follows the approval of the last PEER page shown.
        peer_approved_ = false;
        const auto now = owner_.current();
        const ApprovalOwner who{now.context.owner, now.context.owner_generation};
        if (!connected(now) || !who.valid()) return false;
        const auto attempt = authority_.open(who, kind_, local_, frame.subject, ApprovalKey{}, now.now_ms,
                                             now.now_ms + PhoneApprovalAuthority::kMaximumWindowMs);
        if (!attempt) return false;
        attempt_ = *attempt;
        owner_id_ = who;
        slot_open_ = true;
        shown_ = frame.revision;
        peer_page_ = true;
        return true;
    }

    bool approved(std::uint64_t revision, std::uint64_t) override {
        if (revision == 0 || revision != shown_) return false;
        if (!peer_page_) return true;
        const auto now = owner_.current();
        const bool ok = slot_open_ && authority_.approved(attempt_, owner_id_, now.now_ms);
        if (ok) peer_approved_ = true;
        return ok;
    }

    // The phone rejected the PEER page, or its slot was refused, closed or
    // expired: it can never be approved, so the review ends now.
    bool refused(std::uint64_t revision, std::uint64_t) override {
        if (revision == 0 || revision != shown_ || !peer_page_ || !slot_open_ || peer_approved_) return false;
        return !authority_.alive(attempt_, owner_id_, owner_.current().now_ms);
    }

    void ended() override {
        close_slot();
        shown_ = 0;
        peer_approved_ = false;
        local_ = {};
    }

    // For the status the phone reads: the slot of the PEER ID page on screen.
    [[nodiscard]] bool waiting_for_phone() const { return slot_open_ && shown_ != 0 && !peer_approved_; }

private:
    static bool connected(const DeviceNameAuthority& a) {
        return a.phase == DeviceNamePhase::connected || a.phase == DeviceNamePhase::ready;
    }
    bool automatic(std::uint64_t revision) {
        shown_ = revision;
        peer_page_ = false;
        return true;
    }
    void close_slot() {
        if (slot_open_) authority_.close(attempt_);
        slot_open_ = false;
        peer_page_ = false;
        attempt_ = {};
    }

    PhoneApprovalAuthority& authority_;
    DeviceNameAuthoritySource& owner_;
    const ApprovalKind kind_;
    ApprovalAttempt attempt_{};
    ApprovalOwner owner_id_{};
    ApprovalKey local_{};
    std::uint64_t shown_{0};
    bool slot_open_{false}, peer_page_{false}, peer_approved_{false};
};

}  // namespace opentrail::companion
