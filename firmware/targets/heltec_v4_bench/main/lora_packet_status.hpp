#pragma once

// Decodes the SX126x GetPacketStatus reply for LoRa packets (Semtech SX1261/2
// datasheet, GetPacketStatus): byte 0 RssiPkt (-value/2 dBm), byte 1 SnrPkt
// (signed, value/4 dB), byte 2 SignalRssiPkt (-value/2 dBm). Header-only so the
// host tests can check it without RadioLib.
//
// I-512: RssiPkt is all power in the channel while the packet arrived, the
// noise included. Below 0 dB SNR it is mostly noise (range walk 2026-12-23:
// -76 dBm read for a signal at -83 dBm), so there the signal's own level
// (SignalRssiPkt) is reported. Above 0 dB the two agree.

#include <algorithm>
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
    if (out.snr_db_quarter < 0) {
        const auto signal = static_cast<std::int16_t>(-static_cast<int>(status[2]) / 2);
        out.rssi_dbm = std::min(out.rssi_dbm, signal);  // never above the total
    }
}

// I-512: the channel power between packets (GetRssiInst, same -value/2 dBm
// scale), since the last take(). A reading can fall inside another board's
// packet; the lowest one is the noise floor.
class ChannelNoise {
public:
    void add(std::uint8_t raw) {
        const int dbm = -static_cast<int>(raw) / 2;
        lowest_ = count_ == 0 ? dbm : std::min(lowest_, dbm);
        sum_ += dbm;
        ++count_;
    }
    struct Reading {
        int lowest_dbm{0};
        int average_dbm{0};
        std::uint32_t count{0};  // 0: no reading, the levels mean nothing
    };
    Reading take() {
        const Reading out{lowest_, count_ == 0 ? 0 : static_cast<int>(sum_ / static_cast<std::int64_t>(count_)), count_};
        *this = {};
        return out;
    }

private:
    int lowest_{0};
    std::int64_t sum_{0};
    std::uint32_t count_{0};
};

}  // namespace opentrail::target::heltec_v4_bench
