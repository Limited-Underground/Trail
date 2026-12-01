// MeshTrail board variant for the Seeed Wio Tracker L1 Pro (radio-off build).
// Written for MeshTrail from Seeed's published schematic (Rev v1.3); see
// ../../src/wio_l1_board.hpp for the per-pin sources.
//
// Arduino pin numbers equal absolute nRF52840 GPIO numbers
// (P0.n = n, P1.n = 32 + n), so g_ADigitalPinMap is the identity.

#ifndef WIO_TRACKER_L1_RADIO_OFF_VARIANT_H
#define WIO_TRACKER_L1_RADIO_OFF_VARIANT_H

#define VARIANT_MCK (64000000ul)
#define USE_LFXO

#include "WVariant.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PINS_COUNT (48)
#define NUM_DIGITAL_PINS (48)
#define NUM_ANALOG_INPUTS (1)
#define NUM_ANALOG_OUTPUTS (0)

// Mesh_LED (yellow) on P1.01. The radio-off build never drives it.
#define LED_YELLOW (33)
#define PIN_LED (LED_YELLOW)
#define LED_BUILTIN (PIN_LED)
#define LED_PWR (PINS_COUNT)
#define PIN_NEOPIXEL (PINS_COUNT)
#define NEOPIXEL_NUM (0)
#define LED_STATE_ON (1)

// Menu_Key on P0.08.
#define PIN_BUTTON1 (8)

// BAT_ADC on P0.31 (AIN7); BAT_ADC_CTR on P0.04 enables the divider.
#define PIN_A0 (31)
#define PIN_VBAT (31)
#define PIN_VBAT_CONTROL (4)
static const uint8_t A0 = PIN_A0;
#define ADC_RESOLUTION (12)

// P0.09 and P0.10 are used as GPIO on this board (P0.09_DIO_NFC,
// P0.10_DIO_NFC). The radio-off build does not use them.
#define PIN_NFC1 (9)
#define PIN_NFC2 (10)

// GNSS UART (Serial1): nRF_GNSS_RX P0.26, nRF_GNSS_TX P0.27.
#define PIN_SERIAL1_RX (26)
#define PIN_SERIAL1_TX (27)

// LoRa SPI. The radio-off build never starts SPI.
#define SPI_INTERFACES_COUNT (1)
#define PIN_SPI_MISO (3)
#define PIN_SPI_MOSI (28)
#define PIN_SPI_SCK (30)
static const uint8_t SS = 46;
static const uint8_t MOSI = PIN_SPI_MOSI;
static const uint8_t MISO = PIN_SPI_MISO;
static const uint8_t SCK = PIN_SPI_SCK;

// OLED I2C: OLED_I2C_SDA P0.06, OLED_I2C_SCL P0.05.
#define WIRE_INTERFACES_COUNT (1)
#define PIN_WIRE_SDA (6)
#define PIN_WIRE_SCL (5)
static const uint8_t SDA = PIN_WIRE_SDA;
static const uint8_t SCL = PIN_WIRE_SCL;

// External flash P25Q16SH on QSPI.
#define PIN_QSPI_SCK (21)
#define PIN_QSPI_CS (25)
#define PIN_QSPI_IO0 (20)
#define PIN_QSPI_IO1 (24)
#define PIN_QSPI_IO2 (22)
#define PIN_QSPI_IO3 (23)
#define EXTERNAL_FLASH_DEVICES (P25Q16H)
#define EXTERNAL_FLASH_USE_QSPI

#ifdef __cplusplus
}
#endif

#endif
