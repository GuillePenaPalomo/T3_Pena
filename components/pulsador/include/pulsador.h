/*
 * pulsador.h — Entrada por interrupción con antirrebote en la tarea.
 *
 * Componente del Taller 1. La rutina de interrupción solo anota el instante
 * del flanco y lo entrega a una tarea por una cola. La tarea resuelve el
 * rebote con un tiempo de guarda y la confirmación del nivel, y cuenta las
 * pulsaciones válidas.
 *
 * Cambios para el Taller 2: la tarea llama a una función de la aplicación
 * en cada pulsación válida, y la prioridad, el núcleo y la pila de la tarea
 * los da la aplicación.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"

/* Función que la tarea del pulsador llama en cada pulsación válida. Se
 * ejecuta en esa tarea, después del antirrebote: tiene que ser corta y no
 * debe bloquearse, o retrasaría la atención de los flancos siguientes. */
typedef void (*pulsador_funcion_t)(void *arg);

typedef struct {
    gpio_num_t pin;            /* Pulsador entre el pin y masa, pull-up externa  */
    uint32_t guarda_ms;        /* Tiempo de guarda tras un flanco aceptado        */
    uint32_t confirmacion_ms;  /* Cuánto después del flanco se confirma el nivel  */
    bool trazar_flancos;       /* Traza cada flanco y lo que se decide de él      */
    pulsador_funcion_t al_pulsar;  /* NULL: solo cuenta                          */
    void *arg;                 /* Argumento de al_pulsar                          */
    UBaseType_t prioridad;
    BaseType_t nucleo;         /* tskNO_AFFINITY: sin afinidad                    */
    uint32_t pila;             /* Bytes                                           */
} pulsador_config_t;

esp_err_t pulsador_iniciar(const pulsador_config_t *cfg);

/* Pulsaciones válidas desde el arranque o desde la última puesta a cero. */
uint32_t pulsador_contador(void);

/* Pone a cero la cuenta que da pulsador_contador(). Solo debe llamarla una
 * tarea (aquí, la consola): si la llamaran dos, la base de la cuenta tendría
 * dos escritores. */
void pulsador_reiniciar_contador(void);
