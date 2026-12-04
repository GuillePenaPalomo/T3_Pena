/*
 * muestreo.h — Tarea periódica que lee el sensor y mide su periodo (P2).
 *
 * La tarea espera con xTaskDelayUntil(), toma el instante de cada
 * activación con esp_timer_get_time() nada más volver de la espera, y
 * después lee el sensor. Cada cierto número de intervalos deja un resumen:
 * intervalo medio, mínimo, máximo, jitter y activaciones tardías. Guarda el
 * último resumen de cada modo de la carga, para comparar sin carga y con
 * ella.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef struct {
    uint32_t    periodo_ms;
    uint32_t    intervalos;   /* Intervalos por resumen                   */
    bool        con_sensor;   /* false: mide el periodo sin leer nada      */
    BaseType_t  nucleo;
    UBaseType_t prioridad;
    uint32_t    pila;
} muestreo_config_t;

esp_err_t muestreo_iniciar(const muestreo_config_t *config);

/* Escribe el último resumen de cada modo de la carga. Lo usa la consola. */
void muestreo_escribir_resumenes(void);

uint32_t muestreo_periodo_ms(void);
