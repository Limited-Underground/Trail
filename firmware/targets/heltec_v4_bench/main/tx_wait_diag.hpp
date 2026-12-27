#pragma once

// I-554 desk diagnostic, built only with OPENTRAIL_TX_WAIT_DIAG (Link Test on a
// Heltec V4.2). Bench frames have arrived at two levels about 30 dB apart with
// one transmit setting. The GC1109 is switched off in standby and on again for
// the channel check just before a transmit, so this build varies the time
// between the two and records, for every frame, what was done. Every link test
// beacon has the same size and kind; only the case differs. Never in a normal,
// gateway or production image (the top-level CMakeLists refuses them).
//
// Header only and free of ESP-IDF: the host tests cover the order, the tag and
// the ring.

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::target::heltec_v4_bench::tx_wait_diag {

// Waits between the end of the channel check and SetTx, then two other paths.
enum class Case : std::uint8_t {
    wait_0ms,
    wait_1ms,
    wait_2ms,
    wait_5ms,
    wait_10ms,
    wait_20ms,
    chat_check,  // a direct text's own key check in place of a wait
    kept_on,     // no wait, but the front end is not switched off in standby
    count
};
inline constexpr std::size_t kCases = static_cast<std::size_t>(Case::count);
inline constexpr std::uint8_t kNoCase = 0xff;  // a frame the test did not choose

[[nodiscard]] constexpr std::uint32_t wait_us(std::uint8_t which) {
    constexpr std::array<std::uint32_t, kCases> waits{0, 1'000, 2'000, 5'000, 10'000, 20'000, 0, 0};
    return which < kCases ? waits[which] : 0;
}
[[nodiscard]] constexpr const char* name(std::uint8_t which) {
    constexpr std::array<const char*, kCases> names{"0ms", "1ms", "2ms", "5ms", "10ms", "20ms", "chat", "kept"};
    return which < kCases ? names[which] : "-";
}

// Every block of kCases beacons holds each case once, in a random order, so a
// slow drift does not look like an effect of the wait.
class Order {
public:
    template <typename Random>
    std::uint8_t next(Random&& random) {
        if (at_ == kCases) {
            for (std::size_t i = 0; i < kCases; ++i) block_[i] = static_cast<std::uint8_t>(i);
            for (std::size_t i = kCases - 1; i > 0; --i) {
                const auto j = static_cast<std::size_t>(static_cast<std::uint32_t>(random()) % (i + 1));
                const auto kept = block_[i];
                block_[i] = block_[j];
                block_[j] = kept;
            }
            at_ = 0;
        }
        return block_[at_++];
    }

private:
    std::array<std::uint8_t, kCases> block_{};
    std::size_t at_{kCases};
};

// The case travels in the beacon's "heard from" field, so the receiving
// board's log says which case each level belongs to.
inline constexpr std::uint32_t kTag = 0x54574400;
[[nodiscard]] constexpr std::uint32_t tag(std::uint8_t which) { return kTag | which; }
[[nodiscard]] constexpr std::uint8_t tagged(std::uint32_t heard_from) {
    const auto which = static_cast<std::uint8_t>(heard_from & 0xff);
    return (heard_from & 0xffffff00U) == kTag && which < kCases ? which : kNoCase;
}

struct Record {
    std::uint32_t at_ms{0};
    std::uint32_t sequence{0};   // a beacon's own sequence, else 0
    std::uint32_t off_us{0};     // sent: how long CSD had been low before it last went high
    std::uint32_t on_us{0};      // sent: CSD high (front end on) to CPS high (transmit path)
    std::uint32_t wait_us{0};    // sent: channel check done to the transmit call
    std::uint32_t launch_us{0};  // sent: the transmit call, which ends when the radio's ramp is done
    std::int16_t rssi{0};        // received
    std::int16_t snr_q{0};       // received
    std::uint8_t bytes{0};
    std::uint8_t which{kNoCase};
    std::uint8_t pins{0};        // sent: read back, bit 0 GPIO7 supply, bit 1 GPIO2 CSD, bit 2 GPIO46 CPS
    std::int8_t setpoint_dbm{0};
    bool sent{false};
    bool checked{false};         // chat case: a live chat's keys were really read
    std::array<std::uint8_t, 2> head{};  // the frame's first bytes (its family)
};

// The newest records, in memory the caller owns. Read by age: 0 is the oldest kept.
class Ring {
public:
    void attach(Record* memory, std::size_t size) {
        memory_ = memory;
        size_ = memory == nullptr ? 0 : size;
        total_ = 0;
    }
    void add(const Record& record) {
        if (size_ == 0) return;
        memory_[total_ % size_] = record;
        ++total_;
    }
    [[nodiscard]] std::uint32_t total() const { return total_; }
    [[nodiscard]] std::size_t kept() const { return total_ < size_ ? total_ : size_; }
    [[nodiscard]] bool read(std::size_t age, Record& out) const {
        if (age >= kept()) return false;
        out = memory_[(total_ - kept() + age) % size_];
        return true;
    }

private:
    Record* memory_{nullptr};
    std::size_t size_{0};
    std::uint32_t total_{0};
};

}  // namespace opentrail::target::heltec_v4_bench::tx_wait_diag
