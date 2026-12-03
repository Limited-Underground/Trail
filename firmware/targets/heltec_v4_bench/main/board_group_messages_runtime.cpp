#include "board_group_messages_runtime.hpp"

#include <algorithm>
#include <new>

#include "companion_group_runtime.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "opentrail/companion_group_owner.hpp"
#include "opentrail/companion_location_owner.hpp"
#include "sodium/utils.h"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr char kTag[] = "group_messages";
constexpr std::uint64_t kRetryMs = 5000;
namespace roster = identity::roster;
using Messenger = companion::GroupMemberMessenger;
using Status = companion::GroupConfigurationStatus;

Status status_of(Messenger::Status status) {
    switch (status) {
    case Messenger::Status::ok: return Status::ok;
    case Messenger::Status::refused: return Status::refused;
    case Messenger::Status::missing: return Status::missing;
    case Messenger::Status::uncertain: return Status::uncertain;
    case Messenger::Status::unavailable: break;
    }
    return Status::unavailable;
}
}  // namespace

BoardGroupMessagesRuntime::BoardGroupMessagesRuntime(HeltecV4Lora& radio, security::SecureRandomSource& random)
    : radio_(radio), random_(random), air_(*this) {}

radio::SendResult BoardGroupMessagesRuntime::Air::send(radio::ByteView frame, std::uint64_t now_ms) {
    auto& owner = owner_;
    // One frame at a time, only into an empty queue, only on a poll the app
    // task allowed (no first pairing, no QR join, transmit granted).
    const auto status = owner.radio_.status();
    if (!owner.may_send_ || owner.queued_ || status.transmit_queue_depth != 0 ||
        status.state == radio::RadioState::transmitting)
        return {radio::RadioError::busy, 0};
    const auto sent = owner.radio_.send(frame, now_ms);
    if (sent.accepted()) owner.queued_ = true;
    ESP_LOGI(kTag, "tx bytes=%u type=%u accepted=%u", static_cast<unsigned>(frame.size),
             static_cast<unsigned>(frame.size > 3 ? frame.data[3] : 0), static_cast<unsigned>(sent.accepted()));
    return sent;
}

bool BoardGroupMessagesRuntime::begin() {
    if (messenger_) return true;
    if (closed_ || now_ms_ < retry_at_) return false;
    // The stores mount only once the group owner exists (after the companion
    // runtime started).
    if (companion_group_owner_started() == nullptr || !lanes_.ready() || !numbers_.ready() || !receive_.ready()) {
        retry_at_ = now_ms_ + kRetryMs;
        return false;
    }
    const auto filled = random_.fill(reinterpret_cast<std::uint8_t*>(&boot_), sizeof boot_);
    if (!filled.ok() || filled.bytes_written != sizeof boot_ || boot_ == 0) boot_ = 1;
    void* memory = heap_caps_malloc(sizeof(companion::GroupMemberMessenger), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) {
        ESP_LOGW(kTag, "no PSRAM for the messenger");
        retry_at_ = now_ms_ + kRetryMs;
        return false;
    }
    messenger_ = new (memory) companion::GroupMemberMessenger(static_cast<companion::GroupMessengerPort&>(*this), air_);
    ESP_LOGI(kTag, "ready bytes=%u", static_cast<unsigned>(sizeof(companion::GroupMemberMessenger)));
    return true;
}

bool BoardGroupMessagesRuntime::on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    if (!begin()) return false;
    const auto before = messenger_->counters();
    const bool taken = messenger_->on_receive(frame, size, now_ms);
    if (taken) {
        const auto& after = messenger_->counters();
        ESP_LOGI(kTag, "rx bytes=%u received=%u rosters=%u positions=%u", static_cast<unsigned>(size),
                 static_cast<unsigned>(after.received - before.received),
                 static_cast<unsigned>(after.rosters_received - before.rosters_received),
                 static_cast<unsigned>(after.positions_received - before.positions_received));
        // I-212: a position received (never its coordinates in the log).
        if (after.positions_received != before.positions_received)
            ESP_LOGI(kTag, "location received total=%u", static_cast<unsigned>(after.positions_received));
    }
    return taken;
}

void BoardGroupMessagesRuntime::service(std::uint64_t now_ms, bool may_send) {
    now_ms_ = now_ms;
    if (!begin()) return;
    may_send_ = may_send;
    const auto before = messenger_->counters().positions_sent;
    messenger_->service(now_ms);
    may_send_ = false;
    // I-212: a position (or "stopped") went to a member's pair link.
    const auto after = messenger_->counters().positions_sent;
    if (after != before) ESP_LOGI(kTag, "location sent total=%u", static_cast<unsigned>(after));
}

void BoardGroupMessagesRuntime::close() {
    closed_ = true;
    queued_ = false;
    if (messenger_ != nullptr) {
        messenger_->reset();
        messenger_->~GroupMemberMessenger();
        sodium_memzero(messenger_, sizeof(companion::GroupMemberMessenger));
        heap_caps_free(messenger_);
        messenger_ = nullptr;
    }
    lanes_.retire();
    numbers_.retire();
    receive_.retire();
}

companion::GroupConfigurationResult BoardGroupMessagesRuntime::command(
    const companion::GroupConfigurationCommand& c) {
    companion::GroupConfigurationResult result{c.operation, Status::unavailable};
    if (!begin()) return result;
    using Operation = companion::GroupConfigurationOperation;
    switch (c.operation) {
    case Operation::send_group_text: {
        const auto sent = messenger_->send_text(c.text.group_id, c.text.bytes.data(), c.text.size, now_ms_);
        result.status = status_of(sent.status);
        if (result.status == Status::ok)
            result.delivery = {c.text.group_id, sent.number, sent.recipients, 0, 0, sent.no_pair};
        ESP_LOGI(kTag, "send status=%u number=%u recipients=%u no_pair=%u", static_cast<unsigned>(result.status),
                 static_cast<unsigned>(sent.number), static_cast<unsigned>(sent.recipients),
                 static_cast<unsigned>(sent.no_pair));
        break;
    }
    case Operation::read_group_messages: {
        Messenger::Inbound in{};
        if (!messenger_->next_inbound(c.text.after, in)) {
            result.status = Status::missing;
            break;
        }
        result.status = Status::ok;
        auto& m = result.message;
        m.boot = boot_;
        m.serial = in.serial;
        m.group_id = in.group;
        std::copy_n(in.sender.begin(), m.sender.size(), m.sender.begin());
        m.number = in.number;
        m.conflict = in.conflict;
        m.missing_before = in.missing_before;
        m.size = in.size;
        std::copy_n(in.text.begin(), in.size, m.bytes.begin());
        break;
    }
    case Operation::group_delivery: {
        const auto d = messenger_->delivery(c.text.group_id, c.text.number);
        if (!d) {
            result.status = Status::missing;
            break;
        }
        result.status = Status::ok;
        result.delivery = {c.text.group_id, c.text.number, d->total, d->delivered, d->failed, d->no_pair};
        break;
    }
    case Operation::read_group_locations: {
        // I-212: the index-th member position this board holds for the group.
        const auto count = messenger_->pin_count(c.text.group_id, now_ms_);
        Messenger::Pin pin{};
        if (c.text.after >= count || !messenger_->pin_at(c.text.group_id, c.text.after, now_ms_, pin)) {
            result.status = Status::missing;
            break;
        }
        result.status = Status::ok;
        auto& l = result.location;
        l.group_id = pin.group;
        l.index = static_cast<std::uint8_t>(c.text.after);
        l.count = static_cast<std::uint8_t>(count);
        std::copy_n(pin.member.begin(), l.member.size(), l.member.begin());
        l.stale = pin.stale;
        l.latitude_e4 = pin.position.latitude_e4;
        l.longitude_e4 = pin.position.longitude_e4;
        l.age_s = pin.age_ms / 1000;
        break;
    }
    default:
        result.status = Status::refused;
        break;
    }
    return result;
}

std::optional<location::v1::Frame> BoardGroupMessagesRuntime::position(std::uint64_t group, std::uint64_t now_ms) {
    auto* owner = companion_location_owner_started();
    return owner ? owner->group_position(group, now_ms) : std::nullopt;
}

bool BoardGroupMessagesRuntime::local(roster::PublicKey& out) { return companion_group_local_key(out); }

bool BoardGroupMessagesRuntime::fingerprint(const roster::PublicKey& key, roster::Fingerprint& out) {
    return crypto_.fingerprint(key, out);
}

bool BoardGroupMessagesRuntime::pair_at(std::size_t group_slot, std::size_t peer_slot, std::uint64_t& group,
                                        persistence::GroupQrPairKeys::Entry& out) {
    auto* keys = companion_group_pair_keys();
    return keys && keys->at(group_slot, peer_slot, group, out);
}

bool BoardGroupMessagesRuntime::mark_lanes_started(std::size_t group_slot, std::size_t peer_slot,
                                                   const roster::Digest& transaction) {
    auto* keys = companion_group_pair_keys();
    if (!keys) return false;
    if (keys->mark_lanes_started(group_slot, peer_slot, transaction) == persistence::GroupQrPairKeyError::none)
        return true;
    // A failed write drops the store's cache: reopen before the next use.
    companion_group_pair_keys_reopen();
    return false;
}

bool BoardGroupMessagesRuntime::owns_group(std::uint64_t group) {
    auto* owner = companion_group_owner_started();
    return owner && owner->messaging_owns_group(group);
}

bool BoardGroupMessagesRuntime::view(std::uint64_t group, companion::GroupMemberView& out) {
    auto* owner = companion_group_owner_started();
    roster::Roster held{};
    roster::Digest digest{};
    bool owned = false;
    if (!owner || !owner->messaging_roster(group, held, digest, owned) || held.member_count == 0) return false;
    out = {};
    out.admin = held.members[0].key;
    for (std::size_t i = 0; i < held.member_count; ++i)
        if (held.members[i].role == roster::Role::admin) out.admin = held.members[i].key;
    out.version = held.version;
    out.digest = digest;
    out.rule = held.location_rule;
    out.member_count = held.member_count;
    for (std::size_t i = 0; i < held.member_count; ++i) out.members[i] = held.members[i].key;
    return true;
}

std::size_t BoardGroupMessagesRuntime::signed_roster(std::uint64_t group, std::uint8_t* out, std::size_t capacity) {
    auto* owner = companion_group_owner_started();
    return owner ? owner->messaging_signed_roster(group, out, capacity) : 0;
}

bool BoardGroupMessagesRuntime::offer_roster(std::uint64_t group, const roster::PublicKey& admin,
                                             const std::uint8_t* bytes, std::size_t size) {
    auto* owner = companion_group_owner_started();
    const bool kept = owner && owner->offer_member_roster(group, admin, bytes, size);
    ESP_LOGI(kTag, "roster offered bytes=%u kept=%u", static_cast<unsigned>(size), static_cast<unsigned>(kept));
    return kept;
}

}  // namespace opentrail::target::heltec_v4_bench
