idf_component_register(SRCS "main.c" "comandos.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES consola pulsador sensor_bme280 carga muestreo
                                     salida_modulada temporizadores esp_timer
                                     registro aviso inversion guardiana)
