set(OPENTRAIL_COMPONENT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../components")
set(OPENTRAIL_CONFIRMATION_SOURCES)
set(OPENTRAIL_CONFIRMATION_INCLUDES)
set(OPENTRAIL_CONFIRMATION_REQUIRES)
if(OPENTRAIL_CONFIRMATION_EVALUATION)
    set(OPENTRAIL_CONFIRMATION_ADAPTER "${CMAKE_CURRENT_LIST_DIR}/../../heltec_v4_security_eval/main/noise_adapter")
    list(APPEND OPENTRAIL_CONFIRMATION_SOURCES
        "confirmation_evaluation_backend.cpp"
        "confirmation_nonowning_entropy.cpp"
        "${OPENTRAIL_CONFIRMATION_ADAPTER}/noise_xk_libsodium.c"
        "${OPENTRAIL_COMPONENT_ROOT}/security/src/serialized_secure_random.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/security/src/aead_nonce.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/persistent_storage_kv.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/outbound_counter_lease_store.cpp")
    list(APPEND OPENTRAIL_CONFIRMATION_INCLUDES
        "${OPENTRAIL_CONFIRMATION_ADAPTER}"
        "${OPENTRAIL_COMPONENT_ROOT}/security_evaluation/include"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/include")
    list(APPEND OPENTRAIL_CONFIRMATION_REQUIRES espressif__libsodium)
endif()

# MeshTrail Repeater: another program, with its own short list of sources.
if(OPENTRAIL_REPEATER)
    include("${CMAKE_CURRENT_LIST_DIR}/repeater.cmake")
    return()
endif()

set(OPENTRAIL_LORA_SOURCES)
set(OPENTRAIL_LORA_INCLUDES)
set(OPENTRAIL_LORA_REQUIRES)
# A11 step 3: the signed USB update path (V1 production, or a bench build with
# OPENTRAIL_USB_UPDATE).
set(OPENTRAIL_UPDATE_SOURCES)
set(OPENTRAIL_UPDATE_INCLUDES)
set(OPENTRAIL_UPDATE_REQUIRES)
if(OPENTRAIL_USB_UPDATE)
    list(APPEND OPENTRAIL_UPDATE_SOURCES "usb_update_runtime.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/update/src/usb_update.cpp")
    list(APPEND OPENTRAIL_UPDATE_INCLUDES "${OPENTRAIL_COMPONENT_ROOT}/update/include")
    list(APPEND OPENTRAIL_UPDATE_REQUIRES app_update esp_driver_usb_serial_jtag)
endif()
# A11 step 4: with virtual eFuses the chip's HMAC unit cannot see the NVS key,
# so the rehearsal computes the same HMAC in software (never in another build).
if(OPENTRAIL_EFUSE_REHEARSAL)
    list(APPEND OPENTRAIL_UPDATE_SOURCES "efuse_rehearsal_hmac.cpp")
endif()
# A11 step 1: the radio runtime is built in Link Test and V1 production builds.
if(OPENTRAIL_RADIO_RUNTIME)
    set(OPENTRAIL_RADIOLIB_HAL "${CMAKE_CURRENT_LIST_DIR}/../../heltec_v4_radio_diag/main")
    # V1 F5 R2a: board pairing (session, storage, runtime) needs the same
    # supporting sources as the confirmation evaluation (never both; see below).
    set(OPENTRAIL_PAIRING_NOISE_ADAPTER "${CMAKE_CURRENT_LIST_DIR}/../../heltec_v4_security_eval/main/noise_adapter")
    # I-347: the product HAL (radio_hal/) owns the SPI bus and uses the shared
    # Esp32RadioLibHal, unchanged, for pins and timing.
    list(APPEND OPENTRAIL_LORA_SOURCES "heltec_v4_lora.cpp" "${OPENTRAIL_RADIOLIB_HAL}/esp32_radiolib_hal.cpp"
        "radio_hal/heltec_v4_radio_hal.cpp"
        "board_pairing_runtime.cpp" "board_messaging_runtime.cpp" "board_group_join_runtime.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_qr_receipts.cpp"
        # F8 member messages over the QR-joined pairs (Link Test only, D-170 b).
        "board_group_messages_runtime.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_pair_channel.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_member_messenger.cpp"
        # I-159 introduced pairs between members (same build profile).
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_introduced_pairs.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_pair_records.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_qr_pair_lanes.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_frame.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_inbox.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_receive_state.cpp"
        # D-377 (I-465): received group texts kept until the phone collects them.
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_kept_inbox.cpp"
        # D-377 part 2: sent group texts kept until every recipient confirmed them.
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_kept_outbox.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/group_message_numbers.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/protocol/src/packet_v1.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/protocol/src/quick_status_codec.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/direct_conversation_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/direct_text_session.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_direct_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/phone_approval_authority.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_tokens.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_requests.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/discovery_board.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/direct_conversation_radio.cpp"
        # MeshTrail Repeater: the relay form of chat frames (OPENTRAIL_RELAY turns it on).
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/relay_envelope.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/relay_route.cpp"
        "board_direct_runtime.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/delivery_controller.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/location/src/v1_location_frame.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/location/src/v1_location_sharing.cpp"
        # D-286 to D-288: sharing kept by the board (choices in NVS).
        "${OPENTRAIL_COMPONENT_ROOT}/location/src/v1_location_stays_on.cpp"
        "companion_location_sharing_storage.cpp"
        "direct_ended_storage.cpp"
        "direct_trust_storage.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_location_owner.cpp"
        "${OPENTRAIL_PAIRING_NOISE_ADAPTER}/noise_xk_libsodium.c"
        "${OPENTRAIL_COMPONENT_ROOT}/security/src/serialized_secure_random.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/security/src/aead_nonce.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/persistent_storage_kv.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/outbound_counter_lease_store.cpp")
    list(APPEND OPENTRAIL_LORA_INCLUDES "${OPENTRAIL_RADIOLIB_HAL}" "${CMAKE_CURRENT_LIST_DIR}/radio_hal"
        "${OPENTRAIL_PAIRING_NOISE_ADAPTER}"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/include"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/include"
        "${OPENTRAIL_COMPONENT_ROOT}/location/include")
    list(APPEND OPENTRAIL_LORA_REQUIRES jgromes__radiolib esp_driver_spi)
endif()
# Groups nearby with request to join: only with its switch.
if(OPENTRAIL_RADIO_RUNTIME AND OPENTRAIL_GROUPS_NEARBY)
    list(APPEND OPENTRAIL_LORA_SOURCES "board_group_nearby_runtime.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby_crypto.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby_board.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/group_nearby_removed.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_group_nearby_configuration.cpp")
endif()
# Direct messages with a group's server: only with their own switch.
if(OPENTRAIL_RADIO_RUNTIME AND OPENTRAIL_SERVER_DIRECT)
    list(APPEND OPENTRAIL_LORA_SOURCES
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_wire.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_store.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/server_direct.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/server_direct_phone.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_server_direct_configuration.cpp")
endif()
# F12 B12 power-cut hold: a Link Test bench image only (the top-level CMakeLists
# refuses it without Link Test and in a V1 production build).
if(OPENTRAIL_LORA_LINK_TEST AND OPENTRAIL_F12_CUT_TEST)
    list(APPEND OPENTRAIL_LORA_SOURCES "f12_cut_hold.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/f12_cut_point.cpp")
endif()
if(OPENTRAIL_LORA_LINK_TEST AND OPENTRAIL_CONFIRMATION_EVALUATION)
    message(FATAL_ERROR "OPENTRAIL_LORA_LINK_TEST and OPENTRAIL_CONFIRMATION_EVALUATION are exclusive")
endif()
# Gateway build (D-374, D-385): Wi-Fi and the dev-0 link to Trail-Server.
set(OPENTRAIL_GATEWAY_SOURCES)
set(OPENTRAIL_GATEWAY_INCLUDES)
set(OPENTRAIL_GATEWAY_REQUIRES)
if(OPENTRAIL_GATEWAY)
    include("${CMAKE_CURRENT_LIST_DIR}/gateway_settings.cmake")
    opentrail_gateway_settings_header("${OPENTRAIL_GATEWAY_SETTINGS}" "${OPENTRAIL_COMPONENT_ROOT}/../.."
        "${CMAKE_CURRENT_BINARY_DIR}/gateway_generated/gateway_settings.h" "${OPENTRAIL_BOARD}")
    list(APPEND OPENTRAIL_GATEWAY_SOURCES "gateway_link_runtime.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_link_dev0.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_commands.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_group_port.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_tls.cpp")
    if(OPENTRAIL_GROUPS_NEARBY)
        list(APPEND OPENTRAIL_GATEWAY_SOURCES "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_join_port.cpp")
    endif()
    list(APPEND OPENTRAIL_GATEWAY_INCLUDES "${OPENTRAIL_COMPONENT_ROOT}/gateway/include"
        "${CMAKE_CURRENT_BINARY_DIR}/gateway_generated")
    list(APPEND OPENTRAIL_GATEWAY_REQUIRES esp_wifi esp_netif esp_event lwip)
endif()
if(OPENTRAIL_GATEWAY AND OPENTRAIL_SERVER_DIRECT)
    list(APPEND OPENTRAIL_GATEWAY_SOURCES "${OPENTRAIL_COMPONENT_ROOT}/gateway/src/gateway_direct.cpp")
endif()
# D-396: the G3 board check reads the PSRAM size; the app's statics go to PSRAM.
# OT-0665: its region comes from the settings file.
# OT-0693: a serial line restarts it into download mode.
set(OPENTRAIL_BOARD_LDFRAGMENTS)
if(OPENTRAIL_BOARD STREQUAL "thinknode_g3")
    list(APPEND OPENTRAIL_GATEWAY_REQUIRES esp_psram)
    list(APPEND OPENTRAIL_GATEWAY_SOURCES "first_region.cpp" "serial_download_mode.cpp")
    list(APPEND OPENTRAIL_BOARD_LDFRAGMENTS "thinknode_g3_extram.lf")
endif()

idf_component_register(
    SRCS
        ${OPENTRAIL_CONFIRMATION_SOURCES}
        ${OPENTRAIL_LORA_SOURCES}
        ${OPENTRAIL_UPDATE_SOURCES}
        ${OPENTRAIL_GATEWAY_SOURCES}
        "app_main.cpp"
        "companion_connection_diagnostics.cpp"
        "companion_boot_self_check.cpp"
        "companion_nimble_gatt.cpp"
        "companion_nimble_runtime.cpp"
        "companion_v1_heltec_adapters.cpp"
        "companion_authorization_storage.cpp"
        "companion_group_runtime.cpp"
        "heltec_group_roster_identity.cpp"
        "pairing_nvs_storage.cpp"
        # OT-0712: in every build, with the radio or without.
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_areas.cpp"
        "companion_name_storage.cpp"
        "companion_region_storage.cpp"
        "companion_public_profile_storage.cpp"
        "companion_authorization_nvs_backend.cpp"
        "companion_authorization_nvs_context.cpp"
        "companion_protected_root_key_roster_adapter.cpp"
        "companion_protected_root_configuration_security_adapter.cpp"
        "heltec_startup_display.cpp"
        "heltec_board_check.cpp"
        "heltec_v4_battery.cpp"
        "heltec_v4_factory_reset_input.cpp"
        "heltec_enrollment_input_arbiter.cpp"
        "heltec_v4_factory_reset_storage.cpp"
        "enrollment_identity_nvs_storage.cpp"
        "heltec_enrollment_identity_owner.cpp"
        "first_enrollment_identity.cpp"
        "heltec_v4_gnss.cpp"
        "heltec_v4_oled.cpp"
        "heltec_oled_presentation.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/oled_presentation.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/time/src/oled_clock.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/time/src/oled_time_admission.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_configuration_codec.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_direct_configuration.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/device_parameters/src/device_parameters_codec.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/device_parameters/src/device_parameters_collector.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_confirmation_codec.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_configuration_dispatcher.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_group_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/durable_group_roster.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/group_roster.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/group_pair.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/src/group_qr_invite.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_pair_index.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_join_claims.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/group_qr_pair_keys.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/src/configuration_store.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_device_name_codec.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_device_name_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_region_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_public_profile_codec.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_public_profile_owner.cpp"
        "heltec_v4_secure_random.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_protocol.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_semantics.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_request_coordinator.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_gatt_session.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_authorization_wire.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_gatt_authorization.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/src/compact_status_footer.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_gatt_authorization_adapter.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_authorization.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_authorization_persistence.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_authorization_protected_kv_media.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_ble_runtime_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_v1_bond_owner.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_factory_reset_gesture.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_factory_reset_authority.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_pairing_window.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/device_factory_reset_executor.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/src/companion_public_link_info.cpp"
    INCLUDE_DIRS
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/include"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/include"
        # The storage inventory sizes the F8 message records in every build.
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/include"
        "${OPENTRAIL_COMPONENT_ROOT}/security_evaluation/include"
        ${OPENTRAIL_CONFIRMATION_INCLUDES}
        ${OPENTRAIL_LORA_INCLUDES}
        ${OPENTRAIL_UPDATE_INCLUDES}
        ${OPENTRAIL_GATEWAY_INCLUDES}
        "${OPENTRAIL_COMPONENT_ROOT}/ui/include"
        "${OPENTRAIL_COMPONENT_ROOT}/time/include"
        "."
        "${OPENTRAIL_COMPONENT_ROOT}/companion/include"
        "${OPENTRAIL_COMPONENT_ROOT}/device_parameters/include"
        "${OPENTRAIL_COMPONENT_ROOT}/security/include"
        "${OPENTRAIL_COMPONENT_ROOT}/protocol/include"
        "${OPENTRAIL_COMPONENT_ROOT}/radio/include"
    REQUIRES
        bt
        bootloader_support
        efuse
        esp_adc
        esp_app_format
        esp_partition
        esp_security
        esp_system
        esp_timer
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_uart
        esp_lcd
        mbedtls
        nvs_flash
        spi_flash
    PRIV_REQUIRES espressif__libsodium ${OPENTRAIL_CONFIRMATION_REQUIRES} ${OPENTRAIL_LORA_REQUIRES}
        ${OPENTRAIL_UPDATE_REQUIRES} ${OPENTRAIL_GATEWAY_REQUIRES}
    LDFRAGMENTS ${OPENTRAIL_BOARD_LDFRAGMENTS}
)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    OPENTRAIL_CONFIRMATION_EVALUATION=$<BOOL:${OPENTRAIL_CONFIRMATION_EVALUATION}>
    OPENTRAIL_CONNECTION_DIAGNOSTICS=$<BOOL:${OPENTRAIL_CONNECTION_DIAGNOSTICS}>
    OPENTRAIL_LORA_LINK_TEST=$<BOOL:${OPENTRAIL_LORA_LINK_TEST}>
    OPENTRAIL_LINK_TEST_QUIET=$<BOOL:${OPENTRAIL_LINK_TEST_QUIET}>
    OPENTRAIL_RADIO_RUNTIME=$<BOOL:${OPENTRAIL_RADIO_RUNTIME}>
    OPENTRAIL_V1_PRODUCTION=$<BOOL:${OPENTRAIL_V1_PRODUCTION}>
    OPENTRAIL_USB_UPDATE=$<BOOL:${OPENTRAIL_USB_UPDATE}>
    OPENTRAIL_GATEWAY=$<BOOL:${OPENTRAIL_GATEWAY}>
    OPENTRAIL_GROUPS_NEARBY=$<BOOL:${OPENTRAIL_GROUPS_NEARBY}>
    OPENTRAIL_RELAY=$<BOOL:${OPENTRAIL_RELAY}>
    OPENTRAIL_BENCH_RELAY_ONLY=$<BOOL:${OPENTRAIL_BENCH_RELAY_ONLY}>
    OPENTRAIL_SERVER_DIRECT=$<BOOL:${OPENTRAIL_SERVER_DIRECT}>
    OPENTRAIL_SERVER_DIRECT_BENCH_LINK=$<BOOL:${OPENTRAIL_SERVER_DIRECT_BENCH_LINK}>
    OPENTRAIL_LORA_F7_TEXT_TEST=$<BOOL:${OPENTRAIL_LORA_F7_TEXT_TEST}>
    OPENTRAIL_LORA_F7_PHONE_TEST=$<BOOL:${OPENTRAIL_LORA_F7_PHONE_TEST}>
    OPENTRAIL_LORA_F6_PHONE_TEST=$<BOOL:${OPENTRAIL_LORA_F6_PHONE_TEST}>
    OPENTRAIL_F12_CUT_TEST=$<AND:$<BOOL:${OPENTRAIL_LORA_LINK_TEST}>,$<BOOL:${OPENTRAIL_F12_CUT_TEST}>>
    OPENTRAIL_F12_CUT_INTRODUCED_ONLY=$<BOOL:${OPENTRAIL_F12_CUT_INTRODUCED_ONLY}>
    OPENTRAIL_F12_CUT_HOLD_MS=${OPENTRAIL_F12_CUT_HOLD_MS}U
    OPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY=$<BOOL:${OPENTRAIL_DIAGNOSTIC_SENSOR_DISPLAY}>
    OPENTRAIL_RELEASE_GENERATION=${OPENTRAIL_RELEASE_GENERATION}UL
    # D-371: the board layer (heltec_board_selection.hpp, board_kind.hpp).
    OPENTRAIL_BOARD_HELTEC_V43=$<BOOL:$<STREQUAL:${OPENTRAIL_BOARD},heltec_v4_3>>
    # D-396: the ThinkNode G3.
    OPENTRAIL_BOARD_THINKNODE_G3=$<BOOL:$<STREQUAL:${OPENTRAIL_BOARD},thinknode_g3>>)
if(OPENTRAIL_CONNECTION_DIAGNOSTICS)
    if(OPENTRAIL_CONFIRMATION_EVALUATION)
        message(FATAL_ERROR "Connection comparison uses the ordinary 4096-byte BLE profile")
    endif()
    target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
    target_compile_options(${COMPONENT_LIB} PRIVATE -fstack-usage)
endif()
if(OPENTRAIL_CONFIRMATION_EVALUATION)
    # IDF's early requirements pass does not inherit this custom cache option.
    # Resolve the admitted target here so its exported headers/link dependencies
    # are applied in the actual opt-in build and an absent component is fatal.
    target_link_libraries(${COMPONENT_LIB} PRIVATE idf::espressif__libsodium)
    target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
    target_compile_options(${COMPONENT_LIB} PRIVATE -fstack-usage)
endif()

target_link_libraries(${COMPONENT_LIB} PRIVATE idf::espressif__libsodium)
if(OPENTRAIL_RADIO_RUNTIME)
    # Custom options are absent from IDF's early requirements pass.
    # Bind the selected radio targets in the actual component build.
    target_link_libraries(${COMPONENT_LIB} PRIVATE idf::jgromes__radiolib idf::esp_driver_spi)
endif()
if(OPENTRAIL_BOARD STREQUAL "thinknode_g3")
    # As for the radio: custom options are absent from IDF's early pass.
    target_link_libraries(${COMPONENT_LIB} PRIVATE idf::esp_psram)
endif()
if(OPENTRAIL_USB_UPDATE)
    # As for the radio: custom options are absent from IDF's early pass.
    target_link_libraries(${COMPONENT_LIB} PRIVATE idf::app_update idf::esp_driver_usb_serial_jtag)
    # The generation descriptor sits in .rodata_custom_desc, which the linker
    # script does not KEEP: name it so it is never collected.
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lu_generation_descriptor")
endif()
if(OPENTRAIL_EFUSE_REHEARSAL)
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_hmac_calculate" "-u __wrap_esp_hmac_calculate")
endif()
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
