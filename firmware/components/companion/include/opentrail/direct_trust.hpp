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
// Record "OTT1" in its own small store (default NVS on the board, erased by a
// factory reset): magic 4, flags 1 (bit 0 contacts-only), 3 zero, the next
// order number u32, 4 zero, then kTrusted entries of identity key 32 and
// order u32 (an all-zero entry is empty). When the list is full, the oldest
// entry whose device has no chat on this board goes.
//
// A record that cannot be read fails closed: nothing is trusted and
// contacts-only reads as on; a write then starts a fresh record that keeps
// contacts-only on. A failed read is tried again on the next use. App task
// only.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::companion {

using DirectTrustKey = std::array<std::uint8_t, 32>;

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
    static constexpr std::size_t kHeaderBytes = 16;
    static constexpr std::size_t kEntryBytes = 36;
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
        return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
    }
    // Fails closed while the record cannot be read.
    [[nodiscard]] bool contacts_only() const { return !healthy() || (flags_ & kContactsOnly) != 0; }
    [[nodiscard]] std::size_t size() const {
        return static_cast<std::size_t>(
            std::count_if(entries_.begin(), entries_.end(), [](const Entry& e) { return nonzero(e.key); }));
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
        if (place == nullptr) {
            for (auto& e : entries_)
                if (!nonzero(e.key)) { place = &e; break; }
        }
        if (place == nullptr) {
            for (auto& e : entries_) {
                if (in_use(e.key)) continue;
                if (place == nullptr || e.order < place->order) place = &e;
            }
        }
        if (place == nullptr) return false;
        if (next_order_ == UINT32_MAX) renumber();
        place->key = key;
        place->order = ++next_order_;
        dirty_ = true;
        return save ? commit() : true;
    }
    bool add(const DirectTrustKey& key, bool save = true) {
        return add(key, [](const DirectTrustKey&) { return false; }, save);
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
        std::uint32_t order{0};
    };
    static constexpr std::array<std::uint8_t, 4> kMagic{'O', 'T', 'T', '1'};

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
        for (std::size_t i = 0; i < kTrusted; ++i) {
            auto* out = bytes.data() + kHeaderBytes + i * kEntryBytes;
            std::copy(entries_[i].key.begin(), entries_[i].key.end(), out);
            put_u32(out + 32, entries_[i].order);
        }
    }
    static const std::uint8_t* entry_at(const Bytes& bytes, std::size_t i) {
        return bytes.data() + kHeaderBytes + i * kEntryBytes;
    }
    // Checked whole before anything is taken from it.
    static bool valid(const Bytes& bytes) {
        if (!std::equal(kMagic.begin(), kMagic.end(), bytes.begin())) return false;
        if ((bytes[4] & ~kContactsOnly) != 0 || bytes[5] || bytes[6] || bytes[7] ||
            bytes[12] || bytes[13] || bytes[14] || bytes[15]) return false;
        const auto next = get_u32(bytes.data() + 8);
        for (std::size_t i = 0; i < kTrusted; ++i) {
            const auto* in = entry_at(bytes, i);
            const bool used = std::any_of(in, in + 32, [](std::uint8_t v) { return v != 0; });
            const auto order = get_u32(in + 32);
            if (used != (order != 0) || order > next) return false;
            for (std::size_t j = 0; used && j < i; ++j)
                if (std::equal(in, in + 32, entry_at(bytes, j))) return false;
        }
        return true;
    }
    void apply(const Bytes& bytes) {
        for (std::size_t i = 0; i < kTrusted; ++i) {
            const auto* in = entry_at(bytes, i);
            std::copy_n(in, 32, entries_[i].key.begin());
            entries_[i].order = get_u32(in + 32);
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
