#pragma once

// Direct messages between a server's board and one member: the rules
// (docs/security/SERVER_DIRECT_MESSAGES_V1.md). GroupMemberMessenger owns the
// pairs, links and radio turns and asks this class what to send and whether to
// take a frame. The class never sees keys. Only builds with
// OPENTRAIL_SERVER_DIRECT have it.
//
// Everything that may be confirmed or sent is in flash first. After a failed
// write nothing goes in or out until the records are read again.
//
// The caller serializes every call; nothing here is thread safe.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "opentrail/server_direct_store.hpp"

namespace opentrail::companion {

class ServerDirect final {
public:
    using Store = delivery::ServerDirectStore;
    using Chat = delivery::ServerDirectChat;
    using Text = delivery::ServerDirectText;
    using Reason = delivery::ServerDirectText::Reason;
    using AnswerState = delivery::server_direct::AnswerState;
    static constexpr std::size_t kPlaces = Store::kStates;  // one per QR pair position
    static constexpr std::size_t kPerMember = 4;            // waiting, each direction
    static constexpr std::uint32_t kLifetimeMs = 86400000;
    static constexpr std::uint64_t kAgeSaveMs = 14400000;  // a waiting text's age goes to flash
    // Waits after an unanswered round, then kLaterMs, or kSilentMs to a member
    // not heard for kSilentAfterMs, or kNeverMs to a board that never answered.
    static constexpr std::array<std::uint32_t, 3> kFirstWaitsMs{60000, 120000, 300000};
    static constexpr std::uint64_t kLaterMs = 600000;
    static constexpr std::uint64_t kSilentMs = 1800000;
    static constexpr std::uint64_t kSilentAfterMs = 600000;
    static constexpr std::uint64_t kNeverMs = 86400000;
    // Hearing the other board brings the next try forward at most this often.
    static constexpr std::uint64_t kForwardMs = 600000;
    // Notice rounds and repeated rounds: one at a time on the board, this apart.
    static constexpr std::uint64_t kRoundGapMs = 30000;
    static constexpr std::uint64_t kExtraSeenMs = 60000;  // a place in that queue without asking again
    // The present notice goes again after this; one that a member's frame asked
    // for, not sooner than kAskedAgainMs after the last confirmed one.
    static constexpr std::uint64_t kNoticeAgainMs = 86400000;
    static constexpr std::uint64_t kAskedAgainMs = 60000;
    static constexpr std::uint64_t kNoRoomMs = 1800000;
    static constexpr std::uint8_t kMissesUntilUnknown = 3;
    static constexpr std::uint64_t kCheckAgainMs = 600000;
    static constexpr std::uint64_t kLoadRetryMs = 15000;

    // How the pair at a position stands in the roster this board holds now.
    // unknown: no roster, or not readable: nothing goes in or out.
    enum class Standing : std::uint8_t { unknown, present, removed, ended };
    struct Place {
        bool used{false};
        bool administrator{false};  // this board administers the group
        Standing standing{Standing::unknown};
        Chat chat{};
        std::uint64_t heard_at{0};  // last frame or ACK from it on this boot, 0 none
    };
    using Places = std::array<Place, kPlaces>;
    using Random = bool (*)(void* context, std::uint8_t* out, std::size_t size);

    // gateway: this board may act as a server's board where it administers.
    ServerDirect(Store::Backend& inbox, Store::Backend& outbox, Store::Backend& state, bool gateway, Random random,
                 void* random_context)
        : store_(inbox, outbox, state), gateway_(gateway), random_(random), random_context_(random_context) {}
    ServerDirect(const ServerDirect&) = delete;
    ServerDirect& operator=(const ServerDirect&) = delete;

    // ---- From the messenger ----

    // The pairs and the roster as they are now (complete and readable).
    void sync(const Places& places, std::uint64_t now_ms);
    // A frame of kinds 11 to 13 from the pair at `index`; true to confirm it.
    [[nodiscard]] bool admit(std::size_t index, const Place& place, const std::uint8_t* plain, std::size_t size,
                             std::uint64_t now_ms);
    struct Out {
        std::uint8_t kind{0};
        // A notice, or one more try: such rounds go one at a time and give way
        // to group texts and rosters that are due.
        bool extra{false};
        std::size_t size{0};
        std::array<std::uint8_t, delivery::server_direct::kMostPlaintext> plain{};
    };
    // What goes to the pair at `index` now, if anything. started() once the
    // link took it, then finished() once.
    [[nodiscard]] std::optional<Out> next(std::size_t index, const Place& place, std::uint64_t now_ms);
    void started(std::size_t index);
    void finished(std::size_t index, std::uint64_t heard_at, bool confirmed, std::uint64_t now_ms);
    // The group is cleared: its records go. False when that failed.
    [[nodiscard]] bool forget(std::uint64_t group);

    // ---- From the server or the phone ----

    // Gateway: a server on a protected link takes direct messages, or not.
    [[nodiscard]] bool set_server(bool on);
    // Member: the connected app shows private texts, or not.
    [[nodiscard]] bool set_app(bool can);

    enum class Status : std::uint8_t { ok, unavailable, uncertain, missing, refused, full, busy };
    struct Sent {
        Status status{Status::unavailable};
        std::uint32_t tag{0}, number{0};
    };
    // `tag` 0 takes the present chat; another one must be the present one.
    [[nodiscard]] Sent send(const Chat& chat, std::uint32_t tag, const std::uint8_t* text, std::size_t size,
                            std::uint64_t now_ms);
    // A sent text's record, while it is kept.
    [[nodiscard]] const Text* sent(const Chat& chat, std::uint32_t tag, std::uint32_t number) const;
    // The server or the phone has a finished text's result.
    [[nodiscard]] bool reported(const Chat& chat, std::uint32_t tag, std::uint32_t number);
    [[nodiscard]] Status cancel(const Chat& chat, std::uint32_t tag, std::uint32_t number);
    // A member's board: the text of that group and tag, also after the chat
    // ended and its pair is gone.
    [[nodiscard]] const Text* sent_in(std::uint64_t group, std::uint32_t tag, std::uint32_t number) const;
    // Gateway: the text to that member, also after it left the group.
    [[nodiscard]] const Text* sent_to(std::uint64_t group, const std::array<std::uint8_t, 32>& member,
                                      std::uint32_t tag, std::uint32_t number) const;
    // Member: the person turns private texts from this server off, or on. The
    // server's board is told; waiting texts end.
    [[nodiscard]] Status turn(const Chat& chat, bool off);
    // Gateway: ask that member's board again.
    [[nodiscard]] Status check(const Chat& chat, std::uint64_t now_ms);

    struct Info {
        std::uint32_t tag{0};
        bool server{false};  // member: told that a server runs this group
        bool on{false};      // gateway: a server is on; member: told so
        AnswerState answer{AnswerState::unknown};  // gateway: the member's word
        bool off{false};       // member: turned off by the person
        bool can_send{false};  // send() would take a text, if there is room
        std::uint32_t last_sent{0};
        std::uint8_t waiting{0};
    };
    // Nothing while there is no chat with that board.
    [[nodiscard]] std::optional<Info> info(const Chat& chat) const;
    [[nodiscard]] const Text* next_received(std::uint32_t after) const { return store_.next(after); }
    [[nodiscard]] bool collect(std::uint32_t after) { return store_.collect(after) == Store::Result::ok; }
    // The reader has exactly this received text: it leaves the board. True also
    // when it is not here any more.
    [[nodiscard]] bool taken(const Chat& chat, std::uint32_t serial, std::uint32_t tag, std::uint32_t number);
    [[nodiscard]] bool holds_received(std::uint64_t group) const;

    [[nodiscard]] bool ready() const { return store_.ready(); }
    [[nodiscard]] const Store& store() const { return store_; }
    // sent: rounds of a private text; words: rounds of a notice or an answer.
    struct Counters {
        std::uint32_t sent{0}, words{0}, delivered{0}, failed{0}, received{0}, repeated{0}, refused{0}, new_tags{0},
            misfits{0}, storage_errors{0};
    };
    [[nodiscard]] const Counters& counters() const { return counters_; }

private:
    using State = delivery::ServerDirectState;
    using Notice = delivery::server_direct::Notice;
    using Answer = delivery::server_direct::Answer;
    struct Flight {
        std::uint8_t kind{0};  // 0: none
        std::uint32_t tag{0}, number{0}, word{0};
        Chat chat{};
        Notice notice{};
        Answer answer{};
    };
    // Memory only, per position.
    struct Work {
        Chat chat{};
        Flight flight{};
        bool held{false};  // the last round went unanswered
        bool silent{false};  // the member was not heard around that round
        std::uint8_t tries{0};
        std::uint8_t ignored{0};  // rounds it heard from us, probably, without a word
        // Waiting for its turn on the one extra round: since when, and when it
        // last asked. 0: not waiting.
        std::uint64_t extra_since{0}, extra_seen{0};
        std::uint64_t next_at{0}, failed_at{0}, forwarded_at{0};
        // Notice or answer due although its value is confirmed; `word` counts
        // the reasons, so that a confirmation settles only what it answered.
        bool word_due{false};
        std::uint32_t word{0};
        std::uint64_t word_at{0};  // last confirmed
        bool refused_room{false};  // a text was refused for want of room
        std::uint64_t room_try_at{0};
        std::uint8_t misses{0};
        std::uint64_t missed_at{0};
        std::uint64_t checked_at{0};
    };

    [[nodiscard]] bool load(std::uint64_t now_ms);
    [[nodiscard]] bool kept(std::size_t index, const Chat& chat) const;
    [[nodiscard]] bool save(std::size_t index, const State& state);
    void fail(std::size_t sent_index, Reason reason);
    void settle(const Places& places);
    void settle_chat(std::size_t index);
    void expire(std::uint64_t now_ms);
    void ask(std::size_t index);
    [[nodiscard]] bool new_chat(std::size_t index, const Chat& chat, bool maybe_on);
    void raise_numbers(State& state) const;
    [[nodiscard]] bool used(const State& state) const;
    [[nodiscard]] bool has_room(const Chat& chat) const;
    [[nodiscard]] Notice wanted_notice(std::size_t index) const;
    [[nodiscard]] AnswerState wanted_answer(std::size_t index) const;
    [[nodiscard]] bool notice_due(std::size_t index, std::uint64_t now_ms) const;
    [[nodiscard]] bool answer_due(std::size_t index, std::uint64_t now_ms) const;
    [[nodiscard]] std::size_t text_due(std::size_t index, std::uint64_t now_ms);
    [[nodiscard]] bool asked_now(const Work& work, std::uint64_t now_ms) const;
    [[nodiscard]] bool never_answered(std::size_t index) const;
    [[nodiscard]] bool extra_turn(std::size_t index, std::uint64_t now_ms);
    [[nodiscard]] bool take_notice(std::size_t index, const Place& place, const Notice& notice);
    [[nodiscard]] bool take_answer(std::size_t index, const Place& place, const Answer& answer);
    [[nodiscard]] bool take_text(std::size_t index, const Place& place, const delivery::server_direct::Text& text);
    void end_round(std::size_t index, bool confirmed, std::uint8_t kind, std::uint64_t now_ms);
    [[nodiscard]] std::size_t find_sent(const Chat& chat, std::uint32_t tag, std::uint32_t number) const;
    [[nodiscard]] std::size_t find_state(const Chat& chat) const;
    [[nodiscard]] bool open(const State& state) const;
    [[nodiscard]] std::size_t waiting_to(const Chat& chat) const;
    [[nodiscard]] std::uint32_t age(std::size_t sent_index, std::uint64_t now_ms) const;

    Store store_;
    const bool gateway_;
    const Random random_;
    void* const random_context_;
    std::array<Work, kPlaces> work_{};
    Flight pending_{};  // from next() to started()
    bool pending_extra_{false};
    std::array<std::uint64_t, Store::kTexts> age_from_{};
    std::array<bool, kPlaces> present_{};  // at the last sync
    std::optional<std::size_t> round_;     // the position whose extra round runs
    std::uint64_t round_free_at_{0};
    std::uint64_t load_at_{0};
    std::uint64_t now_ms_{0};
    Counters counters_{};
};

}  // namespace opentrail::companion
