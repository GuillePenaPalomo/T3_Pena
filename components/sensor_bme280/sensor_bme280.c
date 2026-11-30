/*
 * sensor_bme280.c — Lectura del BME280 por I2C.
 *
 * Componente del Taller 1. Cambios para el Taller 2: no crea tarea ni tiene
 * período; la medida se pide con sensor_bme280_medir() desde la tarea
 * periódica de P2, y no deja una traza por medida, que alteraría el tiempo
 * que se mide allí.
 *
 * Hardware: módulo BME280 alimentado a 3V3, con masa común con la placa y
 * con las resistencias de pull-up del bus ya incorporadas en el módulo.
 *
 * Orden de trabajo, el mismo que pide el guion: primero se comprueba que
 * el dispositivo responde en el bus, después se lee su identificación, y
 * solo entonces se configura y se mide. Registros y valores, de la hoja de
 * datos de Bosch Sensortec.
 */
#include "sensor_bme280.h"
#include "bme280_compensacion.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <math.h>

static const char *TAG = "bme280";

/* Registros */
#define REG_CALIB_00    0x88    /* 26 bytes: T1..P9, H1          */
#define REG_ID          0xD0
#define REG_RESET       0xE0
#define REG_CALIB_26    0xE1    /* 7 bytes: H2..H6               */
#define REG_CTRL_HUM    0xF2
#define REG_STATUS      0xF3
#define REG_CTRL_MEAS   0xF4
#define REG_CONFIG      0xF5
#define REG_DATOS       0xF7    /* 8 bytes: presión, temperatura, humedad (6 en el BMP280) */

#define ID_BME280       0x60
#define ID_BMP280       0x58    /* Mismo fabricante, sin humedad */
#define ORDEN_RESET     0xB6
#define STATUS_MIDIENDO 0x08    /* bit 3: conversión en curso    */
#define STATUS_COPIANDO 0x01    /* bit 0: copiando calibración   */

/*
 * Sobremuestreo x1 en las tres magnitudes, filtro desactivado y modo
 * forzado: el sensor hace una conversión cuando se le pide y vuelve a
 * reposo. Así el período de muestreo lo marca la tarea y no el sensor.
 * ctrl_meas = osrs_t 001 | osrs_p 001 | modo 01 (forzado).
 */
#define CTRL_HUM_X1         0x01
#define CTRL_MEAS_FORZADO   0x25
#define CONFIG_SIN_FILTRO   0x00

#define VELOCIDAD_HZ        100000
#define TIEMPO_ESPERA_MS    100     /* Plazo máximo de una transacción */

static const uint8_t direcciones[] = { 0x76, 0x77 };

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t sensor;
static uint8_t direccion;
static bool con_humedad;      /* false si el sensor es un BMP280 */
static bme280_calibracion_t cal;
static uint32_t numero;       /* Medidas correctas desde el arranque */

/*
 * Buzón de una sola posición para la última medida. La escribe la tarea
 * de muestreo y la lee la consola, desde otra tarea. Una medida son varias
 * palabras, así que no basta con «volatile»: podría leerse a medio
 * escribir. xQueueOverwrite() y xQueuePeek() copian la estructura entera
 * de una vez y sin esa posibilidad.
 */
static QueueHandle_t buzon;

static esp_err_t leer_registros(uint8_t reg, uint8_t *datos, size_t n)
{
    /* Escribir la dirección del registro y leer a continuación, sin
     * soltar el bus. */
    return i2c_master_transmit_receive(sensor, &reg, 1, datos, n, TIEMPO_ESPERA_MS);
}

static esp_err_t escribir_registro(uint8_t reg, uint8_t valor)
{
    const uint8_t trama[2] = { reg, valor };
    return i2c_master_transmit(sensor, trama, sizeof(trama), TIEMPO_ESPERA_MS);
}

/* Espera a que se despeje un bit de estado, con un límite de intentos. */
static esp_err_t esperar_estado(uint8_t mascara, int intentos)
{
    uint8_t estado = 0;
    for (int i = 0; i < intentos; i++) {
        esp_err_t err = leer_registros(REG_STATUS, &estado, 1);
        if (err != ESP_OK) {
            return err;
        }
        if ((estado & mascara) == 0) {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t medir(sensor_bme280_medida_t *m)
{
    /* Con el modo forzado, escribir ctrl_meas lanza una conversión. */
    esp_err_t err = escribir_registro(REG_CTRL_MEAS, CTRL_MEAS_FORZADO);
    if (err != ESP_OK) {
        return err;
    }
    /* Con sobremuestreo x1 la conversión dura menos de 10 ms, según la
     * hoja de datos. Se espera a que el bit «midiendo» se despeje. */
    vTaskDelay(pdMS_TO_TICKS(10));
    err = esperar_estado(STATUS_MIDIENDO, 5);
    if (err != ESP_OK) {
        return err;
    }

    /* Las tres magnitudes de una vez, para que pertenezcan a la misma
     * conversión. */
    uint8_t d[8] = { 0 };
    err = leer_registros(REG_DATOS, d, con_humedad ? 8 : 6);
    if (err != ESP_OK) {
        return err;
    }
    const int32_t adc_p = (int32_t)(((uint32_t)d[0] << 12) | ((uint32_t)d[1] << 4) | (d[2] >> 4));
    const int32_t adc_t = (int32_t)(((uint32_t)d[3] << 12) | ((uint32_t)d[4] << 4) | (d[5] >> 4));
    const int32_t adc_h = (int32_t)(((uint32_t)d[6] << 8) | d[7]);

    int32_t t_fine;
    const int32_t t = bme280_compensar_t(&cal, adc_t, &t_fine);
    const uint32_t p = bme280_compensar_p(&cal, adc_p, t_fine);

    m->temperatura_c = t / 100.0f;
    m->presion_hpa   = p / 256.0f / 100.0f;
    m->humedad_pct   = con_humedad ? bme280_compensar_h(&cal, adc_h, t_fine) / 1024.0f : NAN;
    m->instante_us   = esp_timer_get_time();
    return ESP_OK;
}

esp_err_t sensor_bme280_medir(sensor_bme280_medida_t *salida)
{
    if (buzon == NULL) {
        return ESP_ERR_INVALID_STATE;   /* sin sensor iniciado */
    }
    sensor_bme280_medida_t m;
    const esp_err_t err = medir(&m);
    if (err != ESP_OK) {
        return err;
    }
    m.numero = ++numero;
    xQueueOverwrite(buzon, &m);
    if (salida != NULL) {
        *salida = m;
    }
    return ESP_OK;
}

/* Da de alta el sensor en una dirección concreta. */
static esp_err_t alta_en(uint8_t dir)
{
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = dir,
        .scl_speed_hz = VELOCIDAD_HZ,
    };
    return i2c_master_bus_add_device(bus, &dev_cfg, &sensor);
}

esp_err_t sensor_bme280_iniciar(const sensor_bme280_config_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 1. El bus se describe primero. Las resistencias de pull-up son las
     *    del módulo: las internas son débiles para un bus. */
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = cfg->sda,
        .scl_io_num = cfg->scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
    if (err != ESP_OK) {
        return err;
    }

    /* 2. ¿Hay alguien en el bus? Se prueban las dos direcciones que
     *    admite el sensor, sin suponer cuál usa el módulo. */
    for (size_t i = 0; i < sizeof(direcciones); i++) {
        if (i2c_master_probe(bus, direcciones[i], TIEMPO_ESPERA_MS) == ESP_OK) {
            direccion = direcciones[i];
            break;
        }
    }
    if (direccion == 0) {
        ESP_LOGE(TAG, "nadie responde en 0x76 ni en 0x77: revisa alimentacion, "
                      "masa comun, SDA/SCL cruzados y pull-up");
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "dispositivo en 0x%02X", direccion);

    err = alta_en(direccion);
    if (err != ESP_OK) {
        return err;
    }

    /* 3. ¿Es un BME280? El registro de identificación lo dice. Este paso
     *    separa un problema de cableado de uno de programación. Un BMP280
     *    responde 0x58: mide temperatura y presión con los mismos
     *    registros y las mismas fórmulas, pero no humedad. */
    uint8_t id = 0;
    err = leer_registros(REG_ID, &id, 1);
    if (err != ESP_OK) {
        return err;
    }
    if (id == ID_BME280) {
        con_humedad = true;
        ESP_LOGI(TAG, "identificacion 0x%02X: es un BME280", id);
    } else if (id == ID_BMP280) {
        con_humedad = false;
        ESP_LOGW(TAG, "identificacion 0x%02X: es un BMP280, sin humedad", id);
    } else {
        ESP_LOGE(TAG, "identificacion 0x%02X, se esperaba 0x%02X o 0x%02X",
                 id, ID_BME280, ID_BMP280);
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* 4. Reinicio y espera a que el sensor termine de copiar su
     *    calibración a los registros. */
    err = escribir_registro(REG_RESET, ORDEN_RESET);
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    err = esperar_estado(STATUS_COPIANDO, 10);
    if (err != ESP_OK) {
        return err;
    }

    /* 5. Coeficientes de calibración: sin ellos, lo que se lee son valores
     *    en bruto y no magnitudes físicas. */
    uint8_t b88[26] = { 0 }, be1[7] = { 0 };
    err = leer_registros(REG_CALIB_00, b88, sizeof(b88));
    if (err == ESP_OK && con_humedad) {
        err = leer_registros(REG_CALIB_26, be1, sizeof(be1));
    }
    if (err != ESP_OK) {
        return err;
    }
    bme280_leer_calibracion(b88, be1, &cal);

    /* 6. Configuración. ctrl_hum solo surte efecto después de escribir
     *    ctrl_meas, así que va antes; ctrl_meas se escribe en cada
     *    medida, porque es lo que la lanza en modo forzado. */
    err = con_humedad ? escribir_registro(REG_CTRL_HUM, CTRL_HUM_X1) : ESP_OK;
    if (err == ESP_OK) {
        err = escribir_registro(REG_CONFIG, CONFIG_SIN_FILTRO);
    }
    if (err != ESP_OK) {
        return err;
    }

    /* El buzón se crea al final: mientras no existe, sensor_bme280_medir()
     * sabe que el sensor no está listo. */
    buzon = xQueueCreate(1, sizeof(sensor_bme280_medida_t));
    if (buzon == NULL) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool sensor_bme280_ultima(sensor_bme280_medida_t *m)
{
    return buzon != NULL && xQueuePeek(buzon, m, 0) == pdTRUE;
}

uint8_t sensor_bme280_direccion(void)
{
    return direccion;
}
