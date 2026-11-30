idf_component_register(SRCS "temporizadores.c"
                       INCLUDE_DIRS "include"
                       REQUIRES freertos
                       PRIV_REQUIRES medida carga esp_timer)
