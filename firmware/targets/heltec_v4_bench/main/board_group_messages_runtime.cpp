#include "board_group_messages_runtime.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <string_view>

#include "companion_group_runtime.hpp"
#include "group_ended_storage.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nvs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "opentrail/companion_group_owner.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/group_receive_state.hpp"
#include "opentrail/companion_location_owner.hpp"
#include "opentrail/server_direct_areas.hpp"
#include "sodium/utils.h"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr char kTag[] = "group_messages";
constexpr std::uint64_t kRetryMs = 5000;
namespace roster = identity::roster;
using Messenger = companion::GroupMemberMessenger;
using Introducer = companion::GroupIntroducedPairs;
using Status = companion::GroupConfigurationStatus;
using KvError = persistence::PersistentKvBackendError;
#if OPENTRAIL_SERVER_DIRECT
// The board's one runtime, for the phone commands' backend below.
BoardGroupMessagesRuntime* g_direct_runtime = nullptr;
#endif

companion::GroupPairState pair_state_of(companion::IntroducedPairState state) {
    switch (state) {
    case companion::IntroducedPairState::connected: return companion::GroupPairState::connected;
    case companion::IntroducedPairState::needs_your_ok: return companion::GroupPairState::needs_your_ok;
    case companion::IntroducedPairState::waiting: return companion::GroupPairState::waiting;
    case companion::IntroducedPairState::connecting: return companion::GroupPairState::connecting;
    case companion::IntroducedPairState::failed: return companion::GroupPairState::failed;
    case companion::IntroducedPairState::none: break;
    }
    return companion::GroupPairState::waiting;
}

Status status_of(Messenger::Status status) {
    switch (status) {
    case Messenger::Status::ok: return Status::ok;
    case Messenger::Status::refused: return Status::refused;
    case Messenger::Status::missing: return Status::missing;
    case Messenger::Status::not_taken: return Status::stale;  // I-564: the phone may send it again
    case Messenger::Status::uncertain: return Status::uncertain;
    case Messenger::Status::unavailable: break;
    }
    return Status::unavailable;
}
}  // namespace

BoardGroupMessagesRuntime::BoardGroupMessagesRuntime(HeltecV4Lora& radio, security::SecureRandomSource& random)
    : radio_(radio), random_(random), air_(*this) {
#if OPENTRAIL_SERVER_DIRECT
    g_direct_runtime = this;
#endif
}

radio::SendResult BoardGroupMessagesRuntime::Air::send(radio::ByteView frame, std::uint64_t now_ms) {
    auto& owner = owner_;
    // One frame at a time, only into an empty queue, only on a poll the app
    // task allowed (no first pairing, no QR join, transmit granted).
    const auto status = owner.radio_.status();
    if (!owner.may_send_ || owner.queued_ || status.transmit_queue_depth != 0 ||
        status.state == radio::RadioState::transmitting)
        return {radio::RadioError::busy, 0};
    const bool data = frame.size > 3 && frame.data[3] == static_cast<std::uint8_t>(protocol::v1::Type::data);
    const auto sent = owner.radio_.send_as(
        frame, now_ms, owner.messenger_ != nullptr ? owner.messenger_->air_priority(data) : radio::AirPriority::normal);
    if (sent.accepted()) {
        owner.queued_ = true;
        // Which member's DATA it is, for the check before launch (stop wins).
        if (owner.messenger_ != nullptr)
            owner.messenger_->frame_taken(data);
    }
    ESP_LOGI(kTag, "tx bytes=%u type=%u accepted=%u", static_cast<unsigned>(frame.size),
             static_cast<unsigned>(frame.size > 3 ? frame.data[3] : 0), static_cast<unsigned>(sent.accepted()));
    return sent;
}

// ---- I-159 introduced pairs: identity, stores ----

bool BoardGroupMessagesRuntime::PairSigner::refresh() { return companion_group_local_key(key_); }

bool BoardGroupMessagesRuntime::PairSigner::sign(const std::uint8_t* bytes, std::size_t size,
                                                 roster::Signature& out) const {
    return companion_group_sign_pair(bytes, size, out);
}

GroupNvsStorage* BoardGroupMessagesRuntime::PairStorage::store(const char* space) {
    if (space == nullptr) return nullptr;
    if (std::strcmp(space, persistence::kGroupPairRecordsNamespace) == 0) return &records_;
    if (std::strcmp(space, persistence::kGroupPairLanesNamespace) == 0) return &lanes_;
    return nullptr;
}

KvError BoardGroupMessagesRuntime::PairStorage::read_blob(const char* partition, const char* space, const char* key,
                                                          std::uint8_t* out, std::size_t capacity, std::size_t& size) {
    auto* target = store(space);
    return target ? target->read_blob(partition, space, key, out, capacity, size) : KvError::invalid_argument;
}

KvError BoardGroupMessagesRuntime::PairStorage::write_blob(const char* partition, const char* space, const char* key,
                                                           const std::uint8_t* in, std::size_t size) {
    auto* target = store(space);
    return target ? target->write_blob(partition, space, key, in, size) : KvError::invalid_argument;
}

KvError BoardGroupMessagesRuntime::PairStorage::erase_key(const char* partition, const char* space, const char* key) {
    auto* target = store(space);
    return target ? target->erase_key(partition, space, key) : KvError::invalid_argument;
}

KvError BoardGroupMessagesRuntime::PairStorage::commit(const char* partition, const char* space) {
    auto* target = store(space);
    return target ? target->commit(partition, space) : KvError::invalid_argument;
}

const roster::RosterSigner* BoardGroupMessagesRuntime::signer() {
    return signer_.refresh() ? &signer_ : nullptr;
}

bool BoardGroupMessagesRuntime::random(std::uint8_t* out, std::size_t size) {
    const auto filled = random_.fill(out, size);
    return filled.ok() && filled.bytes_written == size;
}

#if OPENTRAIL_SERVER_DIRECT
bool BoardGroupMessagesRuntime::direct_parts(DirectParts& out) {
    if (!direct_inbox_.ready() || !direct_outbox_.ready() || !direct_state_.ready()) return false;
    out = {&direct_inbox_, &direct_outbox_, &direct_state_, OPENTRAIL_GATEWAY != 0};
    return true;
}
#endif

// The group owner's stores, taken once begin() found them ready; they stay
// with the owner for the whole boot.
persistence::PersistentKvBackend& BoardGroupMessagesRuntime::rosters() { return *rosters_; }

persistence::PersistentKvBackend& BoardGroupMessagesRuntime::catalog() { return *catalog_; }

bool BoardGroupMessagesRuntime::sign_leave(const std::uint8_t* body, std::size_t size, roster::Signature& out) {
    return companion_group_sign_pair(body, size, out);
}

bool BoardGroupMessagesRuntime::verify_leave(const roster::PublicKey& member, const std::uint8_t* body,
                                             std::size_t size, const roster::Signature& signature) {
    return crypto_.verify(signature, body, size, member);
}

bool BoardGroupMessagesRuntime::keep_leave(std::uint64_t group, std::uint32_t version) {
    return group_leave_keep(group, version);
}

BoardGroupMessagesRuntime::KeptLeave BoardGroupMessagesRuntime::kept_leave(std::uint64_t& group,
                                                                           std::uint32_t& version) {
    const auto kept = group_leave_kept(group, version);
    return kept > 0 ? KeptLeave::kept : kept == 0 ? KeptLeave::none : KeptLeave::unavailable;
}

namespace {
// I-504: a sender is named in the log by the first four bytes of its key.
unsigned long sender_tag(const identity::roster::PublicKey& key) {
    return (static_cast<unsigned long>(key[0]) << 24) | (static_cast<unsigned long>(key[1]) << 16) |
           (static_cast<unsigned long>(key[2]) << 8) | static_cast<unsigned long>(key[3]);
}
}  // namespace

// I-504: where each received text is, for a bench that loses one: kept here,
// then read by the phone. Group, sender, number and serial only, never the text.
void BoardGroupMessagesRuntime::text_kept(std::uint64_t group, const identity::roster::PublicKey& sender,
                                          std::uint32_t number, std::uint32_t serial) {
    ESP_LOGI(kTag, "text kept serial=%lu group=%016llx sender=%08lx number=%lu", static_cast<unsigned long>(serial),
             static_cast<unsigned long long>(group), sender_tag(sender), static_cast<unsigned long>(number));
}

void BoardGroupMessagesRuntime::leave_dropped(std::uint64_t group) {
    ESP_LOGI(kTag, "leave over: a member again");
    group_leave_dropped(group);
}

// I-314: the admin ended the group and has its "ended" roster's ACK: the
// member's pair keys of that group go now, not at Clear.
bool BoardGroupMessagesRuntime::wipe_ended_group_keys(std::uint64_t group) {
    const bool wiped = companion_group_wipe_pair_keys(group);
    ESP_LOGI(kTag, "ended group pair keys wiped=%u", static_cast<unsigned>(wiped));
    return wiped;
}

void BoardGroupMessagesRuntime::leave_done(std::uint64_t group) {
    ESP_LOGI(kTag, "leave acknowledged");
    group_leave_done(group);
}

bool BoardGroupMessagesRuntime::remove_member(std::uint64_t group, const roster::PublicKey& member) {
    auto* owner = companion_group_owner_started();
    const bool removed = owner && owner->messaging_remove_member(group, member);
    // Bench 2026-12-21: the step it ended at (0 removed, 1 not listed, 2 no
    // signer, 3 not admin, 4 not active, 5 bad roster, 6 no successor, 7 not
    // signed, 8 not stored, 9 not read back).
    ESP_LOGI(kTag, "leave taken: member removed=%u step=%u", static_cast<unsigned>(removed),
             static_cast<unsigned>(owner ? owner->last_remove_step()
                                         : companion::ConfigurationGroupOwner::RemoveStep::no_signer));
    return removed;
}

bool BoardGroupMessagesRuntime::introduced_at(std::size_t index, bool lanes, Introducer::Link& out) {
    Timed timed(*this, Step::links);
    return introduced_ != nullptr && introduced_->link(index, out, lanes);
}

void BoardGroupMessagesRuntime::introduced_opened(std::size_t index, const roster::Digest& transaction) {
    if (introduced_ != nullptr) introduced_->link_opened(index, transaction);
}

void BoardGroupMessagesRuntime::log_introduced(const Introducer::Counters& before) {
    const auto& after = introduced_->counters();
    if (after.starts == before.starts && after.replies == before.replies && after.confirms == before.confirms &&
        after.activations == before.activations && after.committed == before.committed &&
        after.refused == before.refused && after.storage_errors == before.storage_errors &&
        after.groups_loaded == before.groups_loaded)
        return;
    // L-07: the main task's stack low-water mark after each handshake step
    // (signatures, records and roster checks run on this task).
    const auto stack = static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr));
    ESP_LOGI(kTag,
             "introduced groups=%u starts=%u replies=%u confirms=%u activations=%u committed=%u refused=%u "
             "storage_errors=%u app_stack minimum_free_bytes=%u",
             static_cast<unsigned>(after.groups_loaded),
             static_cast<unsigned>(after.starts), static_cast<unsigned>(after.replies),
             static_cast<unsigned>(after.confirms), static_cast<unsigned>(after.activations),
             static_cast<unsigned>(after.committed), static_cast<unsigned>(after.refused),
             static_cast<unsigned>(after.storage_errors), stack);
}

// The factory reset erases this namespace by the target's own name for it.
static_assert(std::string_view(targets::heltec_v4_bench::kGroupEndedNvsNamespace) == delivery::kGroupEndedNvsNamespace &&
              std::string_view(targets::heltec_v4_bench::kGroupEndedNvsKey) == delivery::kGroupEndedNvsKey);
// I-499: the write is committed with its own handle, so commit() has nothing left.
BoardGroupMessagesRuntime::EndedStorage::Error BoardGroupMessagesRuntime::EndedStorage::read_blob(
    const char*, const char* space, const char* key, std::uint8_t* out, std::size_t capacity, std::size_t& size) {
    nvs_handle_t handle = 0;
    const auto opened = nvs_open(space, NVS_READONLY, &handle);
    if (opened == ESP_ERR_NVS_NOT_FOUND) return Error::not_found;
    if (opened != ESP_OK) return Error::io_failure;
    size = capacity;
    const auto read = nvs_get_blob(handle, key, out, &size);
    nvs_close(handle);
    if (read == ESP_ERR_NVS_NOT_FOUND) return Error::not_found;
    if (read == ESP_ERR_NVS_INVALID_LENGTH) {
        size = 0;  // another shape: not a record this board kept
        return Error::none;
    }
    return read == ESP_OK ? Error::none : Error::io_failure;
}

BoardGroupMessagesRuntime::EndedStorage::Error BoardGroupMessagesRuntime::EndedStorage::write_blob(
    const char*, const char* space, const char* key, const std::uint8_t* data, std::size_t size) {
    nvs_handle_t handle = 0;
    if (nvs_open(space, NVS_READWRITE, &handle) != ESP_OK) return Error::io_failure;
    const auto written = nvs_set_blob(handle, key, data, size);
    const auto committed = written == ESP_OK ? nvs_commit(handle) : written;
    nvs_close(handle);
    return committed == ESP_OK ? Error::none : Error::io_failure;
}

BoardGroupMessagesRuntime::EndedStorage::Error BoardGroupMessagesRuntime::EndedStorage::erase_key(
    const char*, const char*, const char*) {
    return Error::invalid_argument;  // never erased alone: factory reset takes the namespace
}

BoardGroupMessagesRuntime::EndedStorage::Error BoardGroupMessagesRuntime::EndedStorage::commit(const char*,
                                                                                              const char*) {
    return Error::none;
}

companion::GroupRecordsRoom BoardGroupMessagesRuntime::records_room(const identity::roster::GroupName* groups,
                                                                    std::size_t count,
                                                                    const identity::roster::Fingerprint& local) {
    using Room = companion::GroupRecordsRoom;
    if (!numbers_.ready() || !receive_.ready()) return Room::unavailable;
    std::size_t free_numbers = 0, missing_numbers = 0, free_histories = 0, needed_histories = 0;
    if (delivery::GroupMessageNumbers::census(numbers_, local, groups, count, free_numbers, missing_numbers) !=
            delivery::GroupMessageNumberError::none ||
        delivery::GroupReceiveState::census(receive_, local, groups, count, free_histories, needed_histories) !=
            delivery::GroupReceiveStateError::none)
        return Room::unavailable;
    ESP_LOGI(kTag, "records room groups=%u numbers free=%u missing=%u histories free=%u needed=%u",
             static_cast<unsigned>(count), static_cast<unsigned>(free_numbers), static_cast<unsigned>(missing_numbers),
             static_cast<unsigned>(free_histories), static_cast<unsigned>(needed_histories));
    return free_numbers >= missing_numbers && free_histories >= needed_histories ? Room::room : Room::full;
}

bool BoardGroupMessagesRuntime::forget_records(const identity::roster::GroupName& group,
                                               const identity::roster::Fingerprint& local, bool numbers) {
    if (!numbers_.ready() || !receive_.ready() || !inbox_.ready() || !outbox_.ready()) return false;
    // D-377 (I-465): the group's kept texts go too (part 2: the sent ones too).
    bool inbox = false;
    if (messenger_) {
        inbox = messenger_->forget_inbound(group.group_id);
        inbox = messenger_->forget_outbound(group.group_id) && inbox;
    } else {
        delivery::GroupKeptInbox kept(inbox_);
        inbox = kept.load() == delivery::GroupKeptInboxError::none &&
                kept.forget_group(group.group_id) == delivery::GroupKeptInboxError::none;
        delivery::GroupKeptOutbox sent(outbox_);
        bool gone = sent.load() == delivery::GroupKeptOutboxError::none;
        for (std::size_t i = 0; gone && i < delivery::GroupKeptOutbox::kSlots; ++i)
            if (sent.used(i) && sent.entry(i).group == group.group_id)
                gone = sent.erase(i) == delivery::GroupKeptOutboxError::none;
        gone = delivery::GroupEndedProgress(ended_).forget(group.group_id) && gone;
        inbox = inbox && gone;
    }
    // OT-0712: private texts with the group's server that a build with that
    // feature left here. One area at a time: a store holds a record buffer.
    // Open records (that feature's own build) are cleared by their owner.
    bool direct = true, cleared = false;
#if OPENTRAIL_SERVER_DIRECT
    if (messenger_) {
        if (const auto gone = messenger_->forget_direct(group.group_id)) {
            direct = *gone;
            cleared = true;
        }
    }
#endif
    constexpr GroupNvsStorage::Store kDirectStores[] = {GroupNvsStorage::Store::direct_inbox,
                                                        GroupNvsStorage::Store::direct_outbox,
                                                        GroupNvsStorage::Store::direct_state};
    for (std::size_t i = 0; !cleared && i < std::size(kDirectStores); ++i) {
        const std::unique_ptr<GroupNvsStorage> store(new (std::nothrow) GroupNvsStorage(kDirectStores[i]));
        direct = store && store->ready() &&
                 delivery::forget_server_direct(*store, *delivery::kServerDirectAreas[i], group.group_id) && direct;
    }
    const auto histories = delivery::GroupReceiveState::forget(receive_, local, group);
    const auto number = numbers ? delivery::GroupMessageNumbers::forget(numbers_, local, group)
                                : delivery::GroupMessageNumberError::none;
    // I-160: the error each one returned (0 none); number 255: kept (a member's).
    ESP_LOGI(kTag, "group records freed histories=%u number=%u inbox=%u direct=%u", static_cast<unsigned>(histories),
             numbers ? static_cast<unsigned>(number) : 255U, inbox ? 1U : 0U, direct ? 1U : 0U);
    return inbox && direct && histories == delivery::GroupReceiveStateError::none &&
           number == delivery::GroupMessageNumberError::none;
}

bool BoardGroupMessagesRuntime::begin() {
    if (messenger_) return true;
    if (closed_ || now_ms_ < retry_at_) return false;
    // The stores mount only once the group owner exists (after the companion
    // runtime started).
    if (companion_group_owner_started() == nullptr || !lanes_.ready() || !numbers_.ready() || !receive_.ready() ||
        !inbox_.ready() || !outbox_.ready() ||
        !pairs_.ready() || companion_group_roster_storage() == nullptr || companion_group_catalog_storage() == nullptr) {
        retry_at_ = now_ms_ + kRetryMs;
        return false;
    }
    rosters_ = companion_group_roster_storage();
    catalog_ = companion_group_catalog_storage();
    const auto filled = random_.fill(reinterpret_cast<std::uint8_t*>(&boot_), sizeof boot_);
    if (!filled.ok() || filled.bytes_written != sizeof boot_ || boot_ == 0) boot_ = 1;
    void* memory = heap_caps_malloc(sizeof(companion::GroupMemberMessenger), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) {
        ESP_LOGW(kTag, "no PSRAM for the messenger");
        retry_at_ = now_ms_ + kRetryMs;
        return false;
    }
    void* introducer = heap_caps_malloc(sizeof(Introducer), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (introducer == nullptr) {
        heap_caps_free(memory);
        ESP_LOGW(kTag, "no PSRAM for the introduced pairs");
        retry_at_ = now_ms_ + kRetryMs;
        return false;
    }
    introduced_ = new (introducer) Introducer(static_cast<companion::IntroducedPairsPort&>(*this), air_);
    messenger_ = new (memory) companion::GroupMemberMessenger(static_cast<companion::GroupMessengerPort&>(*this), air_);
    // A link's lanes go away (rekey, roster change): the messenger closes it first.
    introduced_->set_listener(
        [](void* context, std::size_t index) {
            auto& owner = *static_cast<BoardGroupMessagesRuntime*>(context);
            if (owner.messenger_ != nullptr) owner.messenger_->introduced_ending(index);
        },
        this);
    // A tap (OTGC 14), a new roster or a group's end stored by the group
    // owner: look again on the next poll, so a removed member's pairs end at once.
    register_member_accepted_handler(
        [](void* context, std::uint64_t) {
            auto& owner = *static_cast<BoardGroupMessagesRuntime*>(context);
            if (owner.introduced_ != nullptr) owner.introduced_->invalidate();
            if (owner.messenger_ != nullptr) owner.messenger_->invalidate();
        },
        this);
    // #549 review: this board's QR join of a group ends a waiting leave of it.
    register_join_completed_handler(
        [](void* context, std::uint64_t group) {
            auto& owner = *static_cast<BoardGroupMessagesRuntime*>(context);
            if (owner.messenger_ != nullptr) owner.messenger_->join_completed(group);
        },
        this);
    // I-562: a join that needs a place asks which removed members know it.
    register_removal_taken_handler(
        [](void* context, std::uint64_t group, const identity::roster::PublicKey& member) {
            auto& owner = *static_cast<BoardGroupMessagesRuntime*>(context);
            return owner.messenger_ != nullptr && owner.messenger_->removal_taken(group, member);
        },
        this);
    // D-337 (I-425): a member's Leave from the phone.
    register_leave_handler(
        [](void* context, std::uint64_t group) {
            auto& owner = *static_cast<BoardGroupMessagesRuntime*>(context);
            const bool waiting = owner.messenger_ != nullptr && owner.messenger_->request_leave(group);
            ESP_LOGI(kTag, "leave requested waiting=%u", static_cast<unsigned>(waiting));
            return waiting;
        },
        this);
    ESP_LOGI(kTag, "ready bytes=%u introduced_bytes=%u", static_cast<unsigned>(sizeof(companion::GroupMemberMessenger)),
             static_cast<unsigned>(sizeof(Introducer)));
    return true;
}

bool BoardGroupMessagesRuntime::on_receive(const std::uint8_t* frame, std::size_t size, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    if (!begin()) return false;
    // I-524: a frame that takes long here says which step did.
    struct SlowFrame {
        BoardGroupMessagesRuntime& owner;
        const std::size_t size;
        const std::uint32_t opened;
        bool asked{false};  // the messenger was given the frame
        const std::int64_t started{esp_timer_get_time()};
        SlowFrame(BoardGroupMessagesRuntime& o, std::size_t bytes)
            : owner(o), size(bytes), opened(o.messenger_->counters().links_opened) {
            owner.step_pass_ = {};
            owner.in_service_ = true;
        }
        ~SlowFrame() {
            owner.in_service_ = false;
            const auto took = esp_timer_get_time() - started;
            if (took < 200000) return;
            const auto at = [&](Step step) {
                return static_cast<unsigned long>(owner.step_pass_[static_cast<std::size_t>(step)] / 1000);
            };
            // The pair link's own steps: lanes is part of links (introduced
            // pairs), admit is part of receive. Zero when the introducer took
            // the frame and the messenger never saw it.
            const auto link = asked ? owner.messenger_->frame_times() : companion::GroupMemberMessenger::FrameTimes{};
            const auto ms = [](std::int64_t us) { return static_cast<unsigned long>(us / 1000); };
            ESP_LOGI(kTag,
                     "rx slow bytes=%u ms=%lu introduced=%lu local=%lu pairs=%lu owns=%lu views=%lu rosters=%lu "
                     "links=%lu opened=%u lanes=%lu history=%lu counters=%lu floors=%lu receive=%lu admit=%lu",
                     static_cast<unsigned>(size), static_cast<unsigned long>(took / 1000), at(Step::introduced),
                     at(Step::local), at(Step::pairs), at(Step::owns), at(Step::views), at(Step::rosters),
                     at(Step::links),
                     static_cast<unsigned>(owner.messenger_->counters().links_opened - opened), ms(link.lanes),
                     ms(link.history), ms(link.opening.counters), ms(link.opening.floors), ms(link.receive),
                     ms(link.admit));
        }
    } slow(*this, size);
    {
        Timed timed(*this, Step::introduced);
        const auto before = introduced_->counters();
        if (introduced_->on_receive(frame, size, now_ms)) {
            log_introduced(before);
            return true;
        }
    }
    const auto before = messenger_->counters();
    slow.asked = true;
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

std::int64_t BoardGroupMessagesRuntime::clock_us() { return esp_timer_get_time(); }

BoardGroupMessagesRuntime::Timed::Timed(BoardGroupMessagesRuntime& o, Step s)
    : owner(o), step(s), started(esp_timer_get_time()) {}

BoardGroupMessagesRuntime::Timed::~Timed() {
    if (owner.in_service_) owner.step_pass_[static_cast<std::size_t>(step)] += esp_timer_get_time() - started;
}

void BoardGroupMessagesRuntime::service(std::uint64_t now_ms, bool may_send) {
    now_ms_ = now_ms;
    if (!begin()) return;
    may_send_ = may_send;
    step_pass_ = {};
    in_service_ = true;
    {
        Timed timed(*this, Step::introduced);
        const auto before = introduced_->counters();
        introduced_->service(now_ms);
        log_introduced(before);
    }
    const auto before = messenger_->counters().positions_sent;
    const auto stops_before = messenger_->counters().restart_stops;
    {
        Timed timed(*this, Step::messenger);
        messenger_->service(now_ms);
    }
#if OPENTRAIL_SERVER_DIRECT
    direct_phone_.service(messenger_, now_ms);
#endif
    in_service_ = false;
    for (std::size_t i = 0; i < kSteps; ++i) step_most_[i] = std::max(step_most_[i], step_pass_[i]);
    may_send_ = false;
    // I-212: a position (or "stopped") went to a member's pair link.
    const auto after = messenger_->counters().positions_sent;
    if (after != before) ESP_LOGI(kTag, "location sent total=%u", static_cast<unsigned>(after));
    // I-537: a "stopped" for a position from before this start.
    const auto stops = messenger_->counters().restart_stops;
    if (stops != stops_before) ESP_LOGI(kTag, "location stop after restart total=%u", static_cast<unsigned>(stops));
}

bool BoardGroupMessagesRuntime::launch_allowed() {
    if (messenger_ == nullptr || messenger_->launch_allowed()) return true;
    ESP_LOGI(kTag, "location dropped at launch (sharing off) total=%u",
             static_cast<unsigned>(messenger_->counters().positions_dropped_at_launch));
    return false;
}

void BoardGroupMessagesRuntime::close() {
    closed_ = true;
    queued_ = false;
    register_member_accepted_handler(nullptr, nullptr);
    register_leave_handler(nullptr, nullptr);
    register_join_completed_handler(nullptr, nullptr);
    register_removal_taken_handler(nullptr, nullptr);
    // The messenger first: its open introduced links borrow the introducer's lanes.
    if (messenger_ != nullptr) {
        messenger_->reset();
        messenger_->~GroupMemberMessenger();
        sodium_memzero(messenger_, sizeof(companion::GroupMemberMessenger));
        heap_caps_free(messenger_);
        messenger_ = nullptr;
    }
    if (introduced_ != nullptr) {
        // The keys and ephemeral secrets it holds are wiped with it.
        introduced_->set_listener(nullptr, nullptr);
        introduced_->reset();
        introduced_->~GroupIntroducedPairs();
        sodium_memzero(introduced_, sizeof(Introducer));
        heap_caps_free(introduced_);
        introduced_ = nullptr;
    }
    lanes_.retire();
    numbers_.retire();
    receive_.retire();
    pairs_.retire();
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
        // D-377 (I-465): the phone holds every text up to `after`; those leave
        // the board's kept texts, and the next one goes to the phone.
        messenger_->collect_inbound(c.text.after);
        Messenger::Inbound in{};
        if (!messenger_->next_inbound(c.text.after, in)) {
            result.status = Status::missing;
            // I-504: only a read that moved past something is logged when nothing is left.
            if (c.text.after != logged_read_after_) {
                logged_read_after_ = c.text.after;
                ESP_LOGI(kTag, "phone read after=%lu gave none", static_cast<unsigned long>(c.text.after));
            }
            break;
        }
        logged_read_after_ = c.text.after;
        ESP_LOGI(kTag, "phone read after=%lu gave serial=%lu group=%016llx sender=%08lx number=%lu",
                 static_cast<unsigned long>(c.text.after), static_cast<unsigned long>(in.serial),
                 static_cast<unsigned long long>(in.group), sender_tag(in.sender), static_cast<unsigned long>(in.number));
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
        // I-158 (D-231): number 0 asks how far an ended group's roster went
        // ("reached n of m" on the admin's phone).
        const auto d = c.text.number == 0 ? messenger_->end_progress(c.text.group_id)
                                          : messenger_->delivery(c.text.group_id, c.text.number);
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
    case Operation::group_pairs:
        return group_pairs(c);
    case Operation::group_coming:
        return group_coming(c);
    default:
        result.status = Status::refused;
        break;
    }
    return result;
}

#if OPENTRAIL_SERVER_DIRECT
companion::ServerDirectResult BoardGroupMessagesRuntime::direct_command(const companion::ServerDirectCommand& c) {
    const auto result = direct_phone_.execute(begin() ? messenger_ : nullptr, c, boot_, now_ms_);
    using Op = companion::ServerDirectOperation;
    // The polled ones are not logged. Never a text.
    if (c.operation == Op::send || c.operation == Op::turn)
        ESP_LOGI(kTag, "server direct op=%u status=%u number=%lu", static_cast<unsigned>(c.operation),
                 static_cast<unsigned>(result.status), static_cast<unsigned long>(result.number));
    return result;
}

companion::ConfigurationServerDirectBackend& companion_server_direct_backend() {
    class Backend final : public companion::ConfigurationServerDirectBackend {
    public:
        companion::ServerDirectResult execute(const companion::DeviceNameContext&,
                                              const companion::ServerDirectCommand& command) noexcept override {
            if (g_direct_runtime == nullptr) return {command.operation, companion::ServerDirectStatus::unavailable};
            return g_direct_runtime->direct_command(command);
        }
        void app_shows(bool can) noexcept override {
            if (g_direct_runtime != nullptr) g_direct_runtime->app_shows_direct(can);
        }
    };
    static Backend backend;
    return backend;
}
#endif

// I-159 (OTGC 15): every other member of the group, in roster order, and
// whether this board has a pair with it now.
companion::GroupConfigurationResult BoardGroupMessagesRuntime::group_pairs(
    const companion::GroupConfigurationCommand& c) {
    companion::GroupConfigurationResult result{c.operation, Status::missing};
    companion::GroupMemberView v{};
    roster::PublicKey local{};
    if (!view(c.text.group_id, v) || !companion_group_local_key(local)) return result;
    result.status = Status::ok;
    auto& pairs = result.pairs;
    pairs.group_id = c.text.group_id;
    for (std::size_t m = 0; m < v.member_count && pairs.count < pairs.entries.size(); ++m) {
        const auto& member = v.members[m];
        if (member == local) continue;
        auto& entry = pairs.entries[pairs.count++];
        std::copy_n(member.begin(), entry.member.size(), entry.member.begin());
        if (messenger_->paired(c.text.group_id, member)) {
            entry.state = companion::GroupPairState::connected;
        } else if (member == v.admin || local == v.admin) {
            // A QR-joined pair (with or as the admin) that is not kept yet.
            entry.state = companion::GroupPairState::waiting;
        } else {
            entry.state = pair_state_of(introduced_->state(c.text.group_id, member));
        }
    }
    return result;
}

// D-377 part 3: how many texts from each other member this board still
// expects (none for a member with no pair: nothing is counted from it).
companion::GroupConfigurationResult BoardGroupMessagesRuntime::group_coming(
    const companion::GroupConfigurationCommand& c) {
    companion::GroupConfigurationResult result{c.operation, Status::missing};
    companion::GroupMemberView v{};
    roster::PublicKey local{};
    if (!view(c.text.group_id, v) || !companion_group_local_key(local)) return result;
    result.status = Status::ok;
    auto& pairs = result.pairs;
    pairs.group_id = c.text.group_id;
    for (std::size_t m = 0; m < v.member_count && pairs.count < pairs.entries.size(); ++m) {
        const auto& member = v.members[m];
        if (member == local) continue;
        auto& entry = pairs.entries[pairs.count++];
        std::copy_n(member.begin(), entry.member.size(), entry.member.begin());
        const auto coming = messenger_->coming(c.text.group_id, member);
        entry.coming = static_cast<std::uint8_t>(std::min<std::uint32_t>(coming.value_or(0), 0xff));
    }
    return result;
}

location::v1::Share BoardGroupMessagesRuntime::position(std::uint64_t group, std::uint64_t now_ms) {
    Timed timed(*this, Step::positions);
    auto* owner = companion_location_owner_started();
    if (owner) return owner->group_share(group, now_ms);
    return {false, std::nullopt, location::v1::Source::none, false};  // not known yet (I-537)
}

bool BoardGroupMessagesRuntime::local(roster::PublicKey& out) {
    Timed timed(*this, Step::local);
    return companion_group_local_key(out);
}

bool BoardGroupMessagesRuntime::fingerprint(const roster::PublicKey& key, roster::Fingerprint& out) {
    return crypto_.fingerprint(key, out);
}

bool BoardGroupMessagesRuntime::pair_at(std::size_t group_slot, std::size_t peer_slot, std::uint64_t& group,
                                        persistence::GroupQrPairKeys::Entry& out) {
    Timed timed(*this, Step::pairs);
    auto* keys = companion_group_pair_keys();
    return keys && keys->at(group_slot, peer_slot, group, out);
}

bool BoardGroupMessagesRuntime::pairs_readable() {
    Timed timed(*this, Step::pairs);
    auto* keys = companion_group_pair_keys();
    if (keys && !keys->loaded()) {
        // A failed read or write dropped them: read the records again.
        companion_group_pair_keys_reopen();
        keys = companion_group_pair_keys();
    }
    const bool readable = keys && keys->loaded();
    if (readable != pairs_readable_) {
        pairs_readable_ = readable;
        ESP_LOGI(kTag, "pair records readable=%u", static_cast<unsigned>(readable));
    }
    return readable;
}

// I-518: every waiting text given up says why. Group and number only, never
// the text.
void BoardGroupMessagesRuntime::text_dropped(std::uint64_t group, std::uint32_t number, unsigned members,
                                             TextDrop reason) {
    const char* why = "unknown";
    switch (reason) {
    case TextDrop::pair_ended: why = "pair ended"; break;
    case TextDrop::left_group: why = "member left the group"; break;
    case TextDrop::group_ended: why = "group ended"; break;
    case TextDrop::added_again: why = "member added again since"; break;
    case TextDrop::expired: why = "waited 24 h"; break;
    case TextDrop::expired_unreadable: why = "waited 24 h, pair records unreadable"; break;
    case TextDrop::evicted: why = "newer texts took its place"; break;
    case TextDrop::cleared: why = "group cleared"; break;
    }
    ESP_LOGW(kTag, "waiting text dropped group=%016llx number=%lu members=%u reason=%s",
             static_cast<unsigned long long>(group), static_cast<unsigned long>(number), members, why);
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
    Timed timed(*this, Step::owns);
    auto* owner = companion_group_owner_started();
    return owner && owner->messaging_owns_group(group);
}

bool BoardGroupMessagesRuntime::view(std::uint64_t group, companion::GroupMemberView& out) {
    Timed timed(*this, Step::views);
    auto* owner = companion_group_owner_started();
    roster::Roster held{};
    roster::Digest digest{};
    bool owned = false;
    bool ended = false;
    if (!owner || !owner->messaging_roster(group, held, digest, owned, ended) || held.member_count == 0) return false;
    out = {};
    out.admin = held.members[0].key;
    for (std::size_t i = 0; i < held.member_count; ++i)
        if (held.members[i].role == roster::Role::admin) out.admin = held.members[i].key;
    out.version = held.version;
    out.digest = digest;
    out.rule = held.location_rule;
    out.member_count = held.member_count;
    out.ended = ended;
    for (std::size_t i = 0; i < held.member_count; ++i) {
        out.members[i] = held.members[i].key;
        out.added_in[i] = held.members[i].added_in;
    }
    return true;
}

std::size_t BoardGroupMessagesRuntime::signed_roster(std::uint64_t group, std::uint8_t* out, std::size_t capacity) {
    Timed timed(*this, Step::rosters);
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
