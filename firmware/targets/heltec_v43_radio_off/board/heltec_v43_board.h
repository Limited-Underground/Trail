/*
 * Heltec WiFi LoRa 32 V4.3 (PCB print HTIT-WB32LAF V4.3, ESP32-S3R2, SX1262,
 * KCT8103L front end): board facts for the radio-off build-only target.
 *
 * Plain C, header only, so that the second-stage bootloader hook (C), the
 * application (C++) and the host tests (C++) use the same table and the same
 * hold sequence. No ESP-IDF include here: the ESP32-S3 register port lives in
 * heltec_v43_radio_hold_esp.h.
 *
 * Source of every pin: Heltec's exact-print schematic HTIT-WB32LAF_V4.3.pdf
 * (one sheet, downloaded 2026-12-04, SHA-256
 * b846f7bbdb156ad938e3df34b8803de63e8180b9895417d6206e2094f429a2e1), each
 * net traced to its ESP32-S3 pin. Nothing here is verified on hardware yet;
 * the status of each pin is in docs/firmwright/devices/heltec-v4.3/PINMAP.md.
 */
#ifndef HELTEC_V43_BOARD_H
#define HELTEC_V43_BOARD_H

#ifdef __cplusplus
extern "C" {
#endif

/* RF front end (KCT8103L) and its supply. */
#define HV43_GPIO_PA_CSD 2    /* KCT8103L CSD: 0 = shutdown; 10 k pull-up to Vfem (R33) */
#define HV43_GPIO_PA_CTX 5    /* KCT8103L CTX: with CPS=0, 0 = receive LNA, 1 = receive bypass;
                                 transmit needs CSD=1, CTX=1, CPS=1. 10 k pull-down (R40) */
#define HV43_GPIO_VFEM_CTRL 7 /* TLV75733P enable for Vfem; 5.1 M pull-up to 3V3 (R41) */
/* SX1262. Its DIO2 drives KCT8103L CPS (net PA_CPS); DIO3 powers the 32 MHz TCXO. */
#define HV43_GPIO_LORA_NSS 8   /* 10 k pull-up (R39) */
#define HV43_GPIO_LORA_SCK 9
#define HV43_GPIO_LORA_MOSI 10
#define HV43_GPIO_LORA_MISO 11
#define HV43_GPIO_LORA_RST 12  /* active low; 10 k pull-up (R42) */
#define HV43_GPIO_LORA_BUSY 13
#define HV43_GPIO_LORA_DIO1 14
/* OLED (SSD1306 128x64 on the V4 OLED SKU) and its switched supply. */
#define HV43_GPIO_OLED_SDA 17
#define HV43_GPIO_OLED_SCL 18
#define HV43_GPIO_OLED_RST 21
#define HV43_GPIO_VEXT_CTRL 36 /* P-FET Q2 gate, 100 k pull-up: low = Vext on */
/* Native USB. */
#define HV43_GPIO_USB_DN 19
#define HV43_GPIO_USB_DP 20
/* Buttons, LED, battery. */
#define HV43_GPIO_USER_KEY 0   /* PRG/USER button to GND, 10 k pull-up (R12); boot strap */
#define HV43_GPIO_ADC_IN 1     /* battery divider output (ADC1 channel 0) */
#define HV43_GPIO_LED 35       /* white LED3, active high */
#define HV43_GPIO_ADC_CTRL 37  /* battery divider switch, high = connected */
/* Optional GNSS header (P3). Net names are from the GNSS module's side. */
#define HV43_GPIO_VGNSS_CTRL 34 /* P-FET Q7 gate, 10 k pull-up: low = GNSS power on */
#define HV43_GPIO_GNSS_RX 38    /* net RX_GPS: GNSS receives, ESP32-S3 transmits */
#define HV43_GPIO_GNSS_TX 39    /* net TX_GPS: GNSS transmits, ESP32-S3 receives */
#define HV43_GPIO_GNSS_WAKE 40
#define HV43_GPIO_GNSS_PPS 41
#define HV43_GPIO_GNSS_RST 42

/* The tables below are used by some including files and not others. */
#if defined(__GNUC__)
#define HV43_MAYBE_UNUSED __attribute__((unused))
#else
#define HV43_MAYBE_UNUSED
#endif

#define HV43_FLASH_BYTES (16UL * 1024UL * 1024UL)
#define HV43_PSRAM_BYTES (2UL * 1024UL * 1024UL)

typedef struct {
    const char *net; /* schematic net name */
    int gpio;        /* ESP32-S3 GPIO number */
} hv43_pin;

/* Every net the firmware may use or must leave alone, one row per net. */
static const hv43_pin HV43_SCHEMATIC_PINS[] HV43_MAYBE_UNUSED = {
    {"PA_CSD", HV43_GPIO_PA_CSD},         {"PA_CTX", HV43_GPIO_PA_CTX},
    {"VFEM_Ctrl", HV43_GPIO_VFEM_CTRL},   {"LoRa_NSS", HV43_GPIO_LORA_NSS},
    {"LoRa_SCK", HV43_GPIO_LORA_SCK},     {"LoRa_MOSI", HV43_GPIO_LORA_MOSI},
    {"LoRa_MISO", HV43_GPIO_LORA_MISO},   {"LoRa_RST", HV43_GPIO_LORA_RST},
    {"LoRa_BUSY", HV43_GPIO_LORA_BUSY},   {"DIO1", HV43_GPIO_LORA_DIO1},
    {"OLED_SDA", HV43_GPIO_OLED_SDA},     {"OLED_SCL", HV43_GPIO_OLED_SCL},
    {"OLED_RST", HV43_GPIO_OLED_RST},     {"Vext_Ctrl", HV43_GPIO_VEXT_CTRL},
    {"A_DN", HV43_GPIO_USB_DN},           {"A_DP", HV43_GPIO_USB_DP},
    {"USER_Key", HV43_GPIO_USER_KEY},     {"ADC_IN", HV43_GPIO_ADC_IN},
    {"LED", HV43_GPIO_LED},               {"ADC_Ctrl", HV43_GPIO_ADC_CTRL},
    {"VGNSS_Ctrl", HV43_GPIO_VGNSS_CTRL}, {"RX_GPS", HV43_GPIO_GNSS_RX},
    {"TX_GPS", HV43_GPIO_GNSS_TX},        {"WAKE_UP", HV43_GPIO_GNSS_WAKE},
    {"PPS", HV43_GPIO_GNSS_PPS},          {"RST_GPS", HV43_GPIO_GNSS_RST},
};
#define HV43_SCHEMATIC_PIN_COUNT (sizeof(HV43_SCHEMATIC_PINS) / sizeof(HV43_SCHEMATIC_PINS[0]))

typedef struct {
    const char *net;
    int gpio;
    int level;
} hv43_hold_step;

/*
 * The radio-off hold, in order. Every step drives its pin low.
 * KCT8103L modes (CSD, CTX, CPS; CPS is SX1262 DIO2), from the datasheet
 * table quoted in Meshtastic variants/esp32s3/heltec_v4/variant.h (read
 * 2026-12-04, vendor-derived, not verified on hardware): CSD=0 shutdown;
 * 1,0,0 receive LNA; 1,1,0 receive bypass; 1,1,1 transmit. Every hold level
 * below is low, which is shutdown whatever the table says about the others.
 *
 * Before driving a pin, the hold releases any RTC pad hold on it and routes
 * the pad back to the digital GPIO matrix: firmware such as Meshtastic sets
 * rtc_gpio_hold_en on GPIO2, 5, 7 and 12 before sleep, and a pad hold
 * survives a software reset, so it would otherwise block these writes. The
 * hold is not latched again afterwards, so a later image (a restored
 * factory or Meshtastic image) finds the pads free.
 *
 *  1. PA_CTX low: receive LNA rather than bypass, and one of the three highs
 *     transmit needs is gone (R40 already pulls it down).
 *  2. PA_CSD low: front end shut down. R33 pulls CSD up to Vfem, so with the
 *     rail up and GPIO2 floating the front end sits in LNA receive (CSD=1,
 *     CTX=0); this ends that.
 *  3. VFEM_Ctrl low: the front-end supply off. R41 (5.1 M) pulls the enable
 *     up, so the rail is ON whenever GPIO7 is not driven (power-on, reset,
 *     ROM download mode) unless a pad pull-down wins; measure it (PREMORTEM).
 *     CSD goes low before the rail, as in Heltec's own sleep sequence.
 *  4. LoRa_RST low: SX1262 held in reset (R42 pulls it up), so DIO2 (CPS)
 *     and DIO3 (TCXO supply) stay inactive and the chip can never be commanded.
 * GPIO46 is not in the list: on V4.2 it drove CPS, on V4.3 it only reaches
 * header JP5. It is a boot strap pin and is left alone.
 */
static const hv43_hold_step HV43_RADIO_HOLD[] HV43_MAYBE_UNUSED = {
    {"PA_CTX", HV43_GPIO_PA_CTX, 0},
    {"PA_CSD", HV43_GPIO_PA_CSD, 0},
    {"VFEM_Ctrl", HV43_GPIO_VFEM_CTRL, 0},
    {"LoRa_RST", HV43_GPIO_LORA_RST, 0},
};
#define HV43_RADIO_HOLD_COUNT (sizeof(HV43_RADIO_HOLD) / sizeof(HV43_RADIO_HOLD[0]))

/* GPIO access used by the hold, so the host tests can record every call. */
typedef struct {
    /* Release any RTC pad hold on the pin and route the pad to the digital
     * GPIO matrix, so the next two calls take effect. */
    void (*release_hold)(void *ctx, int gpio);
    /* Preset the output latch (no effect on the pad until the output is enabled). */
    void (*set_latch)(void *ctx, int gpio, int level);
    /* Route the pin to the GPIO matrix as a plain output and enable the driver
     * (input stays enabled so the pad can be read back). */
    void (*enable_output)(void *ctx, int gpio);
    int (*output_enabled)(void *ctx, int gpio);
    int (*latch_level)(void *ctx, int gpio);
    int (*pad_level)(void *ctx, int gpio);
    /* 1 if an RTC pad hold is engaged or the pad is routed to the RTC mux. */
    int (*pad_held)(void *ctx, int gpio);
} hv43_gpio_port;

/* Release, latch, then enable, pin by pin in HV43_RADIO_HOLD order, so no
 * pin ever drives a high level on the way. Safe to call again at any time. */
static inline void hv43_radio_hold_apply(const hv43_gpio_port *port, void *ctx)
{
    unsigned i;
    for (i = 0; i < HV43_RADIO_HOLD_COUNT; ++i) {
        port->release_hold(ctx, HV43_RADIO_HOLD[i].gpio);
        port->set_latch(ctx, HV43_RADIO_HOLD[i].gpio, HV43_RADIO_HOLD[i].level);
        port->enable_output(ctx, HV43_RADIO_HOLD[i].gpio);
    }
}

/* Returns 0 when every hold pin is a free (no RTC hold, digital mux), enabled
 * output whose latch and pad both read the hold level; otherwise bit i is set
 * for each failing step i. */
static inline unsigned hv43_radio_hold_faults(const hv43_gpio_port *port, void *ctx)
{
    unsigned faults = 0;
    unsigned i;
    for (i = 0; i < HV43_RADIO_HOLD_COUNT; ++i) {
        const int gpio = HV43_RADIO_HOLD[i].gpio;
        const int level = HV43_RADIO_HOLD[i].level;
        if (port->pad_held(ctx, gpio) || !port->output_enabled(ctx, gpio) ||
            port->latch_level(ctx, gpio) != level ||
            port->pad_level(ctx, gpio) != level) {
            faults |= 1U << i;
        }
    }
    return faults;
}

#ifdef __cplusplus
}
#endif

#endif /* HELTEC_V43_BOARD_H */
