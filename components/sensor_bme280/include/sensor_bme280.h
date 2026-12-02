/*
 * sensor_bme280.h — Lectura del BME280 por I2C.
 *
 * Componente del Taller 1 y 2 adaptado al Taller 3. El componente crea el bus,
 * localiza el sensor en una de sus dos direcciones posibles, comprueba su
 * identificación y lee sus coeficientes de calibración. No tiene tarea
 * propia. 
 * 
 * El componente «muestreo» pide cada medida con sensor_bme280_medir() y la
 * escribe en el componente «registro», que almacena los datos de la medida y
 * gestiona su uso compartido por el resto de tareas.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

typedef struct {
    gpio_num_t sda;
    gpio_num_t scl;
} sensor_bme280_config_t;

typedef struct {
    float temperatura_c;        /* Grados Celsius             */
    float presion_hpa;          /* Hectopascales              */
    float humedad_pct;          /* Humedad relativa, en %; NAN con un BMP280 */
    int64_t instante_us;        /* Cuándo se tomó la medida   */
    uint32_t numero;            /* Orden de la medida, desde 1 */
} sensor_bme280_medida_t;

/* Devuelve ESP_ERR_NOT_FOUND si el sensor no responde en ninguna de sus
 * dos direcciones, y ESP_ERR_INVALID_RESPONSE si responde algo que no es
 * un BME280 ni un BMP280. Con un BMP280 mide temperatura y presión, sin
 * humedad. */
esp_err_t sensor_bme280_iniciar(const sensor_bme280_config_t *cfg);

/* Dirección en la que respondió el sensor, o 0 si no se encontró. */
uint8_t sensor_bme280_direccion(void);

/* Hace una medida: lanza la conversión, espera a que termine, la lee y la
 * convierte. Pasa la medida por referencia. Se bloquea unos 10 ms. 
 * Devuelve ESP_ERR_INVALID_STATE si el sensor no llegó a iniciarse.
 * Devuelve ESP_ERR_INVALID_ARG si el argumento es NULL.
 */
esp_err_t sensor_bme280_medir(sensor_bme280_medida_t *medida);
