#pragma once

// Heltec V4.3 KCT8103L front end for the product LoRa transport (D-371).
//
// The same sequence and rules as the V4.3 radio check image, which ran on
// board C on 2026-12-08 and 2026-12-09 (heltec_v43_radio_check/board/
// hv43_radio.hpp; docs/firmwright/devices/heltec-v4.3/JOURNAL.md W-009, W-011):
//  - On: the SX1262 is configured (RadioLib's begin() sets DIO2 as the RF
//    switch, so DIO2 drives CPS) and has confirmed standby; then the Vfem
//    supply, 1 ms, CSD, 1 ms. CTX stays 0: receive with the LNA on.
//  - Before every transmit: CTX = 1 (receive bypass, the safe state) for 2 ms,
//    then SetTx; DIO2 raises CPS inside the chip and the KCT8103L transmits.
//  - After a transmit: CTX = 0 only once the SX1262 has confirmed standby
//    (DIO2 = 0), so CTX = 0 never meets CPS = 1.
//  - Off from confirmed standby: CTX, CSD, then the supply. Fault (no
//    confirmed chip state): CSD first (shutdown whatever CTX and CPS are),
//    SX1262 reset (DIO2 drops), CTX, then the supply last.
// GPIO46, the V4.2 CPS pin, is a header pin on V4.3 and never written.
//
// Header only and free of ESP-IDF: the host tests drive it through a
// recording port.

#include <cstdint>

#include "../../heltec_v43_radio_off/board/heltec_v43_board.h"

namespace opentrail::target::heltec_v4_bench {

class FrontEndPort {
public:
    virtual ~FrontEndPort() = default;
    // Only HV43_GPIO_PA_CSD, PA_CTX, VFEM_CTRL and LORA_RST are ever written.
    virtual void write_pin(int gpio, int level) = 0;
    virtual void delay_us(std::uint32_t us) = 0;
};

class Kct8103lFrontEnd {
public:
    // Waits from the radio check image (Heltec's library values; the
    // KCT8103L timing is not published, research gap U-1).
    static constexpr std::uint32_t kVfemSettleUs = 1'000;
    static constexpr std::uint32_t kCsdSettleUs = 1'000;
    static constexpr std::uint32_t kCtxTransmitSettleUs = 2'000;

    enum class State : std::uint8_t { off, receive, transmit_ready };

    explicit Kct8103lFrontEnd(FrontEndPort& port) : port_(port) {}
    Kct8103lFrontEnd(const Kct8103lFrontEnd&) = delete;
    Kct8103lFrontEnd& operator=(const Kct8103lFrontEnd&) = delete;

    // Shutdown with the supply off, before the SX1262 is configured.
    void hold() {
        port_.write_pin(HV43_GPIO_PA_CSD, 0);
        port_.write_pin(HV43_GPIO_PA_CTX, 0);
        port_.write_pin(HV43_GPIO_VFEM_CTRL, 0);
        ctx_ = 0;
        state_ = State::off;
    }

    // Front end on, receive with the LNA. Only from off, with the SX1262
    // configured and in confirmed standby.
    [[nodiscard]] bool power_on(bool standby_confirmed) {
        if (state_ != State::off || !standby_confirmed) return false;
        port_.write_pin(HV43_GPIO_VFEM_CTRL, 1);
        port_.delay_us(kVfemSettleUs);
        port_.write_pin(HV43_GPIO_PA_CSD, 1);
        port_.delay_us(kCsdSettleUs);
        state_ = State::receive;
        return true;
    }

    // CTX = 1 for 2 ms, immediately before SetTx.
    [[nodiscard]] bool prepare_transmit() {
        if (state_ == State::off) return false;
        port_.write_pin(HV43_GPIO_PA_CTX, 1);
        ctx_ = 1;
        port_.delay_us(kCtxTransmitSettleUs);
        state_ = State::transmit_ready;
        return true;
    }

    // Back to LNA receive after a transmit (or a transmit not launched), only
    // with the SX1262 in confirmed standby. Returns false, leaving CTX = 1,
    // otherwise: the caller then faults.
    [[nodiscard]] bool receive_after_transmit(bool standby_confirmed) {
        if (state_ != State::transmit_ready || !standby_confirmed) return false;
        port_.write_pin(HV43_GPIO_PA_CTX, 0);
        ctx_ = 0;
        state_ = State::receive;
        return true;
    }

    // Front end off. From confirmed standby in the normal order; otherwise as
    // a fault.
    void off(bool standby_confirmed) {
        if (!standby_confirmed) {
            fault();
            return;
        }
        port_.write_pin(HV43_GPIO_PA_CTX, 0);
        port_.write_pin(HV43_GPIO_PA_CSD, 0);
        port_.write_pin(HV43_GPIO_VFEM_CTRL, 0);
        ctx_ = 0;
        state_ = State::off;
    }

    // No confirmed chip state: CSD, SX1262 reset, CTX, supply.
    void fault() {
        port_.write_pin(HV43_GPIO_PA_CSD, 0);
        port_.write_pin(HV43_GPIO_LORA_RST, 0);
        port_.write_pin(HV43_GPIO_PA_CTX, 0);
        port_.write_pin(HV43_GPIO_VFEM_CTRL, 0);
        ctx_ = 0;
        state_ = State::off;
    }

    [[nodiscard]] State state() const { return state_; }
    [[nodiscard]] int ctx() const { return ctx_; }

private:
    FrontEndPort& port_;
    State state_{State::off};
    int ctx_{0};
};

}  // namespace opentrail::target::heltec_v4_bench
