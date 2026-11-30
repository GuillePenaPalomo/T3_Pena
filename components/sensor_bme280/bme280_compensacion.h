/*
 * bme280_compensacion.h — Conversión de valores en bruto a magnitudes.
 *
 * Cabecera privada del componente. Está separada de la parte que habla
 * con el bus para poder comprobar las cuentas sin placa.
 */
#pragma once

#include <stdint.h>

/* Coeficientes de calibración que el propio sensor guarda de fábrica. */
typedef struct {
    uint16_t t1; int16_t t2, t3;
    uint16_t p1; int16_t p2, p3, p4, p5, p6, p7, p8, p9;
    uint8_t  h1; int16_t h2; uint8_t h3; int16_t h4, h5; int8_t h6;
} bme280_calibracion_t;

/* Interpreta los dos bloques de calibración tal como se leen del sensor:
 * 26 bytes desde el registro 0x88 y 7 bytes desde el registro 0xE1. */
void bme280_leer_calibracion(const uint8_t bloque_88[26], const uint8_t bloque_e1[7],
                             bme280_calibracion_t *cal);

/* Fórmulas de compensación en enteros de la hoja de datos de Bosch.
 * La temperatura hay que calcularla primero: produce t_fine, que usan
 * las otras dos. */
int32_t  bme280_compensar_t(const bme280_calibracion_t *cal, int32_t adc_t, int32_t *t_fine);
uint32_t bme280_compensar_p(const bme280_calibracion_t *cal, int32_t adc_p, int32_t t_fine);
uint32_t bme280_compensar_h(const bme280_calibracion_t *cal, int32_t adc_h, int32_t t_fine);
