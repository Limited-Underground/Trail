# Wio Tracker L1 Pro: pin map

Every signal the MeshTrail Firmware uses or must leave alone, with how sure we
are of it ([template](../../templates/pin-map-row.md)). The numbers the code
uses are in
[`wio_l1_board.hpp`](../../../../firmware/targets/wio_tracker_l1_radio_off/src/wio_l1_board.hpp)
and the variant
[`variant.h`](../../../../firmware/targets/wio_tracker_l1_radio_off/variants/wio_tracker_l1_radio_off/variant.h);
`tests/host/wio_l1_board_tests.cpp` keeps the header equal to the schematic
table. This file adds the status.

Source for every "From schematic" row: Seeed's schematic
`Wio_Tracker_L1_Pro_SCH_PDF.pdf`, Rev v1.3 (revision history 2025-03-13 to
2025-05-28), sheet 6 "nRF52840", each pin traced to its net label on
2026-12-01 (local copy SHA-256
`bfc5f0876fa7c82ffb2d5669d193c71e5747452797c0ccccc3b850a910f0394b`, see the
Portfolio workbook). Recorded here from W-001.

**Nothing is Verified on hardware.** No MeshTrail image has run on the unit,
and the unit's SKU and PCB revision are not yet confirmed (I-033). If the
unit's revision turns out to differ from Rev v1.3, every row goes back to
Unknown until checked.

Arduino pin = nRF52840 GPIO number (P0.n = n, P1.n = 32 + n), because the
target's variant uses an identity pin map.

| Net | nRF52840 pin | Arduino pin | Function | Status | Date | Evidence | Notes |
|---|---|---|---|---|---|---|---|
| LoRa_CS | P1.14 | 46 | SX1262 SPI chip select | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Not driven by the radio-off image. |
| LoRa_SCK | P0.30 | 30 | SX1262 SPI clock | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| LoRa_MOSI | P0.28 | 28 | SX1262 SPI data in | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| LoRa_MISO | P0.03 | 3 | SX1262 SPI data out | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| LoRa_RST | P1.07 | 39 | SX1262 reset, active low | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | The only pin the radio-off image drives (held low from `initVariant()`). |
| LoRa_BUSY | P1.10 | 42 | SX1262 busy | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| LoRa_DIO1 | P0.07 | 7 | SX1262 interrupt | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| LoRa_SW | P1.08 | 40 | External control of the module's RF switch (module pin RF_SW) | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; Wio-SX1262 module datasheet; W-001 | The module's internal switch follows SX1262 DIO2 (high = transmit). How the two controls combine: Unknown. |
| nRF_GNSS_RX | P0.26 | 26 | GNSS UART, nRF52840 receives (from L76KB TXD) | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Serial1 RX in the variant. |
| nRF_GNSS_TX | P0.27 | 27 | GNSS UART, nRF52840 sends (to L76KB RXD) | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Serial1 TX in the variant. |
| nRF_GNSS_WAKEUP | P1.09 | 41 | GNSS wake-up | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Active level: Unknown. |
| nRF_GNSS_RESET | P1.06 | 38 | GNSS reset | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Active level: Unknown. |
| OLED_I2C_SDA | P0.06 | 6 | OLED I2C data | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| OLED_I2C_SCL | P0.05 | 5 | OLED I2C clock | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Menu_Key | P0.08 | 8 | Menu/User key | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Active level and pull: Unknown. |
| Joystick_Up | P1.04 | 36 | Joystick up | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Joystick_Down | P0.12 | 12 | Joystick down | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Joystick_Left | P0.11 | 11 | Joystick left | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Joystick_Right | P1.03 | 35 | Joystick right | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Joystick_Press | P1.05 | 37 | Joystick press | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Mesh_LED | P1.01 | 33 | Yellow LED | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | The bootloader lights it (Seeed guide). Not driven by the radio-off image. |
| BAT_ADC | P0.31 | 31 | Battery voltage (AIN7) | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Divider ratio: Unknown (not recorded). |
| BAT_ADC_CTR | P0.04 | 4 | Battery divider enable | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | Active level: Unknown. |
| nRF_Sig_CHGING | P1.15 | 47 | Charger: charging | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | CN3165 status output. |
| nRF_Sig_CHG_Done | P1.13 | 45 | Charger: charge done | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | CN3165 status output. |
| Flash_QSPI_SCK | P0.21 | 21 | External flash P25Q16SH clock | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Flash_QSPI_CSN | P0.25 | 25 | External flash chip select | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Flash_QSPI_IO0 | P0.20 | 20 | External flash data 0 | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Flash_QSPI_IO1 | P0.24 | 24 | External flash data 1 | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Flash_QSPI_IO2 | P0.22 | 22 | External flash data 2 | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Flash_QSPI_IO3 | P0.23 | 23 | External flash data 3 | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Grove_D0 | P1.11 | 43 | Grove port signal | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| Grove_D1 | P1.12 | 44 | Grove port signal | From schematic | 2026-12-01 | Schematic Rev v1.3 sheet 6; W-001 | |
| P0.09_DIO_NFC | P0.09 | 9 | Used as GPIO (NFC pins) | From schematic | 2026-12-01 | Schematic net name; `variant.h` comment; W-001 | What it connects to: Unknown (not recorded). NFC pins need the NFC function turned off to work as GPIO. |
| P0.10_DIO_NFC | P0.10 | 10 | Used as GPIO (NFC pins) | From schematic | 2026-12-01 | Schematic net name; `variant.h` comment; W-001 | As P0.09_DIO_NFC. |
| Buzzer drive | P1.00 | 32 | Buzzer (net BUZ_PWM, PWM) | From schematic | 2026-12-15 | Schematic Rev v1.3 sheet 6 (net label on pad AD22 = P1.00) and sheet 5 (BUZ_PWM through R65 100 Ω to the gate of Q13, an LBSS138 N-channel MOSFET switching buzzer BUZ1, 2700 Hz, with R39 10 Ω and flyback diode D12); W-008 | Low-side N-channel switch, so high drives the buzzer; R64 100 kΩ next to the gate is probably its pull-down (placement only, wire not traced), so a floating pin should stay silent. The buzzer has its own always-on 3.3 V regulator (U8 ME6230A33M3G, BUZ_3V3, no enable pin). Confirm at stage 6 before driving it. Not in `wio_l1_board.hpp` yet: add it with the buzzer bring-up. |
| USB_D+ / USB_D- | nRF52840 USB pins | — | Native USB (no USB-serial chip) | From schematic | 2026-12-01 | Schematic; W-001 | USB ID `2886:1667` was seen on the unit on 2026-08-13 under MeshCore firmware; that does not verify anything about MeshTrail. |

Other board facts the firmware depends on, not pins:

| Fact | Status | Evidence | Notes |
|---|---|---|---|
| OLED I2C address | Unknown | Schematic resistor option: R12 fitted = 0x3C, R11 fitted = 0x3D | The schematic cannot settle it (checked again 2026-12-15, W-008). Read which resistor is fitted from a board photo (stage 1), or probe both addresses at stage 6. |
| SX1262 TCXO voltage (set through DIO3) | Unknown | Seeed does not state it | Needed before the first radio start. |
| SX1262 module band variant | Unknown | Not read from the unit | |
