#pragma once

// I-347: RadioLib hands the HAL buffers from the general heap or a stack. When
// they are not DMA-capable, ESP-IDF 6.0.2 allocates a bounce buffer on every
// SPI transfer; when that allocation fails, its clean-up copies from a null
// pointer and the board panics. The HAL therefore copies every transfer
// through two fixed DMA-capable buffers allocated once, and a transfer that
// cannot run gives RadioLib all-zero input, which RadioLib reads as an error
// status (SX126x: status 0x00, "chip not found"), never as data.
//
// No ESP-IDF types here, so the copy rules are host-tested.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace opentrail::radio_hal {

// Largest SX126x transfer RadioLib makes: ReadBuffer, 2 command bytes, 1 status
// byte and a 255-byte frame (258). Rounded up to a 64-byte multiple so the
// receive half that follows the transmit half stays 64-byte aligned.
inline constexpr std::size_t kSpiBounceBytes = 320;
inline constexpr std::size_t kSpiBounceAlignment = 64;
static_assert(kSpiBounceBytes >= 2U + 1U + 255U, "the bounce buffer must hold a full SX126x ReadBuffer");
static_assert(kSpiBounceBytes % kSpiBounceAlignment == 0, "the receive half must stay aligned");

// Runs one full-duplex transfer of `length` bytes through `tx` and `rx`, each
// `capacity` bytes. `transfer(tx, rx, length)` returns true when the bus
// completed it. On success `in` receives the bytes clocked in. On any failure
// (no buffers, zero or oversize length, bus error) `transfer` has not been
// called or failed, and `in` (when given) is filled with zeros.
template <typename Transfer>
bool spi_bounce_transfer(std::uint8_t* tx, std::uint8_t* rx, std::size_t capacity, const std::uint8_t* out,
                         std::size_t length, std::uint8_t* in, Transfer&& transfer) {
    bool done = false;
    if (tx != nullptr && rx != nullptr && length != 0 && length <= capacity) {
        if (out != nullptr) {
            std::memcpy(tx, out, length);
        } else {
            std::memset(tx, 0, length);
        }
        done = transfer(tx, rx, length);
    }
    if (in != nullptr && length != 0) {
        if (done) {
            std::memcpy(in, rx, length);
        } else {
            std::memset(in, 0, length);
        }
    }
    return done;
}

}  // namespace opentrail::radio_hal
