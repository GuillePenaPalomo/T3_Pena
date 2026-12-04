/*
 * carga.c — Dos tareas de cálculo en un mismo núcleo (P1).
 *
 * Las dos van fijadas al mismo núcleo con xTaskCreatePinnedToCore(). En el
 * ESP32-S3, con dos núcleos, sin fijarlas la de menos prioridad se ejecuta en
 * el otro núcleo y la inanición no se ve (U3-S3).
 *
 * Cada tarea cuenta su trabajo en unidades de un milisegundo de procesador
 * propio. La unidad es una espera activa que solo cuenta el tiempo en que la
 * tarea se ejecuta, como en SEyTR_planificacion_de_tareas: los huecos en que
 * se ejecutó otra cosa no cuentan. Así el contador dice cuánto procesador ha
 * recibido cada tarea, que es lo que se compara entre turnos e inanición.
 *
 * La ráfaga, en cambio, se mide en tiempo de reloj, como en las tareas de
 * cálculo de U3-S3: con las dos tareas turnándose, una ráfaga medida en
 * tiempo propio duraría el doble.
 *
 * El ciclo, ráfaga más espera, no debe ser divisor del periodo del sensor
 * ni múltiplo del de los temporizadores. Si lo fuera, cada activación caería
 * siempre en el mismo punto del ciclo de la carga: o siempre fuera de la
 * ráfaga, o siempre igual de dentro, y el retraso, constante, no se vería en
 * el jitter. Con 20 + 27 = 47 ms, cada activación cae en un punto distinto.
 *
 * El cálculo no usa float: en el ESP32-S3, una tarea que usa la unidad de coma
 * flotante queda fijada al núcleo en que esté. Aquí ya lo están, pero así el
 * componente sirve igual sin afinidad.
 */
#include "carga.h"

#include <stdbool.h>

#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "carga";

#define HUECO_US          50    /* Un hueco mayor entre dos lecturas del reloj
                                   es tiempo en que se ejecutó otra cosa      */
#define UNIDAD_US         1000  /* Una unidad de trabajo: 1 ms de procesador  */
#define SONDEO_PARADA_MS  100   /* Cada cuánto mira el modo una tarea parada  */
#define INFORME_MS        1000

static carga_config_t cfg;
static volatile carga_modo_t modo = CARGA_PARADA;
static volatile uint32_t trabajo_ms[2];  /* Cada contador lo escribe una sola tarea */
static TaskHandle_t tarea[2];

/* Una unidad de trabajo: UNIDAD_US microsegundos de procesador propio. */
static void trabajar_unidad(void)
{
    int64_t hecho = 0;
    int64_t previo = esp_timer_get_time();
    while (hecho < UNIDAD_US) {
        const int64_t ahora = esp_timer_get_time();
        const int64_t hueco = ahora - previo;
        if (hueco <= HUECO_US) {
            hecho += hueco;     /* tiempo propio */
        }                       /* un hueco mayor es tiempo de otra tarea */
        previo = ahora;
    }
}

/* Trabajo de procesador para otros componentes (Taller 3, P2): la baja y la
 * media de la prueba de inversión. No suma en trabajo_ms[], que son las
 * cuentas de carga_a y carga_b. Solo usa variables locales, así que pueden
 * llamarla varias tareas a la vez. */
void carga_trabajar_ms(uint32_t ms)
{
    for (uint32_t i = 0; i < ms; i++) {
        trabajar_unidad();
    }
}

/* Instante de la rejilla común en que empieza el ciclo actual: el último
 * múltiplo del ciclo en la cuenta de ticks. Las dos tareas lo calculan igual
 * y despiertan en el mismo tick. Así compiten en la misma ventana, el
 * planificador las turna mientras las dos están listas, y el tiempo libre
 * del núcleo queda en un solo bloque al final de cada ciclo. */
static TickType_t inicio_de_ciclo(TickType_t ciclo)
{
    const TickType_t ahora = xTaskGetTickCount();
    return ahora - (ahora % ciclo);
}

static void tarea_carga(void *arg)
{
    const int yo = (int)(intptr_t)arg;     /* 0: carga_a, 1: carga_b */
    const TickType_t ciclo = pdMS_TO_TICKS(cfg.rafaga_ms + cfg.espera_ms);
    TickType_t referencia = 0;
    bool en_rejilla = false;
    for (;;) {
        const carga_modo_t m = modo;
        if (m == CARGA_PARADA) {
            vTaskDelay(pdMS_TO_TICKS(SONDEO_PARADA_MS));
            en_rejilla = false;
            continue;
        }
        if (m == CARGA_INANICION && yo == 1) {
            /* Sin espera: no se bloquea nunca mientras dure el modo. Con
             * más prioridad que carga_a y que la tarea inactiva del núcleo,
             * ninguna de las dos vuelve a ejecutarse en él. */
            while (modo == CARGA_INANICION) {
                trabajar_unidad();
                trabajo_ms[yo]++;
            }
            en_rejilla = false;
            continue;
        }
        if (!en_rejilla) {
            /* Al entrar en un modo con ráfagas, o tras perder ciclos, se
             * espera al comienzo del ciclo siguiente de la rejilla común. */
            referencia = inicio_de_ciclo(ciclo);
            xTaskDelayUntil(&referencia, ciclo);
            en_rejilla = true;
        }
        /* Ráfaga de duración fija, medida en tiempo de reloj desde que la
         * tarea empieza a ejecutarse en el ciclo, y bloqueo hasta el ciclo
         * siguiente. En turnos, con las dos listas a la vez y la misma
         * prioridad, el planificador las turna en cada tick. En corregida,
         * carga_b calcula primero y carga_a cuando aquella se bloquea. Mientras
         * las dos están bloqueadas se ejecuta la tarea inactiva del núcleo. */
        const int64_t fin_us = esp_timer_get_time() + (int64_t)cfg.rafaga_ms * 1000;
        while (esp_timer_get_time() < fin_us && modo == m) {
            trabajar_unidad();
            trabajo_ms[yo]++;
        }
        if (xTaskDelayUntil(&referencia, ciclo) == pdFALSE) {
            /* El ciclo ya había pasado: la tarea estuvo sin procesador, por
             * ejemplo carga_a durante la inanición. No se recuperan los
             * ciclos perdidos, que se ejecutarían seguidos sin dejar tiempo
             * libre: se vuelve a la rejilla común. */
            en_rejilla = false;
        }
    }
}

static void tarea_informe(void *arg)
{
    (void)arg;
    uint32_t antes[2] = { trabajo_ms[0], trabajo_ms[1] };
    TickType_t referencia = xTaskGetTickCount();
    for (;;) {
        xTaskDelayUntil(&referencia, pdMS_TO_TICKS(INFORME_MS));
        const uint32_t ahora[2] = { trabajo_ms[0], trabajo_ms[1] };
        if (modo != CARGA_PARADA) {
            /* Resta sin signo: admite que el contador dé la vuelta. */
            ESP_LOGI(TAG, "%s: carga_a +%lu ms  carga_b +%lu ms de calculo en el ultimo segundo",
                     carga_nombre_modo(modo), (unsigned long)(ahora[0] - antes[0]),
                     (unsigned long)(ahora[1] - antes[1]));
        }
        antes[0] = ahora[0];
        antes[1] = ahora[1];
    }
}

esp_err_t carga_iniciar(const carga_config_t *config)
{
    if (config == NULL || config->rafaga_ms == 0 || config->espera_ms == 0 ||
        config->prioridad_inanicion <= config->prioridad) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;

    static const char *const nombres[2] = { "carga_a", "carga_b" };
    for (int i = 0; i < 2; i++) {
        if (xTaskCreatePinnedToCore(tarea_carga, nombres[i], cfg.pila, (void *)(intptr_t)i,
                                    cfg.prioridad, &tarea[i], cfg.nucleo) != pdPASS) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (xTaskCreatePinnedToCore(tarea_informe, "informe_carga", cfg.pila_informe, NULL,
                                cfg.prioridad_informe, NULL, cfg.nucleo_informe) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "carga_a y carga_b en el nucleo %d, prioridad %u (%u en inanicion), "
                  "rafaga %lu ms y espera %lu ms",
             (int)cfg.nucleo, (unsigned)cfg.prioridad, (unsigned)cfg.prioridad_inanicion,
             (unsigned long)cfg.rafaga_ms, (unsigned long)cfg.espera_ms);
    return ESP_OK;
}

void carga_fijar_modo(carga_modo_t nuevo)
{
    if (nuevo >= CARGA_N_MODOS || tarea[1] == NULL) {
        return;
    }
    /* Primero el modo y después la prioridad. carga_b tiene la prioridad
     * alta en inanición y en corregida, y la de turnos en los demás modos. Al
     * salir de la inanición, carga_b ve el modo nuevo al terminar la unidad
     * de trabajo en curso; la prioridad puede bajar antes o después de eso,
     * según cuál de las dos tareas llegue antes. */
    modo = nuevo;
    const bool alta = (nuevo == CARGA_INANICION || nuevo == CARGA_CORREGIDA);
    vTaskPrioritySet(tarea[1], alta ? cfg.prioridad_inanicion : cfg.prioridad);
}

carga_modo_t carga_modo(void)
{
    return modo;
}

const char *carga_nombre_modo(carga_modo_t m)
{
    switch (m) {
    case CARGA_PARADA:    return "parada";
    case CARGA_TURNOS:    return "turnos";
    case CARGA_INANICION: return "inanicion";
    case CARGA_CORREGIDA: return "corregida";
    default:              return "?";
    }
}

uint32_t carga_trabajo_ms(int i)
{
    return (i == 0 || i == 1) ? trabajo_ms[i] : 0;
}
