#pragma once

// The board an image of the Heltec V4 bench target is built for, and what that
// board carries (D-371, D-396). Split from heltec_board_selection.hpp so the
// screen, GNSS, battery and storage code can ask without the radio headers.
// Header only and free of ESP-IDF.

#include <cstdint>

#ifndef OPENTRAIL_BOARD_HELTEC_V43
#define OPENTRAIL_BOARD_HELTEC_V43 0
#endif
#ifndef OPENTRAIL_BOARD_THINKNODE_G3
#define OPENTRAIL_BOARD_THINKNODE_G3 0
#endif
#if OPENTRAIL_BOARD_HELTEC_V43 && OPENTRAIL_BOARD_THINKNODE_G3
#error "Build for one board only"
#endif

namespace opentrail::target::heltec_v4_bench {

// The boards this target builds for. The name stays from when it held the
// Heltec boards only; the values are the board byte of the USB update
// descriptor (the G3 build has no update path, and its value matches neither).
enum class HeltecBoard : std::uint8_t {
    v4_2 = 2,
    v4_3 = 3,
    thinknode_g3 = 30,
};

inline constexpr HeltecBoard kBuiltBoard = OPENTRAIL_BOARD_THINKNODE_G3 ? HeltecBoard::thinknode_g3
                                           : OPENTRAIL_BOARD_HELTEC_V43 ? HeltecBoard::v4_3
                                                                        : HeltecBoard::v4_2;

// The name in the boot identity line (lu_ident board=...) and the board check line.
[[nodiscard]] constexpr const char* board_name(HeltecBoard board) {
    return board == HeltecBoard::thinknode_g3 ? "thinknode-g3"
           : board == HeltecBoard::v4_3       ? "heltec-v4.3"
                                              : "heltec-v4.2";
}

// What the board carries besides the radio. The G3 has none of these; its
// drivers return "unavailable" without touching a pin.
[[nodiscard]] constexpr bool board_has_display(HeltecBoard board) { return board != HeltecBoard::thinknode_g3; }
[[nodiscard]] constexpr bool board_has_gnss(HeltecBoard board) { return board != HeltecBoard::thinknode_g3; }
[[nodiscard]] constexpr bool board_has_battery_input(HeltecBoard board) {
    return board != HeltecBoard::thinknode_g3;
}

// SX1262 wiring: SPI SCK, MISO, MOSI; NSS, DIO1, reset, BUSY.
struct RadioPins {
    int sck, miso, mosi, nss, dio1, reset, busy;
};
// Heltec V4.2 and V4.3 (both schematics, PINMAP.md).
inline constexpr RadioPins kHeltecRadioPins{9, 11, 10, 8, 14, 12, 13};
// ThinkNode G3. Sources and what is still unproven: THINKNODE_G3_TARGET.md
// ("Pin map"). SPI, reset and BUSY answered the September 2026 SPI probes; all
// seven are in the factory firmware's own pin table.
inline constexpr RadioPins kG3RadioPins{42, 41, 40, 39, 15, 21, 47};
// G3: LR1262 pad 16 VDD_SW (RF switch supply, high = on), GPIO45 by the same
// reports; pad 15 TX/RX_EN driven from DIO2 (RadioLib's default). GPIO45 is
// an ESP32-S3 strapping pin, read only at reset, so it is driven only after boot.
inline constexpr int kG3RfSwitchSupplyGpio = 45;

[[nodiscard]] constexpr const RadioPins& radio_pins(HeltecBoard board) {
    return board == HeltecBoard::thinknode_g3 ? kG3RadioPins : kHeltecRadioPins;
}

// The voltage the radio puts on DIO3 for its crystal oscillator (TCXO). Heltec
// V4.2 and V4.3: 1.8 V, as in the OT-234 driver. G3: 3.0 V, the setting in its
// factory firmware (OT-0694).
[[nodiscard]] constexpr float tcxo_voltage(HeltecBoard board) {
    return board == HeltecBoard::thinknode_g3 ? 3.0F : 1.8F;
}

// The `ot_state` partition (pairing, groups, counters). The G3 has 8 MB of
// flash, so its table (partitions.thinknode-g3.csv) puts it below 8 MB.
struct StatePartition {
    std::uint32_t address, bytes;
};
[[nodiscard]] constexpr StatePartition state_partition(HeltecBoard board) {
    return board == HeltecBoard::thinknode_g3 ? StatePartition{0x700000, 0x100000}
                                              : StatePartition{0xf00000, 0x100000};
}
// The flash and PSRAM the board check expects on a G3 (ROM reply and the
// September 2026 diagnostic). A Heltec V4 has 16 MB of flash.
inline constexpr std::uint32_t kG3FlashBytes = 8U * 1024U * 1024U;
inline constexpr std::uint32_t kG3PsramBytes = 8U * 1024U * 1024U;
[[nodiscard]] constexpr bool g3_memory_matches(std::uint32_t flash_bytes, std::uint32_t psram_bytes) {
    return flash_bytes == kG3FlashBytes && psram_bytes == kG3PsramBytes;
}

}  // namespace opentrail::target::heltec_v4_bench
