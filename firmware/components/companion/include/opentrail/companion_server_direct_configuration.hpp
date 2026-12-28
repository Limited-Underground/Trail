#pragma once
// Private texts with a group's server, phone commands
// (docs/security/SERVER_DIRECT_MESSAGES_V1.md). They are group operations 29 to
// 33: the same frame kinds (0x0b, 0x8f) and 8-byte header as
// companion_group_configuration.hpp ('OTGC', version 1, operation, status,
// zero), with their own bodies, little-endian. Built only with
// OPENTRAIL_SERVER_DIRECT; without it these operations stay unknown.
//
//   op              command body               result body (status ok)
//   29 state        group 8                    group 8, tag 4, flags 1, waiting 1, last sent 4
//   30 turn         group 8, on 1              group 8, on 1
//   31 send         group 8, tag 4, size 1,    group 8, tag 4, number 4
//                   text
//   32 read         boot 4, after serial 4     boot 4, serial 4, group 8, tag 4, number 4,
//                                              skipped 1, size 1, text
//   33 delivery     group 8, tag 4, number 4   group 8, tag 4, number 4, state 1, reason 1
//
// Any other status is the header alone. State flags: bit 0 a server runs this
// group, bit 1 its private texts are on, bit 2 the person turned them off,
// bit 3 a text can be sent now. Tag: the chat it belongs to; a new one starts
// a new chat with numbers from 1. A send names the tag the app shows, and gets
// "stale" when there is a newer chat. A read takes every text up to that
// serial as received by the phone and removes it from the board. The serial
// counts only with the boot value it came with: after a restart the board may
// have lost its records and given the same serials to other texts. With another
// boot value nothing is removed and the oldest text is the answer, which the
// phone may have already (same group, tag, number and words). A first read has
// both 0. "Stale" on a read: a serial this board did not give out in this
// boot; read again with both 0.

#include "opentrail/companion_configuration_codec.hpp"
#include "opentrail/companion_device_name_owner.hpp"

namespace opentrail::companion {

enum class ServerDirectOperation : std::uint8_t { state = 29, turn = 30, send = 31, read = 32, delivery = 33 };

// The numbers of the other group operations.
enum class ServerDirectStatus : std::uint8_t {
    ok = 0, unavailable = 1,
    refused = 2,  // not now (see State), or this is a gateway's board
    stale = 3,    // the chat started anew: read State
    uncertain = 4,
    missing = 5,  // no such chat, text or number
    full = 8,     // four texts wait already, or no place on the board
};

enum class ServerDirectDelivery : std::uint8_t { waiting = 0, delivered = 1, failed = 2 };
enum class ServerDirectReason : std::uint8_t {
    none = 0, expired = 1, off = 2, removed = 3, ended = 4, cancelled = 5, restarted = 6,
};

inline constexpr std::size_t kServerDirectTextBytes = 80;

struct ServerDirectWords {
    std::uint8_t size{0};
    std::array<std::uint8_t, kServerDirectTextBytes> bytes{};
    bool operator==(const ServerDirectWords& o) const { return size == o.size && bytes == o.bytes; }
};

struct ServerDirectCommand {
    ServerDirectOperation operation{ServerDirectOperation::state};
    std::uint64_t group{0};
    std::uint32_t tag{0};
    std::uint32_t number{0};
    std::uint32_t boot{0};    // read: from the result `after` came in; 0 with after 0
    std::uint32_t after{0};
    bool on{false};
    ServerDirectWords text{};
};

struct ServerDirectResult {
    ServerDirectOperation operation{ServerDirectOperation::state};
    ServerDirectStatus status{ServerDirectStatus::unavailable};
    std::uint64_t group{0};
    std::uint32_t tag{0};
    std::uint32_t number{0};  // state: the last number sent, 0 none
    bool server{false}, on{false}, turned_off{false}, can_send{false};
    std::uint8_t waiting{0};
    std::uint32_t boot{0};    // read: this start of the board, never 0
    std::uint32_t serial{0};
    std::uint8_t skipped{0};  // numbers that did not arrive before this one
    ServerDirectWords text{};
    ServerDirectDelivery delivery{ServerDirectDelivery::waiting};
    ServerDirectReason reason{ServerDirectReason::none};
};

// Runs on the serialized app owner, as ConfigurationGroupBackend.
class ConfigurationServerDirectBackend {
public:
    virtual ~ConfigurationServerDirectBackend() = default;
    [[nodiscard]] virtual ServerDirectResult execute(const DeviceNameContext&, const ServerDirectCommand&) noexcept = 0;
    // The connected app said whether it shows private texts.
    virtual void app_shows(bool) noexcept {}
};

// True for a group payload of one of these operations, valid or not.
[[nodiscard]] bool is_server_direct_payload(const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_server_direct_command(const ServerDirectCommand&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<ServerDirectCommand> decode_server_direct_command(const std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationEncodeResult encode_server_direct_result(const ServerDirectResult&, std::uint8_t*, std::size_t);
[[nodiscard]] ConfigurationDecodeResult<ServerDirectResult> decode_server_direct_result(const std::uint8_t*, std::size_t);
// The answer belongs to that command.
[[nodiscard]] bool server_direct_result_matches(const ServerDirectCommand&, const ServerDirectResult&);

}  // namespace opentrail::companion
