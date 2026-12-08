# Heltec V4.3 radio check build-only application (board C).
# Target source: app_main.cpp. Shared source: the OLED text renderer only.
# Board layer: this target's board/ (radio) and the radio-off target's
# board/ (pins and hold), both header only. Headers from the V4.2 bench
# application, unchanged: the Link Test beacon and the packet-status decoder.
# No RadioLib, no Bluetooth, no Wi-Fi.
set(OPENTRAIL_COMPONENT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../components")
idf_component_register(
    SRCS
        "app_main.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/oled_presentation.cpp"
    INCLUDE_DIRS
        "../board"
        "../../heltec_v43_radio_off/board"
        "${OPENTRAIL_COMPONENT_ROOT}/radio/include"
        "${OPENTRAIL_COMPONENT_ROOT}/time/include"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/include"
    PRIV_REQUIRES
        esp_app_format
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_spi
        esp_lcd
        esp_psram
        esp_rom
        esp_system
        esp_timer
        soc
        spi_flash
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
