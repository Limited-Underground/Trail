#include "board_group_nearby_runtime.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <new>
#include <string_view>

#include "board_direct_runtime.hpp"
#include "companion_group_runtime.hpp"
#include "companion_public_profile_storage.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "group_nearby_storage.hpp"
#include "heltec_group_roster_identity.hpp"
#include "nvs.h"
#include "opentrail/companion_group_owner.hpp"
#include "opentrail/discovery_peer_policy.hpp"
#include "opentrail/group_nearby_board.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {
constexpr char kTag[] = "groups_nearby";
namespace discovery = companion::discovery;
namespace storage = ::opentrail::targets::heltec_v4_bench;
using Ports = discovery::GroupNearbyPorts;

static_assert(kGroupNearbyFrameBytes == std::tuple_size<discovery::wire::AnswerBuffer>::value);

class BoardPorts final : public Ports {
public:
    GroupState group(discovery::GroupId id, Group& out) override {
        out = {};
        auto* owner = companion_group_owner_started();
        if (owner == nullptr) return GroupState::unavailable;
        companion::ConfigurationGroupOwner::NearbyGroup held{};
        using State = companion::ConfigurationGroupOwner::NearbyGroupState;
        const auto state = owner->nearby_group(id, held);
        if (state != State::active) return state == State::not_ours ? GroupState::not_ours : GroupState::unavailable;
        out.rule = static_cast<std::uint8_t>(held.rule);
        out.name = held.name;
        out.has_room = held.has_room();
        return GroupState::active;
    }
    bool member_name(discovery::GroupId id, const discovery::qr::ApprovedJoiner& device,
                     companion::GroupNearbyName& out) override {
        auto* owner = companion_group_owner_started();
        companion::GroupConfigurationLabel name{};
        if (owner == nullptr || !owner->nearby_member_name(id, device, name) || name.size > out.bytes.size())
            return false;
        out = {};
        out.size = name.size;
        std::copy_n(name.bytes.begin(), name.size, out.bytes.begin());
        return true;
    }
    discovery::ApproveStatus approve(discovery::GroupId id, const discovery::qr::ApprovedJoiner& device,
                                     std::string_view name, discovery::qr::DescriptorBytes& out) override {
        auto* owner = companion_group_owner_started();
        const auto status = owner ? owner->approve_joiner(id, device, name, out) : discovery::ApproveStatus::unavailable;
        ESP_LOGI(kTag, "approve status=%u", static_cast<unsigned>(status));
        return status;
    }
    void withdraw(discovery::GroupId id) override {
        if (auto* owner = companion_group_owner_started()) owner->withdraw_approved(id);
    }
    bool join_running() override {
        auto* owner = companion_group_owner_started();
        return group_any_join_running() || (owner != nullptr && owner->pending_join_now());
    }
    discovery::GroupId admin_join() override { return group_admin_join_running(); }
    bool place_free() override {
        auto* owner = companion_group_owner_started();
        std::array<std::uint64_t, companion::kConfigurationGroupSlots> held{};
        std::size_t count = 0;
        // Not readable now: the join itself decides.
        return owner == nullptr || !owner->messaging_held_groups(held, count) || count < held.size();
    }
    companion::GroupConfigurationStatus join(const discovery::qr::DescriptorBytes& invite) override {
        auto* owner = companion_group_owner_started();
        const auto status = owner ? owner->join_approved(invite) : companion::GroupConfigurationStatus::unavailable;
        ESP_LOGI(kTag, "approved; join status=%u", static_cast<unsigned>(status));
        return status;
    }
    discovery::wire::Name<discovery::wire::kRequestNameMaxBytes> own_name() override {
        discovery::wire::Name<discovery::wire::kRequestNameMaxBytes> name{};
        std::array<char, identity::roster::kMaximumAliasBytes> alias{};
        std::size_t size = 0;
        if (!board_public_alias(alias, size)) return name;
        std::array<std::uint8_t, identity::roster::kMaximumAliasBytes> bytes{};
        std::copy_n(alias.begin(), size, bytes.begin());
        name.size = static_cast<std::uint8_t>(
            discovery::wire::fitted_name_size(bytes.data(), size, discovery::wire::kRequestNameMaxBytes));
        std::copy_n(bytes.begin(), name.size, name.bytes.begin());
        return name;
    }
    Load load(discovery::DiscoverableRecord& out) override {
        nvs_handle_t handle = 0;
        const auto opened = nvs_open(storage::kGroupNearbyNvsNamespace, NVS_READONLY, &handle);
        if (opened == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        if (opened != ESP_OK) return Load::failed;
        std::size_t size = out.size();
        const auto read = nvs_get_blob(handle, storage::kGroupNearbyNvsKey, out.data(), &size);
        nvs_close(handle);
        // A record of another size is not one this build wrote: none.
        if (read == ESP_ERR_NVS_NOT_FOUND || read == ESP_ERR_NVS_INVALID_LENGTH) return Load::absent;
        if (read != ESP_OK) return Load::failed;
        return size == out.size() ? Load::kept : Load::absent;
    }
    bool save(const discovery::DiscoverableRecord& record) override {
        nvs_handle_t handle = 0;
        if (nvs_open(storage::kGroupNearbyNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        const auto written = nvs_set_blob(handle, storage::kGroupNearbyNvsKey, record.data(), record.size());
        const auto committed = written == ESP_OK ? nvs_commit(handle) : written;
        nvs_close(handle);
        if (committed != ESP_OK) ESP_LOGW(kTag, "discoverable not kept error=%d", static_cast<int>(committed));
        return committed == ESP_OK;
    }
    Load load_removed(std::size_t place, discovery::RemovedRecord& out, std::size_t& size) override {
        nvs_handle_t handle = 0;
        const auto opened = nvs_open(storage::kGroupNearbyNvsNamespace, NVS_READONLY, &handle);
        if (opened == ESP_ERR_NVS_NOT_FOUND) return Load::absent;
        if (opened != ESP_OK) return Load::failed;
        size = out.size();
        const auto read = nvs_get_blob(handle, RemovedKey{place}.text, out.data(), &size);
        nvs_close(handle);
        if (read == ESP_ERR_NVS_NOT_FOUND || read == ESP_ERR_NVS_INVALID_LENGTH) return Load::absent;
        return read == ESP_OK ? Load::kept : Load::failed;
    }
    bool save_removed(std::size_t place, const discovery::RemovedRecord& record, std::size_t size) override {
        const RemovedKey key{place};
        nvs_stats_t stats{};
        // The new copy is written before the old one goes: a header, an index
        // and one entry for each 32 bytes.
        if (size != 0 && (nvs_get_stats(nullptr, &stats) != ESP_OK ||
                          stats.available_entries < storage::kGroupNearbyFreeEntries + 3 + (size + 31) / 32)) {
            ESP_LOGW(kTag, "removed device not kept: free entries=%u", static_cast<unsigned>(stats.available_entries));
            return false;
        }
        nvs_handle_t handle = 0;
        if (nvs_open(storage::kGroupNearbyNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
        auto written = size != 0 ? nvs_set_blob(handle, key.text, record.data(), size) : nvs_erase_key(handle, key.text);
        if (size == 0 && written == ESP_ERR_NVS_NOT_FOUND) written = ESP_OK;
        const auto committed = written == ESP_OK ? nvs_commit(handle) : written;
        nvs_close(handle);
        if (committed != ESP_OK) ESP_LOGW(kTag, "removed device not kept error=%d", static_cast<int>(committed));
        return committed == ESP_OK;
    }

private:
    struct RemovedKey {
        explicit RemovedKey(std::size_t place) {
            std::copy(std::begin(storage::kGroupNearbyRemovedNvsKey), std::end(storage::kGroupNearbyRemovedNvsKey), text);
            text[sizeof(storage::kGroupNearbyRemovedNvsKey) - 1] = static_cast<char>('0' + place);
        }
        char text[sizeof(storage::kGroupNearbyRemovedNvsKey) + 1]{};
    };
};

// The blocked list of chats (D-295). A list that cannot be read reads as
// blocked: nothing is answered.
class BoardPolicy final : public discovery::NearbyPolicy {
public:
    bool blocked(const discovery::wire::ProbeId& probe, const discovery::wire::Salt& salt,
                 const discovery::wire::Token& token) override {
        auto* owner = direct_conversation_owner();
        return owner == nullptr || discovery::ConversationPeerPolicy{*owner}.standing(probe, salt, token) ==
                                       discovery::PeerStanding::blocked;
    }
    bool blocked_key(const discovery::IdentityKey& key) override {
        auto* owner = direct_conversation_owner();
        return owner == nullptr || !owner->load() || owner->blocked(key);
    }
    // GroupNearbyBoard keeps the removed devices itself.
    bool removed_before(discovery::GroupId, const discovery::wire::ProbeId&, const discovery::wire::Salt&,
                        const discovery::wire::Token&) override {
        return false;
    }
};

class Runtime final : public companion::ConfigurationGroupNearbyBackend {
public:
    void attach(security::SecureRandomSource& random) { random_ = &random; }
    void bind(companion::DeviceNameAuthoritySource& authority) { authority_ = &authority; }

    companion::GroupNearbyResult execute(const companion::DeviceNameContext& context,
                                         const companion::GroupNearbyCommand& command) noexcept override {
        if (board_ == nullptr) return {command.operation, companion::GroupNearbyStatus::unavailable};
        const auto result = board_->execute(context, command);
        using Op = companion::GroupNearbyOperation;
        // The reads are polled; the others are logged with their outcome.
        if (command.operation != Op::read_found && command.operation != Op::ask_status &&
            command.operation != Op::read_request &&
            !(command.operation == Op::discoverable && command.action == companion::GroupNearbyAction::read))
            ESP_LOGI(kTag, "command op=%u action=%u status=%u", static_cast<unsigned>(command.operation),
                     static_cast<unsigned>(command.action), static_cast<unsigned>(result.status));
        return result;
    }

    void tick(std::uint64_t now_ms) {
        if (authority_ == nullptr || random_ == nullptr || companion_group_owner_started() == nullptr) return;
        if (board_ == nullptr && !make(now_ms)) return;
        board_->service(authority_->current());
        if (board_->counters() == logged_) return;
        logged_ = board_->counters();
        ESP_LOGI(kTag, "probes=%lu answered=%lu requests=%lu checks=%lu cards=%lu approved=%lu denied=%lu",
                 static_cast<unsigned long>(logged_.probes), static_cast<unsigned long>(logged_.answered),
                 static_cast<unsigned long>(logged_.requests), static_cast<unsigned long>(logged_.checks),
                 static_cast<unsigned long>(logged_.cards), static_cast<unsigned long>(logged_.approved),
                 static_cast<unsigned long>(logged_.denied));
    }
    discovery::GroupNearbyBoard* board() { return board_; }
    void removed_by_admin(std::uint64_t group, const discovery::IdentityKey& member) {
        // The first seconds after a start: made now rather than at the next tick.
        next_try_ms_ = 0;
        if (random_ == nullptr || (board_ == nullptr && !make(0))) {
            ESP_LOGW(kTag, "removed device not kept: not ready");
            return;
        }
        board_->removed_by_admin(group, member);
    }

private:
    bool make(std::uint64_t now_ms) {
        if (now_ms < next_try_ms_) return false;
        next_try_ms_ = now_ms + 5000;
        identity::roster::PublicKey key{};
        if (!companion_group_local_key(key)) return false;
        // Made once, in PSRAM like the chat radio, so internal RAM does not
        // grow (I-347).
        using Board = discovery::GroupNearbyBoard;
        void* memory = heap_caps_aligned_alloc(alignof(Board), sizeof(Board), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (memory == nullptr) {
            ESP_LOGE(kTag, "no memory for groups nearby; it stays off");
            next_try_ms_ = now_ms + 60000;
            return false;
        }
        discovery::IdentityKey identity{};
        std::copy(key.begin(), key.end(), identity.begin());
        board_ = new (memory) Board{*random_, identity, policy_, crypto_, ports_};
        ESP_LOGI(kTag, "ready bytes=%u", static_cast<unsigned>(sizeof(Board)));
        return true;
    }

    security::SecureRandomSource* random_{nullptr};
    companion::DeviceNameAuthoritySource* authority_{nullptr};
    HeltecGroupRosterCrypto crypto_;
    BoardPolicy policy_;
    BoardPorts ports_;
    discovery::GroupNearbyBoard* board_{nullptr};
    discovery::GroupNearbyBoard::Counters logged_{};
    std::uint64_t next_try_ms_{0};
};

Runtime& runtime() {
    static Runtime value;
    return value;
}
}  // namespace

void attach_group_nearby(security::SecureRandomSource& random) { runtime().attach(random); }

companion::ConfigurationGroupNearbyBackend& companion_group_nearby_backend(
    companion::DeviceNameAuthoritySource& authority) {
    runtime().bind(authority);
    return runtime();
}

void group_nearby_tick(std::uint64_t now_ms) { runtime().tick(now_ms); }

bool group_nearby_on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms) {
    auto* board = runtime().board();
    return board != nullptr && board->on_frame(data, size, now_ms);
}

bool group_nearby_next_frame(std::uint64_t now_ms, std::uint8_t (&out)[kGroupNearbyFrameBytes], std::size_t& size) {
    size = 0;
    auto* board = runtime().board();
    if (board == nullptr) return false;
    discovery::wire::AnswerBuffer frame{};
    if (!board->next_frame(now_ms, frame, size)) return false;
    std::copy_n(frame.begin(), size, out);
    return true;
}

bool group_nearby_launch_allowed() {
    auto* board = runtime().board();
    return board != nullptr && board->launch_allowed();
}

void group_nearby_removed_by_admin(std::uint64_t group, const std::array<std::uint8_t, 32>& member) {
    runtime().removed_by_admin(group, member);
}

#if OPENTRAIL_GATEWAY
companion::discovery::GroupNearbyBoard* group_nearby_board() { return runtime().board(); }
#endif

void group_nearby_groups_changed() {
    if (auto* board = runtime().board()) board->groups_changed();
}

}  // namespace opentrail::target::heltec_v4_bench
