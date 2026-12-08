cmake_minimum_required(VERSION 3.22)

# Heltec WiFi LoRa 32 V4.3 (HTIT-WB32LAF V4.3, ESP32-S3R2, KCT8103L) radio
# check, BUILD-ONLY target for board C (D-266, D-267, D-268; #385). Never
# flash it from this project: every flash and erase target is refused below.
# A bench write happens only in an owner-present session with a recorded
# go-ahead (D-255), from the built files, after the board's flash is saved
# (docs/firmwright/devices/heltec-v4.3/JOURNAL.md, W-009).

# Development build only: there is no release generation for this image.
if(DEFINED OPENTRAIL_RELEASE_GENERATION AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
    message(FATAL_ERROR "The Heltec V4.3 radio check target is a development build only (release generation 0)")
endif()
# No bench switch of the V4.2 bench target applies here.
foreach(refused_switch IN ITEMS
        OPENTRAIL_LORA_LINK_TEST OPENTRAIL_LORA_F7_TEXT_TEST OPENTRAIL_LORA_F7_PHONE_TEST
        OPENTRAIL_LORA_F6_PHONE_TEST OPENTRAIL_CONFIRMATION_EVALUATION
        OPENTRAIL_CONNECTION_DIAGNOSTICS OPENTRAIL_V1_PRODUCTION)
    if(${refused_switch})
        message(FATAL_ERROR "${refused_switch} is not available in the Heltec V4.3 radio check target")
    endif()
endforeach()

set(PROJECT_VER "v43-radio-check-dev")
get_filename_component(OPENTRAIL_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

# Only checked-in components: no component manager, so nothing is fetched.
set(ENV{IDF_COMPONENT_MANAGER} 0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# The radio-off target's bootloader hook, unchanged: the hold starts at the
# very beginning of the second-stage bootloader in this image too.
# bootloader_components/radio_hold_boot_link requires it into the link.
idf_build_set_property(BOOTLOADER_EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/../heltec_v43_radio_off/bootloader_components/radio_hold_boot" APPEND)
# I-034: same image from any checkout folder.
idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=${OPENTRAIL_ROOT}=/opentrail" APPEND)
project(heltec_v43_radio_check)

# The board facts this image is built for (R2 population).
if(NOT CONFIG_IDF_TARGET_ESP32S3 OR NOT CONFIG_ESPTOOLPY_FLASHSIZE_16MB OR
   NOT CONFIG_ESPTOOLPY_FLASHMODE_QIO OR NOT CONFIG_SPIRAM_MODE_QUAD OR
   NOT CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG OR NOT CONFIG_PARTITION_TABLE_CUSTOM OR
   NOT CONFIG_PARTITION_TABLE_CUSTOM_FILENAME STREQUAL "../heltec_v4_bench/partitions.csv")
    message(FATAL_ERROR "Heltec V4.3 R2 needs ESP32-S3, 16 MiB QIO flash, quad PSRAM, the USB console "
        "and the Heltec V4 partition layout; build with a fresh sdkconfig")
endif()
# The LoRa radio is the only radio: Bluetooth is off and Wi-Fi is never
# linked (heltec_v43_radio_check_target_tests.py checks the sources).
if(CONFIG_BT_ENABLED)
    message(FATAL_ERROR "The Heltec V4.3 radio check target must not enable Bluetooth")
endif()
# L-07, I-149: main-task stack floor.
if(NOT CONFIG_ESP_MAIN_TASK_STACK_SIZE MATCHES "^[0-9]+$" OR CONFIG_ESP_MAIN_TASK_STACK_SIZE LESS 16384)
    message(FATAL_ERROR "The main task needs at least 16384 stack bytes; build with a fresh sdkconfig")
endif()

# Upload refused, as on the radio-off target: every flash or erase target
# first runs this refusal, which fails before esptool can start.
add_custom_target(v43_upload_refused
    COMMAND ${CMAKE_COMMAND} -E echo "Upload prohibited for the Heltec V4.3 radio check build-only target"
    COMMAND ${CMAKE_COMMAND} -E false
    VERBATIM)
foreach(device_target IN ITEMS
        flash app-flash bootloader-flash partition-table-flash otadata-flash
        encrypted-flash encrypted-app-flash encrypted-bootloader-flash
        encrypted-partition-table-flash erase-flash erase_flash erase-otadata
        dfu-flash uf2-flash)
    if(TARGET ${device_target})
        add_dependencies(${device_target} v43_upload_refused)
    endif()
endforeach()
