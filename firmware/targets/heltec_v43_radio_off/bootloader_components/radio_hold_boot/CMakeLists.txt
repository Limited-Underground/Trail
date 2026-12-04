idf_component_register(SRCS "radio_hold_boot.c"
                       INCLUDE_DIRS "../../board"
                       PRIV_REQUIRES esp_rom soc)
# The bootloader hooks are weak symbols; force this library into the link.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u bootloader_hooks_include")
