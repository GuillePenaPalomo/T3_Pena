/*
 * salida_modulada.h — Brillo del LED con LEDC (P3).
 *
 * Sustituye a la salida digital del Taller 1: el pin del LED pasa a LEDC.
 * Una sola tarea, «salida», maneja LEDC. Los demás le piden los cambios por
 * una cola: el pulsador, pasar al modo siguiente; la consola, un ciclo de
 * trabajo concreto; y la interrupción de LEDC, que ha terminado una
 * transición.
 *
 * Modos, en el orden en que los recorre el pulsador: apagado, 10 %, 50 %,
 * 100 % y transición, en la que el brillo sube y baja solo, por hardware.
 * Un ciclo de trabajo fijado desde la consola deja el LED en modo manual;
 * la pulsación siguiente vuelve a apagado.
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"

typedef struct {
    gpio_num_t  pin;
    uint32_t    frecuencia_hz;
    uint32_t    resolucion_bits;
    uint32_t    transicion_ms;   /* Duración de cada subida o bajada        */
    BaseType_t  nucleo;
    UBaseType_t prioridad;
    uint32_t    pila;
} salida_modulada_config_t;

/* Configura el temporizador y el canal de LEDC, instala el servicio de
 * transiciones y arranca la tarea. Si la frecuencia y la resolución no
 * caben en el reloj del temporizador, devuelve el error de
 * ledc_timer_config() y no arranca. Si no arranca, las demás funciones lo
 * dicen: las peticiones devuelven ESP_ERR_INVALID_STATE. */
esp_err_t salida_modulada_iniciar(const salida_modulada_config_t *cfg);

/* Pide pasar al modo siguiente. No se bloquea: se puede llamar desde
 * cualquier tarea. Devuelve ESP_ERR_TIMEOUT si la cola está llena y
 * ESP_ERR_INVALID_STATE si el módulo no ha arrancado. */
esp_err_t salida_modulada_siguiente(void);

/* Pide un ciclo de trabajo fijo, en porcentaje de 0 a 100. No se bloquea. */
esp_err_t salida_modulada_fijar_porcentaje(uint32_t porcentaje);

/* Escribe el modo, la frecuencia, la resolución y el ciclo de trabajo. */
void salida_modulada_escribir_estado(void);
