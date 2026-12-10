#include "board_direct_runtime.hpp"

#include <optional>

#include "board_messaging_runtime.hpp"
#include "board_pairing_runtime.hpp"
#include "companion_group_runtime.hpp"
#include "companion_nimble_gatt.hpp"
#include "direct_nvs_storage.hpp"
#include "enrollment_identity_nvs_storage.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "heltec_enrollment_identity_owner.hpp"
#include "heltec_v4_lora.hpp"
#include "opentrail/companion_direct_owner.hpp"
#include "opentrail/companion_location_owner.hpp"
#include "opentrail/direct_conversation_owner.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {

constexpr char kTag[] = "direct";

using companion::DeviceNameAuthority;
using companion::DeviceNamePhase;
using companion::DirectBinding;
using companion::DirectIdentity;
using companion::SelectedEnrollmentRequest;
using Store = PairingNvsStorage::Store;
using Namespace = security_evaluation::EvaluationNamespace;

bool same_request(const SelectedEnrollmentRequest& a, const SelectedEnrollmentRequest& b) {
    return a.authority == b.authority && a.connection_handle == b.connection_handle &&
           a.delivery_token == b.delivery_token && a.exchange_id == b.exchange_id &&
           a.admitted_ms == b.admitted_ms && a.deadline_ms == b.deadline_ms && a.role == b.role &&
           a.pairing_code == b.pairing_code;
}

// The scope's live (generation 0) records of one evaluation namespace, read only.
class LiveView final : public persistence::PersistentStorage {
public:
    LiveView(security_evaluation::EvaluationGenerationBackend& scope, Namespace space)
        : scope_(scope), space_(space) {}
    persistence::StorageReadResult read_slot(persistence::StorageDomain d, std::size_t s,
                                             persistence::MutableStorageByteView out) override {
        return scope_.read(0, space_, d, s, out);
    }
    persistence::StorageError erase_slot(persistence::StorageDomain, std::size_t) override { return denied; }
    persistence::StorageError write_slot(persistence::StorageDomain, std::size_t, std::size_t,
                                         persistence::StorageByteView) override { return denied; }
    persistence::StorageError sync_slot(persistence::StorageDomain, std::size_t) override { return denied; }

private:
    static constexpr auto denied = persistence::StorageError::invalid_argument;
    security_evaluation::EvaluationGenerationBackend& scope_;
    Namespace space_;
};

// The radio and the random source, attached later than the companion runtime
// constructs the backend. Offline and empty until attached.
class RadioProxy final : public radio::RadioTransport {
public:
    void attach(HeltecV4Lora& lora) { lora_ = &lora; }
    std::size_t mtu() const override { return lora_ ? lora_->mtu() : 0; }
    radio::TransportStatus status() const override { return lora_ ? lora_->status() : radio::TransportStatus{}; }
    radio::SendResult send(radio::ByteView frame, std::uint64_t now) override {
        return lora_ ? lora_->send(frame, now) : radio::SendResult{radio::RadioError::not_ready, 0};
    }
    radio::ReceiveResult receive(radio::MutableByteView) override { return {}; }
    void service(std::uint64_t) override {}
private:
    HeltecV4Lora* lora_{nullptr};
};
class RandomProxy final : public security::SecureRandomSource {
public:
    void attach(security::SecureRandomSource& random) { random_ = &random; }
    security::EntropyState state() const override {
        return random_ ? random_->state() : security::EntropyState::not_ready;
    }
    security::RandomFillResult fill(std::uint8_t* out, std::size_t size) override {
        return random_ ? random_->fill(out, size)
                       : security::RandomFillResult{security::RandomFillError::entropy_failed, 0};
    }
private:
    security::SecureRandomSource* random_{nullptr};
};

// The board side of the consent owner's pairing and link ports, the pairing
// runtime's direct source and the chats' radio port. App task only.
class DirectPorts final : public companion::DirectPairingPort,
                          public companion::DirectLinkPort,
                          public companion::DirectRadioPort,
                          public DirectPairingSource {
public:
    void attach(BoardPairingRuntime& pairing, BoardMessagingRuntime& messaging, HeltecV4Lora& lora) {
        pairing_ = &pairing;
        messaging_ = &messaging;
        lora_ = &lora;
        pairing.attach_direct(this);
    }
    void bind(companion::DeviceNameAuthoritySource& authority, companion::DirectConversationOwner& owner,
              companion::DirectConversationRadio& radio) {
        authority_ = &authority;
        owner_ = &owner;
        radio_ = &radio;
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
        if (radio_) radio_->release_slot(slot);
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
    bool failed(const SelectedEnrollmentRequest& request) override {
        return pairing_ && pairing_->direct_failed(request);
    }
    void cancel(const SelectedEnrollmentRequest& request) override {
        if (pending_ && same_request(pending_->request, request)) pending_.reset();
        if (active_ && same_request(*active_, request)) active_.reset();
        if (pairing_) pairing_->cancel_direct(request);
    }
    bool retire_scope(std::size_t slot, const DirectBinding&) override {
        if (pairing_ && pairing_->direct_slot() == std::optional<std::size_t>{slot}) return false;
        // The live chat's rekey borrows the scope: it stops first.
        if (radio_) radio_->release_slot(slot);
        return storage_.ready() && storage_.clear_scope(slot);
    }
    std::uint64_t ready_session(const DirectBinding& binding) const override {
        return radio_ ? radio_->ready_session(binding) : 0;
    }

    // DirectLinkPort
    std::uint16_t connection_handle() noexcept override { return companion_configuration_connection(); }

    // DirectPairingSource
    bool pending_start(SelectedEnrollmentRequest& request, std::size_t& slot) override {
        if (!pending_) return false;
        // The new pairing takes the radio and the board identity.
        release_radio();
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
    void release_radio() override {
        if (radio_) radio_->close();
    }

    // DirectRadioPort
    std::uint64_t now_ms() override { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }
    bool scope_stores(std::size_t slot, companion::DirectScopeStores& out) override {
        auto* scope = storage_.ready() ? storage_.scope(slot) : nullptr;
        if (scope == nullptr) return false;
        membership_.emplace(*scope, Namespace::membership);
        evidence_.emplace(*scope, Namespace::enrollment);
        out = {&scope->external(Store::journal), &scope->external(Store::binding),
               &scope->external(Store::completion), &*membership_, &*evidence_,
               &scope->external(Store::f5_state), &scope->external(Store::f5_state_tail)};
        return true;
    }
    persistence::PersistentStorage* acquire_identity() override {
        // First pairing and the retained-pair messaging owner hold it alone.
        if (identity_ || (pairing_ && pairing_->owns_enrollment_identity()) ||
            (messaging_ && messaging_->owns_enrollment_identity())) return nullptr;
        targets::heltec_v4_bench::hand_off_retained_enrollment_identity();
        identity_.emplace();
        ESP_LOGI(kTag, "chat radio open");
        return &*identity_;
    }
    void release_identity() override {
        if (identity_) {
            identity_->retire_cache();
            ESP_LOGI(kTag, "chat radio closed");
        }
        identity_.reset();
    }
    bool claim_lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        auto* packets = pairing_ ? pairing_->shared_storage() : nullptr;
        if (packets == nullptr) return false;
        // Views of another conversation's claim: its borrower already stopped
        // when that conversation left the radio. Its durable claim stays and is
        // retired when it activates again or ends.
        lanes_.reset();
        claim_.reset();
        const auto claimed = packets->claim_packets(scope, generation);
        if (!claimed) return false;
        claim_.emplace(*claimed);
        claim_scope_ = scope;
        claim_generation_ = generation;
        lanes_.emplace(*packets, *claim_);
        ESP_LOGI(kTag, "chat lanes claimed generation=%llu", static_cast<unsigned long long>(generation));
        return true;
    }
    companion::DirectTextStoragePort::Lanes lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        if (!lanes_ || scope != claim_scope_ || generation != claim_generation_) return {};
        return {&lanes_->data_tx, &lanes_->ack_tx, &lanes_->data_rx, &lanes_->ack_rx};
    }
    bool retire_lanes(const DirectIdentity& scope, std::uint64_t generation) override {
        auto* packets = pairing_ ? pairing_->shared_storage() : nullptr;
        if (packets == nullptr) return false;
        if (claim_ && scope == claim_scope_ && generation == claim_generation_) {
            lanes_.reset();
            const bool retired = packets->retire_packets(*claim_);
            claim_.reset();
            return retired;
        }
        // Restart reconciliation: the claim may be absent, retired or replaced.
        return packets->retire_packets(scope, generation);
    }
    bool lanes_absent(const DirectIdentity& scope) override {
        auto* packets = pairing_ ? pairing_->shared_storage() : nullptr;
        return packets != nullptr && packets->packet_owner_absent(scope);
    }
    void discard_queued() override {
        if (lora_) lora_->discard_queued();
    }

private:
    struct Start {
        SelectedEnrollmentRequest request;
        std::size_t slot;
    };
    struct PacketLanes {
        PacketLanes(PairingNvsStorage& storage, const PairingNvsStorage::PacketClaim& claim)
            : data_tx(storage, Store::packet_data_tx, claim), ack_tx(storage, Store::packet_ack_tx, claim),
              data_rx(storage, Store::packet_data_rx, claim), ack_rx(storage, Store::packet_ack_rx, claim) {}
        PairingNvsStorage::PacketView data_tx, ack_tx, data_rx, ack_rx;
    };
    BoardPairingRuntime* pairing_{nullptr};
    BoardMessagingRuntime* messaging_{nullptr};
    HeltecV4Lora* lora_{nullptr};
    companion::DeviceNameAuthoritySource* authority_{nullptr};
    companion::DirectConversationOwner* owner_{nullptr};
    companion::DirectConversationRadio* radio_{nullptr};
    DirectNvsStorage storage_;
    std::optional<LiveView> membership_, evidence_;
    std::optional<targets::heltec_v4_bench::EnrollmentIdentityNvsStorage> identity_;
    std::optional<PairingNvsStorage::PacketClaim> claim_;
    DirectIdentity claim_scope_{};
    std::uint64_t claim_generation_{0};
    std::optional<PacketLanes> lanes_;
    std::optional<Start> pending_;
    std::optional<SelectedEnrollmentRequest> active_;
};

// Requirement 7: the board's location owner gives this board's position for a
// conversation only while the phone's lease names exactly its scope and generation.
class LocationSource final : public companion::DirectLocationSource {
public:
    std::optional<location::v1::Frame> direct_position(std::uint64_t scope_id, std::uint64_t generation,
                                                       std::uint64_t now_ms) override {
        auto* owner = companion_location_owner_started();
        return owner ? owner->direct_position(scope_id, generation, now_ms) : std::nullopt;
    }
};

companion::DirectConversationOwner* g_owner = nullptr;

DirectPorts& ports() {
    static DirectPorts instance;
    return instance;
}
RadioProxy& radio_proxy() {
    static RadioProxy instance;
    return instance;
}
RandomProxy& random_proxy() {
    static RandomProxy instance;
    return instance;
}

}  // namespace

companion::DirectConversationRadio& direct_radio() {
    static companion::DirectConversationRadio instance{ports(), radio_proxy(), random_proxy()};
    return instance;
}

void attach_direct_runtime(BoardPairingRuntime& pairing, BoardMessagingRuntime& messaging, HeltecV4Lora& radio,
                           security::SecureRandomSource& random) {
    radio_proxy().attach(radio);
    random_proxy().attach(random);
    ports().attach(pairing, messaging, radio);
}

companion::PhoneApprovalAuthority& phone_approvals() {
    static companion::PhoneApprovalAuthority instance{random_proxy()};
    return instance;
}

security_evaluation::F5RekeySession* direct_identity_holder() { return direct_radio().identity_holder(); }

bool direct_location_audience(std::uint64_t scope_id, std::uint64_t generation) {
    return g_owner != nullptr && companion::direct_location_audience(*g_owner, scope_id, generation);
}

void log_direct_location() {
    static companion::DirectConversationRadio::LocationCounters last{};
    const auto now = direct_radio().location_counters();
    if (now.sent != last.sent) ESP_LOGI(kTag, "location sent total=%u", static_cast<unsigned>(now.sent));
    if (now.received != last.received)
        ESP_LOGI(kTag, "location received total=%u", static_cast<unsigned>(now.received));
    last = now;
    // I-213: collected receipts, counts only.
    static companion::DirectConversationRadio::ReceiptCounters last_receipts{};
    const auto receipts = direct_radio().receipt_counters();
    if (receipts.sent != last_receipts.sent)
        ESP_LOGI(kTag, "receipt sent total=%u", static_cast<unsigned>(receipts.sent));
    if (receipts.received != last_receipts.received)
        ESP_LOGI(kTag, "receipt received total=%u", static_cast<unsigned>(receipts.received));
    if (receipts.dropped != last_receipts.dropped)
        ESP_LOGI(kTag, "receipt dropped total=%u", static_cast<unsigned>(receipts.dropped));
    last_receipts = receipts;
}

companion::ConfigurationDirectBackend& companion_direct_backend(
    companion::DeviceNameAuthoritySource& authority) {
    auto& p = ports();
    auto& radio = direct_radio();
    static companion::DirectConversationOwner owner{p.storage(), p, radio};
    static companion::ConfigurationDirectOwner backend{authority, owner, p, &radio, &phone_approvals()};
    static LocationSource location;
    g_owner = &owner;
    radio.bind(owner);
    radio.bind_location(&location);
    p.bind(authority, owner, radio);
    return backend;
}

}  // namespace opentrail::target::heltec_v4_bench
