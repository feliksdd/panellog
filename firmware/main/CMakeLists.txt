idf_component_register(SRCS "main.c" "measure.c" "persist.c" "service.c"
    INCLUDE_DIRS "."
    REQUIRES panel_core poa_soft_i2c esp_adc esp_driver_gpio esp_driver_i2c esp_driver_uart esp_timer esp_system nvs_flash json)
