# MeshTrail Firmware · Heltec WiFi LoRa 32 V4.3, radio check build target

**Build only. Never flash it from this project.** Every flash and erase
target depends on `v43_upload_refused`, which fails before esptool starts. A
bench write is done with the owner present and the owner's recorded go-ahead
(D-255), from the built files, after the board's flash is saved: see the
board C bench plan in the
[V4.3 journal](../../../docs/firmwright/devices/heltec-v4.3/JOURNAL.md) (W-009).

The first MeshTrail image that turns the radio on for the Heltec V4.3 (PCB
print `HTIT-WB32LAF V4.3`, ESP32-S3R2, SX1262 with a KCT8103L front end),
board C (D-266, D-267, D-268; issue #385). It is a bench radio check, not the
MeshTrail application: no Bluetooth, no Wi-Fi, no pairing, no messages.

## What it does

- Holds the radio off from the second-stage bootloader on, with the
  radio-off target's own hook (`bootloader_components/radio_hold_boot_link`
  pulls `../heltec_v43_radio_off/bootloader_components/radio_hold_boot` into
  the bootloader; the bootloader binary is the same bytes). `app_main`
  applies the hold again first.
- Identifies the board before anything else: CSD (GPIO2) is pulled up to the
  switched front-end rail on a V4.3 (R33) and down on a V4.2 (R4). With Vfem
  off and the pad pull-up on, a V4.3 reads 0; with Vfem on and the pad
  pull-down on, it reads 1. Any other result, a failed self-check (ESP32-S3,
  16 MiB flash, 2 MiB PSRAM) or a failed SPI bus refuses the radio.
- Stays in the hold until a typed command. On USB serial:

| Command | What it does |
|---|---|
| `status` | Board, radio state, front-end mode, profile, power setting, cap, counters, last chip status and device errors |
| `rx` / `rx lna` | Turns the radio on (front-end sequence below) and receives, in bypass (CTX=1, default) or with the LNA (CTX=0) |
| `lna on` / `lna off` | Changes the receive front end, with the SX1262 in confirmed standby |
| `power <dBm>` | Asks for an SX1262 setting; refused below -9, above the cap, or more than 1 dB above the highest completed transmit |
| `tx [count]` | Sends 1 to 20 Link Test beacons (21 bytes), one a second, at the current setting |
| `off` | Standby, then CTX, CSD, Vfem enable and reset low; the hold again |

- Uses the D-135 bench profile of boards A and B unchanged (925.1 MHz,
  500 kHz, SF7, CR 4/5, sync word 0x12, preamble 8, explicit header, CRC)
  and the V4.2 Link Test beacon format, so boards A and B log board C's
  beacons with RSSI and SNR and board C logs theirs, with the raw packet
  status bytes and the front-end mode.

## Transmit power cap

Values are SX1262 `SetTxParams` settings; the KCT8103L adds about +13 dB
(Heltec's measured V4.3.1 table) and has no transmit bypass. In
[`board/hv43_radio.hpp`](board/hv43_radio.hpp):

| Board, profile | Grant (FCC ID 2A2GJ-HTIT-WBR2H) | Cap | Expected output |
|---|---|---|---|
| V4.3, D-135 bench (925.1 MHz, 500 kHz) | DTS 923.3-927.5 MHz, 0.0155 W (11.9 dBm) | **-3** | 9.64 to 10.63 dBm measured by Heltec; worst sample 1.27 dB under the grant |
| V4.3, US hopping (902.3-914.9 MHz, 125 kHz) | DSS, 0.0063 W (8 dBm) | **-6** | 6.77 to 7.82 dBm measured by Heltec |
| Any other board or profile | none | refused | |

The first transmit after every start is -9 dBm (about 4 dBm out). The
setting goes up 1 dB at a time, and only after a transmit at the level below
completed. The governor and the driver each enforce these rules; the driver
refuses any `SetTxParams` above its cap. This image transmits on the bench
profile only; the hopping cap is in the table for the radio work that
follows.

## Front-end sequence

From the research report (W-008), section 6, with Heltec's waits:

1. Core up with the front end off: reset, standby, TCXO 1.8 V, calibration,
   device errors cleared and checked, DC-DC, **DIO2 as the RF switch (CPS)**,
   LoRa, image calibration 902-928 MHz, frequency, PA config 04 07 00 01,
   **-9 dBm**, TX clamp fix, modulation, packet, sync word, IRQs; device
   errors and standby checked again.
2. Front end on: **Vfem, 1 ms, then CSD**, 1 ms.
3. Receive: CTX for the mode, 1 ms, continuous receive.
4. Transmit: standby confirmed, **CTX=1, 2 ms**, the 500 kHz fix, power,
   payload, SetTx. After TxDone, standby confirmed, then CTX for receive.
5. CTX is set to 0 only after the SX1262 has confirmed standby, so CTX=0
   never meets DIO2=1. A fault (no TxDone within 500 ms, SPI or BUSY failure,
   device errors) drives CSD low first, then the SX1262 reset, then CTX,
   then the Vfem enable.

## Build

ESP-IDF v6.0.2, target esp32s3, from an exported ESP-IDF PowerShell, with a
fresh build folder and sdkconfig:

```
idf.py -C firmware/targets/heltec_v43_radio_check -B <build> -DSDKCONFIG=<build>/sdkconfig build
```

Host tests: `tests/host/heltec_v43_radio_tests.cpp` (cap, governor,
identification, and the sequence through a fake SX1262 that checks the
front-end rules at every step) and
`tests/host/heltec_v43_radio_check_target_tests.py` (source admission).
