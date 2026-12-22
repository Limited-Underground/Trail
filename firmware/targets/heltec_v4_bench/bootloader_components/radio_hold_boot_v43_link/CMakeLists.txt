# Heltec V4.3 build only (D-371): pulls the V4.3 radio-off target's bootloader
# hook (component radio_hold_boot, found through BOOTLOADER_EXTRA_COMPONENT_DIRS
# in ../../CMakeLists.txt) into this image's bootloader, unchanged, as the V4.3
# radio check image does. A V4.2 build leaves this component out
# (BOOTLOADER_IGNORE_EXTRA_COMPONENT), so its bootloader is unchanged.
idf_component_register(REQUIRES radio_hold_boot)
