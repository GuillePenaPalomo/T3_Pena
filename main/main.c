/*
 * main.c — Taller 2 · FreeRTOS: tareas, prioridades y temporización.
 *
 * Código de referencia. Integra las cuatro prácticas del taller, cada una en
 * su componente: la carga de P1, la tarea periódica del sensor de P2, la
 * salida modulada con el pulsador de P3 y los temporizadores de P4, con la
 * consola del Taller 1 para mandarlo todo. Este fichero solo inicializa y
 * arranca. Los pines están en pines.h y las prioridades, núcleos y pilas,
 * en tareas.h.
 *
 * Hardware: el del Taller 1, ESP32-S3-DevKitC-1, LED con resistencia,
 * pulsador con su resistencia de pull-up externa y módulo BME280. Montaje en
 * el README.
 */
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "sdkconfig.h"

#include "pines.h"
#include "tareas.h"
#include "comandos.h"
#include "consola.h"
#include "pulsador.h"
#include "sensor_bme280.h"
#include "carga.h"
#include "muestreo.h"
#include "salida_modulada.h"
#include "temporizadores.h"

static const char *TAG = "main";

/* Registra el resultado de cada inicialización. Un módulo que falla no
 * impide arrancar a los demás: así se puede seguir trabajando con lo que
 * funciona y la traza dice qué ha fallado. */
static esp_err_t comprobar(const char *modulo, esp_err_t err)
{
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "%s: en marcha", modulo);
    } else {
        ESP_LOGE(TAG, "%s: no arranca (%s)", modulo, esp_err_to_name(err));
    }
    return err;
}

/* La llama la tarea del pulsador en cada pulsación válida: pide a la tarea
 * de la salida que pase al modo siguiente. No se bloquea. */
static void al_pulsar(void *arg)
{
    (void)arg;
    const esp_err_t err = salida_modulada_siguiente();
    if (err == ESP_ERR_TIMEOUT) {
        ESP_LOGW(TAG, "la cola de la salida esta llena: se pierde la pulsacion");
    } else if (err != ESP_OK) {
        ESP_LOGW(TAG, "la salida modulada no esta en marcha: se ignora la pulsacion");
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Taller 2 - FreeRTOS: tareas, prioridades y temporizacion. Tick a %d Hz",
             configTICK_RATE_HZ);
    if (configTICK_RATE_HZ != 1000) {
        /* sdkconfig.defaults pide 1000 Hz. Si no se aplicó, las esperas se
         * redondean a múltiplos de 10 ms y P2 y P4 no miden lo previsto
         * (T2_0_Sesion_de_preparacion). */
        ESP_LOGW(TAG, "el tick no esta a 1000 Hz: vuelve a fijar el destino para aplicar "
                      "sdkconfig.defaults");
    }

    /* P1. La carga arranca parada: P2 y P4 miden primero sin ella. */
    const carga_config_t carga = {
        .nucleo = NUCLEO_CARGA_TAREAS,
        .prioridad = PRIO_CARGA,
        .prioridad_inanicion = PRIO_CARGA_INANICION,
        .pila = PILA_CARGA,
        .rafaga_ms = CONFIG_T2_CARGA_RAFAGA_MS,
        .espera_ms = CONFIG_T2_CARGA_ESPERA_MS,
        .nucleo_informe = NUCLEO_INFORME_CARGA,
        .prioridad_informe = PRIO_INFORME_CARGA,
        .pila_informe = PILA_INFORME_CARGA,
    };
    comprobar("carga", carga_iniciar(&carga));

    /* P2. Si el sensor no responde, la tarea periódica arranca igual y mide
     * su periodo sin leer nada. */
    const sensor_bme280_config_t sensor = {
        .sda = PIN_I2C_SDA,
        .scl = PIN_I2C_SCL,
    };
    const bool con_sensor = (comprobar("sensor_bme280", sensor_bme280_iniciar(&sensor)) == ESP_OK);
    const muestreo_config_t muestreo = {
        .periodo_ms = CONFIG_T2_PERIODO_SENSOR_MS,
        .intervalos = CONFIG_T2_INTERVALOS_POR_RESUMEN,
        .con_sensor = con_sensor,
        .nucleo = NUCLEO_MUESTREO,
        .prioridad = PRIO_MUESTREO,
        .pila = PILA_MUESTREO,
    };
    comprobar("muestreo", muestreo_iniciar(&muestreo));

    /* P3. La salida antes que el pulsador, que le manda las pulsaciones. */
    const salida_modulada_config_t salida = {
        .pin = PIN_LED,
        .frecuencia_hz = CONFIG_T2_LEDC_FRECUENCIA_HZ,
        .resolucion_bits = CONFIG_T2_LEDC_RESOLUCION_BITS,
        .transicion_ms = CONFIG_T2_TRANSICION_MS,
        .nucleo = NUCLEO_SALIDA,
        .prioridad = PRIO_SALIDA,
        .pila = PILA_SALIDA,
    };
    comprobar("salida_modulada", salida_modulada_iniciar(&salida));

    const pulsador_config_t pulsador = {
        .pin = PIN_PULSADOR,
        .guarda_ms = CONFIG_T2_VENTANA_ANTIRREBOTE_MS,
        .confirmacion_ms = CONFIG_T2_CONFIRMACION_MS,
#ifdef CONFIG_T2_TRAZAR_FLANCOS
        .trazar_flancos = true,
#else
        .trazar_flancos = false,
#endif
        .al_pulsar = al_pulsar,
        .arg = NULL,
        .prioridad = PRIO_PULSADOR,
        .nucleo = NUCLEO_PULSADOR,
        .pila = PILA_PULSADOR,
    };
    comprobar("pulsador", pulsador_iniciar(&pulsador));

    /* P4. */
    const temporizadores_config_t temporizadores = {
        .periodo_ms = CONFIG_T2_PERIODO_TEMPORIZADORES_MS,
        .intervalos = CONFIG_T2_INTERVALOS_POR_RESUMEN,
        .nucleo_medida = NUCLEO_MEDIDA_TEMPO,
        .prioridad_medida = PRIO_MEDIDA_TEMPO,
        .pila_medida = PILA_MEDIDA_TEMPO,
    };
    comprobar("temporizadores", temporizadores_iniciar(&temporizadores));

    /* La consola, la última, como en el Taller 1: las trazas de arranque
     * salen antes de que la consola tome la UART y escriba su indicador. */
    const consola_config_t consola = {
        .puerto = UART_NUM_0,
        .tabla = comandos_taller,
        .n_comandos = comandos_taller_n,
        .prioridad = PRIO_CONSOLA,
        .nucleo = NUCLEO_CONSOLA,
        .pila = PILA_CONSOLA,
    };
    comprobar("consola", consola_iniciar(&consola));

    /* app_main termina aquí; las tareas de los módulos siguen. */
}
