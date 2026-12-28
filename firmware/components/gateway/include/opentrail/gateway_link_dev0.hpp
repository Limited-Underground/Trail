#pragma once

// Gateway build (D-374), development link dev-0 (D-385): the plain JSON
// messages a gateway board sends to Trail-Server over a LAN WebSocket, the
// server answers it reads, the WebSocket framing, and the outbox of messages
// waiting for the server's ack. Contract: Trail-Server
// docs/contracts/gateway-link-dev.md. No group key, radio frame or storage
// ever goes over this link, only decoded group texts and member positions this
// board already shows its phone. gateway_secure_link.hpp protects it (D-465).
//
// Everything here is host-testable: no sockets, no clock, no allocation.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace opentrail::gateway {

inline constexpr std::size_t kMessageBytes = 512;  // our largest JSON object
inline constexpr std::size_t kIdBytes = 48;        // our message ids (text_id, "p-<boot>-<n>")
inline constexpr std::size_t kServerIdBytes = 64;  // the contract's longest id
inline constexpr std::size_t kNameBytes = 32;
inline constexpr std::size_t kTextBytes = 90;
using MemberKey = std::array<std::uint8_t, 32>;

// JSON encoders. Each returns the bytes written (no terminator), or 0 when a
// field is outside the contract or the object does not fit in `capacity`.
// With `boot` (8 hex characters, new each start) it also says the board speaks
// dev-1 (gateway_commands.hpp); a dev-0 server ignores both fields. With
// `position_groups` it says that its positions name their group (D-414). With
// `direct_messages` it offers private texts with single members on this link.
// `key` is the gateway's own key, 64 lowercase hex characters, only ever given
// inside TLS (LinkGuard::key_for_hello); empty: none.
[[nodiscard]] std::size_t encode_hello(char* out, std::size_t capacity, std::string_view gateway,
                                       std::string_view firmware, std::string_view boot = {},
                                       bool position_groups = false, bool direct_messages = false,
                                       std::string_view key = {});
[[nodiscard]] std::size_t encode_ping(char* out, std::size_t capacity);
// The contract: `ping` whenever nothing else was sent for 30 s. The server
// closes a link silent for 90 s; WebSocket-level pings and pongs do not count.
inline constexpr std::uint64_t kPingAfterMs = 30000;
[[nodiscard]] constexpr bool ping_due(std::uint64_t last_sent_ms, std::uint64_t now_ms) {
    return now_ms >= last_sent_ms && now_ms - last_sent_ms >= kPingAfterMs;
}
// Coordinates in 1e-4 degrees, as the board holds them. A position counts only
// for the group it was shared in (D-414). Both objects below still need their
// age: Outbox::write adds it at each send.
[[nodiscard]] std::size_t encode_position(char* out, std::size_t capacity, std::string_view id,
                                          const MemberKey& member, std::string_view name, std::int32_t latitude_e4,
                                          std::int32_t longitude_e4, std::uint64_t group);
// The member said it stopped sharing in this group.
[[nodiscard]] std::size_t encode_position_gone(char* out, std::size_t capacity, std::string_view id,
                                               const MemberKey& member, std::uint64_t group);
// `text` is the member's text as received (1 to 90 bytes). Bytes that are not
// valid UTF-8 are replaced by '?', so the server never refuses it as text.
[[nodiscard]] std::size_t encode_group_text(char* out, std::size_t capacity, std::string_view id, std::uint64_t group,
                                            const MemberKey& member, std::string_view name, const std::uint8_t* text,
                                            std::size_t size);
// A group text's id, the same across restarts and resends: its group, its
// sender and the sender's message number, which together name one text.
[[nodiscard]] std::size_t text_id(char* out, std::size_t capacity, std::uint64_t group, const MemberKey& sender,
                                  std::uint32_t number);
// The name shown for a member without a roster name (I-522: with one, that is
// sent): "Member " and the first 4 bytes of its key in hex.
[[nodiscard]] std::size_t member_name(const MemberKey& member, char* out, std::size_t capacity);

enum class ServerType : std::uint8_t { unknown, welcome, pong, ack, error, command };
struct ServerMessage {
    ServerType type{ServerType::unknown};
    std::array<char, kServerIdBytes> id{};
    std::size_t id_size{0};
    bool dev1{false};  // a welcome that said protocol dev-1
    bool direct{false};  // and that the server takes direct messages
    bool key_refused{false};  // an error about the link itself: our key is not taken
    [[nodiscard]] std::string_view id_view() const { return {id.data(), id_size}; }
};
// Reads "type" and "id" from one server object. False when it is not an
// object with a string "type".
[[nodiscard]] bool decode_server(const char* json, std::size_t size, ServerMessage& out);

// WebSocket (RFC 6455), client side.
// The opening request for ws://host:port/path with the 16-byte key.
[[nodiscard]] std::size_t websocket_request(char* out, std::size_t capacity, std::string_view host,
                                            std::uint16_t port, std::string_view path,
                                            const std::array<std::uint8_t, 16>& key);
// True for a complete response head ("\r\n\r\n" seen) with status 101.
[[nodiscard]] bool websocket_accepted(const char* response, std::size_t size);
inline constexpr std::uint8_t kOpText = 0x1, kOpClose = 0x8, kOpPing = 0x9, kOpPong = 0xA;
// One final client frame, masked with `mask`. Returns the bytes written.
[[nodiscard]] std::size_t websocket_frame(std::uint8_t* out, std::size_t capacity, std::uint8_t opcode,
                                          const std::uint8_t* payload, std::size_t size,
                                          const std::array<std::uint8_t, 4>& mask);
struct FrameHeader {
    bool fin{false};
    std::uint8_t opcode{0};
    std::uint64_t length{0};
    std::size_t header_bytes{0};
};
enum class FrameParse : std::uint8_t { need_more, ok, invalid };
// A server frame's header. Invalid: reserved bits set, a masked frame (a
// server never masks), a control frame over 125 bytes or fragmented, or a
// payload over `limit`.
[[nodiscard]] FrameParse websocket_parse(const std::uint8_t* data, std::size_t size, std::uint64_t limit,
                                         FrameHeader& out);

// Messages waiting for the server's ack (the contract: resend anything not
// acknowledged; the server applies a repeated id once).
class Outbox {
public:
    // Texts waiting at most, a position or stop for every member and group the
    // board can hold (GroupMemberMessenger::kPairs), and some events: texts
    // kept through a long outage leave the positions their room.
    static constexpr std::size_t kTexts = 16;
    static constexpr std::size_t kPositions = 36;
    static constexpr std::size_t kSlots = kTexts + kPositions + 8;
    static constexpr std::uint64_t kResendMs = 10000;
    enum class Kind : std::uint8_t { text, position, event };
    struct Entry {
        bool used{false};
        Kind kind{Kind::text};
        std::uint32_t serial{0};  // texts: the board's inbound serial
        MemberKey member{};
        std::uint64_t group{0};     // positions and stops
        std::uint64_t heard_at{0};  // positions and stops: when the board heard it
        std::array<char, kIdBytes> id{};
        std::uint8_t id_size{0};
        std::array<char, kMessageBytes> json{};
        std::uint16_t size{0};
        std::uint32_t order{0};
        bool sent{false};
        std::uint64_t sent_at{0};
        [[nodiscard]] std::string_view id_view() const { return {id.data(), id_size}; }
    };

    // Kind::position is a member's last word in a group, its position or its
    // stop: it replaces one still waiting for the same member and group. False
    // when there is no room or the entry is invalid.
    [[nodiscard]] bool push(Kind kind, std::uint32_t serial, const MemberKey& member, std::string_view id,
                            const char* json, std::size_t size, std::uint64_t group = 0, std::uint64_t heard_at = 0);
    // The entry's JSON as it goes out now: a position or stop with `heardAgo`,
    // the seconds since the board heard it. 0 when it does not fit.
    [[nodiscard]] static std::size_t write(const Entry& entry, std::uint64_t now_ms, char* out, std::size_t capacity);
    // The oldest entry not sent on this link, or sent kResendMs ago or more.
    [[nodiscard]] Entry* due(std::uint64_t now_ms);
    void mark_sent(Entry& entry, std::uint64_t now_ms);
    // The server acknowledged `id`: it leaves. False for an id not waiting.
    bool ack(std::string_view id);
    // The link closed: everything goes again on the next one.
    void link_lost();
    // The lowest inbound serial still waiting (texts the board must keep).
    [[nodiscard]] std::optional<std::uint32_t> lowest_text_serial() const;
    [[nodiscard]] std::size_t used() const;
    [[nodiscard]] bool full() const { return used() == kSlots; }
    // Room for one more text.
    [[nodiscard]] bool text_room() const;

private:
    std::array<Entry, kSlots> slots_{};
    std::uint32_t next_order_{1};
};

// What the link was last given for each member and group (D-414): when a
// position or a stop is due. After every welcome all of it is due again.
class PositionBook {
public:
    static constexpr std::uint64_t kRepeatMs = 60000;
    // A position: new, moved, sharing again, or not given for kRepeatMs.
    [[nodiscard]] bool position_due(std::uint64_t group, const MemberKey& member, std::int32_t latitude_e4,
                                    std::int32_t longitude_e4, std::uint64_t heard_at, std::uint64_t now_ms) const;
    // A stop: once for each time it was heard.
    [[nodiscard]] bool stop_due(std::uint64_t group, const MemberKey& member, std::uint64_t heard_at) const;
    // The outbox took it.
    void position_given(std::uint64_t group, const MemberKey& member, std::int32_t latitude_e4,
                        std::int32_t longitude_e4, std::uint64_t heard_at, std::uint64_t now_ms);
    void stop_given(std::uint64_t group, const MemberKey& member, std::uint64_t heard_at, std::uint64_t now_ms);
    void welcomed() { rows_ = {}; }

private:
    struct Row {
        bool used{false};
        bool stop{false};
        std::uint64_t group{0};
        MemberKey member{};
        std::int32_t latitude_e4{0}, longitude_e4{0};
        std::uint64_t heard_at{0};
        std::uint64_t given_at{0};
    };
    [[nodiscard]] const Row* find(std::uint64_t group, const MemberKey& member) const;
    void keep(const Row& row);
    std::array<Row, Outbox::kPositions> rows_{};
};

}  // namespace opentrail::gateway
