/*
 * registro.h — La última medida del sensor, compartida entre tareas.
 *
 * Sustituye al buzón del Taller 2. Lo escribe una sola tarea (muestreo) y lo
 * leen varias (aviso y consola). Todo acceso pasa por registro_escribir() y
 * registro_leer(), que lo protegen con un mutex tomado con plazo.
 *
 * Modo de prueba: registro_usar_mutex(false) quita la protección y
 * registro_fijar_espera_ms() alarga la escritura con una espera entre campos,
 * para provocar lecturas mezcladas.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "sensor_bme280.h"

#define REGISTRO_ESPERA_MAX_MS 200  /* Límite de registro_fijar_espera_ms(): tres
                                     * esperas caben con holgura en 1000 ms */

/* Cada campo del registro guarda su valor y el número de la medida que lo
 * escribió. En una copia coherente los cuatro números coinciden; si alguno
 * difiere, la lectura ha mezclado dos medidas. */
typedef struct {
    float valor;
    uint32_t numero;
} registro_campo_f_t;

typedef struct {
    int64_t valor;
    uint32_t numero;
} registro_campo_i64_t;

typedef struct {
    registro_campo_f_t   temperatura_c;  /* Grados Celsius                         */
    registro_campo_f_t   presion_hpa;    /* Hectopascales                          */
    registro_campo_f_t   humedad_pct;    /* Humedad relativa, en %; NAN con BMP280 */
    registro_campo_i64_t instante_us;    /* Cuándo se tomó la medida               */
} registro_t;

/* Crea el mutex. Se llama en app_main antes que «muestreo_iniciar» y que la
 * tarea de aviso. Devuelve ESP_ERR_NO_MEM si no hay memoria para el mutex. */
esp_err_t registro_iniciar(void);

/* Guarda una medida. Solo la llama la tarea del sensor.
 * Devuelve ESP_ERR_TIMEOUT si vence el plazo del mutex: la medida se pierde. */
esp_err_t registro_escribir(const sensor_bme280_medida_t *m);

/* Copia el registro en «copia». La llaman los lectores (aviso y consola).
 * Devuelve ESP_ERR_TIMEOUT si vence el plazo del mutex y ESP_ERR_NOT_FOUND si
 * aún no hay medidas. Si la copia sale mezclada, la entrega igualmente con
 * ESP_OK y suma 1 a la cuenta de lecturas mezcladas. */
esp_err_t registro_leer(registro_t *copia);

/* Modo de prueba: espera entre campos al escribir, en ms (0 = sin espera).
 * Devuelve ESP_ERR_INVALID_ARG, sin cambiar nada, si supera
 * REGISTRO_ESPERA_MAX_MS. */
esp_err_t registro_fijar_espera_ms(uint32_t ms);

/* Modo de prueba: true protege el registro con el mutex (modo normal),
 * false lo deja sin proteger. */
void registro_usar_mutex(bool si);

/* Escribe por consola el modo, la espera y las cuentas. */
void registro_escribir_cuentas(void);

/* Pone las cuentas a cero, al empezar cada caso de prueba. */
void registro_cuentas_a_cero(void);
