#pragma once

// The bodies of group operations that came after the first ones (groups
// nearby, private texts with a server): little-endian fields after the 8-byte
// 'OTGC' header.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/companion_configuration_codec.hpp"

namespace opentrail::companion::configuration_detail {

inline constexpr std::size_t kGroupHeaderBytes = 8;

// One pass over the body: writes when `out` is set, else reads. The two
// directions cannot disagree about the layout.
struct Body {
    const std::uint8_t* in{nullptr};
    std::uint8_t* out{nullptr};
    std::size_t size{0}, at{kGroupHeaderBytes};
    bool ok{true};

    std::uint8_t* room(std::size_t n) {
        if (!ok || size - at < n) { ok = false; return nullptr; }
        at += n;
        return out == nullptr ? nullptr : out + at - n;
    }
    template <class T>
    void number(T& value) {
        auto* to = room(sizeof(T));
        if (!ok) return;
        if (to != nullptr) {
            for (std::size_t i = 0; i < sizeof(T); ++i) to[i] = static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (8 * i));
            return;
        }
        std::uint64_t read = 0;
        for (std::size_t i = 0; i < sizeof(T); ++i) read |= static_cast<std::uint64_t>(in[at - sizeof(T) + i]) << (8 * i);
        value = static_cast<T>(read);
    }
    template <class E>
    void choice(E& value, E last) {
        auto raw = static_cast<std::uint8_t>(value);
        number(raw);
        if (raw > static_cast<std::uint8_t>(last)) ok = false;
        else value = static_cast<E>(raw);
    }
    void flag(bool& value) {
        std::uint8_t raw = value ? 1 : 0;
        number(raw);
        if (raw > 1) ok = false;
        value = raw != 0;
    }
    template <class T, std::size_t N>
    void bytes(std::array<T, N>& value) {
        auto* to = room(N);
        if (!ok) return;
        if (to != nullptr) std::copy(value.begin(), value.end(), to);
        else std::copy_n(in + at - N, N, value.begin());
    }
    // One size byte, then that many of `value.bytes`.
    template <class Sized>
    void name(Sized& value) {
        number(value.size);
        if (value.size > value.bytes.size()) ok = false;
        auto* to = room(value.size);
        if (!ok) return;
        if (to != nullptr) std::copy_n(value.bytes.begin(), value.size, to);
        else std::copy_n(in + at - value.size, value.size, value.bytes.begin());
    }
};

inline ConfigurationEncodeResult emit(const std::array<std::uint8_t, kConfigurationPayloadBytes>& bytes, std::size_t size,
                               std::uint8_t* out, std::size_t capacity) {
    if (out == nullptr) return {ConfigurationCodecError::invalid_argument, 0};
    if (capacity < size) return {ConfigurationCodecError::output_too_small, 0};
    std::copy_n(bytes.begin(), size, out);
    return {ConfigurationCodecError::none, size};
}

}  // namespace opentrail::companion::configuration_detail
