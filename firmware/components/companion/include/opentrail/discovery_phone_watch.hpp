#pragma once
// D-271 checkpoint 2: what the board's phone saw or set up in people nearby
// (the list, requests, starts, queued frames) belongs to that phone's
// protected connection. When the phone disconnects, or another owner or
// connection takes its place, the board forgets it (BoardDiscovery::phone_gone),
// like the other state of a phone session. Replies to others' probes go on.
// I-282: requests from others waiting for an answer stay while the owner is
// the same (DESIGN.md 3.5: up to 3 wait while the phone is away), across a
// disconnect and a new connection; a phone of another owner (another owner
// generation, I-258) finds none (BoardDiscovery::owner_changed).
// The board reaches its owner only through PhoneBoundDiscovery below, which
// checks the phone on every use and once per main-loop tick.

#include "opentrail/companion_device_name_owner.hpp"
#include "opentrail/discovery_board.hpp"
#include <optional>

namespace opentrail::companion::discovery {

class DiscoveryPhoneWatch {
public:
    enum class Change : std::uint8_t { none, gone, replaced, new_owner };

    Change observe(const DeviceNameAuthority& now, BoardDiscovery& discovery) {
        const bool linked = now.phase == DeviceNamePhase::connected || now.phase == DeviceNamePhase::ready;
        if (!linked) {
            if (!had_phone_) return Change::none;
            had_phone_ = false;
            discovery.phone_gone();
            return Change::gone;
        }
        const bool replaced = had_phone_ && !same(now.context, phone_);
        // The owner last linked, also across a disconnect.
        const bool new_owner = had_owner_ && !same_owner(now.context, phone_);
        phone_ = now.context;
        had_phone_ = true;
        had_owner_ = true;
        if (new_owner) discovery.owner_changed();
        else if (replaced) discovery.phone_gone();
        discovery.set_phone_linked(true);
        return new_owner ? Change::new_owner : replaced ? Change::replaced : Change::none;
    }

private:
    // I-282: the same owner: device, runtime, owner and owner generation.
    static bool same_owner(const DeviceNameContext& a, const DeviceNameContext& b) {
        return a.device == b.device && a.runtime == b.runtime && a.owner == b.owner &&
               a.owner_generation == b.owner_generation;
    }
    // Owner, owner generation, connection and session: any change is another phone session.
    static bool same(const DeviceNameContext& a, const DeviceNameContext& b) {
        return a.device == b.device && a.runtime == b.runtime && a.owner == b.owner &&
               a.owner_generation == b.owner_generation && a.transport_generation == b.transport_generation &&
               a.controller == b.controller && a.session_nonce == b.session_nonce;
    }
    DeviceNameContext phone_{};
    bool had_phone_{false};
    bool had_owner_{false};
};

// The board's only way in to its people-nearby owner. Every use (a phone
// command, a begin's start check and claim, a settled pairing, the radio's
// frames) checks the phone first, so a phone that took another's place within
// one tick never sees or uses the earlier phone's state. Without an authority
// source or an owner, nothing is available.
class PhoneBoundDiscovery final : public DirectDiscoveryPort {
public:
    using Change = DiscoveryPhoneWatch::Change;
    void bind(DeviceNameAuthoritySource& authority) { authority_ = &authority; }
    void attach(BoardDiscovery& discovery) { discovery_ = &discovery; }
    // Called with each change seen (for the board's log).
    void on_change(void (*report)(Change)) { report_ = report; }

    Change watch() {
        if (authority_ == nullptr || discovery_ == nullptr) return Change::none;
        const auto change = watch_.observe(authority_->current(), *discovery_);
        if (change != Change::none && report_ != nullptr) report_(change);
        return change;
    }
    // The owner, after the phone check; nullptr when there is none.
    BoardDiscovery* current() {
        if (authority_ == nullptr) return nullptr;
        (void)watch();
        return discovery_;
    }

    DirectConfigurationResult discovery(const DirectConfigurationCommand& command, std::uint64_t now_ms) override {
        auto* d = current();
        if (d == nullptr) return {command.operation, DirectConfigurationStatus::unavailable};
        return d->discovery(command, now_ms);
    }
    bool start_waiting(bool initiator, std::uint32_t code, std::uint64_t now_ms) override {
        auto* d = current();
        return d != nullptr && d->start_waiting(initiator, code, now_ms);
    }
    std::optional<PairingStart> claim(PairingRole role, std::uint32_t code, std::uint64_t now_ms) {
        auto* d = current();
        return d != nullptr ? d->claim_start(role, code, now_ms) : std::nullopt;
    }
    bool confirm(const PairingStart& start, std::uint64_t now_ms) {
        auto* d = current();
        return d != nullptr && d->confirm(start, now_ms);
    }
    void unanswered(const PairingStart& start, std::uint64_t now_ms) {
        if (auto* d = current()) d->unanswered(start, now_ms);
    }
    bool on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
        auto* d = current();
        return d != nullptr && d->on_frame(data, size, now_ms);
    }
    bool next_frame(std::uint64_t now_ms, std::uint8_t* out, std::size_t& size, bool answers_only = false) {
        size = 0;
        auto* d = current();
        return d != nullptr && d->next_frame(now_ms, out, size, answers_only);
    }
    // I-287: the radio's last check before it transmits a discovery frame
    // that has been waiting in it: the phone first, then the owner's word.
    bool launch_allowed() {
        auto* d = current();
        return d != nullptr && d->handed_frame_wanted();
    }

private:
    DeviceNameAuthoritySource* authority_{nullptr};
    BoardDiscovery* discovery_{nullptr};
    DiscoveryPhoneWatch watch_;
    void (*report_)(Change){nullptr};
};

}  // namespace opentrail::companion::discovery
