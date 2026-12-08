# Heltec WiFi LoRa 32 V4.3: pin map

Every signal the MeshTrail Firmware uses or must leave alone, with how sure we
are of it ([template](../../templates/pin-map-row.md)). The numbers the code
uses are in
[`heltec_v43_board.h`](../../../../firmware/targets/heltec_v43_radio_off/board/heltec_v43_board.h);
`tests/host/heltec_v43_board_tests.cpp` keeps the header equal to the
schematic table. This file adds the status and what changed from V4.2.

Source for every "From schematic" row: Heltec's exact-print schematic
`HTIT-WB32LAF_V4.3.pdf` (one sheet), downloaded 2026-12-04 from
`resource.heltec.cn/download/WiFi_LoRa_32_V4/Schematic/HTIT-WB32LAF_V4.3.pdf`,
SHA-256 `b846f7bbdb156ad938e3df34b8803de63e8180b9895417d6206e2094f429a2e1`,
each net traced to its ESP32-S3 pin from the drawing (rendered at 6 to 7x).
V4.2 column: Heltec's `WiFi_LoRa_32_V4.2.pdf`, SHA-256
`397c5d470be4185ea84597f7fa604e940d90849bcfada22be5820031c3f5866b`, same day,
and the V4.2 firmware (`heltec_v4_bench/main/heltec_v4_lora.hpp`). Recorded
here from W-002.

**Nothing is Verified on hardware yet.** Both MeshTrail images ran on board
C on 2026-12-08 (W-011), and the rows it exercised say so in Notes, but a row
moves to Verified only with a run record from a `TESTS.md` step, and board
C's PCB print and fitted parts are still not read (case shut; stage 1,
I-085). The R2 drawing is the only population covered (D-142); an R8 board
(octal PSRAM) has other pins (GPIO40 Vext, GPIO42 GNSS enable) and is out of
scope.

## Differences from V4.2

| What | V4.2 (GC1109) | V4.3 (KCT8103L) | Consequence |
|---|---|---|---|
| Front end part | GC1109 | KCT8103L | Different gains and control table (Codex desk report, I-085). |
| CTX | SX1262 DIO2 | **GPIO5** (`PA_CTX`), 10 kΩ pull-down R40. With CPS=0: 0 = receive LNA, 1 = receive bypass; transmit needs CTX=1 with CPS=1 (table below) | The V4.2 image never drives GPIO5, so on V4.3 CTX stays low: its transmit would never reach the KCT8103L transmit mode while DIO2 drives CPS. |
| CPS | **GPIO46** (`PA_CPS`), 10 kΩ pull-down R44 | SX1262 DIO2 (`PA_CPS`), no resistor | GPIO46 only reaches header JP5 on V4.3 and is a boot strap pin, so the V4.3 image never drives it. |
| CSD default | 10 kΩ pull-**down** (R4): front end off when GPIO2 floats | 10 kΩ pull-**up to Vfem** (R33): front end on (LNA receive) whenever the rail is up and GPIO2 floats | On V4.3 the front end is not off by default; the image must drive CSD low. |
| VFEM enable (GPIO7) | TLV75733P EN, 5.1 MΩ pull-up R41 | Same | On both, the rail is on unless GPIO7 is driven low (or a pad pull-down wins; to measure, R-02). |
| SX1262 RF output | 17 dB π attenuator to the PA | 280 Ω / 59 Ω π attenuator (R9, R11, R26) | No pin change; matters for RF work later. |
| Optional SAW sites | none | U10, U11 not fitted, bypassed by 0 Ω R32 | No pin change. |
| 3.3 V regulators U1, U2 | CE6260B33M | CE6232B33M | No pin change. |
| Battery switch | R23 10 kΩ, R25 1 kΩ, Q4 AO3400A | R23 10 MΩ, R25 10 MΩ, Q4 Si2302 | Same pins (GPIO37, GPIO1); V4.2 ADC calibration not assumed. |

Every other ESP32-S3 pin below has the same net on both drawings.

## KCT8103L modes

From the board maker, **not verified on hardware**: Heltec's "LNA Guide"
(https://wiki.heltec.org/news/lna/lna, dated 2026-07-30, read 2026-12-05,
W-004), which gives the FEM control pins and this mode table for the WiFi
LoRa 32 V4.3. The KCT8103L datasheet itself is not publicly available (the
maker's portfolio marks it NDA-only). CPS is driven by SX1262 DIO2 (high in
transmit, low in receive), so it is low whenever the SX1262 is held in reset.

| CSD (GPIO2) | CTX (GPIO5) | CPS (DIO2) | Mode |
|---|---|---|---|
| 0 | any | any | Shutdown |
| 1 | 0 | any | Receive, LNA on |
| 1 | 1 | 0 | Receive, LNA bypassed |
| 1 | 1 | 1 | Transmit |

The radio-off hold drives CSD, CTX, the Vfem enable and the SX1262 reset all
low: shutdown with the supply off, whatever the rest of the table says. With
nothing driven (power-on, ROM download mode) the resistors give CSD=1 (R33 to
Vfem), CTX=0 (R40) and CPS=0 (SX1262 idle): receive with the LNA on.

| Net | ESP32-S3 GPIO | Function | Status | Date | Evidence | Notes |
|---|---|---|---|---|---|---|
| PA_CTX | 5 | KCT8103L CTX: 0 = receive LNA (CPS any); 1 with CPS=0 = receive bypass; one of the three highs transmit needs (mode table above) | From schematic | 2026-12-04 | Schematic V4.3; Heltec LNA Guide; W-002, W-003, W-004 | **New on V4.3.** Pull-down R40 10 kΩ. Hold step 1, driven low from the bootloader. Radio check image (W-009): 1 for bypass receive (default) and for 2 ms before every transmit; 0 (LNA receive) only after the SX1262 has confirmed standby. Seen working on board C (W-011, 2026-12-08): CTX=0 (`lna on`) read board A 26.6 dB above CTX=1 (`lna off`); 11 transmits completed. |
| PA_CSD | 2 | KCT8103L CSD, high = front end enabled | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Same GPIO as V4.2, **pull-up to Vfem (R33)** instead of V4.2's pull-down. Hold step 2, driven low. W-009: driven 1 at least 1 ms after Vfem; read as an input by the board identification probe (0 with Vfem off and the pad pull-up, 1 with Vfem on and the pad pull-down). Seen working on board C (W-011, 2026-12-08): the probe read 0 (Vfem off, pad pull-up) and 1 (Vfem on, pad pull-down): the pull-up to Vfem is fitted. |
| VFEM_Ctrl | 7 | Enable of U3 TLV75733P, the front-end supply Vfem | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Same as V4.2. Pull-up R41 5.1 MΩ to 3V3: rail on when not driven. Hold step 3, driven low. To measure: Vfem with the image running and in ROM download mode (M- row at stage 1). W-009: on only after the SX1262 is configured (DIO2 as the RF switch), and off last when the front end is switched off. Seen working on board C (W-011, 2026-12-08): CSD read 1 only with GPIO7 high (Vfem on); receive and transmit worked. |
| PA_CPS | none (SX1262 DIO2) | KCT8103L CPS | From schematic | 2026-12-04 | Schematic V4.3; W-002 | **Moved from GPIO46 (V4.2).** Inactive while the SX1262 is held in reset. W-009: `SetDio2AsRfSwitchCtrl(1)` before the front end gets power; high only while the SX1262 transmits. |
| GPIO46 | 46 | Header JP5 pin only | From schematic | 2026-12-04 | Schematic V4.3; W-002 | **Was PA_CPS on V4.2.** Boot strap pin; never driven by the V4.3 image. |
| LoRa_RST | 12 | SX1262 reset, active low | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Pull-up R42 10 kΩ. Hold step 4, driven low. Seen working on board C (W-011, 2026-12-08): the SX1262 answered after each reset, `device_errors=0x0000`. |
| LoRa_NSS | 8 | SX1262 SPI chip select | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Pull-up R39 10 kΩ. Not driven by the radio-off image. W-009: SPI2 hardware chip select, mode 0, 2 MHz. Seen working on board C (W-011, 2026-12-08): SX1262 commands and buffer reads answered. |
| LoRa_SCK | 9 | SX1262 SPI clock | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not driven by the radio-off image; SPI2 clock in W-009. Seen working on board C (W-011, 2026-12-08): SX1262 commands answered. |
| LoRa_MOSI | 10 | SX1262 SPI data in | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not driven by the radio-off image; SPI2 MOSI in W-009. Seen working on board C (W-011, 2026-12-08): SX1262 commands answered. |
| LoRa_MISO | 11 | SX1262 SPI data out | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Input; SPI2 MISO in W-009. Seen working on board C (W-011, 2026-12-08): status and 163-byte frames read back. |
| LoRa_BUSY | 13 | SX1262 busy | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Input. W-009 waits for it low before every command (20 ms limit). Seen working on board C (W-011, 2026-12-08): every command waited for BUSY low; no busy timeout. |
| DIO1 | 14 | SX1262 interrupt | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Input. W-009 polls it for TxDone, RxDone and timeout. Seen working on board C (W-011, 2026-12-08): TxDone for 11 of 11 transmits, RxDone for 249 frames. |
| TCXO supply | none (SX1262 DIO3) | 32 MHz TCXO X1 powered from DIO3 through L13 | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Off while the SX1262 is in reset. W-009 sets 1.8 V with a 5 ms start-up (Heltec's value) and refuses to start if device errors remain after calibration; still to confirm on the board (gap U-6). |
| OLED_SDA | 17 | OLED I2C data | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Seen working on board C (W-011, 2026-12-08): `display on`, screen shows uptime. |
| OLED_SCL | 18 | OLED I2C clock | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Seen working on board C (W-011, 2026-12-08): `display on`, screen shows uptime. |
| OLED_RST | 21 | OLED reset, active low | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Seen working on board C (W-011, 2026-12-08): `display on`, screen shows uptime. |
| Vext_Ctrl | 36 | Gate of P-FET Q2 (via R10 1 kΩ, R8 100 kΩ pull-up): low = Vext on | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Vext feeds the OLED. Same polarity as Trail's V4.2 code (low = on). Heltec's library once switched V4 Vext to active-high; the stage-1 display check settles it for this unit. |
| A_DN | 19 | USB D− (native USB) | From schematic | 2026-12-04 | Schematic V4.3; W-002 | |
| A_DP | 20 | USB D+ (native USB) | From schematic | 2026-12-04 | Schematic V4.3; W-002 | |
| USER_Key | 0 | PRG/USER button to GND, pull-up R12 10 kΩ; boot strap (held low = ROM download) | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not used by the radio-off image. Seen working on board C (W-011, 2026-12-08): PRG + RST entered download mode; strap register 0x1 (GPIO0 low at the last reset). |
| CHIP_PU | EN | RST button S1 to GND, pull-up R15 10 kΩ, C5 2.2 µF | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not a GPIO. |
| ADC_IN | 1 | Battery divider output (R27 390 kΩ / R28 100 kΩ) | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not used yet. |
| ADC_Ctrl | 37 | Battery divider switch (Q6 then Q5), high = connected | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not used yet. |
| LED | 35 | White LED3 through R34 330 Ω, active high | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not used yet. |
| VGNSS_Ctrl | 34 | Gate of P-FET Q7 (R22 1 kΩ, R21 10 kΩ pull-up): low = GNSS power on | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Not used yet. |
| RX_GPS | 38 | GNSS header: GNSS receives, ESP32-S3 sends | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Net named from the GNSS side. Matches Trail's V4.2 "TX38". |
| TX_GPS | 39 | GNSS header: GNSS sends, ESP32-S3 receives | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Matches Trail's V4.2 "RX39". |
| WAKE_UP | 40 | GNSS wake | From schematic | 2026-12-04 | Schematic V4.3; W-002 | |
| PPS | 41 | GNSS pulse per second | From schematic | 2026-12-04 | Schematic V4.3; W-002 | |
| RST_GPS | 42 | GNSS reset | From schematic | 2026-12-04 | Schematic V4.3; W-002 | Active level: Unknown for the L76K fitted later. |
