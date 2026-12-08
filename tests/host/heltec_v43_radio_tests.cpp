// Host checks for the Heltec V4.3 radio-on board layer
// (firmware/targets/heltec_v43_radio_check/board/hv43_radio.hpp):
//  - the per-board, per-profile transmit power cap and the governor;
//  - board identification from the CSD resistor;
//  - the KCT8103L front-end order and the SX1262 command bytes, through a
//    fake chip that checks the front-end rules at every pin write and every
//    SPI command (REPORT-V43 section 6, W-009).

#include "../../firmware/targets/heltec_v43_radio_check/board/hv43_radio.hpp"

#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

namespace hv43 = opentrail::target::heltec_v43;
namespace radio = opentrail::radio;

int failures = 0;

void check(bool condition, const char* message)
{
    if (!condition) {
        std::printf("FAIL: %s\n", message);
        ++failures;
    }
}

const radio::RadioProfile& bench_profile()
{
    return *radio::radio_profile(radio::RadioProfileId::bench_us915_v2);
}
const radio::RadioProfile& hopping_profile()
{
    return *radio::radio_profile(radio::RadioProfileId::hybrid_us915_v1);
}
const radio::RadioProfile& legacy_profile()
{
    return *radio::radio_profile(radio::RadioProfileId::legacy_us915_v1);
}

// ---------------------------------------------------------------------------
// Fake SX1262 and front end
// ---------------------------------------------------------------------------

enum class ChipMode { reset, standby, rx, tx };

struct Event {
    enum class Kind { pin, spi } kind;
    int gpio{0};
    int level{0};
    std::vector<std::uint8_t> bytes;
    std::uint64_t at_us{0};
};

class FakeChip final : public hv43::RadioPort {
public:
    // Settings a test may change.
    std::uint16_t device_errors_after_calibrate{0};
    bool busy_stuck{false};
    bool tx_never_completes{false};
    bool tx_times_out{false};
    int cap_limit_dbm{-3};  // every SetTxParams must stay at or under this

    // Observed state.
    std::vector<Event> events;
    std::vector<std::string> violations;
    std::vector<int> tx_powers;  // SetTxParams value at each SetTx
    std::map<int, int> pins{{HV43_GPIO_PA_CTX, 0}, {HV43_GPIO_PA_CSD, 0}, {HV43_GPIO_VFEM_CTRL, 0},
                            {HV43_GPIO_LORA_RST, 0}};
    ChipMode mode{ChipMode::reset};
    bool dio2_switch{false};
    int power_setting{0};
    std::map<std::uint16_t, std::uint8_t> registers{{0x0736, 0x0D}, {0x0889, 0x04}, {0x08D8, 0xC8}};
    std::uint16_t irq{0};
    std::vector<std::uint8_t> rx_payload;
    std::uint8_t rx_start{0};  // where the chip put the received frame
    std::uint8_t buffer[256]{};  // the SX1262 data buffer; offsets wrap at 256
    std::uint8_t packet_length{0};  // from the last SetPacketParams
    std::vector<std::vector<std::uint8_t>> tx_frames;  // buffer contents at each SetTx
    std::uint8_t packet_status[3]{};
    std::uint64_t now{0};

    // The ESP32-S3 SPI master without DMA: at most 64 bytes per transaction
    // (SOC_SPI_MAXIMUM_BUFFER_SIZE). A longer one fails without an NSS frame.
    static constexpr std::size_t kSpiHostLimit = 64;

    bool dio2() const { return dio2_switch && mode == ChipMode::tx; }

    void inject_rx(const std::vector<std::uint8_t>& payload, std::uint16_t extra_irq = 0)
    {
        rx_payload = payload;
        for (std::size_t i = 0; i < payload.size(); ++i) buffer[(rx_start + i) & 0xFF] = payload[i];
        irq |= static_cast<std::uint16_t>(hv43::sx::kIrqRxDone | extra_irq);
        packet_status[0] = 0x50;  // -40 dBm
        packet_status[1] = 0x28;  // +10 dB
        packet_status[2] = 0x52;  // -41 dBm
    }

    std::size_t count_spi(std::uint8_t opcode) const
    {
        std::size_t n = 0;
        for (const auto& e : events) {
            if (e.kind == Event::Kind::spi && !e.bytes.empty() && e.bytes[0] == opcode) ++n;
        }
        return n;
    }
    std::size_t count_pin_writes() const
    {
        std::size_t n = 0;
        for (const auto& e : events) n += e.kind == Event::Kind::pin ? 1 : 0;
        return n;
    }
    // Index of the first event matching, or -1.
    long first_spi(std::uint8_t opcode, std::size_t from = 0) const
    {
        for (std::size_t i = from; i < events.size(); ++i) {
            if (events[i].kind == Event::Kind::spi && !events[i].bytes.empty() && events[i].bytes[0] == opcode) {
                return static_cast<long>(i);
            }
        }
        return -1;
    }
    long first_pin(int gpio, int level, std::size_t from = 0) const
    {
        for (std::size_t i = from; i < events.size(); ++i) {
            if (events[i].kind == Event::Kind::pin && events[i].gpio == gpio && events[i].level == level) {
                return static_cast<long>(i);
            }
        }
        return -1;
    }
    const Event* last_spi(std::uint8_t opcode) const
    {
        for (auto it = events.rbegin(); it != events.rend(); ++it) {
            if (it->kind == Event::Kind::spi && !it->bytes.empty() && it->bytes[0] == opcode) return &*it;
        }
        return nullptr;
    }

    // RadioPort
    void write_pin(int gpio, int level) override
    {
        advance();
        if (pins.find(gpio) == pins.end()) violation("write to a pin outside the four front-end and reset pins");
        if (gpio == HV43_GPIO_PA_CTX && level == 0 && dio2()) violation("CTX=0 while DIO2 is high");
        if ((gpio == HV43_GPIO_PA_CTX || gpio == HV43_GPIO_PA_CSD) && level == 1 &&
            pins[HV43_GPIO_VFEM_CTRL] == 0) {
            violation("control pin high while Vfem is off");
        }
        if (gpio == HV43_GPIO_PA_CSD && level == 1 && now - vfem_on_at_ < hv43::kVfemSettleUs) {
            violation("CSD high less than 1 ms after Vfem on");
        }
        if (gpio == HV43_GPIO_VFEM_CTRL && level == 0 &&
            (pins[HV43_GPIO_PA_CTX] == 1 || pins[HV43_GPIO_PA_CSD] == 1)) {
            violation("Vfem off while a control pin is high");
        }
        if (gpio == HV43_GPIO_VFEM_CTRL && level == 1) {
            if (!dio2_switch) violation("Vfem on before DIO2 is set as the RF switch");
            vfem_on_at_ = now;
        }
        if (gpio == HV43_GPIO_PA_CTX && level == 1) ctx_high_at_ = now;
        if (gpio == HV43_GPIO_LORA_RST) {
            if (level == 0) {
                mode = ChipMode::reset;
                dio2_switch = false;
            } else if (pins[gpio] == 0) {
                mode = ChipMode::standby;
                busy_until_ = now + 3'500;  // cold start calibration
            }
        }
        pins[gpio] = level;
        events.push_back({Event::Kind::pin, gpio, level, {}, now});
    }

    int read_pin(int gpio) override
    {
        advance();
        now += 1;
        if (gpio == HV43_GPIO_LORA_BUSY) return busy_stuck || now < busy_until_ ? 1 : 0;
        if (gpio == HV43_GPIO_LORA_DIO1) return (irq & hv43::sx::kDio1Mask) != 0 ? 1 : 0;
        violation("read of a pin other than BUSY and DIO1");
        return 0;
    }

    bool transfer(const std::uint8_t* out, std::uint8_t* in, std::size_t bytes) override
    {
        advance();
        if (bytes == 0 || bytes > kSpiHostLimit) {
            violation("SPI transaction over the 64-byte host limit");
            return false;
        }
        if (busy_stuck || now < busy_until_) violation("SPI command while BUSY is high");
        if (mode == ChipMode::reset) violation("SPI command while the SX1262 is in reset");
        now += 20;
        // BUSY rises briefly after every command, so each frame must wait.
        if (busy_until_ < now + 2) busy_until_ = now + 2;
        std::vector<std::uint8_t> copy(out, out + bytes);
        events.push_back({Event::Kind::spi, 0, 0, copy, now});
        std::memset(in, 0, bytes);
        const std::uint8_t status = static_cast<std::uint8_t>(status_mode() << 4 | 0x2 << 1);
        if (bytes > 1) in[1] = status;
        const std::uint8_t op = out[0];
        namespace sx = hv43::sx;
        if (op == sx::kSetStandby) {
            mode = ChipMode::standby;
        } else if (op == sx::kSetRx) {
            mode = ChipMode::rx;
        } else if (op == sx::kSetTx) {
            on_set_tx();
        } else if (op == sx::kCalibrate) {
            busy_until_ = now + 3'000;
            calibrated_ = true;
        } else if (op == sx::kClearDeviceErrors) {
            cleared_errors_ = true;
        } else if (op == sx::kGetDeviceErrors) {
            const std::uint16_t errors = calibrated_ && cleared_errors_ ? device_errors_after_calibrate : 0x0020;
            in[2] = static_cast<std::uint8_t>(errors >> 8);
            in[3] = static_cast<std::uint8_t>(errors);
        } else if (op == sx::kSetDio2AsRfSwitchCtrl) {
            dio2_switch = out[1] == 1;
        } else if (op == sx::kSetTxParams) {
            power_setting = static_cast<std::int8_t>(out[1]);
            if (power_setting > cap_limit_dbm) violation("SetTxParams above the cap");
            if (power_setting < hv43::kSx1262MinimumDbm) violation("SetTxParams below -9");
            if (out[2] != hv43::sx::kRamp200Us) violation("ramp is not 200 us");
        } else if (op == sx::kGetIrqStatus) {
            in[2] = static_cast<std::uint8_t>(irq >> 8);
            in[3] = static_cast<std::uint8_t>(irq);
        } else if (op == sx::kClearIrqStatus) {
            irq = static_cast<std::uint16_t>(irq & ~((out[1] << 8) | out[2]));
        } else if (op == sx::kReadRegister) {
            const std::uint16_t address = static_cast<std::uint16_t>(out[1] << 8 | out[2]);
            in[4] = registers[address];
        } else if (op == sx::kWriteRegister) {
            const std::uint16_t address = static_cast<std::uint16_t>(out[1] << 8 | out[2]);
            for (std::size_t i = 3; i < bytes; ++i) registers[static_cast<std::uint16_t>(address + i - 3)] = out[i];
        } else if (op == sx::kGetRxBufferStatus) {
            in[2] = static_cast<std::uint8_t>(rx_payload.size());
            in[3] = rx_start;
        } else if (op == sx::kReadBuffer) {
            for (std::size_t i = 0; i + 3 < bytes; ++i) in[3 + i] = buffer[(out[1] + i) & 0xFF];
        } else if (op == sx::kWriteBuffer) {
            for (std::size_t i = 0; i + 2 < bytes; ++i) buffer[(out[1] + i) & 0xFF] = out[2 + i];
        } else if (op == sx::kSetPacketParams) {
            packet_length = out[4];
        } else if (op == sx::kGetPacketStatus) {
            in[2] = packet_status[0];
            in[3] = packet_status[1];
            in[4] = packet_status[2];
        }
        return true;
    }

    void delay_us(std::uint32_t us) override { now += us; }
    std::uint64_t now_us() override
    {
        advance();
        return now;
    }

private:
    void violation(const char* what)
    {
        violations.emplace_back(what);
    }

    std::uint8_t status_mode() const
    {
        switch (mode) {
        case ChipMode::standby: return hv43::sx::kModeStandbyRc;
        case ChipMode::rx: return hv43::sx::kModeRx;
        case ChipMode::tx: return hv43::sx::kModeTx;
        case ChipMode::reset: return 0;
        }
        return 0;
    }

    void on_set_tx()
    {
        if (pins[HV43_GPIO_VFEM_CTRL] != 1 || pins[HV43_GPIO_PA_CSD] != 1 || pins[HV43_GPIO_PA_CTX] != 1) {
            violation("SetTx without Vfem, CSD and CTX all high");
        }
        if (now - ctx_high_at_ < hv43::kCtxTransmitSettleUs) violation("SetTx less than 2 ms after CTX high");
        if (!dio2_switch) violation("SetTx without DIO2 as the RF switch");
        if ((registers[0x0889] & 0x04) != 0) violation("SetTx at 500 kHz with 0x0889 bit 2 set (15.1)");
        tx_powers.push_back(power_setting);
        tx_frames.emplace_back(buffer, buffer + packet_length);  // TX base address 0
        mode = ChipMode::tx;
        tx_ends_at_ = now + 10'000;
    }

    void advance()
    {
        if (mode == ChipMode::tx && !tx_never_completes && now >= tx_ends_at_) {
            irq |= tx_times_out ? hv43::sx::kIrqTimeout : hv43::sx::kIrqTxDone;
            mode = ChipMode::standby;  // fallback STDBY_RC
        }
    }

    std::uint64_t busy_until_{0};
    std::uint64_t vfem_on_at_{0};
    std::uint64_t ctx_high_at_{0};
    std::uint64_t tx_ends_at_{0};
    bool calibrated_{false};
    bool cleared_errors_{false};
};

bool no_violations(const FakeChip& chip)
{
    for (const auto& v : chip.violations) std::printf("  violation: %s\n", v.c_str());
    return chip.violations.empty();
}

bool last_spi_is(const FakeChip& chip, std::uint8_t opcode, const std::vector<std::uint8_t>& bytes)
{
    const Event* e = chip.last_spi(opcode);
    return e != nullptr && e->bytes == bytes;
}

bool all_front_end_off(const FakeChip& chip)
{
    return chip.pins.at(HV43_GPIO_PA_CTX) == 0 && chip.pins.at(HV43_GPIO_PA_CSD) == 0 &&
           chip.pins.at(HV43_GPIO_VFEM_CTRL) == 0 && chip.pins.at(HV43_GPIO_LORA_RST) == 0;
}

// Runs service() until an event or the time limit.
hv43::ServiceEvent service_until_event(hv43::Hv43Radio& r, FakeChip& chip, std::uint64_t limit_us = 1'000'000)
{
    const std::uint64_t end = chip.now + limit_us;
    while (chip.now < end) {
        const auto event = r.service();
        if (event.kind != hv43::ServiceEvent::Kind::none) return event;
        chip.delay_us(1'000);
    }
    return {};
}

// ---------------------------------------------------------------------------
// 1. Power cap and governor
// ---------------------------------------------------------------------------

void test_power_cap_table()
{
    const auto bench = hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile());
    check(bench.transmit_allowed && bench.maximum_dbm == -3, "bench profile on V4.3: cap -3 dBm (DTS)");
    const auto hopping = hv43::power_cap(hv43::BoardIdentity::heltec_v43, hopping_profile());
    check(hopping.transmit_allowed && hopping.maximum_dbm == -6, "US hopping profile on V4.3: cap -6 dBm (DSS)");
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, legacy_profile()).transmit_allowed,
          "915.0 MHz legacy profile is outside both grant bands: refused");
    check(!hv43::power_cap(hv43::BoardIdentity::unidentified, bench_profile()).transmit_allowed,
          "an unidentified board has no cap: refused");
    check(!hv43::power_cap(hv43::BoardIdentity::unidentified, hopping_profile()).transmit_allowed,
          "an unidentified board has no cap on the hopping profile either");

    auto moved = bench_profile();
    moved.first_channel_hz = 915'000'000;
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, moved).transmit_allowed,
          "bench profile moved out of 923.3-927.5 MHz: refused");
    moved = bench_profile();
    moved.first_channel_hz = 927'600'000;
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, moved).transmit_allowed,
          "bench profile above 927.5 MHz: refused");
    moved = bench_profile();
    moved.bandwidth_hz = 125'000;
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, moved).transmit_allowed,
          "bench profile at 125 kHz: refused (DTS grant tested at 500 kHz)");
    auto wide = hopping_profile();
    wide.channel_count = 65;  // last channel 915.1 MHz
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, wide).transmit_allowed,
          "hopping channels past 914.9 MHz: refused");
    auto hopping_500 = hopping_profile();
    hopping_500.bandwidth_hz = 500'000;
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, hopping_500).transmit_allowed,
          "hopping profile at 500 kHz: refused");
    auto zero = bench_profile();
    zero.channel_count = 0;
    check(!hv43::power_cap(hv43::BoardIdentity::heltec_v43, zero).transmit_allowed, "no channels: refused");

    check(hv43::kFirstTransmitDbm == -9 && hv43::kSx1262MinimumDbm == -9, "first transmit at the -9 dBm floor");
    check(hv43::kBenchDtsCapDbm <= -3 && hv43::kUsHoppingCapDbm <= -6, "caps no higher than the reasoned values");
}

void test_governor_rules()
{
    hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
    std::int8_t setting = 0;
    check(g.launch_setting(setting) && setting == -9, "the governor starts at -9 dBm");
    for (int dbm = -200; dbm <= 200; ++dbm) {
        const auto result = g.request(dbm);
        if (dbm == -9) {
            check(result == hv43::PowerRequest::accepted, "-9 accepted before any transmit");
        } else {
            check(result != hv43::PowerRequest::accepted, "only -9 is accepted before any transmit");
        }
    }
    check(g.request(-8) == hv43::PowerRequest::step_too_large, "-8 needs a completed -9 transmit first");
    check(g.request(-10) == hv43::PowerRequest::below_minimum, "-10 is below the SX1262 floor");
    check(g.request(-2) == hv43::PowerRequest::above_cap, "-2 is above the bench cap");
    check(g.request(22) == hv43::PowerRequest::above_cap, "+22 is above the bench cap");

    for (int level = -9; level < -3; ++level) {
        check(g.request(level) == hv43::PowerRequest::accepted, "step to the next level");
        check(g.request(level + 2) == hv43::PowerRequest::step_too_large || level + 2 > -3,
              "two steps up at once are refused");
        g.completed(static_cast<std::int8_t>(level));
        check(g.request(level + 1) == hv43::PowerRequest::accepted, "one step up after a completed transmit");
    }
    check(g.launch_setting(setting) && setting == -3, "the governor reaches the bench cap -3");
    check(g.request(-2) == hv43::PowerRequest::above_cap, "never above -3 on the bench profile");
    g.completed(-2);  // a completion above the cap is ignored
    check(g.highest_completed() == -4, "a completion record above the cap is ignored");
    check(g.request(-9) == hv43::PowerRequest::accepted, "stepping down is always allowed");

    hv43::TxPowerGovernor hop{hv43::power_cap(hv43::BoardIdentity::heltec_v43, hopping_profile())};
    for (int level = -9; level < -6; ++level) {
        hop.completed(static_cast<std::int8_t>(level));
        check(hop.request(level + 1) == hv43::PowerRequest::accepted, "hopping profile steps up");
    }
    check(hop.request(-5) == hv43::PowerRequest::above_cap, "never above -6 on the US hopping profile");

    hv43::TxPowerGovernor none{hv43::power_cap(hv43::BoardIdentity::unidentified, bench_profile())};
    check(none.request(-9) == hv43::PowerRequest::no_transmit, "unidentified board: no power accepted");
    check(!none.launch_setting(setting), "unidentified board: no launch setting");

    // Whatever sequence of requests and completions, the level never leaves
    // -9..cap (a small exhaustive walk).
    for (int seed = 0; seed < 2000; ++seed) {
        hv43::TxPowerGovernor w{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
        unsigned x = static_cast<unsigned>(seed) * 2654435761U + 1U;
        for (int step = 0; step < 30; ++step) {
            x = x * 1103515245U + 12345U;
            const int value = static_cast<int>((x >> 16) % 60U) - 30;
            if ((x >> 8) & 1U) {
                (void)w.request(value);
            } else {
                w.completed(static_cast<std::int8_t>(value));
            }
            std::int8_t s = 0;
            check(w.launch_setting(s) && s >= -9 && s <= -3, "random walk stays inside -9..-3");
        }
    }
}

// ---------------------------------------------------------------------------
// 2. Board identification
// ---------------------------------------------------------------------------

class FakeProbe final : public hv43::ProbePort {
public:
    enum class Board { v43, v42, no_resistor, v43_slow_discharge } board;
    explicit FakeProbe(Board b) : board(b) {}
    int pull{0};
    int vfem{0};
    unsigned reads{0};
    std::vector<std::string> calls;

    void csd_input(int p) override
    {
        pull = p;
        calls.push_back(p > 0 ? "input-up" : "input-down");
    }
    int read_csd() override
    {
        ++reads;
        switch (board) {
        case Board::v43: return vfem;                       // 10 k to Vfem wins over the pad pull
        case Board::v43_slow_discharge: return reads < 5 ? 1 : vfem;
        case Board::v42: return 0;                          // 10 k pull-down
        case Board::no_resistor: return pull > 0 ? 1 : 0;   // the pad pull decides
        }
        return 0;
    }
    void set_vfem(int level) override
    {
        vfem = level;
        calls.push_back(level ? "vfem-on" : "vfem-off");
    }
    void delay_us(std::uint32_t) override {}
    void apply_hold() override
    {
        vfem = 0;
        pull = 0;
        calls.push_back("hold");
    }
};

void test_board_identification()
{
    check(hv43::identify_board({0, 1}) == hv43::BoardIdentity::heltec_v43, "signature 0/1 is a V4.3");
    check(hv43::identify_board({0, 0}) == hv43::BoardIdentity::unidentified, "0/0 (V4.2 pull-down) is not");
    check(hv43::identify_board({1, 1}) == hv43::BoardIdentity::unidentified, "1/1 (pull-up to 3V3) is not");
    check(hv43::identify_board({-1, -1}) == hv43::BoardIdentity::unidentified, "no reading is not a V4.3");

    FakeProbe v43{FakeProbe::Board::v43};
    auto probe = hv43::probe_board(v43);
    check(hv43::identify_board(probe) == hv43::BoardIdentity::heltec_v43, "a V4.3 board is identified");
    check(v43.calls == std::vector<std::string>{"hold", "input-up", "input-down", "vfem-on", "hold"},
          "probe order: hold, read with Vfem off, Vfem on, read, hold again");

    FakeProbe slow{FakeProbe::Board::v43_slow_discharge};
    check(hv43::identify_board(hv43::probe_board(slow)) == hv43::BoardIdentity::heltec_v43,
          "a slowly discharging Vfem is waited for");

    FakeProbe v42{FakeProbe::Board::v42};
    probe = hv43::probe_board(v42);
    check(hv43::identify_board(probe) == hv43::BoardIdentity::unidentified, "a V4.2 board is refused");
    check(v42.calls.back() == "hold", "the probe ends in the hold on a V4.2");

    FakeProbe bare{FakeProbe::Board::no_resistor};
    probe = hv43::probe_board(bare);
    check(hv43::identify_board(probe) == hv43::BoardIdentity::unidentified, "a board without R33 is refused");
    bool vfem_on = false;
    for (const auto& c : bare.calls) vfem_on = vfem_on || c == "vfem-on";
    check(!vfem_on, "Vfem is never switched on when the first read fails");
    check(bare.calls.back() == "hold", "the probe ends in the hold");
}

// ---------------------------------------------------------------------------
// 3. Front end and SX1262
// ---------------------------------------------------------------------------

void test_start_sequence()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start on the bench profile");
    check(no_violations(chip), "start keeps every front-end rule");
    check(r.state() == hv43::RadioState::receiving, "receiving after start");
    check(r.ctx_level() == 1 && chip.pins[HV43_GPIO_PA_CTX] == 1, "receive bypass (CTX=1) by default");
    check(chip.pins[HV43_GPIO_VFEM_CTRL] == 1 && chip.pins[HV43_GPIO_PA_CSD] == 1, "front end on");

    const long reset_high = chip.first_pin(HV43_GPIO_LORA_RST, 1);
    const long first_command = chip.first_spi(hv43::sx::kSetStandby);
    const long dio2 = chip.first_spi(hv43::sx::kSetDio2AsRfSwitchCtrl);
    const long vfem = chip.first_pin(HV43_GPIO_VFEM_CTRL, 1);
    const long csd = chip.first_pin(HV43_GPIO_PA_CSD, 1);
    const long ctx = chip.first_pin(HV43_GPIO_PA_CTX, 1);
    const long set_rx = chip.first_spi(hv43::sx::kSetRx);
    check(reset_high >= 0 && reset_high < first_command, "reset released before the first command");
    check(chip.first_pin(HV43_GPIO_LORA_RST, 0) < reset_high, "reset driven low before release");
    check(chip.events[static_cast<std::size_t>(reset_high)].at_us -
                  chip.events[static_cast<std::size_t>(chip.first_pin(HV43_GPIO_LORA_RST, 0))].at_us >=
              100,
          "reset low at least 100 us");
    check(dio2 >= 0 && dio2 < vfem, "DIO2 is the RF switch before the front end gets power");
    check(vfem < csd && csd < ctx && ctx < set_rx, "Vfem, then CSD, then CTX, then SetRx");
    check(chip.first_pin(HV43_GPIO_VFEM_CTRL, 1) > chip.first_spi(hv43::sx::kSetTxParams),
          "the power is set to -9 before the front end gets power");

    namespace sx = hv43::sx;
    check(last_spi_is(chip, sx::kSetDio3AsTcxoCtrl, {0x97, 0x02, 0x00, 0x01, 0x40}), "TCXO 1.8 V, 5 ms");
    check(last_spi_is(chip, sx::kCalibrate, {0x89, 0x7F}), "full calibration");
    check(last_spi_is(chip, sx::kSetRegulatorMode, {0x96, 0x01}), "DC-DC regulator");
    check(last_spi_is(chip, sx::kSetPacketType, {0x8A, 0x01}), "LoRa packet type");
    check(last_spi_is(chip, sx::kCalibrateImage, {0x98, 0xE1, 0xE9}), "image calibration 902-928 MHz");
    check(last_spi_is(chip, sx::kSetRfFrequency, {0x86, 0x39, 0xD1, 0x99, 0x99}), "925.1 MHz = 0x39D19999 steps");
    check(last_spi_is(chip, sx::kSetPaConfig, {0x95, 0x04, 0x07, 0x00, 0x01}), "PA config 04 07 00 01");
    check(last_spi_is(chip, sx::kSetTxParams, {0x8E, 0xF7, 0x04}), "power -9 dBm, ramp 200 us");
    check(last_spi_is(chip, sx::kSetModulationParams, {0x8B, 0x07, 0x06, 0x01, 0x00}), "SF7, 500 kHz, 4/5, no LDRO");
    check(last_spi_is(chip, sx::kSetPacketParams, {0x8C, 0x00, 0x08, 0x00, 0xFF, 0x01, 0x00}),
          "preamble 8, explicit header, 255 bytes, CRC on, standard IQ");
    check(chip.registers[0x0740] == 0x14 && chip.registers[0x0741] == 0x24, "sync word 0x12 = 0x1424");
    check((chip.registers[0x08D8] & 0x1E) == 0x1E, "TX clamp fix (15.2)");
    check((chip.registers[0x0736] & 0x04) == 0x04, "standard IQ fix (15.4)");
    check(last_spi_is(chip, sx::kSetRx, {0x82, 0xFF, 0xFF, 0xFF}), "continuous receive");
    check(chip.count_spi(sx::kSetTx) == 0, "start never transmits");
    check(chip.count_spi(sx::kGetDeviceErrors) >= 2, "device errors read after calibration and after setup");
}

void test_start_refusals()
{
    {
        FakeChip chip;
        hv43::Hv43Radio r{chip};
        check(!r.start(hv43::BoardIdentity::unidentified, bench_profile(), false), "unidentified board refused");
        check(r.error() == hv43::RadioError::board_not_identified, "error names the board");
        check(chip.events.empty(), "no pin write and no SPI for an unidentified board");
        check(r.state() == hv43::RadioState::off, "still off");
    }
    for (const auto* profile : {&legacy_profile(), &hopping_profile()}) {
        FakeChip chip;
        hv43::Hv43Radio r{chip};
        check(!r.start(hv43::BoardIdentity::heltec_v43, *profile, false), "legacy and hopping profiles refused");
        check(r.error() == hv43::RadioError::profile_not_supported, "error names the profile");
        check(chip.events.empty(), "no pin write and no SPI for a refused profile");
    }
    {
        FakeChip chip;
        chip.device_errors_after_calibrate = 0x0040;  // PLL calibration error
        hv43::Hv43Radio r{chip};
        check(!r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "device errors stop the start");
        check(r.state() == hv43::RadioState::fault && r.error() == hv43::RadioError::chip_error, "chip error fault");
        check(all_front_end_off(chip), "front end off and SX1262 in reset after a failed start");
        check(chip.first_pin(HV43_GPIO_VFEM_CTRL, 1) < 0, "the front end never got power");
        check(no_violations(chip), "a failed start keeps the rules");
    }
    {
        FakeChip chip;
        chip.busy_stuck = true;
        hv43::Hv43Radio r{chip};
        check(!r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "stuck BUSY stops the start");
        check(r.error() == hv43::RadioError::busy_timeout, "busy timeout reported");
        check(chip.count_spi(hv43::sx::kSetStandby) == 0, "no command sent while BUSY is stuck");
        check(all_front_end_off(chip), "front end off after a busy timeout");
    }
}

void test_transmit_and_step_up()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
    const std::vector<std::uint8_t> frame(21, 0xA5);

    for (int level = -9; level <= -3; ++level) {
        check(g.request(level) == hv43::PowerRequest::accepted, "governor accepts the next step");
        check(r.transmit(frame.data(), frame.size(), g), "transmit at the current step");
        check(r.state() == hv43::RadioState::transmitting, "transmitting");
        const auto event = service_until_event(r, chip);
        check(event.kind == hv43::ServiceEvent::Kind::tx_done && event.tx_dbm == level, "TxDone at the step");
        g.completed(event.tx_dbm);
        check(r.state() == hv43::RadioState::receiving && r.ctx_level() == 1, "back to bypass receive");
    }
    check(chip.tx_powers == std::vector<int>({-9, -8, -7, -6, -5, -4, -3}), "SetTx powers -9 up to -3, in order");
    check(chip.tx_powers.front() == -9, "the first transmit is at -9 dBm");
    const Event* payload = chip.last_spi(hv43::sx::kWriteBuffer);
    check(payload != nullptr && payload->bytes.size() == 23 && payload->bytes[1] == 0x00 && payload->bytes[2] == 0xA5,
          "payload written at offset 0");
    check(no_violations(chip), "every transmit keeps the front-end rules");

    // A governor built with a wider cap cannot push the driver past its own.
    hv43::TxPowerGovernor wide{hv43::PowerCap{true, 22, "test only"}};
    for (int level = -9; level <= -2; ++level) wide.completed(static_cast<std::int8_t>(level));
    check(wide.request(-2) == hv43::PowerRequest::accepted, "test governor accepts -2");
    const std::size_t before = chip.count_spi(hv43::sx::kSetTx);
    check(!r.transmit(frame.data(), frame.size(), wide), "the driver refuses -2 on the bench profile");
    check(r.error() == hv43::RadioError::power_refused, "power refused");
    check(chip.count_spi(hv43::sx::kSetTx) == before, "no SetTx for a refused power");
    check(r.state() == hv43::RadioState::receiving, "a refused transmit leaves receive running");
}

void test_driver_keeps_first_transmit_and_steps()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
    const std::vector<std::uint8_t> frame(21, 0x11);
    // A governor that skipped the first step (as a faulty caller might).
    hv43::TxPowerGovernor skipping{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
    for (int level = -9; level <= -4; ++level) skipping.completed(static_cast<std::int8_t>(level));
    check(skipping.request(-3) == hv43::PowerRequest::accepted, "skipping governor at -3");
    check(!r.transmit(frame.data(), frame.size(), skipping), "the driver's first transmit must be -9");
    check(chip.count_spi(hv43::sx::kSetTx) == 0, "no SetTx");

    hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
    check(r.transmit(frame.data(), frame.size(), g), "-9 accepted");
    check(service_until_event(r, chip).kind == hv43::ServiceEvent::Kind::tx_done, "TxDone");
    check(!r.transmit(frame.data(), frame.size(), skipping), "the driver refuses -3 after only -9");
    check(skipping.request(-8) == hv43::PowerRequest::accepted, "skipping governor down to -8");
    check(r.transmit(frame.data(), frame.size(), skipping), "the driver accepts -8 after -9");
    check(service_until_event(r, chip).kind == hv43::ServiceEvent::Kind::tx_done, "TxDone at -8");
    check(chip.tx_powers == std::vector<int>({-9, -8}), "only -9 and -8 reached the chip");
    check(no_violations(chip), "rules kept");
}

void test_lna_receive_and_transmit()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), true), "start with the LNA");
    check(r.ctx_level() == 0 && chip.pins[HV43_GPIO_PA_CTX] == 0, "LNA receive is CTX=0");
    const std::vector<std::uint8_t> frame(21, 0x22);
    check(r.transmit(frame.data(), frame.size(), g), "transmit from LNA receive");
    check(chip.pins[HV43_GPIO_PA_CTX] == 1, "CTX=1 during transmit");
    check(service_until_event(r, chip).kind == hv43::ServiceEvent::Kind::tx_done, "TxDone");
    check(r.ctx_level() == 0 && r.state() == hv43::RadioState::receiving, "back to LNA receive after TxDone");
    // CTX went back to 0 only after a GetStatus confirmed standby.
    const long tx = chip.first_spi(hv43::sx::kSetTx);
    const long ctx_low = chip.first_pin(HV43_GPIO_PA_CTX, 0, static_cast<std::size_t>(tx));
    long status_between = -1;
    for (long i = tx; i < ctx_low; ++i) {
        const auto& e = chip.events[static_cast<std::size_t>(i)];
        if (e.kind == Event::Kind::spi && e.bytes[0] == hv43::sx::kGetStatus) status_between = i;
    }
    check(ctx_low > tx && status_between > tx, "standby confirmed between SetTx and CTX=0");

    check(r.set_lna(false) && r.ctx_level() == 1, "switch to bypass");
    check(r.set_lna(true) && r.ctx_level() == 0, "switch to the LNA");
    check(no_violations(chip), "CTX=0 never met DIO2=1");
}

void test_receive()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
    chip.inject_rx({'O', 'T', 'L', 'T', 1, 0, 0, 0, 7});
    auto event = r.service();
    check(event.kind == hv43::ServiceEvent::Kind::rx_frame, "frame received");
    check(r.rx_frame().bytes == 9 && r.rx_data()[0] == 'O' && r.rx_data()[8] == 7, "payload copied");
    check(r.rx_frame().packet_status[0] == 0x50 && r.rx_frame().packet_status[1] == 0x28 &&
              r.rx_frame().packet_status[2] == 0x52,
          "raw packet status kept");
    check(!r.rx_frame().lna, "received in bypass");
    check(r.state() == hv43::RadioState::receiving, "still receiving");
    chip.inject_rx({1, 2, 3}, hv43::sx::kIrqCrcErr);
    event = r.service();
    check(event.kind == hv43::ServiceEvent::Kind::rx_error, "CRC error reported, frame dropped");
    check(r.service().kind == hv43::ServiceEvent::Kind::none, "nothing pending afterwards");
    check(no_violations(chip), "rules kept");
}

std::vector<std::uint8_t> pattern(std::size_t bytes, std::uint8_t seed)
{
    std::vector<std::uint8_t> out(bytes);
    for (std::size_t i = 0; i < bytes; ++i) out[i] = static_cast<std::uint8_t>(seed + i * 7U);
    return out;
}

std::size_t largest_spi_frame(const FakeChip& chip)
{
    std::size_t largest = 0;
    for (const auto& e : chip.events) {
        if (e.kind == Event::Kind::spi && e.bytes.size() > largest) largest = e.bytes.size();
    }
    return largest;
}

// W-010: on board C a 163-byte frame from board A failed in one 166-byte
// ReadBuffer transaction ("txdata transfer > host maximum"). Every SPI frame
// must fit the 64-byte non-DMA host limit, and long frames must arrive intact.
void test_long_frames()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");

    const auto group = pattern(163, 0x31);
    std::size_t reads_before = chip.count_spi(hv43::sx::kReadBuffer);
    chip.inject_rx(group);
    check(r.service().kind == hv43::ServiceEvent::Kind::rx_frame, "163-byte frame received (board C, W-010)");
    check(r.rx_frame().bytes == 163 && std::memcmp(r.rx_data(), group.data(), group.size()) == 0,
          "163 bytes intact");
    check(chip.count_spi(hv43::sx::kReadBuffer) - reads_before == 3, "163 bytes read in 3 frames (61 + 61 + 41)");
    check(r.state() == hv43::RadioState::receiving, "still receiving after a long frame");

    // The longest frame, placed so that it wraps the 256-byte buffer.
    const auto full = pattern(255, 0x5A);
    chip.rx_start = 0xC0;
    reads_before = chip.count_spi(hv43::sx::kReadBuffer);
    chip.inject_rx(full);
    check(r.service().kind == hv43::ServiceEvent::Kind::rx_frame, "255-byte frame received");
    check(r.rx_frame().bytes == 255 && std::memcmp(r.rx_data(), full.data(), full.size()) == 0,
          "255 bytes intact across the buffer wrap");
    check(chip.count_spi(hv43::sx::kReadBuffer) - reads_before == 5, "255 bytes read in 5 frames");
    const Event* last_read = chip.last_spi(hv43::sx::kReadBuffer);
    check(last_read != nullptr && last_read->bytes[1] == static_cast<std::uint8_t>(0xC0 + 244) &&
              last_read->bytes.size() == 3 + 11,
          "the last ReadBuffer frame starts at the wrapped offset");

    hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
    for (const std::size_t bytes : {std::size_t{63}, std::size_t{200}, std::size_t{255}}) {
        const auto payload = pattern(bytes, static_cast<std::uint8_t>(bytes));
        const std::size_t writes_before = chip.count_spi(hv43::sx::kWriteBuffer);
        check(r.transmit(payload.data(), payload.size(), g), "long transmit accepted");
        check(r.state() == hv43::RadioState::transmitting, "long transmit started");
        check(!chip.tx_frames.empty() && chip.tx_frames.back() == payload, "the chip sends the whole payload intact");
        check(chip.count_spi(hv43::sx::kWriteBuffer) - writes_before == (bytes + 61) / 62,
              "WriteBuffer in frames of at most 62 data bytes");
        check(service_until_event(r, chip).kind == hv43::ServiceEvent::Kind::tx_done, "TxDone after a long frame");
    }
    check(largest_spi_frame(chip) == FakeChip::kSpiHostLimit, "the longest SPI frame is exactly 64 bytes");
    check(no_violations(chip), "no SPI frame over 64 bytes, BUSY waited before every frame");
}

void test_transmit_failures()
{
    {
        FakeChip chip;
        chip.tx_times_out = true;
        hv43::Hv43Radio r{chip};
        hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
        check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
        const std::uint8_t frame[4] = {1, 2, 3, 4};
        check(r.transmit(frame, sizeof(frame), g), "transmit");
        const auto event = service_until_event(r, chip);
        check(event.kind == hv43::ServiceEvent::Kind::tx_timeout, "chip timeout reported");
        check(r.state() == hv43::RadioState::receiving, "back to receive after a chip timeout");
        check(g.request(-8) == hv43::PowerRequest::step_too_large, "a timed-out transmit does not count");
        check(no_violations(chip), "rules kept");
    }
    {
        FakeChip chip;
        chip.tx_never_completes = true;
        hv43::Hv43Radio r{chip};
        hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
        check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
        const std::uint8_t frame[4] = {1, 2, 3, 4};
        check(r.transmit(frame, sizeof(frame), g), "transmit");
        const auto event = service_until_event(r, chip);
        check(event.kind == hv43::ServiceEvent::Kind::fault, "no TxDone within 500 ms is a fault");
        check(all_front_end_off(chip), "front end off and SX1262 in reset after the fault");
        const long csd_off = chip.first_pin(HV43_GPIO_PA_CSD, 0, static_cast<std::size_t>(chip.first_spi(hv43::sx::kSetTx)));
        const long ctx_off = chip.first_pin(HV43_GPIO_PA_CTX, 0, static_cast<std::size_t>(chip.first_spi(hv43::sx::kSetTx)));
        const long reset_off = chip.first_pin(HV43_GPIO_LORA_RST, 0, static_cast<std::size_t>(chip.first_spi(hv43::sx::kSetTx)));
        const long vfem_off = chip.first_pin(HV43_GPIO_VFEM_CTRL, 0, static_cast<std::size_t>(chip.first_spi(hv43::sx::kSetTx)));
        check(csd_off >= 0 && csd_off < reset_off && reset_off < ctx_off && ctx_off < vfem_off,
              "fault path: CSD (shutdown), reset (DIO2 drops), CTX, then Vfem");
        check(no_violations(chip), "the fault path keeps the rules, CTX=0 after DIO2 dropped");
        check(!r.transmit(frame, sizeof(frame), g), "no transmit after a fault");
        r.stop();
        check(r.state() == hv43::RadioState::off && all_front_end_off(chip), "stop after a fault: off, pins low");
        chip.tx_never_completes = false;
        check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "a new start after the fault");
        check(no_violations(chip), "rules kept through fault and restart");
    }
    {
        FakeChip chip;
        hv43::Hv43Radio r{chip};
        hv43::TxPowerGovernor g{hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile())};
        const std::uint8_t frame[4] = {1, 2, 3, 4};
        check(!r.transmit(frame, sizeof(frame), g), "no transmit before start");
        check(chip.events.empty(), "nothing touched");
        check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
        check(!r.transmit(frame, 0, g) && r.error() == hv43::RadioError::payload_size, "empty frame refused");
        std::uint8_t big[256]{};
        check(!r.transmit(big, sizeof(big), g), "256 bytes refused");
        check(chip.count_spi(hv43::sx::kSetTx) == 0, "no SetTx for refused frames");
    }
}

void test_stop()
{
    FakeChip chip;
    hv43::Hv43Radio r{chip};
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start");
    const std::size_t from = chip.events.size();
    r.stop();
    check(r.state() == hv43::RadioState::off, "off after stop");
    check(all_front_end_off(chip), "front end off and SX1262 in reset after stop");
    const long standby = chip.first_spi(hv43::sx::kSetStandby, from);
    const long ctx = chip.first_pin(HV43_GPIO_PA_CTX, 0, from);
    const long csd = chip.first_pin(HV43_GPIO_PA_CSD, 0, from);
    const long vfem = chip.first_pin(HV43_GPIO_VFEM_CTRL, 0, from);
    const long reset = chip.first_pin(HV43_GPIO_LORA_RST, 0, from);
    check(standby >= 0 && standby < ctx && ctx < csd && csd < vfem && vfem < reset,
          "stop order: standby, CTX, CSD, Vfem, reset");
    check(no_violations(chip), "rules kept");
    check(r.start(hv43::BoardIdentity::heltec_v43, bench_profile(), false), "start again after stop");
}

void test_helpers()
{
    check(hv43::sx::frequency_steps(925'100'000) == 0x39D19999U, "925.1 MHz in PLL steps");
    check(hv43::sx::frequency_steps(915'000'000) == 0x39300000U, "915.0 MHz in PLL steps");
    check(hv43::Hv43Radio::sync_word_msb(0x12) == 0x14 && hv43::Hv43Radio::sync_word_lsb(0x12) == 0x24,
          "sync word 0x12 is the private network 0x1424");
    check(hv43::Hv43Radio::sync_word_msb(0x34) == 0x34 && hv43::Hv43Radio::sync_word_lsb(0x34) == 0x44,
          "sync word 0x34 is the public network 0x3444");
    check(hv43::sx::chip_mode(0x22) == hv43::sx::kModeStandbyRc && !hv43::sx::command_failed(0x22),
          "status decode");
    check(hv43::sx::command_failed(0x2A), "status 0x2A is a failed command");
    check(hv43::within_cap(hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile()), -3) &&
              !hv43::within_cap(hv43::power_cap(hv43::BoardIdentity::heltec_v43, bench_profile()), -2),
          "within_cap edge");
}

}  // namespace

int main()
{
    test_power_cap_table();
    test_governor_rules();
    test_board_identification();
    test_start_sequence();
    test_start_refusals();
    test_transmit_and_step_up();
    test_driver_keeps_first_transmit_and_steps();
    test_lna_receive_and_transmit();
    test_receive();
    test_long_frames();
    test_transmit_failures();
    test_stop();
    test_helpers();
    if (failures != 0) {
        std::printf("heltec_v43_radio_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("heltec_v43_radio_tests: PASS\n");
    return 0;
}
