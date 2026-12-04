/*
 * muestreo.c — Tarea periódica que lee el sensor y mide su periodo (P2).
 *
 * Dónde se toma el instante. Justo al volver de xTaskDelayUntil() y antes
 * de leer el sensor. Si se tomara después, el intervalo incluiría la
 * variación de la propia lectura y no solo la de la activación.
 *
 * Qué se escribe. Solo el resumen de cada ventana, no una traza por
 * activación: escribir dentro del bucle medido alteraría lo que se mide.
 *
 * Con la carga. Cada resumen se hace entero con un mismo modo de la carga.
 * Si el modo cambia a mitad, la ventana vuelve a empezar. El último resumen
 * de cada modo se guarda en un buzón de una posición, una cola con
 * xQueueOverwrite() y xQueuePeek(), como la última medida del sensor en el
 * Taller 1: un resumen son varias palabras y la consola lo lee desde otra
 * tarea.
 *
 * La medida del sensor (Taller 3, P1). Ya no se guarda en un buzón del
 * sensor: se mide en una variable local y se escribe en el componente
 * «registro», que la protege con un mutex. Si vence el plazo del mutex, la
 * medida se pierde y la siguiente activación guarda la siguiente; el
 * registro lo cuenta como plazo vencido de escritura.
 *
 * Los sucesos (Taller 3, P4). Cada medida, o cada lectura fallida, se envía
 * a la guardiana por su cola, con plazo 0, y la guardiana la escribe. Esta
 * tarea no escribe sus medidas.
 */
#include "muestreo.h"

#include <stdio.h>

#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "medida.h"
#include "carga.h"
#include "sensor_bme280.h"
#include "registro.h"
#include "guardiana.h"

static const char *TAG = "muestreo";

static muestreo_config_t cfg;
static QueueHandle_t ultimo[CARGA_N_MODOS];
static volatile uint32_t lecturas_fallidas;

static void tarea_muestreo(void *arg)
{
    (void)arg;
    medida_ventana_t ventana;
    medida_resumen_t resumen;
    const TickType_t periodo = pdMS_TO_TICKS(cfg.periodo_ms);

    medida_iniciar(&ventana, cfg.intervalos, carga_modo());
    TickType_t referencia = xTaskGetTickCount();
    for (;;) {
        /* Espera absoluta: hasta el siguiente instante de la rejilla. Si ya
         * había pasado, vuelve enseguida y devuelve pdFALSE: la activación
         * anterior terminó tarde (U3-S5). */
        const BaseType_t a_tiempo = xTaskDelayUntil(&referencia, periodo);
        const int64_t ahora_us = esp_timer_get_time();

        const carga_modo_t modo = carga_modo();
        if (modo != (carga_modo_t)ventana.contexto) {
            medida_iniciar(&ventana, cfg.intervalos, modo);
        }
        if (medida_anotar(&ventana, ahora_us, a_tiempo == pdFALSE, &resumen)) {
            xQueueOverwrite(ultimo[resumen.contexto], &resumen);
            const uint32_t jitter_us = resumen.maximo_us - resumen.minimo_us;
            ESP_LOGI(TAG, "resumen listo con la carga en %s: medio %lu,%03lu ms, jitter %lu,%03lu ms, "
                          "%lu activaciones tardias",
                     carga_nombre_modo((carga_modo_t)resumen.contexto),
                     (unsigned long)(resumen.medio_us / 1000), (unsigned long)(resumen.medio_us % 1000),
                     (unsigned long)(jitter_us / 1000), (unsigned long)(jitter_us % 1000),
                     (unsigned long)resumen.tardias);
        }

        if (cfg.con_sensor) {
            sensor_bme280_medida_t m;
            if (sensor_bme280_medir(&m) != ESP_OK) {
                lecturas_fallidas++;            /* Fallo del sensor */
                /* P4: el suceso, a la guardiana. Sin dato medido, el
                 * instante es el de ahora. */
                const suceso_t s = {
                    .instante_us = esp_timer_get_time(),
                    .tipo = SUCESO_LECTURA_FALLIDA,
                    .numero = lecturas_fallidas,
                };
                guardiana_enviar(&s);
            } else {
                /* Un plazo vencido ya lo cuenta el registro. */
                (void)registro_escribir(&m);
                /* P4: el suceso, a la guardiana, con el instante que tomó el
                 * sensor al medir. Plazo 0: si la cola está llena, se pierde
                 * la línea y se cuenta, pero la medida ya está en el
                 * registro. */
                const suceso_t s = {
                    .instante_us = m.instante_us,
                    .tipo = SUCESO_MEDIDA,
                    .numero = m.numero,
                    .temperatura_c = m.temperatura_c,
                };
                guardiana_enviar(&s);
            }
        }
    }
}

esp_err_t muestreo_iniciar(const muestreo_config_t *config)
{
    if (config == NULL || config->intervalos == 0 || pdMS_TO_TICKS(config->periodo_ms) == 0) {
        /* Con un tick de 100 Hz, un periodo de menos de 10 ms da 0 ticks. */
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;
    for (int i = 0; i < CARGA_N_MODOS; i++) {
        ultimo[i] = xQueueCreate(1, sizeof(medida_resumen_t));
        if (ultimo[i] == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (xTaskCreatePinnedToCore(tarea_muestreo, "muestreo", cfg.pila, NULL, cfg.prioridad,
                                NULL, cfg.nucleo) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "periodo %lu ms, resumen cada %lu intervalos, %s",
             (unsigned long)cfg.periodo_ms, (unsigned long)cfg.intervalos,
             cfg.con_sensor ? "leyendo el sensor" : "sin sensor: solo se mide el periodo");
    return ESP_OK;
}

void muestreo_escribir_resumenes(void)
{
    printf("Muestreo del sensor, periodo pedido %lu ms. Ultimo resumen con cada modo de la carga:\n",
           (unsigned long)cfg.periodo_ms);
    for (int i = 0; i < CARGA_N_MODOS; i++) {
        medida_resumen_t r;
        char etiqueta[24];
        snprintf(etiqueta, sizeof etiqueta, "carga %s", carga_nombre_modo((carga_modo_t)i));
        if (ultimo[i] != NULL && xQueuePeek(ultimo[i], &r, 0) == pdTRUE) {
            medida_escribir(etiqueta, &r, true);
        } else {
            printf("  %-22s sin resumen todavia\n", etiqueta);
        }
    }
    if (cfg.con_sensor) {
        printf("  lecturas fallidas del sensor desde el arranque: %lu\n",
               (unsigned long)lecturas_fallidas);
    }
}

uint32_t muestreo_periodo_ms(void)
{
    return cfg.periodo_ms;
}
