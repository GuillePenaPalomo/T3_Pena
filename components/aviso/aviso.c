/*
 * aviso.c — Tarea de aviso por umbral de temperatura (P1).
 *
 * Periodo de 97 ms. Es primo, así que no comparte divisores con los
 * 1000 ms del sensor: cada lectura cae en un punto distinto de su ciclo y,
 * a lo largo de un minuto, recorre también los instantes en que el sensor
 * está escribiendo. Es lo que hace falta para ver lecturas mezcladas cuando
 * se quita el mutex.
 *
 * Solo avisa una vez por cruce, y solo con medidas nuevas: el número de la
 * medida dice si ya se procesó. Con histéresis, para que el ruido del sensor
 * con la temperatura justo en el umbral no dé un aviso por segundo.
 */
#include "aviso.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "registro.h"

static const char *TAG = "aviso";

/* Para bajar, la temperatura tiene que quedar 0,2 °C por debajo del umbral. */
#define HISTERESIS_C    0.2f

static aviso_config_t cfg;

static void tarea_aviso(void *arg)
{
    (void)arg;
    const TickType_t periodo = pdMS_TO_TICKS(cfg.periodo_ms);
    const float umbral_c = cfg.umbral_decimas_c / 10.0f;
    uint32_t ultima = 0;        /* Número de la última medida procesada */
    bool con_estado = false;    /* Ya se sabe a qué lado del umbral está */
    bool encima = false;

    TickType_t referencia = xTaskGetTickCount();
    for (;;) {
        xTaskDelayUntil(&referencia, periodo);

        /* Sin el mutex: registro_leer() lo toma, copia y lo suelta. Si vence
         * el plazo o aún no hay medidas, se reintenta en la vuelta siguiente. */
        registro_t r;
        if (registro_leer(&r) != ESP_OK) {
            continue;
        }
        if (r.temperatura_c.numero == ultima) {
            continue;           /* La misma medida que la vuelta anterior */
        }
        ultima = r.temperatura_c.numero;
        const float t = r.temperatura_c.valor;

        if (!con_estado) {
            con_estado = true;
            encima = (t >= umbral_c);
            ESP_LOGI(TAG, "%.2f C, %s del umbral de %.1f C", t,
                     encima ? "por encima" : "por debajo", umbral_c);
        } else if (!encima && t >= umbral_c) {
            encima = true;
            ESP_LOGW(TAG, "sube de %.1f C: %.2f C (medida #%lu)", umbral_c, t,
                     (unsigned long)ultima);
        } else if (encima && t < umbral_c - HISTERESIS_C) {
            encima = false;
            ESP_LOGI(TAG, "baja de %.1f C: %.2f C (medida #%lu)", umbral_c, t,
                     (unsigned long)ultima);
        }
    }
}

esp_err_t aviso_iniciar(const aviso_config_t *config)
{
    if (config == NULL || pdMS_TO_TICKS(config->periodo_ms) == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Se copia: «config» puede apuntar a una variable de app_main. */
    cfg = *config;
    if (xTaskCreatePinnedToCore(tarea_aviso, "aviso", cfg.pila, NULL, cfg.prioridad,
                                NULL, cfg.nucleo) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "periodo %lu ms, umbral %.1f C",
             (unsigned long)cfg.periodo_ms, cfg.umbral_decimas_c / 10.0f);
    return ESP_OK;
}
