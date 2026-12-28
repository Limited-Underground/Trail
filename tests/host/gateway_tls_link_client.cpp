// The board's end of the secure gateway link on a PC, for
// gateway_tls_link_tests.py: the board's own TLS, link rules, hello, WebSocket
// and message code over a PC socket. It says on stdout what happened and what
// it would wait, and goes on without waiting.
//
//   gateway_tls_link_client PORT TRIES HANDSHAKE_LIMIT_MS
// stdin: the gateway's key on the first line, then the settings' certificates
// as PEM. Without certificates it is a board without the secure link.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <random>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#define closesocket close
#endif

#include "opentrail/gateway_secure_link.hpp"
#include "opentrail/gateway_tls.hpp"
#include "psa/crypto.h"

namespace {

namespace gw = opentrail::gateway;

std::uint64_t now_ms() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch())
                                          .count());
}

template <typename Socket>
class PcSocket final : public gw::LinkStream {
public:
    explicit PcSocket(Socket sock) : sock_(sock) {}
    ~PcSocket() { closesocket(sock_); }
    void wait_at_most(unsigned ms) {
#ifdef _WIN32
        const DWORD limit = ms;
        setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&limit), sizeof limit);
#else
        const timeval limit{static_cast<time_t>(ms / 1000), static_cast<suseconds_t>(ms % 1000 * 1000)};
        setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
#endif
    }
    bool send(const std::uint8_t* data, std::size_t size) override {
        while (size) {
            const auto n = ::send(sock_, reinterpret_cast<const char*>(data), static_cast<int>(size), 0);
            if (n <= 0) return false;
            data += n;
            size -= static_cast<std::size_t>(n);
        }
        return true;
    }
    int receive(std::uint8_t* out, std::size_t capacity) override {
        const auto n = recv(sock_, reinterpret_cast<char*>(out), static_cast<int>(capacity), 0);
        if (n >= 0) return static_cast<int>(n);
#ifdef _WIN32
        return WSAGetLastError() == WSAETIMEDOUT ? kNothingYet : kFailed;
#else
        return errno == EAGAIN || errno == EWOULDBLOCK ? kNothingYet : kFailed;
#endif
    }

private:
    const Socket sock_;
};

void random_bytes(std::uint8_t* out, std::size_t size) {
    static std::random_device source;
    while (size--) *out++ = static_cast<std::uint8_t>(source());
}

bool send_text(gw::LinkStream& link, const char* json, std::size_t size) {
    std::array<std::uint8_t, 1024> frame{};
    std::array<std::uint8_t, 4> mask{};
    random_bytes(mask.data(), mask.size());
    const auto n = gw::websocket_frame(frame.data(), frame.size(), gw::kOpText,
                                       reinterpret_cast<const std::uint8_t*>(json), size, mask);
    return n != 0 && link.send(frame.data(), n);
}

void say(const char* what, int number = -1) {
    if (number < 0) std::printf("%s\n", what);
    else std::printf("%s=%d\n", what, number);
    std::fflush(stdout);
}

// False: the board closes the link.
bool take(gw::LinkGuard& guard, const char* json, std::size_t size) {
    gw::ServerMessage message{};
    if (!gw::decode_server(json, size, message)) return true;
    if (message.type == gw::ServerType::welcome) {
        guard.welcomed();
        say("welcome secure", guard.secure());
    } else if (message.type == gw::ServerType::command) {
        say("command taken", guard.takes_commands());
    } else if (message.key_refused) {
        guard.key_refused();
        say("key refused");
        return false;
    }
    return true;
}

void run_link(gw::LinkStream& link, gw::LinkGuard& guard, const std::string& key) {
    if (!guard.may_talk()) return;
    char hello[gw::kMessageBytes];
    const auto size = gw::encode_hello(hello, sizeof hello, "Barn", "host test", "0a1b2c3d", true,
                                       guard.certificate_checked(), guard.key_for_hello(key));
    if (size == 0 || !send_text(link, hello, size)) return say("hello failed");
    std::array<std::uint8_t, 1024> in{};
    std::size_t have = 0;
    while (true) {
        const int n = link.receive(in.data() + have, in.size() - have);
        if (n == gw::LinkStream::kNothingYet) continue;
        if (n <= 0) return say(n == 0 ? "closed" : "lost");
        have += static_cast<std::size_t>(n);
        gw::FrameHeader header{};
        while (gw::websocket_parse(in.data(), have, in.size() - 14, header) == gw::FrameParse::ok &&
               header.header_bytes + header.length <= have) {
            if (header.opcode == gw::kOpClose) return say("closed");
            if (header.opcode == gw::kOpText &&
                !take(guard, reinterpret_cast<const char*>(in.data() + header.header_bytes),
                      static_cast<std::size_t>(header.length)))
                return;
            const auto used = header.header_bytes + static_cast<std::size_t>(header.length);
            std::memmove(in.data(), in.data() + used, have - used);
            have -= used;
        }
    }
}

const char* name_of(gw::TlsStream::Open result) {
    using Open = gw::TlsStream::Open;
    switch (result) {
    case Open::ok: return "tls ok";
    case Open::bad_settings: return "tls bad settings";
    case Open::no_memory: return "tls no memory";
    case Open::certificate_refused: return "tls certificate refused";
    case Open::timed_out: return "tls timed out";
    default: return "tls failed";
    }
}

}  // namespace

int main(int count, char** arguments) {
    if (count != 4) return 2;
    const auto port = static_cast<std::uint16_t>(std::atoi(arguments[1]));
    const int tries = std::atoi(arguments[2]);
    const auto limit = static_cast<std::uint32_t>(std::atoi(arguments[3]));
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return 2;
#endif
    if (psa_crypto_init() != PSA_SUCCESS) return 2;
    std::string key;
    std::getline(std::cin, key);
    if (!key.empty() && key.back() == '\r') key.pop_back();
    const std::string certificates{std::istreambuf_iterator<char>(std::cin), {}};
    const bool secure = !certificates.empty();
    gw::LinkGuard guard{secure};
    gw::TlsStream tls;
    for (int i = 0; i < tries; ++i) {
        const auto raw = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(port);
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        {
            PcSocket<std::decay_t<decltype(raw)>> below{raw};
            below.wait_at_most(200);
            bool ready = connect(raw, reinterpret_cast<const sockaddr*>(&to), sizeof to) == 0;
            if (!ready) say("no connection");
            gw::LinkStream* link = &below;
            if (ready && secure) {
                const auto result = tls.open(below, certificates.c_str(), certificates.size() + 1, &now_ms, limit);
                say(name_of(result));
                if (tls.certificate_checked()) say("certificate", tls.certificate());
                ready = result == gw::TlsStream::Open::ok;
                link = &tls;
            }
            if (ready) {
                std::array<std::uint8_t, 16> nonce{};
                random_bytes(nonce.data(), nonce.size());
                below.wait_at_most(5000);
                if (gw::open_websocket(*link, "ts-002.lan", port, "/api/gateway/link", nonce)) {
                    guard.opened(tls.certificate_checked());
                    below.wait_at_most(200);
                    run_link(*link, guard, key);
                } else {
                    say("link refused");
                }
            }
            tls.close();
        }
        say("wait", static_cast<int>(guard.closed()));
    }
    return 0;
}
