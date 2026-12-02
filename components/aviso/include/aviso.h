/*
 * aviso.h — Tarea de aviso por umbral de temperatura (P1).
 *
 * Es el segundo lector del registro, junto con la consola. Cada periodo lee
 * la última medida con registro_leer() y, si es nueva y la temperatura ha
 * cruzado el umbral, lo escribe: «sube de» o «baja de». Escribe después de
 * leer, nunca con el mutex tomado.
 */
#pragma once

#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "esp_err.h"

typedef struct {
    uint32_t    periodo_ms;
    int32_t     umbral_decimas_c;   /* En décimas de °C: 250 = 25,0 °C. Con signo:
                                     * el BME280 mide desde -40 °C            */
    UBaseType_t prioridad;
    BaseType_t  nucleo;             /* tskNO_AFFINITY: sin afinidad          */
    uint32_t    pila;               /* Bytes                                 */
} aviso_config_t;

esp_err_t aviso_iniciar(const aviso_config_t *config);
