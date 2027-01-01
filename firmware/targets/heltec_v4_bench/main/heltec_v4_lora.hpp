#pragma once

// Heltec V4.2 and V4.3 SX1262 LoRa transport for the product firmware (V1
// checklist F5, step R1; V4.3 since D-371). Moves opaque frames only; identity,
// encryption, retries and acknowledgements belong above
// (opentrail/radio_transport.hpp). The board is chosen at build time
// (heltec_board_selection.hpp); the two differ only in the front end and the
// SX1262 transmit setting.
//
// Driver code is adapted from the heltec_v4_pair_radio_eval driver, which passed
// a two-board radio handshake on 2026-09-15 (OT-234). Unlike that evaluation
// driver it runs continuously: no session deadline and no transmission cap.
// It polls the SX1262 DIO1 line from the application loop (no ISR).

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "heltec_board_selection.hpp"
#include "heltec_v4_radio_hal.hpp"
#include "kct8103l_front_end.hpp"
#include "lora_packet_status.hpp"
#include "opentrail/radio_transport.hpp"
#include "opentrail/secure_random.hpp"

namespace opentrail::target::heltec_v4_bench {

struct LoraCounters {
    std::uint32_t tx_attempts{0};
    std::uint32_t tx_completed{0};
    std::uint32_t rx_frames{0};
    std::uint32_t rx_errors{0};
    std::uint32_t rx_dropped{0};
    std::uint32_t tx_refused{0};  // queued frames dropped because transmit was not permitted
    std::uint32_t tx_busy_dropped{0};  // busy with no further backoff available
    std::uint32_t tx_prelaunch_dropped{0};  // accepted queue entries discarded before TX launch
    // Bench only (measure_noise): reception restarted while the channel was in
    // use, so a frame was probably cut off. Weak frames are not seen: a minimum.
    std::uint32_t rx_restarts_busy{0};
    std::uint32_t cad_backoffs_scheduled{0};  // cumulative actual deferrals, including later drops
};

// Transmit grant, asked at the moment each frame would be launched (review F4).
// Without a grant the driver never transmits; it still receives.
using TransmitPermission = bool (*)(void* context);

// The SX1262's own packet counts since its start (GetStats, 16 bits each). More
// received than this driver read means frames were overwritten in the chip.
struct ChipPacketCounts {
    std::uint16_t received{0};
    std::uint16_t crc_errors{0};
    std::uint16_t header_errors{0};
};

class HeltecV4Lora final : public radio::RadioTransport {
public:
    static constexpr std::size_t kMtu = 255;
    // Received frames that wait for the loop, oldest first.
    static constexpr std::size_t kReceiveQueue = 4;
    // Channel power that means someone is sending. The noise floor at 500 kHz
    // is near -111 dBm.
    static constexpr int kChannelInUseDbm = -100;

    explicit HeltecV4Lora(security::SecureRandomSource& random) : random_(random) {}
    HeltecV4Lora(const HeltecV4Lora&) = delete;
    HeltecV4Lora& operator=(const HeltecV4Lora&) = delete;

    // The board check result (heltec_v43::probe_board; on a G3 build the
    // memory check, g3_memory_matches), given before start(). start() refuses
    // unless it is given and matches the built board (radio_allowed in
    // heltec_board_selection.hpp).
    void set_board_check(heltec_v43::BoardIdentity probed, bool g3_memory = false) {
        board_checked_ = true;
        probed_board_ = probed;
        g3_memory_ = g3_memory;
    }
    [[nodiscard]] bool board_check_passed() const {
        return board_checked_ && radio_allowed(kBuiltBoard, probed_board_, g3_memory_);
    }
    // Configures the front end and the SX1262 and enters receive. Returns false
    // and leaves the radio off (front end unpowered) on any failure.
    [[nodiscard]] bool start();
    // Puts the chip in standby and powers the front end down.
    void stop();
    [[nodiscard]] bool running() const { return running_; }
    // Sets the transmit grant consulted at every launch. A queued frame that is
    // not permitted at launch is dropped and counted (tx_refused).
    void set_transmit_permission(TransmitPermission permission, void* context) {
        permission_ = permission;
        permission_context_ = context;
    }
    [[nodiscard]] LoraCounters counters() const { return counters_; }
    // I-347: SPI transfers that did not run; each one ended in a radio fault.
    [[nodiscard]] std::uint32_t spi_failures() const { return hal_.spi_failures(); }
    // Raw GetPacketStatus bytes of the frame receive() gave last (bench diagnostic).
    [[nodiscard]] std::array<std::uint8_t, 3> last_packet_status() const { return last_packet_status_; }
    // I-512: channel power read while receiving and no packet waits, at most
    // every kNoiseMs; the readings since the last call.
    static constexpr std::uint64_t kNoiseMs = 250;
    // No frame is longer on the air (255 bytes: 100 ms), with a margin.
    static constexpr std::uint64_t kLongestFrameMs = 120;
    void measure_noise(bool on) { measure_noise_ = on; }  // off unless a bench build asks
    [[nodiscard]] ChannelNoise::Reading take_noise() { return noise_.take(); }
    // One short SPI read; false when the radio is off or the read failed.
    [[nodiscard]] bool read_chip_counts(ChipPacketCounts& out);

    [[nodiscard]] std::size_t mtu() const override { return kMtu; }
    [[nodiscard]] radio::TransportStatus status() const override;
    // Without a priority: no wait before the first try, as for an answer.
    radio::SendResult send(radio::ByteView frame, std::uint64_t now_ms) override {
        return send_as(frame, now_ms, radio::AirPriority::prompt);
    }
    radio::SendResult send_as(radio::ByteView frame, std::uint64_t now_ms, radio::AirPriority priority) override;
    // I-633: something this urgent waits behind the queued frame, which then
    // takes its waits. No effect on an empty queue or a more urgent frame.
    void raise_queued(radio::AirPriority priority, std::uint64_t now_ms);
    radio::ReceiveResult receive(radio::MutableByteView destination) override;
    // Poll completions without launching. The app handles receive() and services
    // pairing before it calls launch_queued().
    void service(std::uint64_t now_ms) override;
    void launch_queued(std::uint64_t now_ms);
    // Discard a queued frame when its owner retires. Leaves an in-flight TX alone.
    void discard_queued();

private:
    bool ok(std::int16_t result);
    bool read_irq(std::uint16_t& irq);
    bool receive_completed(std::uint16_t irq) const;
    bool take_received_frame(std::uint16_t irq, std::uint64_t now_ms);
    bool complete_transmit(std::uint16_t irq);
    bool arm_receive();
    void note_restart();
    [[nodiscard]] bool transmit_permitted() const;
    std::int16_t detect_channel_activity();
    void back_off(std::uint64_t now_ms);
    [[nodiscard]] std::uint32_t random_number(bool& ok);
    void fault();
    void fem_off();
    // V4.3: the SX1262 reports standby (GetStatus) after BUSY went low; the
    // KCT8103L CTX may drop to 0 only then (kct8103l_front_end.hpp).
    bool standby_confirmed();

    // V4.3 front-end pins, written through the ESP-IDF GPIO driver.
    class FrontEndPins final : public FrontEndPort {
    public:
        explicit FrontEndPins(HeltecV4RadioHal& hal) : hal_(hal) {}
        void write_pin(int gpio, int level) override;
        void delay_us(std::uint32_t us) override;

    private:
        HeltecV4RadioHal& hal_;
    };

    // Heltec V4.2 wiring (Heltec WIFI_LORA_32_V4): SPI SCK 9, MISO 11, MOSI 10;
    // NSS 8, DIO1 14, RESET 12, BUSY 13; GC1109 front end on GPIO 7, 2, 46.
    // V4.3: the same SX1262 pins (heltec_v43_board.h); KCT8103L front end on
    // GPIO 7 (Vfem), 2 (CSD), 5 (CTX) and SX1262 DIO2 (CPS).
    // ThinkNode G3: SCK 42, MISO 41, MOSI 40; NSS 39, DIO1 15, RESET 21,
    // BUSY 47; RF switch supply GPIO45, TX/RX from DIO2 (radio_pins()).
    // I-347: the product HAL copies SPI through one DMA block made at start.
    HeltecV4RadioHal hal_{radio_pins(kBuiltBoard).sck, radio_pins(kBuiltBoard).miso,
                          radio_pins(kBuiltBoard).mosi};
    Module module_{&hal_, static_cast<std::uint32_t>(radio_pins(kBuiltBoard).nss),
                   static_cast<std::uint32_t>(radio_pins(kBuiltBoard).dio1),
                   static_cast<std::uint32_t>(radio_pins(kBuiltBoard).reset),
                   static_cast<std::uint32_t>(radio_pins(kBuiltBoard).busy)};
    SX1262 radio_{&module_};
    FrontEndPins front_end_pins_{hal_};
    Kct8103lFrontEnd front_end_{front_end_pins_};
    bool board_checked_{false};
    heltec_v43::BoardIdentity probed_board_{heltec_v43::BoardIdentity::unidentified};
    bool g3_memory_{false};

    std::array<std::uint8_t, kMtu> tx_{};
    struct Received {
        std::array<std::uint8_t, kMtu> bytes{};
        std::size_t size{0};
        radio::LinkMetadata metadata{};
        std::array<std::uint8_t, 3> packet_status{};
    };
    std::array<Received, kReceiveQueue> rx_{};
    std::size_t rx_first_{0};
    std::size_t rx_count_{0};
    std::size_t tx_bytes_{0};
    security::SecureRandomSource& random_;
    std::uint64_t tx_started_ms_{0};
    radio::AirAccess access_{};
    radio::AirPriority tx_priority_{radio::AirPriority::prompt};
    std::optional<std::uint64_t> header_since_ms_{};  // a frame on its way in was first seen
    bool access_started_{false};  // its first wait runs from the first chance to launch
    LoraCounters counters_{};
    std::array<std::uint8_t, 3> last_packet_status_{};
    ChannelNoise noise_{};
    bool measure_noise_{false};
    std::uint64_t next_noise_ms_{0};
    radio::RadioError last_error_{radio::RadioError::none};
    bool running_{false};
    bool transmitting_{false};
    bool receiving_{false};
    bool faulted_{false};
    TransmitPermission permission_{nullptr};
    void* permission_context_{nullptr};
};

}  // namespace opentrail::target::heltec_v4_bench
