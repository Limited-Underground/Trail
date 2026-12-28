#pragma once

// TLS for the secure gateway link (D-465), on Mbed TLS. The board trusts only
// the one or two certificates in its settings: the server must show exactly
// one of them and prove that it holds its private key. The host name and the
// dates are not checked (the address may change, the board has no clock), and
// no server name is sent. The same code runs in the host tests.

#include <cstddef>
#include <cstdint>

#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "opentrail/gateway_secure_link.hpp"

namespace opentrail::gateway {

class TlsStream final : public LinkStream {
public:
    enum class Open : std::uint8_t {
        ok,
        bad_settings,         // the settings' certificates cannot be read
        no_memory,
        certificate_refused,  // the server showed another certificate
        failed,               // no TLS there, no common ground, or the link closed
        timed_out,
    };
    using Clock = std::uint64_t (*)();

    TlsStream() = default;
    ~TlsStream() { close(); }
    TlsStream(const TlsStream&) = delete;
    TlsStream& operator=(const TlsStream&) = delete;

    // The handshake over `below`, which must stay until close(). `certificates`
    // is PEM text ending in a zero byte that `size` counts.
    [[nodiscard]] Open open(LinkStream& below, const char* certificates, std::size_t size, Clock now_ms,
                            std::uint32_t limit_ms);
    void close();
    // Which certificate of the settings the server showed: 1 the current, 2
    // the next one. 0: none, no handshake, or it failed.
    [[nodiscard]] int certificate() const { return certificate_; }
    [[nodiscard]] bool certificate_checked() const { return certificate_ != 0; }

    [[nodiscard]] bool send(const std::uint8_t* data, std::size_t size) override;
    [[nodiscard]] int receive(std::uint8_t* out, std::size_t capacity) override;

private:
    [[nodiscard]] Open handshake(LinkStream& below, const char* certificates, std::size_t size, Clock now_ms,
                                 std::uint32_t limit_ms);

    bool ready_{false};  // the three contexts below are initialised
    int shown_{0};
    int certificate_{0};
    mbedtls_ssl_context ssl_;
    mbedtls_ssl_config config_;
    mbedtls_x509_crt trusted_;

    static int bio_send(void* below, const unsigned char* data, std::size_t size);
    static int bio_receive(void* below, unsigned char* out, std::size_t capacity);
    static int verify(void* self, mbedtls_x509_crt* shown, int depth, std::uint32_t* flags);
};

}  // namespace opentrail::gateway
