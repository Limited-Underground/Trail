# Pulls the radio-off target's bootloader hook (component radio_hold_boot,
# found through BOOTLOADER_EXTRA_COMPONENT_DIRS in ../../CMakeLists.txt) into
# this image's bootloader, unchanged. The bootloader build only adds a
# project's own bootloader_components; a component from an extra directory is
# built only when one of them requires it (ESP-IDF example
# custom_bootloader/bootloader_extra_dir).
idf_component_register(REQUIRES radio_hold_boot)
