/*
 * temporizadores.h — Alarma de esp_timer frente a temporizador software (P4).
 *
 * Una alarma periódica de esp_timer y un temporizador software de FreeRTOS,
 * con el mismo periodo. Cada función de respuesta toma el instante con
 * esp_timer_get_time() y lo manda, con su origen, a una tarea de medida por
 * una cola, sin esperar. La tarea de medida calcula el periodo y el jitter
 * de cada uno, con la misma medida que P2, y guarda el último resumen de
 * cada uno con cada modo de la carga.
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef struct {
    uint32_t    periodo_ms;
    uint32_t    intervalos;           /* Intervalos por resumen              */
    BaseType_t  nucleo_medida;
    UBaseType_t prioridad_medida;
    uint32_t    pila_medida;
} temporizadores_config_t;

esp_err_t temporizadores_iniciar(const temporizadores_config_t *cfg);

/* Cambia el periodo de los dos: el de la alarma con esp_timer_restart() y el
 * del temporizador software con xTimerChangePeriod(). Las medidas vuelven a
 * empezar. Lo usa la consola. */
esp_err_t temporizadores_fijar_periodo(uint32_t periodo_ms);

uint32_t temporizadores_periodo_ms(void);

/* Escribe el último resumen de cada uno con cada modo de la carga, y las
 * muestras perdidas porque la cola estaba llena. */
void temporizadores_escribir_resumenes(void);

/* Límites del periodo, en milisegundos. */
#define TEMPORIZADORES_PERIODO_MIN_MS  1
#define TEMPORIZADORES_PERIODO_MAX_MS  1000
