# MeshTrail Repeater (docs/firmware/REPEATER_BUILD_PROFILE.md): its own short
# program in place of the phone's board. No Bluetooth, pairing, chat, group or
# message-key code, and nothing that writes storage.
include("${CMAKE_CURRENT_LIST_DIR}/repeater_settings.cmake")
opentrail_repeater_settings_header("${OPENTRAIL_REPEATER_SETTINGS}" "${OPENTRAIL_COMPONENT_ROOT}/../.."
    "${CMAKE_CURRENT_BINARY_DIR}/repeater_generated/repeater_settings.h")
set(OPENTRAIL_RADIOLIB_HAL "${CMAKE_CURRENT_LIST_DIR}/../../heltec_v4_radio_diag/main")
idf_component_register(
    SRCS
        "repeater_main.cpp"
        "repeater_gps.cpp"
        "heltec_v4_factory_reset_input.cpp"
        "heltec_v4_lora.cpp" "${OPENTRAIL_RADIOLIB_HAL}/esp32_radiolib_hal.cpp"
        "radio_hal/heltec_v4_radio_hal.cpp"
        "heltec_board_check.cpp"
        "heltec_v4_secure_random.cpp"
        "heltec_v4_battery.cpp"
        "heltec_v4_oled.cpp"
        "heltec_startup_display.cpp"
        "heltec_oled_presentation.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/oled_presentation.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/compact_status_footer.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/time/src/oled_clock.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/relay_envelope.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/repeater_relay.cpp"
    INCLUDE_DIRS
        "."
        "${CMAKE_CURRENT_LIST_DIR}/radio_hal"
        "${OPENTRAIL_RADIOLIB_HAL}"
        "${CMAKE_CURRENT_BINARY_DIR}/repeater_generated"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/include"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/include"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/include"
        "${OPENTRAIL_COMPONENT_ROOT}/protocol/include"
        "${OPENTRAIL_COMPONENT_ROOT}/radio/include"
        "${OPENTRAIL_COMPONENT_ROOT}/security/include"
        "${OPENTRAIL_COMPONENT_ROOT}/security_evaluation/include"
        "${OPENTRAIL_COMPONENT_ROOT}/time/include"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/include"
    REQUIRES
        bootloader_support esp_adc esp_app_format esp_partition esp_system esp_timer esp_driver_gpio esp_driver_i2c esp_driver_uart esp_lcd
        spi_flash
    PRIV_REQUIRES espressif__libsodium jgromes__radiolib esp_driver_spi
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    OPENTRAIL_REPEATER=1
    OPENTRAIL_RELEASE_GENERATION=${OPENTRAIL_RELEASE_GENERATION}UL
    OPENTRAIL_BOARD_HELTEC_V43=$<BOOL:$<STREQUAL:${OPENTRAIL_BOARD},heltec_v4_3>>
    OPENTRAIL_BOARD_THINKNODE_G3=0)
target_link_libraries(${COMPONENT_LIB} PRIVATE idf::espressif__libsodium idf::jgromes__radiolib idf::esp_driver_spi)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
