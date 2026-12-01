// Host checks for the Wio Tracker L1 Pro radio-off board facts.
// The expected table below repeats the Seeed schematic (Rev v1.3) pin map so a
// changed constant has to be changed in two places on purpose.

#include "../../firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_board.hpp"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

namespace {

namespace board = meshtrail::wio_l1;

int failures = 0;

void check(bool condition, const char* message)
{
    if (!condition) {
        std::printf("FAIL: %s\n", message);
        ++failures;
    }
}

struct Expected {
    const char* net;
    int port;
    int pin;
};

constexpr Expected kExpected[] = {
    {"LoRa_CS", 1, 14},        {"LoRa_SCK", 0, 30},        {"LoRa_MOSI", 0, 28},
    {"LoRa_MISO", 0, 3},       {"LoRa_RST", 1, 7},         {"LoRa_BUSY", 1, 10},
    {"LoRa_DIO1", 0, 7},       {"LoRa_SW", 1, 8},          {"nRF_GNSS_RX", 0, 26},
    {"nRF_GNSS_TX", 0, 27},    {"nRF_GNSS_WAKEUP", 1, 9},  {"nRF_GNSS_RESET", 1, 6},
    {"OLED_I2C_SDA", 0, 6},    {"OLED_I2C_SCL", 0, 5},     {"Menu_Key", 0, 8},
    {"Joystick_Up", 1, 4},     {"Joystick_Down", 0, 12},   {"Joystick_Left", 0, 11},
    {"Joystick_Right", 1, 3},  {"Joystick_Press", 1, 5},   {"Mesh_LED", 1, 1},
    {"BAT_ADC", 0, 31},        {"BAT_ADC_CTR", 0, 4},      {"nRF_Sig_CHGING", 1, 15},
    {"nRF_Sig_CHG_Done", 1, 13}, {"Flash_QSPI_SCK", 0, 21}, {"Flash_QSPI_CSN", 0, 25},
    {"Flash_QSPI_IO0", 0, 20}, {"Flash_QSPI_IO1", 0, 24},  {"Flash_QSPI_IO2", 0, 22},
    {"Flash_QSPI_IO3", 0, 23}, {"Grove_D0", 1, 11},        {"Grove_D1", 1, 12},
};

void test_pin_map_matches_schematic()
{
    check(sizeof(kExpected) / sizeof(kExpected[0]) == board::kSchematicPins.size(),
          "every schematic net has exactly one expectation");
    for (const auto& expected : kExpected) {
        bool found = false;
        for (const auto& pin : board::kSchematicPins) {
            if (std::strcmp(pin.net, expected.net) == 0) {
                found = true;
                const int gpio = expected.port * 32 + expected.pin;
                if (pin.gpio != gpio) {
                    std::printf("FAIL: %s is GPIO %d, schematic says P%d.%02d\n",
                                expected.net, pin.gpio, expected.port, expected.pin);
                    ++failures;
                }
            }
        }
        if (!found) {
            std::printf("FAIL: net %s missing from board table\n", expected.net);
            ++failures;
        }
    }
}

void test_pins_unique_and_in_range()
{
    std::set<int> gpios;
    std::set<std::string> nets;
    for (const auto& pin : board::kSchematicPins) {
        check(pin.gpio < 48, "GPIO number is a real nRF52840 pin (P0.00..P1.15)");
        check(gpios.insert(pin.gpio).second, "no two nets share a GPIO");
        check(nets.insert(pin.net).second, "no net listed twice");
    }
    // P0.00/P0.01 carry the 32.768 kHz crystal and P0.18 is the reset pin.
    check(gpios.count(0) == 0 && gpios.count(1) == 0, "crystal pins are not used as GPIO");
    check(gpios.count(18) == 0, "the nRF reset pin is not used as GPIO");
}

void test_radio_off_hold()
{
    check(board::kRadioOffHold.size() == 1, "radio-off build drives exactly one pin");
    const auto& action = board::kRadioOffHold[0];
    check(action.gpio == board::kLoraReset, "the driven pin is the SX1262 reset line");
    check(action.level == board::PinLevel::low, "the SX1262 reset line is held low (in reset)");
    const std::uint8_t untouched[] = {board::kLoraNss, board::kLoraSck, board::kLoraMosi,
                                      board::kLoraMiso, board::kLoraBusy, board::kLoraDio1,
                                      board::kLoraRfSwitch};
    for (const auto pin : untouched) {
        check(action.gpio != pin, "no other LoRa module pin is driven");
    }
}

void test_helpers_and_identity()
{
    check(board::p0(7) == 7, "P0.07 is GPIO 7");
    check(board::p1(7) == 39, "P1.07 is GPIO 39");
    const std::string boot_line{board::kBootLine};
    check(boot_line.find("Radio off") != std::string::npos, "boot line says radio off");
    check(boot_line.find("MeshTrail") != std::string::npos, "boot line uses the MeshTrail name");
    check(std::strcmp(board::kBuildIdentity, "wio_tracker_l1_radio_off") == 0, "build identity is stable");
}

} // namespace

int main()
{
    test_pin_map_matches_schematic();
    test_pins_unique_and_in_range();
    test_radio_off_hold();
    test_helpers_and_identity();
    if (failures != 0) {
        std::printf("wio_l1_board_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("wio_l1_board_tests: PASS\n");
    return 0;
}
