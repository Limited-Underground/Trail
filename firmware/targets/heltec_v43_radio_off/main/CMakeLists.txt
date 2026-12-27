# Heltec V4.3 radio-off build-only application.
# Target sources: app_main.cpp only. Shared sources: the same 42
# firmware/components files, in the same order, as the Heltec V4 default build
# (heltec_v4_bench/main/CMakeLists.txt); heltec_v43_radio_off_target_tests.py
# keeps the two lists equal. No radio driver, no RadioLib, no Bluetooth.
set(OPENTRAIL_COMPONENT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../components")
idf_component_register(
    SRCS
        "app_main.cpp"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/src/server_direct_areas.cpp"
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
        "../board"
        "${OPENTRAIL_COMPONENT_ROOT}/companion/include"
        "${OPENTRAIL_COMPONENT_ROOT}/delivery/include"
        "${OPENTRAIL_COMPONENT_ROOT}/device_parameters/include"
        "${OPENTRAIL_COMPONENT_ROOT}/identity/include"
        "${OPENTRAIL_COMPONENT_ROOT}/persistence/include"
        "${OPENTRAIL_COMPONENT_ROOT}/protocol/include"
        "${OPENTRAIL_COMPONENT_ROOT}/radio/include"
        "${OPENTRAIL_COMPONENT_ROOT}/security/include"
        "${OPENTRAIL_COMPONENT_ROOT}/security_evaluation/include"
        "${OPENTRAIL_COMPONENT_ROOT}/time/include"
        "${OPENTRAIL_COMPONENT_ROOT}/ui/include"
    PRIV_REQUIRES
        esp_app_format
        esp_driver_gpio
        esp_driver_i2c
        esp_lcd
        esp_psram
        esp_rom
        esp_system
        esp_timer
        soc
        spi_flash
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
