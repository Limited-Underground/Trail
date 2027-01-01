#include "board_direct_runtime.hpp"

#include <cstdio>
#include <cstdlib>
#include <new>
#include <optional>

#include "board_messaging_runtime.hpp"
#include "board_pairing_runtime.hpp"
#include "companion_group_runtime.hpp"
#include "companion_nimble_gatt.hpp"
#include "direct_nvs_storage.hpp"
#include "direct_ended_storage.hpp"
#include "direct_trust_storage.hpp"
#include "nvs.h"
#include "enrollment_identity_nvs_storage.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "heltec_enrollment_identity_owner.hpp"
#include "heltec_v4_lora.hpp"
#include "opentrail/companion_direct_owner.hpp"
#include "opentrail/companion_location_owner.hpp"
#include "opentrail/discovery_board.hpp"
#include "opentrail/discovery_peer_policy.hpp"
#include "opentrail/discovery_phone_watch.hpp"
#include "companion_public_profile_storage.hpp"
#include "opentrail/direct_conversation_owner.hpp"

#if OPENTRAIL_BENCH_RELAY_ONLY && (OPENTRAIL_V1_PRODUCTION || !OPENTRAIL_LORA_LINK_TEST)
#error "The relay-only bench switch belongs to Link Test images only"
#endif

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
    radio::SendResult send_as(radio::ByteView frame, std::uint64_t now, radio::AirPriority priority) override {
        return lora_ ? lora_->send_as(frame, now, priority) : radio::SendResult{radio::RadioError::not_ready, 0};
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

RandomProxy& random_proxy();

// D-271 checkpoint 2: the board's people-nearby owner. Made once the board's
// identity key can be read (it does not change until a factory reset, which
// restarts the board); until then OTDC 19-25 answer unavailable and nothing is
// sent. The public profile (name, visible) is read at start and again after
// each profile write (companion_public_profile_generation). Every use goes
// through PhoneBoundDiscovery, which checks the phone first: when the phone
// disconnects, or another owner or connection takes its place, everything that
// phone saw or set up is forgotten (BoardDiscovery::phone_gone).
class DiscoveryHolder final : public companion::DirectDiscoveryPort {
public:
    void bind(companion::DeviceNameAuthoritySource& authority) {
        bound_.bind(authority);
        bound_.on_change(&report);
    }
    // D-295: the chat catalog's blocked and trusted devices and contacts-only.
    void bind_policy(companion::discovery::DiscoveryPeerPolicy& policy) {
        policy_ = &policy;
        if (discovery_) discovery_->set_policy(policy_);
    }
    // Makes the owner when it can and reloads the profile when it changed.
    // Then the phone check, once per main-loop tick (tick) and on every use.
    void prepare(std::uint64_t now_ms) {
        if (!discovery_ && now_ms >= next_key_try_ms_) {
            next_key_try_ms_ = now_ms + 5000;
            identity::roster::PublicKey key{};
            if (targets::heltec_v4_bench::read_retained_group_roster_key(key)) {
                companion::discovery::IdentityKey identity{};
                std::copy(key.begin(), key.end(), identity.begin());
                discovery_.emplace(random_proxy(), identity);
                discovery_->set_policy(policy_);
                discovery_->set_live_chat(&live_chat_);
                bound_.attach(*discovery_);
                // The new owner needs the profile too.
                profile_loaded_ = false;
                ESP_LOGI(kTag, "people nearby ready");
            }
        }
        const auto generation = targets::heltec_v4_bench::companion_public_profile_generation();
        if (!profile_loaded_ || generation != profile_generation_) {
            profile_loaded_ = true;
            profile_generation_ = generation;
            const auto loaded = targets::heltec_v4_bench::companion_public_profile_storage().load();
            const bool present = loaded.status == companion::PublicProfileLoadStatus::present;
            // An absent profile is visible with no name: not discoverable until a name is set.
            const bool visible = present ? loaded.value.visible : true;
            const auto size = present ? loaded.value.name_bytes : 0;
            // D-287: chats send this board's name to the other board inside
            // their session, whether or not it is discoverable.
            const bool named = direct_radio().set_own_name(loaded.value.name.data(), size);
            if (named != chat_name_logged_) {
                ESP_LOGI(kTag, "chat name set=%u", static_cast<unsigned>(named));
                chat_name_logged_ = named;
            }
            if (discovery_) {
                discovery_->set_profile(loaded.value.name.data(), size, visible);
                // I-407: logged at every load (start and each profile write),
                // so a board that starts hidden says so.
                const bool on = discovery_->discoverable();
                ESP_LOGI(kTag, "people nearby discoverable=%u (visible=%u named=%u)", static_cast<unsigned>(on),
                         static_cast<unsigned>(visible), static_cast<unsigned>(size != 0));
            }
        }
    }
    void tick(std::uint64_t now_ms) {
        prepare(now_ms);
        (void)bound_.watch();
        // I-391: what became of the answers to this board's requests (counts only).
        if (discovery_) {
            const auto counts = discovery_->start_counters(now_ms);
            if (!(counts == logged_counts_)) {
                ESP_LOGI(kTag,
                         "people nearby: answers taken=%lu starts read=%lu claimed=%lu expired unclaimed=%lu "
                         "dropped chat works=%lu again refused chat works=%lu",
                         static_cast<unsigned long>(counts.answers_taken),
                         static_cast<unsigned long>(counts.starts_read),
                         static_cast<unsigned long>(counts.starts_claimed),
                         static_cast<unsigned long>(counts.starts_expired),
                         static_cast<unsigned long>(counts.starts_live),
                         static_cast<unsigned long>(counts.again_refused_live));
                logged_counts_ = counts;
            }
            // I-407: what became of others' probes (counts only).
            const auto probes = discovery_->probe_counters();
            if (!(probes == logged_probes_)) {
                ESP_LOGI(kTag, "people nearby: probes heard=%lu answered=%lu blocked=%lu hidden=%lu limited=%lu",
                         static_cast<unsigned long>(probes.heard), static_cast<unsigned long>(probes.answered),
                         static_cast<unsigned long>(probes.blocked), static_cast<unsigned long>(probes.hidden),
                         static_cast<unsigned long>(probes.limited));
                logged_probes_ = probes;
            }
        }
    }
    companion::discovery::PhoneBoundDiscovery& bound(std::uint64_t now_ms) {
        prepare(now_ms);
        return bound_;
    }
    companion::DirectConfigurationResult discovery(const companion::DirectConfigurationCommand& command,
                                                   std::uint64_t now) override {
        return bound(now).discovery(command, now);
    }
    bool start_waiting(bool initiator, std::uint32_t code, std::uint64_t now) override {
        return bound(now).start_waiting(initiator, code, now);
    }
    // I-287: asked by the radio just before a waiting discovery frame goes.
    // The profile is read again if it changed, then the phone is checked.
    bool launch_allowed(std::uint64_t now) { return bound(now).launch_allowed(); }
private:
    static void report(companion::discovery::PhoneBoundDiscovery::Change change) {
        using Change = companion::discovery::PhoneBoundDiscovery::Change;
        if (change == Change::gone) ESP_LOGI(kTag, "people nearby: phone gone; its state forgotten");
        if (change == Change::replaced) ESP_LOGI(kTag, "people nearby: another phone session; earlier state forgotten");
        if (change == Change::new_owner) ESP_LOGI(kTag, "people nearby: another owner; waiting requests forgotten too");
    }
    // I-411: the chat that works now, from the chat radio.
    struct LiveChat final : companion::discovery::LiveChatPort {
        std::optional<companion::discovery::IdentityKey> live_peer(std::uint64_t now_ms) const override {
            return direct_radio().live_peer(now_ms);
        }
        // I-511: also a chat that waits while another holds the radio.
        std::optional<companion::discovery::IdentityKey> working_peer(std::size_t index,
                                                                      std::uint64_t now_ms) const override {
            return direct_radio().working_peer(index, now_ms);
        }
        void asked_again(const companion::discovery::IdentityKey& peer, std::uint64_t now_ms) override {
            ESP_LOGI(kTag, "people nearby: asked to start a working chat again; not answered");
            direct_radio().asked_again(peer, now_ms);
        }
        static_assert(kChats == companion::DirectConversationOwner::kConversations);
    };
    LiveChat live_chat_;
    std::optional<companion::discovery::BoardDiscovery> discovery_;
    companion::discovery::BoardDiscovery::StartCounters logged_counts_{};
    companion::discovery::BoardDiscovery::ProbeCounters logged_probes_{};
    companion::discovery::DiscoveryPeerPolicy* policy_{nullptr};
    companion::discovery::PhoneBoundDiscovery bound_;
    std::uint64_t next_key_try_ms_{0};
    std::uint32_t profile_generation_{0};
    bool profile_loaded_{false}, chat_name_logged_{false};
};

DiscoveryHolder& discovery_holder() {
    static DiscoveryHolder instance;
    return instance;
}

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
        // D-271 checkpoint 2: a begin for a people-nearby start (OTDC role 3
        // or 4) claims it, and the pairing then keeps to its key commitment.
        // Without that start (expired, the phone changed, wrong role or code)
        // the begin is refused: it never runs as a plain code pairing. A plain
        // begin never claims a start.
        std::optional<companion::discovery::PairingStart> found;
        if (request.people_nearby) {
            const auto role = request.role == companion::CompanionEnrollmentRole::initiator
                ? companion::discovery::PairingRole::initiator : companion::discovery::PairingRole::responder;
            const auto now = now_ms();
            found = discovery_holder().bound(now).claim(role, request.pairing_code, now);
            if (!found) {
                ESP_LOGW(kTag, "people nearby: begin refused, no waiting start for this role and code");
                return false;
            }
            ESP_LOGI(kTag, "people nearby: begin claimed its start");
        }
        pending_ = Start{request, slot, found};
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
    bool retire_scope(std::size_t slot, const DirectBinding& binding) override {
        if (pairing_ && pairing_->direct_slot() == std::optional<std::size_t>{slot}) return false;
        // The live chat's rekey borrows the scope: it stops first. Its
        // sharing choice ends with it (D-286).
        if (radio_) radio_->release_slot(slot, &binding);
        return storage_.ready() && storage_.clear_scope(slot);
    }
    std::uint64_t ready_session(const DirectBinding& binding) const override {
        return radio_ ? radio_->ready_session(binding) : 0;
    }
    // I-413: the chat started again keeps the person's sharing choice.
    void replacing(const DirectBinding& old_binding, const DirectBinding& fresh) override {
        if (radio_) radio_->chat_replaced(old_binding, fresh);
    }
    // I-414: Decline tells the other board; the attempt ends by itself after.
    bool decline(const SelectedEnrollmentRequest& request) override {
        return pairing_ != nullptr && pairing_->decline_direct(request);
    }
    bool declined(const SelectedEnrollmentRequest& request) override {
        return pairing_ != nullptr && pairing_->direct_declined(request);
    }
    companion::DirectCodeOutcome code_outcome(const SelectedEnrollmentRequest& request) override {
        return pairing_ != nullptr ? pairing_->direct_code_outcome(request) : companion::DirectCodeOutcome::none;
    }
    bool code_attempt_allowed() override { return pairing_ == nullptr || pairing_->code_attempt_allowed(now_ms()); }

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
        active_start_ = pending_->discovery;
        pending_.reset();
        return true;
    }
    std::optional<companion::discovery::PairingStart> discovery_start(const SelectedEnrollmentRequest& request) override {
        return active_ && same_request(*active_, request) ? active_start_ : std::nullopt;
    }
    void discovery_paired(const companion::discovery::PairingStart& start, std::uint64_t now) override {
        const bool settled = discovery_holder().bound(now).confirm(start, now);
        ESP_LOGI(kTag, "people nearby: pairing reached the picked key, request settled=%u", static_cast<unsigned>(settled));
    }
    void discovery_unanswered(const companion::discovery::PairingStart& start, std::uint64_t now) override {
        discovery_holder().bound(now).unanswered(start, now);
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
    // I-288: the renewal's claim, one durable write per call (the paced owner).
    companion::DirectClaimStep claim_lanes_step(const DirectIdentity& scope, std::uint64_t generation) override {
        auto* packets = pairing_ ? pairing_->shared_storage() : nullptr;
        if (packets == nullptr) return companion::DirectClaimStep::failed;
        lanes_.reset();
        claim_.reset();
        std::optional<PairingNvsStorage::PacketClaim> claimed;
        const auto started_us = esp_timer_get_time();
        const auto step = packets->claim_packets_step(scope, generation, 0, claimed);
        ESP_LOGI(kTag, "chat lanes claim step=%u took=%lu ms", static_cast<unsigned>(step),
                 static_cast<unsigned long>((esp_timer_get_time() - started_us) / 1000));
        if (step == PairingNvsStorage::PacketClaimStep::pending) return companion::DirectClaimStep::pending;
        if (step != PairingNvsStorage::PacketClaimStep::done || !claimed) return companion::DirectClaimStep::failed;
        claim_.emplace(*claimed);
        claim_scope_ = scope;
        claim_generation_ = generation;
        lanes_.emplace(*packets, *claim_);
        ESP_LOGI(kTag, "chat lanes claimed generation=%llu", static_cast<unsigned long long>(generation));
        return companion::DirectClaimStep::done;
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
        std::optional<companion::discovery::PairingStart> discovery;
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
    std::optional<companion::discovery::PairingStart> active_start_;
};

// Requirement 7: the board's location owner gives this board's position for a
// conversation only while the phone's lease names exactly its scope and generation.
class LocationSource final : public companion::DirectLocationSource {
public:
    location::v1::Share direct_share(std::uint64_t scope_id, std::uint64_t generation,
                                     std::uint64_t now_ms) override {
        auto* owner = companion_location_owner_started();
        if (owner) return owner->direct_share(scope_id, generation, now_ms);
        return {false, std::nullopt, location::v1::Source::none, false};  // not known yet (I-537)
    }
    void conversation_ended(std::uint64_t scope_id) override {
        if (auto* owner = companion_location_owner_started()) owner->conversation_ended(scope_id);
    }
    void conversation_replaced(std::uint64_t from_scope_id, std::uint64_t to_scope_id) override {
        if (auto* owner = companion_location_owner_started()) owner->conversation_replaced(from_scope_id, to_scope_id);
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
    // I-347: about 32 KB of chat state, made once in PSRAM at first use like
    // the group messenger, so internal RAM stays for the radio's DMA, BLE and
    // the stacks. The keys it holds are also kept in plain flash (ot_state, no
    // flash encryption), so this weakens nothing. Only the app task and the
    // BLE host task use it; no interrupt does.
    static companion::DirectConversationRadio* const instance = [] {
        using Radio = companion::DirectConversationRadio;
        void* memory = heap_caps_aligned_alloc(alignof(Radio), sizeof(Radio), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (memory == nullptr) {
            ESP_LOGW(kTag, "no PSRAM for the chat radio; internal RAM");
            memory = heap_caps_aligned_alloc(alignof(Radio), sizeof(Radio), MALLOC_CAP_8BIT);
        }
        if (memory == nullptr) {
            ESP_LOGE(kTag, "no memory for the chat radio");
            std::abort();
        }
        ESP_LOGI(kTag, "chat radio bytes=%u psram=%d", static_cast<unsigned>(sizeof(Radio)),
                 esp_ptr_external_ram(memory) ? 1 : 0);
        auto* radio = new (memory) Radio{ports(), radio_proxy(), random_proxy()};
#if OPENTRAIL_RELAY
        radio->use_repeater(true);
        ESP_LOGI(kTag, "relay: chats may go through a MeshTrail Repeater");
#endif
#if OPENTRAIL_BENCH_RELAY_ONLY
        radio->bench_relay_only(true);
        ESP_LOGW(kTag, "relay BENCH ONLY: chat and key renewal frames are taken from a repeater, never directly");
#endif
        return radio;
    }();
    return *instance;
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

void direct_discovery_tick(std::uint64_t now_ms) { discovery_holder().tick(now_ms); }

bool direct_discovery_on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
    return discovery_holder().bound(now_ms).on_frame(data, size, now_ms);
}

bool direct_discovery_next_frame(std::uint64_t now_ms, std::uint8_t* out, std::size_t& size, bool answers_only) {
    return discovery_holder().bound(now_ms).next_frame(now_ms, out, size, answers_only);
}

bool direct_discovery_launch_allowed(std::uint64_t now_ms) { return discovery_holder().launch_allowed(now_ms); }

bool direct_location_audience(std::uint64_t scope_id, std::uint64_t generation) {
    return g_owner != nullptr && companion::direct_location_audience(*g_owner, scope_id, generation);
}

namespace {
// Request location (D-288, D-291 item 3): the location owner's way to the chat radio.
class LocationRequests final : public companion::ConfigurationLocationRequests {
public:
    companion::LocationRequestResult request_location(std::uint64_t scope_id, std::uint64_t now_ms) override {
        using Request = companion::DirectConversationRadio::LocationRequest;
        switch (direct_radio().request_location(scope_id, now_ms)) {
            case Request::sent: return companion::LocationRequestResult::sent;
            case Request::not_sharing: return companion::LocationRequestResult::not_sharing;
            case Request::too_soon: return companion::LocationRequestResult::too_soon;
            case Request::unavailable: break;
        }
        return companion::LocationRequestResult::unavailable;
    }
    std::uint8_t peer_flags(std::uint64_t scope_id, std::uint64_t now_ms) override {
        const auto peer = direct_radio().peer_location(scope_id, now_ms);
        return static_cast<std::uint8_t>((peer.shares ? companion::kConfigurationLocationPeerShares : 0) |
                                         (peer.asked ? companion::kConfigurationLocationRequestOut : 0) |
                                         (peer.no_fix ? companion::kConfigurationLocationPeerNoFix : 0));
    }
};
}  // namespace

companion::ConfigurationLocationRequests& direct_location_requests() {
    static LocationRequests instance;
    return instance;
}

companion::LocationAudienceState direct_location_scope_state(std::uint64_t scope_id) {
    // Unknown until the chat catalog is read; then a choice whose chat is no
    // longer accepted (End, Block, erased) is gone.
    if (g_owner == nullptr || !g_owner->healthy() || scope_id == 0) return companion::LocationAudienceState::unknown;
    for (std::size_t slot = 0; slot < companion::DirectConversationOwner::kConversations; ++slot) {
        const auto entry = g_owner->entry(slot);
        if (entry.state == companion::DirectEntryState::accepted &&
            companion::direct_location_scope_id(entry.binding.scope) == scope_id)
            return companion::LocationAudienceState::live;
    }
    return companion::LocationAudienceState::gone;
}

// MeshTrail Repeater: which way the chat's frames go. Counts only.
static void log_relay() {
#if OPENTRAIL_RELAY
    static companion::DirectConversationRadio::RelayCounters last{};
    static bool last_there = false, last_via = false;
    const auto now_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
    const auto now = direct_radio().relay_counters();
    const bool there = direct_radio().repeater_there(now_ms), via = direct_radio().via_repeater(now_ms);
    if (there != last_there) ESP_LOGI(kTag, "relay: repeater for this chat %s", there ? "found" : "gone");
    if (via != last_via) ESP_LOGI(kTag, "relay: contact reached %s", via ? "through the repeater" : "directly first");
    if (!(now == last))
        ESP_LOGI(kTag,
                 "relay announcements=%u sent=%u from_repeater=%u from_sender=%u copies=%u not_signed=%u "
                 "bench_ignored=%u sign_most_ms=%u keys_sent=%u keys_taken=%u",
                 static_cast<unsigned>(now.announcements), static_cast<unsigned>(now.sent),
                 static_cast<unsigned>(now.from_repeater), static_cast<unsigned>(now.from_sender),
                 static_cast<unsigned>(now.copies), static_cast<unsigned>(now.not_signed),
                 static_cast<unsigned>(now.bench_ignored), static_cast<unsigned>(now.sign_most_us / 1000),
                 static_cast<unsigned>(now.keys_sent), static_cast<unsigned>(now.keys_taken));
    last = now;
    last_there = there;
    last_via = via;
#endif
#if OPENTRAIL_BENCH_RELAY_ONLY
    // Bench only: the line this board needs in the repeater's settings file.
    static std::uint64_t next_key_ms = 0;
    const auto& key = direct_radio().bench_own_key();
    if (key != delivery::relay::PublicKey{} && now_ms >= next_key_ms) {
        next_key_ms = now_ms + 60000;
        char hex[2 * sizeof(key) + 1]{};
        for (std::size_t i = 0; i < key.size(); ++i) std::snprintf(hex + 2 * i, 3, "%02x", key[i]);
        ESP_LOGI(kTag, "relay settings line: device=%s", hex);
    }
#endif
}

void log_direct_location() {
    log_relay();
    static companion::DirectConversationRadio::LocationCounters last{};
    const auto now = direct_radio().location_counters();
    // Counts and the fix's source only, never coordinates (D-286).
    if (now.sent != last.sent)
        ESP_LOGI(kTag, "location sent total=%u source=%s", static_cast<unsigned>(now.sent),
                 now.sent_board != last.sent_board ? "board" : now.sent_phone != last.sent_phone ? "phone" : "-");
    if (now.stops != last.stops) ESP_LOGI(kTag, "location stop sent total=%u", static_cast<unsigned>(now.stops));
    if (now.dropped_at_launch != last.dropped_at_launch)
        ESP_LOGI(kTag, "location dropped at launch (sharing off) total=%u",
                 static_cast<unsigned>(now.dropped_at_launch));
    if (now.received != last.received)
        ESP_LOGI(kTag, "location received total=%u", static_cast<unsigned>(now.received));
    // Request location, counts only.
    if (now.requests_sent != last.requests_sent)
        ESP_LOGI(kTag, "location request sent total=%u", static_cast<unsigned>(now.requests_sent));
    if (now.requests_received != last.requests_received)
        ESP_LOGI(kTag, "location request received total=%u", static_cast<unsigned>(now.requests_received));
    if (now.requests_answered != last.requests_answered)
        ESP_LOGI(kTag, "location request answered total=%u", static_cast<unsigned>(now.requests_answered));
    if (now.requests_refused != last.requests_refused)
        ESP_LOGI(kTag, "location request refused total=%u", static_cast<unsigned>(now.requests_refused));
    // I-412: "no position right now", sent and received.
    if (now.requests_answered_none != last.requests_answered_none)
        ESP_LOGI(kTag, "location request answered no position total=%u",
                 static_cast<unsigned>(now.requests_answered_none));
    if (now.none_received != last.none_received)
        ESP_LOGI(kTag, "location no position received total=%u", static_cast<unsigned>(now.none_received));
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
    // D-287: the chat name exchange, counts only (never the name).
    static companion::DirectConversationRadio::NameCounters last_names{};
    const auto names = direct_radio().name_counters();
    if (names.sent != last_names.sent) ESP_LOGI(kTag, "chat name sent total=%u", static_cast<unsigned>(names.sent));
    if (names.received != last_names.received)
        ESP_LOGI(kTag, "chat name received total=%u", static_cast<unsigned>(names.received));
    if (names.unanswered != last_names.unanswered)
        ESP_LOGI(kTag, "chat name not acknowledged total=%u", static_cast<unsigned>(names.unanswered));
    last_names = names;
    // I-373: the contact secret's halves, counts only (never the bytes).
    static companion::DirectConversationRadio::SecretCounters last_secret{};
    const auto secret = direct_radio().secret_counters();
    if (secret.sent != last_secret.sent)
        ESP_LOGI(kTag, "contact secret half sent total=%u", static_cast<unsigned>(secret.sent));
    if (secret.received != last_secret.received)
        ESP_LOGI(kTag, "contact secret half received total=%u", static_cast<unsigned>(secret.received));
    if (secret.unanswered != last_secret.unanswered)
        ESP_LOGI(kTag, "contact secret half not acknowledged total=%u", static_cast<unsigned>(secret.unanswered));
    if (secret.unsaved != last_secret.unsaved)
        ESP_LOGW(kTag, "contact secret half not saved total=%u", static_cast<unsigned>(secret.unsaved));
    if (secret.not_trusted != last_secret.not_trusted)
        ESP_LOGW(kTag, "contact secret: device not on the trust list total=%u",
                 static_cast<unsigned>(secret.not_trusted));
    last_secret = secret;
    // I-320: an unanswered text leaves the chat Ready; keys renew beside it.
    static std::uint32_t last_unanswered = 0;
    static bool last_renewing = false;
    const auto unanswered = direct_radio().unanswered_total();
    const auto renewing = direct_radio().renewing_beside_live_keys();
    if (unanswered != last_unanswered)
        ESP_LOGI(kTag, "chat: no answer from the other board total=%u; chat stays ready",
                 static_cast<unsigned>(unanswered));
    if (renewing && !last_renewing) ESP_LOGI(kTag, "chat: renewing keys beside the live ones");
    if (!renewing && last_renewing) ESP_LOGI(kTag, "chat: renewal beside live keys over");
    last_unanswered = unanswered;
    last_renewing = renewing;
}

companion::ConfigurationDirectBackend& companion_direct_backend(
    companion::DeviceNameAuthoritySource& authority) {
    auto& p = ports();
    auto& radio = direct_radio();
    static companion::DirectConversationOwner owner{p.storage(), p, radio};
    static companion::ConfigurationDirectOwner backend{authority, owner, p, &radio, &phone_approvals(),
                                                      &discovery_holder()};
    static LocationSource location;
    // D-295: trusted devices and contacts-only, bound before the catalog is
    // read. About 2.4 KB (keys and the record buffer), made once in PSRAM like
    // the chat radio so internal RAM does not grow (I-347). Identity keys only,
    // no secrets.
    static companion::DirectTrust* const trust = [] {
        using Trust = companion::DirectTrust;
        void* memory = heap_caps_aligned_alloc(alignof(Trust), sizeof(Trust), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (memory == nullptr) memory = heap_caps_aligned_alloc(alignof(Trust), sizeof(Trust), MALLOC_CAP_8BIT);
        if (memory == nullptr) {
            ESP_LOGE(kTag, "no memory for the trusted devices");
            std::abort();
        }
        return new (memory) Trust{targets::heltec_v4_bench::direct_trust_storage()};
    }();
    // I-373 follow-up: how much of the small, shared default NVS is free, to
    // set how many contacts the trust list can hold (each used entry costs
    // about 5 NVS entries, the header 3).
    {
        nvs_stats_t stats{};
        if (nvs_get_stats(nullptr, &stats) == ESP_OK) {
            (void)trust->load();
            ESP_LOGI(kTag, "default NVS entries used=%u free=%u available=%u total=%u; trusted devices=%u",
                     static_cast<unsigned>(stats.used_entries), static_cast<unsigned>(stats.free_entries),
                     static_cast<unsigned>(stats.available_entries), static_cast<unsigned>(stats.total_entries),
                     static_cast<unsigned>(trust->size()));
        }
    }
    static companion::discovery::ConversationPeerPolicy policy{owner};
    owner.bind_trust(trust);
    // I-538: ended chats whose link stays for location, read with the catalog.
    static companion::DirectEndedChats ended{targets::heltec_v4_bench::direct_ended_storage()};
    owner.bind_ended(&ended, &radio);
    discovery_holder().bind_policy(policy);
    g_owner = &owner;
    // I-288: a chat renewal takes one durable step per main-loop pass.
    owner.set_paced(true);
    discovery_holder().bind(authority);
    radio.bind(owner);
    radio.bind_location(&location);
    p.bind(authority, owner, radio);
    return backend;
}

#if OPENTRAIL_GROUPS_NEARBY
companion::DirectConversationOwner* direct_conversation_owner() { return g_owner; }
#endif

}  // namespace opentrail::target::heltec_v4_bench
