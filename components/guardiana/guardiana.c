/*
 * guardiana.c — Tarea guardiana de los sucesos (Taller 3, P4).
 *
 * La tarea espera en la cola sin plazo, saca cada mensaje, mide la ocupación
 * y escribe una línea por suceso.
 *
 * La ocupación se mide justo después de recibir: lo que queda en la cola más
 * el mensaje que se acaba de sacar. Como solo la guardiana saca mensajes,
 * entre dos recepciones la cola solo puede crecer, y su valor más alto es el
 * de justo antes de sacar. Si se midiera antes de bloquearse, se quedaría
 * corta cuando llegan varios mensajes mientras la guardiana despierta.
 */
#include "guardiana.h"

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_attr.h"
#include "esp_log.h"

static const char *TAG = "guardiana";

static guardiana_config_t cfg;
static QueueHandle_t cola;

/*
 * Cuentas. Cada una tiene un solo escritor, y la consola solo las lee. Son
 * palabras de 32 bits: cada lectura y cada escritura es una sola
 * instrucción, así que no hace falta ningún cerrojo.
 *  - envios_sensor, fallidos_sensor: solo la tarea del sensor (muestreo),
 *    la única que llama a guardiana_enviar().
 *  - envios_isr, fallidos_isr: solo la rutina del pulsador, la única que
 *    llama a guardiana_enviar_desde_isr().
 *  - recibidos, ocupacion_max: solo la guardiana.
 */
static volatile uint32_t envios_sensor;
static volatile uint32_t fallidos_sensor;
static volatile uint32_t envios_isr;
static volatile uint32_t fallidos_isr;
static volatile uint32_t recibidos;
static volatile uint32_t ocupacion_max;

/* Si se escriben las líneas de las medidas. Lo escribe solo la consola y lo
 * lee la guardiana: un solo escritor, un bool que se lee de una vez. Las
 * medidas se siguen recibiendo y contando aunque no se escriban. */
static volatile bool escribir_medidas = true;

void guardiana_escribir_medidas(bool si)
{
    escribir_medidas = si;
}

bool guardiana_escribe_medidas(void)
{
    return escribir_medidas;
}

/*
 * Política de cola llena, por origen. Los dos descartan el mensaje nuevo y
 * lo cuentan como fallido:
 *  - La tarea del sensor envía con plazo 0. Podría esperar, pero tiene un
 *    periodo de 1000 ms que cumplir, y la medida ya está en el registro de
 *    P1: si el mensaje no cabe, solo se pierde la línea, no el dato.
 *  - La rutina no puede esperar.
 */
void guardiana_enviar(const suceso_t *s)
{
    envios_sensor++;
    if (cola == NULL || xQueueSend(cola, s, 0) != pdTRUE) {
        fallidos_sensor++;
    }
}

void IRAM_ATTR guardiana_enviar_desde_isr(const suceso_t *s, BaseType_t *despertada)
{
    envios_isr++;
    /* «despertada» es la variable de la rutina: xQueueSendFromISR() solo la
     * pone a pdTRUE si despierta a una tarea de más prioridad. Aquí no se
     * toca. */
    if (cola == NULL || xQueueSendFromISR(cola, s, despertada) != pdTRUE) {
        fallidos_isr++;
    }
}

void guardiana_escribir_cuentas(void)
{
    /* Cada cuenta se lee una vez: el que escribe puede cambiarla entre dos
     * lecturas. */
    const uint32_t es = envios_sensor, fs = fallidos_sensor;
    const uint32_t ei = envios_isr, fi = fallidos_isr;
    const uint32_t r = recibidos, om = ocupacion_max;
    const uint32_t en_cola = (cola != NULL) ? (uint32_t)uxQueueMessagesWaiting(cola) : 0;

    printf("cola de sucesos: longitud %lu, ocupacion maxima %lu, ahora %lu\n",
           (unsigned long)cfg.longitud, (unsigned long)om, (unsigned long)en_cola);
    printf("  sensor:  %lu envios, %lu fallidos\n", (unsigned long)es, (unsigned long)fs);
    printf("  rutina:  %lu envios, %lu fallidos\n", (unsigned long)ei, (unsigned long)fi);
    printf("  guardiana: %lu recibidos\n", (unsigned long)r);
    printf("  comprobacion: envios - fallidos = %lu; recibidos + en cola = %lu\n",
           (unsigned long)((es - fs) + (ei - fi)), (unsigned long)(r + en_cola));
}

static void tarea_guardiana(void *arg)
{
    (void)arg;
    for (;;) {
        suceso_t s;
        xQueueReceive(cola, &s, portMAX_DELAY);    /* Sin plazo: no tiene otra cosa que hacer */

        /* Ocupación: lo que queda en la cola más el mensaje que se acaba de
         * sacar. Sin pasar de la longitud: entre la recepción y la consulta
         * puede haber entrado otro. */
        uint32_t ocupacion = (uint32_t)uxQueueMessagesWaiting(cola) + 1;
        if (ocupacion > cfg.longitud) {
            ocupacion = cfg.longitud;
        }
        if (ocupacion > ocupacion_max) {
            ocupacion_max = ocupacion;
        }
        recibidos++;

        /* El instante, en segundos con seis decimales, sin coma flotante. */
        const long long seg = (long long)(s.instante_us / 1000000);
        const long long us = (long long)(s.instante_us % 1000000);

        switch (s.tipo) {
        case SUCESO_MEDIDA:
            if (escribir_medidas) {
                printf("[sensor]   medida #%lu  t=%lld,%06lld s  T=%.2f C\n",
                       (unsigned long)s.numero, seg, us, s.temperatura_c);
            }
            break;
        case SUCESO_LECTURA_FALLIDA:
            printf("[sensor]   lectura fallida #%lu  t=%lld,%06lld s\n",
                   (unsigned long)s.numero, seg, us);
            break;
        case SUCESO_FLANCO:
            printf("[pulsador] flanco #%lu  t=%lld,%06lld s\n",
                   (unsigned long)s.numero, seg, us);
            break;
        default:
            printf("[guardiana] suceso desconocido (%d)\n", (int)s.tipo);
            break;
        }
    }
}

esp_err_t guardiana_iniciar(const guardiana_config_t *config)
{
    /* Una cola de longitud 0 no existe: xQueueCreate() lo comprueba con un
     * configASSERT y reiniciaría la placa. */
    if (config == NULL || config->longitud == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Se copia: «config» puede apuntar a una variable de app_main. */
    cfg = *config;

    /* Primero la cola, guardada en su variable, y después la tarea: una tarea
     * recién creada puede empezar a ejecutarse dentro de la propia llamada de
     * creación, y si la cola aún fuera NULL, xQueueReceive() reiniciaría la
     * placa. */
    cola = xQueueCreate(cfg.longitud, sizeof(suceso_t));
    if (cola == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreatePinnedToCore(tarea_guardiana, "guardiana", cfg.pila, NULL, cfg.prioridad,
                                NULL, cfg.nucleo) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "cola de %lu sucesos de %u bytes; tarea en el nucleo %d, prioridad %u",
             (unsigned long)cfg.longitud, (unsigned)sizeof(suceso_t), (int)cfg.nucleo,
             (unsigned)cfg.prioridad);
    return ESP_OK;
}
