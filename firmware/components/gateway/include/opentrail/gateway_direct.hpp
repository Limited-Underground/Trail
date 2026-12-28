#pragma once

// Gateway build: private texts between the server and one member
// (docs/firmware/GATEWAY_LINK_COMMANDS.md, "Direct messages"), between the link
// and the board's ServerDirect. Only builds with OPENTRAIL_SERVER_DIRECT have it.
//
// Nothing is only here: a member's text stays in the board's records until the
// server's ack, and a finished text's result until its event was answered. So
// this can be lost at any moment; it is made again from the records.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "opentrail/gateway_commands.hpp"
#include "opentrail/group_member_messenger.hpp"

namespace opentrail::gateway {

// What waits for the server's answer. The link task sends from it and brings the
// answers, the app task fills it and acts on them; the caller locks. About
// 16 KB: kept in PSRAM on the board.
class DirectOutbox {
public:
    // A text for every place the board has: a member whose text the server does
    // not answer holds up nobody else.
    static constexpr std::size_t kTexts = companion::ServerDirect::Store::kTexts;
    static constexpr std::size_t kEvents = 8;
    enum class Kind : std::uint8_t { text, delivery, changed };
    enum class Answer : std::uint8_t { none, ack, error };
    struct Entry {
        bool used{false};
        Kind kind{Kind::text};
        Answer answer{Answer::none};
        companion::ServerDirect::Chat chat{};
        std::uint32_t serial{0}, tag{0}, number{0};  // of the text (not: changed)
        std::array<char, kIdBytes> id{};
        std::uint8_t id_size{0};
        std::array<char, kMessageBytes> json{};
        std::uint16_t size{0};
        std::uint32_t order{0};
        bool sent{false};
        std::uint64_t sent_at{0};
        [[nodiscard]] std::string_view id_view() const { return {id.data(), id_size}; }
    };
    // Link side. The oldest entry without an answer that was not sent on this
    // link, or Outbox::kResendMs ago or more.
    [[nodiscard]] Entry* due(std::uint64_t now_ms);
    void mark_sent(Entry& entry, std::uint64_t now_ms);
    // False for an id not waiting. An ack counts over an error.
    bool answered(std::string_view id, bool error);
    void link_lost();
    // App side.
    [[nodiscard]] std::array<Entry, kTexts + kEvents>& entries() { return entries_; }
    [[nodiscard]] Entry* room(Kind kind);
    void keep(Entry& place, const Entry& entry);
    void drop_unanswered();

private:
    std::array<Entry, kTexts + kEvents> entries_{};
    std::uint32_t next_order_{1};
};

// App task only.
class DirectService final : public DirectPort {
public:
    class Names {
    public:
        virtual ~Names() = default;
        // The member's name to show; 0: its roster is still to be read, wait.
        [[nodiscard]] virtual std::size_t shown(std::uint64_t group, const MemberKey& member, std::uint64_t now_ms,
                                                std::array<char, kNameBytes>& out) = 0;
    };
    // After an error the text goes again then, or on the next link.
    static constexpr std::uint64_t kRefusedMs = 600000;
    static constexpr std::uint64_t kLookMs = 1000;  // for a changed DirectState

    // `boot` starts the ids of this start's events.
    DirectService(Names& names, std::uint32_t boot) : names_(names), boot_(boot) {}
    // Each pass, before a command. Null while the board cannot start it.
    void at(companion::GroupMemberMessenger* messenger, std::uint64_t now_ms) {
        messenger_ = messenger;
        now_ms_ = now_ms;
    }
    // A server connected. `direct`: over a protected link, and it takes direct
    // messages. A closed link changes nothing until then.
    void welcomed(bool direct);
    // Acts on the server's answers, then offers what waits.
    void service(DirectOutbox& outbox);
    [[nodiscard]] std::optional<DirectState> state_of(std::uint64_t group, const MemberKey& member);
    // MemberLinks::may_forget, for the server and for the gateway's own phone.
    [[nodiscard]] Code may_forget(std::uint64_t group);

    [[nodiscard]] bool available() const override { return on_; }
    [[nodiscard]] Code send(std::uint64_t group, const MemberKey& member, std::uint32_t chat, std::string_view text,
                            std::uint32_t& number) override;
    [[nodiscard]] Code delivery(std::uint64_t group, const MemberKey& member, std::uint32_t chat, std::uint32_t number,
                                DirectDelivery& out) override;
    [[nodiscard]] Code cancel(std::uint64_t group, const MemberKey& member, std::uint32_t chat, std::uint32_t number,
                              DirectDelivery& out) override;
    [[nodiscard]] Code status(std::uint64_t group, const MemberKey& member, DirectStatus& out) override;
    [[nodiscard]] Code check(std::uint64_t group, const MemberKey& member, DirectState& out) override;

private:
    using Direct = companion::ServerDirect;
    using Chat = Direct::Chat;
    // Null while the board's records cannot be used, or do not yet say what the
    // last server said.
    [[nodiscard]] Direct* open();
    [[nodiscard]] bool settle(Direct& direct, DirectOutbox& outbox);
    void offer_texts(Direct& direct, DirectOutbox& outbox);
    void offer_deliveries(Direct& direct, DirectOutbox& outbox);
    void offer_changes(Direct& direct, DirectOutbox& outbox);
    [[nodiscard]] std::size_t event_id(std::array<char, kIdBytes>& out);

    Names& names_;
    const std::uint32_t boot_;
    companion::GroupMemberMessenger* messenger_{nullptr};
    std::uint64_t now_ms_{0};
    bool on_{false};
    bool unsaved_{false};  // on_ is not in the board's record yet
    struct Refused {
        Chat chat{};
        std::uint64_t until{0};  // 0: free
    };
    std::array<Refused, DirectOutbox::kTexts> refused_{};
    // The state the server knows, per member.
    struct Told {
        bool used{false};
        std::uint64_t group{0};
        MemberKey member{};
        DirectState state{DirectState::unknown};
    };
    std::array<Told, Direct::kPlaces> told_{};
    std::uint64_t looked_at_{0};
    std::uint32_t events_{0};
};

}  // namespace opentrail::gateway
