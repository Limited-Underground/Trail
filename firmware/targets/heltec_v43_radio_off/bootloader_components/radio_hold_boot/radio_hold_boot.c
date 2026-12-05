/*
 * Heltec V4.3 radio-off target: the earliest point this image controls.
 *
 * bootloader_before_init() runs at the very start of the second-stage
 * bootloader, before clock, flash or console setup. From power-on until here
 * (ROM bootloader, about tens of milliseconds) the hold pins are not driven
 * and the board resistors decide: the FEM supply enable is pulled up (R41),
 * CSD follows the rail (R33), CTX is pulled down (R40) and the SX1262 comes
 * out of reset (R42) into standby, never commanded. That is the front end's
 * receive state, never transmit. From here on the hold is driven low.
 *
 * Only works when this image's bootloader is the one on the board: the
 * stage-1 bench plan writes bootloader, partition table and app together.
 * The application applies the same hold again first thing in app_main.
 */
#include "heltec_v43_radio_hold_esp.h"

/* Referenced with -u so the linker keeps this file (the hooks are weak). */
void bootloader_hooks_include(void)
{
}

void bootloader_before_init(void)
{
    hv43_radio_hold_apply(&HV43_ESP_GPIO_PORT, 0);
}
