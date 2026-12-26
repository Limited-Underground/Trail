#include "opentrail/group_nearby_removed.hpp"

#include <algorithm>

#include "opentrail/configuration_store.hpp"
#include "opentrail/discovery_tokens.hpp"

namespace opentrail::companion::discovery {
namespace {
constexpr std::size_t kKeyBytes = sizeof(IdentityKey);
constexpr std::size_t kHeadBytes = 16;
}  // namespace

std::size_t RemovedDevices::encode(const List& list, RemovedRecord& out) {
    out = {'O', 'T', 'G', 'R', 1, list.count};
    for (std::size_t i = 0; i < 8; ++i) out[8 + i] = static_cast<std::uint8_t>(list.group >> (8 * i));
    std::size_t at = kHeadBytes;
    for (std::size_t n = 0; n < list.count; ++n, at += kKeyBytes)
        std::copy(list.keys[n].begin(), list.keys[n].end(), out.begin() + at);
    const auto crc = persistence::configuration_crc32({out.data(), at});
    for (std::size_t i = 0; i < 4; ++i) out[at++] = static_cast<std::uint8_t>(crc >> (8 * i));
    return at;
}

// Anything this build did not write reads as no list.
bool RemovedDevices::decode(const RemovedRecord& record, std::size_t size, List& out) {
    out = {};
    const std::size_t count = record[5];
    if (count == 0 || count > kRemovedPerGroup || size != kHeadBytes + count * kKeyBytes + 4) return false;
    out.count = static_cast<std::uint8_t>(count);
    for (std::size_t i = 0; i < 8; ++i) out.group |= static_cast<std::uint64_t>(record[8 + i]) << (8 * i);
    for (std::size_t n = 0; n < count; ++n)
        std::copy_n(record.begin() + kHeadBytes + n * kKeyBytes, kKeyBytes, out.keys[n].begin());
    RemovedRecord again{};
    if (out.group != 0 && encode(out, again) == size && std::equal(again.begin(), again.begin() + size, record.begin()))
        return true;
    out = {};
    return false;
}

void RemovedDevices::add(std::uint64_t group, const IdentityKey& key) {
    List* list = nullptr;
    for (auto& l : lists_) if (l.group == group) list = &l;
    if (list == nullptr)
        for (auto& l : lists_) if (l.group == 0) { list = &l; break; }
    // A board has at most four groups, and the lists of ended ones are dropped.
    if (list == nullptr) return;
    list->group = group;
    // Removed again: it becomes the newest.
    auto end = std::remove(list->keys.begin(), list->keys.begin() + list->count, key);
    if (end == list->keys.end()) end = std::move(list->keys.begin() + 1, list->keys.end(), list->keys.begin());
    *end = key;
    list->count = static_cast<std::uint8_t>(end - list->keys.begin() + 1);
    list->unsaved = true;
    next_ms_ = 0;
}

void RemovedDevices::remember(std::uint64_t group, const IdentityKey& key) {
    if (group == 0 || key == IdentityKey{}) return;
    if (loaded_) return add(group, key);
    auto place = std::find_if(waiting_.begin(), waiting_.end(), [](const Waiting& w) { return w.group == 0; });
    if (place == waiting_.end()) place = std::move(waiting_.begin() + 1, waiting_.end(), waiting_.begin());
    *place = {group, key};
}

bool RemovedDevices::contains(std::uint64_t group, const wire::ProbeId& probe, const wire::Salt& salt,
                              const wire::Token& token) const {
    if (group == 0) return false;
    for (const auto& w : waiting_) if (w.group == group && token_matches(w.key, probe, salt, token)) return true;
    for (const auto& l : lists_) {
        if (l.group != group) continue;
        for (std::size_t n = 0; n < l.count; ++n) if (token_matches(l.keys[n], probe, salt, token)) return true;
    }
    return false;
}

void RemovedDevices::forget_group(std::uint64_t group) {
    if (group == 0) return;
    for (auto& w : waiting_) if (w.group == group) w = {};
    for (auto& l : lists_) {
        if (l.group != group) continue;
        l = {};
        l.unsaved = true;
        next_ms_ = 0;
    }
}

bool RemovedDevices::service(std::uint64_t now_ms) {
    if (now_ms < next_ms_) return loaded_;
    if (!loaded_) {
        for (std::size_t place = 0; place < lists_.size(); ++place) {
            std::size_t size = 0;
            const auto result = store_.load_removed(place, record_, size);
            if (result == RemovedDevicesStore::Load::failed) {
                lists_ = {};
                next_ms_ = now_ms + kReadRetryMs;
                return false;
            }
            if (result == RemovedDevicesStore::Load::kept) (void)decode(record_, size, lists_[place]);
        }
        loaded_ = true;
        for (auto& w : waiting_) {
            if (w.group != 0) add(w.group, w.key);
            w = {};
        }
    }
    for (std::size_t place = 0; place < lists_.size(); ++place) {
        auto& list = lists_[place];
        if (!list.unsaved) continue;
        const auto size = list.group == 0 ? 0 : encode(list, record_);
        list.unsaved = !store_.save_removed(place, record_, size);
        // One write a pass; a failed one waits, and the others with it.
        next_ms_ = list.unsaved ? now_ms + kWriteRetryMs : 0;
        break;
    }
    return true;
}

}  // namespace opentrail::companion::discovery
