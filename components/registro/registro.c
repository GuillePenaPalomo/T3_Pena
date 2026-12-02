/*
 * registro.c — La última medida del sensor, compartida entre tareas.
 *
 * Reglas que sigue todo acceso (guion, cap. 11):
 *  - El modo (con o sin mutex) se copia al empezar y se usa hasta el final.
 *    Si se mirara otra vez al devolver, un cambio desde la consola a mitad
 *    de la operación daría un give sin take, y la placa se reiniciaría en
 *    xTaskPriorityDisinherit.
 *  - No hay ningún return entre el take y el give.
 *  - Con el mutex tomado no se escriben trazas: se copia y se suelta.
 */
#include "registro.h"

#include <stdio.h>
#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#define REGISTRO_PLAZO_MS 10    /* Plazo para tomar el mutex: ver README */

static registro_t registro;             /* El recurso compartido            */
static SemaphoreHandle_t mutex;

/* Modo de prueba. Solo los escribe la consola y son de 32 bits o menos, así
 * que se leen y escriben de una vez. Arranca en modo normal: con mutex y sin
 * espera. */
static volatile bool con_mutex = true;
static volatile uint32_t espera_ms = 0;

/* Cuentas. Las incrementan varias tareas (sensor, aviso, consola), así que
 * son atómicas: un «++» normal es leer, sumar y escribir, y dos tareas
 * podrían perder un incremento. */
static atomic_uint_fast32_t lecturas;
static atomic_uint_fast32_t mezcladas;
static atomic_uint_fast32_t vencidos_escritura;
static atomic_uint_fast32_t vencidos_lectura;

static void esperar(uint32_t ms)
{
    if (ms > 0) {
        vTaskDelay(pdMS_TO_TICKS(ms));
    }
}

esp_err_t registro_iniciar(void)
{
    if (mutex != NULL) {
        return ESP_OK;                  /* Ya iniciado */
    }
    mutex = xSemaphoreCreateMutex();
    return mutex != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t registro_escribir(const sensor_bme280_medida_t *m)
{
    if (m == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (mutex == NULL) {
        return ESP_ERR_INVALID_STATE;   /* Falta registro_iniciar() */
    }

    const bool usar = con_mutex;
    const uint32_t espera = espera_ms;

    if (usar && xSemaphoreTake(mutex, pdMS_TO_TICKS(REGISTRO_PLAZO_MS)) != pdTRUE) {
        atomic_fetch_add(&vencidos_escritura, 1);
        return ESP_ERR_TIMEOUT;         /* No se ha tomado nada: se puede salir */
    }

    /* --- Sección crítica: ningún return hasta el give --- */
    registro.temperatura_c.valor  = m->temperatura_c;
    registro.temperatura_c.numero = m->numero;
    esperar(espera);
    registro.presion_hpa.valor    = m->presion_hpa;
    registro.presion_hpa.numero   = m->numero;
    esperar(espera);
    registro.humedad_pct.valor    = m->humedad_pct;   /* NAN con un BMP280 */
    registro.humedad_pct.numero   = m->numero;
    esperar(espera);
    registro.instante_us.valor    = m->instante_us;
    registro.instante_us.numero   = m->numero;
    /* --- Fin de la sección crítica --- */

    if (usar) {
        xSemaphoreGive(mutex);
    }
    return ESP_OK;
}

esp_err_t registro_leer(registro_t *copia)
{
    if (copia == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    const bool usar = con_mutex;

    if (usar && xSemaphoreTake(mutex, pdMS_TO_TICKS(REGISTRO_PLAZO_MS)) != pdTRUE) {
        atomic_fetch_add(&vencidos_lectura, 1);
        return ESP_ERR_TIMEOUT;
    }

    /* --- Sección crítica: solo la copia --- */
    const registro_t r = registro;
    /* --- Fin de la sección crítica --- */

    if (usar) {
        xSemaphoreGive(mutex);
    }

    /* A partir de aquí se trabaja con la copia local, sin el mutex. La
     * temperatura es el primer campo que se escribe: si su número es 0,
     * todavía no ha empezado ninguna escritura. */
    if (r.temperatura_c.numero == 0) {
        return ESP_ERR_NOT_FOUND;
    }
    atomic_fetch_add(&lecturas, 1);
    const uint32_t n = r.temperatura_c.numero;
    if (r.presion_hpa.numero != n || r.humedad_pct.numero != n ||
        r.instante_us.numero != n) {
        atomic_fetch_add(&mezcladas, 1);
    }
    *copia = r;
    return ESP_OK;
}

esp_err_t registro_fijar_espera_ms(uint32_t ms)
{
    if (ms > REGISTRO_ESPERA_MAX_MS) {
        return ESP_ERR_INVALID_ARG;
    }
    espera_ms = ms;
    return ESP_OK;
}

void registro_usar_mutex(bool si)
{
    con_mutex = si;
}

void registro_escribir_cuentas(void)
{
    printf("registro: mutex %s, espera %lu ms, plazo %d ms\n",
           con_mutex ? "si" : "no", (unsigned long)espera_ms, REGISTRO_PLAZO_MS);
    printf("  lecturas %lu, mezcladas %lu\n",
           (unsigned long)atomic_load(&lecturas),
           (unsigned long)atomic_load(&mezcladas));
    printf("  plazos vencidos: escritura %lu, lectura %lu\n",
           (unsigned long)atomic_load(&vencidos_escritura),
           (unsigned long)atomic_load(&vencidos_lectura));
}

void registro_cuentas_a_cero(void)
{
    atomic_store(&lecturas, 0);
    atomic_store(&mezcladas, 0);
    atomic_store(&vencidos_escritura, 0);
    atomic_store(&vencidos_lectura, 0);
}
