idf_component_register(SRCS "salida_modulada.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_gpio freertos
                       PRIV_REQUIRES esp_driver_ledc)
