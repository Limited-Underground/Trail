// Host tests for the radio HAL's fixed SPI bounce copy (I-347):
// firmware/targets/heltec_v4_bench/main/radio_hal/spi_bounce_transfer.hpp.

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

#include "spi_bounce_transfer.hpp"

using opentrail::radio_hal::kSpiBounceAlignment;
using opentrail::radio_hal::kSpiBounceBytes;
using opentrail::radio_hal::spi_bounce_transfer;

namespace {
int failures = 0;
#define EXPECT(condition)                                                  \
    do {                                                                   \
        if (!(condition)) {                                                \
            ++failures;                                                    \
            std::cerr << "FAIL line " << __LINE__ << ": " #condition "\n"; \
        }                                                                  \
    } while (false)

// Stands in for the bus: records what it saw and answers each byte with its
// complement, or fails.
struct FakeBus {
    bool succeed{true};
    int calls{0};
    const std::uint8_t* tx_seen{nullptr};
    std::uint8_t* rx_seen{nullptr};
    std::vector<std::uint8_t> clocked_out;

    bool operator()(std::uint8_t* tx, std::uint8_t* rx, std::size_t length) {
        ++calls;
        tx_seen = tx;
        rx_seen = rx;
        clocked_out.assign(tx, tx + length);
        for (std::size_t i = 0; i < length; ++i) rx[i] = static_cast<std::uint8_t>(~tx[i]);
        return succeed;
    }
};

struct Buffers {
    std::array<std::uint8_t, 2 * kSpiBounceBytes> block{};
    std::uint8_t* tx() { return block.data(); }
    std::uint8_t* rx() { return block.data() + kSpiBounceBytes; }
};

void test_size_holds_the_largest_sx126x_transfer() {
    // ReadBuffer of a full frame: 2 command bytes, 1 status byte, 255 data.
    EXPECT(kSpiBounceBytes >= 258);
    EXPECT(kSpiBounceBytes % kSpiBounceAlignment == 0);
    EXPECT(kSpiBounceAlignment >= 4 && (kSpiBounceAlignment & (kSpiBounceAlignment - 1)) == 0);
}

void test_copies_out_and_back_through_the_fixed_buffers() {
    Buffers buffers;
    FakeBus bus;
    std::vector<std::uint8_t> out(258);
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(i * 7 + 1);
    std::vector<std::uint8_t> in(out.size(), 0xAA);
    EXPECT(spi_bounce_transfer(buffers.tx(), buffers.rx(), kSpiBounceBytes, out.data(), out.size(), in.data(),
                               bus));
    EXPECT(bus.calls == 1);
    // The bus only ever sees the fixed buffers, never the caller's.
    EXPECT(bus.tx_seen == buffers.tx() && bus.rx_seen == buffers.rx());
    EXPECT(bus.clocked_out == out);
    bool inverted = true;
    for (std::size_t i = 0; i < in.size(); ++i) inverted &= in[i] == static_cast<std::uint8_t>(~out[i]);
    EXPECT(inverted);
}

void test_full_capacity_runs_and_one_more_byte_does_not() {
    Buffers buffers;
    FakeBus bus;
    std::vector<std::uint8_t> out(kSpiBounceBytes + 1, 0x5A);
    std::vector<std::uint8_t> in(out.size(), 0xAA);
    EXPECT(spi_bounce_transfer(buffers.tx(), buffers.rx(), kSpiBounceBytes, out.data(), kSpiBounceBytes,
                               in.data(), bus));
    EXPECT(bus.calls == 1);
    EXPECT(in[kSpiBounceBytes] == 0xAA);  // nothing past the transfer is touched
    // Oversize: the bus is never called and RadioLib reads zeros (an error status).
    EXPECT(!spi_bounce_transfer(buffers.tx(), buffers.rx(), kSpiBounceBytes, out.data(), out.size(), in.data(),
                                bus));
    EXPECT(bus.calls == 1);
    bool zeros = true;
    for (const auto byte : in) zeros &= byte == 0;
    EXPECT(zeros);
}

void test_bus_failure_gives_zeros_not_stale_bytes() {
    Buffers buffers;
    FakeBus bus;
    bus.succeed = false;
    const std::array<std::uint8_t, 4> out{0x1D, 0x07, 0x40, 0x00};
    std::array<std::uint8_t, 4> in{0xC5, 0xC5, 0xC5, 0xC5};
    // Stale bytes from an earlier transfer must not reach RadioLib.
    buffers.rx()[0] = 0xA2;
    buffers.rx()[1] = 0xA2;
    EXPECT(!spi_bounce_transfer(buffers.tx(), buffers.rx(), kSpiBounceBytes, out.data(), out.size(), in.data(),
                                bus));
    EXPECT(bus.calls == 1);
    EXPECT(in[0] == 0 && in[1] == 0 && in[2] == 0 && in[3] == 0);
}

void test_missing_buffers_fail_without_calling_the_bus() {
    FakeBus bus;
    Buffers buffers;
    const std::array<std::uint8_t, 3> out{0x80, 0x00, 0x00};
    std::array<std::uint8_t, 3> in{0xFF, 0xFF, 0xFF};
    EXPECT(!spi_bounce_transfer(nullptr, nullptr, kSpiBounceBytes, out.data(), out.size(), in.data(), bus));
    EXPECT(!spi_bounce_transfer(buffers.tx(), nullptr, kSpiBounceBytes, out.data(), out.size(), in.data(), bus));
    EXPECT(bus.calls == 0);
    EXPECT(in[0] == 0 && in[1] == 0 && in[2] == 0);
}

void test_zero_length_and_missing_pointers() {
    Buffers buffers;
    FakeBus bus;
    std::array<std::uint8_t, 2> in{0x11, 0x22};
    // Nothing to clock: refused, caller's bytes untouched.
    EXPECT(!spi_bounce_transfer(buffers.tx(), buffers.rx(), kSpiBounceBytes, nullptr, 0, in.data(), bus));
    EXPECT(bus.calls == 0 && in[0] == 0x11 && in[1] == 0x22);
    // No output given: zeros are clocked out; no input wanted: nothing copied.
    EXPECT(spi_bounce_transfer(buffers.tx(), buffers.rx(), kSpiBounceBytes, nullptr, 3, nullptr, bus));
    EXPECT(bus.calls == 1);
    EXPECT(bus.clocked_out == (std::vector<std::uint8_t>{0, 0, 0}));
}
}  // namespace

int main() {
    test_size_holds_the_largest_sx126x_transfer();
    test_copies_out_and_back_through_the_fixed_buffers();
    test_full_capacity_runs_and_one_more_byte_does_not();
    test_bus_failure_gives_zeros_not_stale_bytes();
    test_missing_buffers_fail_without_calling_the_bus();
    test_zero_length_and_missing_pointers();
    if (failures != 0) {
        std::cerr << failures << " SPI bounce transfer check(s) failed\n";
        return 1;
    }
    std::cout << "PASS: SPI bounce transfer (I-347)\n";
    return 0;
}
