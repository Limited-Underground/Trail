#pragma once
// Host stand-in for the RadioLib subset used by heltec_v4_lora.cpp (F5 R1).
// Derived from tests/host/pair_radio_driver_stubs, with the chip behavior the
// F5 R1 review relied on (REVIEW-F5-R1.md):
// - SetStandby keeps latched IRQ flags (only clearIrq/finish* clear them);
// - TX staging (startTransmit) clears all IRQ flags and reuses the shared FIFO;
// - DIO1 follows the default routing: RX_DONE while receiving, TX_DONE or
//   TIMEOUT while transmitting; nothing in standby;
// - GetPacketStatus (0x14) returns three bytes.
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
constexpr std::uint32_t RADIOLIB_NC = 0xffffffffU;
constexpr std::int16_t RADIOLIB_ERR_NONE = 0;
constexpr std::int16_t RADIOLIB_ERR_RX_TIMEOUT = -6;
constexpr std::int16_t RADIOLIB_LORA_DETECTED = -702;
constexpr std::int16_t RADIOLIB_CHANNEL_FREE = -703;
constexpr std::int16_t RADIOLIB_ERR_SPI_CMD_TIMEOUT = -705;
constexpr std::uint16_t RADIOLIB_SX126X_CMD_GET_STATS = 0x10;
constexpr std::uint16_t RADIOLIB_SX126X_CMD_GET_IRQ_STATUS = 0x12;
constexpr std::uint16_t RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS = 0x13;
constexpr std::uint16_t RADIOLIB_SX126X_CMD_GET_PACKET_STATUS = 0x14;
constexpr std::uint16_t RADIOLIB_SX126X_CMD_GET_RSSI_INST = 0x15;
constexpr std::uint16_t RADIOLIB_SX126X_CMD_READ_BUFFER = 0x1e;
constexpr std::uint16_t RADIOLIB_SX126X_IRQ_TX_DONE = 0x01;
constexpr std::uint16_t RADIOLIB_SX126X_IRQ_RX_DONE = 0x02;
constexpr std::uint16_t RADIOLIB_SX126X_IRQ_HEADER_VALID = 0x10;
constexpr std::uint16_t RADIOLIB_SX126X_IRQ_HEADER_ERR = 0x20;
constexpr std::uint16_t RADIOLIB_SX126X_IRQ_CRC_ERR = 0x40;
constexpr std::uint16_t RADIOLIB_SX126X_IRQ_TIMEOUT = 0x200;

namespace radio_mock {
enum class Mode { standby, rx, cad, tx };
struct BeginSettings {
    float frequency_mhz{0};
    float bandwidth_khz{0};
    unsigned sf{0};
    unsigned cr{0};
    unsigned sync_word{0};
    int power_dbm{0};
    unsigned preamble{0};
    float tcxo_voltage{0};
    bool use_regulator_ldo{false};
};
inline BeginSettings begin_settings;
inline unsigned crc_bytes = 0;
inline bool ldro_enabled = true;
inline Mode chip_mode = Mode::standby;
inline std::vector<std::string> calls;
inline std::string fault;
inline std::uint16_t irq = 0;
inline std::size_t length = 3;
inline std::array<std::uint8_t, 255> packet{};
inline std::array<std::uint8_t, 3> packet_status{0xA0, 0xFC, 0xB4};
inline std::uint8_t noise_raw = 0xBE;
inline std::array<std::uint8_t, 6> stats{};
inline std::array<std::uint8_t, 255> transmitted{};
inline std::size_t transmitted_bytes = 0;
inline std::array<int, 49> gpio{};
// D-396: the pins the driver gave the HAL (SCK, MISO, MOSI), the Module (NSS,
// DIO1, reset, BUSY) and the RF switch table (first pin), recorded at construction.
inline std::array<int, 3> hal_pins{};
inline std::array<std::uint32_t, 4> module_pins{};
inline std::uint32_t table_first_pin = 0;
inline std::array<int, 3> table_first_levels{};  // idle, rx, tx
inline std::array<std::array<int, 3>, 3> table_levels{};  // idle, rx, tx: the first three pins
// Every GPIO write in order (pin, level), and the chip mode the KCT8103L CTX
// pin met at each write (V4.3 front-end rules).
struct GpioWrite { int pin; int level; Mode chip; };
inline std::vector<GpioWrite> gpio_writes;
// GetStatus answer override (-1: from chip_mode).
inline int status_override = -1;
inline unsigned status_reads = 0;
inline bool busy_stuck = false;
inline std::int64_t now_us = 100000;
inline bool cad_done = true;
inline std::int16_t cad_result = RADIOLIB_CHANNEL_FREE;
inline std::uint32_t airtime_us = 31'001;
inline std::size_t measured_bytes = 0;
inline std::function<void(const std::string&)> callback;
inline std::int16_t op(const std::string& name) {
    calls.push_back(name);
    if (callback) callback(name);
    return name == fault ? RADIOLIB_ERR_SPI_CMD_TIMEOUT : RADIOLIB_ERR_NONE;
}
inline void reset() {
    begin_settings = {}; crc_bytes = 0; ldro_enabled = true;
    chip_mode = Mode::standby; calls.clear(); fault.clear(); irq = 0; length = 3;
    packet.fill(0); packet[0] = 7; packet[1] = 8; packet[2] = 9;
    packet_status = {0xA0, 0xFC, 0xB4};
    noise_raw = 0xBE; stats.fill(0);
    transmitted.fill(0); transmitted_bytes = 0; gpio.fill(0); now_us = 100000; callback = {};
    gpio_writes.clear(); status_override = -1; status_reads = 0; busy_stuck = false;
    cad_done = true; cad_result = RADIOLIB_CHANNEL_FREE; airtime_us = 31'001; measured_bytes = 0;
}
inline unsigned count(const std::string& name) {
    unsigned n = 0; for (const auto& call : calls) n += call == name; return n;
}
inline bool dio1() {
    if (chip_mode == Mode::cad) return cad_done;
    if (chip_mode == Mode::rx) return (irq & RADIOLIB_SX126X_IRQ_RX_DONE) != 0;
    if (chip_mode == Mode::tx) return (irq & (RADIOLIB_SX126X_IRQ_TX_DONE | RADIOLIB_SX126X_IRQ_TIMEOUT)) != 0;
    return false;
}
}  // namespace radio_mock

class Module {
public:
    static constexpr std::size_t RFSWITCH_MAX_PINS = 5;
    static constexpr unsigned MODE_IDLE = 0, MODE_RX = 1, MODE_TX = 2;
    struct RfSwitchMode_t { unsigned mode; std::array<int, 5> values; };
    template<class Hal> Module(Hal*, std::uint32_t nss, std::uint32_t dio1, std::uint32_t reset, std::uint32_t busy) {
        radio_mock::module_pins = {nss, dio1, reset, busy};
    }
    void setRfSwitchTable(const std::uint32_t* pins, const RfSwitchMode_t* modes) {
        radio_mock::table_first_pin = pins[0];
        for (unsigned i = 0; i < 3; ++i) radio_mock::table_first_levels[i] = modes[i].values[0];
        for (unsigned i = 0; i < 3; ++i)
            for (unsigned pin = 0; pin < 3; ++pin)
                radio_mock::table_levels[i][pin] = static_cast<int>(modes[i].values[pin]);
        (void)radio_mock::op("table");
    }
    std::int16_t SPIreadStream(std::uint16_t command, std::uint8_t* data, std::size_t size,
                               bool = true, bool = true) {
        if (command == RADIOLIB_SX126X_CMD_GET_IRQ_STATUS) {
            if (const auto r = radio_mock::op("irq")) return r;
            if (size != 2) return -1;
            data[0] = static_cast<std::uint8_t>(radio_mock::irq >> 8);
            data[1] = static_cast<std::uint8_t>(radio_mock::irq);
            return 0;
        }
        if (command == RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS) {
            if (const auto r = radio_mock::op("rx_length")) return r;
            if (size != 2) return -1;
            data[0] = static_cast<std::uint8_t>(radio_mock::length); data[1] = 64;
            return 0;
        }
        if (command == RADIOLIB_SX126X_CMD_GET_PACKET_STATUS) {
            if (const auto r = radio_mock::op("packet_status")) return r;
            if (size != 3) return -1;
            for (std::size_t i = 0; i < 3; ++i) data[i] = radio_mock::packet_status[i];
            return 0;
        }
        if (command == RADIOLIB_SX126X_CMD_GET_STATS) {
            if (const auto r = radio_mock::op("stats")) return r;
            if (size != radio_mock::stats.size()) return -1;
            for (std::size_t i = 0; i < size; ++i) data[i] = radio_mock::stats[i];
            return 0;
        }
        if (command == RADIOLIB_SX126X_CMD_GET_RSSI_INST) {
            if (const auto r = radio_mock::op("noise")) return r;
            if (size != 1) return -1;
            data[0] = radio_mock::noise_raw;
            return 0;
        }
        return -1;
    }
    std::int16_t SPIreadStream(const std::uint8_t* command, std::uint8_t command_size,
                               std::uint8_t* data, std::size_t size, bool = true, bool = true) {
        if (const auto r = radio_mock::op("rx_data")) return r;
        if (command_size != 2 || command[0] != RADIOLIB_SX126X_CMD_READ_BUFFER || command[1] != 64 ||
            size > radio_mock::packet.size()) return -1;
        for (std::size_t i = 0; i < size; ++i) data[i] = radio_mock::packet[i];
        return 0;
    }
};
#define END_OF_MODE_TABLE {99, {0, 0, 0, 0, 0}}
class SX1262 {
public:
    explicit SX1262(Module*) {}
    std::int16_t begin(float mhz, float khz, unsigned sf, unsigned cr, unsigned sync_word,
                       int power, unsigned preamble, float tcxo, bool ldo) {
        radio_mock::begin_settings = {mhz, khz, sf, cr, sync_word, power, preamble, tcxo, ldo};
        return radio_mock::op("begin");
    }
    std::int16_t explicitHeader() { return radio_mock::op("header"); }
    std::int16_t setCRC(unsigned bytes) {
        radio_mock::crc_bytes = bytes;
        return radio_mock::op("crc");
    }
    std::int16_t forceLDRO(bool enabled) {
        radio_mock::ldro_enabled = enabled;
        return radio_mock::op("ldro");
    }
    std::int16_t startReceive() {
        const auto r = radio_mock::op("start_rx");
        if (!r) { radio_mock::chip_mode = radio_mock::Mode::rx; radio_mock::irq = 0; }
        return r;
    }
    std::int16_t startChannelScan() {
        const auto r = radio_mock::op("start_cad");
        if (!r) { radio_mock::chip_mode = radio_mock::Mode::cad; radio_mock::irq = 0; }
        return r;
    }
    std::int16_t getChannelScanResult() {
        const auto r = radio_mock::op("cad_result");
        return r ? r : radio_mock::cad_result;
    }
    std::uint32_t getTimeOnAir(std::size_t size) {
        radio_mock::measured_bytes = size;
        return radio_mock::airtime_us;
    }
    std::int16_t startTransmit(const std::uint8_t* data, std::size_t size) {
        const auto r = radio_mock::op("start_tx");
        if (!r) {
            radio_mock::irq = 0;  // staging clears every IRQ flag
            radio_mock::chip_mode = radio_mock::Mode::tx;
            radio_mock::transmitted_bytes = size;
            for (std::size_t i = 0; i < size; ++i) radio_mock::transmitted[i] = data[i];
        }
        return r;
    }
    std::int16_t finishTransmit() {
        const auto r = radio_mock::op("finish_tx");
        if (!r) { radio_mock::chip_mode = radio_mock::Mode::standby; radio_mock::irq = 0; }
        return r;
    }
    std::int16_t finishReceive() {
        const auto r = radio_mock::op("finish_rx");
        if (!r) { radio_mock::chip_mode = radio_mock::Mode::standby; radio_mock::irq = 0; }
        return r;
    }
    std::int16_t standby() {
        const auto r = radio_mock::op("standby");
        if (!r) radio_mock::chip_mode = radio_mock::Mode::standby;  // IRQ flags stay latched
        return r;
    }
};
