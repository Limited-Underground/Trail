#pragma once
// I-538: chats the person ended while either side still shares location.
//
// End chat then closes the chat for the person but keeps its encrypted link,
// which carries location only, until both sides have stopped (or Remove from
// contacts or Block). The chat catalog cannot say so: an older firmware
// refuses a whole catalog with a state it does not know. So the mark has a
// small record of its own, beside whether the other person was sharing when
// last heard (a restart must not cut off someone who still shares).
//
// One entry per chat slot, tied to the conversation scope: an entry left by a
// chat that is gone matches no other chat and does nothing. No position, no
// key and no name is in it. App task only.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::companion {

class DirectEndedChatsStorage {
public:
    enum class Load : std::uint8_t { present, absent, corrupt, failed };
    virtual ~DirectEndedChatsStorage() = default;
    virtual Load load(std::uint8_t* out, std::size_t size) = 0;
    // The earlier record stays until the new one is whole.
    virtual bool save(const std::uint8_t* bytes, std::size_t size) = 0;
};

class DirectEndedChats final {
public:
    using Scope = std::array<std::uint8_t, 32>;
    static constexpr std::size_t kChats = 8;
    static constexpr std::size_t kHeaderBytes = 8;   // "OTEC", version 1, three zero bytes
    static constexpr std::size_t kTagBytes = 8;      // the first bytes of the scope
    static constexpr std::size_t kEntryBytes = kTagBytes + 1 + 4;  // tag, flags, u32 order
    static constexpr std::size_t kRecordBytes = kHeaderBytes + kChats * kEntryBytes;
    static_assert(kRecordBytes == 112);

    explicit DirectEndedChats(DirectEndedChatsStorage& storage) : storage_(storage) {}
    DirectEndedChats(const DirectEndedChats&) = delete;
    DirectEndedChats& operator=(const DirectEndedChats&) = delete;

    // An unreadable or damaged record marks nothing: its chats read as open.
    // A storage failure is tried again before the next change, which then
    // never overwrites a record that was not read.
    bool load() {
        if (loaded_) return true;
        std::array<std::uint8_t, kRecordBytes> bytes{};
        const auto result = storage_.load(bytes.data(), bytes.size());
        if (result == DirectEndedChatsStorage::Load::failed) return false;
        if (result != DirectEndedChatsStorage::Load::present || !decode(bytes)) entries_ = {};
        loaded_ = true;
        return true;
    }

    [[nodiscard]] bool ended(std::size_t slot, const Scope& scope) const {
        const auto* entry = find(slot, scope);
        return entry != nullptr && (entry->flags & kEnded) != 0;
    }
    [[nodiscard]] bool peer_shares(std::size_t slot, const Scope& scope) const {
        const auto* entry = find(slot, scope);
        return entry != nullptr && (entry->flags & kPeerShares) != 0;
    }
    // Rises with each chat ended: the lowest is the oldest.
    [[nodiscard]] std::uint32_t order(std::size_t slot, const Scope& scope) const {
        const auto* entry = find(slot, scope);
        return entry != nullptr ? entry->order : 0;
    }

    // False when it could not be saved; the chat is then not ended.
    bool set_ended(std::size_t slot, const Scope& scope) {
        if (slot >= kChats || !load()) return false;
        const auto previous = entries_[slot];
        auto& entry = own(slot, scope);
        if ((entry.flags & kEnded) != 0) return true;
        std::uint32_t last = 0;
        for (const auto& other : entries_) last = std::max(last, other.order);
        entry.flags |= kEnded;
        entry.order = last + 1;
        if (save()) return true;
        entries_[slot] = previous;
        return false;
    }
    // These two hold at once; a failed save is made good by the next change.
    void clear_ended(std::size_t slot, const Scope& scope) { change(slot, scope, kEnded, false); }
    void set_peer_shares(std::size_t slot, const Scope& scope, bool shares) {
        change(slot, scope, kPeerShares, shares);
    }

private:
    static constexpr std::uint8_t kEnded = 1, kPeerShares = 2;
    struct Entry {
        std::array<std::uint8_t, kTagBytes> tag{};
        std::uint8_t flags{0};
        std::uint32_t order{0};
    };
    using Bytes = std::array<std::uint8_t, kRecordBytes>;

    [[nodiscard]] const Entry* find(std::size_t slot, const Scope& scope) const {
        if (slot >= kChats || entries_[slot].flags == 0 ||
            !std::equal(entries_[slot].tag.begin(), entries_[slot].tag.end(), scope.begin())) return nullptr;
        return &entries_[slot];
    }
    Entry& own(std::size_t slot, const Scope& scope) {
        auto& entry = entries_[slot];
        if (find(slot, scope) == nullptr) {
            entry = {};
            std::copy_n(scope.begin(), kTagBytes, entry.tag.begin());
        }
        return entry;
    }
    void change(std::size_t slot, const Scope& scope, std::uint8_t flag, bool on) {
        if (slot >= kChats || !load()) return;
        const auto* held = find(slot, scope);
        if (((held != nullptr ? held->flags : 0) & flag) == (on ? flag : 0)) {
            if (dirty_) (void)save();
            return;
        }
        auto& entry = own(slot, scope);
        entry.flags = static_cast<std::uint8_t>(on ? entry.flags | flag : entry.flags & ~flag);
        if ((entry.flags & kEnded) == 0) entry.order = 0;
        if (entry.flags == 0) entry = {};
        (void)save();
    }
    bool save() {
        Bytes bytes{'O', 'T', 'E', 'C', 1};
        auto* out = bytes.data() + kHeaderBytes;
        for (const auto& entry : entries_) {
            std::copy(entry.tag.begin(), entry.tag.end(), out);
            out[kTagBytes] = entry.flags;
            for (unsigned i = 0; i < 4; ++i)
                out[kTagBytes + 1 + i] = static_cast<std::uint8_t>(entry.order >> (8 * i));
            out += kEntryBytes;
        }
        dirty_ = !storage_.save(bytes.data(), bytes.size());
        return !dirty_;
    }
    bool decode(const Bytes& bytes) {
        constexpr std::array<std::uint8_t, kHeaderBytes> header{'O', 'T', 'E', 'C', 1};
        if (!std::equal(header.begin(), header.end(), bytes.begin())) return false;
        const auto* in = bytes.data() + kHeaderBytes;
        for (auto& entry : entries_) {
            std::copy_n(in, kTagBytes, entry.tag.begin());
            entry.flags = in[kTagBytes];
            entry.order = 0;
            for (unsigned i = 0; i < 4; ++i)
                entry.order |= static_cast<std::uint32_t>(in[kTagBytes + 1 + i]) << (8 * i);
            if ((entry.flags & ~(kEnded | kPeerShares)) != 0 ||
                ((entry.flags & kEnded) != 0) != (entry.order != 0) ||
                (entry.flags == 0 && entry.tag != std::array<std::uint8_t, kTagBytes>{})) return false;
            in += kEntryBytes;
        }
        return true;
    }

    DirectEndedChatsStorage& storage_;
    std::array<Entry, kChats> entries_{};
    bool loaded_{false}, dirty_{false};
};

}  // namespace opentrail::companion
