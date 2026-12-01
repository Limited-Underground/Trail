#pragma once

// Seeed Wio Tracker L1 Pro board facts for the MeshTrail radio-off build.
//
// Source: Seeed's published schematic "Wio_Tracker_L1_Pro_SCH_PDF.pdf"
// (KiCad title "Meshtastic Repeater_Handle", Rev v1.3, revision history up to
// 2025-05-28), sheet 6 "nRF52840": each nRF52840 pin traced to its net label.
// https://files.seeedstudio.com/wiki/SenseCAP/Meshtastic/Wio_Tracker_L1_Pro_SCH_PDF.pdf
//
// Pin numbers are absolute nRF52840 GPIO numbers (P0.n = n, P1.n = 32 + n),
// which is also the Arduino pin number in this target's own variant.
// The owner has not yet confirmed the PCB revision of the physical unit
// (device playbook stage 1), so this map is UNVERIFIED on hardware.

#include <array>
#include <cstddef>
#include <cstdint>

namespace opentrail::wio_l1 {

constexpr std::uint8_t p0(std::uint8_t pin) { return pin; }
constexpr std::uint8_t p1(std::uint8_t pin) { return static_cast<std::uint8_t>(32U + pin); }

// LoRa: Seeed Wio-SX1262 module (schematic sheet 4 "Module").
inline constexpr std::uint8_t kLoraNss = p1(14);    // LoRa_CS
inline constexpr std::uint8_t kLoraSck = p0(30);    // LoRa_SCK
inline constexpr std::uint8_t kLoraMosi = p0(28);   // LoRa_MOSI
inline constexpr std::uint8_t kLoraMiso = p0(3);    // LoRa_MISO
inline constexpr std::uint8_t kLoraReset = p1(7);   // LoRa_RST (SX1262 NRESET, active low)
inline constexpr std::uint8_t kLoraBusy = p1(10);   // LoRa_BUSY
inline constexpr std::uint8_t kLoraDio1 = p0(7);    // LoRa_DIO1
inline constexpr std::uint8_t kLoraRfSwitch = p1(8); // LoRa_SW -> module RF_SW1

// GNSS: Quectel L76KB. Net names are from the nRF52840 side:
// nRF_GNSS_RX goes to the L76K TXD pin, nRF_GNSS_TX to its RXD pin.
inline constexpr std::uint8_t kGnssRx = p0(26);     // nRF_GNSS_RX
inline constexpr std::uint8_t kGnssTx = p0(27);     // nRF_GNSS_TX
inline constexpr std::uint8_t kGnssWakeup = p1(9);  // nRF_GNSS_WAKEUP
inline constexpr std::uint8_t kGnssReset = p1(6);   // nRF_GNSS_RESET

// OLED interface (sheet 5). I2C address is set by a resistor option:
// R12 fitted = 0x3C, R11 fitted = 0x3D. Which one is fitted is UNVERIFIED.
inline constexpr std::uint8_t kOledSda = p0(6);     // OLED_I2C_SDA
inline constexpr std::uint8_t kOledScl = p0(5);     // OLED_I2C_SCL

// User inputs and indicator.
inline constexpr std::uint8_t kMenuKey = p0(8);         // Menu_Key
inline constexpr std::uint8_t kJoystickUp = p1(4);      // Joystick_Up
inline constexpr std::uint8_t kJoystickDown = p0(12);   // Joystick_Down
inline constexpr std::uint8_t kJoystickLeft = p0(11);   // Joystick_Left
inline constexpr std::uint8_t kJoystickRight = p1(3);   // Joystick_Right
inline constexpr std::uint8_t kJoystickPress = p1(5);   // Joystick_Press
inline constexpr std::uint8_t kMeshLed = p1(1);         // Mesh_LED (yellow)

// Power: CN3165 charger, battery divider.
inline constexpr std::uint8_t kBatteryAdc = p0(31);       // BAT_ADC (AIN7)
inline constexpr std::uint8_t kBatteryAdcControl = p0(4); // BAT_ADC_CTR
inline constexpr std::uint8_t kCharging = p1(15);         // nRF_Sig_CHGING
inline constexpr std::uint8_t kChargeDone = p1(13);       // nRF_Sig_CHG_Done

// External flash: P25Q16SH on QSPI.
inline constexpr std::uint8_t kQspiSck = p0(21);
inline constexpr std::uint8_t kQspiCsn = p0(25);
inline constexpr std::uint8_t kQspiIo0 = p0(20);
inline constexpr std::uint8_t kQspiIo1 = p0(24);
inline constexpr std::uint8_t kQspiIo2 = p0(22);
inline constexpr std::uint8_t kQspiIo3 = p0(23);

// Grove connector signals.
inline constexpr std::uint8_t kGroveD0 = p1(11);
inline constexpr std::uint8_t kGroveD1 = p1(12);

struct NamedPin {
    const char* net;
    std::uint8_t gpio;
};

inline constexpr std::array<NamedPin, 33> kSchematicPins{{
    {"LoRa_CS", kLoraNss},           {"LoRa_SCK", kLoraSck},
    {"LoRa_MOSI", kLoraMosi},        {"LoRa_MISO", kLoraMiso},
    {"LoRa_RST", kLoraReset},        {"LoRa_BUSY", kLoraBusy},
    {"LoRa_DIO1", kLoraDio1},        {"LoRa_SW", kLoraRfSwitch},
    {"nRF_GNSS_RX", kGnssRx},        {"nRF_GNSS_TX", kGnssTx},
    {"nRF_GNSS_WAKEUP", kGnssWakeup}, {"nRF_GNSS_RESET", kGnssReset},
    {"OLED_I2C_SDA", kOledSda},      {"OLED_I2C_SCL", kOledScl},
    {"Menu_Key", kMenuKey},          {"Joystick_Up", kJoystickUp},
    {"Joystick_Down", kJoystickDown}, {"Joystick_Left", kJoystickLeft},
    {"Joystick_Right", kJoystickRight}, {"Joystick_Press", kJoystickPress},
    {"Mesh_LED", kMeshLed},          {"BAT_ADC", kBatteryAdc},
    {"BAT_ADC_CTR", kBatteryAdcControl}, {"nRF_Sig_CHGING", kCharging},
    {"nRF_Sig_CHG_Done", kChargeDone}, {"Flash_QSPI_SCK", kQspiSck},
    {"Flash_QSPI_CSN", kQspiCsn},    {"Flash_QSPI_IO0", kQspiIo0},
    {"Flash_QSPI_IO1", kQspiIo1},    {"Flash_QSPI_IO2", kQspiIo2},
    {"Flash_QSPI_IO3", kQspiIo3},    {"Grove_D0", kGroveD0},
    {"Grove_D1", kGroveD1},
}};

// Radio-off startup (the Wio counterpart of D-142 for the Heltec V4.3).
// The only pin this build drives is the SX1262 reset line, held low for the
// whole run: in reset the radio cannot receive or transmit. Nothing else on
// the LoRa module (SPI, CS, BUSY, DIO1, RF switch) is touched, the SoftDevice
// is never enabled (no Bluetooth), and the GNSS is left as it powered up.
enum class PinLevel : std::uint8_t { low = 0, high = 1 };

struct PinAction {
    std::uint8_t gpio;
    PinLevel level;
};

// Order matters: the output latch is preset low before the pin becomes an
// output, so the line never glitches high.
inline constexpr std::array<PinAction, 1> kRadioOffHold{{
    {kLoraReset, PinLevel::low},
}};

inline constexpr const char* kBootLine = "MeshTrail Firmware - Wio Tracker L1 Pro. Radio off. Bluetooth off.";
inline constexpr const char* kBuildIdentity = "wio_tracker_l1_radio_off";

} // namespace opentrail::wio_l1
