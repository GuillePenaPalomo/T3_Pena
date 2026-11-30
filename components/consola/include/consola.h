/*
 * consola.h — Consola de comandos por UART.
 *
 * El componente no sabe nada de LED ni de sensores: lee líneas, las parte
 * en comando y argumentos, y busca el comando en una tabla que le da la
 * aplicación. Así la consola sirve igual para el proyecto final, con otra
 * tabla.
 */
#pragma once

#include <stddef.h>
#include "esp_err.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"

/* Firma de un comando: recibe la línea ya partida, como main(). */
typedef int (*consola_funcion_t)(int argc, char **argv);

typedef struct {
    const char *nombre;         /* Lo que se teclea          */
    const char *sintaxis;       /* Para la ayuda: argumentos */
    const char *ayuda;          /* Una línea de descripción  */
    consola_funcion_t funcion;
} consola_comando_t;

typedef struct {
    uart_port_t puerto;                 /* El de la consola del sistema     */
    const consola_comando_t *tabla;     /* Tiene que vivir mientras viva el programa */
    size_t n_comandos;
    UBaseType_t prioridad;
    BaseType_t nucleo;                  /* tskNO_AFFINITY: sin afinidad     */
    uint32_t pila;                      /* Bytes                            */
} consola_config_t;

/*
 * Arranca la consola sobre un puerto UART ya existente —aquí, el de la
 * consola del sistema, que es el del monitor— con la tabla de comandos
 * dada.
 */
esp_err_t consola_iniciar(const consola_config_t *cfg);

/* Escribe la lista de comandos de la tabla. Pensada para el comando de
 * ayuda de la aplicación. */
void consola_listar_comandos(void);
