#pragma once

// The bounded JSON writer of the gateway link messages (gateway component only).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace opentrail::gateway {

// Appends to a bounded buffer; any overflow makes the result 0.
class Writer {
public:
    Writer(char* out, std::size_t capacity) : out_(out), capacity_(out ? capacity : 0) {}
    void raw(std::string_view s) {
        if (failed_ || s.size() > capacity_ - size_) {
            failed_ = true;
            return;
        }
        std::memcpy(out_ + size_, s.data(), s.size());
        size_ += s.size();
    }
    void ch(char c) { raw({&c, 1}); }
    // A JSON string body (without quotes). Control characters and bytes that
    // are not valid UTF-8 become '?'; quote and backslash are escaped.
    void escaped(const std::uint8_t* s, std::size_t n) {
        for (std::size_t i = 0; i < n && !failed_;) {
            const auto c = s[i];
            if (c == '"' || c == '\\') {
                ch('\\');
                ch(static_cast<char>(c));
                ++i;
                continue;
            }
            if (c < 0x20 || c == 0x7f) {
                ch('?');
                ++i;
                continue;
            }
            if (c < 0x80) {
                ch(static_cast<char>(c));
                ++i;
                continue;
            }
            const std::size_t length = c >= 0xf0 && c <= 0xf4 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 && c < 0xe0 ? 2 : 0;
            bool valid = length != 0 && i + length <= n;
            for (std::size_t k = 1; valid && k < length; ++k) valid = (s[i + k] & 0xc0) == 0x80;
            // No overlong three- or four-byte forms, no surrogates, nothing above U+10FFFF.
            if (valid && length == 3)
                valid = !(c == 0xe0 && s[i + 1] < 0xa0) && !(c == 0xed && s[i + 1] >= 0xa0);
            if (valid && length == 4)
                valid = !(c == 0xf0 && s[i + 1] < 0x90) && !(c == 0xf4 && s[i + 1] >= 0x90);
            if (!valid) {
                ch('?');
                ++i;
                continue;
            }
            raw({reinterpret_cast<const char*>(s + i), length});
            i += length;
        }
    }
    void escaped(std::string_view s) { escaped(reinterpret_cast<const std::uint8_t*>(s.data()), s.size()); }
    void field(std::string_view name, std::string_view value) {
        ch('"');
        raw(name);
        raw("\":\"");
        escaped(value);
        ch('"');
    }
    void hex(const std::uint8_t* bytes, std::size_t n) {
        static constexpr char digits[] = "0123456789abcdef";
        for (std::size_t i = 0; i < n; ++i) {
            ch(digits[bytes[i] >> 4]);
            ch(digits[bytes[i] & 0xf]);
        }
    }
    void unsigned_number(std::uint64_t v) {
        char buf[20];
        std::size_t n = 0;
        do {
            buf[n++] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v != 0);
        while (n) ch(buf[--n]);
    }
    // 1e-4 degrees as a decimal with four places.
    void degrees(std::int32_t e4) {
        std::int64_t v = e4;
        if (v < 0) {
            ch('-');
            v = -v;
        }
        unsigned_number(static_cast<std::uint64_t>(v / 10000));
        ch('.');
        const auto frac = static_cast<unsigned>(v % 10000);
        ch(static_cast<char>('0' + frac / 1000));
        ch(static_cast<char>('0' + frac / 100 % 10));
        ch(static_cast<char>('0' + frac / 10 % 10));
        ch(static_cast<char>('0' + frac % 10));
    }
    // Quarters as a whole number, or a decimal without trailing zeros.
    void quarters(std::int32_t v) {
        static constexpr std::string_view kPart[] = {"", ".25", ".5", ".75"};
        if (v < 0) {
            ch('-');
            v = -v;
        }
        unsigned_number(static_cast<std::uint64_t>(v / 4));
        raw(kPart[v % 4]);
    }
    [[nodiscard]] std::size_t done() const { return failed_ ? 0 : size_; }

private:
    char* out_;
    std::size_t capacity_;
    std::size_t size_{0};
    bool failed_{false};
};

}  // namespace opentrail::gateway
