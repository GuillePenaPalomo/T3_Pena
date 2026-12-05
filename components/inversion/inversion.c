/*
 * inversion.c — Prueba de inversión de prioridad (Taller 3, P2).
 *
 * El orden de cada prueba lo encadenan los avisos, notificaciones de tarea,
 * y no depende de ningún tiempo (guion, 6.2 paso 4):
 *
 *  1. La consola escribe los parámetros y avisa a la baja. Las tareas leen los
 *     parámetros después de recibir su aviso, y así leen lo que la consola acaba
 *     de escribir.
 *  2. La baja toma el cerrojo y avisa a la alta. Como la alta tiene más prioridad
 *     y está en el mismo núcleo: anota el instante pide el cerrojo y se bloquea.
 *  3. La baja lee su prioridad con uxTaskPriorityGet(NULL), que da prioridad del momento.
 *       - Con el semáforo, la baja sigue con su prioridad. La media
 *         se ejecuta en ese momento y hace todo su cálculo antes de
 *         que la baja pueda seguir. La alta espera también ese cálculo (inversión de prioridad).
 *       - Con el mutex, la baja tiene la prioridad de la alta: sigue la tarea de
 *         prioridad baja, termina y devuelve el cerrojo. La media espera (herencia de prioridad).
 *  4. La baja hace su trabajo, devuelve el cerrojo y vuelve a leer su
 *     prioridad. La alta toma el cerrojo y anota su espera. La media calcula
 *     y anota cuándo empieza y cuándo termina.
 *  5. Cada una avisa a la consola al terminar.
 *
 * El trabajo de la baja y el cálculo de la media son tiempo de procesador
 * propio (carga_trabajar_ms): lo que las interrumpen otras tareas se suma a
 * su duración. Por eso, con el semáforo, la baja tarda en soltar el cerrojo
 * su trabajo más el cálculo de la media.
 *
 * Durante la prueba nadie escribe trazas: escribir toma cerrojos de la
 * consola y alargaría lo que se mide. Las tareas solo anotan.
 */
#include "inversion.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "carga.h"

static const char *TAG = "inversion";

/* Margen del plazo de la alta sobre el trabajo de la baja más el cálculo de
 * la media, y de la consola sobre el de la alta. */
#define MARGEN_ALTA_MS     100
#define MARGEN_CONSOLA_MS  1000

static inversion_config_t cfg;

static SemaphoreHandle_t semaforo;      /* Cerrojo 1: semáforo binario   */
static SemaphoreHandle_t mutex;         /* Cerrojo 2: mutex, con herencia */
static SemaphoreHandle_t fin;           /* Contador: cada tarea lo da al terminar */
static TaskHandle_t baja, media, alta;

/* Parámetros de la prueba en curso. Los escribe la consola antes de avisar
 * a la baja, y las tareas los leen después de su aviso: el aviso ordena los
 * accesos. */
static struct {
    SemaphoreHandle_t cerrojo;
    uint32_t trabajo_baja_ms;
    uint32_t calculo_media_ms;
} prueba;

/* Resultado. Cada campo tiene un solo escritor (baja, media o alta), y la
 * consola lo lee después de tomar «fin» tres veces. */
static inversion_resultado_t res;

/* Instante en que la alta pide el cerrojo. Lo escribe la alta antes de que
 * la baja avise a la media, y la media lo lee después. */
static int64_t t_pide_us;

/* Avisos de «fin» que la consola aún no ha recogido. Solo lo usa la consola. */
static int pendientes;

static void tarea_baja(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        SemaphoreHandle_t cerrojo = prueba.cerrojo;
        const uint32_t trabajo = prueba.trabajo_baja_ms;

        /* Está libre: nadie más lo usa entre pruebas. */
        xSemaphoreTake(cerrojo, portMAX_DELAY);
        const int64_t t_toma = esp_timer_get_time();

        /* La alta se ejecuta aquí mismo y se bloquea en el cerrojo. */
        xTaskNotifyGive(alta);

        /* Con el mutex, ya hereda de la alta. */
        res.prio_baja_durante = uxTaskPriorityGet(NULL);

        /* Con el semáforo, la media se ejecuta aquí mismo. */
        xTaskNotifyGive(media);

        carga_trabajar_ms(trabajo);             /* El uso del recurso */

        /* El instante, antes de devolver: al devolverlo, la alta y quizá la
         * media se ejecutan antes de que la baja pueda seguir. */
        res.baja_con_cerrojo_us = esp_timer_get_time() - t_toma;
        xSemaphoreGive(cerrojo);

        res.prio_baja_despues = uxTaskPriorityGet(NULL);
        xSemaphoreGive(fin);
    }
}

static void tarea_media(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const uint32_t calculo = prueba.calculo_media_ms;

        res.media_inicio_us = esp_timer_get_time() - t_pide_us;
        carga_trabajar_ms(calculo);             /* No usa el recurso */
        res.media_fin_us = esp_timer_get_time() - t_pide_us;

        xSemaphoreGive(fin);
    }
}

static void tarea_alta(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        SemaphoreHandle_t cerrojo = prueba.cerrojo;
        const TickType_t plazo = pdMS_TO_TICKS(prueba.trabajo_baja_ms +
                                               prueba.calculo_media_ms + MARGEN_ALTA_MS);

        t_pide_us = esp_timer_get_time();
        if (xSemaphoreTake(cerrojo, plazo) == pdTRUE) {
            res.espera_alta_us = esp_timer_get_time() - t_pide_us;
            res.plazo_vencido = false;
            /* El uso del recurso de la alta es momentáneo: se devuelve. */
            xSemaphoreGive(cerrojo);
        } else {
            /* No se ha tomado: no se devuelve. */
            res.espera_alta_us = esp_timer_get_time() - t_pide_us;
            res.plazo_vencido = true;
        }
        xSemaphoreGive(fin);
    }
}

esp_err_t inversion_iniciar(const inversion_config_t *config)
{
    if (config == NULL || !(config->prio_baja < config->prio_media &&
                            config->prio_media < config->prio_alta)) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;

    /* Primero los cerrojos y el aviso de fin, después las tareas que los
     * usan. El semáforo binario se crea no disponible: se da una vez. */
    semaforo = xSemaphoreCreateBinary();
    mutex = xSemaphoreCreateMutex();
    fin = xSemaphoreCreateCounting(3, 0);
    if (semaforo == NULL || mutex == NULL || fin == NULL) {
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(semaforo);

    if (xTaskCreatePinnedToCore(tarea_baja, "inv_baja", cfg.pila, NULL, cfg.prio_baja,
                                &baja, cfg.nucleo) != pdPASS ||
        xTaskCreatePinnedToCore(tarea_media, "inv_media", cfg.pila, NULL, cfg.prio_media,
                                &media, cfg.nucleo) != pdPASS ||
        xTaskCreatePinnedToCore(tarea_alta, "inv_alta", cfg.pila, NULL, cfg.prio_alta,
                                &alta, cfg.nucleo) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "inv_baja, inv_media e inv_alta en el nucleo %d, prioridades %u, %u y %u",
             (int)cfg.nucleo, (unsigned)cfg.prio_baja, (unsigned)cfg.prio_media,
             (unsigned)cfg.prio_alta);
    return ESP_OK;
}

esp_err_t inversion_probar(inversion_cerrojo_t cerrojo, uint32_t trabajo_baja_ms,
                           uint32_t calculo_media_ms, inversion_resultado_t *resultado)
{
    if (resultado == NULL || trabajo_baja_ms == 0 || calculo_media_ms == 0 ||
        trabajo_baja_ms > INVERSION_DURACION_MAX_MS ||
        calculo_media_ms > INVERSION_DURACION_MAX_MS ||
        (cerrojo != INVERSION_SEMAFORO && cerrojo != INVERSION_MUTEX)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (baja == NULL || media == NULL || alta == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Si la prueba anterior no terminó a tiempo, se recogen los avisos que
     * hayan llegado después. Si falta alguno, aún hay una tarea en marcha. */
    while (pendientes > 0 && xSemaphoreTake(fin, 0) == pdTRUE) {
        pendientes--;
    }
    if (pendientes > 0) {
        return ESP_ERR_INVALID_STATE;
    }

    prueba.cerrojo = (cerrojo == INVERSION_MUTEX) ? mutex : semaforo;
    prueba.trabajo_baja_ms = trabajo_baja_ms;
    prueba.calculo_media_ms = calculo_media_ms;
    res = (inversion_resultado_t){
        .cerrojo = cerrojo,
        .trabajo_baja_ms = trabajo_baja_ms,
        .calculo_media_ms = calculo_media_ms,
    };

    pendientes = 3;
    xTaskNotifyGive(baja);

    const TickType_t plazo = pdMS_TO_TICKS(trabajo_baja_ms + calculo_media_ms +
                                           MARGEN_ALTA_MS + MARGEN_CONSOLA_MS);
    while (pendientes > 0 && xSemaphoreTake(fin, plazo) == pdTRUE) {
        pendientes--;
    }
    if (pendientes > 0) {
        return ESP_ERR_TIMEOUT;
    }
    *resultado = res;
    return ESP_OK;
}

const char *inversion_nombre_cerrojo(inversion_cerrojo_t cerrojo)
{
    return (cerrojo == INVERSION_MUTEX) ? "mutex" : "semaforo binario";
}
