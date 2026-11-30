/*
 * consola.c — Consola de comandos por UART.
 *
 * Componente del Taller 1. Cambio para el Taller 2: la prioridad, el núcleo
 * y la pila de la tarea los da la aplicación, que es donde se decide el
 * reparto de prioridades de todo el programa.
 *
 * Cuatro bloques, como en U2-S3: leer bytes, acumular y normalizar la
 * línea, analizar el comando y responder.
 *
 * Puerto: el de la consola del sistema (UART0), que en la ESP32-S3-DevKitC-1
 * sale por el conector USB marcado como UART. Por ahí van también las
 * trazas; el monitor de ESP-IDF envía a la placa lo que se teclea.
 */
#include "consola.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart_vfs.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "consola";

/* La velocidad de la UART del monitor, la que fija la configuración de
 * ESP-IDF: si no se reconfigura igual, el monitor deja de entenderla. */
#ifdef CONFIG_ESP_CONSOLE_UART_BAUDRATE
#define BAUDIOS_MONITOR CONFIG_ESP_CONSOLE_UART_BAUDRATE
#else
#define BAUDIOS_MONITOR 115200
#endif

#define MAX_LINEA       64      /* Caracteres por línea, sin contar el final */
#define MAX_ARGUMENTOS  4
#define TAM_BUFFER_RX   256     /* Búfer de recepción del controlador        */

static uart_port_t puerto;
static const consola_comando_t *tabla;
static size_t n_tabla;

static void escribir(const char *s)
{
    uart_write_bytes(puerto, s, strlen(s));
}

/* Quita los espacios del principio y del final, en el sitio. */
static char *recortar(char *s)
{
    while (isspace((unsigned char)*s)) {
        s++;
    }
    char *fin = s + strlen(s);
    while (fin > s && isspace((unsigned char)fin[-1])) {
        *--fin = '\0';
    }
    return s;
}

/* Análisis del comando: partir en palabras y buscar en la tabla. */
static void ejecutar(char *linea)
{
    char *argv[MAX_ARGUMENTOS + 1];
    int argc = 0;
    char *resto = NULL;

    for (char *p = strtok_r(linea, " \t", &resto); p != NULL; p = strtok_r(NULL, " \t", &resto)) {
        if (argc == MAX_ARGUMENTOS + 1) {
            printf("demasiados argumentos (maximo %d)\n", MAX_ARGUMENTOS);
            return;
        }
        argv[argc++] = p;
    }
    if (argc == 0) {
        return;     /* Línea vacía o solo espacios: no se hace nada. */
    }

    for (size_t i = 0; i < n_tabla; i++) {
        if (strcmp(argv[0], tabla[i].nombre) == 0) {
            tabla[i].funcion(argc, argv);
            return;
        }
    }
    /* Responder siempre: un silencio parece una avería. */
    printf("comando desconocido: '%s'. Escribe 'ayuda'.\n", argv[0]);
}

static void tarea_consola(void *arg)
{
    (void)arg;
    char linea[MAX_LINEA + 1];
    size_t largo = 0;
    bool desbordada = false;
    bool tras_cr = false;   /* El carácter anterior fue un retorno de carro */

    escribir("\r\nConsola lista. Escribe 'ayuda' y pulsa Intro.\r\n> ");

    for (;;) {
        uint8_t b;
        /* Leer: los caracteres llegan de uno en uno y cuando quieren. */
        if (uart_read_bytes(puerto, &b, 1, portMAX_DELAY) != 1) {
            continue;
        }

        /* Fin de línea: retorno de carro, salto de línea o los dos. El LF
         * que llega justo detrás de un CR es el mismo fin de línea y se
         * ignora: así da igual cómo termine las líneas el terminal. */
        if (b == '\n' && tras_cr) {
            tras_cr = false;
            continue;
        }
        tras_cr = (b == '\r');
        if (b == '\r' || b == '\n') {
            escribir("\r\n");
            if (desbordada) {
                printf("linea demasiado larga (maximo %d caracteres): descartada\n", MAX_LINEA);
            } else {
                linea[largo] = '\0';
                ejecutar(recortar(linea));
            }
            largo = 0;
            desbordada = false;
            escribir("> ");
            continue;
        }

        /* Retroceso, para poder corregir lo tecleado. */
        if (b == '\b' || b == 0x7F) {
            if (largo > 0 && !desbordada) {
                largo--;
                escribir("\b \b");
            }
            continue;
        }

        if (!isprint(b)) {
            continue;   /* Otros caracteres de control, fuera. */
        }

        /* Acumular con límite: lo que sobra se descarta y la línea entera
         * se da por inválida, en vez de ejecutar un comando cortado. */
        if (largo < MAX_LINEA) {
            linea[largo++] = (char)b;
            uart_write_bytes(puerto, (const char *)&b, 1);   /* Eco */
        } else {
            desbordada = true;
        }
    }
}

esp_err_t consola_iniciar(const consola_config_t *config)
{
    if (config == NULL || config->tabla == NULL || config->n_comandos == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    puerto = config->puerto;
    tabla = config->tabla;
    n_tabla = config->n_comandos;

    /* Mismos parámetros de línea que la consola del sistema, 8N1 a la
     * velocidad del monitor, para que siga leyendo las trazas sin cambiar
     * nada. */
    const uart_config_t cfg = {
        .baud_rate = BAUDIOS_MONITOR,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    /* Lo que ya se ha escrito tiene que salir antes de reconfigurar la UART
     * que lo transmite. Si no, se pierde el final de las trazas de arranque. */
    fflush(stdout);
    fsync(fileno(stdout));

    /* Instalar el controlador con su búfer de recepción, aplicar la
     * configuración y dejar los pines como están, porque son los de la
     * consola del sistema. */
    esp_err_t err = uart_driver_install(puerto, TAM_BUFFER_RX, 0, 0, NULL, 0);
    if (err == ESP_OK) {
        err = uart_param_config(puerto, &cfg);
    }
    if (err == ESP_OK) {
        err = uart_set_pin(puerto, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE,
                           UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    }
    if (err != ESP_OK) {
        return err;
    }
    /* A partir de aquí printf() y las trazas también pasan por el
     * controlador, que ordena las escrituras de las distintas tareas. */
    uart_vfs_dev_use_driver(puerto);

    if (xTaskCreatePinnedToCore(tarea_consola, "consola", config->pila, NULL, config->prioridad,
                                NULL, config->nucleo) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "consola en UART%d, %u comandos", puerto, (unsigned)n_tabla);
    return ESP_OK;
}

void consola_listar_comandos(void)
{
    for (size_t i = 0; i < n_tabla; i++) {
        printf("  %-15s %-26s %s\n", tabla[i].nombre, tabla[i].sintaxis, tabla[i].ayuda);
    }
}
