#pragma once

// The kept records of direct messages between a server's board and one member
// (SERVER_DIRECT_MESSAGES_V1.md, "On the board"), in the areas every build
// knows (server_direct_areas.hpp). Only builds with OPENTRAIL_SERVER_DIRECT
// use this class. It keeps and checks records; the rules about them are in
// ServerDirect (companion).
//
// Every write is read back. After a failed write the store stops: what flash
// holds is not known, so nothing may be confirmed or sent until a new load().
// A damaged text record is erased and counted. A damaged state record is
// reported and left in place, so that a restart sees it again; the next save
// replaces it. A record of a later layout counts as damaged.
//
// The caller serializes every call; nothing here is thread safe.

#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/persistent_storage_kv.hpp"
#include "opentrail/server_direct_areas.hpp"
#include "opentrail/server_direct_wire.hpp"

namespace opentrail::delivery {

// One membership's chat: the group, the other board and the QR join.
struct ServerDirectChat {
    std::uint64_t group{0};
    std::array<std::uint8_t, 32> peer{};
    std::array<std::uint8_t, 8> join{};  // the start of the join's transaction digest
    friend bool operator==(const ServerDirectChat& a, const ServerDirectChat& b) {
        return a.group == b.group && a.peer == b.peer && a.join == b.join;
    }
    friend bool operator!=(const ServerDirectChat& a, const ServerDirectChat& b) { return !(a == b); }
};

struct ServerDirectText {
    // collected: only the serial is left (inbox). delivered and failed: the
    // text itself is gone (outbox).
    enum class State : std::uint8_t { empty = 0, waiting = 1, collected = 2, delivered = 3, failed = 4 };
    // Why a sent text failed.
    enum class Reason : std::uint8_t { none = 0, expired, off, removed, ended, cancelled, restarted };
    State state{State::empty};
    Reason reason{Reason::none};
    std::uint32_t serial{0};  // inbox: what the reader asks with; outbox: the order of sending
    ServerDirectChat chat{};
    std::uint32_t tag{0};
    std::uint32_t number{0};
    std::uint32_t age_ms{0};       // outbox: running time since it was written
    std::uint8_t skipped{0};       // inbox: numbers before it that did not arrive
    bool reported{false};          // outbox: the server or the phone has its result
    std::uint8_t size{0};
    std::array<std::uint8_t, server_direct::kTextBytes> text{};
};

struct ServerDirectState {
    ServerDirectChat chat{};
    std::uint32_t tag{0};
    std::uint32_t next_out{1};  // the next number this board sends under the tag
    std::uint32_t last_in{0};   // the last number taken under the tag
    std::array<std::uint8_t, 8> last_digest{};
    // Only received texts from this serial on count when a start looks for the
    // last number: older ones belong to a record that was started anew.
    std::uint32_t from_serial{0};
    bool administrator{false};
    // Administrator: what the member confirmed. Member: what it was told.
    bool notice_known{false}, notice_server{false}, notice_on{false}, notice_no_room{false};
    bool maybe_on{false};  // administrator: an "on" may have reached the member
    // Administrator: the member's word. Member: the word the administrator confirmed.
    server_direct::AnswerState answer{server_direct::AnswerState::unknown};
    bool ever_answered{false};  // administrator: under any tag of this membership
    bool used{false};           // administrator: a text was confirmed or taken under the tag
    bool turned_off{false};     // member: by the person
    bool new_record{false};     // member: made anew for this tag, no text taken, not told yet
    bool misfit{false};         // member: a text did not fit this tag, so none is taken under it any more
};

// What holds for the whole board.
struct ServerDirectBoard {
    bool server_on{false};  // administrator: the last word of a server on a protected link
    bool app_can{false};    // member: the last connected app shows private texts
};

class ServerDirectStore {
public:
    static constexpr std::size_t kTexts = 16;
    static constexpr std::size_t kStates = 20;
    static_assert(kTexts == kServerDirectInbox.records && kTexts == kServerDirectOutbox.records &&
                  kStates + 1 == kServerDirectState.records);
    enum class Slot : std::uint8_t { empty, kept, damaged };
    enum class Result : std::uint8_t { ok, full, invalid, storage_failure };
    using Backend = persistence::PersistentKvBackend;

    ServerDirectStore(Backend& inbox, Backend& outbox, Backend& state)
        : inbox_backend_(inbox), outbox_backend_(outbox), state_backend_(state) {}
    ServerDirectStore(const ServerDirectStore&) = delete;
    ServerDirectStore& operator=(const ServerDirectStore&) = delete;

    [[nodiscard]] bool load();
    [[nodiscard]] bool ready() const { return loaded_ && !faulted_; }

    [[nodiscard]] const ServerDirectBoard& board() const { return board_; }
    [[nodiscard]] Result save_board(const ServerDirectBoard& board);

    [[nodiscard]] Slot state_slot(std::size_t index) const { return index < kStates ? slots_[index] : Slot::empty; }
    [[nodiscard]] const ServerDirectState& state(std::size_t index) const { return states_[index]; }
    [[nodiscard]] Result save_state(std::size_t index, const ServerDirectState& state);
    [[nodiscard]] Result erase_state(std::size_t index);

    // Received. keep() gives the text its serial, which only grows, across
    // restarts too.
    [[nodiscard]] const ServerDirectText& received(std::size_t index) const { return inbox_[index]; }
    [[nodiscard]] bool room() const;
    [[nodiscard]] std::size_t waiting_from(const ServerDirectChat& chat) const;
    [[nodiscard]] Result keep(ServerDirectText& text);
    // The waiting text with the lowest serial above `after`. A serial this
    // board has not given out (an older build erased the highest one with its
    // group) counts as 0, so no text is passed over or lost.
    [[nodiscard]] const ServerDirectText* next(std::uint32_t after) const;
    // The reader holds every text up to `after`.
    [[nodiscard]] Result collect(std::uint32_t after) { return drop(1, after); }
    // The reader holds that one text; the others stay, older ones too.
    [[nodiscard]] Result collect_one(std::uint32_t serial) { return drop(serial, serial); }

    [[nodiscard]] std::uint32_t next_serial() const { return next_serial_; }

    // Sent.
    [[nodiscard]] const ServerDirectText& sent(std::size_t index) const { return outbox_[index]; }
    [[nodiscard]] std::uint32_t next_order() const { return next_order_; }
    // Saves at that index; a finished text is stored without its bytes.
    [[nodiscard]] Result save_sent(std::size_t index, const ServerDirectText& text);

    // Everything of that group goes, from flash first.
    [[nodiscard]] bool forget_group(std::uint64_t group);
    [[nodiscard]] std::uint32_t dropped() const { return dropped_; }

private:
    [[nodiscard]] Result write(Backend& backend, const ServerDirectArea& area, std::size_t index,
                               const std::uint8_t* record);
    [[nodiscard]] Result drop(std::uint32_t from, std::uint32_t to);
    [[nodiscard]] Result erase(Backend& backend, const ServerDirectArea& area, std::size_t index);
    [[nodiscard]] Result write_text(bool in, std::size_t index, const ServerDirectText& text);
    [[nodiscard]] bool load_texts(bool in);
    [[nodiscard]] std::uint32_t highest_serial() const;

    Backend& inbox_backend_;
    Backend& outbox_backend_;
    Backend& state_backend_;
    std::array<ServerDirectText, kTexts> inbox_{};
    std::array<ServerDirectText, kTexts> outbox_{};
    std::array<ServerDirectState, kStates> states_{};
    std::array<Slot, kStates> slots_{};
    ServerDirectBoard board_{};
    std::uint32_t next_serial_{1}, next_order_{1};
    std::uint32_t dropped_{0};
    bool loaded_{false}, faulted_{false};
};

}  // namespace opentrail::delivery
