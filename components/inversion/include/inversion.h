/*
 * inversion.h — Prueba de inversión de prioridad (Taller 3, P2).
 *
 * Tres tareas fijadas a un mismo núcleo, con prioridad baja, media y alta.
 * La baja y la alta comparten un recurso de prueba protegido por un cerrojo,
 * un semáforo binario o un mutex, que se elige en cada prueba. La media no lo
 * usa: solo calcula. La prueba mide cuánto espera la tarea de prioridad alta
 * el cerrojo y con qué prioridad se ejecuta la baja mientras lo tiene.
 *
 * Las tres tareas existen desde el arranque y esperan un aviso. La consola
 * lanza cada prueba con inversion_probar() y escribe el resultado.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "esp_err.h"

/* Límite de cada duración. Mientras dura la prueba no se ejecuta la tarea
 * inactiva del núcleo, y el watchdog de tareas avisa a los 5 s. */
#define INVERSION_DURACION_MAX_MS 500

typedef enum {
    INVERSION_SEMAFORO,
    INVERSION_MUTEX,
} inversion_cerrojo_t;

typedef struct {
    BaseType_t  nucleo;         /* El mismo para las tres             */
    UBaseType_t prio_baja;
    UBaseType_t prio_media;
    UBaseType_t prio_alta;
    uint32_t    pila;           /* Bytes, la misma para las tres      */
} inversion_config_t;

typedef struct {
    inversion_cerrojo_t cerrojo;
    uint32_t    trabajo_baja_ms;      /* Con el cerrojo tomado          */
    uint32_t    calculo_media_ms;
    UBaseType_t prio_baja_durante;    /* Mientras la alta espera        */
    UBaseType_t prio_baja_despues;    /* Después de devolver el cerrojo */
    bool        plazo_vencido;        /* La alta no llegó a tomarlo     */
    int64_t     espera_alta_us;       /* Desde que la alta pide el cerrojo hasta que lo toma */
    int64_t     baja_con_cerrojo_us;  /* Cuánto tuvo la baja el cerrojo */
    int64_t     media_inicio_us;      /* Contados desde que la alta     */
    int64_t     media_fin_us;         /* pidió el cerrojo               */
} inversion_resultado_t;

/* Crea los dos cerrojos y después las tres tareas. */
esp_err_t inversion_iniciar(const inversion_config_t *config);

/* Lanza una prueba y espera a que terminen las tres tareas. Bloquea a quien
 * la llama, la consola, durante la prueba. Devuelve ESP_ERR_INVALID_ARG si
 * una duración es 0 o pasa del máximo, ESP_ERR_INVALID_STATE si no se ha
 * iniciado o la prueba anterior no terminó, y ESP_ERR_TIMEOUT si esta no
 * termina a tiempo. */
esp_err_t inversion_probar(inversion_cerrojo_t cerrojo, uint32_t trabajo_baja_ms,
                           uint32_t calculo_media_ms, inversion_resultado_t *resultado);

const char *inversion_nombre_cerrojo(inversion_cerrojo_t cerrojo);
