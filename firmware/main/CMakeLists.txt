idf_component_register(SRCS "main.c" "measure.c" "persist.c" "service.c" "zigbee.c"
    INCLUDE_DIRS "."
    REQUIRES panel_core poa_soft_i2c esp_adc esp_driver_gpio esp_driver_i2c esp_driver_uart esp_timer esp_system nvs_flash json app_update)

# Keep Basic SW build, UART version and OTA numeric version in sync.
string(REPLACE "." ";" pl_parts "${PROJECT_VER}")
list(GET pl_parts 0 pl_major)
list(GET pl_parts 1 pl_minor)
list(GET pl_parts 2 pl_patch)
math(EXPR pl_file_version "(${pl_major} << 24) | (${pl_minor} << 16) | (${pl_patch} << 8)")
target_compile_definitions(${COMPONENT_LIB} PRIVATE PL_VERSION="${PROJECT_VER}" PL_FILE_VERSION=${pl_file_version})
