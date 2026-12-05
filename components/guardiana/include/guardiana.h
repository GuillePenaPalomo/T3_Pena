/*
 * guardiana.h — Tarea guardiana de los sucesos (Taller 3, P4).
 *
 * La guardiana es la única tarea que escribe en la consola los sucesos del
 * sistema: cada medida del sensor y cada flanco del pulsador. Quien produce
 * un suceso no escribe nada: rellena un mensaje, lo envía por una cola y
 * sigue con lo suyo. La guardiana espera en la cola, saca los mensajes de uno
 * en uno y escribe una línea por cada uno.
 *
 * La cola copia el mensaje al enviarlo y al recibirlo, así que quien envía y
 * la guardiana no comparten memoria y no hace falta ningún cerrojo.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "esp_err.h"

typedef struct {
    uint32_t    longitud;   /* Mensajes que caben en la cola */
    UBaseType_t prioridad;
    BaseType_t  nucleo;
    uint32_t    pila;
} guardiana_config_t;

typedef enum {
    SUCESO_MEDIDA,
    SUCESO_LECTURA_FALLIDA,
    SUCESO_FLANCO,
} suceso_tipo_t;

/* El instante va primero: un int64_t se alinea a 8 bytes, y detrás de
 * campos de 4 el compilador metería relleno. */
typedef struct {
    int64_t       instante_us;    /* Cuándo OCURRIÓ el suceso, no cuándo se escribe */
    suceso_tipo_t tipo;
    uint32_t      numero;         /* Número de la medida o del flanco */
    float         temperatura_c;  /* Solo en las medidas */
} suceso_t;

/* Crea la cola y, después, la tarea. Se llama en app_main antes que los
 * módulos que envían sucesos: muestreo y pulsador. */
esp_err_t guardiana_iniciar(const guardiana_config_t *config);

/* Envía un suceso desde una tarea. Solo la llama la tarea del sensor
 * (muestreo): sus cuentas de envíos y fallidos tienen un solo escritor. */
void guardiana_enviar(const suceso_t *s);

/* Envía un suceso desde una rutina de interrupción. Recibe la variable
 * «despertada» de la rutina y se la pasa a xQueueSendFromISR(), que solo la
 * pone a pdTRUE: no la pone nunca a pdFALSE. La rutina pide el cambio de
 * tarea una sola vez, al final. Está en IRAM, como la rutina que la llama. */
void guardiana_enviar_desde_isr(const suceso_t *s, BaseType_t *despertada);

/* Escribe las cuentas: envíos y fallidos de cada origen, recibidos, longitud
 * y ocupación máxima de la cola. La llama la consola. */
void guardiana_escribir_cuentas(void);

/* Escribe o no las líneas [sensor] medida #N. Arranca escribiéndolas. Sin
 * ellas, las medidas se siguen recibiendo y contando, y las lecturas
 * fallidas y los flancos se siguen escribiendo. La llama la consola. */
void guardiana_escribir_medidas(bool si);
bool guardiana_escribe_medidas(void);
