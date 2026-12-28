#pragma once

// MeshTrail on the Heltec WiFi LoRa 32 V4: one application, two boards (D-371),
// and the ELECROW ThinkNode G3 for the gateway build only (D-396).
//
// The board is chosen when the image is built (OPENTRAIL_BOARD in the target's
// CMakeLists.txt: heltec_v4_2, the default, heltec_v4_3 or thinknode_g3).
// Everything above the board layer is the same code. The Heltec boards differ in:
//  - the LoRa front end: V4.2 GC1109 (GPIO7, GPIO2, GPIO46), V4.3 KCT8103L
//    (Vfem GPIO7, CSD GPIO2, CTX GPIO5, CPS from SX1262 DIO2; GPIO46 is a
//    header pin and never driven);
//  - the SX1262 transmit setting (below);
//  - V4.3 only: the radio-off hold from the second-stage bootloader on, as in
//    the V4.3 radio-off and radio check images.
// OLED, Vext, button, GNSS and battery pins are the same nets on both
// (docs/firmwright/devices/heltec-v4.3/PINMAP.md).
//
// The ThinkNode G3 (docs/firmware/THINKNODE_G3_TARGET.md) has an ESP32-S3 with
// 8 MB flash and 8 MB octal PSRAM, an ELECROW LR1262 (SX1262 family) and no
// screen, GNSS or battery input. Its radio pins differ, and several Heltec
// pins are its radio or PSRAM pins (OLED reset 21 is its radio reset, GNSS RX 39
// its radio NSS, GNSS reset 42 its radio SCK, Vext 36 an octal PSRAM line), so
// on a G3 build the screen, GNSS, battery and Heltec board probe touch no pin.
// Its LR1262 is the US915 (902-928 MHz) variant, the band of the bench profile.
//
// Header only and free of ESP-IDF: the host tests check both selections.

#include <cstdint>

#include "../../heltec_v43_radio_check/board/hv43_radio.hpp"
#include "board_kind.hpp"
#include "opentrail/radio_profile.hpp"

namespace opentrail::target::heltec_v4_bench {

// SX1262 SetTxParams settings in dBm, before the board's front end, on the
// D-135 bench profile (925.1 MHz, 500 kHz) that both boards use.
//
// V4.2 (GC1109, about 30 dB of gain behind a 17 dB pad): -2, where the F5 R1
// driver had 2. Since I-554 every frame leaves with the front end working. Setting
// 2 is then about 13 to 15 dBm at the connector, above the 0.0155 W (11.9 dBm)
// of the DTS grant; -2 is about 9 to 11 dBm. Both are estimates from Heltec's
// formula and the schematic; conducted power is still to be measured.
inline constexpr std::int8_t kV42BenchTxDbm = -2;
// V4.3 (KCT8103L, about +13 dB, no transmit bypass): the CAP is the highest
// SX1262 setting that passed board C's output check on 2026-12-09 (settings
// -9 to -5 dBm, board B receiving; Portfolio HELTEC-V4.3 log, 2026-12-09 row;
// Trail docs/firmwright/devices/heltec-v4.3/JOURNAL.md W-011). Settings -4 dBm
// and up need the owner bench first (I-243). The FCC grant cap for this
// profile is higher (-3 dBm, heltec_v43::kBenchDtsCapDbm, W-009); this one
// is the tested limit and the stricter of the two.
inline constexpr std::int8_t kV43TestedCapDbm = -5;
inline constexpr std::int8_t kV43BenchTxDbm = kV43TestedCapDbm;
// G3 (LR1262, no external amplifier known): 2 dBm, the lowest setting the
// Heltec V4.2 bench used and the Trail-Server G3 bench plan proposed; enough
// for a bench across a room.
inline constexpr std::int8_t kG3BenchTxDbm = 2;

[[nodiscard]] constexpr const radio::RadioProfile& bench_profile() {
    return *radio::radio_profile(radio::RadioProfileId::bench_us915_v2);
}

// Whether a board may ever use this SX1262 transmit setting on the bench profile.
[[nodiscard]] constexpr bool tx_dbm_allowed(HeltecBoard board, int dbm) {
    if (board == HeltecBoard::thinknode_g3) return dbm == kG3BenchTxDbm;
    if (board == HeltecBoard::v4_3) {
        return dbm >= heltec_v43::kSx1262MinimumDbm && dbm <= kV43TestedCapDbm &&
               heltec_v43::within_cap(
                   heltec_v43::power_cap(heltec_v43::BoardIdentity::heltec_v43, bench_profile()), dbm);
    }
    return dbm == kV42BenchTxDbm;
}

// The transmit setting the built board uses.
[[nodiscard]] constexpr std::int8_t bench_tx_dbm(HeltecBoard board) {
    return board == HeltecBoard::thinknode_g3 ? kG3BenchTxDbm
           : board == HeltecBoard::v4_3       ? kV43BenchTxDbm
                                              : kV42BenchTxDbm;
}

static_assert(tx_dbm_allowed(HeltecBoard::v4_3, bench_tx_dbm(HeltecBoard::v4_3)));
static_assert(tx_dbm_allowed(HeltecBoard::v4_2, bench_tx_dbm(HeltecBoard::v4_2)));
// Neither board ever runs the other's setting.
static_assert(!tx_dbm_allowed(HeltecBoard::v4_3, kV42BenchTxDbm));
static_assert(!tx_dbm_allowed(HeltecBoard::v4_2, kV43BenchTxDbm));
static_assert(kV43TestedCapDbm < heltec_v43::kBenchDtsCapDbm);
static_assert(tx_dbm_allowed(HeltecBoard::thinknode_g3, bench_tx_dbm(HeltecBoard::thinknode_g3)));
static_assert(!tx_dbm_allowed(HeltecBoard::thinknode_g3, kV43BenchTxDbm));
static_assert(state_partition(HeltecBoard::thinknode_g3).address + state_partition(HeltecBoard::thinknode_g3).bytes <=
              kG3FlashBytes);

// The board check before the radio starts: the V4.3 CSD probe
// (heltec_v43::probe_board, W-009), which tells a V4.3 from anything else by
// the pull-up of GPIO2 to the switched front-end rail. A V4.3 image runs its
// radio only on a board the probe identifies as V4.3; a V4.2 image only on a
// board it does not. A G3 image never runs that probe (GPIO2 and GPIO7 are
// unknown nets there): its check is the memory size (g3_memory_matches), and
// its radio runs only when that matched.
[[nodiscard]] constexpr bool radio_allowed(HeltecBoard built, heltec_v43::BoardIdentity probed,
                                           bool g3_memory = false) {
    if (built == HeltecBoard::thinknode_g3) {
        return g3_memory && probed == heltec_v43::BoardIdentity::unidentified;
    }
    return built == HeltecBoard::v4_3 ? probed == heltec_v43::BoardIdentity::heltec_v43
                                      : probed != heltec_v43::BoardIdentity::heltec_v43;
}

}  // namespace opentrail::target::heltec_v4_bench
