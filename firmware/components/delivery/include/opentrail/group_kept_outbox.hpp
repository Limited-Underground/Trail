#pragma once

// Sent group texts kept in storage until every recipient confirmed them (D-377
// part 2). Before this a sent text lived in RAM only and was given up as
// failed when one round of retries went unanswered: a member out of range for
// a minute never got it, and a restart lost every text still in flight.
//
// The messenger keeps a text here before its first copy goes. Each recipient
// pair has a state (waiting, delivered, failed); the messenger sends a waiting
// text again when it hears that member. A text stays at most kLifetimeMs of
// board running time (time switched off does not count), then its waiting
// recipients become failed ("not delivered").
//
// This store only holds the slots; the messenger decides which slot a text
// takes and when it changes. Storage: namespace ot_group_out, keys o00 to o23,
// one record each, and o24 for how far each ended group's roster went (I-499,
// D-231: the end progress survives a restart). The caller serializes every call; nothing here is thread
// safe.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/group_frame.hpp"
#include "opentrail/persistent_storage_kv.hpp"

namespace opentrail::delivery {

enum class GroupKeptOutboxError : std::uint8_t {
    none,
    storage_failure,  // a write, commit or read-back failed; the outbox stops
    not_loaded,
    invalid,          // a slot index or entry out of range
};

class GroupKeptOutbox {
public:
    static constexpr std::size_t kSlots = 24;
    static constexpr std::size_t kPerGroup = 8;
    static constexpr std::size_t kRecipients = 5;   // groups of up to six
    static constexpr std::size_t kPeerPrefixBytes = 8;
    // The plaintext group frame as the pair channel sends it: the content
    // byte, the group frame header and at most kGroupBodyMaxBytes of text.
    static constexpr std::size_t kPlainBytes = 1 + kGroupFrameHeaderBytes + kGroupBodyMaxBytes;
    static constexpr std::uint32_t kLifetimeMs = 24U * 60U * 60U * 1000U;
    static constexpr std::size_t kRecipientBytes = 1 + kPeerPrefixBytes + 1;
    static constexpr std::size_t kRecordBytes =
        4 + 8 + 4 + 4 + 4 + 1 + 1 + 1 + kRecipients * kRecipientBytes + kPlainBytes + 4;
    static_assert(kPlainBytes == 95 && kRecordBytes == 176);
    static constexpr char kNamespace[] = "ot_group_out";

    enum class Delivery : std::uint8_t { waiting = 0, delivered = 1, failed = 2 };
    struct Recipient {
        std::uint8_t position{0};  // the messenger's pair position
        std::array<std::uint8_t, kPeerPrefixBytes> peer{};  // first bytes of its public key
        Delivery state{Delivery::waiting};
    };
    struct Entry {
        std::uint64_t group{0};
        std::uint32_t number{0};
        std::uint32_t order{0};   // grows with each text sent; the oldest is lowest
        std::uint32_t age_ms{0};  // board running time since it was kept, as last saved
        std::uint8_t no_pair{0};  // members without a pair when it was sent
        std::uint8_t size{0};     // bytes of plain
        std::uint8_t count{0};    // recipients used
        std::array<Recipient, kRecipients> recipients{};
        std::array<std::uint8_t, kPlainBytes> plain{};
    };

    explicit GroupKeptOutbox(persistence::PersistentKvBackend& backend) : backend_(backend) {}
    GroupKeptOutbox(const GroupKeptOutbox&) = delete;
    GroupKeptOutbox& operator=(const GroupKeptOutbox&) = delete;

    // Reads every slot. A record that fails its check is erased (counted in
    // dropped()); a slot that cannot be read or erased stops the outbox.
    [[nodiscard]] GroupKeptOutboxError load();
    [[nodiscard]] bool loaded() const { return loaded_ && !faulted_; }
    [[nodiscard]] bool used(std::size_t index) const { return index < kSlots && used_[index]; }
    [[nodiscard]] const Entry& entry(std::size_t index) const { return slots_[index < kSlots ? index : 0]; }
    // Stores the entry in that slot (replacing what it held) and reads it back.
    [[nodiscard]] GroupKeptOutboxError save(std::size_t index, const Entry& entry);
    [[nodiscard]] GroupKeptOutboxError erase(std::size_t index);
    [[nodiscard]] std::uint32_t dropped() const { return dropped_; }

    // I-499: the members (bit = position in that signed roster) whose boards
    // took the "group ended" roster of this version. 0 when none is recorded.
    static constexpr std::size_t kEndedGroups = 4;
    [[nodiscard]] std::uint8_t ended_reached(std::uint64_t group, std::uint32_t version) const;
    // Records one more member; nothing is written when it is already there.
    [[nodiscard]] GroupKeptOutboxError add_ended_reached(std::uint64_t group, std::uint32_t version,
                                                         std::size_t member);
    [[nodiscard]] GroupKeptOutboxError forget_ended(std::uint64_t group);

private:
    struct Ended {
        std::uint64_t group{0};  // 0: free
        std::uint32_t version{0};
        std::uint8_t reached{0};
    };
    using EndedGroups = std::array<Ended, kEndedGroups>;
    [[nodiscard]] GroupKeptOutboxError load_ended();
    [[nodiscard]] GroupKeptOutboxError save_ended(const EndedGroups& next);

    EndedGroups ended_{};
    persistence::PersistentKvBackend& backend_;
    std::array<Entry, kSlots> slots_{};
    std::array<bool, kSlots> used_{};
    std::uint32_t dropped_{0};
    bool loaded_{false};
    bool faulted_{false};
};

}  // namespace opentrail::delivery
