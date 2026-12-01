#include "board_direct_runtime.hpp"

#include <optional>

#include "board_messaging_runtime.hpp"
#include "board_pairing_runtime.hpp"
#include "companion_nimble_gatt.hpp"
#include "direct_nvs_storage.hpp"
#include "esp_log.h"
#include "opentrail/companion_direct_owner.hpp"
#include "opentrail/direct_conversation_owner.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {

constexpr char kTag[] = "direct";

using companion::DeviceNameAuthority;
using companion::DeviceNamePhase;
using companion::DirectBinding;
using companion::DirectIdentity;
using companion::SelectedEnrollmentRequest;

bool same_request(const SelectedEnrollmentRequest& a, const SelectedEnrollmentRequest& b) {
    return a.authority == b.authority && a.connection_handle == b.connection_handle &&
           a.delivery_token == b.delivery_token && a.exchange_id == b.exchange_id &&
           a.admitted_ms == b.admitted_ms && a.deadline_ms == b.deadline_ms && a.role == b.role &&
           a.pairing_code == b.pairing_code;
}

// The board side of the consent owner's ports, over the pairing runtime's
// direct mode and the D-163 direct storage. App task only.
class DirectPorts final : public companion::DirectPairingPort,
                          public companion::DirectPacketPort,
                          public companion::DirectLinkPort,
                          public DirectPairingSource {
public:
    void attach(BoardPairingRuntime& pairing, BoardMessagingRuntime& messaging) {
        pairing_ = &pairing;
        messaging_ = &messaging;
        pairing.attach_direct(this);
    }
    void bind(companion::DeviceNameAuthoritySource& authority, companion::DirectConversationOwner& owner) {
        authority_ = &authority;
        owner_ = &owner;
    }
    DirectNvsStorage& storage() { return storage_; }

    // DirectPairingPort
    bool begin(const SelectedEnrollmentRequest& request, std::size_t slot) override {
        if (pairing_ == nullptr || messaging_ == nullptr || pending_) return false;
        // D-232: a board with a retained board pair keeps its radio and identity for it.
        if (messaging_->owns_radio()) {
            ESP_LOGW(kTag, "chat refused: this board has a board pair (D-232)");
            return false;
        }
        // Also refused once a board pair finished pairing this boot: its
        // messaging owner takes the radio next (D-232).
        using Phase = BoardPairingRuntime::Phase;
        if (pairing_->active() || pairing_->phase() == Phase::running || pairing_->phase() == Phase::paired ||
            pairing_->phase() == Phase::closed)
            return false;
        // The slot is empty in the catalog. Clear whatever an unfinished
        // earlier attempt left in its scope before this attempt writes there.
        if (!storage_.ready() || storage_.scope(slot) == nullptr || !storage_.clear_scope(slot)) return false;
        pending_ = Start{request, slot};
        return true;
    }
    std::optional<DirectBinding> reviewed(const SelectedEnrollmentRequest& request) override {
        const auto evidence = pairing_ ? pairing_->direct_reviewed(request) : std::nullopt;
        if (!evidence) return std::nullopt;
        return DirectBinding{evidence->peer, evidence->scope};
    }
    bool commit_local_vote(const SelectedEnrollmentRequest& request, const DirectBinding& binding) override {
        return pairing_ && pairing_->commit_direct_vote(request, {binding.peer, binding.scope});
    }
    bool peer_committed(const SelectedEnrollmentRequest& request, const DirectBinding& binding) override {
        return pairing_ && pairing_->direct_peer_committed(request, {binding.peer, binding.scope});
    }
    void cancel(const SelectedEnrollmentRequest& request) override {
        if (pending_ && same_request(pending_->request, request)) pending_.reset();
        if (active_ && same_request(*active_, request)) active_.reset();
        if (pairing_) pairing_->cancel_direct(request);
    }
    bool retire_scope(std::size_t slot, const DirectBinding&) override {
        if (pairing_ && pairing_->direct_slot() == std::optional<std::size_t>{slot}) return false;
        return storage_.ready() && storage_.clear_scope(slot);
    }
    // No rekey yet: a conversation is never Ready, so no traffic lease exists.
    std::uint64_t ready_session(const DirectBinding&) const override { return 0; }

    // DirectPacketPort: no packet lanes are claimed before the text step.
    bool claim(const DirectIdentity&, std::uint64_t) override { return false; }
    bool quiesce_and_retire(const DirectIdentity&, std::uint64_t) override { return false; }

    // DirectLinkPort
    std::uint16_t connection_handle() noexcept override { return companion_configuration_connection(); }

    // DirectPairingSource
    bool pending_start(SelectedEnrollmentRequest& request, std::size_t& slot) override {
        if (!pending_) return false;
        request = pending_->request;
        slot = pending_->slot;
        active_ = request;
        pending_.reset();
        return true;
    }
    // The attempt stays live on its own link and deadline until the consent
    // owner cancels it (decline, block, expiry, disconnect). A Finish ends the
    // owner's request but not the attempt: the board keeps answering the other
    // board's repeats for the linger time.
    DeviceNameAuthority authority(const SelectedEnrollmentRequest& request) override {
        if (authority_ == nullptr || owner_ == nullptr) return {};
        auto current = authority_->current();
        const bool live = (current.phase == DeviceNamePhase::connected || current.phase == DeviceNamePhase::ready) &&
                          current.context == request.authority && current.now_ms < request.deadline_ms &&
                          active_ && same_request(*active_, request);
        current.phase = live ? DeviceNamePhase::connected : DeviceNamePhase::unavailable;
        return current;
    }
    DirectNvsStorage::Scope* scope(std::size_t slot) override {
        return storage_.ready() ? storage_.scope(slot) : nullptr;
    }

private:
    struct Start {
        SelectedEnrollmentRequest request;
        std::size_t slot;
    };
    BoardPairingRuntime* pairing_{nullptr};
    BoardMessagingRuntime* messaging_{nullptr};
    companion::DeviceNameAuthoritySource* authority_{nullptr};
    companion::DirectConversationOwner* owner_{nullptr};
    DirectNvsStorage storage_;
    std::optional<Start> pending_;
    std::optional<SelectedEnrollmentRequest> active_;
};

DirectPorts& ports() {
    static DirectPorts instance;
    return instance;
}

}  // namespace

void attach_direct_runtime(BoardPairingRuntime& pairing, BoardMessagingRuntime& messaging) {
    ports().attach(pairing, messaging);
}

companion::ConfigurationDirectBackend& companion_direct_backend(
    companion::DeviceNameAuthoritySource& authority) {
    auto& p = ports();
    static companion::DirectConversationOwner owner{p.storage(), p, p};
    static companion::ConfigurationDirectOwner backend{authority, owner, p};
    p.bind(authority, owner);
    return backend;
}

}  // namespace opentrail::target::heltec_v4_bench
