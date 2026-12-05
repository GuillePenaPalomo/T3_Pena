/*
 * carga.h — Dos tareas de cálculo en un mismo núcleo (P1).
 *
 * Las tareas «carga_a» y «carga_b» repiten un ciclo: una ráfaga de cálculo
 * de duración fija y un bloqueo hasta el ciclo siguiente. Cada una cuenta el trabajo que hace, en
 * milisegundos de procesador, y una tarea de informe escribe cada segundo
 * cuánto ha avanzado cada una. La misma carga sirve para medir en P2 y en P4
 * cómo afecta a lo que comparte su núcleo, y su unidad de trabajo,
 * carga_trabajar_ms(), es el trabajo de las tareas de la prueba de inversión
 * del Taller 3.
 *
 * Cuatro modos, que se cambian en ejecución:
 *   parada     las dos bloqueadas: sin carga;
 *   turnos     las dos con la misma prioridad, ráfaga y espera;
 *   inanicion  carga_b sube de prioridad y deja de bloquearse;
 *   corregida  carga_b sigue con más prioridad, pero vuelve a bloquearse.
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

typedef enum {
    CARGA_PARADA,
    CARGA_TURNOS,
    CARGA_INANICION,
    CARGA_CORREGIDA,
    CARGA_N_MODOS
} carga_modo_t;

typedef struct {
    BaseType_t  nucleo;               /* El mismo para las dos tareas          */
    UBaseType_t prioridad;            /* De las dos en turnos                  */
    UBaseType_t prioridad_inanicion;  /* De carga_b en inanición y corregida   */
    uint32_t    pila;                 /* Bytes                                 */
    uint32_t    rafaga_ms;            /* Cálculo de cada ráfaga, en tiempo de reloj */
    uint32_t    espera_ms;            /* Resto del ciclo, bloqueadas           */
    BaseType_t  nucleo_informe;
    UBaseType_t prioridad_informe;
    uint32_t    pila_informe;
} carga_config_t;

/* Crea las dos tareas en modo parada y la del informe. */
esp_err_t carga_iniciar(const carga_config_t *cfg);

/* Cambia de modo. Lo usa la consola. */
void carga_fijar_modo(carga_modo_t modo);

carga_modo_t carga_modo(void);
const char *carga_nombre_modo(carga_modo_t modo);

/* Milisegundos de cálculo acumulados por cada tarea desde el arranque:
 * 0 es carga_a y 1 es carga_b. */
uint32_t carga_trabajo_ms(int tarea);

/* Trabaja «ms» milisegundos de procesador propio, en espera activa, sin
 * bloquearse. El tiempo en que se ejecutan otras tareas no cuenta: en tiempo
 * de reloj dura eso más lo que la interrumpan. No toca las cuentas de la
 * carga. */
void carga_trabajar_ms(uint32_t ms);
