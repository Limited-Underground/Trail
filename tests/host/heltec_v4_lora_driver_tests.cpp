// Host tests for the product SX1262 transport (firmware/targets/heltec_v4_bench/
// main/heltec_v4_lora.cpp), built against tests/host/heltec_v4_lora_stubs.
// Covers the F5 R1 review findings F2 to F5 (REVIEW-F5-R1.md). F1 (bounded
// RadioLib BUSY waits) is a build-graph property checked by the bench target
// admission test, not here.
//
// D-371: built once per board (OPENTRAIL_BOARD_HELTEC_V43 0 and 1). The
// shared groups run on both; the board groups at the end check the board
// selection, the board check, the transmit setting and, on V4.3, the KCT8103L
// front-end sequence.
// D-396: also built for the ThinkNode G3; every shared group runs there too.

#include <array>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "heltec_board_selection.hpp"
#include "heltec_v4_lora.hpp"
#include "kct8103l_front_end.hpp"
#include "opentrail/lora_airtime.hpp"

using opentrail::target::heltec_v4_bench::HeltecBoard;
using opentrail::target::heltec_v4_bench::HeltecV4Lora;
using opentrail::target::heltec_v4_bench::kBuiltBoard;
using opentrail::target::heltec_v43::BoardIdentity;
using opentrail::radio::RadioError;
using opentrail::radio::RadioState;
namespace mock = radio_mock;
namespace security = opentrail::security;

namespace {
constexpr bool kV43 = kBuiltBoard == HeltecBoard::v4_3;
constexpr bool kG3 = kBuiltBoard == HeltecBoard::thinknode_g3;
// What the board probe reports on the board this image is built for.
constexpr BoardIdentity kOwnBoard = kV43 ? BoardIdentity::heltec_v43 : BoardIdentity::unidentified;
// G3 builds: the memory check (8 MB flash, 8 MB PSRAM) found a G3.
constexpr bool kOwnMemory = kG3;
// V4.3: Vfem and CSD settle 1 ms each when the front end comes on.
constexpr std::int64_t kStartSettleUs = kV43 ? 2'000 : 0;
int failures = 0;
#define EXPECT(condition)                                                  \
    do {                                                                   \
        if (!(condition)) {                                                \
            ++failures;                                                    \
            std::cerr << "FAIL line " << __LINE__ << ": " #condition "\n"; \
        }                                                                  \
    } while (false)

class TestRandom final : public security::SecureRandomSource {
public:
    std::uint32_t value{0};
    unsigned fills{0};
    bool ready{true};

    security::EntropyState state() const override {
        return ready ? security::EntropyState::ready : security::EntropyState::not_ready;
    }

    security::RandomFillResult fill(std::uint8_t* output, std::size_t size) override {
        ++fills;
        EXPECT(size == sizeof(value));
        if (!ready) return {security::RandomFillError::entropy_not_ready, 0};
        std::memcpy(output, &value, size);
        return {security::RandomFillError::none, size};
    }
};

TestRandom g_random;
bool g_allowed = true;
bool permission(void*) { return g_allowed; }

void begin(HeltecV4Lora& d) {
    g_allowed = true;
    g_random = {};
    d.set_transmit_permission(&permission, nullptr);
    d.set_board_check(kOwnBoard, kOwnMemory);
    EXPECT(d.start() && d.running() && mock::chip_mode == mock::Mode::rx);
}
void queue(HeltecV4Lora& d) {
    const std::array<std::uint8_t, 3> bytes{1, 2, 3};
    EXPECT(d.send({bytes.data(), bytes.size()}, 0).accepted());
}
bool take(HeltecV4Lora& d) {
    std::array<std::uint8_t, 255> buf{};
    return d.receive({buf.data(), buf.size()}).has_frame();
}

void poll(HeltecV4Lora& d, std::uint64_t now_ms) {
    d.service(now_ms);
    d.launch_queued(now_ms);
}

void test_active_bench_profile() {
    mock::reset();
    HeltecV4Lora driver{g_random};
    begin(driver);
    const auto& config = mock::begin_settings;
    EXPECT(config.frequency_mhz == 925.1F && config.bandwidth_khz == 500.0F);
    EXPECT(config.sf == 7 && config.cr == 5 && config.sync_word == 0x12);
    EXPECT(config.power_dbm == (kV43 ? -5 : 2) && config.preamble == 8);
    EXPECT(config.tcxo_voltage == (kBuiltBoard == HeltecBoard::thinknode_g3 ? 3.0F : 1.8F) &&
           !config.use_regulator_ldo);
    EXPECT(mock::count("header") == 1 && mock::crc_bytes == 2 && !mock::ldro_enabled);

    // A legacy board and the configured receiver have disjoint nominal passbands.
    constexpr float legacy_upper_edge_mhz = 915.0F + 0.125F / 2.0F;
    EXPECT(config.frequency_mhz - config.bandwidth_khz / 2000.0F > legacy_upper_edge_mhz);

    const opentrail::radio::LoRaAirtimeSettings airtime{
        static_cast<std::uint32_t>(config.bandwidth_khz * 1000),
        static_cast<std::uint16_t>(config.preamble), static_cast<std::uint8_t>(config.sf),
        static_cast<std::uint8_t>(config.cr), mock::count("header") == 1,
        mock::crc_bytes == 2, mock::ldro_enabled,
    };
    EXPECT(opentrail::radio::calculate_lora_airtime(airtime, 21).airtime_us == 14'144);
    EXPECT(opentrail::radio::calculate_lora_airtime(airtime, 70).airtime_us == 32'064);
    EXPECT(opentrail::radio::calculate_lora_airtime(airtime, 194).airtime_us == 76'864);
    EXPECT(opentrail::radio::calculate_lora_airtime(airtime, 236).airtime_us == 92'224);
    EXPECT(opentrail::radio::calculate_lora_airtime(airtime, 255).airtime_us == 99'904);

    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    driver.service(101);
    std::array<std::uint8_t, 255> frame{};
    const auto received = driver.receive({frame.data(), frame.size()});
    EXPECT(received.has_frame() && received.metadata.frequency_valid);
    EXPECT(received.metadata.frequency_hz == 925'100'000);
}

void test_normal_tx_and_rx() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    poll(d, 100);
    EXPECT(mock::count("start_tx") == 1 && mock::chip_mode == mock::Mode::tx);
    mock::irq = RADIOLIB_SX126X_IRQ_TX_DONE;
    poll(d, 400);
    EXPECT(d.counters().tx_completed == 1 && mock::chip_mode == mock::Mode::rx);
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    poll(d, 500);
    EXPECT(d.counters().rx_frames == 1 && mock::chip_mode == mock::Mode::rx);
    std::array<std::uint8_t, 255> buf{};
    const auto got = d.receive({buf.data(), buf.size()});
    EXPECT(got.has_frame() && got.received_bytes == 3 && buf[0] == 7);
    // Packet status {0xA0, 0xFC, 0xB4}: RSSI -80 dBm, SNR -1 dB.
    EXPECT(got.metadata.rssi_dbm == -80 && got.metadata.snr_db_quarter == -4);
    EXPECT(d.last_packet_status()[0] == 0xA0 && d.last_packet_status()[2] == 0xB4);
}

// I-063: even an already-queued send waits for the app to take the frame.
void test_rx_before_tx() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    d.service(100);
    EXPECT(d.counters().rx_frames == 1 && mock::count("start_tx") == 0);
    d.launch_queued(100);
    EXPECT(mock::count("start_cad") == 0 && take(d));
    d.launch_queued(100);
    EXPECT(mock::count("start_tx") == 1);

    // RX_DONE can latch after the service phase. Standby preserves the IRQ,
    // so the launch phase saves the frame and defers CAD until app pickup.
    mock::reset(); HeltecV4Lora e{g_random}; begin(e);
    queue(e);
    mock::callback = [](const std::string& call) {
        if (call == "standby")
            mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    };
    poll(e, 100);
    mock::callback = {};
    EXPECT(mock::count("standby") == 1 && mock::count("start_cad") == 0);
    EXPECT(e.counters().rx_frames == 1 && mock::chip_mode == mock::Mode::rx);
    EXPECT(take(e));
    poll(e, 200);
    EXPECT(mock::count("start_tx") == 1);

    // A full receive slot still counts a subsequent frame as dropped.
    mock::reset(); HeltecV4Lora f{g_random}; begin(f);
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    f.service(50);
    queue(f);
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    poll(f, 100);
    EXPECT(f.counters().rx_frames == 1 && f.counters().rx_dropped == 1);
    EXPECT(mock::count("start_cad") == 0 && take(f));
}

void test_busy_then_clear() {
    for (std::uint32_t draw = 0; draw < 3; ++draw) {
        mock::reset(); HeltecV4Lora d{g_random}; begin(d);
        queue(d);
        g_random.value = draw;
        mock::cad_result = RADIOLIB_LORA_DETECTED;
        poll(d, 100);
        EXPECT(g_random.fills == 1 && mock::measured_bytes == 3);
        EXPECT(mock::count("start_cad") == 1 && d.counters().tx_attempts == 0);
        EXPECT(d.status().transmit_queue_depth == 1 && mock::chip_mode == mock::Mode::rx);

        // The frame can be received and delivered during the backoff.
        mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
        d.service(101);
        EXPECT(take(d));
        const auto retry_ms = 100 + (mock::airtime_us * (draw + 1) + 999) / 1000;
        mock::cad_result = RADIOLIB_CHANNEL_FREE;
        poll(d, retry_ms - 1);
        EXPECT(mock::count("start_cad") == 1 && mock::count("start_tx") == 0);
        poll(d, retry_ms);
        EXPECT(mock::count("start_cad") == 2 && mock::count("start_tx") == 1);
        EXPECT(d.counters().tx_prelaunch_dropped == 0);
        EXPECT(mock::transmitted_bytes == 3 && mock::transmitted[0] == 1 &&
               mock::transmitted[1] == 2 && mock::transmitted[2] == 3);
    }
}

void test_always_busy() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    mock::cad_result = RADIOLIB_LORA_DETECTED;
    for (unsigned i = 0; i < 4; ++i) poll(d, 100 + i * 32);
    EXPECT(g_random.fills == 3 && mock::count("start_cad") == 4);
    EXPECT(d.counters().tx_busy_dropped == 1 && d.counters().tx_attempts == 0);
    EXPECT(d.counters().tx_prelaunch_dropped == 1);
    EXPECT(d.status().transmit_queue_depth == 0 && mock::chip_mode == mock::Mode::rx);
    poll(d, 300);
    EXPECT(mock::count("start_cad") == 4 && d.counters().tx_prelaunch_dropped == 1);

    // Accepting a new frame starts its own retry budget.
    queue(d);
    poll(d, 400);
    EXPECT(g_random.fills == 4 && d.status().transmit_queue_depth == 1);
    g_random.ready = false;
    poll(d, 432);
    EXPECT(d.counters().tx_busy_dropped == 2 && d.status().transmit_queue_depth == 0);
    EXPECT(d.counters().tx_prelaunch_dropped == 2);
    EXPECT(mock::count("start_tx") == 0);
}

void test_missing_cad_completion() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    mock::cad_done = false;
    poll(d, 100);
    EXPECT(mock::now_us == 130000 + kStartSettleUs && !d.running());
    EXPECT(d.status().state == RadioState::fault && mock::count("start_tx") == 0);
    EXPECT(mock::count("cad_result") == 0 && d.counters().tx_prelaunch_dropped == 1);
}

// I-512: the channel's noise is read only while receiving with no packet
// waiting, at most every kNoiseMs, and not right after a packet or a
// transmission.
void test_noise_readings() {
    constexpr auto every = HeltecV4Lora::kNoiseMs;
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    mock::noise_raw = 0xBE;  // -95 dBm
    d.service(500);
    EXPECT(mock::count("noise") == 0);  // off unless a bench build asks
    d.measure_noise(true);
    d.service(1000);
    d.service(1000 + every - 1);
    EXPECT(mock::count("noise") == 1);
    mock::noise_raw = 0x96;  // -75 dBm
    d.service(1000 + every);
    d.service(1000 + 2 * every);
    const auto read = d.take_noise();
    EXPECT(read.count == 3 && read.lowest_dbm == -95 && read.median_dbm == -75);
    EXPECT(d.take_noise().count == 0);
    // A waiting packet is taken instead, and the next reading waits.
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
    d.service(5000);
    EXPECT(take(d) && mock::count("noise") == 3);
    d.service(5000 + every - 1);
    EXPECT(mock::count("noise") == 3);
    // None during a transmission.
    queue(d);
    d.launch_queued(6000);
    d.service(6000);
    d.service(6000 + every);
    EXPECT(mock::count("start_tx") == 1 && mock::count("noise") == 3);
    mock::irq = RADIOLIB_SX126X_IRQ_TX_DONE;
    d.service(6300);
    mock::irq = 0;
    d.service(6301);
    EXPECT(mock::count("noise") == 3);
    d.service(6300 + every);
    EXPECT(mock::count("noise") == 4 && d.running());
}

// F3: RadioLib's rule; a header error is fatal only without a valid header.
void test_header_rule() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID |
                RADIOLIB_SX126X_IRQ_HEADER_ERR;
    d.service(100);
    EXPECT(d.counters().rx_frames == 1 && d.counters().rx_errors == 0 && take(d));
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_ERR;
    d.service(200);
    EXPECT(d.counters().rx_frames == 1 && d.counters().rx_errors == 1);
    mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID |
                RADIOLIB_SX126X_IRQ_CRC_ERR;
    d.service(300);
    EXPECT(d.counters().rx_errors == 2 && d.running() && mock::chip_mode == mock::Mode::rx);
}

// F4: the grant is asked at launch; a frame queued while permitted is not sent
// after permission is lost, and no grant at all means no transmission.
void test_permission_at_launch() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    g_allowed = false;
    poll(d, 100);
    EXPECT(mock::count("start_tx") == 0 && d.counters().tx_refused == 1);
    EXPECT(d.counters().tx_prelaunch_dropped == 1);
    EXPECT(d.running() && mock::chip_mode == mock::Mode::rx);
    g_allowed = true;
    queue(d);
    poll(d, 200);
    EXPECT(mock::count("start_tx") == 1);
    mock::reset(); HeltecV4Lora none{g_random};
    none.set_board_check(kOwnBoard, kOwnMemory);
    EXPECT(none.start());  // no permission set
    queue(none);
    poll(none, 100);
    EXPECT(mock::count("start_tx") == 0 && none.counters().tx_refused == 1);

    // Permission can be withdrawn during the scan, after the first check.
    mock::reset(); HeltecV4Lora late{g_random}; begin(late);
    queue(late);
    mock::callback = [](const std::string& call) {
        if (call == "cad_result") g_allowed = false;
    };
    poll(late, 100);
    EXPECT(mock::count("start_cad") == 1 && mock::count("start_tx") == 0);
    EXPECT(late.counters().tx_refused == 1 && mock::chip_mode == mock::Mode::rx);
    EXPECT(late.counters().tx_prelaunch_dropped == 1);

    mock::reset(); HeltecV4Lora deferred{g_random}; begin(deferred);
    queue(deferred);
    mock::cad_result = RADIOLIB_LORA_DETECTED;
    poll(deferred, 100);
    g_allowed = false;
    poll(deferred, 101);
    EXPECT(mock::count("start_cad") == 1 && mock::count("start_tx") == 0);
    EXPECT(deferred.counters().tx_refused == 1 && deferred.status().transmit_queue_depth == 0);
}

// F5: a TX_DONE serviced late is a completion; only a missing completion past
// the limit is a fault.
void test_late_completion() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    poll(d, 100);
    mock::irq = RADIOLIB_SX126X_IRQ_TX_DONE;
    poll(d, 2100);
    EXPECT(d.running() && d.counters().tx_completed == 1 && mock::chip_mode == mock::Mode::rx);
    mock::reset(); HeltecV4Lora e{g_random}; begin(e);
    queue(e);
    poll(e, 100);
    poll(e, 2099);
    EXPECT(e.running());
    poll(e, 2100);
    EXPECT(!e.running() && e.status().state == RadioState::fault && e.counters().tx_completed == 0);
    EXPECT(e.counters().tx_prelaunch_dropped == 0);
    // A TX timeout flag is a fault at any time.
    mock::reset(); HeltecV4Lora f{g_random}; begin(f);
    queue(f);
    poll(f, 100);
    mock::irq = RADIOLIB_SX126X_IRQ_TIMEOUT;
    poll(f, 200);
    EXPECT(!f.running() && f.status().state == RadioState::fault);
}

void test_discard_retires_only_unlaunched_queue_entry() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    d.discard_queued();
    d.discard_queued();
    poll(d, 100);
    EXPECT(d.counters().tx_prelaunch_dropped == 1 && mock::count("start_tx") == 0);
    EXPECT(d.running() && mock::chip_mode == mock::Mode::rx);

    queue(d);
    poll(d, 200);
    d.discard_queued();
    EXPECT(d.counters().tx_prelaunch_dropped == 1 && mock::count("start_tx") == 1);
    EXPECT(mock::chip_mode == mock::Mode::tx);
}

// A failed command latches a fault, lowers the front end and issues no further SPI.
void test_command_failures() {
    for (const char* site : {"start_tx", "irq", "rx_length", "rx_data", "packet_status",
                             "finish_rx", "noise", "standby", "finish_tx", "start_cad", "cad_result"}) {
        mock::reset(); HeltecV4Lora d{g_random}; begin(d);
        const std::string s(site);
        if (s == "start_tx" || s == "standby" || s == "start_cad" || s == "cad_result") {
            queue(d);
        } else if (s == "finish_tx") {
            queue(d); poll(d, 50); mock::irq = RADIOLIB_SX126X_IRQ_TX_DONE;
        } else if (s != "noise") {
            mock::irq = RADIOLIB_SX126X_IRQ_RX_DONE | RADIOLIB_SX126X_IRQ_HEADER_VALID;
        }
        d.measure_noise(true);
        mock::fault = s;
        poll(d, 100);
        EXPECT(!d.running() && d.status().state == RadioState::fault);
        const bool prelaunch_fault = s == "standby" || s == "start_cad" || s == "cad_result";
        EXPECT(d.counters().tx_prelaunch_dropped == (prelaunch_fault ? 1U : 0U));
        EXPECT(mock::gpio[7] == 0 && mock::gpio[2] == 0 && mock::gpio[46] == 0 && mock::gpio[45] == 0);
        const auto calls = mock::calls.size();
        poll(d, 200);
        EXPECT(mock::calls.size() == calls);
        if (failures != 0) { std::cerr << "  at site " << site << "\n"; break; }
    }
}

// ---------------------------------------------------------------------------
// D-371: board selection, board check and transmit setting (both builds)
// ---------------------------------------------------------------------------

using opentrail::target::heltec_v4_bench::bench_tx_dbm;
using opentrail::target::heltec_v4_bench::board_name;
using opentrail::target::heltec_v4_bench::radio_allowed;
using opentrail::target::heltec_v4_bench::tx_dbm_allowed;

void test_board_selection() {
    // The transmit settings per board: V4.3 -9 to -5 only (-4 and up wait for
    // the owner bench, I-243); V4.2 its own setting only. Neither takes the other's.
    for (int dbm = -12; dbm <= 24; ++dbm) {
        EXPECT(tx_dbm_allowed(HeltecBoard::v4_3, dbm) == (dbm >= -9 && dbm <= -5));
        EXPECT(tx_dbm_allowed(HeltecBoard::v4_2, dbm) == (dbm == 2));
    }
    EXPECT(bench_tx_dbm(HeltecBoard::v4_3) == -5 && bench_tx_dbm(HeltecBoard::v4_2) == 2);
    EXPECT(opentrail::target::heltec_v4_bench::kV43TestedCapDbm == -5);
    // The radio runs only on the board the image is built for.
    EXPECT(radio_allowed(HeltecBoard::v4_3, BoardIdentity::heltec_v43));
    EXPECT(!radio_allowed(HeltecBoard::v4_3, BoardIdentity::unidentified));
    EXPECT(radio_allowed(HeltecBoard::v4_2, BoardIdentity::unidentified));
    EXPECT(!radio_allowed(HeltecBoard::v4_2, BoardIdentity::heltec_v43));
    EXPECT(std::strcmp(board_name(HeltecBoard::v4_3), "heltec-v4.3") == 0);
    EXPECT(std::strcmp(board_name(HeltecBoard::v4_2), "heltec-v4.2") == 0);
    EXPECT(std::strcmp(board_name(kBuiltBoard), kG3 ? "thinknode-g3" : kV43 ? "heltec-v4.3" : "heltec-v4.2") == 0);

    // D-396: the G3 transmits at 2 dBm only; its radio runs only on a board
    // with the G3's memory, never by the probe.
    using opentrail::target::heltec_v4_bench::g3_memory_matches;
    for (int dbm = -12; dbm <= 24; ++dbm) EXPECT(tx_dbm_allowed(HeltecBoard::thinknode_g3, dbm) == (dbm == 2));
    EXPECT(bench_tx_dbm(HeltecBoard::thinknode_g3) == 2);
    EXPECT(std::strcmp(board_name(HeltecBoard::thinknode_g3), "thinknode-g3") == 0);
    EXPECT(radio_allowed(HeltecBoard::thinknode_g3, BoardIdentity::unidentified, true));
    EXPECT(!radio_allowed(HeltecBoard::thinknode_g3, BoardIdentity::unidentified, false));
    EXPECT(!radio_allowed(HeltecBoard::thinknode_g3, BoardIdentity::heltec_v43, true));
    constexpr std::uint32_t mb = 1024U * 1024U;
    EXPECT(g3_memory_matches(8 * mb, 8 * mb));
    EXPECT(!g3_memory_matches(16 * mb, 2 * mb));  // a Heltec V4
    EXPECT(!g3_memory_matches(8 * mb, 0) && !g3_memory_matches(4 * mb, 8 * mb) && !g3_memory_matches(0, 0));
    // The memory flag never changes a Heltec result.
    EXPECT(radio_allowed(HeltecBoard::v4_2, BoardIdentity::unidentified, true));
    EXPECT(!radio_allowed(HeltecBoard::v4_3, BoardIdentity::unidentified, true));
    // ot_state: the same size on every board, below 8 MB on the G3.
    using opentrail::target::heltec_v4_bench::state_partition;
    EXPECT(state_partition(HeltecBoard::v4_2).address == 0xf00000 && state_partition(HeltecBoard::v4_3).address == 0xf00000);
    EXPECT(state_partition(HeltecBoard::thinknode_g3).address == 0x700000);
    EXPECT(state_partition(HeltecBoard::thinknode_g3).bytes == state_partition(HeltecBoard::v4_2).bytes);
}

// No board check, or a board check that found the other board: start() is
// refused before any pin or SPI activity.
void test_board_check_refusal() {
    constexpr BoardIdentity kOtherBoard = kV43 ? BoardIdentity::unidentified : BoardIdentity::heltec_v43;
    for (int check = 0; check < (kG3 ? 3 : 2); ++check) {
        mock::reset();
        HeltecV4Lora d{g_random};
        d.set_transmit_permission(&permission, nullptr);
        if (check == 1) d.set_board_check(kOtherBoard, kOwnMemory);
        // G3: the probe value it never sees, with the right memory, is refused
        // above; here the right identity with other memory (a Heltec V4).
        if (check == 2) d.set_board_check(kOwnBoard, false);
        EXPECT(!d.board_check_passed());
        EXPECT(!d.start() && !d.running());
        EXPECT(mock::calls.empty() && mock::gpio_writes.empty());
        EXPECT(d.status().last_error == RadioError::not_ready && d.status().state == RadioState::offline);
    }
    mock::reset();
    HeltecV4Lora d{g_random};
    d.set_board_check(kOwnBoard, kOwnMemory);
    EXPECT(d.board_check_passed() && d.start() && d.running());
}

// ---------------------------------------------------------------------------
// D-396: ThinkNode G3
// ---------------------------------------------------------------------------

// The G3 wiring reaches the HAL and RadioLib, the RF switch table switches
// the LR1262 VDD_SW (GPIO45) on in receive and transmit and off in standby,
// and no other pin is ever written (none of the Heltec front-end pins).
void test_g3_pins_and_switch() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    EXPECT((mock::hal_pins == std::array<int, 3>{42, 41, 40}));
    EXPECT((mock::module_pins == std::array<std::uint32_t, 4>{39, 15, 21, 47}));
    EXPECT(mock::count("table") == 1 && mock::table_first_pin == 45);
    EXPECT((mock::table_first_levels == std::array<int, 3>{0, 1, 1}));
    EXPECT(mock::begin_settings.tcxo_voltage == 3.0F);  // the factory firmware's setting (OT-0694)
    for (const auto& w : mock::gpio_writes) EXPECT(w.pin == 45);
    d.stop();
    EXPECT(mock::gpio[45] == 0);
    for (const auto& w : mock::gpio_writes) EXPECT(w.pin == 45);
}

// V4.2: the GC1109 table on GPIO 7, 2, 46, as before; GPIO 5 never written.
void test_v42_front_end() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    EXPECT(mock::count("table") == 1);
    for (const auto& w : mock::gpio_writes) EXPECT(w.pin == 7 || w.pin == 2 || w.pin == 46);
}

// ---------------------------------------------------------------------------
// V4.3 KCT8103L front end (W-009 sequence)
// ---------------------------------------------------------------------------

constexpr int kVfem = 7, kCsd = 2, kCtx = 5, kRst = 12;

std::vector<std::pair<int, int>> writes_from(std::size_t first) {
    std::vector<std::pair<int, int>> out;
    for (std::size_t i = first; i < mock::gpio_writes.size(); ++i)
        out.emplace_back(mock::gpio_writes[i].pin, mock::gpio_writes[i].level);
    return out;
}
std::size_t index_of(const std::string& call, std::size_t from = 0) {
    for (std::size_t i = from; i < mock::calls.size(); ++i) if (mock::calls[i] == call) return i;
    return mock::calls.size();
}
// The KCT8103L rules over every pin write of a scenario: GPIO46 and any
// other pin never written; CTX never driven 0 while the SX1262 transmits.
void check_front_end_rules() {
    for (const auto& w : mock::gpio_writes) {
        EXPECT(w.pin == kVfem || w.pin == kCsd || w.pin == kCtx || w.pin == kRst);
        EXPECT(!(w.pin == kCtx && w.level == 0 && w.chip == mock::Mode::tx));
    }
}

void test_v43_start_sequence() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    EXPECT(mock::count("table") == 0);  // no RadioLib switch table on V4.3
    // Hold before begin: CSD, CTX, Vfem low.
    const auto begin_at = index_of("begin");
    EXPECT(index_of("gpio_2") < begin_at && index_of("gpio_5") < begin_at && index_of("gpio_7") < begin_at);
    const auto w = writes_from(0);
    EXPECT(w.size() == 5);
    if (w.size() == 5) {
        EXPECT(w[0] == std::make_pair(kCsd, 0) && w[1] == std::make_pair(kCtx, 0) &&
               w[2] == std::make_pair(kVfem, 0));
        // After begin and a confirmed standby: Vfem, 1 ms, CSD, 1 ms; CTX stays 0.
        EXPECT(w[3] == std::make_pair(kVfem, 1) && w[4] == std::make_pair(kCsd, 1));
    }
    const auto status_at = index_of("get_status", begin_at);
    const auto vfem_on = index_of("gpio_7", index_of("ldro"));
    EXPECT(status_at < vfem_on && index_of("delay_1000", vfem_on) < index_of("gpio_2", vfem_on));
    EXPECT(index_of("delay_1000", index_of("gpio_2", vfem_on)) < index_of("start_rx"));
    EXPECT(mock::gpio[kCtx] == 0 && mock::gpio[kCsd] == 1 && mock::gpio[kVfem] == 1);
    check_front_end_rules();
}

void test_v43_transmit_sequence() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    const auto before = mock::gpio_writes.size();
    queue(d);
    poll(d, 100);
    // CTX = 1, 2 ms, then SetTx.
    const auto ctx_high = index_of("gpio_5", index_of("cad_result"));
    EXPECT(ctx_high < index_of("delay_2000", ctx_high) && index_of("delay_2000", ctx_high) < index_of("start_tx"));
    EXPECT(mock::gpio[kCtx] == 1 && mock::chip_mode == mock::Mode::tx);
    mock::irq = RADIOLIB_SX126X_IRQ_TX_DONE;
    poll(d, 400);
    // CTX = 0 only after finish (standby) and a GetStatus that reports standby.
    const auto finish = index_of("finish_tx");
    const auto status = index_of("get_status", finish);
    const auto ctx_low = index_of("gpio_5", finish);
    EXPECT(finish < status && status < ctx_low && ctx_low < index_of("start_rx", finish));
    EXPECT(writes_from(before) == (std::vector<std::pair<int, int>>{{kCtx, 1}, {kCtx, 0}}));
    EXPECT(d.counters().tx_completed == 1 && d.running() && mock::chip_mode == mock::Mode::rx);
    EXPECT(mock::gpio[kCtx] == 0 && mock::gpio[kCsd] == 1 && mock::gpio[kVfem] == 1);
    // CAD busy: CTX untouched until the launch.
    mock::cad_result = RADIOLIB_LORA_DETECTED;
    const auto busy_before = mock::gpio_writes.size();
    queue(d);
    poll(d, 1000);
    EXPECT(mock::gpio_writes.size() == busy_before && d.status().transmit_queue_depth == 1);
    check_front_end_rules();
}

void test_v43_standby_not_confirmed() {
    // After a transmit: the chip does not report standby, so CTX stays 1 and
    // the radio faults in the fault order (CSD, reset, CTX, Vfem).
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    queue(d);
    poll(d, 100);
    const auto before = mock::gpio_writes.size();
    mock::status_override = 0x6 << 4;  // still TX
    mock::irq = RADIOLIB_SX126X_IRQ_TX_DONE;
    poll(d, 400);
    EXPECT(!d.running() && d.status().state == RadioState::fault && d.counters().tx_completed == 0);
    EXPECT(writes_from(before) ==
           (std::vector<std::pair<int, int>>{{kCsd, 0}, {kRst, 0}, {kCtx, 0}, {kVfem, 0}}));
    // At start: no confirmed standby, so the front end never gets power.
    mock::reset();
    HeltecV4Lora e{g_random};
    e.set_board_check(kOwnBoard);
    mock::status_override = 0x5 << 4;  // reports RX
    EXPECT(!e.start() && !e.running() && e.status().state == RadioState::fault);
    for (const auto& w : mock::gpio_writes) EXPECT(!(w.level == 1));
    // BUSY stuck high: no status, same refusal.
    mock::reset();
    HeltecV4Lora f{g_random};
    f.set_board_check(kOwnBoard);
    mock::busy_stuck = true;
    EXPECT(!f.start() && mock::status_reads == 0);
    for (const auto& w : mock::gpio_writes) EXPECT(!(w.level == 1));
    // A transmit timeout: fault order, CTX low only after the reset.
    mock::reset(); HeltecV4Lora g{g_random}; begin(g);
    queue(g);
    poll(g, 100);
    const auto timeout_before = mock::gpio_writes.size();
    mock::irq = RADIOLIB_SX126X_IRQ_TIMEOUT;
    poll(g, 200);
    EXPECT(writes_from(timeout_before) ==
           (std::vector<std::pair<int, int>>{{kCsd, 0}, {kRst, 0}, {kCtx, 0}, {kVfem, 0}}));
    check_front_end_rules();
}

void test_v43_stop() {
    mock::reset(); HeltecV4Lora d{g_random}; begin(d);
    const auto before = mock::gpio_writes.size();
    d.stop();
    EXPECT(writes_from(before) == (std::vector<std::pair<int, int>>{{kCtx, 0}, {kCsd, 0}, {kVfem, 0}}));
    EXPECT(!d.running());
    check_front_end_rules();
}

// The front-end class on its own: every refusal.
class RecordingPort final : public opentrail::target::heltec_v4_bench::FrontEndPort {
public:
    std::vector<std::pair<int, int>> writes;
    std::uint32_t waited{0};
    void write_pin(int gpio, int level) override { writes.emplace_back(gpio, level); }
    void delay_us(std::uint32_t us) override { waited += us; }
};

void test_front_end_rules() {
    using opentrail::target::heltec_v4_bench::Kct8103lFrontEnd;
    RecordingPort port;
    Kct8103lFrontEnd fe{port};
    fe.hold();
    EXPECT(!fe.prepare_transmit());               // off: no CTX
    EXPECT(!fe.power_on(false));                  // no confirmed standby: no supply
    EXPECT(port.writes.size() == 3);
    EXPECT(fe.power_on(true) && fe.state() == Kct8103lFrontEnd::State::receive && port.waited == 2'000);
    EXPECT(!fe.power_on(true));                   // only from off
    EXPECT(!fe.receive_after_transmit(true));     // nothing to return from
    EXPECT(fe.prepare_transmit() && fe.ctx() == 1 && port.waited == 4'000);
    const auto writes = port.writes.size();
    EXPECT(!fe.receive_after_transmit(false) && fe.ctx() == 1 && port.writes.size() == writes);
    EXPECT(fe.receive_after_transmit(true) && fe.ctx() == 0);
    fe.off(false);  // unconfirmed: the fault order
    EXPECT((std::vector<std::pair<int, int>>(port.writes.end() - 4, port.writes.end())) ==
           (std::vector<std::pair<int, int>>{{kCsd, 0}, {kRst, 0}, {kCtx, 0}, {kVfem, 0}}));
    EXPECT(fe.state() == Kct8103lFrontEnd::State::off);
    for (const auto& w : port.writes) EXPECT(w.first != 46);
}
}  // namespace

#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
namespace diag = opentrail::target::heltec_v4_bench::tx_wait_diag;

// I-554 test build: each case's wait comes between the channel check and the
// transmit, the setpoint stays the board's own, and only "kept" leaves the
// front end on in standby.
void test_tx_wait_diag() {
    diag::Order order;
    std::uint32_t seed = 1;
    const auto random = [&seed] { return seed = seed * 1664525U + 1013904223U; };
    bool changed = false;
    std::array<std::uint8_t, diag::kCases> first{};
    for (unsigned block = 0; block < 50; ++block) {
        unsigned seen = 0;
        for (std::size_t i = 0; i < diag::kCases; ++i) {
            const auto which = order.next(random);
            seen |= 1U << which;
            if (block == 0) first[i] = which;
            else changed |= first[i] != which;
        }
        EXPECT(seen == (1U << diag::kCases) - 1U);
    }
    EXPECT(changed);
    EXPECT(diag::tagged(diag::tag(5)) == 5);
    EXPECT(diag::tagged(diag::tag(diag::kCases)) == diag::kNoCase);
    EXPECT(diag::tagged(0x12345605) == diag::kNoCase);

    std::array<diag::Record, 3> memory{};
    diag::Ring ring;
    diag::Record record{};
    ring.add(record);  // no memory: nothing kept
    EXPECT(ring.kept() == 0);
    ring.attach(memory.data(), memory.size());
    for (std::uint32_t i = 1; i <= 5; ++i) { record.sequence = i; ring.add(record); }
    EXPECT(ring.kept() == 3 && ring.read(0, record) && record.sequence == 3);
    EXPECT(ring.read(2, record) && record.sequence == 5 && !ring.read(3, record));

    const std::array<std::uint8_t, 3> frame{1, 2, 3};
    for (std::uint8_t which = 0; which <= diag::kCases; ++which) {
        mock::reset();
        TestRandom source;
        HeltecV4Lora radio{source};
        radio.set_board_check(kOwnBoard, kOwnMemory);
        radio.set_transmit_permission([](void*) { return true; }, nullptr);
        EXPECT(radio.start());
        const auto power = mock::begin_settings.power_dbm;
        EXPECT(power == 2);
        const auto chosen = which == diag::kCases ? diag::kNoCase : which;
        radio.set_tx_case(chosen);
        EXPECT(radio.send({frame.data(), frame.size()}, 0).accepted());
        int idle_supply = -1;
        std::int64_t checked = 0, sent = 0;
        mock::callback = [&](const std::string& name) {
            if (name == "standby") idle_supply = mock::table_modes[0].values[0];
            if (name == "cad_result") checked = mock::now_us;
            if (name == "start_tx") sent = mock::now_us;
        };
        radio.launch_queued(0);
        EXPECT(sent - checked == static_cast<std::int64_t>(diag::wait_us(chosen)));
        EXPECT(idle_supply == (chosen == static_cast<std::uint8_t>(diag::Case::kept_on) ? 1 : 0));
        EXPECT(mock::table_modes[0].values[0] == 0);  // back to off for the next standby
        EXPECT(radio.take_tx_record(record) && record.which == chosen && record.setpoint_dbm == 2 && record.sent);
        EXPECT(record.wait_us == diag::wait_us(chosen) && record.bytes == 3);
        EXPECT(!radio.take_tx_record(record));
        EXPECT(radio.tx_case() == diag::kNoCase);
        mock::callback = {};
    }
}
#endif

int main() {
#if defined(OPENTRAIL_TX_WAIT_DIAG) && OPENTRAIL_TX_WAIT_DIAG
    test_tx_wait_diag();
#endif
    unsigned groups = 0;
    test_normal_tx_and_rx();
    test_rx_before_tx();
    test_busy_then_clear();
    test_always_busy();
    test_missing_cad_completion();
    test_noise_readings();
    test_permission_at_launch();
    test_late_completion();
    test_discard_retires_only_unlaunched_queue_entry();
    test_command_failures();
    groups += 10;
    test_header_rule();
    test_active_bench_profile();
    test_board_selection();
    test_board_check_refusal();
    test_front_end_rules();
    groups += 5;
    if constexpr (kG3) {
        test_g3_pins_and_switch();
        groups += 1;
    } else if constexpr (kV43) {
        test_v43_start_sequence();
        test_v43_transmit_sequence();
        test_v43_standby_not_confirmed();
        test_v43_stop();
        groups += 4;
    } else {
        test_v42_front_end();
        groups += 1;
    }
    if (failures != 0) {
        std::cerr << failures << " LoRa driver assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "PASS: " << groups << " LoRa driver scenario groups (" << board_name(kBuiltBoard) << ")\n";
    return EXIT_SUCCESS;
}
