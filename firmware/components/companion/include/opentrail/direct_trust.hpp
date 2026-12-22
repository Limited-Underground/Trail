#pragma once
// D-295: the board's trusted devices, beside its chat catalog.
//
// A device is trusted once this board finished a chat with it. End keeps the
// trust, so either person can start again without the first-time steps (a
// continuation request is answered by itself, and the pairing must reach
// exactly the trusted key). Remove from contacts (OTDC 26) and Block take it
// away; Unblock does not give it back. The same record holds the person's
// "Only my contacts can ask to chat" choice (OTDC 27): first-time requests
// from devices not trusted here are dropped without a reply.
//
// D-296: each entry also keeps the two halves of the pair's contact secret
// (this board's own half, and the half the other board sent inside the chat's
// session, OTCS). With both, a request to start again is tagged with a secret
// only the two boards hold; it is answered while not discoverable.
//
// D-304: and two request counters for that contact: the last one this board
// sent (each request to start again takes the next, saved before it goes) and
// the highest it accepted from the other board (a request is answered only
// for a higher one, saved before the answer). So a request the target heard
// never works again, after its time, a restart or anything else; one it never
// heard can still start one pairing (I-372). A counter at
// UINT32_MAX sends nothing more (Block, Unblock or a fresh entry start it again). A new
// half from the other board (it made a new entry for this one) starts the
// accepted counter again at 0.
//
// The halves and counters are kept in default NVS like the rest of the
// record: readable from the flash chip unless flash encryption is on.
//
// Record "OTT3" in its own small store (default NVS on the board, erased by a
// factory reset): magic 4, flags 1 (bit 0 contacts-only), 3 zero, the next
// order number u32, 4 zero, then kTrusted entries of identity key 32, own
// half 16, their half 16, sent u32, seen u32 and order u32 (an all-zero entry
// is empty). When the list is full (kContacts used entries, I-376), the oldest
// entry whose device has no chat on this board goes. A record of an earlier layout (OTT1, OTT2 from earlier
// builds of this work) reads as unreadable and fails closed.
//
// D-328 (I-415): Remove from contacts keeps the entry as removed: not trusted
// any more (no request is answered by itself, it is no contact), but its
// halves and counters stay, so a request to start again tagged with the pair's
// secret is still recognized and shown to the person as a chat request. Bytes
// 12 to 15 of the header hold one bit per removed entry (bit i, entry i;
// little-endian); an earlier build reads such a record as unreadable and
// fails closed. Block, Unblock and a new chat take the mark away.
//
// A record that cannot be read fails closed: nothing is trusted and
// contacts-only reads as on; a write then starts a fresh record that keeps
// contacts-only on. A failed read is tried again on the next use. App task
// only.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace opentrail::companion {

using DirectTrustKey = std::array<std::uint8_t, 32>;
using DirectTrustHalf = std::array<std::uint8_t, 16>;

class DirectTrustStorage {
public:
    enum class Load : std::uint8_t { present, absent, corrupt, failed };
    virtual ~DirectTrustStorage() = default;
    virtual Load load(std::uint8_t* out, std::size_t size) = 0;
    // NVS keeps the earlier record until the new one is whole.
    virtual bool save(const std::uint8_t* bytes, std::size_t size) = 0;
};

class DirectTrust final {
public:
    static constexpr std::size_t kTrusted = 32;
    // I-376 (bench 2026-12-16): default NVS has about 120 free entries on the
    // board, and each used entry takes about five (its own 76-byte key), so
    // the record holds at most kContacts used entries (removed ones count:
    // they keep their key too). The layout keeps kTrusted places, so records
    // of earlier builds read as they are; a list already above kContacts stays
    // at its size (each new contact takes the place of the oldest one without
    // a chat), since that list already fits its NVS.
    static constexpr std::size_t kContacts = 20;
    static_assert(kContacts <= kTrusted);
    static constexpr std::size_t kHeaderBytes = 16;
    static constexpr std::size_t kEntryBytes = 76;
    static constexpr std::size_t kRecordBytes = kHeaderBytes + kTrusted * kEntryBytes;
    static constexpr std::uint8_t kContactsOnly = 0x01;

    explicit DirectTrust(DirectTrustStorage& storage) : storage_(storage) {}
    DirectTrust(const DirectTrust&) = delete;
    DirectTrust& operator=(const DirectTrust&) = delete;

    // True when the record was read (or is absent). Tried again while it failed.
    bool load() {
        if (loaded_) return healthy_;
        buffer_ = {};
        const auto result = storage_.load(buffer_.data(), buffer_.size());
        if (result == DirectTrustStorage::Load::failed) return false;
        loaded_ = true;
        entries_ = {};
        flags_ = 0;
        next_order_ = 0;
        if (result == DirectTrustStorage::Load::absent) {
            healthy_ = true;
            return true;
        }
        healthy_ = result == DirectTrustStorage::Load::present && valid(buffer_);
        if (healthy_) apply(buffer_);
        return healthy_;
    }
    [[nodiscard]] bool healthy() const { return loaded_ && healthy_; }

    [[nodiscard]] bool contains(const DirectTrustKey& key) const {
        if (!healthy() || !nonzero(key)) return false;
        return std::any_of(entries_.begin(), entries_.end(),
                           [&](const Entry& e) { return e.key == key && !e.removed; });
    }
    // D-328: a key Remove from contacts took away, kept for its secret.
    [[nodiscard]] bool removed(const DirectTrustKey& key) const {
        const auto* e = find(key);
        return e != nullptr && e->removed;
    }
    // Fails closed while the record cannot be read.
    [[nodiscard]] bool contacts_only() const { return !healthy() || (flags_ & kContactsOnly) != 0; }
    [[nodiscard]] std::size_t size() const {
        return static_cast<std::size_t>(
            std::count_if(entries_.begin(), entries_.end(), [](const Entry& e) { return nonzero(e.key) && !e.removed; }));
    }
    // D-296: the halves of the contact secret kept for a trusted key (all zero: none yet).
    [[nodiscard]] DirectTrustHalf mine(const DirectTrustKey& key) const {
        const auto* e = find(key);
        return e != nullptr ? e->mine : DirectTrustHalf{};
    }
    [[nodiscard]] DirectTrustHalf theirs(const DirectTrustKey& key) const {
        const auto* e = find(key);
        return e != nullptr ? e->theirs : DirectTrustHalf{};
    }
    // Keeps a half for a key already trusted (saved at once); false otherwise.
    bool set_mine(const DirectTrustKey& key, const DirectTrustHalf& half) { return set_half(key, half, true); }
    bool set_theirs(const DirectTrustKey& key, const DirectTrustHalf& half) { return set_half(key, half, false); }
    // D-304: the next counter for a request to this contact, saved first;
    // nothing when it is not trusted, at the limit or not saved.
    std::optional<std::uint32_t> next_sent(const DirectTrustKey& key) {
        if (!nonzero(key) || !writable()) return std::nullopt;
        for (auto& e : entries_) {
            if (e.key != key) continue;
            if (e.removed || e.sent == UINT32_MAX) return std::nullopt;
            ++e.sent;
            dirty_ = true;
            if (!commit()) return std::nullopt;
            return e.sent;
        }
        return std::nullopt;
    }
    // D-304: true only for a counter above the highest accepted from this
    // contact, once the new value is saved.
    bool accept_seen(const DirectTrustKey& key, std::uint32_t counter) {
        if (!nonzero(key) || !writable()) return false;
        for (auto& e : entries_) {
            if (e.key != key) continue;
            if (counter <= e.seen) return false;
            e.seen = counter;
            dirty_ = true;
            return commit();
        }
        return false;
    }
    [[nodiscard]] std::uint32_t sent(const DirectTrustKey& key) const {
        const auto* e = find(key);
        return e != nullptr ? e->sent : 0;
    }
    [[nodiscard]] std::uint32_t seen(const DirectTrustKey& key) const {
        const auto* e = find(key);
        return e != nullptr ? e->seen : 0;
    }
    // Entry 0..kTrusted-1: a trusted key, or all zero.
    [[nodiscard]] DirectTrustKey key(std::size_t index) const {
        return healthy() && index < kTrusted ? entries_[index].key : DirectTrustKey{};
    }

    // Adds (or refreshes as newest) one key. in_use says which keys may not be
    // dropped to make room (a device with a chat here). Saves at once unless
    // save is false (several adds, then commit()).
    template <class InUse>
    bool add(const DirectTrustKey& key, InUse in_use, bool save = true) {
        if (!nonzero(key) || !writable()) return false;
        Entry* place = nullptr;
        for (auto& e : entries_)
            if (e.key == key) place = &e;
        const auto used = static_cast<std::size_t>(
            std::count_if(entries_.begin(), entries_.end(), [](const Entry& e) { return nonzero(e.key); }));
        if (place == nullptr && used < kContacts) {
            for (auto& e : entries_)
                if (!nonzero(e.key)) { place = &e; break; }
        }
        if (place == nullptr) {
            for (auto& e : entries_) {
                // Only a used entry gives up its place (at the cap, empty places stay empty).
                if (!nonzero(e.key) || in_use(e.key)) continue;
                if (place == nullptr || e.order < place->order) place = &e;
            }
        }
        if (place == nullptr) return false;
        if (next_order_ == UINT32_MAX) renumber();
        // A new entry starts without a contact secret; a refreshed one keeps it.
        if (place->key != key) {
            place->mine = {};
            place->theirs = {};
            place->sent = 0;
            place->seen = 0;
        }
        place->key = key;
        place->removed = false;
        place->order = ++next_order_;
        dirty_ = true;
        return save ? commit() : true;
    }
    bool add(const DirectTrustKey& key, bool save = true) {
        return add(key, [](const DirectTrustKey&) { return false; }, save);
    }
    // D-328: Remove from contacts. The entry stays, marked removed, while it
    // holds both halves of a contact secret; without them it goes. A key that
    // is not there succeeds without a write.
    bool retire(const DirectTrustKey& key) {
        if (!nonzero(key) || !writable()) return false;
        for (auto& e : entries_) {
            if (e.key != key) continue;
            if (e.mine == DirectTrustHalf{} || e.theirs == DirectTrustHalf{}) {
                e = {};
            } else {
                if (e.removed) continue;
                e.removed = true;
            }
            dirty_ = true;
        }
        return commit();
    }
    // Removing a key that is not there succeeds without a write.
    bool remove(const DirectTrustKey& key) {
        if (!nonzero(key) || !writable()) return false;
        for (auto& e : entries_) {
            if (e.key != key) continue;
            e = {};
            dirty_ = true;
        }
        return commit();
    }
    bool set_contacts_only(bool on) {
        if (!writable()) return false;
        if (healthy_ && ((flags_ & kContactsOnly) != 0) == on && !dirty_) return true;
        flags_ = on ? static_cast<std::uint8_t>(flags_ | kContactsOnly)
                    : static_cast<std::uint8_t>(flags_ & ~kContactsOnly);
        dirty_ = true;
        return commit();
    }
    // Writes pending changes. A failed write leaves the record unread, so the
    // next use reads it again (fail closed meanwhile).
    bool commit() {
        if (!dirty_) return healthy();
        encode(buffer_);
        dirty_ = false;
        if (!storage_.save(buffer_.data(), buffer_.size())) {
            loaded_ = false;
            healthy_ = false;
            entries_ = {};
            flags_ = 0;
            return false;
        }
        healthy_ = true;
        return true;
    }

private:
    using Bytes = std::array<std::uint8_t, kRecordBytes>;
    struct Entry {
        DirectTrustKey key{};
        DirectTrustHalf mine{}, theirs{};
        std::uint32_t sent{0}, seen{0};
        std::uint32_t order{0};
        bool removed{false};  // D-328
    };
    const Entry* find(const DirectTrustKey& key) const {
        if (!healthy() || !nonzero(key)) return nullptr;
        for (const auto& e : entries_)
            if (e.key == key) return &e;
        return nullptr;
    }
    bool set_half(const DirectTrustKey& key, const DirectTrustHalf& half, bool own) {
        if (!nonzero(key) || !writable()) return false;
        for (auto& e : entries_) {
            if (e.key != key) continue;
            auto& slot = own ? e.mine : e.theirs;
            if (slot == half) return true;
            slot = half;
            if (!own) e.seen = 0;  // a new secret: its counters start again
            dirty_ = true;
            return commit();
        }
        return false;
    }
    static constexpr std::array<std::uint8_t, 4> kMagic{'O', 'T', 'T', '3'};

    static bool nonzero(const DirectTrustKey& key) { return key != DirectTrustKey{}; }
    static void put_u32(std::uint8_t* out, std::uint32_t v) {
        for (unsigned i = 0; i < 4; ++i) out[i] = static_cast<std::uint8_t>(v >> (8 * i));
    }
    static std::uint32_t get_u32(const std::uint8_t* in) {
        std::uint32_t v = 0;
        for (unsigned i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(in[i]) << (8 * i);
        return v;
    }
    // A write starts from the record as read. An unreadable one starts empty
    // with contacts-only on (failing closed; the phone shows the switch and
    // the person can turn it off).
    bool writable() {
        if (!loaded_) (void)load();
        if (!loaded_) return false;
        if (!healthy_) {
            entries_ = {};
            flags_ = kContactsOnly;
            next_order_ = 0;
            healthy_ = true;
            dirty_ = true;
        }
        return true;
    }
    void renumber() {
        std::array<Entry*, kTrusted> live{};
        std::size_t n = 0;
        for (auto& e : entries_)
            if (nonzero(e.key)) live[n++] = &e;
        std::sort(live.begin(), live.begin() + n, [](const Entry* a, const Entry* b) { return a->order < b->order; });
        for (std::size_t i = 0; i < n; ++i) live[i]->order = static_cast<std::uint32_t>(i + 1);
        next_order_ = static_cast<std::uint32_t>(n);
    }
    void encode(Bytes& bytes) const {
        bytes = {};
        std::copy(kMagic.begin(), kMagic.end(), bytes.begin());
        bytes[4] = flags_;
        put_u32(bytes.data() + 8, next_order_);
        std::uint32_t removed = 0;
        for (std::size_t i = 0; i < kTrusted; ++i)
            if (entries_[i].removed) removed |= std::uint32_t{1} << i;
        put_u32(bytes.data() + 12, removed);
        for (std::size_t i = 0; i < kTrusted; ++i) {
            auto* out = bytes.data() + kHeaderBytes + i * kEntryBytes;
            std::copy(entries_[i].key.begin(), entries_[i].key.end(), out);
            std::copy(entries_[i].mine.begin(), entries_[i].mine.end(), out + 32);
            std::copy(entries_[i].theirs.begin(), entries_[i].theirs.end(), out + 48);
            put_u32(out + 64, entries_[i].sent);
            put_u32(out + 68, entries_[i].seen);
            put_u32(out + 72, entries_[i].order);
        }
    }
    static const std::uint8_t* entry_at(const Bytes& bytes, std::size_t i) {
        return bytes.data() + kHeaderBytes + i * kEntryBytes;
    }
    // Checked whole before anything is taken from it.
    static bool valid(const Bytes& bytes) {
        if (!std::equal(kMagic.begin(), kMagic.end(), bytes.begin())) return false;
        if ((bytes[4] & ~kContactsOnly) != 0 || bytes[5] || bytes[6] || bytes[7]) return false;
        const auto next = get_u32(bytes.data() + 8);
        const auto removed = get_u32(bytes.data() + 12);
        for (std::size_t i = 0; i < kTrusted; ++i) {
            const auto* in = entry_at(bytes, i);
            const bool used = std::any_of(in, in + 32, [](std::uint8_t v) { return v != 0; });
            const auto order = get_u32(in + 72);
            if (used != (order != 0) || order > next) return false;
            if (!used && std::any_of(in + 32, in + 72, [](std::uint8_t v) { return v != 0; })) return false;
            // D-328: only an entry with both halves is kept as removed.
            if ((removed >> i) & 1U) {
                if (!used || std::all_of(in + 32, in + 48, [](std::uint8_t v) { return v == 0; }) ||
                    std::all_of(in + 48, in + 64, [](std::uint8_t v) { return v == 0; })) return false;
            }
            for (std::size_t j = 0; used && j < i; ++j)
                if (std::equal(in, in + 32, entry_at(bytes, j))) return false;
        }
        return true;
    }
    void apply(const Bytes& bytes) {
        for (std::size_t i = 0; i < kTrusted; ++i) {
            const auto* in = entry_at(bytes, i);
            std::copy_n(in, 32, entries_[i].key.begin());
            std::copy_n(in + 32, 16, entries_[i].mine.begin());
            std::copy_n(in + 48, 16, entries_[i].theirs.begin());
            entries_[i].sent = get_u32(in + 64);
            entries_[i].seen = get_u32(in + 68);
            entries_[i].order = get_u32(in + 72);
            entries_[i].removed = ((get_u32(bytes.data() + 12) >> i) & 1U) != 0;
        }
        flags_ = bytes[4];
        next_order_ = get_u32(bytes.data() + 8);
    }

    DirectTrustStorage& storage_;
    Bytes buffer_{};  // the record as read or written (kept here, off the task stack)
    std::array<Entry, kTrusted> entries_{};
    std::uint8_t flags_{0};
    std::uint32_t next_order_{0};
    bool loaded_{false}, healthy_{false}, dirty_{false};
};

}  // namespace opentrail::companion
