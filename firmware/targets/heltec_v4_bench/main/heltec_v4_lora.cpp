#include "heltec_v4_lora.hpp"

#include <algorithm>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lora_packet_status.hpp"

namespace opentrail::target::heltec_v4_bench {
namespace {

constexpr std::uint32_t kFemPins[Module::RFSWITCH_MAX_PINS] = {
    7, 2, 46, RADIOLIB_NC, RADIOLIB_NC};
// V4.2 (I-554): supply (GPIO7) and CSD (GPIO2) stay on in standby. Switched off
// for only 0.5 ms, the front end sent frames about 30 dB too weak for the next
// 18 to 36 ms (desk test, 2026-12-27). Only stop() and a fault switch it off.
const Module::RfSwitchMode_t kFemModes[] = {
    {Module::MODE_IDLE, {1, 1, 0, 0, 0}},
    {Module::MODE_RX, {1, 1, 0, 0, 0}},
    {Module::MODE_TX, {1, 1, 1, 0, 0}},
    END_OF_MODE_TABLE,
};
// Once at start: the supply before CSD (the GC1109 datasheet allows no control
// pin above its supply; Heltec waits 1 ms), then time for the front end to work
// before the first frame. A start from fully off was not measured, so this is
// almost three times the longest wait the desk test needed.
constexpr std::uint32_t kFemSupplyUs = 2'000;
constexpr std::uint32_t kFemReadyUs = 100'000;
// G3: the LR1262 RF switch supply (VDD_SW) on in receive and transmit, off
// in standby; DIO2 selects transmit or receive (RadioLib's begin() sets DIO2
// as the RF switch).
constexpr std::uint32_t kG3SwitchPins[Module::RFSWITCH_MAX_PINS] = {
    static_cast<std::uint32_t>(kG3RfSwitchSupplyGpio), RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC, RADIOLIB_NC};
const Module::RfSwitchMode_t kG3SwitchModes[] = {
    {Module::MODE_IDLE, {0, 0, 0, 0, 0}},
    {Module::MODE_RX, {1, 0, 0, 0, 0}},
    {Module::MODE_TX, {1, 0, 0, 0, 0}},
    END_OF_MODE_TABLE,
};
constexpr bool kG3 = kBuiltBoard == HeltecBoard::thinknode_g3;
constexpr RadioPins kPins = radio_pins(kBuiltBoard);
constexpr int kDio1Pin = kPins.dio1;
constexpr int kNssPin = kPins.nss;
constexpr int kBusyPin = kPins.busy;
constexpr std::int64_t kBusyTimeoutUs = 20'000;
// V4.3: the same SX1262 wiring as V4.2 (the two schematics, PINMAP.md).
static_assert(HV43_GPIO_LORA_NSS == kHeltecRadioPins.nss && HV43_GPIO_LORA_DIO1 == kHeltecRadioPins.dio1 &&
              HV43_GPIO_LORA_BUSY == kHeltecRadioPins.busy && HV43_GPIO_LORA_RST == kHeltecRadioPins.reset &&
              HV43_GPIO_LORA_SCK == kHeltecRadioPins.sck && HV43_GPIO_LORA_MISO == kHeltecRadioPins.miso &&
              HV43_GPIO_LORA_MOSI == kHeltecRadioPins.mosi);
// G3: the RF switch supply is none of the radio's own pins.
constexpr std::uint64_t kG3FrontEndMask = 1ULL << kG3RfSwitchSupplyGpio;
static_assert(kG3RfSwitchSupplyGpio != kG3RadioPins.nss && kG3RfSwitchSupplyGpio != kG3RadioPins.dio1 &&
              kG3RfSwitchSupplyGpio != kG3RadioPins.reset && kG3RfSwitchSupplyGpio != kG3RadioPins.busy);
// V4.3 front-end outputs. GPIO46 (V4.2 CPS) is never one of them.
constexpr std::uint64_t kV43FrontEndMask =
    (1ULL << HV43_GPIO_VFEM_CTRL) | (1ULL << HV43_GPIO_PA_CSD) | (1ULL << HV43_GPIO_PA_CTX);
constexpr std::uint64_t kV42FrontEndMask = (1ULL << 7) | (1ULL << 2) | (1ULL << 46);
static_assert((kV43FrontEndMask & (1ULL << 46)) == 0);
// D-135 interim MeshTrail bench profile (US915 only). Both endpoints need
// this profile. The power is an SX1262 command, before the board's front end,
// chosen per board (heltec_board_selection.hpp).
constexpr struct {
    unsigned version{2};
    std::uint32_t frequency_hz{925'100'000};
    unsigned bandwidth_khz{500};
    std::uint8_t spreading_factor{7};
    std::uint8_t coding_rate_denominator{5};
    std::uint8_t sync_word{0x12};
    std::int8_t power_dbm{bench_tx_dbm(kBuiltBoard)};
    std::uint16_t preamble_symbols{8};
    unsigned crc_bytes{2};
    bool ldro_enabled{false};
} kBenchProfile;
static_assert(kBenchProfile.frequency_hz == bench_profile().first_channel_hz &&
              kBenchProfile.bandwidth_khz * 1000U == bench_profile().bandwidth_hz &&
              kBenchProfile.spreading_factor == bench_profile().spreading_factor &&
              kBenchProfile.sync_word == bench_profile().sync_word);
static_assert(tx_dbm_allowed(kBuiltBoard, kBenchProfile.power_dbm),
              "the transmit setting must be one this board may use");

// A 255-byte frame takes about 100 ms. Allow time to service a latched TX_DONE.
constexpr std::uint64_t kMaximumTransmitMs = 2000;
// Four CAD symbols take about 1 ms at SF7/BW500. Bound missing DIO1 separately.
constexpr std::int64_t kCadTimeoutUs = 30'000;

}  // namespace

void HeltecV4Lora::fem_off() {
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        front_end_.fault();
        return;
    }
    if constexpr (kG3) {
        (void)gpio_set_level(static_cast<gpio_num_t>(kG3RfSwitchSupplyGpio), 0);
        return;
    }
    for (const auto pin : {7, 2, 46}) {
        (void)gpio_set_level(static_cast<gpio_num_t>(pin), 0);
    }
}

void HeltecV4Lora::FrontEndPins::write_pin(int gpio, int level) {
    if (gpio != HV43_GPIO_PA_CSD && gpio != HV43_GPIO_PA_CTX && gpio != HV43_GPIO_VFEM_CTRL &&
        gpio != HV43_GPIO_LORA_RST) {
        return;
    }
    (void)gpio_set_level(static_cast<gpio_num_t>(gpio), level);
}

void HeltecV4Lora::FrontEndPins::delay_us(std::uint32_t us) { hal_.delayMicroseconds(us); }

bool HeltecV4Lora::standby_confirmed() {
    const auto started_us = esp_timer_get_time();
    while (hal_.digitalRead(kBusyPin) != 0) {
        if (esp_timer_get_time() - started_us >= kBusyTimeoutUs) return false;
        hal_.yield();
    }
    // GetStatus: opcode, then one NOP that returns the status (the same
    // two-byte frame as the radio check image's standby check).
    std::uint8_t out[2] = {heltec_v43::sx::kGetStatus, 0x00};
    std::uint8_t in[2] = {};
    hal_.spiBeginTransaction();
    hal_.digitalWrite(kNssPin, 0);
    hal_.spiTransfer(out, sizeof(out), in);
    hal_.digitalWrite(kNssPin, 1);
    hal_.spiEndTransaction();
    const auto mode = heltec_v43::sx::chip_mode(in[1]);
    return (mode == heltec_v43::sx::kModeStandbyRc || mode == heltec_v43::sx::kModeStandbyXosc) &&
           !heltec_v43::sx::command_failed(in[1]);
}

void HeltecV4Lora::discard_queued() {
    if (tx_bytes_ == 0) return;
    tx_bytes_ = 0;
    ++counters_.tx_prelaunch_dropped;
}

void HeltecV4Lora::fault() {
    // After a failed SPI command no further command is issued; the front end
    // is powered down directly and the transport stays off until restart.
    running_ = transmitting_ = receiving_ = false;
    faulted_ = true;
    last_error_ = radio::RadioError::io_failure;
    fem_off();
    discard_queued();
    rx_count_ = 0;
}

bool HeltecV4Lora::ok(std::int16_t result) {
    if (result == RADIOLIB_ERR_NONE) return true;
    fault();
    return false;
}

bool HeltecV4Lora::arm_receive() {
    if (!ok(radio_.startReceive())) return false;
    receiving_ = true;
    header_since_ms_.reset();
    return true;
}

// Bench only. Reception ends here and starts again: is a frame on its way in?
void HeltecV4Lora::note_restart() {
    if (!measure_noise_ || !receiving_) return;
    std::uint8_t raw = 0;
    if (!ok(module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_RSSI_INST, &raw, 1))) return;
    if (-static_cast<int>(raw) / 2 > kChannelInUseDbm) ++counters_.rx_restarts_busy;
}

bool HeltecV4Lora::read_chip_counts(ChipPacketCounts& out) {
    if (!running_) return false;
    std::uint8_t raw[6]{};
    if (!ok(module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_STATS, raw, sizeof(raw)))) return false;
    const auto word = [&](std::size_t at) { return static_cast<std::uint16_t>((raw[at] << 8) | raw[at + 1]); };
    out = {word(0), word(2), word(4)};
    return true;
}

bool HeltecV4Lora::start() {
    if (running_ || faulted_) return false;
    // D-371: never run this board's radio settings on the other board.
    if (!board_check_passed()) {
        last_error_ = radio::RadioError::not_ready;
        ESP_LOGE("lora_link", "radio refused: built for %s, board check %s",
                 board_name(kBuiltBoard),
                 !board_checked_ ? "not run"
                 : kG3 ? (g3_memory_ ? "found G3 memory" : "found other memory (not a G3)")
                 : probed_board_ == heltec_v43::BoardIdentity::heltec_v43 ? "found heltec-v4.3"
                                                                          : "found not heltec-v4.3");
        return false;
    }
    gpio_config_t config{};
    config.pin_bit_mask = kG3                                ? kG3FrontEndMask
                          : kBuiltBoard == HeltecBoard::v4_3 ? kV43FrontEndMask
                                                             : kV42FrontEndMask;
    config.mode = GPIO_MODE_OUTPUT;
    config.pull_up_en = GPIO_PULLUP_DISABLE;
    config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    config.intr_type = GPIO_INTR_DISABLE;
    if (gpio_config(&config) != ESP_OK) {
        faulted_ = true;
        last_error_ = radio::RadioError::io_failure;
        return false;
    }
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        // Shutdown with the supply off while the SX1262 is configured. No
        // RadioLib switch table: RadioLib's begin() sets DIO2 as the RF
        // switch (CPS), and this driver sequences Vfem, CSD and CTX itself.
        front_end_.hold();
    } else if constexpr (kG3) {
        fem_off();
        module_.setRfSwitchTable(kG3SwitchPins, kG3SwitchModes);
    } else {
        fem_off();  // on after begin(), below
    }
    // TCXO voltage of the board, regulator LDO off (DC-DC), as in the OT-234 driver.
    constexpr auto& profile = kBenchProfile;
    constexpr float frequency_mhz = static_cast<float>(profile.frequency_hz / 1'000'000.0);
    if (!ok(radio_.begin(frequency_mhz, static_cast<float>(profile.bandwidth_khz),
                         profile.spreading_factor, profile.coding_rate_denominator,
                         profile.sync_word, profile.power_dbm, profile.preamble_symbols,
                         tcxo_voltage(kBuiltBoard), false)) ||
        !ok(radio_.explicitHeader()) || !ok(radio_.setCRC(profile.crc_bytes)) ||
        !ok(radio_.forceLDRO(profile.ldro_enabled))) {
        return false;
    }
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        // Front end on only from confirmed standby: Vfem, 1 ms, CSD, 1 ms;
        // CTX stays 0 (receive with the LNA).
        if (!front_end_.power_on(standby_confirmed())) {
            fault();
            return false;
        }
        ESP_LOGI("lora_link",
                 "board=%s front_end=kct8103l tx_setpoint_dbm=%d tx_cap_dbm=%d "
                 "(highest setting passed on board C, 2026-12-09; I-243)",
                 board_name(kBuiltBoard), static_cast<int>(profile.power_dbm),
                 static_cast<int>(kV43TestedCapDbm));
    }
    if constexpr (kBuiltBoard == HeltecBoard::v4_2) {
        (void)gpio_set_level(static_cast<gpio_num_t>(7), 1);
        hal_.delayMicroseconds(kFemSupplyUs);
        (void)gpio_set_level(static_cast<gpio_num_t>(2), 1);
        hal_.delayMicroseconds(kFemReadyUs);
        module_.setRfSwitchTable(kFemPins, kFemModes);
    }
    if constexpr (kG3) {
        ESP_LOGI("lora_link", "board=%s radio=lr1262 tx_setpoint_dbm=%d",
                 board_name(kBuiltBoard), static_cast<int>(profile.power_dbm));
    }
    running_ = true;
    last_error_ = radio::RadioError::none;
    if (!arm_receive()) return false;
    ESP_LOGI("lora_link",
             "bench profile=%u frequency_hz=%lu bandwidth_khz=%u sf=%u "
             "cr=4/%u preamble=%u sync=0x%02x tx_setpoint_dbm=%d",
             profile.version, static_cast<unsigned long>(profile.frequency_hz),
             profile.bandwidth_khz, static_cast<unsigned>(profile.spreading_factor),
             static_cast<unsigned>(profile.coding_rate_denominator),
             static_cast<unsigned>(profile.preamble_symbols),
             static_cast<unsigned>(profile.sync_word), static_cast<int>(profile.power_dbm));
    return true;
}

void HeltecV4Lora::stop() {
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        const bool standby = running_ && radio_.standby() == RADIOLIB_ERR_NONE && standby_confirmed();
        front_end_.off(standby);
    } else {
        if (running_) (void)radio_.standby();
        fem_off();
    }
    running_ = transmitting_ = receiving_ = false;
    discard_queued();
    rx_count_ = 0;
}

radio::TransportStatus HeltecV4Lora::status() const {
    radio::RadioState state = radio::RadioState::offline;
    if (faulted_) {
        state = radio::RadioState::fault;
    } else if (running_) {
        state = transmitting_ ? radio::RadioState::transmitting
                              : radio::RadioState::receiving;
    }
    return {state,
            last_error_,
            kMtu,
            tx_bytes_ != 0 ? 1U : 0U,
            rx_count_,
            counters_.tx_completed,
            counters_.rx_frames,
            counters_.rx_errors + counters_.rx_dropped};
}

radio::SendResult HeltecV4Lora::send_as(radio::ByteView frame, std::uint64_t, radio::AirPriority priority) {
    if (!running_) return {radio::RadioError::not_ready, 0};
    if (frame.data == nullptr || frame.size == 0) {
        return {radio::RadioError::invalid_argument, 0};
    }
    if (frame.size > tx_.size()) return {radio::RadioError::payload_too_large, 0};
    if (tx_bytes_ != 0 || transmitting_) return {radio::RadioError::queue_full, 0};
    std::copy_n(frame.data, frame.size, tx_.begin());
    tx_bytes_ = frame.size;
    tx_priority_ = priority;
    access_started_ = false;
    return {radio::RadioError::none, frame.size};
}

radio::ReceiveResult HeltecV4Lora::receive(radio::MutableByteView destination) {
    if (rx_count_ == 0) {
        return {running_ ? radio::RadioError::no_data : radio::RadioError::not_ready,
                0, {}};
    }
    const auto& oldest = rx_[rx_first_];
    if (destination.data == nullptr || destination.size < oldest.size) {
        return {radio::RadioError::buffer_too_small, oldest.size, oldest.metadata};
    }
    std::copy_n(oldest.bytes.begin(), oldest.size, destination.data);
    last_packet_status_ = oldest.packet_status;
    rx_first_ = (rx_first_ + 1) % rx_.size();
    --rx_count_;
    return {radio::RadioError::none, oldest.size, oldest.metadata};
}

bool HeltecV4Lora::read_irq(std::uint16_t& irq) {
    std::uint8_t irq_bytes[2]{};
    if (!ok(module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_IRQ_STATUS, irq_bytes, 2))) {
        return false;
    }
    irq = static_cast<std::uint16_t>((irq_bytes[0] << 8) | irq_bytes[1]);
    return true;
}

bool HeltecV4Lora::receive_completed(std::uint16_t irq) const {
    return (irq & RADIOLIB_SX126X_IRQ_RX_DONE) != 0;
}

bool HeltecV4Lora::take_received_frame(std::uint16_t irq, std::uint64_t now_ms) {
    // Review F3: RadioLib's own rule. A header error is fatal only without a
    // valid header (a stale HEADER_ERR can sit latched beside a later good
    // frame, because DIO1 is routed to RX_DONE only). CRC errors and timeouts
    // are always fatal.
    const bool header_bad = (irq & RADIOLIB_SX126X_IRQ_HEADER_ERR) != 0 &&
                            (irq & RADIOLIB_SX126X_IRQ_HEADER_VALID) == 0;
    const bool bad =
        (irq & (RADIOLIB_SX126X_IRQ_CRC_ERR | RADIOLIB_SX126X_IRQ_TIMEOUT)) != 0 ||
        header_bad || !receive_completed(irq);
    std::uint8_t buffer_status[2]{};
    if (!bad &&
        !ok(module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_RX_BUFFER_STATUS,
                                  buffer_status, 2))) {
        return false;
    }
    const std::size_t count = buffer_status[0];
    if (bad || count == 0 || count > kMtu) {
        ++counters_.rx_errors;
        return true;
    }
    if (rx_count_ == rx_.size()) {
        // No earlier frame has been taken yet; drop the new one.
        ++counters_.rx_dropped;
        return true;
    }
    auto& slot = rx_[(rx_first_ + rx_count_) % rx_.size()];
    const std::uint8_t command[2] = {RADIOLIB_SX126X_CMD_READ_BUFFER, buffer_status[1]};
    if (!ok(module_.SPIreadStream(command, 2, slot.bytes.data(), count))) return false;
    slot.metadata = {};
    slot.metadata.received_at_ms = now_ms;
    slot.metadata.frequency_hz = kBenchProfile.frequency_hz;
    slot.metadata.frequency_valid = true;
    // GetPacketStatus (LoRa): RssiPkt, SnrPkt, SignalRssiPkt, decoded directly
    // (RadioLib's getRSSI() reports the third field, the signal RSSI).
    std::uint8_t packet_status[3]{};
    if (!ok(module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_PACKET_STATUS, packet_status, 3))) {
        return false;
    }
    slot.packet_status = {packet_status[0], packet_status[1], packet_status[2]};
    decode_lora_packet_status(packet_status, slot.metadata);
    slot.size = count;
    ++rx_count_;
    ++counters_.rx_frames;
    return true;
}

bool HeltecV4Lora::complete_transmit(std::uint16_t irq) {
    if ((irq & RADIOLIB_SX126X_IRQ_TX_DONE) == 0) return false;
    if (!ok(radio_.finishTransmit())) return true;
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        // CTX back to 0 (LNA receive) only from confirmed standby.
        if (!front_end_.receive_after_transmit(standby_confirmed())) {
            fault();
            return true;
        }
    }
    transmitting_ = false;
    ++counters_.tx_completed;
    (void)arm_receive();
    return true;
}

void HeltecV4Lora::service(std::uint64_t now_ms) {
    if (!running_) return;

    // 1. A transmission in flight: inspect completion before any time check
    //    (review F5: a latched TX_DONE serviced late is a completion, not a
    //    fault). Only a missing completion past the limit is a device fault.
    if (transmitting_) {
        next_noise_ms_ = now_ms + kNoiseMs;
        const bool dio1 = gpio_get_level(static_cast<gpio_num_t>(kDio1Pin)) != 0;
        const bool expired = now_ms - tx_started_ms_ >= kMaximumTransmitMs;
        if (!dio1 && !expired) return;
        std::uint16_t irq = 0;
        if (!read_irq(irq)) return;
        if ((irq & RADIOLIB_SX126X_IRQ_TIMEOUT) != 0) {
            fault();
            return;
        }
        if (complete_transmit(irq)) return;
        if (expired) fault();
        return;
    }

    // 2. Receiving: take any completed frame first.
    if (receiving_ && gpio_get_level(static_cast<gpio_num_t>(kDio1Pin)) != 0) {
        std::uint16_t irq = 0;
        if (!read_irq(irq)) return;
        if (!take_received_frame(irq, now_ms)) return;
        note_restart();
        if (!running_ || !ok(radio_.finishReceive())) return;
        (void)arm_receive();
        next_noise_ms_ = now_ms + kNoiseMs;
        return;
    }

    // 3. Receiving with no packet waiting: read the channel's noise now and then
    //    (bench builds). One short SPI read; the receiver keeps listening.
    if (!measure_noise_) return;
    if (!receiving_) {
        next_noise_ms_ = now_ms + kNoiseMs;
    } else if (now_ms >= next_noise_ms_) {
        next_noise_ms_ = now_ms + kNoiseMs;
        std::uint8_t raw = 0;
        if (!ok(module_.SPIreadStream(RADIOLIB_SX126X_CMD_GET_RSSI_INST, &raw, 1))) return;
        noise_.add(raw);
    }
}

bool HeltecV4Lora::transmit_permitted() const {
    return permission_ != nullptr && permission_(permission_context_);
}

std::int16_t HeltecV4Lora::detect_channel_activity() {
    // Use the same default CAD parameters as scanChannel(), with a bounded
    // wait for DIO1 in place of RadioLib's indefinite wait.
    const auto result = radio_.startChannelScan();
    if (result != RADIOLIB_ERR_NONE) return result;
    const auto started_us = esp_timer_get_time();
    while (gpio_get_level(static_cast<gpio_num_t>(kDio1Pin)) == 0) {
        if (esp_timer_get_time() - started_us >= kCadTimeoutUs) {
            return RADIOLIB_ERR_RX_TIMEOUT;
        }
        hal_.yield();
    }
    return radio_.getChannelScanResult();
}

void HeltecV4Lora::back_off(std::uint64_t now_ms) {
    bool drawn = false;
    const auto random = random_number(drawn);
    if (!drawn || !access_.busy(now_ms, random)) {
        ++counters_.tx_busy_dropped;
        ESP_LOGI("lora_link", "channel busy: given up after %lu ms priority=%u",
                 static_cast<unsigned long>(access_.waited_ms(now_ms)), static_cast<unsigned>(access_.priority()));
        discard_queued();
        return;
    }

    ++counters_.cad_backoffs_scheduled;
}

std::uint32_t HeltecV4Lora::random_number(bool& ok) {
    std::uint32_t random = 0;
    ok = random_.fill(reinterpret_cast<std::uint8_t*>(&random), sizeof(random)).ok();
    return ok ? random : 0;
}

void HeltecV4Lora::raise_queued(radio::AirPriority priority, std::uint64_t now_ms) {
    if (tx_bytes_ == 0 || tx_priority_ <= priority) return;
    tx_priority_ = priority;
    bool drawn = false;
    if (access_started_) access_.raise(priority, now_ms, random_number(drawn));
}

void HeltecV4Lora::launch_queued(std::uint64_t now_ms) {
    if (!running_ || transmitting_ || tx_bytes_ == 0 || rx_count_ != 0) return;
    if (!transmit_permitted()) {
        ++counters_.tx_refused;
        discard_queued();
        return;
    }
    if (!access_started_) {
        access_started_ = true;
        bool drawn = false;
        const auto waits = radio::AirAccess::waits(tx_priority_);
        access_.queued(tx_priority_, now_ms, waits.first_to != 0 ? random_number(drawn) : 0);
    }
    if (!access_.may_try(now_ms)) return;

    // I-633: a frame on its way in (its header was read) is a busy channel. A
    // check would end its reception, so none is made while it can still come.
    std::uint16_t irq = 0;
    if (receiving_) {
        if (!read_irq(irq)) return;
        const bool coming = (irq & RADIOLIB_SX126X_IRQ_HEADER_VALID) != 0 && !receive_completed(irq);
        if (coming && !header_since_ms_) header_since_ms_ = now_ms;
        if (coming && now_ms - *header_since_ms_ < kLongestFrameMs) {
            back_off(now_ms);
            return;
        }
    }

    // Standby ends RX without clearing the IRQs. Preserve a frame that
    // completed after service() but before standby. CAD would clear it.
    const auto started_us = esp_timer_get_time();
    note_restart();
    if (!running_ || !ok(radio_.standby())) return;
    receiving_ = false;
    if (!read_irq(irq)) return;
    if (receive_completed(irq)) {
        if (!take_received_frame(irq, now_ms)) return;
        if (rx_count_ != 0) {
            (void)arm_receive();
            return;
        }
    }

    const auto activity = detect_channel_activity();
    if (activity == RADIOLIB_LORA_DETECTED) {
        const auto elapsed_us = static_cast<std::uint64_t>(esp_timer_get_time() - started_us);
        back_off(now_ms + (elapsed_us + 999U) / 1000U);
        (void)arm_receive();
        return;
    }
    if (activity != RADIOLIB_CHANNEL_FREE) {
        fault();
        return;
    }

    // The region may change during CAD. Ask again immediately before TX.
    if (!transmit_permitted()) {
        ++counters_.tx_refused;
        discard_queued();
        (void)arm_receive();
        return;
    }
    ++counters_.tx_attempts;
    tx_started_ms_ = now_ms;
    const auto queued_bytes = tx_bytes_;
    tx_bytes_ = 0;
    if constexpr (kBuiltBoard == HeltecBoard::v4_3) {
        // CTX = 1 for 2 ms before SetTx (receive bypass, the safe state).
        if (!front_end_.prepare_transmit()) {
            fault();
            return;
        }
    }
    // A failure returned by the TX operation can leave launch uncertain.
    // The pre-launch drop counter covers only a provably unlaunched queue entry.
    if (!ok(radio_.startTransmit(tx_.data(), queued_bytes))) return;
    transmitting_ = true;
}

}  // namespace opentrail::target::heltec_v4_bench
