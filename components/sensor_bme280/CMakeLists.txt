idf_component_register(SRCS "sensor_bme280.c" "bme280_compensacion.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_gpio
                       PRIV_REQUIRES esp_driver_i2c esp_timer)
