#pragma once

// Heltec WiFi LoRa 32 V4.3 (HTIT-WB32LAF V4.3, SX1262, KCT8103L): the radio-on
// board layer for the radio check image. Header only and free of ESP-IDF, so
// the host tests drive the same code through a recording port.
//
// Three parts:
//  1. The transmit power cap per board and per radio profile, and the
//     governor every transmit power passes through. No command can raise the
//     SX1262 setting above the cap; the first transmit after start is -9 dBm.
//  2. Board identification from the front-end control resistors.
//  3. The KCT8103L front-end sequence and the SX1262 commands.
//
// Sources (clean-room: manufacturer documents and reference code only):
//  - Semtech SX1261/2 datasheet Rev 2.2 (DS_SX1261_2-V2-2): command opcodes,
//    register addresses and the section 15 workarounds.
//  - Semtech sx126x driver v2.3.2 (sx126x.c): byte layout of each command.
//  - Heltec: exact-print schematic HTIT-WB32LAF_V4.3.pdf, the LNA Guide (FEM
//    pins and mode table), the Heltec_ESP32 library's V4.3 transmit and
//    receive order and waits, and the measured V4.3.1 output table.
//  - FCC ID 2A2GJ-HTIT-WBR2H grant (Heltec, tested on a V4.3 board).
// The research and the reasoning for each value are in
// docs/firmwright/devices/heltec-v4.3/JOURNAL.md, W-008 and W-009.

#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include "../../heltec_v43_radio_off/board/heltec_v43_board.h"
#include "opentrail/radio_profile.hpp"

namespace opentrail::target::heltec_v43 {

// ---------------------------------------------------------------------------
// 1. Transmit power cap
// ---------------------------------------------------------------------------

// All power values here are SX1262 SetTxParams settings in dBm, not board
// output. On the V4.3 every transmit goes through the KCT8103L PA (there is
// no transmit bypass), which adds about +13 dB (Heltec's measured table).
inline constexpr int kSx1262MinimumDbm = -9;   // high-power PA floor (datasheet 13.4.4)
inline constexpr int kSx1262MaximumDbm = 22;   // high-power PA ceiling, never reached here
inline constexpr int kFirstTransmitDbm = -9;   // about 4 dBm out (3.8 to 4.8 measured)
// US hopping band, 125 kHz: the DSS grant is 0.0063 W (about 8 dBm)
// conducted. Heltec's table (four samples, 868 and 915 MHz) gives 6.77 to
// 7.82 dBm at -6 and 8.30 to 9.30 dBm at -5, so -6 is the setting that
// matches the tested power (coordinator correction, W-008).
inline constexpr int kUsHoppingCapDbm = -6;
// D-135 bench profile, 925.1 MHz, 500 kHz: the DTS grant is 0.0155 W (about
// 11.9 dBm). The cap is the highest setting whose worst sample in Heltec's
// table stays at least 1 dB under it: -3 measured 9.64 to 10.63 dBm (worst
// 10.63, 1.27 dB under); -2 measured 10.90 to 11.71 dBm (worst 0.19 dB
// under), which is also the level Heltec's DTS test ran at (11.66 to 11.89).
inline constexpr int kBenchDtsCapDbm = -3;

// Grant bands of FCC ID 2A2GJ-HTIT-WBR2H (channel centres).
inline constexpr std::uint32_t kDssFirstHz = 902'300'000;
inline constexpr std::uint32_t kDssLastHz = 914'900'000;
inline constexpr std::uint32_t kDtsFirstHz = 923'300'000;
inline constexpr std::uint32_t kDtsLastHz = 927'500'000;

enum class BoardIdentity : std::uint8_t {
    unidentified = 0,
    heltec_v43 = 1,
};

struct PowerCap {
    bool transmit_allowed;
    std::int8_t maximum_dbm;  // SX1262 setting; below kSx1262MinimumDbm when refused
    const char* basis;
};

inline constexpr PowerCap kNoTransmit{false, static_cast<std::int8_t>(kSx1262MinimumDbm - 1),
                                      "no transmit"};

// The cap for one board and one profile. Anything not listed is refused:
// another board, another profile, a profile whose channels leave the grant
// band it is listed for, or a bandwidth the grant was not tested with.
[[nodiscard]] constexpr PowerCap power_cap(BoardIdentity board, const radio::RadioProfile& profile)
{
    if (board != BoardIdentity::heltec_v43) {
        return {false, kNoTransmit.maximum_dbm, "board not identified as Heltec V4.3"};
    }
    if (profile.channel_count == 0) return kNoTransmit;
    const std::uint32_t first = profile.first_channel_hz;
    const std::uint32_t last = radio::radio_profile_channel_hz(profile, profile.channel_count - 1U);
    if (profile.id == radio::RadioProfileId::bench_us915_v2 &&
        profile.channel_plan == radio::RadioChannelPlan::fixed && profile.bandwidth_hz == 500'000 &&
        first >= kDtsFirstHz && last <= kDtsLastHz) {
        return {true, static_cast<std::int8_t>(kBenchDtsCapDbm), "DTS 923.3-927.5 MHz, 500 kHz"};
    }
    if (profile.id == radio::RadioProfileId::hybrid_us915_v1 &&
        profile.channel_plan == radio::RadioChannelPlan::hybrid && profile.bandwidth_hz == 125'000 &&
        first >= kDssFirstHz && last <= kDssLastHz) {
        return {true, static_cast<std::int8_t>(kUsHoppingCapDbm), "DSS 902.3-914.9 MHz, 125 kHz hopping"};
    }
    return {false, kNoTransmit.maximum_dbm, "profile outside the tested grant"};
}

[[nodiscard]] constexpr bool within_cap(const PowerCap& cap, int dbm)
{
    return cap.transmit_allowed && dbm >= kSx1262MinimumDbm && dbm <= cap.maximum_dbm &&
           cap.maximum_dbm <= kSx1262MaximumDbm;
}

enum class PowerRequest : std::uint8_t {
    accepted,
    no_transmit,     // the board or profile has no cap
    below_minimum,   // under the SX1262 floor
    above_cap,       // over the cap for this board and profile
    step_too_large,  // more than 1 dB above the highest completed transmit
};

[[nodiscard]] constexpr const char* power_request_text(PowerRequest result)
{
    switch (result) {
    case PowerRequest::accepted: return "accepted";
    case PowerRequest::no_transmit: return "refused: no transmit for this board or profile";
    case PowerRequest::below_minimum: return "refused: below -9 dBm";
    case PowerRequest::above_cap: return "refused: above the cap";
    case PowerRequest::step_too_large: return "refused: step up 1 dB at a time after a completed transmit";
    }
    return "refused";
}

// The only source of the setting a transmit uses. Starts at -9 dBm on every
// boot. Stepping up is allowed 1 dB at a time, and only above a level that
// has completed a transmit (TxDone seen); stepping down is always allowed.
class TxPowerGovernor {
public:
    explicit constexpr TxPowerGovernor(PowerCap cap) : cap_(cap) {}

    PowerRequest request(int dbm)
    {
        if (!cap_.transmit_allowed) return PowerRequest::no_transmit;
        if (dbm < kSx1262MinimumDbm) return PowerRequest::below_minimum;
        if (dbm > cap_.maximum_dbm) return PowerRequest::above_cap;
        const int step_limit = any_completed_ ? highest_completed_ + 1 : kFirstTransmitDbm;
        if (dbm > step_limit) return PowerRequest::step_too_large;
        level_ = static_cast<std::int8_t>(dbm);
        return PowerRequest::accepted;
    }

    // The setting for the next transmit, or false when there is none.
    [[nodiscard]] bool launch_setting(std::int8_t& out) const
    {
        if (!within_cap(cap_, level_)) return false;
        out = level_;
        return true;
    }

    // Called with the setting of a transmit whose TxDone was seen.
    void completed(std::int8_t dbm)
    {
        if (!within_cap(cap_, dbm)) return;
        if (!any_completed_ || dbm > highest_completed_) highest_completed_ = dbm;
        any_completed_ = true;
    }

    [[nodiscard]] const PowerCap& cap() const { return cap_; }
    [[nodiscard]] std::int8_t level() const { return level_; }
    [[nodiscard]] bool any_completed() const { return any_completed_; }
    [[nodiscard]] std::int8_t highest_completed() const { return highest_completed_; }

private:
    PowerCap cap_;
    std::int8_t level_{static_cast<std::int8_t>(kFirstTransmitDbm)};
    std::int8_t highest_completed_{static_cast<std::int8_t>(kSx1262MinimumDbm - 1)};
    bool any_completed_{false};
};

// ---------------------------------------------------------------------------
// 2. Board identification
// ---------------------------------------------------------------------------

// USB IDs, chip, flash and PSRAM are the same on V4.2 and V4.3 (W-001), but
// the CSD line is not: V4.3 pulls GPIO2 up to the switched front-end rail
// Vfem (R33, 10 k), V4.2 pulls it down (R4). Two reads tell them apart:
//  a. Vfem off, GPIO2 an input with the pad's weak pull-up: on V4.3 the 10 k
//     to the discharged rail wins, so it reads 0 (rules out a pull-up to 3V3).
//  b. Vfem on, GPIO2 an input with the pad's weak pull-down: on V4.3 the 10 k
//     to Vfem wins, so it reads 1 (V4.2's pull-down, or no resistor, reads 0).
// During (b) the front end sits in its power-on state (CSD=1 by R33, CTX
// held 0, SX1262 held in reset, so CPS=0): receive with the LNA, never
// transmit. Pad pull strength is about 45 k; not measured on board C (W-009).
struct IdentityProbe {
    int csd_with_vfem_off_pull_up{-1};
    int csd_with_vfem_on_pull_down{-1};
};

[[nodiscard]] constexpr BoardIdentity identify_board(const IdentityProbe& probe)
{
    return probe.csd_with_vfem_off_pull_up == 0 && probe.csd_with_vfem_on_pull_down == 1
               ? BoardIdentity::heltec_v43
               : BoardIdentity::unidentified;
}

// What the probe needs from the hardware, so the host tests can check the order.
class ProbePort {
public:
    virtual ~ProbePort() = default;
    // Stop driving CSD and enable one pad pull: +1 up, -1 down.
    virtual void csd_input(int pull) = 0;
    virtual int read_csd() = 0;
    virtual void set_vfem(int level) = 0;
    virtual void delay_us(std::uint32_t us) = 0;
    // Drive CTX, CSD, Vfem enable and SX1262 reset low again (the radio-off hold).
    virtual void apply_hold() = 0;
};

inline constexpr std::uint32_t kProbeSettleUs = 5'000;
inline constexpr unsigned kProbeVfemOffTries = 100;  // 100 x 5 ms for the rail to discharge

inline IdentityProbe probe_board(ProbePort& port)
{
    IdentityProbe probe{};
    port.apply_hold();
    port.csd_input(+1);
    for (unsigned i = 0; i < kProbeVfemOffTries; ++i) {
        port.delay_us(kProbeSettleUs);
        probe.csd_with_vfem_off_pull_up = port.read_csd();
        if (probe.csd_with_vfem_off_pull_up == 0) break;
    }
    if (probe.csd_with_vfem_off_pull_up == 0) {
        port.csd_input(-1);
        port.set_vfem(1);
        port.delay_us(kProbeSettleUs);
        probe.csd_with_vfem_on_pull_down = port.read_csd();
    }
    // Back to the hold: CSD driven low before the rail goes off.
    port.apply_hold();
    return probe;
}

// ---------------------------------------------------------------------------
// 3. Front end and SX1262
// ---------------------------------------------------------------------------

// SX1262 opcodes (datasheet Rev 2.2 section 13; same values in sx126x.c).
namespace sx {
inline constexpr std::uint8_t kSetSleep = 0x84;
inline constexpr std::uint8_t kSetStandby = 0x80;
inline constexpr std::uint8_t kSetTx = 0x83;
inline constexpr std::uint8_t kSetRx = 0x82;
inline constexpr std::uint8_t kSetRegulatorMode = 0x96;
inline constexpr std::uint8_t kCalibrate = 0x89;
inline constexpr std::uint8_t kCalibrateImage = 0x98;
inline constexpr std::uint8_t kSetPaConfig = 0x95;
inline constexpr std::uint8_t kWriteRegister = 0x0D;
inline constexpr std::uint8_t kReadRegister = 0x1D;
inline constexpr std::uint8_t kWriteBuffer = 0x0E;
inline constexpr std::uint8_t kReadBuffer = 0x1E;
inline constexpr std::uint8_t kSetDioIrqParams = 0x08;
inline constexpr std::uint8_t kGetIrqStatus = 0x12;
inline constexpr std::uint8_t kClearIrqStatus = 0x02;
inline constexpr std::uint8_t kSetDio2AsRfSwitchCtrl = 0x9D;
inline constexpr std::uint8_t kSetDio3AsTcxoCtrl = 0x97;
inline constexpr std::uint8_t kSetRfFrequency = 0x86;
inline constexpr std::uint8_t kSetPacketType = 0x8A;
inline constexpr std::uint8_t kSetTxParams = 0x8E;
inline constexpr std::uint8_t kSetModulationParams = 0x8B;
inline constexpr std::uint8_t kSetPacketParams = 0x8C;
inline constexpr std::uint8_t kSetBufferBaseAddress = 0x8F;
inline constexpr std::uint8_t kGetStatus = 0xC0;
inline constexpr std::uint8_t kGetRxBufferStatus = 0x13;
inline constexpr std::uint8_t kGetPacketStatus = 0x14;
inline constexpr std::uint8_t kGetDeviceErrors = 0x17;
inline constexpr std::uint8_t kClearDeviceErrors = 0x07;

// Registers (datasheet table 12-1 and section 15).
inline constexpr std::uint16_t kRegIqPolarity = 0x0736;   // 15.4: bit 2 = 1 for standard IQ
inline constexpr std::uint16_t kRegLoraSyncWord = 0x0740; // 0x1424 = private network (sync word 0x12)
inline constexpr std::uint16_t kRegTxModulation = 0x0889; // 15.1: bit 2 = 0 for LoRa 500 kHz
inline constexpr std::uint16_t kRegTxClampConfig = 0x08D8; // 15.2: bits 4-1 = 1111

inline constexpr std::uint8_t kStandbyRc = 0x00;
inline constexpr std::uint8_t kTcxo1v8 = 0x02;
inline constexpr std::uint32_t kTcxoDelaySteps = 320;  // 5 ms in 15.625 us steps
inline constexpr std::uint8_t kCalibrateAll = 0x7F;
inline constexpr std::uint8_t kRegulatorDcDc = 0x01;
inline constexpr std::uint8_t kPacketTypeLora = 0x01;
inline constexpr std::uint8_t kImage902To928[2] = {0xE1, 0xE9};  // table 9-2
// SetPaConfig for the SX1262 high-power PA, the datasheet's +22 dBm row
// (table 13-21), the same as Heltec's library so Heltec's measured curve applies.
inline constexpr std::uint8_t kPaConfig[4] = {0x04, 0x07, 0x00, 0x01};
inline constexpr std::uint8_t kRamp200Us = 0x04;
inline constexpr std::uint8_t kBandwidth500 = 0x06;
inline constexpr std::uint8_t kBandwidth250 = 0x05;
inline constexpr std::uint8_t kBandwidth125 = 0x04;

inline constexpr std::uint16_t kIrqTxDone = 1U << 0;
inline constexpr std::uint16_t kIrqRxDone = 1U << 1;
inline constexpr std::uint16_t kIrqHeaderValid = 1U << 4;
inline constexpr std::uint16_t kIrqHeaderErr = 1U << 5;
inline constexpr std::uint16_t kIrqCrcErr = 1U << 6;
inline constexpr std::uint16_t kIrqTimeout = 1U << 9;
inline constexpr std::uint16_t kIrqMask =
    kIrqTxDone | kIrqRxDone | kIrqHeaderValid | kIrqHeaderErr | kIrqCrcErr | kIrqTimeout;
inline constexpr std::uint16_t kDio1Mask = kIrqTxDone | kIrqRxDone | kIrqTimeout;

// GetStatus: chip mode in bits 6-4, command status in bits 3-1 (table 13-76).
inline constexpr std::uint8_t kModeStandbyRc = 0x2;
inline constexpr std::uint8_t kModeStandbyXosc = 0x3;
inline constexpr std::uint8_t kModeRx = 0x5;
inline constexpr std::uint8_t kModeTx = 0x6;
[[nodiscard]] constexpr std::uint8_t chip_mode(std::uint8_t status) { return (status >> 4) & 0x7; }
[[nodiscard]] constexpr bool command_failed(std::uint8_t status)
{
    const std::uint8_t command = (status >> 1) & 0x7;
    return command == 0x3 || command == 0x4 || command == 0x5;  // timeout, processing error, failure
}

// RF frequency in PLL steps: f * 2^25 / 32 MHz (datasheet 13.4.1).
[[nodiscard]] constexpr std::uint32_t frequency_steps(std::uint32_t hz)
{
    return static_cast<std::uint32_t>((static_cast<std::uint64_t>(hz) << 25) / 32'000'000ULL);
}
}  // namespace sx

// Longest single SPI frame. The ESP32-S3 SPI master without DMA moves at most
// 64 bytes in one transaction (SOC_SPI_MAXIMUM_BUFFER_SIZE); a longer one
// failed on board C (W-010). The driver never asks for more: ReadBuffer and
// WriteBuffer are split into frames of this size at increasing offsets.
inline constexpr std::size_t kMaxTransferBytes = 64;

// What the driver needs from the hardware. One transfer() is one NSS frame of
// 1 to kMaxTransferBytes bytes.
class RadioPort {
public:
    virtual ~RadioPort() = default;
    // Only HV43_GPIO_PA_CTX, PA_CSD, VFEM_CTRL and LORA_RST are ever written.
    virtual void write_pin(int gpio, int level) = 0;
    // Only HV43_GPIO_LORA_BUSY and LORA_DIO1 are ever read.
    virtual int read_pin(int gpio) = 0;
    virtual bool transfer(const std::uint8_t* out, std::uint8_t* in, std::size_t bytes) = 0;
    virtual void delay_us(std::uint32_t us) = 0;
    virtual std::uint64_t now_us() = 0;
};

enum class RadioState : std::uint8_t { off, receiving, transmitting, fault };

enum class RadioError : std::uint8_t {
    none,
    board_not_identified,
    profile_not_supported,  // not a fixed-channel profile with a grant on this board
    busy_timeout,
    spi_failure,
    spi_too_long, // a frame over kMaxTransferBytes (refused before the port)
    chip_error,  // GetDeviceErrors not clean or a failed command status
    not_standby, // the chip did not confirm standby before a CTX change
    not_receiving,
    payload_size,
    power_refused,
    tx_timeout,
};

[[nodiscard]] constexpr const char* radio_error_text(RadioError error)
{
    switch (error) {
    case RadioError::none: return "none";
    case RadioError::board_not_identified: return "board-not-identified";
    case RadioError::profile_not_supported: return "profile-not-supported";
    case RadioError::busy_timeout: return "busy-timeout";
    case RadioError::spi_failure: return "spi-failure";
    case RadioError::spi_too_long: return "spi-too-long";
    case RadioError::chip_error: return "chip-error";
    case RadioError::not_standby: return "not-standby";
    case RadioError::not_receiving: return "not-receiving";
    case RadioError::payload_size: return "payload-size";
    case RadioError::power_refused: return "power-refused";
    case RadioError::tx_timeout: return "tx-timeout";
    }
    return "unknown";
}

struct ReceivedFrame {
    std::size_t bytes{0};
    std::uint8_t packet_status[3]{};  // RssiPkt, SnrPkt, SignalRssiPkt (raw)
    bool lna{false};                  // CTX=0 while it was received
};

struct ServiceEvent {
    enum class Kind : std::uint8_t { none, tx_done, tx_timeout, rx_frame, rx_error, fault } kind{Kind::none};
    std::int8_t tx_dbm{0};
    std::uint32_t tx_airtime_us{0};
};

// Waits (Heltec's library values, kept for first bring-up because the
// KCT8103L timing is not published; research gap U-1).
inline constexpr std::uint32_t kResetLowUs = 200;            // datasheet: at least 100 us
inline constexpr std::uint32_t kBusyTimeoutUs = 20'000;
inline constexpr std::uint32_t kVfemSettleUs = 1'000;        // supply before control pins
inline constexpr std::uint32_t kCsdSettleUs = 1'000;
inline constexpr std::uint32_t kCtxReceiveSettleUs = 1'000;
inline constexpr std::uint32_t kCtxTransmitSettleUs = 2'000; // CTX=1 before SetTx
// SetTx timeout inside the chip (15.625 us steps): 200 ms; a 255-byte frame
// at SF7/500 kHz takes about 100 ms.
inline constexpr std::uint32_t kTxChipTimeoutSteps = 12'800;
inline constexpr std::uint64_t kTxHostDeadlineUs = 500'000;

class Hv43Radio {
public:
    static constexpr std::size_t kMtu = 255;

    explicit Hv43Radio(RadioPort& port) : port_(port) {}
    Hv43Radio(const Hv43Radio&) = delete;
    Hv43Radio& operator=(const Hv43Radio&) = delete;

    // Report section 6, A to C: core up with the front end off, then the front
    // end on, then receive. Refuses (no pin or SPI activity at all) unless the
    // board is identified as V4.3 and the profile is a fixed-channel profile
    // with a cap on this board.
    bool start(BoardIdentity board, const radio::RadioProfile& profile, bool lna)
    {
        if (state_ != RadioState::off) return false;
        error_ = RadioError::none;
        if (board != BoardIdentity::heltec_v43) return refuse(RadioError::board_not_identified);
        cap_ = power_cap(board, profile);
        if (!cap_.transmit_allowed || profile.channel_plan != radio::RadioChannelPlan::fixed ||
            profile.channel_count != 1 || bandwidth_code(profile.bandwidth_hz) == 0 ||
            profile.spreading_factor < 5 || profile.spreading_factor > 12 ||
            profile.coding_rate_denominator < 5 || profile.coding_rate_denominator > 8 ||
            !profile.explicit_header) {
            cap_ = kNoTransmit;
            return refuse(RadioError::profile_not_supported);
        }
        profile_ = &profile;

        // A. Core up, front end off.
        fem_pin(HV43_GPIO_PA_CSD, 0);
        fem_pin(HV43_GPIO_PA_CTX, 0);
        fem_pin(HV43_GPIO_VFEM_CTRL, 0);
        port_.write_pin(HV43_GPIO_LORA_RST, 0);
        port_.delay_us(kResetLowUs);
        port_.write_pin(HV43_GPIO_LORA_RST, 1);
        if (!command({sx::kSetStandby, sx::kStandbyRc})) return fail();
        const std::uint8_t tcxo[] = {sx::kSetDio3AsTcxoCtrl, sx::kTcxo1v8,
                                     static_cast<std::uint8_t>(sx::kTcxoDelaySteps >> 16),
                                     static_cast<std::uint8_t>(sx::kTcxoDelaySteps >> 8),
                                     static_cast<std::uint8_t>(sx::kTcxoDelaySteps)};
        if (!write(tcxo, sizeof(tcxo)) || !command({sx::kCalibrate, sx::kCalibrateAll}) ||
            !command({sx::kClearDeviceErrors, 0x00, 0x00}) || !device_errors_clean() ||
            !command({sx::kSetRegulatorMode, sx::kRegulatorDcDc}) ||
            // DIO2 drives CPS from here on: 0 except during transmit.
            !command({sx::kSetDio2AsRfSwitchCtrl, 0x01}) ||
            !command({sx::kSetPacketType, sx::kPacketTypeLora}) ||
            !command({sx::kCalibrateImage, sx::kImage902To928[0], sx::kImage902To928[1]}) ||
            !set_frequency(profile.first_channel_hz) ||
            !command({sx::kSetPaConfig, sx::kPaConfig[0], sx::kPaConfig[1], sx::kPaConfig[2], sx::kPaConfig[3]}) ||
            !set_tx_power(static_cast<std::int8_t>(kFirstTransmitDbm)) ||
            !update_register(sx::kRegTxClampConfig, 0x1E, 0x1E) ||
            !command({sx::kSetBufferBaseAddress, 0x00, 0x00}) ||
            !set_modulation() || !set_packet(static_cast<std::uint8_t>(kMtu)) ||
            !write_register2(sx::kRegLoraSyncWord, sync_word_msb(profile.sync_word),
                             sync_word_lsb(profile.sync_word)) ||
            !set_irq() || !clear_irq() || !device_errors_clean() || !standby_confirmed()) {
            return fail();
        }

        // B. Front end on: supply first, then CSD (CTX still 0: receive LNA).
        fem_pin(HV43_GPIO_VFEM_CTRL, 1);
        port_.delay_us(kVfemSettleUs);
        fem_pin(HV43_GPIO_PA_CSD, 1);
        port_.delay_us(kCsdSettleUs);

        // C. Receive.
        lna_ = lna;
        return enter_receive();
    }

    // Changes the receive front end (CTX=0 LNA, CTX=1 bypass) with the chip
    // in confirmed standby.
    bool set_lna(bool lna)
    {
        if (state_ != RadioState::receiving) return refuse(RadioError::not_receiving);
        if (!command({sx::kSetStandby, sx::kStandbyRc}) || !standby_confirmed()) return fail();
        lna_ = lna;
        return enter_receive();
    }

    // Report section 6, D. The setting comes from the governor only, and is
    // checked again against this driver's own cap from start().
    bool transmit(const std::uint8_t* data, std::size_t bytes, const TxPowerGovernor& governor)
    {
        if (state_ != RadioState::receiving) return refuse(RadioError::not_receiving);
        if (data == nullptr || bytes == 0 || bytes > kMtu) return refuse(RadioError::payload_size);
        std::int8_t dbm = 0;
        // The driver keeps its own copy of the rules: -9 first, then at most
        // 1 dB above its highest completed transmit, never above its cap.
        const int step_limit = any_completed_ ? highest_completed_ + 1 : kFirstTransmitDbm;
        if (!governor.launch_setting(dbm) || !within_cap(cap_, dbm) || dbm > step_limit ||
            governor.cap().maximum_dbm > cap_.maximum_dbm) {
            return refuse(RadioError::power_refused);
        }
        // 13. Standby (DIO2 = 0) and confirm it.
        if (!command({sx::kSetStandby, sx::kStandbyRc}) || !standby_confirmed()) return fail();
        // 14. CTX = 1: receive bypass, the safe state before transmit.
        fem_pin(HV43_GPIO_PA_CTX, 1);
        port_.delay_us(kCtxTransmitSettleUs);
        // 15. 500 kHz modulation fix (15.1), power, payload, then SetTx; DIO2
        //     rises inside the chip and the front end switches to transmit.
        const std::uint8_t tx_modulation_bit = profile_->bandwidth_hz == 500'000 ? 0x00 : 0x04;
        if (!update_register(sx::kRegTxModulation, 0x04, tx_modulation_bit) || !set_tx_power(dbm) ||
            !write_buffer(data, bytes) || !set_packet(static_cast<std::uint8_t>(bytes)) || !clear_irq()) {
            return fail();
        }
        const std::uint8_t set_tx[] = {sx::kSetTx, static_cast<std::uint8_t>(kTxChipTimeoutSteps >> 16),
                                       static_cast<std::uint8_t>(kTxChipTimeoutSteps >> 8),
                                       static_cast<std::uint8_t>(kTxChipTimeoutSteps)};
        tx_dbm_ = dbm;
        tx_started_us_ = port_.now_us();
        state_ = RadioState::transmitting;
        if (!write(set_tx, sizeof(set_tx))) return fail();
        return true;
    }

    // Poll from the application loop. A frame is copied into rx_frame().
    ServiceEvent service()
    {
        ServiceEvent event{};
        if (state_ == RadioState::transmitting) {
            const bool expired = port_.now_us() - tx_started_us_ >= kTxHostDeadlineUs;
            if (port_.read_pin(HV43_GPIO_LORA_DIO1) == 0 && !expired) return event;
            std::uint16_t irq = 0;
            if (!read_irq(irq)) return fault_event();
            if ((irq & sx::kIrqTxDone) != 0) {
                event.kind = ServiceEvent::Kind::tx_done;
            } else if ((irq & sx::kIrqTimeout) != 0) {
                event.kind = ServiceEvent::Kind::tx_timeout;
                error_ = RadioError::tx_timeout;
            } else if (expired) {
                error_ = RadioError::tx_timeout;
                return fault_event();
            } else {
                return event;
            }
            event.tx_dbm = tx_dbm_;
            if (event.kind == ServiceEvent::Kind::tx_done &&
                (!any_completed_ || tx_dbm_ > highest_completed_)) {
                highest_completed_ = tx_dbm_;
                any_completed_ = true;
            }
            event.tx_airtime_us = static_cast<std::uint32_t>(port_.now_us() - tx_started_us_);
            // 16. The chip is back in standby (fallback STDBY_RC), DIO2 = 0:
            //     confirm, then return to receive.
            if (!clear_irq() || !command({sx::kSetStandby, sx::kStandbyRc}) || !standby_confirmed() ||
                !set_packet(static_cast<std::uint8_t>(kMtu))) {
                return fault_event();
            }
            if (!enter_receive()) return fault_event();
            return event;
        }
        if (state_ != RadioState::receiving || port_.read_pin(HV43_GPIO_LORA_DIO1) == 0) return event;
        std::uint16_t irq = 0;
        if (!read_irq(irq)) return fault_event();
        if (!clear_irq()) return fault_event();
        if ((irq & sx::kIrqRxDone) == 0) return event;
        const bool header_bad = (irq & sx::kIrqHeaderErr) != 0 && (irq & sx::kIrqHeaderValid) == 0;
        if ((irq & sx::kIrqCrcErr) != 0 || header_bad) {
            event.kind = ServiceEvent::Kind::rx_error;
            return event;
        }
        std::uint8_t out[4] = {sx::kGetRxBufferStatus, 0, 0, 0};
        std::uint8_t in[4]{};
        if (!transfer(out, in, sizeof(out))) return fault_event();
        const std::size_t bytes = in[2];
        const std::uint8_t start = in[3];
        if (bytes == 0 || bytes > kMtu) {
            event.kind = ServiceEvent::Kind::rx_error;
            return event;
        }
        if (!read_buffer(start, rx_, bytes)) return fault_event();
        std::uint8_t status_out[5] = {sx::kGetPacketStatus, 0, 0, 0, 0};
        std::uint8_t status_in[5]{};
        if (!transfer(status_out, status_in, sizeof(status_out))) return fault_event();
        frame_.bytes = bytes;
        frame_.packet_status[0] = status_in[2];
        frame_.packet_status[1] = status_in[3];
        frame_.packet_status[2] = status_in[4];
        frame_.lna = lna_;
        event.kind = ServiceEvent::Kind::rx_frame;
        return event;
    }

    // Report section 6, E: standby, then CTX, CSD, Vfem enable, reset low.
    void stop()
    {
        if (state_ == RadioState::receiving || state_ == RadioState::transmitting) {
            if (command({sx::kSetStandby, sx::kStandbyRc}) && standby_confirmed()) {
                fem_pin(HV43_GPIO_PA_CTX, 0);
                fem_pin(HV43_GPIO_PA_CSD, 0);
                fem_pin(HV43_GPIO_VFEM_CTRL, 0);
                port_.write_pin(HV43_GPIO_LORA_RST, 0);
                state_ = RadioState::off;
                return;
            }
            (void)fail();
            return;
        }
        if (state_ == RadioState::fault) {
            // Pins low again, then off: a later start() runs the whole
            // sequence from reset.
            fault_off();
            state_ = RadioState::off;
        }
    }

    [[nodiscard]] RadioState state() const { return state_; }
    [[nodiscard]] RadioError error() const { return error_; }
    [[nodiscard]] const PowerCap& cap() const { return cap_; }
    [[nodiscard]] bool lna() const { return lna_; }
    [[nodiscard]] int ctx_level() const { return ctx_; }
    [[nodiscard]] const ReceivedFrame& rx_frame() const { return frame_; }
    [[nodiscard]] const std::uint8_t* rx_data() const { return rx_; }
    [[nodiscard]] std::uint8_t last_status() const { return last_status_; }
    [[nodiscard]] std::uint16_t last_device_errors() const { return device_errors_; }

    // LoRa sync word register bytes: 0x12 gives 0x14 0x24 (private network,
    // datasheet table 12-1), the same split as Semtech's driver.
    [[nodiscard]] static constexpr std::uint8_t sync_word_msb(std::uint8_t word)
    {
        return static_cast<std::uint8_t>((word & 0xF0) | 0x04);
    }
    [[nodiscard]] static constexpr std::uint8_t sync_word_lsb(std::uint8_t word)
    {
        return static_cast<std::uint8_t>(((word & 0x0F) << 4) | 0x04);
    }
    [[nodiscard]] static constexpr std::uint8_t bandwidth_code(std::uint32_t hz)
    {
        return hz == 500'000 ? sx::kBandwidth500 : hz == 250'000 ? sx::kBandwidth250
                             : hz == 125'000 ? sx::kBandwidth125 : 0;
    }

private:
    bool refuse(RadioError error)
    {
        error_ = error;
        return false;
    }

    // CTX, CSD and the Vfem enable go through here. CTX=0 only after the chip
    // has confirmed standby (DIO2 = 0), so CTX=0 never meets DIO2=1.
    void fem_pin(int gpio, int level)
    {
        if (gpio == HV43_GPIO_PA_CTX) {
            if (level == 0 && state_ != RadioState::off && !standby_confirmed_) return;
            ctx_ = level;
        }
        port_.write_pin(gpio, level);
    }

    bool wait_busy()
    {
        const std::uint64_t started = port_.now_us();
        while (port_.read_pin(HV43_GPIO_LORA_BUSY) != 0) {
            if (port_.now_us() - started >= kBusyTimeoutUs) {
                error_ = RadioError::busy_timeout;
                return false;
            }
            port_.delay_us(10);
        }
        return true;
    }

    bool transfer(const std::uint8_t* out, std::uint8_t* in, std::size_t bytes)
    {
        if (bytes == 0 || bytes > kMaxTransferBytes) {
            error_ = RadioError::spi_too_long;
            return false;
        }
        if (!wait_busy()) return false;
        // Any command can move the chip out of standby; confirm it again.
        if (out[0] != sx::kGetStatus) standby_confirmed_ = false;
        if (!port_.transfer(out, in, bytes)) {
            error_ = RadioError::spi_failure;
            return false;
        }
        if (bytes > 1) last_status_ = in[1];
        return true;
    }

    bool write(const std::uint8_t* out, std::size_t bytes)
    {
        if (bytes > sizeof(scratch_out_)) return false;
        return transfer(out, scratch_in_, bytes);
    }

    bool command(std::initializer_list<std::uint8_t> bytes)
    {
        std::size_t count = 0;
        for (const auto byte : bytes) scratch_out_[count++] = byte;
        return transfer(scratch_out_, scratch_in_, count);
    }

    bool device_errors_clean()
    {
        const std::uint8_t out[4] = {sx::kGetDeviceErrors, 0, 0, 0};
        std::uint8_t in[4]{};
        if (!transfer(out, in, sizeof(out))) return false;
        device_errors_ = static_cast<std::uint16_t>((in[2] << 8) | in[3]);
        if (device_errors_ != 0 || sx::command_failed(in[1])) {
            error_ = RadioError::chip_error;
            return false;
        }
        return true;
    }

    bool standby_confirmed()
    {
        const std::uint8_t out[2] = {sx::kGetStatus, 0};
        std::uint8_t in[2]{};
        if (!transfer(out, in, sizeof(out))) return false;
        const std::uint8_t mode = sx::chip_mode(in[1]);
        if ((mode != sx::kModeStandbyRc && mode != sx::kModeStandbyXosc) || sx::command_failed(in[1])) {
            error_ = RadioError::not_standby;
            standby_confirmed_ = false;
            return false;
        }
        standby_confirmed_ = true;
        return true;
    }

    bool set_frequency(std::uint32_t hz)
    {
        const std::uint32_t steps = sx::frequency_steps(hz);
        const std::uint8_t out[5] = {sx::kSetRfFrequency, static_cast<std::uint8_t>(steps >> 24),
                                     static_cast<std::uint8_t>(steps >> 16),
                                     static_cast<std::uint8_t>(steps >> 8), static_cast<std::uint8_t>(steps)};
        return write(out, sizeof(out));
    }

    // Every SetTxParams goes through here and is refused above the cap.
    bool set_tx_power(std::int8_t dbm)
    {
        if (!within_cap(cap_, dbm)) {
            error_ = RadioError::power_refused;
            return false;
        }
        const std::uint8_t out[3] = {sx::kSetTxParams, static_cast<std::uint8_t>(dbm), sx::kRamp200Us};
        return write(out, sizeof(out));
    }

    bool set_modulation()
    {
        const std::uint8_t out[5] = {sx::kSetModulationParams, profile_->spreading_factor,
                                     bandwidth_code(profile_->bandwidth_hz),
                                     static_cast<std::uint8_t>(profile_->coding_rate_denominator - 4),
                                     static_cast<std::uint8_t>(profile_->ldro_enabled ? 1 : 0)};
        return write(out, sizeof(out));
    }

    bool set_packet(std::uint8_t payload_bytes)
    {
        const std::uint8_t out[7] = {sx::kSetPacketParams,
                                     static_cast<std::uint8_t>(profile_->preamble_symbols >> 8),
                                     static_cast<std::uint8_t>(profile_->preamble_symbols),
                                     0x00,  // explicit header
                                     payload_bytes,
                                     static_cast<std::uint8_t>(profile_->crc_bytes != 0 ? 1 : 0),
                                     0x00};  // standard IQ
        // 15.4: standard IQ needs bit 2 of 0x0736 set.
        return write(out, sizeof(out)) && update_register(sx::kRegIqPolarity, 0x04, 0x04);
    }

    bool set_irq()
    {
        const std::uint8_t out[9] = {sx::kSetDioIrqParams,
                                     static_cast<std::uint8_t>(sx::kIrqMask >> 8),
                                     static_cast<std::uint8_t>(sx::kIrqMask),
                                     static_cast<std::uint8_t>(sx::kDio1Mask >> 8),
                                     static_cast<std::uint8_t>(sx::kDio1Mask),
                                     0, 0, 0, 0};
        return write(out, sizeof(out));
    }

    bool clear_irq() { return command({sx::kClearIrqStatus, 0xFF, 0xFF}); }

    bool read_irq(std::uint16_t& irq)
    {
        const std::uint8_t out[4] = {sx::kGetIrqStatus, 0, 0, 0};
        std::uint8_t in[4]{};
        if (!transfer(out, in, sizeof(out))) return false;
        irq = static_cast<std::uint16_t>((in[2] << 8) | in[3]);
        return true;
    }

    bool read_register(std::uint16_t address, std::uint8_t& value)
    {
        const std::uint8_t out[5] = {sx::kReadRegister, static_cast<std::uint8_t>(address >> 8),
                                     static_cast<std::uint8_t>(address), 0, 0};
        std::uint8_t in[5]{};
        if (!transfer(out, in, sizeof(out))) return false;
        value = in[4];
        return true;
    }

    bool write_register(std::uint16_t address, std::uint8_t value)
    {
        const std::uint8_t out[4] = {sx::kWriteRegister, static_cast<std::uint8_t>(address >> 8),
                                     static_cast<std::uint8_t>(address), value};
        return write(out, sizeof(out));
    }

    bool write_register2(std::uint16_t address, std::uint8_t first, std::uint8_t second)
    {
        const std::uint8_t out[5] = {sx::kWriteRegister, static_cast<std::uint8_t>(address >> 8),
                                     static_cast<std::uint8_t>(address), first, second};
        return write(out, sizeof(out));
    }

    // Read, change only the bits in mask, write back.
    bool update_register(std::uint16_t address, std::uint8_t mask, std::uint8_t bits)
    {
        std::uint8_t value = 0;
        if (!read_register(address, value)) return false;
        return write_register(address, static_cast<std::uint8_t>((value & ~mask) | (bits & mask)));
    }

    // WriteBuffer (opcode, offset, data) in frames of at most
    // kMaxTransferBytes, from TX base address 0 upwards; each frame waits for
    // BUSY low in transfer().
    bool write_buffer(const std::uint8_t* data, std::size_t bytes)
    {
        constexpr std::size_t kChunk = kMaxTransferBytes - 2;
        for (std::size_t done = 0; done < bytes;) {
            const std::size_t n = bytes - done < kChunk ? bytes - done : kChunk;
            scratch_out_[0] = sx::kWriteBuffer;
            scratch_out_[1] = static_cast<std::uint8_t>(done);
            for (std::size_t i = 0; i < n; ++i) scratch_out_[2 + i] = data[done + i];
            if (!transfer(scratch_out_, scratch_in_, n + 2)) return false;
            done += n;
        }
        return true;
    }

    // ReadBuffer (opcode, offset, NOP status, data) in frames of at most
    // kMaxTransferBytes. The offset wraps at 256 like the chip's buffer.
    bool read_buffer(std::uint8_t offset, std::uint8_t* destination, std::size_t bytes)
    {
        constexpr std::size_t kChunk = kMaxTransferBytes - 3;
        for (std::size_t done = 0; done < bytes;) {
            const std::size_t n = bytes - done < kChunk ? bytes - done : kChunk;
            scratch_out_[0] = sx::kReadBuffer;
            scratch_out_[1] = static_cast<std::uint8_t>(offset + done);
            for (std::size_t i = 2; i < n + 3; ++i) scratch_out_[i] = 0;
            if (!transfer(scratch_out_, scratch_in_, n + 3)) return false;
            for (std::size_t i = 0; i < n; ++i) destination[done + i] = scratch_in_[3 + i];
            done += n;
        }
        return true;
    }

    // C, step 11 and 12, from confirmed standby: CTX for the receive mode,
    // wait, then continuous receive.
    bool enter_receive()
    {
        if (!standby_confirmed_ && !standby_confirmed()) return fail();
        fem_pin(HV43_GPIO_PA_CTX, lna_ ? 0 : 1);
        port_.delay_us(kCtxReceiveSettleUs);
        if (!clear_irq() || !command({sx::kSetRx, 0xFF, 0xFF, 0xFF})) return fail();
        state_ = RadioState::receiving;
        return true;
    }

    bool fail()
    {
        if (error_ == RadioError::none) error_ = RadioError::chip_error;
        fault_off();
        return false;
    }

    ServiceEvent fault_event()
    {
        (void)fail();
        ServiceEvent event{};
        event.kind = ServiceEvent::Kind::fault;
        return event;
    }

    // Without a confirmed chip state: CSD first (shutdown whatever CTX and
    // CPS are), then the SX1262 reset (ends any transmit, so DIO2 drops),
    // then CTX, then the supply last (no control pin high without Vfem).
    // No further SPI command is sent; the radio stays off until stop() and
    // a new start().
    void fault_off()
    {
        state_ = RadioState::fault;
        port_.write_pin(HV43_GPIO_PA_CSD, 0);
        port_.write_pin(HV43_GPIO_LORA_RST, 0);
        port_.write_pin(HV43_GPIO_PA_CTX, 0);
        ctx_ = 0;
        port_.write_pin(HV43_GPIO_VFEM_CTRL, 0);
        standby_confirmed_ = false;
    }

    RadioPort& port_;
    const radio::RadioProfile* profile_{nullptr};
    PowerCap cap_{kNoTransmit};
    RadioState state_{RadioState::off};
    RadioError error_{RadioError::none};
    bool lna_{false};
    bool standby_confirmed_{false};
    int ctx_{0};
    std::int8_t tx_dbm_{0};
    std::int8_t highest_completed_{0};
    bool any_completed_{false};
    std::uint64_t tx_started_us_{0};
    std::uint8_t last_status_{0};
    std::uint16_t device_errors_{0};
    ReceivedFrame frame_{};
    std::uint8_t rx_[kMtu]{};
    std::uint8_t scratch_out_[kMaxTransferBytes]{};
    std::uint8_t scratch_in_[kMaxTransferBytes]{};
};

}  // namespace opentrail::target::heltec_v43
