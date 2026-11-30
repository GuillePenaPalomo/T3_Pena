/*
 * temporizadores.c — Alarma de esp_timer frente a temporizador software (P4).
 *
 * Quién ejecuta cada función de respuesta:
 *  - La de la alarma, la tarea de esp_timer (método ESP_TIMER_TASK), de
 *    prioridad 22 y fijada al núcleo 0 por omisión. Expulsa a la carga en
 *    cuanto vence la alarma.
 *  - La del temporizador software, la tarea de servicio de temporizadores de
 *    FreeRTOS, de prioridad 1. sdkconfig.defaults la fija al núcleo 0, el de
 *    la carga: allí espera a que las dos tareas de carga se bloqueen, y
 *    entonces ejecuta seguidas las llamadas pendientes.
 * Además, el periodo del temporizador software se cuenta en ticks, y el de la
 * alarma, en microsegundos.
 *
 * Las dos funciones de respuesta son cortas y no se bloquean nunca: las de
 * todos los temporizadores de cada mecanismo se ejecutan una tras otra en la
 * misma tarea. Se ejecutan en una tarea y no en una rutina de interrupción,
 * así que avisan con xQueueSend(), sin el sufijo FromISR, y espera 0.
 *
 * Por qué una cola y no una notificación: el instante lo toma la función de
 * respuesta y tiene que llegar a la tarea de medida. Una notificación solo
 * diría que ha vencido, y el instante lo tomaría la tarea de medida al
 * despertar, con su propio retraso dentro de la medida (U2-S2: si hace falta
 * el instante, cola). Las muestras que no caben en la cola se cuentan, y la
 * siguiente que entra lo indica: la medida empieza de nuevo en ella, porque
 * una muestra perdida juntaría dos intervalos en uno.
 *
 * Al salir de la inanición, la tarea de servicio, que llevaba segundos sin
 * procesador, ejecuta seguidas todas las llamadas pendientes del temporizador
 * software (U3-S5). Llegan cientos de muestras de golpe, y si la tarea de
 * medida no las saca a tiempo, se pierden muestras, de los dos orígenes,
 * porque la cola es común. Es ese comportamiento, no un fallo de la medida.
 */
#include "temporizadores.h"

#include <stdbool.h>
#include <stdio.h>

#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/timers.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "medida.h"
#include "carga.h"

static const char *TAG = "temporizadores";

/* Con el periodo mínimo, 1 ms, llegan dos muestras por milisegundo. La cola
 * da 32 ms de margen a la tarea de medida, que tiene más prioridad que la
 * carga y se ejecuta en el otro núcleo. */
#define LONGITUD_COLA   64
#define ESPERA_ORDEN_MS 100   /* Plazo para dejar la orden de cambio de periodo */

enum { ALARMA, SOFTWARE, N_ORIGENES };
static const char *const NOMBRE[N_ORIGENES] = { "alarma de esp_timer", "temporizador software" };

typedef struct {
    uint8_t  origen;
    uint8_t  generacion;    /* Alarma: generación del periodo con que venció  */
    bool     tras_perdida;  /* La muestra anterior de este origen se perdió  */
    uint32_t periodo_ticks; /* Temporizador software: periodo con que venció */
    int64_t  instante_us;
} muestra_t;

static temporizadores_config_t cfg;
static QueueHandle_t cola;
static QueueHandle_t ultimo[N_ORIGENES][CARGA_N_MODOS];
static esp_timer_handle_t alarma;
static TimerHandle_t temporizador_sw;
static volatile uint32_t periodo_ms;
static volatile uint8_t generacion;          /* La cambia solo la consola */
static volatile uint32_t perdidas[N_ORIGENES];
/* Cada una la escribe solo la tarea que ejecuta las funciones de respuesta
 * de su origen. */
static bool perdida_pendiente[N_ORIGENES];

static void enviar(uint8_t origen, uint32_t periodo_ticks)
{
    const muestra_t m = { .origen = origen, .generacion = generacion,
                          .tras_perdida = perdida_pendiente[origen],
                          .periodo_ticks = periodo_ticks,
                          .instante_us = esp_timer_get_time() };
    if (xQueueSend(cola, &m, 0) == pdTRUE) {
        perdida_pendiente[origen] = false;
    } else {
        /* La siguiente que entre lo dirá: la medida empezará de nuevo en
         * ella, después del hueco. */
        perdidas[origen]++;
        perdida_pendiente[origen] = true;
    }
}

static void respuesta_alarma(void *arg)
{
    (void)arg;
    enviar(ALARMA, 0);
}

static void respuesta_software(TimerHandle_t t)
{
    /* El periodo con que ha vencido. Tras xTimerChangePeriod(), la tarea de
     * servicio puede ejecutar antes las llamadas atrasadas con el periodo
     * anterior: esas muestras se descartan. */
    enviar(SOFTWARE, (uint32_t)xTimerGetPeriod(t));
}

/* Si la muestra es del periodo vigente. */
static bool vigente(const muestra_t *m)
{
    if (m->origen == SOFTWARE) {
        return m->periodo_ticks == (uint32_t)pdMS_TO_TICKS(periodo_ms);
    }
    return m->generacion == generacion;
}

static void tarea_medida(void *arg)
{
    (void)arg;
    medida_ventana_t ventana[N_ORIGENES];
    uint32_t periodo_visto = periodo_ms;
    for (int o = 0; o < N_ORIGENES; o++) {
        medida_iniciar(&ventana[o], cfg.intervalos, carga_modo());
    }
    muestra_t m;
    medida_resumen_t r;
    for (;;) {
        xQueueReceive(cola, &m, portMAX_DELAY);
        if (!vigente(&m)) {
            continue;   /* de antes del último cambio de periodo */
        }
        const carga_modo_t modo = carga_modo();
        if (periodo_visto != periodo_ms) {
            periodo_visto = periodo_ms;
            for (int o = 0; o < N_ORIGENES; o++) {
                medida_iniciar(&ventana[o], cfg.intervalos, modo);
            }
        }
        medida_ventana_t *v = &ventana[m.origen];
        if (modo != (carga_modo_t)v->contexto || m.tras_perdida) {
            /* Otro modo de la carga, o una muestra perdida justo antes de
             * esta, que juntaría dos intervalos en uno: la ventana vuelve a
             * empezar, con esta muestra como origen. */
            medida_iniciar(v, cfg.intervalos, modo);
        }
        if (medida_anotar(v, m.instante_us, false, &r)) {
            xQueueOverwrite(ultimo[m.origen][r.contexto], &r);
        }
    }
}

esp_err_t temporizadores_iniciar(const temporizadores_config_t *config)
{
    if (config == NULL || config->intervalos == 0 ||
        config->periodo_ms < TEMPORIZADORES_PERIODO_MIN_MS ||
        config->periodo_ms > TEMPORIZADORES_PERIODO_MAX_MS ||
        pdMS_TO_TICKS(config->periodo_ms) == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;
    periodo_ms = cfg.periodo_ms;

    cola = xQueueCreate(LONGITUD_COLA, sizeof(muestra_t));
    if (cola == NULL) {
        return ESP_ERR_NO_MEM;
    }
    for (int o = 0; o < N_ORIGENES; o++) {
        for (int c = 0; c < CARGA_N_MODOS; c++) {
            ultimo[o][c] = xQueueCreate(1, sizeof(medida_resumen_t));
            if (ultimo[o][c] == NULL) {
                return ESP_ERR_NO_MEM;
            }
        }
    }
    /* La tarea de medida, antes que los temporizadores que le mandan muestras. */
    if (xTaskCreatePinnedToCore(tarea_medida, "medida_tempo", cfg.pila_medida, NULL,
                                cfg.prioridad_medida, NULL, cfg.nucleo_medida) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    /* Temporizador software: periodo en ticks, periódico (pdTRUE). */
    temporizador_sw = xTimerCreate("tempo_sw", pdMS_TO_TICKS(periodo_ms), pdTRUE, NULL,
                                   respuesta_software);
    if (temporizador_sw == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Alarma de esp_timer: periodo en microsegundos. */
    const esp_timer_create_args_t argumentos = {
        .callback = respuesta_alarma,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "alarma",
    };
    esp_err_t err = esp_timer_create(&argumentos, &alarma);
    if (err != ESP_OK) {
        return err;
    }

    /* Se arrancan seguidos. Arrancar no es una orden inmediata para el
     * temporizador software: xTimerStart() deja la orden en la cola de la
     * tarea de servicio, que la atiende cuando se ejecuta. */
    if (xTimerStart(temporizador_sw, pdMS_TO_TICKS(ESPERA_ORDEN_MS)) != pdPASS) {
        return ESP_ERR_TIMEOUT;
    }
    err = esp_timer_start_periodic(alarma, (uint64_t)periodo_ms * 1000);
    if (err != ESP_OK) {
        return err;
    }
    ESP_LOGI(TAG, "alarma de esp_timer y temporizador software, los dos de %lu ms; "
                  "resumen cada %lu intervalos",
             (unsigned long)periodo_ms, (unsigned long)cfg.intervalos);
    return ESP_OK;
}

esp_err_t temporizadores_fijar_periodo(uint32_t nuevo_ms)
{
    if (alarma == NULL || temporizador_sw == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (nuevo_ms < TEMPORIZADORES_PERIODO_MIN_MS || nuevo_ms > TEMPORIZADORES_PERIODO_MAX_MS ||
        pdMS_TO_TICKS(nuevo_ms) == 0) {
        /* Con un tick de 100 Hz, menos de 10 ms dan 0 ticks, y FreeRTOS no
         * admite un temporizador de periodo 0. */
        return ESP_ERR_INVALID_ARG;
    }
    /* Primero el temporizador software, que puede fallar si la cola de
     * órdenes de su tarea de servicio está llena: así, si falla, los dos
     * siguen con el periodo anterior. */
    if (xTimerChangePeriod(temporizador_sw, pdMS_TO_TICKS(nuevo_ms),
                           pdMS_TO_TICKS(ESPERA_ORDEN_MS)) != pdPASS) {
        return ESP_ERR_TIMEOUT;
    }
    /* En una alarma periódica en marcha, esp_timer_restart() la para y la
     * vuelve a arrancar con el periodo nuevo. */
    const esp_err_t err = esp_timer_restart(alarma, (uint64_t)nuevo_ms * 1000);
    if (err != ESP_OK) {
        xTimerChangePeriod(temporizador_sw, pdMS_TO_TICKS(periodo_ms),
                           pdMS_TO_TICKS(ESPERA_ORDEN_MS));
        return err;
    }
    periodo_ms = nuevo_ms;
    generacion = (uint8_t)(generacion + 1);   /* las medidas vuelven a empezar */
    /* Los resúmenes guardados eran del periodo anterior. */
    for (int o = 0; o < N_ORIGENES; o++) {
        for (int c = 0; c < CARGA_N_MODOS; c++) {
            xQueueReset(ultimo[o][c]);
        }
    }
    return ESP_OK;
}

uint32_t temporizadores_periodo_ms(void)
{
    return periodo_ms;
}

void temporizadores_escribir_resumenes(void)
{
    printf("Temporizadores, periodo pedido %lu ms (%lu ticks). Ultimo resumen con cada modo "
           "de la carga:\n",
           (unsigned long)periodo_ms, (unsigned long)pdMS_TO_TICKS(periodo_ms));
    for (int o = 0; o < N_ORIGENES; o++) {
        printf(" %s\n", NOMBRE[o]);
        for (int c = 0; c < CARGA_N_MODOS; c++) {
            medida_resumen_t r;
            char etiqueta[24];
            snprintf(etiqueta, sizeof etiqueta, "carga %s", carga_nombre_modo((carga_modo_t)c));
            if (ultimo[o][c] != NULL && xQueuePeek(ultimo[o][c], &r, 0) == pdTRUE) {
                medida_escribir(etiqueta, &r, false);
            } else {
                printf("  %-22s sin resumen todavia\n", etiqueta);
            }
        }
    }
    printf("  muestras perdidas con la cola llena: alarma %lu, temporizador software %lu\n",
           (unsigned long)perdidas[ALARMA], (unsigned long)perdidas[SOFTWARE]);
}
