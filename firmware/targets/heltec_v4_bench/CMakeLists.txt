cmake_minimum_required(VERSION 3.16)

option(OPENTRAIL_CONNECTION_DIAGNOSTICS "Enable bounded OT0101e connection observations" OFF)
option(OPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY "Keep live sensor fields in diagnostic display" ON)
option(OPENTRAIL_CONFIRMATION_EVALUATION "Enable OT216 protected BLE confirmation evaluation" OFF)
# F5 step R1: bench LoRa link test (unauthenticated beacons between boards). Off in
# every normal build; never combine with a release generation.
option(OPENTRAIL_LORA_LINK_TEST "Enable the bench LoRa link test beacons" OFF)
# The same bench image without its own test signals (battery test): it sends no
# beacons, ignores those it hears and measures no idle noise. Link Test only.
option(OPENTRAIL_LINK_TEST_QUIET "Link Test image without the bench beacons and noise measuring" OFF)
option(OPENTRAIL_LORA_F7_TEXT_TEST "Exercise typed board-to-board text in the LoRa link test" OFF)
option(OPENTRAIL_LORA_F6_PHONE_TEST "Exercise bounded phone-to-phone quick statuses in the LoRa Link Test" OFF)
# F12 B12 bench image: hold after every send counter and receive floor write so the
# operator can cut the power at that exact point. Link Test only; never a product build.
option(OPENTRAIL_F12_CUT_TEST "Hold after each counter or receive-floor write for the F12 power-cut bench" OFF)
option(OPENTRAIL_F12_CUT_INTRODUCED_ONLY "F12 cut image: hold on introduced pair lanes only, log the other paths" OFF)
# Shorter holds suit a scripted reset; 8 s leaves an operator time to act.
set(OPENTRAIL_F12_CUT_HOLD_MS "8000" CACHE STRING "F12 cut image: length of each hold in ms (500 to 60000)")
# Groups nearby and request to join (docs/security/GROUPS_NEARBY_V1.md): not in
# V1. Off in every normal build and refused in V1 production until it is benched.
option(OPENTRAIL_GROUPS_NEARBY "Build groups nearby with request to join" OFF)
# Direct messages between a server's board and one member
# (docs/security/SERVER_DIRECT_MESSAGES_V1.md): not in V1. Off in every normal
# build and refused in V1 production until it is benched. The storage areas are
# known to every build either way.
option(OPENTRAIL_SERVER_DIRECT "Build direct messages with a group's server" OFF)
# The gateway offers them only on a link whose server certificate it checked, and
# there is no such link yet. This lifts it on the plain development link, for a
# bench with made-up texts only: anyone on that network can read them.
option(OPENTRAIL_SERVER_DIRECT_BENCH_LINK "Bench only: direct messages over the plain gateway link" OFF)
# MeshTrail Repeater (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md): the ordinary
# board's side. Off in every normal build and refused in V1 production until it
# is benched.
option(OPENTRAIL_RELAY "Private chats may go through a MeshTrail Repeater" OFF)
# Bench only: this board takes no chat frame from the other board's own radio,
# only the repeater's copy, so two boards on one desk prove the repeater.
option(OPENTRAIL_BENCH_RELAY_ONLY "Bench only: take chat frames from a repeater, not directly" OFF)
# Board-pinned qualification builds keep their existing release-generation path.
# A V1 tester build must use a qualified product radio and security composition.
option(OPENTRAIL_V1_PRODUCTION "Request a MeshTrail V1 tester build" OFF)
if(OPENTRAIL_V1_PRODUCTION)
    set(enabled_bench_switches)
    foreach(bench_switch IN ITEMS
            OPENTRAIL_CONNECTION_DIAGNOSTICS
            OPENTRAIL_CONFIRMATION_EVALUATION
            OPENTRAIL_LORA_LINK_TEST
            OPENTRAIL_LINK_TEST_QUIET
            OPENTRAIL_LORA_F7_TEXT_TEST
            OPENTRAIL_LORA_F7_PHONE_TEST
            OPENTRAIL_LORA_F6_PHONE_TEST
            OPENTRAIL_F12_CUT_TEST
            OPENTRAIL_GROUPS_NEARBY
            OPENTRAIL_SERVER_DIRECT
            OPENTRAIL_SERVER_DIRECT_BENCH_LINK
            OPENTRAIL_RELAY
            OPENTRAIL_BENCH_RELAY_ONLY)
        if(${bench_switch})
            list(APPEND enabled_bench_switches "${bench_switch}")
        endif()
    endforeach()
    if(enabled_bench_switches)
        list(JOIN enabled_bench_switches ", " bench_switch_list)
        message(FATAL_ERROR "MeshTrail V1 production rejects enabled bench switches: ${bench_switch_list}")
    endif()
endif()
# Gateway build (D-374, D-385): the radio runtime plus Wi-Fi and the plain
# development link (dev-0) to Trail-Server on the LAN. A development build only
# (release generation 0), never with Link Test, an evaluation, the USB update
# path or V1 production. Its network and server come from a settings file
# outside the checkout (OPENTRAIL_GATEWAY_SETTINGS), never from the repository.
option(OPENTRAIL_GATEWAY "Build the gateway profile (Wi-Fi link to Trail-Server, dev-0)" OFF)
if(OPENTRAIL_GATEWAY)
    foreach(gateway_excluded IN ITEMS OPENTRAIL_V1_PRODUCTION OPENTRAIL_LORA_LINK_TEST
            OPENTRAIL_CONFIRMATION_EVALUATION OPENTRAIL_USB_UPDATE OPENTRAIL_CONNECTION_DIAGNOSTICS)
        if(${gateway_excluded})
            message(FATAL_ERROR "The gateway build excludes ${gateway_excluded}")
        endif()
    endforeach()
endif()
# The repeater itself (docs/firmware/REPEATER_BUILD_PROFILE.md): its own program
# on this board, a development build only. The devices it serves come from a
# settings file outside the checkout (OPENTRAIL_REPEATER_SETTINGS).
option(OPENTRAIL_REPEATER "Build the MeshTrail Repeater" OFF)
if(OPENTRAIL_REPEATER)
    foreach(repeater_excluded IN ITEMS OPENTRAIL_V1_PRODUCTION OPENTRAIL_LORA_LINK_TEST OPENTRAIL_GATEWAY
            OPENTRAIL_CONFIRMATION_EVALUATION OPENTRAIL_USB_UPDATE OPENTRAIL_CONNECTION_DIAGNOSTICS
            OPENTRAIL_GROUPS_NEARBY OPENTRAIL_SERVER_DIRECT OPENTRAIL_RELAY OPENTRAIL_BENCH_RELAY_ONLY)
        if(${repeater_excluded})
            message(FATAL_ERROR "The repeater build excludes ${repeater_excluded}")
        endif()
    endforeach()
endif()
# A11 step 1 (docs/firmware/PRODUCTION_SECURITY_PLAN.md): the radio and messaging
# runtime (LoRa, board pairing, chats, groups, people nearby, location) is built
# in Link Test builds, the gateway build and V1 production builds. Only Link
# Test adds the unauthenticated bench beacons and the bench-only switches above.
# The repeater takes the radio alone (main/repeater.cmake).
if(OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_V1_PRODUCTION OR OPENTRAIL_GATEWAY OR OPENTRAIL_REPEATER)
    set(OPENTRAIL_RADIO_RUNTIME ON CACHE INTERNAL "Radio and messaging runtime built (Link Test or V1 production)" FORCE)
else()
    set(OPENTRAIL_RADIO_RUNTIME OFF CACHE INTERNAL "Radio and messaging runtime built (Link Test or V1 production)" FORCE)
endif()

if(OPENTRAIL_GROUPS_NEARBY AND NOT OPENTRAIL_RADIO_RUNTIME)
    message(FATAL_ERROR "Groups nearby requires the radio runtime (Link Test or the gateway build)")
endif()
if(OPENTRAIL_SERVER_DIRECT AND NOT OPENTRAIL_RADIO_RUNTIME)
    message(FATAL_ERROR "Direct messages with a server require the radio runtime (Link Test or the gateway build)")
endif()
if(OPENTRAIL_SERVER_DIRECT_BENCH_LINK AND NOT (OPENTRAIL_GATEWAY AND OPENTRAIL_SERVER_DIRECT))
    message(FATAL_ERROR "OPENTRAIL_SERVER_DIRECT_BENCH_LINK requires OPENTRAIL_GATEWAY and OPENTRAIL_SERVER_DIRECT")
endif()

if(OPENTRAIL_RELAY AND NOT OPENTRAIL_RADIO_RUNTIME)
    message(FATAL_ERROR "OPENTRAIL_RELAY requires the radio runtime (Link Test or the gateway build)")
endif()
if(OPENTRAIL_BENCH_RELAY_ONLY AND NOT (OPENTRAIL_RELAY AND OPENTRAIL_LORA_LINK_TEST))
    message(FATAL_ERROR "OPENTRAIL_BENCH_RELAY_ONLY requires OPENTRAIL_RELAY and OPENTRAIL_LORA_LINK_TEST")
endif()

if(NOT OPENTRAIL_CONNECTION_DIAGNOSTICS AND NOT OPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY)
    message(FATAL_ERROR "Sensor display isolation requires connection diagnostics")
endif()
if(OPENTRAIL_LINK_TEST_QUIET AND NOT OPENTRAIL_LORA_LINK_TEST)
    message(FATAL_ERROR "OPENTRAIL_LINK_TEST_QUIET requires OPENTRAIL_LORA_LINK_TEST")
endif()
if(OPENTRAIL_LORA_F7_TEXT_TEST AND NOT OPENTRAIL_LORA_LINK_TEST)
    message(FATAL_ERROR "The F7 text test requires the LoRa link test")
endif()
option(OPENTRAIL_LORA_F7_PHONE_TEST "Exercise bounded phone-to-phone text in the LoRa Link Test" OFF)
if(OPENTRAIL_LORA_F7_PHONE_TEST AND (NOT OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_LORA_F7_TEXT_TEST))
    message(FATAL_ERROR "The F7 phone test requires Link Test and excludes the fixed F7 sample")
endif()
if(OPENTRAIL_LORA_F6_PHONE_TEST AND
   (NOT OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_LORA_F7_TEXT_TEST OR OPENTRAIL_LORA_F7_PHONE_TEST))
    message(FATAL_ERROR "The F6 phone test requires Link Test and excludes the F7 text modes")
endif()
if(OPENTRAIL_LORA_LINK_TEST AND OPENTRAIL_CONFIRMATION_EVALUATION)
    message(FATAL_ERROR "The LoRa link test and the confirmation evaluation are separate builds")
endif()
if(OPENTRAIL_F12_CUT_INTRODUCED_ONLY AND NOT OPENTRAIL_F12_CUT_TEST)
    message(FATAL_ERROR "OPENTRAIL_F12_CUT_INTRODUCED_ONLY requires OPENTRAIL_F12_CUT_TEST")
endif()
if(NOT OPENTRAIL_F12_CUT_HOLD_MS MATCHES "^[1-9][0-9][0-9][0-9]?[0-9]?$" OR
        OPENTRAIL_F12_CUT_HOLD_MS LESS 500 OR OPENTRAIL_F12_CUT_HOLD_MS GREATER 60000)
    message(FATAL_ERROR "OPENTRAIL_F12_CUT_HOLD_MS must be 500 to 60000")
endif()
if(OPENTRAIL_F12_CUT_TEST AND NOT OPENTRAIL_LORA_LINK_TEST)
    message(FATAL_ERROR "The F12 power-cut hold requires the LoRa link test")
endif()
if(OPENTRAIL_CONFIRMATION_EVALUATION)
    get_filename_component(OPENTRAIL_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
    set(PROJECT_VER "ot216-ble-confirmation-v1")

    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.confirmation-eval.defaults")
endif()
# L7 step 4: the Firmware Loader's release generation. 0 marks a development build, never a
# release; a release build passes -DOPENTRAIL_RELEASE_GENERATION=<n> (n >= 1, strictly increasing).
set(OPENTRAIL_RELEASE_GENERATION "0" CACHE STRING "Firmware Loader release generation (0 = development build)")
if(NOT OPENTRAIL_RELEASE_GENERATION MATCHES "^(0|[1-9][0-9]?[0-9]?[0-9]?[0-9]?[0-9]?[0-9]?[0-9]?[0-9]?)$")
    message(FATAL_ERROR "OPENTRAIL_RELEASE_GENERATION must be 0 or a positive integer below 1000000000")
endif()
# I-051: the radio runtime (board pairing) needs the 24576-byte main task stack.
if(OPENTRAIL_RADIO_RUNTIME)
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.lora-link-test.defaults")
endif()
if(OPENTRAIL_LORA_LINK_TEST AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
    message(FATAL_ERROR "The LoRa link test is a development build only (release generation 0)")
endif()
if(OPENTRAIL_REPEATER AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
    message(FATAL_ERROR "The repeater build is a development build only (release generation 0)")
endif()
if(OPENTRAIL_GATEWAY)
    if(NOT OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
        message(FATAL_ERROR "The gateway build is a development build only (release generation 0)")
    endif()
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.gateway.defaults")
endif()
# A V1 production build is a release: it carries a release generation of 1 or more.
if(OPENTRAIL_V1_PRODUCTION AND OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
    message(FATAL_ERROR "MeshTrail V1 production needs a release generation of 1 or more")
endif()
# A11 step 3: the signed USB update path. On in every V1 production build;
# available in a standard (no Link Test) development build for the bench.
option(OPENTRAIL_USB_UPDATE "Build the signed USB update path" OFF)
if(OPENTRAIL_V1_PRODUCTION)
    set(OPENTRAIL_USB_UPDATE ON CACHE BOOL "Build the signed USB update path" FORCE)
endif()
if(OPENTRAIL_USB_UPDATE AND (OPENTRAIL_LORA_LINK_TEST OR OPENTRAIL_CONFIRMATION_EVALUATION))
    message(FATAL_ERROR "The signed USB update path is not available with Link Test or the confirmation evaluation")
endif()
if(OPENTRAIL_USB_UPDATE)
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.usb-update.defaults")
endif()
# A11 step 2: NVS encryption (HMAC scheme) in V1 production builds only.
if(OPENTRAIL_V1_PRODUCTION)
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.v1-production.defaults")
endif()
# A11 step 4 (docs/firmware/EFUSE_REHEARSAL.md): the production image with secure
# boot and flash encryption on VIRTUAL eFuses, for an open bench board.
option(OPENTRAIL_EFUSE_REHEARSAL "Build the V1 production image with virtual eFuses (A11 step 4)" OFF)
if(OPENTRAIL_EFUSE_REHEARSAL)
    if(NOT OPENTRAIL_V1_PRODUCTION)
        message(FATAL_ERROR "The eFuse rehearsal is a V1 production build (OPENTRAIL_V1_PRODUCTION=ON)")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.efuse-rehearsal.defaults")
endif()
# D-371: the board this image is for. The application is the same; the board
# layer differs (main/heltec_board_selection.hpp): heltec_v4_2 (GC1109 front
# end, the default) or heltec_v4_3 (KCT8103L front end, SX1262 capped at
# -5 dBm, radio-off hold from the second-stage bootloader).
# D-396: thinknode_g3 (ELECROW ThinkNode G3: 8 MB flash, 8 MB octal PSRAM,
# LR1262 radio, no screen, GNSS or battery input) for the gateway build only
# (docs/firmware/THINKNODE_G3_TARGET.md).
set(OPENTRAIL_BOARD "heltec_v4_2" CACHE STRING "Board: heltec_v4_2, heltec_v4_3 or thinknode_g3")
set_property(CACHE OPENTRAIL_BOARD PROPERTY STRINGS heltec_v4_2 heltec_v4_3 thinknode_g3)
if(NOT OPENTRAIL_BOARD STREQUAL "heltec_v4_2" AND NOT OPENTRAIL_BOARD STREQUAL "heltec_v4_3" AND
   NOT OPENTRAIL_BOARD STREQUAL "thinknode_g3")
    message(FATAL_ERROR "OPENTRAIL_BOARD must be heltec_v4_2, heltec_v4_3 or thinknode_g3, not '${OPENTRAIL_BOARD}'")
endif()
if(OPENTRAIL_REPEATER AND NOT OPENTRAIL_BOARD STREQUAL "heltec_v4_3")
    message(FATAL_ERROR "The repeater builds for heltec_v4_3 only (-DOPENTRAIL_BOARD=heltec_v4_3)")
endif()
if(OPENTRAIL_BOARD STREQUAL "thinknode_g3")
    if(NOT OPENTRAIL_GATEWAY)
        message(FATAL_ERROR "The ThinkNode G3 builds the gateway profile only (-DOPENTRAIL_GATEWAY=ON)")
    endif()
    foreach(g3_excluded IN ITEMS OPENTRAIL_V1_PRODUCTION OPENTRAIL_USB_UPDATE OPENTRAIL_CONFIRMATION_EVALUATION
            OPENTRAIL_LORA_LINK_TEST OPENTRAIL_CONNECTION_DIAGNOSTICS)
        if(${g3_excluded})
            message(FATAL_ERROR "The ThinkNode G3 build excludes ${g3_excluded}")
        endif()
    endforeach()
    if(NOT OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
        message(FATAL_ERROR "A ThinkNode G3 build is a development build only (release generation 0)")
    endif()
    # Last, so its flash, PSRAM, console and partition settings win.
    if(NOT SDKCONFIG_DEFAULTS)
        set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    endif()
    list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.thinknode-g3.defaults")
endif()
if(OPENTRAIL_BOARD STREQUAL "heltec_v4_3")
    # Outside V1 production the V4.3 build is a development build for board C
    # (release generation 0); no evaluation build.
    if(NOT OPENTRAIL_V1_PRODUCTION AND NOT OPENTRAIL_RELEASE_GENERATION STREQUAL "0")
        message(FATAL_ERROR "A Heltec V4.3 build other than V1 production is a development build only (release generation 0)")
    endif()
    if(OPENTRAIL_CONFIRMATION_EVALUATION)
        message(FATAL_ERROR "The confirmation evaluation is not available on the Heltec V4.3 build")
    endif()
    # The V4.3 radio-off target's bootloader hook, unchanged (as in the V4.3
    # radio check image): bootloader_components/radio_hold_boot_v43_link
    # requires it into this image's bootloader.
    set(OPENTRAIL_V43_BOOT_HOOK
        "${CMAKE_CURRENT_LIST_DIR}/../heltec_v43_radio_off/bootloader_components/radio_hold_boot")
else()
    # V4.2: the bootloader stays as before; the V4.3 link component is left out.
    set(BOOTLOADER_IGNORE_EXTRA_COMPONENT radio_hold_boot_v43_link)
endif()
get_filename_component(OPENTRAIL_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
# D-467: the version of this board and role, from versions.json. An evaluation or
# diagnostic build keeps the name it passes as PROJECT_VER.
if(PROJECT_VER AND OPENTRAIL_V1_PRODUCTION)
    message(FATAL_ERROR "MeshTrail V1 production takes its version from versions.json; build without PROJECT_VER "
        "(-UPROJECT_VER clears one kept in this build folder)")
endif()
if(NOT PROJECT_VER)
    include("${OPENTRAIL_ROOT}/firmware/cmake/part_version.cmake")
    if(OPENTRAIL_GATEWAY)
        set(OPENTRAIL_ROLE gateway)
    elseif(OPENTRAIL_REPEATER)
        set(OPENTRAIL_ROLE repeater)
    else()
        set(OPENTRAIL_ROLE firmware)
    endif()
    opentrail_part_version("${OPENTRAIL_ROOT}" "${OPENTRAIL_ROLE}" "${OPENTRAIL_BOARD}"
        "${OPENTRAIL_RELEASE_GENERATION}" "${OPENTRAIL_EFUSE_REHEARSAL}" PROJECT_VER)
endif()
message(STATUS "MeshTrail version: ${PROJECT_VER}")
list(APPEND EXTRA_COMPONENT_DIRS "${OPENTRAIL_ROOT}/tests/benchmarks/crypto/esp_idf/espressif_libsodium_1_0_22/managed_components/espressif__libsodium")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# I-034: map the Trail checkout path to a fixed name in compiler output, so the same commit
# builds to the same image from any folder. ESP-IDF's reproducible-build mapping covers
# only the IDF and project folders; the shared components sit outside the project folder.
idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=${OPENTRAIL_ROOT}=/opentrail" APPEND)
if(OPENTRAIL_BOARD STREQUAL "heltec_v4_3")
    idf_build_set_property(BOOTLOADER_EXTRA_COMPONENT_DIRS "${OPENTRAIL_V43_BOOT_HOOK}" APPEND)
endif()
    idf_build_get_property(OPENTRAIL_PYTHON PYTHON)
    execute_process(COMMAND "${OPENTRAIL_PYTHON}" "${OPENTRAIL_ROOT}/tools/security_evaluation_inputs.py" RESULT_VARIABLE OPENTRAIL_INPUTS)
    if(NOT OPENTRAIL_INPUTS EQUAL 0)
        message(FATAL_ERROR "Evaluation source admission failed")
    endif()
# F5 R1 review F1: RadioLib's SX126x TX launch and calibration wait on BUSY with no
# timeout. With the radio enabled, build the two affected translation units from the
# same pinned generator as the evaluation targets (bounded by RadioLib's own SPI
# BUSY deadline). Inputs are SHA-256 checked; the managed sources are never edited.
if(OPENTRAIL_RADIO_RUNTIME)
    idf_build_get_property(OPENTRAIL_RADIO_PYTHON PYTHON)
    set(OPENTRAIL_RADIOLIB "${CMAKE_CURRENT_LIST_DIR}/managed_components/jgromes__radiolib")
    set(OPENTRAIL_RADIO_CORE "${OPENTRAIL_RADIOLIB}/src/modules/SX126x/SX126x.cpp")
    set(OPENTRAIL_RADIO_CONFIG "${OPENTRAIL_RADIOLIB}/src/modules/SX126x/SX126x_config.cpp")
    set(OPENTRAIL_RADIO_GENERATOR "${OPENTRAIL_ROOT}/tools/pair_radio_driver_source.py")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${OPENTRAIL_RADIO_GENERATOR}" "${OPENTRAIL_ROOT}/tools/radiolib_busy_source.py")
endif()
# I-536: Windows starts no command over 32,767 characters, and the include folders
# and path mappings of about 140 components came close to that. Ninja now passes
# them in a file. The options, their order and the compiled code stay the same.
if(CMAKE_HOST_WIN32)
    set(CMAKE_NINJA_FORCE_RESPONSE_FILE ON)
endif()
project(opentrail_heltec_v4_bench)
# Stops with a clear message before a command comes close to the limit again.
if(CMAKE_HOST_WIN32 AND CMAKE_GENERATOR STREQUAL "Ninja")
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/command_length.ok"
        COMMAND "${OPENTRAIL_PYTHON}" -B "${OPENTRAIL_ROOT}/tools/check_command_length.py"
            --ninja "${CMAKE_MAKE_PROGRAM}" --build "${CMAKE_BINARY_DIR}" --stamp "${CMAKE_BINARY_DIR}/command_length.ok"
        DEPENDS "${CMAKE_BINARY_DIR}/build.ninja" "${OPENTRAIL_ROOT}/tools/check_command_length.py"
        COMMENT "Checking the length of the compile commands" VERBATIM)
    add_custom_target(opentrail_command_length DEPENDS "${CMAKE_BINARY_DIR}/command_length.ok")
    idf_component_get_property(OPENTRAIL_MAIN_LIB main COMPONENT_LIB)
    add_dependencies(${OPENTRAIL_MAIN_LIB} opentrail_command_length)
endif()
if(OPENTRAIL_RADIO_RUNTIME)
    execute_process(COMMAND "${OPENTRAIL_RADIO_PYTHON}" "${OPENTRAIL_RADIO_GENERATOR}"
        --core-source "${OPENTRAIL_RADIO_CORE}" --config-source "${OPENTRAIL_RADIO_CONFIG}"
        --core-output "${CMAKE_CURRENT_BINARY_DIR}/bounded_SX126x.cpp"
        --config-output "${CMAKE_CURRENT_BINARY_DIR}/bounded_SX126x_config.cpp"
        RESULT_VARIABLE OPENTRAIL_RADIO_GENERATED)
    if(NOT OPENTRAIL_RADIO_GENERATED EQUAL 0)
        message(FATAL_ERROR "Bounded RadioLib generation failed (pinned source mismatch?)")
    endif()
    idf_component_get_property(OPENTRAIL_RADIO_TARGET jgromes__radiolib COMPONENT_LIB)
    get_target_property(OPENTRAIL_RADIO_SOURCES ${OPENTRAIL_RADIO_TARGET} SOURCES)
    set(OPENTRAIL_RADIO_REPLACED 0)
    set(OPENTRAIL_RADIO_NEW_SOURCES "")
    foreach(OPENTRAIL_SOURCE IN LISTS OPENTRAIL_RADIO_SOURCES)
        get_filename_component(OPENTRAIL_SOURCE_REAL "${OPENTRAIL_SOURCE}" REALPATH)
        get_filename_component(OPENTRAIL_CORE_REAL "${OPENTRAIL_RADIO_CORE}" REALPATH)
        get_filename_component(OPENTRAIL_CONFIG_REAL "${OPENTRAIL_RADIO_CONFIG}" REALPATH)
        if(OPENTRAIL_SOURCE_REAL STREQUAL OPENTRAIL_CORE_REAL)
            list(APPEND OPENTRAIL_RADIO_NEW_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/bounded_SX126x.cpp")
            math(EXPR OPENTRAIL_RADIO_REPLACED "${OPENTRAIL_RADIO_REPLACED} + 1")
        elseif(OPENTRAIL_SOURCE_REAL STREQUAL OPENTRAIL_CONFIG_REAL)
            list(APPEND OPENTRAIL_RADIO_NEW_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/bounded_SX126x_config.cpp")
            math(EXPR OPENTRAIL_RADIO_REPLACED "${OPENTRAIL_RADIO_REPLACED} + 1")
        else()
            list(APPEND OPENTRAIL_RADIO_NEW_SOURCES "${OPENTRAIL_SOURCE}")
        endif()
    endforeach()
    if(NOT OPENTRAIL_RADIO_REPLACED EQUAL 2)
        message(FATAL_ERROR "Expected to replace exactly the two pinned RadioLib units, replaced ${OPENTRAIL_RADIO_REPLACED}")
    endif()
    set_property(TARGET ${OPENTRAIL_RADIO_TARGET} PROPERTY SOURCES "${OPENTRAIL_RADIO_NEW_SOURCES}")
    target_include_directories(${OPENTRAIL_RADIO_TARGET} PRIVATE "${OPENTRAIL_RADIOLIB}/src/modules/SX126x")
    target_compile_options(${OPENTRAIL_RADIO_TARGET} PRIVATE "-ffile-prefix-map=${CMAKE_CURRENT_BINARY_DIR}=/opentrail_build")
endif()

# OT0101e host-stack admission: existing sdkconfig overrides defaults on resume.
if(NOT CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE MATCHES "^[0-9]+$" OR
   CONFIG_BT_NIMBLE_HOST_TASK_STACK_SIZE LESS 8192)
    message(FATAL_ERROR "OpenTrail BLE host task requires at least 8192 stack bytes")
endif()
# End OT0101e host-stack admission.
# I-149: every build runs the group commands on the main task; 8192 bytes overflowed on
# group Create (bench 2026-11-30). Keep at least 16384 bytes.
if(NOT CONFIG_ESP_MAIN_TASK_STACK_SIZE MATCHES "^[0-9]+$" OR
   CONFIG_ESP_MAIN_TASK_STACK_SIZE LESS 16384)
    message(FATAL_ERROR "Group commands require at least 16384 main task stack bytes; "
        "build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
endif()
# A11 step 4: never build an image that burns real eFuses for secure boot or
# flash encryption. The rehearsal needs both virtual options; every other build
# must have none of these settings.
if(OPENTRAIL_EFUSE_REHEARSAL)
    if(NOT CONFIG_EFUSE_VIRTUAL OR NOT CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH)
        message(FATAL_ERROR "The eFuse rehearsal needs CONFIG_EFUSE_VIRTUAL and CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH: "
            "without both, the first boot burns real eFuses; build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
    endif()
    if(NOT CONFIG_SECURE_BOOT_V2_ENABLED OR NOT CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME OR
       NOT CONFIG_SECURE_SIGNED_ON_UPDATE OR NOT CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE OR
       CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES OR NOT CONFIG_SECURE_FLASH_ENC_ENABLED OR
       NOT CONFIG_SECURE_FLASH_ENCRYPTION_AES256 OR NOT CONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT)
        message(FATAL_ERROR "The eFuse rehearsal needs secure boot v2 (RSA, unsigned build output), rollback and "
            "AES-256 flash encryption in development mode; build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
    endif()
elseif(CONFIG_SECURE_BOOT OR CONFIG_SECURE_FLASH_ENC_ENABLED OR CONFIG_EFUSE_VIRTUAL)
    message(FATAL_ERROR "Secure boot, flash encryption and virtual eFuses belong to the eFuse rehearsal build only "
        "(OPENTRAIL_EFUSE_REHEARSAL); build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
endif()
# A11 step 3: the update path needs rollback and signed-app checks in its
# image; no other build carries them (they change the bootloader). In the
# rehearsal, hardware secure boot takes the signed-app part (checked above).
if(OPENTRAIL_EFUSE_REHEARSAL)
elseif(OPENTRAIL_USB_UPDATE)
    if(NOT CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE OR NOT CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT OR
       NOT CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME OR NOT CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT OR
       CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES)
        message(FATAL_ERROR "The signed USB update path needs rollback and RSA signed-app checks, unsigned build "
            "output; build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
    endif()
elseif(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE OR CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT)
    message(FATAL_ERROR "Rollback and signed-app checks belong to the USB update build only; "
        "build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
endif()
# A11 step 2: a production image opens `nvs` and `ot_state` with NVS encryption
# (HMAC key in eFuse KEY5, main/production_storage_policy.hpp). Any other image
# must not: on a board without the key, the first boot would burn one.
if(OPENTRAIL_V1_PRODUCTION)
    if(NOT CONFIG_NVS_ENCRYPTION OR NOT CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC OR
       NOT CONFIG_NVS_SEC_HMAC_EFUSE_KEY_ID EQUAL 5)
        message(FATAL_ERROR "MeshTrail V1 production needs NVS encryption with the HMAC key in eFuse KEY5; "
            "build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
    endif()
elseif(CONFIG_NVS_ENCRYPTION)
    message(FATAL_ERROR "Only a MeshTrail V1 production build may enable NVS encryption (it burns an eFuse "
        "key at first boot); build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
endif()
# I-051: board pairing (radio runtime builds) needs the 24576-byte main task stack.
if(OPENTRAIL_RADIO_RUNTIME AND
   (NOT CONFIG_ESP_MAIN_TASK_STACK_SIZE MATCHES "^[0-9]+$" OR
    CONFIG_ESP_MAIN_TASK_STACK_SIZE LESS 24576))
    message(FATAL_ERROR "LoRa link-test pairing requires at least 24576 main task stack bytes; "
        "build with a fresh sdkconfig (-DSDKCONFIG=<build dir>/sdkconfig)")
endif()
