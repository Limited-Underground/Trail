#include "opentrail/group_qr_pair_keys.hpp"

#include <algorithm>

#include "opentrail/configuration_store.hpp"

namespace opentrail::persistence {
namespace {
using Error = GroupQrPairKeyError;
using KvError = PersistentKvBackendError;
constexpr char kPartition[] = "ot_state";
constexpr std::array<std::uint8_t, 5> kHeader{'O', 'T', 'G', 'K', 1};
constexpr std::size_t kGroupOffset = 8 + identity::roster::kFingerprintBytes;
constexpr std::size_t kEntriesOffset = kGroupOffset + 8;
constexpr std::size_t kChecksumOffset = GroupQrPairKeys::kRecordBytes - 4;

template <std::size_t N>
bool nonzero(const std::array<std::uint8_t, N>& value) {
    return std::any_of(value.begin(), value.end(), [](std::uint8_t b) { return b != 0; });
}

// Key bytes are cleared through a volatile pointer so the store is not elided.
void wipe(void* data, std::size_t size) {
    volatile auto* p = static_cast<volatile std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) p[i] = 0;
}

void put_u(std::uint8_t*& p, std::uint64_t value, std::size_t bytes) {
    for (std::size_t i = 0; i < bytes; ++i) *p++ = static_cast<std::uint8_t>(value >> (8 * i));
}
std::uint64_t get_u(const std::uint8_t*& p, std::size_t bytes) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < bytes; ++i) value |= static_cast<std::uint64_t>(*p++) << (8 * i);
    return value;
}
template <std::size_t N>
void put_a(std::uint8_t*& p, const std::array<std::uint8_t, N>& value) { p = std::copy(value.begin(), value.end(), p); }
template <std::size_t N>
void get_a(const std::uint8_t*& p, std::array<std::uint8_t, N>& value) { std::copy_n(p, N, value.begin()); p += N; }

bool entry_valid(const GroupQrPairKeys::Entry& e, const identity::roster::PublicKey& local) {
    return nonzero(e.peer) && e.peer != local && e.epoch != 0 && nonzero(e.transaction) && nonzero(e.transmit) &&
           nonzero(e.receive) && e.transmit != e.receive;
}

bool same_entry(const GroupQrPairKeys::Entry& a, const GroupQrPairKeys::Entry& b) {
    return a.peer == b.peer && a.epoch == b.epoch && a.transaction == b.transaction && a.transmit == b.transmit &&
           a.receive == b.receive;
}
} // namespace

void GroupQrPairKeys::drop() {
    wipe(groups_.data(), sizeof(groups_));
    groups_ = {};
    wipe(&staged_, sizeof(staged_));
    staged_ = {};
    loaded_ = false;
}

void GroupQrPairKeys::encode(const Group& group, Record& out) const {
    out.fill(0);
    std::copy(kHeader.begin(), kHeader.end(), out.begin());
    std::copy(local_.begin(), local_.end(), out.begin() + 8);
    auto* g = out.data() + kGroupOffset;
    put_u(g, group.id, 8);
    auto* p = out.data() + kEntriesOffset;
    for (const auto& slot : group.peers) {
        if (slot.used) {
            auto* q = p;
            *q++ = slot.entry.lanes_started ? 2 : 1;
            put_a(q, slot.entry.peer);
            put_u(q, slot.entry.epoch, 4);
            put_a(q, slot.entry.transaction);
            put_a(q, slot.entry.transmit);
            put_a(q, slot.entry.receive);
        }
        p += kEntryBytes;
    }
    auto* c = out.data() + kChecksumOffset;
    put_u(c, configuration_crc32({out.data(), kChecksumOffset}), 4);
}

bool GroupQrPairKeys::decode(const Record& in, Group& group) const {
    const auto* c = in.data() + kChecksumOffset;
    if (!std::equal(kHeader.begin(), kHeader.end(), in.begin()) || in[5] || in[6] || in[7] ||
        get_u(c, 4) != configuration_crc32({in.data(), kChecksumOffset}) ||
        !std::equal(local_.begin(), local_.end(), in.begin() + 8)) return false;
    Group staged{};
    staged.present = true;
    const auto* g = in.data() + kGroupOffset;
    staged.id = get_u(g, 8);
    const auto* p = in.data() + kEntriesOffset;
    for (auto& slot : staged.peers) {
        if (p[0] > 2) return false;
        if (p[0] != 0) {
            const auto* q = p + 1;
            slot.used = true;
            slot.entry.lanes_started = p[0] == 2;
            get_a(q, slot.entry.peer);
            slot.entry.epoch = static_cast<std::uint32_t>(get_u(q, 4));
            get_a(q, slot.entry.transaction);
            get_a(q, slot.entry.transmit);
            get_a(q, slot.entry.receive);
            if (staged.id == 0 || !entry_valid(slot.entry, local_)) return false;
        } else if (std::any_of(p, p + kEntryBytes, [](std::uint8_t b) { return b != 0; })) {
            return false;
        }
        p += kEntryBytes;
    }
    for (std::size_t i = 0; i < staged.peers.size(); ++i)
        for (std::size_t j = i + 1; j < staged.peers.size(); ++j)
            if (staged.peers[i].used && staged.peers[j].used && staged.peers[i].entry.peer == staged.peers[j].entry.peer)
                return false;
    group = staged;
    wipe(staged.peers.data(), sizeof(staged.peers));
    return true;
}

GroupQrPairKeyError GroupQrPairKeys::reopen() {
    drop();
    if (!nonzero(local_)) return Error::invalid;
    bool any = false;
    Groups loaded{};
    for (std::size_t i = 0; i < kGroups; ++i) {
        Record bytes{};
        std::size_t size = 0;
        const auto read = backend_.read_blob(kPartition, kNamespace, kKeys[i], bytes.data(), bytes.size(), size);
        if (read == KvError::not_found) continue;
        if (read != KvError::none) { wipe(bytes.data(), bytes.size()); wipe(loaded.data(), sizeof(loaded)); return Error::storage_failure; }
        const bool ok = size == bytes.size() && decode(bytes, loaded[i]);
        wipe(bytes.data(), bytes.size());
        if (!ok) { wipe(loaded.data(), sizeof(loaded)); return Error::invalid_record; }
        any = true;
    }
    for (std::size_t i = 0; i < kGroups; ++i)
        for (std::size_t j = i + 1; j < kGroups; ++j)
            if (loaded[i].id != 0 && loaded[i].id == loaded[j].id) { wipe(loaded.data(), sizeof(loaded)); return Error::invalid_record; }
    // #546 review: the stage record (absent until the first join).
    Group stage{};
    {
        Record bytes{};
        std::size_t size = 0;
        const auto read = backend_.read_blob(kPartition, kNamespace, kStageKey, bytes.data(), bytes.size(), size);
        if (read != KvError::none && read != KvError::not_found) {
            wipe(bytes.data(), bytes.size());
            wipe(loaded.data(), sizeof(loaded));
            return Error::storage_failure;
        }
        if (read == KvError::none) {
            const bool ok = size == bytes.size() && decode(bytes, stage) &&
                            std::count_if(stage.peers.begin(), stage.peers.end(),
                                          [](const Slot& s) { return s.used; }) <= 1 &&
                            (stage.id == 0) == !stage.peers[0].used;
            wipe(bytes.data(), bytes.size());
            if (!ok) { wipe(&stage, sizeof(stage)); wipe(loaded.data(), sizeof(loaded)); return Error::invalid_record; }
        }
    }
    groups_ = loaded;
    staged_ = stage;
    wipe(loaded.data(), sizeof(loaded));
    wipe(&stage, sizeof(stage));
    loaded_ = true;
    return any || staged_.id != 0 ? Error::none : Error::missing;
}

GroupQrPairKeyError GroupQrPairKeys::write(std::size_t index, const Group& group) {
    return write_key(kKeys[index], group);
}

GroupQrPairKeyError GroupQrPairKeys::write_key(const char* key, const Group& group) {
    Record bytes{}, readback{};
    encode(group, bytes);
    drop();  // any failure from here may have applied the record
    std::size_t size = 0;
    const bool ok = backend_.write_blob(kPartition, kNamespace, key, bytes.data(), bytes.size()) ==
                        KvError::none &&
                    backend_.commit(kPartition, kNamespace) == KvError::none &&
                    backend_.read_blob(kPartition, kNamespace, key, readback.data(), readback.size(), size) ==
                        KvError::none &&
                    size == readback.size() && readback == bytes;
    wipe(bytes.data(), bytes.size());
    wipe(readback.data(), readback.size());
    if (!ok) return Error::storage_failure;
    return reopen() == Error::invalid_record ? Error::storage_failure : Error::none;
}

bool GroupQrPairKeys::can_take(std::uint64_t group, const identity::roster::PublicKey& peer) const {
    if (!loaded_ || group == 0) return false;
    const auto at = std::find_if(groups_.begin(), groups_.end(), [&](const Group& g) { return g.id == group; });
    if (at == groups_.end())
        return std::any_of(groups_.begin(), groups_.end(), [](const Group& g) { return g.id == 0; });
    return std::any_of(at->peers.begin(), at->peers.end(),
                       [&](const Slot& s) { return !s.used || s.entry.peer == peer; });
}

GroupQrPairKeyError GroupQrPairKeys::stage(std::uint64_t group, const Entry& entry) {
    if (!loaded_) return Error::storage_failure;
    if (group == 0 || !entry_valid(entry, local_)) return Error::invalid;
    if (!can_take(group, entry.peer)) return Error::refused;  // the join must not commit
    // Never a transaction already kept for this pair (no going back).
    for (const auto& g : groups_)
        if (g.id == group)
            for (const auto& s : g.peers)
                if (s.used && s.entry.peer == entry.peer && s.entry.transaction == entry.transaction)
                    return same_entry(s.entry, entry) ? Error::none : Error::refused;
    Group next{};
    next.present = true;
    next.id = group;
    next.peers[0] = {true, entry};
    next.peers[0].entry.lanes_started = false;
    const auto result = write_key(kStageKey, next);
    wipe(&next, sizeof(next));
    return result;
}

bool GroupQrPairKeys::staged(std::uint64_t& group, Entry& out) const {
    if (!loaded_ || staged_.id == 0 || !staged_.peers[0].used) return false;
    group = staged_.id;
    out = staged_.peers[0].entry;
    return true;
}

GroupQrPairKeyError GroupQrPairKeys::promote(const identity::roster::Digest& transaction) {
    if (!loaded_) return Error::storage_failure;
    if (staged_.id == 0 || !staged_.peers[0].used || staged_.peers[0].entry.transaction != transaction) {
        // Already promoted (a repeat after a cut, or at the next start): kept.
        for (const auto& g : groups_)
            for (const auto& s : g.peers)
                if (s.used && s.entry.transaction == transaction) return Error::none;
        return Error::invalid;
    }
    const auto group = staged_.id;
    auto entry = staged_.peers[0].entry;
    auto result = replace(group, entry);
    wipe(&entry, sizeof(entry));
    if (result != Error::none) return result;
    return drop_staged();
}

GroupQrPairKeyError GroupQrPairKeys::drop_staged() {
    if (!loaded_) return Error::storage_failure;
    if (staged_.id == 0 && !staged_.peers[0].used) return Error::none;
    Group empty{};
    empty.present = true;
    return write_key(kStageKey, empty);
}

GroupQrPairKeyError GroupQrPairKeys::replace(std::uint64_t group, const Entry& entry) {
    if (!loaded_) return Error::storage_failure;
    if (group == 0 || !entry_valid(entry, local_)) return Error::invalid;
    const auto at = std::find_if(groups_.begin(), groups_.end(), [&](const Group& g) { return g.id == group; });
    if (at == groups_.end()) return store(group, entry);
    Group next = *at;
    for (auto& slot : next.peers) {
        if (!slot.used || slot.entry.peer != entry.peer) continue;
        if (same_entry(slot.entry, entry)) {
            wipe(next.peers.data(), sizeof(next.peers));
            return Error::none;
        }
        // The same peer under a different transaction only: never another
        // board's keys in this place.
        if (slot.entry.transaction == entry.transaction) {
            wipe(next.peers.data(), sizeof(next.peers));
            return Error::refused;
        }
        slot.entry = entry;
        slot.entry.lanes_started = false;
        const auto result = write(static_cast<std::size_t>(at - groups_.begin()), next);
        wipe(next.peers.data(), sizeof(next.peers));
        return result;
    }
    wipe(next.peers.data(), sizeof(next.peers));
    return store(group, entry);
}

GroupQrPairKeyError GroupQrPairKeys::store(std::uint64_t group, const Entry& entry) {
    if (!loaded_) return Error::storage_failure;
    if (group == 0 || !entry_valid(entry, local_)) return Error::invalid;
    auto at = std::find_if(groups_.begin(), groups_.end(), [&](const Group& g) { return g.id == group; });
    if (at == groups_.end()) at = std::find_if(groups_.begin(), groups_.end(), [](const Group& g) { return g.id == 0; });
    if (at == groups_.end()) return Error::refused;  // four groups already hold keys
    Group next = *at;
    next.id = group;
    for (const auto& slot : next.peers) {
        if (slot.used && slot.entry.peer == entry.peer) {
            const bool same = same_entry(slot.entry, entry);
            wipe(next.peers.data(), sizeof(next.peers));
            return same ? Error::none : Error::refused;
        }
    }
    const auto free = std::find_if(next.peers.begin(), next.peers.end(), [](const Slot& s) { return !s.used; });
    if (free == next.peers.end()) { wipe(next.peers.data(), sizeof(next.peers)); return Error::refused; }
    *free = {true, entry};
    const auto index = static_cast<std::size_t>(at - groups_.begin());
    const auto result = write(index, next);
    wipe(next.peers.data(), sizeof(next.peers));
    return result;
}

bool GroupQrPairKeys::find(std::uint64_t group, const identity::roster::PublicKey& peer, Entry& out) const {
    if (!loaded_ || group == 0) return false;
    for (const auto& g : groups_) {
        if (g.id != group) continue;
        for (const auto& slot : g.peers) {
            if (slot.used && slot.entry.peer == peer) { out = slot.entry; return true; }
        }
    }
    return false;
}

std::size_t GroupQrPairKeys::count(std::uint64_t group) const {
    if (!loaded_ || group == 0) return 0;
    for (const auto& g : groups_)
        if (g.id == group)
            return static_cast<std::size_t>(std::count_if(g.peers.begin(), g.peers.end(), [](const Slot& s) { return s.used; }));
    return 0;
}

bool GroupQrPairKeys::at(std::size_t group_slot, std::size_t peer_slot, std::uint64_t& group, Entry& out) const {
    if (!loaded_ || group_slot >= kGroups || peer_slot >= kPeers) return false;
    const auto& g = groups_[group_slot];
    const auto& slot = g.peers[peer_slot];
    if (!g.present || g.id == 0 || !slot.used) return false;
    group = g.id;
    out = slot.entry;
    return true;
}

GroupQrPairKeyError GroupQrPairKeys::mark_lanes_started(std::size_t group_slot, std::size_t peer_slot,
                                                        const identity::roster::Digest& transaction) {
    if (!loaded_) return Error::storage_failure;
    if (group_slot >= kGroups || peer_slot >= kPeers) return Error::invalid;
    const auto& held = groups_[group_slot];
    const auto& slot = held.peers[peer_slot];
    if (!held.present || held.id == 0 || !slot.used || slot.entry.transaction != transaction) return Error::invalid;
    if (slot.entry.lanes_started) return Error::none;
    Group next = held;
    next.peers[peer_slot].entry.lanes_started = true;
    const auto result = write(group_slot, next);
    wipe(next.peers.data(), sizeof(next.peers));
    return result;
}

GroupQrPairKeyError GroupQrPairKeys::wipe_group(std::uint64_t group) {
    if (!loaded_) return Error::storage_failure;
    if (group == 0) return Error::invalid;
    // #546 review: a join of that group still staged goes too, so a stopped
    // group keeps no key bytes and nothing can promote them later.
    if (staged_.id == group) {
        const auto dropped = drop_staged();
        if (dropped != Error::none) return dropped;
    }
    const auto at = std::find_if(groups_.begin(), groups_.end(), [&](const Group& g) { return g.id == group; });
    if (at == groups_.end()) return Error::none;  // nothing kept for that group
    Group empty{};
    empty.present = true;
    return write(static_cast<std::size_t>(at - groups_.begin()), empty);
}

GroupQrPairKeyError GroupQrPairKeys::reclaim_unheld(const std::uint64_t* held, std::size_t count,
                                                    std::size_t& dropped) {
    dropped = 0;
    if (!loaded_) return Error::storage_failure;
    if (held == nullptr && count != 0) return Error::invalid;
    for (std::size_t i = 0; i < kGroups; ++i) {
        const auto id = groups_[i].id;
        if (id == 0 || std::find(held, held + count, id) != held + count) continue;
        Group empty{};
        empty.present = true;
        const auto result = write(i, empty);
        if (result != Error::none) return result;
        ++dropped;
    }
    return Error::none;
}

GroupQrPairKeyError GroupQrPairKeys::free_place(std::uint64_t group, const identity::roster::PublicKey* keep,
                                                std::size_t keep_count, const identity::roster::PublicKey* first,
                                                std::size_t first_count, std::size_t& dropped) {
    dropped = 0;
    if (!loaded_) return Error::storage_failure;
    if (group == 0 || (keep == nullptr && keep_count != 0) || (first == nullptr && first_count != 0))
        return Error::invalid;
    const auto at = std::find_if(groups_.begin(), groups_.end(), [&](const Group& g) { return g.id == group; });
    if (at == groups_.end()) return Error::none;
    const auto in = [](const identity::roster::PublicKey* list, std::size_t count,
                       const identity::roster::PublicKey& peer) { return std::find(list, list + count, peer) != list + count; };
    auto place = at->peers.size();
    bool preferred = false;
    for (std::size_t i = 0; i < at->peers.size(); ++i) {
        const auto& slot = at->peers[i];
        if (!slot.used) return Error::none;  // there is room
        if (preferred || in(keep, keep_count, slot.entry.peer)) continue;
        preferred = in(first, first_count, slot.entry.peer);
        if (preferred || place == at->peers.size()) place = i;
    }
    if (place == at->peers.size()) return Error::none;
    Group next = *at;
    wipe(&next.peers[place], sizeof(next.peers[place]));
    next.peers[place] = {};
    const auto result = write(static_cast<std::size_t>(at - groups_.begin()), next);
    wipe(next.peers.data(), sizeof(next.peers));
    if (result == Error::none) dropped = 1;
    return result;
}

} // namespace opentrail::persistence
