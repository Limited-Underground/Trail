#pragma once

// The secure gateway link (D-465). Contract: Trail-Server
// docs/contracts/gateway-link-security-proposal.md, "On the wire".
// What a board with a server certificate in its settings may do, and when,
// and the byte stream its link runs over: a plain socket, or TLS on top of one
// (gateway_tls.hpp).
//
// Everything here is host-testable: no sockets, no clock, no allocation.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "opentrail/gateway_link_dev0.hpp"

namespace opentrail::gateway {

// A connected byte stream.
class LinkStream {
public:
    // receive(): bytes read (1 or more), or one of these.
    static constexpr int kClosed = 0, kNothingYet = -1, kFailed = -2;
    // Sends all of it. False: the link failed.
    [[nodiscard]] virtual bool send(const std::uint8_t* data, std::size_t size) = 0;
    [[nodiscard]] virtual int receive(std::uint8_t* out, std::size_t capacity) = 0;

protected:
    ~LinkStream() = default;
};

// Asks for the WebSocket and reads the answer's head, one byte at a time, so
// no frame byte after it is taken here. False: refused, silent or closed.
[[nodiscard]] inline bool open_websocket(LinkStream& link, std::string_view host, std::uint16_t port,
                                         std::string_view path, const std::array<std::uint8_t, 16>& key) {
    std::array<char, 256> request{};
    const auto size = websocket_request(request.data(), request.size(), host, port, path, key);
    if (size == 0 || !link.send(reinterpret_cast<const std::uint8_t*>(request.data()), size)) return false;
    std::array<char, 1024> head{};
    std::size_t got = 0;
    while (got < head.size() && !(got >= 4 && std::memcmp(head.data() + got - 4, "\r\n\r\n", 4) == 0)) {
        if (link.receive(reinterpret_cast<std::uint8_t*>(head.data() + got), 1) != 1) break;
        ++got;
    }
    return websocket_accepted(head.data(), got);
}

// What this link may carry, decided by the board alone, and how long it waits
// before the next try. One object for all links, used by the link task only.
class LinkGuard {
public:
    // Reconnect after 5 s, backing off to 60 s; after key_refused always 60 s.
    static constexpr std::uint32_t kFirstWaitMs = 5000, kLongestWaitMs = 60000;

    // `needs_certificate`: the settings hold a server certificate, so nothing
    // at all is said or taken on a link without one.
    explicit constexpr LinkGuard(bool needs_certificate) : needs_certificate_(needs_certificate) {}

    // The WebSocket is open. `certificate_checked`: inside TLS, and the
    // server's certificate is one of those in the settings.
    void opened(bool certificate_checked) {
        checked_ = certificate_checked;
        welcomed_ = false;
        wait_ms_ = kFirstWaitMs;
    }
    [[nodiscard]] bool may_talk() const { return checked_ || !needs_certificate_; }
    // The key for this link's hello: empty unless the certificate was checked.
    [[nodiscard]] std::string_view key_for_hello(std::string_view key) const {
        return checked_ ? key : std::string_view{};
    }
    void welcomed() {
        welcomed_ = may_talk();
        if (welcomed_) refused_ = false;
    }
    // The server does not take our key (wrong, missing or withdrawn).
    void key_refused() {
        welcomed_ = false;
        refused_ = true;
    }
    [[nodiscard]] bool certificate_checked() const { return checked_; }
    [[nodiscard]] bool takes_commands() const { return welcomed_; }
    // The certificate was checked and the server took our key.
    [[nodiscard]] bool secure() const { return checked_ && welcomed_; }
    // The link closed or never opened: how long to wait before the next try.
    [[nodiscard]] std::uint32_t closed() {
        checked_ = false;
        welcomed_ = false;
        const auto wait = refused_ ? kLongestWaitMs : wait_ms_;
        wait_ms_ = std::min(kLongestWaitMs, wait_ms_ * 2);
        return wait;
    }

private:
    const bool needs_certificate_;
    bool checked_{false}, welcomed_{false}, refused_{false};
    std::uint32_t wait_ms_{kFirstWaitMs};
};

}  // namespace opentrail::gateway
