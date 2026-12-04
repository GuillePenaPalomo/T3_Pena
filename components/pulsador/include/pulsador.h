/*
 * pulsador.h — Entrada por interrupción con antirrebote en la tarea.
 *
 * Componente del Taller 1. La rutina de interrupción solo anota el instante
 * del flanco y avisa a una tarea con un semáforo. La tarea resuelve el
 * rebote con un tiempo de guarda y la confirmación del nivel, y cuenta las
 * pulsaciones válidas.
 *
 * Cambios para el Taller 2: la tarea llama a una función de la aplicación
 * en cada pulsación válida, y la prioridad, el núcleo y la pila de la tarea
 * los da la aplicación.
 *
 * Cambios para el Taller 3 (P3): la rutina avisa a la tarea con un semáforo
 * binario en lugar de una cola, y la tarea mide la latencia de respuesta.
 * (P4): la rutina envía cada flanco a la guardiana, que es quien lo escribe;
 * el pulsador ya no traza los flancos.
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

/* Latencia de respuesta (P3): desde que la rutina anota el flanco hasta que
 * la tarea vuelve de tomar el semáforo, en microsegundos. No cuenta los
 * avisos que llegan mientras la tarea atiende el anterior. */
typedef struct {
    uint32_t muestras;
    uint32_t minima_us;
    uint32_t media_us;
    uint32_t maxima_us;
} pulsador_latencia_t;

/* Copia la estadística desde la última puesta a cero. */
void pulsador_latencia(pulsador_latencia_t *latencia);

/* Pone la estadística a cero. La llama la consola. */
void pulsador_latencia_a_cero(void);

/* Flancos que ha visto la rutina desde el arranque o desde la última puesta
 * a cero, rebotes incluidos. */
uint32_t pulsador_flancos(void);

/* Pone a cero la cuenta de flancos. Como pulsador_reiniciar_contador(), solo
 * la llama una tarea, la consola. */
void pulsador_flancos_a_cero(void);

