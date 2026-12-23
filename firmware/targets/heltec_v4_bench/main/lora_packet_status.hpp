#pragma once

// Decodes the SX126x GetPacketStatus reply for LoRa packets (Semtech SX1261/2
// datasheet, GetPacketStatus): byte 0 RssiPkt (-value/2 dBm), byte 1 SnrPkt
// (signed, value/4 dB), byte 2 SignalRssiPkt (-value/2 dBm). Header-only so the
// host tests can check it without RadioLib.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/radio_transport.hpp"

namespace opentrail::target::heltec_v4_bench {

inline void decode_lora_packet_status(const std::uint8_t status[3],
                                      radio::LinkMetadata& out) {
    // -RssiPkt/2 rounded toward zero keeps whole dBm (the chip's step is 0.5 dB).
    out.rssi_dbm = static_cast<std::int16_t>(-static_cast<int>(status[0]) / 2);
    out.rssi_valid = true;
    // SNR is kept in quarter dB, which is exactly the chip's unit.
    out.snr_db_quarter = static_cast<std::int16_t>(static_cast<std::int8_t>(status[1]));
    out.snr_valid = true;
}

// I-512: the channel power between packets (GetRssiInst, same -value/2 dBm
// scale), since the last take(). A reading can fall inside another board's
// packet; the median and the lowest show the noise.
class ChannelNoise {
public:
    void add(std::uint8_t raw) {
        kept_[next_] = raw;
        next_ = (next_ + 1) % kept_.size();
        if (count_ < kept_.size()) ++count_;
    }
    struct Reading {
        int median_dbm{0};
        int lowest_dbm{0};
        std::size_t count{0};  // 0: no reading, the levels mean nothing
    };
    Reading take() {
        Reading out{};
        if (count_ != 0) {
            const auto end = kept_.begin() + static_cast<std::ptrdiff_t>(count_);
            std::sort(kept_.begin(), end);
            // The largest raw value is the lowest power.
            out = {-static_cast<int>(kept_[count_ / 2]) / 2, -static_cast<int>(kept_[count_ - 1]) / 2, count_};
        }
        *this = {};
        return out;
    }

private:
    std::array<std::uint8_t, 64> kept_{};  // the newest ones
    std::size_t next_{0};
    std::size_t count_{0};
};

}  // namespace opentrail::target::heltec_v4_bench
