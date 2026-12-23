#pragma once

#include <array>
#include <cstdint>

#include "opentrail/companion_ble_runtime_owner.hpp"
#include "opentrail/companion_pairing_window.hpp"
#include "opentrail/companion_v1_bond_owner.hpp"
#include "opentrail/compact_status_footer.hpp"
#include "opentrail/setup_label.hpp"
#include "opentrail/enrollment_review_display.hpp"

namespace opentrail::target::heltec_v4_bench {

enum class StartupDisplayFrame : std::uint8_t {
    logo,
    self_check_failed,
    ble_starting,
    ble_advertising,
    ble_connected,
    ble_retrying,
    ble_error,
    factory_reset_confirmation,
    factory_resetting,
};

// A current snapshot proof cannot override runtime teardown or a different link.
[[nodiscard]] inline bool startup_display_phone_ready(
    const companion::CompanionBleRuntimeStatus& status,
    std::uint16_t owner_handle, bool protected_snapshot_ready) {
    return protected_snapshot_ready &&
        status.phase == companion::CompanionBleRuntimePhase::connected &&
        !status.termination_pending && !status.normal_commands_closed &&
        owner_handle != companion::kCompanionBleInvalidConnectionHandle &&
        status.connection_handle == owner_handle;
}

// Render-only fallback from current coherent ownership, independent of pairing-window expiry.
[[nodiscard]] inline ui::SetupCode startup_unowned_setup_code(
    const companion::CompanionV1BondOwnerStatus& status, const ui::SetupCode& code) {
    return status.phase == companion::CompanionV1BondOwnerPhase::closed_unowned &&
        !status.owner_present && !status.controller_active && !status.persistence_uncertain &&
        ui::valid_setup_code(code) ? code : ui::SetupCode{};
}

struct StartupDisplayStatus {
    bool available{false};
    StartupDisplayFrame frame{StartupDisplayFrame::logo};
    std::uint32_t render_count{0};
};

struct StartupDisplayView {
    StartupDisplayFrame frame{StartupDisplayFrame::logo};
    bool has_footer{false};
    bool phone_ready{false};
    ui::compact_status_footer::Page footer{};
    ui::compact_status_footer::Metric battery_percent{};
    std::uint64_t battery_fresh_for_ms{0};
    ui::compact_status_footer::Metric gps_satellites{};
    ui::compact_status_footer::GpsFixCode gps_fix{
        ui::compact_status_footer::GpsFixCode::unavailable};
    std::uint64_t gps_fresh_for_ms{0};
    bool activity_supported{false};
    ui::compact_status_footer::Direction activity{ui::compact_status_footer::Direction::none};
    std::uint64_t activity_at_ms{0};
    std::uint64_t activity_visible_for_ms{0};
};

// Ephemeral render-only view. The owner never retains this object or exposes
// its digits through StartupDisplayStatus.
struct PairingPinDisplayView {
    std::array<char, 6> digits{};
    ui::SetupCode setup_code{};
    bool has_footer{false};
    ui::compact_status_footer::Page footer{};
};

// Current target observations used to build the fixed compact footer. The BLE
// observation remains the StartupDisplayFrame argument so the visible frame,
// footer code, and runtime-owner phase cannot disagree.
struct CompactStatusSnapshot {
    bool phone_ready{false};
    ui::compact_status_footer::Metric battery_percent{};
    ui::compact_status_footer::Metric gps_satellites{};
    ui::compact_status_footer::GpsFixCode gps_fix{
        ui::compact_status_footer::GpsFixCode::unavailable};
    ui::compact_status_footer::Freshness freshness{};
    bool activity_supported{false};
    ui::compact_status_footer::Direction activity{
        ui::compact_status_footer::Direction::none};
    std::uint64_t activity_at_ms{0};
    std::uint64_t activity_visible_for_ms{0};
    std::uint64_t render_now_ms{0};
};

// A display lease is render ownership only; BOOT input and review authority
// require the future serialized application composition.
struct EnrollmentDisplayStatus {
    std::uint64_t lease{}, revision{};
};

class StartupDisplayPort {
public:
    virtual ~StartupDisplayPort() = default;
    [[nodiscard]] virtual bool initialize() = 0;
    // Target-owned visible metadata can change independently of the transport/footer view.
    [[nodiscard]] virtual bool content_changed() const { return false; }
    [[nodiscard]] virtual bool render(const StartupDisplayView& view) = 0;
    [[nodiscard]] virtual bool render_pairing_pin(
        const PairingPinDisplayView& view) = 0;
    [[nodiscard]] virtual bool render_enrollment_review(
        const security_evaluation::EnrollmentReviewLayout&) { return false; }
    // Emergency best-effort concealment that remains callable after an
    // ordinary render failure. Implementations must not depend on the normal
    // display-owner availability latch.
    [[nodiscard]] virtual bool conceal() = 0;
};

// Best-effort owner for the small target-local startup/status display. A
// display failure is latched unavailable and never controls BLE or heartbeat
// authority.
class StartupDisplayOwner {
public:
    explicit StartupDisplayOwner(StartupDisplayPort& port) : port_(port) {}
    StartupDisplayOwner(const StartupDisplayOwner&) = delete;
    StartupDisplayOwner& operator=(const StartupDisplayOwner&) = delete;

    [[nodiscard]] bool start();
    [[nodiscard]] bool show(StartupDisplayFrame frame);
    [[nodiscard]] bool show_compact_status(
        StartupDisplayFrame frame,
        const CompactStatusSnapshot& snapshot);
    [[nodiscard]] bool show_footer(
        StartupDisplayFrame frame,
        const ui::compact_status_footer::Page& footer);
    [[nodiscard]] bool set_setup_code(const ui::SetupCode& code);
    [[nodiscard]] bool show_pairing_pin(const std::array<char, 6>& digits);
    [[nodiscard]] bool clear_pairing_pin();
    // The confirmation and in-progress pages are transient full-screen
    // overlays. Ordinary status updates continue to replace the retained
    // normal view without redrawing over either overlay. Cancellation restores
    // that latest normal view; the in-progress page cannot be cancelled.
    [[nodiscard]] bool show_factory_reset_confirmation();
    [[nodiscard]] bool clear_factory_reset_confirmation();
    [[nodiscard]] bool show_factory_reset_in_progress();
    [[nodiscard]] StartupDisplayStatus status() const { return status_; }
    // Serialized app-owner calls only. Reset always invalidates this lease;
    // normal views update behind it. No product route acquires it yet.
    [[nodiscard]] bool acquire_enrollment_review(std::uint64_t& lease);
    [[nodiscard]] bool render_enrollment_review(std::uint64_t lease,
        std::uint64_t revision, const security_evaluation::EnrollmentReviewLayout&);
    [[nodiscard]] bool release_enrollment_review(std::uint64_t lease);
    [[nodiscard]] EnrollmentDisplayStatus enrollment_review_status() const { return review_; }
    // D-388 (owner, 2026-12-22): V1 production firmware shows no enrollment
    // review pages. Since D-271 nobody compares or approves them on the board
    // (the route or the phone approves; the session checks the match), so a
    // quiet owner runs the same lease and revisions without drawing them, and
    // the normal view keeps updating underneath. Bench builds draw them.
    void set_quiet_enrollment_review(bool quiet) { quiet_review_ = quiet; }
    [[nodiscard]] bool quiet_enrollment_review() const { return quiet_review_; }

private:
    enum class FactoryResetOverlay : std::uint8_t {
        none = 0,
        confirmation,
        resetting,
    };

    [[nodiscard]] bool show_view(const StartupDisplayView& view);

    void fail_enrollment_review();
    StartupDisplayPort& port_;
    EnrollmentDisplayStatus review_{};
    std::uint64_t last_review_lease_{};
    bool quiet_review_{false};
    ui::SetupCode setup_code_{};
    StartupDisplayStatus status_{};
    StartupDisplayView view_{};
    bool started_{false};
    bool has_view_{false};
    bool pairing_pin_visible_{false};
    FactoryResetOverlay factory_reset_overlay_{FactoryResetOverlay::none};
};

// Narrow target adapter for the pairing-window component. It retains no PIN;
// StartupDisplayOwner forwards digits directly to the physical display.
class PairingPinDisplayPortAdapter final
    : public companion::CompanionPairingPinDisplayPort {
public:
    explicit PairingPinDisplayPortAdapter(StartupDisplayOwner& display)
        : display_(display) {}

    [[nodiscard]] bool show_pairing_pin(
        const std::array<char, 6>& digits) override;
    [[nodiscard]] bool clear_pairing_pin() override;

private:
    StartupDisplayOwner& display_;
};

[[nodiscard]] StartupDisplayFrame startup_display_frame_for_ble_phase(
    companion::CompanionBleRuntimePhase phase);

// Compatibility path for callers that have no live observations yet. Battery,
// GPS, and activity remain fail-closed placeholders.
[[nodiscard]] bool startup_display_compact_footer_page(
    StartupDisplayFrame frame,
    ui::compact_status_footer::Page& page);

// Produces the compact page for BLE frames only from caller-owned current
// observations. Invalid, stale, future, out-of-range, or unsupported inputs
// retain the compact footer's fail-closed placeholders.
[[nodiscard]] bool startup_display_compact_footer_page(
    StartupDisplayFrame frame,
    const CompactStatusSnapshot& snapshot,
    ui::compact_status_footer::Page& page);


[[nodiscard]] const char* startup_display_text(StartupDisplayFrame frame);

}  // namespace opentrail::target::heltec_v4_bench
