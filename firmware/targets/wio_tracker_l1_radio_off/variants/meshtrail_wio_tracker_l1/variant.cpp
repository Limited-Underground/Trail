// MeshTrail board variant for the Seeed Wio Tracker L1 Pro (radio-off build).

#include "variant.h"

#include "nrf.h"
#include "wiring_constants.h"
#include "wiring_digital.h"

// Identity map: Arduino pin n is nRF52840 GPIO n (P0.00..P0.31, P1.00..P1.15).
const uint32_t g_ADigitalPinMap[] = {
     0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
};

// Called by the core before setup(). Holds the LoRa radio in reset before
// anything else runs; see meshtrail_wio_l1_hold_radio_off() in main.cpp.
extern "C" void meshtrail_wio_l1_hold_radio_off(void);

void initVariant()
{
    meshtrail_wio_l1_hold_radio_off();
}
