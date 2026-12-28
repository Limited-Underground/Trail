#include "opentrail/gateway_tls.hpp"

#include <cstring>

namespace opentrail::gateway {

int TlsStream::bio_send(void* below, const unsigned char* data, std::size_t size) {
    return static_cast<LinkStream*>(below)->send(data, size) ? static_cast<int>(size) : MBEDTLS_ERR_SSL_CONN_EOF;
}

int TlsStream::bio_receive(void* below, unsigned char* out, std::size_t capacity) {
    const int got = static_cast<LinkStream*>(below)->receive(out, capacity);
    if (got == kNothingYet) return MBEDTLS_ERR_SSL_WANT_READ;
    return got > 0 ? got : MBEDTLS_ERR_SSL_CONN_EOF;
}

// Mbed TLS would also take a certificate that one of the trusted ones signed.
// Only the trusted ones themselves count here, byte for byte.
int TlsStream::verify(void* self, mbedtls_x509_crt* shown, int depth, std::uint32_t* flags) {
    if (depth != 0) return 0;
    auto& stream = *static_cast<TlsStream*>(self);
    stream.shown_ = 0;
    int number = 1;
    for (const auto* one = &stream.trusted_; one; one = one->next, ++number) {
        if (one->raw.len == shown->raw.len && std::memcmp(one->raw.p, shown->raw.p, one->raw.len) == 0) {
            stream.shown_ = number;
            // The board has no clock, so the dates never count, however Mbed
            // TLS is configured.
            *flags &= ~static_cast<std::uint32_t>(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
            return 0;
        }
    }
    *flags |= MBEDTLS_X509_BADCERT_NOT_TRUSTED;
    return 0;
}

TlsStream::Open TlsStream::open(LinkStream& below, const char* certificates, std::size_t size, Clock now_ms,
                                std::uint32_t limit_ms) {
    close();
    mbedtls_ssl_init(&ssl_);
    mbedtls_ssl_config_init(&config_);
    mbedtls_x509_crt_init(&trusted_);
    ready_ = true;
    const auto result = handshake(below, certificates, size, now_ms, limit_ms);
    if (result != Open::ok) close();
    return result;
}

TlsStream::Open TlsStream::handshake(LinkStream& below, const char* certificates, std::size_t size, Clock now_ms,
                                     std::uint32_t limit_ms) {
    // Above 0: some of the certificates could not be read.
    int code = mbedtls_x509_crt_parse(&trusted_, reinterpret_cast<const unsigned char*>(certificates), size);
    if (code == MBEDTLS_ERR_X509_ALLOC_FAILED) return Open::no_memory;
    if (code != 0) return Open::bad_settings;
    if (mbedtls_ssl_config_defaults(&config_, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        return Open::no_memory;
    mbedtls_ssl_conf_min_tls_version(&config_, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&config_, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_ca_chain(&config_, &trusted_, nullptr);
    mbedtls_ssl_conf_verify(&config_, &TlsStream::verify, this);
    // No host name: neither checked nor sent. Mbed TLS wants to be told.
    if (mbedtls_ssl_setup(&ssl_, &config_) != 0 || mbedtls_ssl_set_hostname(&ssl_, nullptr) != 0)
        return Open::no_memory;
    mbedtls_ssl_set_bio(&ssl_, &below, &TlsStream::bio_send, &TlsStream::bio_receive, nullptr);
    shown_ = 0;
    const auto started = now_ms();
    while ((code = mbedtls_ssl_handshake(&ssl_)) != 0) {
        if (code == MBEDTLS_ERR_SSL_WANT_READ || code == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if (now_ms() - started < limit_ms) continue;
            return Open::timed_out;
        }
        // The second: the right certificate, but not made for a server.
        if (code == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED || code == MBEDTLS_ERR_SSL_BAD_CERTIFICATE)
            return Open::certificate_refused;
        return code == MBEDTLS_ERR_SSL_ALLOC_FAILED ? Open::no_memory : Open::failed;
    }
    if (shown_ == 0 || mbedtls_ssl_get_verify_result(&ssl_) != 0) return Open::certificate_refused;
    certificate_ = shown_;
    return Open::ok;
}

void TlsStream::close() {
    if (!ready_) return;
    // Best effort: the socket below is closed next either way.
    if (certificate_ != 0) static_cast<void>(mbedtls_ssl_close_notify(&ssl_));
    certificate_ = 0;
    ready_ = false;
    mbedtls_ssl_free(&ssl_);
    mbedtls_ssl_config_free(&config_);
    mbedtls_x509_crt_free(&trusted_);
}

bool TlsStream::send(const std::uint8_t* data, std::size_t size) {
    while (size && certificate_ != 0) {
        const int sent = mbedtls_ssl_write(&ssl_, data, size);
        if (sent <= 0) return false;
        data += sent;
        size -= static_cast<std::size_t>(sent);
    }
    return size == 0;
}

int TlsStream::receive(std::uint8_t* out, std::size_t capacity) {
    if (certificate_ == 0) return kFailed;
    const int got = mbedtls_ssl_read(&ssl_, out, capacity);
    if (got > 0) return got;
    switch (got) {
    case MBEDTLS_ERR_SSL_WANT_READ:
    case MBEDTLS_ERR_SSL_WANT_WRITE:
#if defined(MBEDTLS_SSL_PROTO_TLS1_3)
    case MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET:
#endif
        return kNothingYet;
    case 0:
    case MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY:
    case MBEDTLS_ERR_SSL_CONN_EOF:
        return kClosed;
    default:
        return kFailed;
    }
}

}  // namespace opentrail::gateway
