#include "board_group_join_runtime.hpp"
#include "board_device_features.hpp"

#include <algorithm>
#include <cstring>
#include <optional>

#include "board_direct_runtime.hpp"
#include "board_messaging_runtime.hpp"
#include "board_kind.hpp"
#include "board_pairing_runtime.hpp"
#include "companion_group_runtime.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "heltec_enrollment_identity_owner.hpp"
#include "opentrail/companion_group_owner.hpp"
#include "opentrail/group_invite_routes.hpp"
#include "opentrail/group_qr_member_recovery.hpp"
#include "opentrail/group_qr_join_board_authority.hpp"
#include "opentrail/group_qr_join_conversation.hpp"
#include "opentrail/group_qr_join_review.hpp"
#include "opentrail/enrollment_session_review_device_port.hpp"
#include "opentrail/group_qr_pair_key_room.hpp"
#include "opentrail/group_qr_pair_keys.hpp"
#include "opentrail/group_qr_receipts.hpp"
#include "pairing_nvs_storage.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr char kTag[] = "group_join";
namespace roster = identity::roster;
namespace qr = identity::roster::qr;
using security_evaluation::GroupQrJoinBoardAuthority;
using security_evaluation::GroupQrJoinConversation;
using Phase = GroupQrJoinConversation::Phase;
constexpr std::uint64_t kPrepareRetryMs = 5000;
// A finished join keeps answering the peer's repeats of its last receipt.
constexpr std::uint64_t kLingerMs = 10000;
// A review not ready for this long is logged once (I-552); after a page it is
// normally ready again within a few passes (I-201).
constexpr std::uint64_t kReviewWaitLogMs = 2000;

// The time now, not the pass's: a pass can take a second.
std::uint64_t clock_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

bool live_invite(const qr::LocalInvites& invites, std::uint64_t now) {
    for (const auto& invite : invites) {
        std::uint64_t end = 0;
        if (invite.issued != nullptr && invite.timing.deadline(end) && now >= invite.timing.invitation_issued &&
            now < end) return true;
    }
    return false;
}

// The invite this join runs with keeps the route it was opened with.
qr::Route route_of(const GroupQrJoinConversation& conversation) { return qr::expected_route(conversation.route()); }

const char* phase_name(Phase phase) {
    switch (phase) {
    case Phase::idle: return "idle";
    case Phase::handshake: return "handshake";
    case Phase::admission: return "admission";
    case Phase::confirmation: return "confirmation";
    case Phase::prepared: return "prepared";
    case Phase::committing: return "committing";
    case Phase::committed: return "committed";
    case Phase::aborted: return "aborted";
    case Phase::failed: return "failed";
    }
    return "?";
}

// I-424 (bench 2026-12-21): the admin's join into a new group aborted with
// staged=0 (status=2): all four pair-key places were held, one by a group the
// board no longer held. A join that finds no room first frees the places of
// groups this board neither holds nor is about to hold
// (persistence::free_pair_key_room says which). `fresh`: groups whose join
// this board committed since it started (their roster may still be coming).
void reclaim_pair_key_places(persistence::GroupQrPairKeys& keys, std::uint64_t joining, const std::uint64_t* fresh,
                             std::size_t fresh_count) {
    auto* owner = companion_group_owner_started();
    std::array<std::uint64_t, companion::kConfigurationGroupSlots> held{};
    std::size_t held_count = 0;
    persistence::GroupQrPairKeyRoom room{};
    room.held_known = owner != nullptr && owner->messaging_held_groups(held, held_count);
    room.held = held.data();
    room.held_count = held_count;
    std::uint32_t version = 0;
    room.leave = group_leave_kept(room.leave_group, version);
    room.joining = joining;
    room.fresh = fresh;
    room.fresh_count = fresh_count;
    std::size_t dropped = 0;
    const auto result = persistence::free_pair_key_room(keys, room, dropped);
    if (result == persistence::GroupQrPairKeyError::storage_failure) companion_group_pair_keys_reopen();
    ESP_LOGI(kTag, "pair keys: places of groups no longer held freed=%u (status=%u)", static_cast<unsigned>(dropped),
             static_cast<unsigned>(result));
}
}  // namespace

struct BoardGroupJoinRuntime::Parts final : security_evaluation::GroupQrJoinBoardState,
                                            security_evaluation::GroupQrJoinIdentity,
                                            security_evaluation::GroupQrJoinReviewPorts {
    explicit Parts(BoardGroupJoinRuntime& runtime) : owner(runtime) {}

    // GroupQrJoinReviewPorts: a fresh one-shot port on the board's single
    // display owner for each review. D-271: the QR route approves its own
    // pages (showing and scanning the invitation is the consent; the session's
    // peer is fixed by the signed invitation and the Start). No button.
    using Device = security_evaluation::EnrollmentSessionReviewDevicePort<ApprovingReviewInput>;
    // I-552: a board without a display has no page to wait for.
    security_evaluation::EnrollmentSessionDevicePort* open() override {
        if constexpr (!board_has_display(kBuiltBoard)) return &no_display.emplace(owner.now_);
        else return &device.emplace(input);
    }
    void close() override {
        device.reset();
        no_display.reset();
    }

    // I-552: a join that waits for its review says so, once per wait.
    void log_review_wait() {
        if (!desk->not_ready()) {
            review_wait_since.reset();
            review_wait_logged = false;
        } else if (!review_wait_since) {
            review_wait_since = owner.now_;
        } else if (!review_wait_logged && owner.now_ - *review_wait_since >= kReviewWaitLogMs) {
            review_wait_logged = true;
            ESP_LOGW(kTag, "review not ready for %u ms; the join waits for it",
                     static_cast<unsigned>(owner.now_ - *review_wait_since));
        }
    }

    // GroupQrJoinBoardState
    std::uint64_t now() const override { return owner.now_; }
    qr::LocalInvites issued_invites() const override {
        auto* group = companion_group_owner_started();
        return group ? group->issued_invites() : qr::LocalInvites{};
    }
    const qr::DescriptorBytes* pending_join() const override {
        auto* group = companion_group_owner_started();
        const auto* pending = group ? group->pending_join(owner.now_) : nullptr;
        return pending ? &pending->wire : nullptr;
    }
    bool approve(qr::Review review, qr::Side side, const qr::Descriptor& d, const roster::PublicKey& peer,
                 const roster::Digest& value) const override {
        // Answers only from the review this board showed; poll() shows it.
        if (!desk || !signer || !conversation) return false;
        return desk->approve({review, side, signer->public_key(), peer, value, d.group, conversation->deadline()});
    }

    bool successor_readback(const std::uint8_t* bytes, std::size_t size) const override {
        auto* group = companion_group_owner_started();
        qr::Descriptor d{};
        return group && conversation && qr::verify_descriptor(conversation->invite(), crypto, d, route_of(*conversation)) &&
               group->qr_join_successor_readback(d, bytes, size);
    }

    // D-353: this board's step, oldest partner step and features, signed into
    // its admission frame.
    qr::Compatibility local_compatibility() const override {
        return {companion::kProtocolStep, kBoardOldestPartnerStep, kBoardDeviceFeatures};
    }

    // I-158: this board's public name, signed into its admission frame.
    std::size_t local_name(qr::MemberName& out) const override {
        std::array<char, roster::kMaximumAliasBytes> alias{};
        std::size_t size = 0;
        if (!board_public_alias(alias, size) || size > out.size()) return 0;
        out.fill(0);
        std::memcpy(out.data(), alias.data(), size);
        return size;
    }

    // GroupQrJoinIdentity: Noise begins inside the identity owner's call.
    struct NoiseStart {
        security_evaluation::GroupQrNoiseBinding& binding;
        qr::Side side;
        const roster::PublicKey& peer;
        const ot_noise_xk_keypair& ephemeral;
        const roster::Digest& scope;
    };
    static bool begin_with_static(void* context, const std::array<std::uint8_t, 32>& x25519) {
        auto& start = *static_cast<NoiseStart*>(context);
        ot_noise_xk_keypair local{};
        std::memcpy(local.secret, x25519.data(), sizeof local.secret);
        const bool ok = crypto_scalarmult_curve25519_base(local.public_key, local.secret) == 0 &&
                        start.binding.begin(start.side, local, start.peer, start.ephemeral, start.scope);
        sodium_memzero(&local, sizeof local);
        return ok;
    }
    // I-562: all five places of this group are taken and the roster has room,
    // so at least one place is a removed member's: the pair stayed to tell it.
    // Kept: everyone on the present roster, and a joiner whose committed
    // receipt names this roster version (its roster N+1 is still to come).
    void free_removed_member_place(persistence::GroupQrPairKeys& keys, const qr::Descriptor& d) {
        auto* group = companion_group_owner_started();
        std::array<roster::PublicKey, roster::kMaximumMembers + persistence::GroupQrReceipts::kSlots> keep{};
        std::array<roster::PublicKey, persistence::GroupQrPairKeys::kGroups * persistence::GroupQrPairKeys::kPeers> told{};
        persistence::GroupQrPairPlaceRoom room{};
        room.group = d.group;
        if (group != nullptr && receipts && group->qr_join_roster(d, join_current)) {
            for (std::size_t i = 0; i < join_current.member_count; ++i)
                keep[room.keep_count++] = join_current.members[i].key;
            for (std::size_t i = 0; i < persistence::GroupQrReceipts::kSlots; ++i) {
                const auto kept = receipts->at(i);
                if (kept && kept->decision.side == qr::Side::admin && kept->decision.kind == qr::Kind::committed &&
                    kept->state.group == d.group && kept->state.roster_version == d.roster_version)
                    keep[room.keep_count++] = kept->state.joiner;
            }
            room.keep = keep.data();
        }
        for (std::size_t g = 0; g < persistence::GroupQrPairKeys::kGroups; ++g) {
            for (std::size_t p = 0; p < persistence::GroupQrPairKeys::kPeers; ++p) {
                std::uint64_t held = 0;
                persistence::GroupQrPairKeys::Entry kept{};
                if (keys.at(g, p, held, kept) && held == d.group && group_removal_taken(held, kept.peer))
                    told[room.told_count++] = kept.peer;
                sodium_memzero(&kept, sizeof kept);
            }
        }
        room.told = told.data();
        std::size_t dropped = 0;
        const auto result = persistence::free_pair_place(keys, room, dropped);
        if (result == persistence::GroupQrPairKeyError::storage_failure) companion_group_pair_keys_reopen();
        ESP_LOGI(kTag, "pair keys: place of a removed member freed=%u told=%u (status=%u)",
                 static_cast<unsigned>(dropped), static_cast<unsigned>(room.told_count), static_cast<unsigned>(result));
    }

    // #546 review: the join's pair keys are staged before this board's prepared
    // receipt; refused (no room, or the write failed) aborts the join.
    bool stage_pair_keys(const qr::DescriptorBytes& invite, const roster::PublicKey& peer, std::uint32_t epoch,
                         const roster::Digest& transaction, const security_evaluation::GroupQrNoiseBinding::Key& transmit,
                         const security_evaluation::GroupQrNoiseBinding::Key& receive) override {
        qr::Descriptor d{};
        auto* keys = companion_group_pair_keys();
        if (!qr::verify_descriptor(invite, crypto, d, route_of(*conversation)) || keys == nullptr) return false;
        persistence::GroupQrPairKeys::Entry entry{};
        entry.peer = peer;
        entry.epoch = epoch;
        entry.transaction = transaction;
        entry.transmit = transmit;
        entry.receive = receive;
        if (!keys->can_take(d.group, peer)) {
            reclaim_pair_key_places(*keys, d.group, owner.fresh_groups_.data(), owner.fresh_groups_.size());
            keys = companion_group_pair_keys();
            if (keys != nullptr && !keys->can_take(d.group, peer)) {
                free_removed_member_place(*keys, d);
                keys = companion_group_pair_keys();
            }
            if (keys == nullptr) {
                sodium_memzero(&entry, sizeof entry);
                return false;
            }
        }
        const auto staged = keys->stage(d.group, entry);
        sodium_memzero(&entry, sizeof entry);
        if (staged == persistence::GroupQrPairKeyError::storage_failure) companion_group_pair_keys_reopen();
        ESP_LOGI(kTag, "pair keys: staged=%u (status=%u)", static_cast<unsigned>(staged == persistence::GroupQrPairKeyError::none),
                 static_cast<unsigned>(staged));
        return staged == persistence::GroupQrPairKeyError::none;
    }

    bool begin_noise(security_evaluation::GroupQrNoiseBinding& binding, qr::Side side, const roster::PublicKey& peer,
                     const ot_noise_xk_keypair& ephemeral, const roster::Digest& scope) override {
        if (!owner.identity_free()) return false;
        NoiseStart start{binding, side, peer, ephemeral, scope};
        if (owner.messaging_ && owner.messaging_->owns_enrollment_identity())
            return owner.messaging_->use_group_join_static(&begin_with_static, &start);
        // F9: a live direct chat holds it; use that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->use_group_join_static(&begin_with_static, &start);
        return targets::heltec_v4_bench::use_retained_group_join_static(&begin_with_static, &start);
    }

    // The QR-frame-only signer, through whichever owner holds the identity.
    static bool read_key(void* context, roster::PublicKey& key) {
        auto& runtime = *static_cast<BoardGroupJoinRuntime*>(context);
        if (!runtime.identity_free()) return false;
        if (runtime.messaging_ && runtime.messaging_->owns_enrollment_identity())
            return runtime.messaging_->read_group_roster_key(key);
        // F9: a live direct chat holds it; use that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->read_group_roster_key(key);
        return targets::heltec_v4_bench::read_retained_group_roster_key(key);
    }
    static bool sign_frame(void* context, const std::uint8_t* bytes, std::size_t size, roster::Signature& out) {
        auto& runtime = *static_cast<BoardGroupJoinRuntime*>(context);
        if (!runtime.identity_free()) return false;
        if (runtime.messaging_ && runtime.messaging_->owns_enrollment_identity())
            return runtime.messaging_->sign_qr_join_frame(bytes, size, out);
        // F9: a live direct chat holds it; use that live copy (one owner).
        if (auto* direct = ::opentrail::target::heltec_v4_bench::direct_identity_holder()) return direct->sign_qr_join_frame(bytes, size, out);
        return targets::heltec_v4_bench::sign_retained_qr_join_frame(bytes, size, out);
    }

    BoardGroupJoinRuntime& owner;
    security_evaluation::AutomaticReviewApprover approver{};
    ApprovingReviewInput input{owner.input_, approver};
    HeltecGroupRosterCrypto crypto;
    GroupNvsStorage storage{GroupNvsStorage::Store::qr_receipts};
    std::optional<HeltecQrJoinSigner> signer;
    std::optional<persistence::GroupQrReceipts> receipts;
    std::optional<GroupQrJoinBoardAuthority> admin_authority, joiner_authority;
    std::optional<GroupQrJoinConversation> conversation;
    roster::BootToken boot{};
    std::optional<Device> device;
    std::optional<security_evaluation::NoDisplayReviewPort> no_display;
    std::optional<std::uint64_t> review_wait_since;
    bool review_wait_logged{false};
    mutable std::optional<security_evaluation::GroupQrJoinReviewDesk> desk;
    std::optional<companion::GroupQrMemberRecovery> recovery;
    // Admin board, roster N+1 (add_member): static storage, not the task stack.
    roster::Roster join_current{}, join_next{};
    std::array<std::uint8_t, roster::kMaximumRosterBytes> join_signed{};
};

std::optional<BoardGroupJoinRuntime::Parts>& BoardGroupJoinRuntime::parts_storage() {
    // Fixed storage on the app task, outside its stack.
    static std::optional<Parts> parts;
    return parts;
}

BoardGroupJoinRuntime::BoardGroupJoinRuntime(HeltecEnrollmentInputArbiter& input, security::SecureRandomSource& random)
    : input_(input), random_(random) {}

BoardGroupJoinRuntime::~BoardGroupJoinRuntime() { close(); }

void BoardGroupJoinRuntime::attach(BoardPairingRuntime* pairing, BoardMessagingRuntime* messaging) {
    pairing_ = pairing;
    messaging_ = messaging;
}

bool BoardGroupJoinRuntime::identity_free() const {
    return !(pairing_ && pairing_->owns_enrollment_identity());
}

bool BoardGroupJoinRuntime::prepare() {
    auto& storage = parts_storage();
    auto& parts = storage.emplace(*this);
    auto& signer = parts.signer.emplace(HeltecQrJoinSigner::Source{this, &Parts::read_key, &Parts::sign_frame});
    const auto filled = random_.fill(parts.boot.data(), parts.boot.size());
    if (!signer.ready() || !filled.ok() || filled.bytes_written != parts.boot.size() || !parts.storage.ready()) {
        storage.reset();
        return false;
    }
    auto& receipts = parts.receipts.emplace(parts.storage, signer.public_key());
    using Error = persistence::GroupQrReceiptError;
    const auto opened = receipts.reopen();
    if (opened != Error::none && opened != Error::missing) {
        ESP_LOGE(kTag, "receipts reopen error=%u", static_cast<unsigned>(opened));
        parts.storage.retire();
        storage.reset();
        return false;
    }
    parts.desk.emplace(parts, parts.boot);
    parts.admin_authority.emplace(qr::Side::admin, signer.public_key(), parts.crypto, parts, receipts);
    parts.joiner_authority.emplace(qr::Side::joiner, signer.public_key(), parts.crypto, parts, receipts);
    parts_ = &parts;
    ESP_LOGI(kTag, "ready receipts=%s", opened == Error::none ? "kept" : "none");
    return true;
}

bool BoardGroupJoinRuntime::on_receive(const std::uint8_t* bytes, std::size_t size, std::uint64_t now_ms) {
    if (!security_evaluation::qr_join::is_join_frame(bytes, size)) return false;
    now_ = now_ms;
    const bool used = parts_ && parts_->conversation;
    if (used) {
        (void)parts_->conversation->receive(bytes, size);
        pace_.received(clock_ms());
    }
    ESP_LOGI(kTag, "rx bytes=%u used=%u", static_cast<unsigned>(size), static_cast<unsigned>(used));
    return true;
}

void BoardGroupJoinRuntime::service(std::uint64_t now_ms) {
    advance(now_ms);
#if OPENTRAIL_GROUPS_NEARBY
    // Also while a finished join still waits for its roster N+1: another
    // approval now could make that roster out of date.
    group_any_join_running(active() || (parts_ && parts_->recovery && parts_->recovery->pending()));
#endif
    publish(now_ms);
}

void BoardGroupJoinRuntime::advance(std::uint64_t now_ms) {
    now_ = now_ms;
    if (closed_ || !identity_free()) return;
    auto* group = companion_group_owner_started();
    if (group == nullptr) return;
    if (!parts_) {
        // Also once after boot: kept committed joins may still need roster N+1 (I-113).
        const bool wanted = !recovery_checked_ || group->pending_join(now_ms) != nullptr ||
                            live_invite(group->issued_invites(), now_ms);
        if (!wanted || now_ms < retry_at_) return;
        if (!prepare()) {
            retry_at_ = now_ms + kPrepareRetryMs;
            return;
        }
    }
    auto& parts = *parts_;
    if (parts.conversation) {
        auto& conversation = *parts.conversation;
        // The board review runs between session operations, never inside one.
        parts.desk->poll();
        parts.log_review_wait();
        if (parts.desk->refused()) {
            ESP_LOGI(kTag, "review refused or ended; cancelling the join");
            parts.desk->reset();
            conversation.cancel();
        }
        const auto before = conversation.phase();
        conversation.service();
        const auto phase = conversation.phase();
        if (phase != before) ESP_LOGI(kTag, "phase %s -> %s", phase_name(before), phase_name(phase));
        const bool finished = phase == Phase::committed || phase == Phase::aborted || phase == Phase::failed;
        // #579 review: while this admin's started join runs, no new Invite for
        // its group (the descriptor is checked once per join).
        if (conversation.side() == qr::Side::admin && phase != Phase::idle && !finished) {
            if (running_group_ == 0) {
                qr::Descriptor d{};
                if (qr::verify_descriptor(conversation.invite(), parts.crypto, d, route_of(conversation))) running_group_ = d.group;
            }
        } else {
            running_group_ = 0;
        }
        group_qr_join_running(running_group_);
        // I-550 (bench 2026-12-26): the last receipt waited 4 s in the radio
        // queue behind this work, and the other board with it. The receipt and
        // the staged keys are stored already; a restart here is recovered.
        if (finished && linger_until_ == 0 &&
            !pace_.last_receipt_first(conversation.owes_last_receipt(), now_ms)) {
            linger_until_ = now_ms + kLingerMs;
            pace_.finished(now_ms);
            GroupQrJoinConversation::Key transmit{}, receive{};
            // #546 review: the staged keys go into place first, then roster N+1.
            if (phase == Phase::committed && conversation.pair_keys(transmit, receive))
                activate_pair(parts, transmit, receive);
            if (phase == Phase::committed && conversation.side() == qr::Side::admin) add_member(*group, parts);
            sodium_memzero(transmit.data(), transmit.size());
            sodium_memzero(receive.data(), receive.size());
        }
        const bool idle_admin = phase == Phase::idle &&
            (!live_invite(group->issued_invites(), now_ms) || group->pending_join(now_ms) != nullptr);
        if (finished) parts.desk->reset();
        if ((linger_until_ != 0 && now_ms >= linger_until_) || idle_admin) {
            if (phase == Phase::committed && conversation.side() == qr::Side::admin) {
                qr::Descriptor d{};
                if (qr::verify_descriptor(conversation.invite(), parts.crypto, d, route_of(conversation))) (void)group->revoke_qr_join_invite(d);
            }
#if OPENTRAIL_GROUPS_NEARBY
            // One approval is one join, whatever its result: a device that was
            // blocked or turned away meanwhile must not start again with it.
            if (phase != Phase::committed && conversation.side() == qr::Side::admin &&
                route_of(conversation) == qr::Route::approved) {
                qr::Descriptor d{};
                if (qr::verify_descriptor(conversation.invite(), parts.crypto, d, qr::Route::approved))
                    (void)group->revoke_qr_join_invite(d);
            }
            // The joiner's side too: nothing waits for this invite any more.
            if (conversation.side() == qr::Side::joiner && last_opened_) group->join_ended(*last_opened_);
#endif
            parts.desk->reset();
            parts.conversation.reset();
            running_group_ = 0;
            group_qr_join_running(0);
            linger_until_ = 0;
            awaiting_launch_ = false;
            pace_.reset();
        }
        return;
    }
    // Between joins: every kept committed admin join ends with its joiner in
    // roster N+1, retried after storage or signer failures (I-113).
    reconcile_staged_keys(parts);
    if (!parts.recovery) parts.recovery.emplace(*group);
    if (parts.recovery->reconcile(*parts.receipts, now_ms) != 0) ESP_LOGI(kTag, "roster N+1 recovered from a kept receipt");
    recovery_checked_ = true;
    if (const auto* pending = group->pending_join(now_ms);
        pending && (!last_opened_ || *last_opened_ != pending->descriptor.invite_id)) {
        last_opened_ = pending->descriptor.invite_id;
        ++conversation_serial_;
        pace_.reset();
        auto& conversation = parts.conversation.emplace(qr::Side::joiner, parts.crypto, *parts.signer,
                                                        *parts.joiner_authority, parts, random_, parts.boot);
        const qr::Timing timing{pending->deadline_ms - qr::kRequestMs, pending->deadline_ms - qr::kRequestMs};
        const bool opened = conversation.open(pending->wire, timing, GroupQrJoinBoardAuthority::kFirstPairEpoch,
                                              qr::expected_route(pending->descriptor.route));
        ESP_LOGI(kTag, "joiner open=%u", static_cast<unsigned>(opened));
        return;
    }
    if (live_invite(group->issued_invites(), now_ms)) {
        ++conversation_serial_;
        pace_.reset();
        parts.conversation.emplace(qr::Side::admin, parts.crypto, *parts.signer, *parts.admin_authority, parts,
                                   random_, parts.boot);
        ESP_LOGI(kTag, "admin listening");
    }
}

// D-179: keep the pair's keys, only after this board's committed QR receipt
// reads back for exactly this join. Both boards do this.
void BoardGroupJoinRuntime::activate_pair(Parts& parts, const std::array<std::uint8_t, 32>& transmit,
                                          const std::array<std::uint8_t, 32>& receive) {
    auto& conversation = *parts.conversation;
    qr::Descriptor d{};
    if (!qr::verify_descriptor(conversation.invite(), parts.crypto, d, route_of(conversation))) return;
    const auto kept = parts.receipts->find(d.invite_id);
    if (!kept || kept->decision.kind != qr::Kind::committed || kept->peer != conversation.peer() ||
        !parts.receipts->readback(*kept)) {
        ESP_LOGW(kTag, "pair keys: committed receipt did not read back; nothing kept");
        return;
    }
    auto* keys = companion_group_pair_keys();
    if (keys == nullptr) {
        ESP_LOGW(kTag, "pair keys: storage unavailable");
        return;
    }
    // The keys staged before the prepared receipt go into place (D-338: a
    // board let back in after it lost the group takes its pair's place).
    (void)transmit;
    (void)receive;
    const auto stored = keys->promote(kept->decision.transaction);
    if (stored != persistence::GroupQrPairKeyError::none) companion_group_pair_keys_reopen();
    ESP_LOGI(kTag, "pair keys: kept=%u", static_cast<unsigned>(stored == persistence::GroupQrPairKeyError::none));
    // #549 review: a waiting leave of this group is over (a rejoin keeps the
    // member's added_in, so the messenger cannot tell from the roster).
    if (stored == persistence::GroupQrPairKeyError::none) {
        note_fresh_group(d.group);
        group_join_completed(d.group);
    }
}

void BoardGroupJoinRuntime::note_fresh_group(std::uint64_t group) {
    if (group == 0 || std::find(fresh_groups_.begin(), fresh_groups_.end(), group) != fresh_groups_.end()) return;
    fresh_groups_[fresh_next_] = group;
    fresh_next_ = (fresh_next_ + 1) % fresh_groups_.size();
}

void BoardGroupJoinRuntime::reconcile_staged_keys(Parts& parts) {
    auto* keys = companion_group_pair_keys();
    std::uint64_t group = 0;
    persistence::GroupQrPairKeys::Entry entry{};
    if (now_ < reconcile_at_) return;
    if (keys == nullptr || !parts.receipts || !keys->staged(group, entry)) return;
    const auto transaction = entry.transaction;
    const auto failed = [this] {
        constexpr std::uint64_t kFirstMs = 30000, kMostMs = 600000;
        reconcile_backoff_ms_ = reconcile_backoff_ms_ == 0 ? kFirstMs : std::min(kMostMs, reconcile_backoff_ms_ * 2);
        reconcile_at_ = now_ + reconcile_backoff_ms_;
        companion_group_pair_keys_reopen();
    };
    sodium_memzero(&entry, sizeof entry);
    for (std::size_t i = 0; i < persistence::GroupQrReceipts::kSlots; ++i) {
        const auto kept = parts.receipts->at(i);
        if (!kept || kept->decision.transaction != transaction || !parts.receipts->readback(*kept)) continue;
        if (kept->decision.kind == qr::Kind::committed) {
            const auto stored = keys->promote(transaction);
            if (stored != persistence::GroupQrPairKeyError::none) failed();
            else {
                reconcile_backoff_ms_ = 0;
                note_fresh_group(group);
            }
            ESP_LOGI(kTag, "pair keys: staged keys of a kept commit put in place=%u",
                     static_cast<unsigned>(stored == persistence::GroupQrPairKeyError::none));
        } else if (kept->decision.kind == qr::Kind::aborted) {
            if (keys->drop_staged() != persistence::GroupQrPairKeyError::none) failed();
            else reconcile_backoff_ms_ = 0;
            ESP_LOGI(kTag, "pair keys: staged keys of an aborted join dropped");
        }
        return;
    }
}

// Admin board, once: roster N+1 with the joiner as a new member, signed by
// this board, stored and read back, then confirmed by the QR session.
void BoardGroupJoinRuntime::add_member(companion::ConfigurationGroupOwner& group, Parts& parts) {
    auto& conversation = *parts.conversation;
    qr::Descriptor d{};
    // I-149: the rosters and signed bytes live in Parts, not on the app task stack.
    auto& current = parts.join_current;
    auto& next = parts.join_next;
    current = {};
    next = {};
    std::array<char, roster::kMaximumAliasBytes> alias{};
    std::size_t alias_size = 0;
    // I-158: the joiner's own public name from its signed admission frame, or
    // "Member N" when it sent none, it is not a usable alias, or it is taken.
    if (!qr::verify_descriptor(conversation.invite(), parts.crypto, d, route_of(conversation)) ||
        !group.qr_join_roster(d, current) ||
#if OPENTRAIL_GROUPS_NEARBY
        // An approved device joins under the name its admin approved, whatever
        // name it sends inside the join.
        !group.join_member_alias(d, current, conversation.peer_name(), alias, alias_size)) {
#else
        !companion::ConfigurationGroupOwner::qr_join_member_alias(current, conversation.peer_name(), alias,
                                                                  alias_size)) {
#endif
        ESP_LOGW(kTag, "roster N+1: current roster unavailable");
        return;
    }
    const std::string_view name{alias.data(), alias_size};
    if (!conversation.successor(current, name, next)) {
        ESP_LOGW(kTag, "roster N+1: session refused");
        return;
    }
    auto& signed_roster = parts.join_signed;
    signed_roster = {};
    std::size_t size = 0;
    const auto status = group.add_qr_join_member(d, conversation.peer(), name, signed_roster.data(),
                                                 signed_roster.size(), size);
    if (status != companion::GroupConfigurationStatus::ok) {
        ESP_LOGW(kTag, "roster N+1: store status=%u", static_cast<unsigned>(status));
        return;
    }
    const bool member = conversation.membership(current, name, signed_roster.data(), size);
    ESP_LOGI(kTag, "roster N+1: version=%u members=%u confirmed=%u", static_cast<unsigned>(next.version),
             static_cast<unsigned>(next.member_count), static_cast<unsigned>(member));
}

// F8 step 2e: the step the app shows, computed on the app task after each
// poll. No radio input sets it directly.
void BoardGroupJoinRuntime::publish(std::uint64_t now_ms) {
    using Step = companion::GroupJoinStep;
    using JoinSide = companion::GroupJoinSide;
    constexpr std::uint64_t kResultMs = 60000;
    companion::GroupJoinProgress progress{};
    const bool result_live = result_until_ != 0 && now_ms < result_until_;
    if (!result_live) result_until_ = 0;
    const auto* conversation = parts_ && parts_->conversation ? &*parts_->conversation : nullptr;
    if (conversation && conversation_serial_ != progress_serial_) {
        progress_serial_ = conversation_serial_;
        progress_group_ = 0;
    }
    if (conversation && !(conversation->phase() == Phase::idle && result_live)) {
        const auto phase = conversation->phase();
        progress.side = conversation->side() == qr::Side::admin ? JoinSide::admin : JoinSide::joiner;
        if (progress_group_ == 0) {
            qr::Descriptor d{};
            if (phase != Phase::idle) {
                if (qr::verify_descriptor(conversation->invite(), parts_->crypto, d, route_of(*conversation))) progress_group_ = d.group;
            } else if (auto* group = companion_group_owner_started()) {
                for (const auto& invite : group->issued_invites())
                    if (invite.issued &&
                        qr::verify_descriptor(*invite.issued, parts_->crypto, d, qr::expected_route(invite.route()))) {
                        progress_group_ = d.group;
                        break;
                    }
            }
        }
        progress.group_id = progress_group_;
        const auto shown = parts_->desk ? parts_->desk->shown() : std::nullopt;
        switch (phase) {
        case Phase::idle: case Phase::handshake: progress.step = Step::waiting; break;
        case Phase::admission:
            progress.step = shown == qr::Review::fingerprints ? Step::review_ids : Step::waiting_peer;
            break;
        case Phase::confirmation:
            progress.step = shown == qr::Review::transcript ? Step::review_code : Step::waiting_peer;
            break;
        case Phase::prepared: case Phase::committing: progress.step = Step::saving; break;
        case Phase::committed: progress.step = Step::joined; break;
        case Phase::aborted: progress.step = Step::cancelled; break;
        case Phase::failed: progress.step = Step::failed; break;
        }
        // D-353: ended because the boards are outside each other's window.
        if (progress.step == Step::cancelled || progress.step == Step::failed) {
            if (conversation->window() == qr::Window::self_too_old) progress.step = Step::update_this_device;
            if (conversation->window() == qr::Window::partner_too_old) progress.step = Step::update_other_device;
        }
        if (progress.step == Step::joined || progress.step == Step::cancelled || progress.step == Step::failed ||
            progress.step == Step::update_this_device || progress.step == Step::update_other_device) {
            result_ = progress;
            result_until_ = now_ms + kResultMs;
        }
    } else if (result_live) {
        progress = result_;  // a finished join stays visible for a minute
    }
    if (progress.group_id == 0) progress = {};  // a step always names its group
    publish_group_join_progress(progress);
}

bool BoardGroupJoinRuntime::next(qr::RadioFrame& out) {
    return !closed_ && !awaiting_launch_ && pace_.may_launch(clock_ms()) && parts_ && parts_->conversation && parts_->conversation->next(out);
}

void BoardGroupJoinRuntime::sent(bool accepted) {
    if (!parts_ || !parts_->conversation) return;
    if (accepted) { awaiting_launch_ = true; return; }
    parts_->conversation->sent(false);
}

void BoardGroupJoinRuntime::launched() {
    if (!awaiting_launch_) return;
    awaiting_launch_ = false;
    pace_.launched(clock_ms());
    if (parts_ && parts_->conversation) parts_->conversation->sent(true);
}

void BoardGroupJoinRuntime::unsent() {
    if (!awaiting_launch_) return;
    awaiting_launch_ = false;
    ESP_LOGI(kTag, "frame dropped before launch; offered again");
    if (parts_ && parts_->conversation) parts_->conversation->sent(false);
}

bool BoardGroupJoinRuntime::active() const {
    return parts_ && parts_->conversation && parts_->conversation->phase() != Phase::idle;
}

void BoardGroupJoinRuntime::close() {
    closed_ = true;
    awaiting_launch_ = false;
    publish_group_join_progress({});
    running_group_ = 0;
    group_qr_join_running(0);
    if (!parts_) return;
    if (parts_->desk) parts_->desk->reset();
    parts_->conversation.reset();
    parts_->storage.retire();
    parts_storage().reset();
    parts_ = nullptr;
}

}  // namespace opentrail::target::heltec_v4_bench
