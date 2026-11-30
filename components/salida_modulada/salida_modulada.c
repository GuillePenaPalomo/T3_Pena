/*
 * salida_modulada.c — Brillo del LED con LEDC (P3).
 *
 * LEDC es el periférico de modulación por ancho de pulso del ESP32-S3. Un
 * temporizador fija la frecuencia y la resolución, y un canal saca la señal
 * por un pin con un ciclo de trabajo. En el ESP32-S3 solo existe el modo de
 * baja velocidad.
 *
 * Una sola tarea usa LEDC. Es la forma de SEyTR_depuracion_de_tareas
 * (U3-S6), y aquí tiene dos razones más:
 *  - ledc_fade_stop() no se declara segura entre tareas en ledc.h, y para
 *    cambiar el ciclo de trabajo durante una transición hay que llamarla
 *    antes. Si dos tareas lo hicieran a la vez, sus llamadas se mezclarían.
 *  - ledc_set_duty_and_update() espera a que termine la transición en curso:
 *    toma un semáforo que la interrupción de LEDC devuelve al final de la
 *    transición (ledc.c). Si la llamara la consola durante una transición,
 *    dejaría de responder mientras dura.
 * El pulsador, la consola y la interrupción de fin de transición le piden
 * los cambios por una cola, sin esperar.
 *
 * Hardware: el LED del Taller 1, con su resistencia, entre el pin y masa. Se
 * enciende con nivel alto.
 */
#include "salida_modulada.h"

#include <inttypes.h>
#include <stdio.h>

#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/ledc.h"
#include "soc/soc_caps.h"
#include "esp_attr.h"
#include "esp_log.h"

static const char *TAG = "salida";

#define MODO_LEDC     LEDC_LOW_SPEED_MODE   /* el único del ESP32-S3 */
#define TEMPORIZADOR  LEDC_TIMER_0
#define CANAL         LEDC_CHANNEL_0
#define LONGITUD_COLA 8

typedef enum { APAGADO, BAJO, MEDIO, ALTO, TRANSICION, N_MODOS, MANUAL = N_MODOS } modo_t;
static const uint32_t PORCENTAJE[] = { 0, 10, 50, 100 };

typedef enum { SIGUIENTE, FIJAR_PORCENTAJE, FIN_TRANSICION } tipo_t;

typedef struct {
    tipo_t   tipo;
    uint32_t valor;   /* FIJAR_PORCENTAJE: porcentaje; FIN_TRANSICION: ciclo de trabajo al terminar */
} orden_t;

static salida_modulada_config_t cfg;
static QueueHandle_t ordenes;

/* Estado de la salida. Lo escribe solo la tarea «salida»; la consola lo lee
 * para escribirlo. Son palabras de 32 bits, que se leen de una vez. */
static volatile modo_t modo = APAGADO;
static volatile uint32_t ciclo_actual;
static uint32_t destino;   /* Ciclo de trabajo al que va la transición en curso */

/* Ciclo de trabajo del 100 %. La guía de LEDC admite valores de 0 a
 * 2^resolución, salvo con la resolución máxima del temporizador, 14 bits en
 * el ESP32-S3: con ella, 2^14 desborda el contador interno y el máximo es
 * 2^14 - 1. */
static uint32_t maximo(void)
{
    return (cfg.resolucion_bits >= SOC_LEDC_TIMER_BIT_WIDTH) ? (1u << cfg.resolucion_bits) - 1u
                                                             : 1u << cfg.resolucion_bits;
}

static uint32_t ciclo_de(uint32_t porcentaje)
{
    return (uint32_t)((uint64_t)maximo() * porcentaje / 100u);
}

/* LEDC llama a esta función al terminar cada transición, desde su rutina de
 * interrupción. No toca el LED: avisa a la tarea. */
static bool IRAM_ATTR fin_de_transicion(const ledc_cb_param_t *parametro, void *arg)
{
    (void)arg;
    BaseType_t despertada = pdFALSE;
    if (parametro->event == LEDC_FADE_END_EVT) {
        const orden_t orden = { .tipo = FIN_TRANSICION, .valor = parametro->duty };
        xQueueSendFromISR(ordenes, &orden, &despertada);
    }
    return despertada == pdTRUE;
}

/* Traza el fallo de una llamada a LEDC. */
static void comprobar(const char *llamada, esp_err_t err)
{
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "%s: %s", llamada, esp_err_to_name(err));
    }
}

static void empezar_transicion(uint32_t hacia)
{
    destino = hacia;
    /* Sin esperar al final: la tarea vuelve enseguida a su cola. El tiempo
     * real puede apartarse del pedido, como explica ledc.h. */
    comprobar("ledc_set_fade_time_and_start",
              ledc_set_fade_time_and_start(MODO_LEDC, CANAL, hacia, cfg.transicion_ms,
                                           LEDC_FADE_NO_WAIT));
}

static void fijar_ciclo(uint32_t ciclo)
{
    /* Una transición en curso se detiene antes de fijar un ciclo de trabajo.
     * Si no hay ninguna, no hace nada. */
    comprobar("ledc_fade_stop", ledc_fade_stop(MODO_LEDC, CANAL));
    comprobar("ledc_set_duty_and_update", ledc_set_duty_and_update(MODO_LEDC, CANAL, ciclo, 0));
    ciclo_actual = ciclo;
}

static void aplicar_modo(void)
{
    if (modo == TRANSICION) {
        /* Desde el 100 %: la primera es una bajada y la siguiente, una
         * subida, y así mientras dure el modo. */
        fijar_ciclo(maximo());
        empezar_transicion(0);
        ESP_LOGI(TAG, "modo transicion: de 100 a 0 %% y vuelta, %lu ms cada una",
                 (unsigned long)cfg.transicion_ms);
        return;
    }
    fijar_ciclo(ciclo_de(PORCENTAJE[modo]));
    ESP_LOGI(TAG, "modo %lu %%: ciclo de trabajo %lu", (unsigned long)PORCENTAJE[modo],
             (unsigned long)ciclo_actual);
}

static void tarea_salida(void *arg)
{
    (void)arg;
    orden_t orden;
    for (;;) {
        xQueueReceive(ordenes, &orden, portMAX_DELAY);
        switch (orden.tipo) {
        case SIGUIENTE:
            /* Desde el modo manual se vuelve a empezar por apagado. */
            modo = (modo == MANUAL) ? APAGADO : (modo_t)((modo + 1) % N_MODOS);
            aplicar_modo();
            break;
        case FIJAR_PORCENTAJE:
            modo = MANUAL;
            fijar_ciclo(ciclo_de(orden.valor));
            ESP_LOGI(TAG, "modo manual %lu %%: ciclo de trabajo %lu", (unsigned long)orden.valor,
                     (unsigned long)ciclo_actual);
            break;
        case FIN_TRANSICION:
            /* Un aviso atrasado, de una transición que se cortó, se ignora:
             * el ciclo de trabajo no es el destino de la transición en
             * curso. */
            if (modo == TRANSICION && orden.valor == destino) {
                ciclo_actual = destino;
                empezar_transicion(destino == 0 ? maximo() : 0);
            }
            break;
        }
    }
}

esp_err_t salida_modulada_iniciar(const salida_modulada_config_t *config)
{
    if (config == NULL || config->transicion_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;

    /* El temporizador cuenta 2^resolución niveles en cada periodo, así que
     * necesita un reloj de al menos frecuencia × 2^resolución. Si no lo hay,
     * ledc_timer_config() devuelve un error y lo escribe en el monitor. */
    const ledc_timer_config_t temporizador = {
        .speed_mode = MODO_LEDC,
        .duty_resolution = (ledc_timer_bit_t)cfg.resolucion_bits,
        .timer_num = TEMPORIZADOR,
        .freq_hz = cfg.frecuencia_hz,
        .clk_cfg = LEDC_AUTO_CLK,   /* el controlador elige un reloj que pueda darla */
    };
    esp_err_t err = ledc_timer_config(&temporizador);
    if (err != ESP_OK) {
        return err;
    }
    const ledc_channel_config_t canal = {
        .gpio_num = cfg.pin,
        .speed_mode = MODO_LEDC,
        .channel = CANAL,
        .timer_sel = TEMPORIZADOR,
        .duty = 0,                  /* apagado: estado seguro */
        .hpoint = 0,
    };
    err = ledc_channel_config(&canal);
    if (err != ESP_OK) {
        return err;
    }
    /* Una vez: instala la interrupción de LEDC que usan las transiciones y
     * las funciones seguras entre tareas, como ledc_set_duty_and_update(),
     * que sin ella devuelve error. */
    err = ledc_fade_func_install(0);
    if (err != ESP_OK) {
        return err;
    }
    ledc_cbs_t avisos = { .fade_cb = fin_de_transicion };   /* ledc_cb_register() no la toma como const */
    err = ledc_cb_register(MODO_LEDC, CANAL, &avisos, NULL);
    if (err != ESP_OK) {
        return err;
    }

    /* La cola, cuando LEDC ya está configurado. Si el módulo no arranca, se
     * queda sin cola: las peticiones devuelven ESP_ERR_INVALID_STATE y el
     * comando «led» dice que LEDC no está iniciado. Antes de esta línea no
     * puede llegar ningún aviso de fin de transición: no ha empezado
     * ninguna. */
    ordenes = xQueueCreate(LONGITUD_COLA, sizeof(orden_t));
    if (ordenes == NULL) {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreatePinnedToCore(tarea_salida, "salida", cfg.pila, NULL, cfg.prioridad, NULL,
                                cfg.nucleo) != pdPASS) {
        vQueueDelete(ordenes);
        ordenes = NULL;
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "LEDC en GPIO%d: %lu Hz, %lu bits, 100 %% = ciclo de trabajo %lu", cfg.pin,
             (unsigned long)cfg.frecuencia_hz, (unsigned long)cfg.resolucion_bits,
             (unsigned long)maximo());
    return ESP_OK;
}

static esp_err_t enviar(tipo_t tipo, uint32_t valor)
{
    if (ordenes == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    const orden_t orden = { .tipo = tipo, .valor = valor };
    return (xQueueSend(ordenes, &orden, 0) == pdTRUE) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t salida_modulada_siguiente(void)
{
    return enviar(SIGUIENTE, 0);
}

esp_err_t salida_modulada_fijar_porcentaje(uint32_t porcentaje)
{
    if (porcentaje > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    return enviar(FIJAR_PORCENTAJE, porcentaje);
}

void salida_modulada_escribir_estado(void)
{
    if (ordenes == NULL) {
        printf("led: LEDC sin iniciar\n");
        return;
    }
    const modo_t m = modo;
    if (m == TRANSICION) {
        printf("led: transicion, subiendo y bajando entre 0 y %" PRIu32, maximo());
    } else {
        if (m == MANUAL) {
            printf("led: manual");
        } else {
            printf("led: %" PRIu32 " %%", PORCENTAJE[m]);
        }
        printf(", ciclo de trabajo %" PRIu32 " (100 %% = %" PRIu32 ")", ciclo_actual, maximo());
    }
    printf(", %" PRIu32 " Hz, %" PRIu32 " bits\n", cfg.frecuencia_hz, cfg.resolucion_bits);
}
