// Host checks for the Heltec V4.3 radio-off board layer
// (firmware/targets/heltec_v43_radio_off/board/heltec_v43_board.h).
// The expected tables repeat the exact-print V4.3 schematic and the V4.2 RF
// wiring, so that a changed pin has to be changed in two places on purpose.

#include "../../firmware/targets/heltec_v43_radio_off/board/heltec_v43_board.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace {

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
    int gpio;
};

// HTIT-WB32LAF_V4.3.pdf, SHA-256 b846f7bb...a2e1, read 2026-12-04.
constexpr Expected kSchematic[] = {
    {"PA_CSD", 2},     {"PA_CTX", 5},     {"VFEM_Ctrl", 7},  {"LoRa_NSS", 8},   {"LoRa_SCK", 9},
    {"LoRa_MOSI", 10}, {"LoRa_MISO", 11}, {"LoRa_RST", 12},  {"LoRa_BUSY", 13}, {"DIO1", 14},
    {"OLED_SDA", 17},  {"OLED_SCL", 18},  {"OLED_RST", 21},  {"Vext_Ctrl", 36}, {"A_DN", 19},
    {"A_DP", 20},      {"USER_Key", 0},   {"ADC_IN", 1},     {"LED", 35},       {"ADC_Ctrl", 37},
    {"VGNSS_Ctrl", 34}, {"RX_GPS", 38},   {"TX_GPS", 39},    {"WAKE_UP", 40},   {"PPS", 41},
    {"RST_GPS", 42},
};

// The V4.2 front-end controls (GC1109) as the V4.2 firmware drives them
// (heltec_v4_bench/main/heltec_v4_lora.hpp): GPIO 7 VFEM, 2 CSD, 46 CPS.
constexpr int kV42FrontEndGpios[] = {7, 2, 46};
constexpr int kV42CpsGpio = 46;

bool valid_esp32s3_gpio(int gpio)
{
    return (gpio >= 0 && gpio <= 21) || (gpio >= 26 && gpio <= 48);
}

// GPIO 26 to 32 carry the in-package PSRAM chip select and the SPI flash.
bool memory_bus_gpio(int gpio)
{
    return gpio >= 26 && gpio <= 32;
}

const hv43_pin* find_pin(const char* net)
{
    for (const auto& pin : HV43_SCHEMATIC_PINS) {
        if (std::strcmp(pin.net, net) == 0) return &pin;
    }
    return nullptr;
}

void test_pin_map_matches_schematic()
{
    check(sizeof(kSchematic) / sizeof(kSchematic[0]) == HV43_SCHEMATIC_PIN_COUNT,
          "every schematic net has exactly one expectation");
    for (const auto& expected : kSchematic) {
        const auto* pin = find_pin(expected.net);
        if (pin == nullptr) {
            std::printf("FAIL: board header lacks %s\n", expected.net);
            ++failures;
        } else if (pin->gpio != expected.gpio) {
            std::printf("FAIL: %s is GPIO %d, schematic says GPIO %d\n", expected.net, pin->gpio, expected.gpio);
            ++failures;
        }
    }
}

void test_pins_unique_and_real()
{
    std::set<int> gpios;
    std::set<std::string> nets;
    for (const auto& pin : HV43_SCHEMATIC_PINS) {
        check(valid_esp32s3_gpio(pin.gpio), "every pin is a real ESP32-S3 GPIO");
        check(!memory_bus_gpio(pin.gpio), "no pin is on the flash or PSRAM bus");
        check(gpios.insert(pin.gpio).second, "no GPIO carries two nets");
        check(nets.insert(pin.net).second, "no net appears twice");
    }
}

void test_hold_plan()
{
    struct Step {
        const char* net;
        int gpio;
    };
    // Order matters: transmit path off, front end shut down, its supply off,
    // then the SX1262 into reset.
    constexpr Step kExpectedHold[] = {{"PA_CTX", 5}, {"PA_CSD", 2}, {"VFEM_Ctrl", 7}, {"LoRa_RST", 12}};
    check(HV43_RADIO_HOLD_COUNT == 4, "the hold has exactly four steps");
    for (unsigned i = 0; i < HV43_RADIO_HOLD_COUNT && i < 4; ++i) {
        const auto& step = HV43_RADIO_HOLD[i];
        check(std::strcmp(step.net, kExpectedHold[i].net) == 0, "hold steps are in the documented order");
        check(step.gpio == kExpectedHold[i].gpio, "hold step uses the schematic GPIO");
        check(step.level == 0, "every hold step drives low");
        const auto* pin = find_pin(step.net);
        check(pin != nullptr && pin->gpio == step.gpio, "every hold pin is in the pin map under the same net");
    }
}

void test_v42_differences()
{
    // The V4.2 CPS control pin (GPIO46) only reaches a header on V4.3 and
    // is a boot strap pin: the V4.3 image never drives it.
    for (const auto& step : HV43_RADIO_HOLD) {
        check(step.gpio != kV42CpsGpio, "the V4.3 hold never drives GPIO46");
    }
    for (const auto& pin : HV43_SCHEMATIC_PINS) {
        check(pin.gpio != kV42CpsGpio, "GPIO46 carries no V4.3 board signal the firmware uses");
    }
    // CTX moved from SX1262 DIO2 (V4.2) to GPIO5 (V4.3), which V4.2 did not drive.
    bool v42_drove_gpio5 = false;
    for (const int gpio : kV42FrontEndGpios) v42_drove_gpio5 = v42_drove_gpio5 || gpio == HV43_GPIO_PA_CTX;
    check(!v42_drove_gpio5, "GPIO5 (V4.3 CTX) is a pin the V4.2 firmware never drives");
    check(HV43_GPIO_PA_CTX == 5, "V4.3 CTX is GPIO5");
    // Unchanged roles.
    check(HV43_GPIO_VFEM_CTRL == 7 && HV43_GPIO_PA_CSD == 2, "VFEM and CSD keep their V4.2 GPIOs");
}

// A recording GPIO port with a pad model, so the hold can be checked step by step.
struct FakeGpio {
    struct Pin {
        int latch{1};  // the reset value does not matter; start high to see the preset
        bool output{false};
        int pad_override{-1};
        bool rtc_hold{false};  // a pad hold left by earlier firmware blocks every write
        bool rtc_mux{false};   // pad routed to the RTC IO mux ignores the GPIO matrix
    };
    Pin pins[49];
    std::vector<std::string> calls;

    static FakeGpio& self(void* ctx) { return *static_cast<FakeGpio*>(ctx); }
    static bool frozen(void* ctx, int gpio) { return self(ctx).pins[gpio].rtc_hold || self(ctx).pins[gpio].rtc_mux; }
    static void release_hold(void* ctx, int gpio)
    {
        self(ctx).pins[gpio].rtc_hold = false;
        self(ctx).pins[gpio].rtc_mux = false;
        self(ctx).calls.push_back("release " + std::to_string(gpio));
    }
    static int pad_held(void* ctx, int gpio) { return frozen(ctx, gpio) ? 1 : 0; }
    static void set_latch(void* ctx, int gpio, int level)
    {
        if (!frozen(ctx, gpio)) self(ctx).pins[gpio].latch = level;
        self(ctx).calls.push_back("latch " + std::to_string(gpio) + "=" + std::to_string(level));
    }
    static void enable_output(void* ctx, int gpio)
    {
        if (!frozen(ctx, gpio)) self(ctx).pins[gpio].output = true;
        self(ctx).calls.push_back("output " + std::to_string(gpio) + " at " +
                                  std::to_string(self(ctx).pins[gpio].latch));
    }
    static int output_enabled(void* ctx, int gpio) { return self(ctx).pins[gpio].output ? 1 : 0; }
    static int latch_level(void* ctx, int gpio) { return self(ctx).pins[gpio].latch; }
    static int pad_level(void* ctx, int gpio)
    {
        const auto& pin = self(ctx).pins[gpio];
        if (pin.pad_override >= 0) return pin.pad_override;
        return pin.output ? pin.latch : 1;  // undriven hold lines are pulled up or follow a rail
    }
};

constexpr hv43_gpio_port kFakePort = {FakeGpio::release_hold, FakeGpio::set_latch,  FakeGpio::enable_output,
                                      FakeGpio::output_enabled, FakeGpio::latch_level, FakeGpio::pad_level,
                                      FakeGpio::pad_held};

void test_hold_sequence()
{
    FakeGpio gpio;
    check(hv43_radio_hold_faults(&kFakePort, &gpio) == 0xF, "before the hold every step reads as a fault");
    hv43_radio_hold_apply(&kFakePort, &gpio);
    const std::vector<std::string> expected = {
        "release 5",  "latch 5=0",  "output 5 at 0",  "release 2", "latch 2=0", "output 2 at 0",
        "release 7",  "latch 7=0",  "output 7 at 0",  "release 12", "latch 12=0", "output 12 at 0",
    };
    check(gpio.calls == expected,
          "each pin is released, preset low, then enabled, in hold order, and nothing else is touched");
    check(hv43_radio_hold_faults(&kFakePort, &gpio) == 0, "after the hold every step reads held");
    // Applying again is harmless and changes nothing.
    gpio.calls.clear();
    hv43_radio_hold_apply(&kFakePort, &gpio);
    check(gpio.calls == expected, "the hold can be applied again");
    check(hv43_radio_hold_faults(&kFakePort, &gpio) == 0, "still held after a second apply");
}

void test_leftover_rtc_hold_is_released()
{
    // Earlier firmware may leave an RTC pad hold on GPIO2, 5, 7 and 12 (ESP-IDF
    // rtc_gpio_hold_en); the hold survives a software reset. Model it high
    // (front end on, CTX high).
    FakeGpio gpio;
    for (const int pin : {HV43_GPIO_PA_CSD, HV43_GPIO_PA_CTX, HV43_GPIO_VFEM_CTRL, HV43_GPIO_LORA_RST}) {
        gpio.pins[pin].rtc_hold = true;
        gpio.pins[pin].output = true;
        gpio.pins[pin].latch = 1;
    }
    gpio.pins[HV43_GPIO_PA_CTX].rtc_mux = true;
    check(hv43_radio_hold_faults(&kFakePort, &gpio) == 0xF, "held-high pads read as faults");
    // Without the release the writes would be ignored: prove the fake blocks them.
    FakeGpio::set_latch(&gpio, HV43_GPIO_PA_CSD, 0);
    check(gpio.pins[HV43_GPIO_PA_CSD].latch == 1, "a held pad ignores writes (fake models the part)");
    hv43_radio_hold_apply(&kFakePort, &gpio);
    check(hv43_radio_hold_faults(&kFakePort, &gpio) == 0, "the hold releases leftover RTC pad holds and drives low");
    for (const int pin : {HV43_GPIO_PA_CSD, HV43_GPIO_PA_CTX, HV43_GPIO_VFEM_CTRL, HV43_GPIO_LORA_RST}) {
        check(!gpio.pins[pin].rtc_hold && !gpio.pins[pin].rtc_mux, "no pad hold or RTC mux is left set");
    }
    // A hold engaged again later is reported.
    gpio.pins[HV43_GPIO_LORA_RST].rtc_hold = true;
    check(hv43_radio_hold_faults(&kFakePort, &gpio) == (1U << 3), "a re-engaged pad hold is step 4's fault");
}

void test_fault_detection()
{
    {
        FakeGpio gpio;
        hv43_radio_hold_apply(&kFakePort, &gpio);
        gpio.pins[HV43_GPIO_VFEM_CTRL].pad_override = 1;  // pad pulled high against the driver
        check(hv43_radio_hold_faults(&kFakePort, &gpio) == (1U << 2), "a VFEM pad reading high is step 3's fault");
    }
    {
        FakeGpio gpio;
        hv43_radio_hold_apply(&kFakePort, &gpio);
        gpio.pins[HV43_GPIO_LORA_RST].output = false;  // switched back to input
        check(hv43_radio_hold_faults(&kFakePort, &gpio) == (1U << 3), "a reset line that is no longer an output is a fault");
    }
    {
        FakeGpio gpio;
        hv43_radio_hold_apply(&kFakePort, &gpio);
        gpio.pins[HV43_GPIO_PA_CTX].latch = 1;  // something set the latch high
        check(hv43_radio_hold_faults(&kFakePort, &gpio) == 1U, "a CTX latch set high is step 1's fault");
    }
}

} // namespace

int main()
{
    test_pin_map_matches_schematic();
    test_pins_unique_and_real();
    test_hold_plan();
    test_v42_differences();
    test_hold_sequence();
    test_leftover_rtc_hold_is_released();
    test_fault_detection();
    if (failures != 0) {
        std::printf("heltec_v43_board_tests: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("heltec_v43_board_tests: PASS\n");
    return 0;
}
