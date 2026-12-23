#pragma once

// Received group texts kept in storage until the owner's phone collects them
// (D-377 part 1, I-465). Before this the board kept them in RAM only: a text it
// had acknowledged to its sender was lost if the board restarted before the
// phone read it, and the sender, holding the ACK, never sent it again.
//
// The messenger keeps a text here before the Packet-v1 ACK goes (from the
// admission gate), so an ACK always means "stored on this board". When every
// slot holds a text the phone has not collected, a new text is refused (no
// ACK) and its sender tries again later.
//
// Each kept text has a serial that only grows, across restarts too. The phone
// reads the oldest text after its last serial; reading with `after` tells the
// board the phone holds every text up to `after`, and those are erased. The
// highest serial ever handed out survives in a "collected" marker when every
// text has gone, so serials never repeat.
//
// Storage: namespace ot_group_in, keys i00 to i15, one 140-byte record each.
// The caller serializes every call; nothing here is thread safe.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/group_frame.hpp"
#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::delivery {

enum class GroupKeptInboxError : std::uint8_t {
    none,
    full,             // every slot holds a text the phone has not collected
    storage_failure,  // a write, commit or read-back failed; the inbox stops
    not_loaded,
};

class GroupKeptInbox {
public:
    static constexpr std::size_t kSlots = 16;
    static constexpr std::size_t kSenderBytes = 32;
    static constexpr std::size_t kRecordBytes = 4 + 1 + 4 + 8 + kSenderBytes + 4 + 3 + kGroupBodyMaxBytes + 4;
    static_assert(kRecordBytes == 140);
    static constexpr char kNamespace[] = "ot_group_in";

    struct Entry {
        std::uint32_t serial{0};
        std::uint64_t group{0};
        std::array<std::uint8_t, kSenderBytes> sender{};
        std::uint32_t number{0};
        bool conflict{false};
        std::uint8_t missing_before{0};
        std::uint8_t size{0};
        std::array<std::uint8_t, kGroupBodyMaxBytes> text{};
    };

    explicit GroupKeptInbox(persistence::PersistentKvBackend& backend) : backend_(backend) {}
    GroupKeptInbox(const GroupKeptInbox&) = delete;
    GroupKeptInbox& operator=(const GroupKeptInbox&) = delete;

    // Reads every slot. A record that fails its check is erased (counted in
    // dropped()); a slot that cannot be read or erased stops the inbox.
    [[nodiscard]] GroupKeptInboxError load();
    [[nodiscard]] bool loaded() const { return loaded_ && !faulted_; }
    [[nodiscard]] bool has_room() const;
    // Stores the text (assigning its serial) and reads it back.
    [[nodiscard]] GroupKeptInboxError keep(Entry& entry);
    // The kept text with the lowest serial above `after`.
    [[nodiscard]] bool next(std::uint32_t after, Entry& out) const;
    // The phone holds every text up to `after`: those go.
    [[nodiscard]] GroupKeptInboxError collect(std::uint32_t after);
    // I-160: Clear drops every kept text of that group.
    [[nodiscard]] GroupKeptInboxError forget_group(std::uint64_t group);
    [[nodiscard]] std::size_t kept() const;
    [[nodiscard]] std::uint32_t dropped() const { return dropped_; }

private:
    enum class State : std::uint8_t { empty = 0, kept = 1, collected = 2 };
    struct Slot {
        State state{State::empty};
        Entry entry{};
    };
    [[nodiscard]] GroupKeptInboxError write(std::size_t index, State state, const Entry& entry);
    [[nodiscard]] GroupKeptInboxError erase(std::size_t index);
    [[nodiscard]] std::uint32_t highest_serial() const;

    persistence::PersistentKvBackend& backend_;
    std::array<Slot, kSlots> slots_{};
    std::uint32_t next_serial_{1};
    std::uint32_t dropped_{0};
    bool loaded_{false};
    bool faulted_{false};
};

}  // namespace opentrail::delivery
