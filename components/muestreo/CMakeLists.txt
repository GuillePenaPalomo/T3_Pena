idf_component_register(SRCS "muestreo.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos
                       PRIV_REQUIRES medida carga sensor_bme280 esp_timer registro guardiana)
