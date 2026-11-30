/*
 * bme280_compensacion.c — Conversión de valores en bruto a magnitudes.
 *
 * Fuente: Bosch Sensortec, «BME280 — Data sheet», apartado de
 * compensación (fórmulas en aritmética entera de 32 y 64 bits). Se
 * transcriben sin cambios de cálculo; solo se renombran las variables y
 * los coeficientes pasan a leerse de una estructura. Es un ejemplo de lo
 * que pide la integridad académica: código ajeno, citado.
 *
 * Formatos de salida, tal como los define la hoja de datos:
 *   temperatura: centésimas de grado Celsius (5123 = 51,23 °C)
 *   presión:     pascales en Q24.8 (valor / 256 = Pa)
 *   humedad:     % de humedad relativa en Q22.10 (valor / 1024 = %HR)
 */
#include "bme280_compensacion.h"

static uint16_t u16_le(const uint8_t *b) { return (uint16_t)(b[0] | (b[1] << 8)); }
static int16_t  s16_le(const uint8_t *b) { return (int16_t)u16_le(b); }

void bme280_leer_calibracion(const uint8_t b[26], const uint8_t e[7], bme280_calibracion_t *c)
{
    c->t1 = u16_le(&b[0]);
    c->t2 = s16_le(&b[2]);
    c->t3 = s16_le(&b[4]);
    c->p1 = u16_le(&b[6]);
    c->p2 = s16_le(&b[8]);
    c->p3 = s16_le(&b[10]);
    c->p4 = s16_le(&b[12]);
    c->p5 = s16_le(&b[14]);
    c->p6 = s16_le(&b[16]);
    c->p7 = s16_le(&b[18]);
    c->p8 = s16_le(&b[20]);
    c->p9 = s16_le(&b[22]);
    /* b[24] es el registro 0xA0, que no se usa. */
    c->h1 = b[25];                                  /* registro 0xA1 */

    c->h2 = s16_le(&e[0]);                          /* 0xE1 y 0xE2 */
    c->h3 = e[2];                                   /* 0xE3 */
    /* H4 y H5 son de 12 bits con signo y comparten el registro 0xE5. */
    c->h4 = (int16_t)(((int16_t)(int8_t)e[3] * 16) | (e[4] & 0x0F));
    c->h5 = (int16_t)(((int16_t)(int8_t)e[5] * 16) | (e[4] >> 4));
    c->h6 = (int8_t)e[6];                           /* 0xE7 */
}

int32_t bme280_compensar_t(const bme280_calibracion_t *c, int32_t adc_t, int32_t *t_fine)
{
    int32_t var1, var2;
    var1 = ((((adc_t >> 3) - ((int32_t)c->t1 << 1))) * ((int32_t)c->t2)) >> 11;
    var2 = (((((adc_t >> 4) - ((int32_t)c->t1)) * ((adc_t >> 4) - ((int32_t)c->t1))) >> 12) *
            ((int32_t)c->t3)) >> 14;
    *t_fine = var1 + var2;
    return (*t_fine * 5 + 128) >> 8;
}

uint32_t bme280_compensar_p(const bme280_calibracion_t *c, int32_t adc_p, int32_t t_fine)
{
    int64_t var1, var2, p;
    var1 = ((int64_t)t_fine) - 128000;
    var2 = var1 * var1 * (int64_t)c->p6;
    var2 = var2 + ((var1 * (int64_t)c->p5) << 17);
    var2 = var2 + (((int64_t)c->p4) << 35);
    var1 = ((var1 * var1 * (int64_t)c->p3) >> 8) + ((var1 * (int64_t)c->p2) << 12);
    var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)c->p1) >> 33;
    if (var1 == 0) {
        return 0;   /* Evita dividir por cero, como indica la hoja de datos. */
    }
    p = 1048576 - adc_p;
    p = (((p << 31) - var2) * 3125) / var1;
    var1 = (((int64_t)c->p9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (((int64_t)c->p8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + (((int64_t)c->p7) << 4);
    return (uint32_t)p;
}

uint32_t bme280_compensar_h(const bme280_calibracion_t *c, int32_t adc_h, int32_t t_fine)
{
    int32_t v;
    v = (t_fine - ((int32_t)76800));
    v = (((((adc_h << 14) - (((int32_t)c->h4) << 20) - (((int32_t)c->h5) * v)) +
           ((int32_t)16384)) >> 15) *
         (((((((v * ((int32_t)c->h6)) >> 10) * (((v * ((int32_t)c->h3)) >> 11) +
               ((int32_t)32768))) >> 10) + ((int32_t)2097152)) * ((int32_t)c->h2) + 8192) >> 14));
    v = (v - (((((v >> 15) * (v >> 15)) >> 7) * ((int32_t)c->h1)) >> 4));
    v = (v < 0 ? 0 : v);
    v = (v > 419430400 ? 419430400 : v);
    return (uint32_t)(v >> 12);
}
