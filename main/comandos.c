/*
 * comandos.c — Comandos de la consola del Taller 3.
 *
 * Aquí vive lo que es propio de esta aplicación: qué comandos hay y qué
 * hace cada uno. La mecánica de leer y despachar líneas está en el
 * componente «consola», el del Taller 1. Cada práctica añade sus comandos,
 * para repetir cada prueba sin volver a compilar.
 */
#include "comandos.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "tareas.h"
#include "carga.h"
#include "muestreo.h"
#include "pulsador.h"
#include "salida_modulada.h"
#include "sensor_bme280.h"
#include "registro.h"
#include "inversion.h"
#include "guardiana.h"
#include "temporizadores.h"

/* Lee un entero dentro de un rango. strtol con comprobación del final:
 * «12x» o «x» no son números. */
static bool leer_entero(const char *texto, long minimo, long maximo, long *valor)
{
    char *fin = NULL;
    const long v = strtol(texto, &fin, 10);
    if (fin == texto || *fin != '\0' || v < minimo || v > maximo) {
        return false;
    }
    *valor = v;
    return true;
}

static int cmd_ayuda(int argc, char **argv)
{
    (void)argc; (void)argv;
    printf("Comandos:\n");
    consola_listar_comandos();
    return 0;
}

static int cmd_estado(int argc, char **argv)
{
    (void)argc; (void)argv;
    printf("tiempo desde el arranque: %lld s, tick a %d Hz\n",
           esp_timer_get_time() / 1000000, configTICK_RATE_HZ);
    printf("carga: %s\n", carga_nombre_modo(carga_modo()));
    salida_modulada_escribir_estado();
    printf("pulsaciones: %lu\n", (unsigned long)pulsador_contador());
    printf("temporizadores: periodo %lu ms\n", (unsigned long)temporizadores_periodo_ms());

    /* P1. La consola es un lector más del registro: pasa por registro_leer()
     * y escribe con la copia, ya sin el mutex. */
    registro_t r;
    const esp_err_t err = registro_leer(&r);
    if (err == ESP_OK) {
        const int64_t edad_ms = (esp_timer_get_time() - r.instante_us.valor) / 1000;
        printf("sensor (0x%02X): T=%.2f C  P=%.2f hPa", sensor_bme280_direccion(),
               r.temperatura_c.valor, r.presion_hpa.valor);
        if (!isnan(r.humedad_pct.valor)) {
            printf("  HR=%.1f %%", r.humedad_pct.valor);
        }
        printf("  (medida #%lu, hace %lld ms)", (unsigned long)r.temperatura_c.numero, edad_ms);
        const uint32_t n = r.temperatura_c.numero;
        if (r.presion_hpa.numero != n || r.humedad_pct.numero != n || r.instante_us.numero != n) {
            printf("  MEZCLADA: #%lu #%lu #%lu #%lu", (unsigned long)n,
                   (unsigned long)r.presion_hpa.numero, (unsigned long)r.humedad_pct.numero,
                   (unsigned long)r.instante_us.numero);
        }
        printf("\n");
    } else if (sensor_bme280_direccion() == 0) {
        printf("sensor: no encontrado en el bus\n");
    } else if (err == ESP_ERR_NOT_FOUND) {
        printf("sensor: sin medidas todavia\n");
    } else {
        printf("sensor: no se ha podido leer el registro (%s)\n", esp_err_to_name(err));
    }
    return 0;
}

/* P1. Modo de prueba y cuentas del registro compartido. */
static int cmd_registro(int argc, char **argv)
{
    long ms;
    if (argc == 1) {
        registro_escribir_cuentas();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "cero") == 0) {
        registro_cuentas_a_cero();
        registro_escribir_cuentas();
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "espera") == 0 &&
        leer_entero(argv[2], 0, REGISTRO_ESPERA_MAX_MS, &ms)) {
        registro_fijar_espera_ms((uint32_t)ms);   /* Ya comprobado el límite */
        registro_escribir_cuentas();
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "mutex") == 0 &&
        (strcmp(argv[2], "si") == 0 || strcmp(argv[2], "no") == 0)) {
        registro_usar_mutex(strcmp(argv[2], "si") == 0);
        registro_escribir_cuentas();
        return 0;
    }
    printf("uso: registro [cero | espera <0-%d> | mutex si|no]\n", REGISTRO_ESPERA_MAX_MS);
    return 1;
}

/* P1. */
static int cmd_carga(int argc, char **argv)
{
    if (argc == 2) {
        for (int m = 0; m < CARGA_N_MODOS; m++) {
            if (strcmp(argv[1], carga_nombre_modo((carga_modo_t)m)) == 0) {
                carga_fijar_modo((carga_modo_t)m);
                printf("carga: %s\n", carga_nombre_modo(carga_modo()));
                return 0;
            }
        }
    } else if (argc == 1) {
        printf("carga: %s. Trabajo acumulado: carga_a %lu ms, carga_b %lu ms\n",
               carga_nombre_modo(carga_modo()), (unsigned long)carga_trabajo_ms(0),
               (unsigned long)carga_trabajo_ms(1));
        return 0;
    }
    printf("uso: carga [parada|turnos|inanicion|corregida]\n");
    return 1;
}

/* Escribe un tiempo en microsegundos como milisegundos con tres decimales. */
static void escribir_ms(const char *texto, int64_t us)
{
    const char *signo = (us < 0) ? "-" : "";
    const int64_t a = (us < 0) ? -us : us;
    printf("%s%s%lld,%03lld ms", texto, signo, a / 1000, a % 1000);
}

/* P2. Prueba de inversión de prioridad. */
static int cmd_inversion(int argc, char **argv)
{
    inversion_cerrojo_t cerrojo = INVERSION_SEMAFORO;
    long baja_ms = CONFIG_T3_INVERSION_TRABAJO_BAJA_MS;
    long media_ms = CONFIG_T3_INVERSION_CALCULO_MEDIA_MS;

    bool bien = (argc == 2 || argc == 4);
    if (bien && strcmp(argv[1], "semaforo") == 0) {
        cerrojo = INVERSION_SEMAFORO;
    } else if (bien && strcmp(argv[1], "mutex") == 0) {
        cerrojo = INVERSION_MUTEX;
    } else {
        bien = false;
    }
    if (bien && argc == 4) {
        bien = leer_entero(argv[2], 1, INVERSION_DURACION_MAX_MS, &baja_ms) &&
               leer_entero(argv[3], 1, INVERSION_DURACION_MAX_MS, &media_ms);
    }
    if (!bien) {
        printf("uso: inversion semaforo|mutex [<baja_ms> <media_ms>]  (1 a %d ms; por omision %d y %d)\n",
               INVERSION_DURACION_MAX_MS, CONFIG_T3_INVERSION_TRABAJO_BAJA_MS,
               CONFIG_T3_INVERSION_CALCULO_MEDIA_MS);
        return 1;
    }

    inversion_resultado_t r;
    const esp_err_t err = inversion_probar(cerrojo, (uint32_t)baja_ms, (uint32_t)media_ms, &r);
    if (err != ESP_OK) {
        printf("la prueba no se ha podido hacer (%s)\n", esp_err_to_name(err));
        return 1;
    }
    printf("inversion con %s: trabajo de la baja %lu ms, calculo de la media %lu ms\n",
           inversion_nombre_cerrojo(r.cerrojo), (unsigned long)r.trabajo_baja_ms,
           (unsigned long)r.calculo_media_ms);
    printf("  prioridad de la baja: %u mientras la alta espera, %u despues de devolver\n",
           (unsigned)r.prio_baja_durante, (unsigned)r.prio_baja_despues);
    escribir_ms("  espera de la alta: ", r.espera_alta_us);
    printf("%s\n", r.plazo_vencido ? "  (PLAZO VENCIDO: no llego a tomar el cerrojo)" : "");
    escribir_ms("  la baja tuvo el cerrojo: ", r.baja_con_cerrojo_us);
    printf("\n");
    escribir_ms("  la media, desde que la alta pidio el cerrojo: empieza en ", r.media_inicio_us);
    escribir_ms(" y termina en ", r.media_fin_us);
    printf("\n");
    return 0;
}

/* P2. */
static int cmd_muestreo(int argc, char **argv)
{
    (void)argc; (void)argv;
    muestreo_escribir_resumenes();
    return 0;
}

/* P3 y P4. La consola no llama a LEDC: le pide el cambio a la tarea de la
 * salida, la única que lo maneja. */
static int cmd_led(int argc, char **argv)
{
    long porcentaje;
    esp_err_t err;
    if (argc == 1) {
        salida_modulada_escribir_estado();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "siguiente") == 0) {
        err = salida_modulada_siguiente();
    } else if (argc == 2 && leer_entero(argv[1], 0, 100, &porcentaje)) {
        err = salida_modulada_fijar_porcentaje((uint32_t)porcentaje);
    } else {
        printf("uso: led [siguiente|<0-100>]\n");
        return 1;
    }
    if (err != ESP_OK) {
        printf("no se ha podido pedir el cambio (%s)\n", esp_err_to_name(err));
        return 1;
    }
    return 0;
}

/* P4. */
static int cmd_periodo(int argc, char **argv)
{
    long ms;
    if (argc != 2 || !leer_entero(argv[1], TEMPORIZADORES_PERIODO_MIN_MS,
                                  TEMPORIZADORES_PERIODO_MAX_MS, &ms)) {
        printf("uso: periodo <ms>  (entre %d y %d)\n", TEMPORIZADORES_PERIODO_MIN_MS,
               TEMPORIZADORES_PERIODO_MAX_MS);
        return 1;
    }
    const esp_err_t err = temporizadores_fijar_periodo((uint32_t)ms);
    if (err != ESP_OK) {
        printf("no se ha podido cambiar el periodo (%s)\n", esp_err_to_name(err));
        return 1;
    }
    printf("periodo de los dos temporizadores: %lu ms. Las medidas vuelven a empezar\n",
           (unsigned long)temporizadores_periodo_ms());
    return 0;
}

static int cmd_temporizadores(int argc, char **argv)
{
    (void)argc; (void)argv;
    temporizadores_escribir_resumenes();
    return 0;
}

/* Integración: lista de tareas, reparto del procesador y tabla de tareas.
 *
 * vTaskList() necesita unos 40 bytes por tarea, según su documentación en
 * task.h; el programa tiene unas veinte. El búfer es estático porque solo
 * lo usa la tarea de la consola. */
static char texto_tareas[2048];

/* Las tareas propias del programa, con la pila que se les dio en tareas.h. */
static const struct {
    const char *nombre;
    uint32_t pila;
} propias[] = {
    { "carga_a",       PILA_CARGA },
    { "carga_b",       PILA_CARGA },
    { "informe_carga", PILA_INFORME_CARGA },
    { "muestreo",      PILA_MUESTREO },
    { "aviso",         PILA_AVISO },
    { "guardiana",     PILA_GUARDIANA },
    { "inv_baja",      PILA_INVERSION },
    { "inv_media",     PILA_INVERSION },
    { "inv_alta",      PILA_INVERSION },
    { "salida",        PILA_SALIDA },
    { "pulsador",      PILA_PULSADOR },
    { "medida_tempo",  PILA_MEDIDA_TEMPO },
    { "consola",       PILA_CONSOLA },
};

/* Para la carga de cada núcleo entre dos llamadas. */
#define MAX_TAREAS 32
static TaskStatus_t estado[MAX_TAREAS];
static configRUN_TIME_COUNTER_TYPE inactiva_antes[2];
static configRUN_TIME_COUNTER_TYPE total_antes;

/* La carga de cada núcleo desde la llamada anterior, que es el 100 % menos
 * lo que se ejecutó su tarea inactiva. vTaskGetRunTimeStats() da el reparto
 * desde el arranque, que mezcla todo lo que ha pasado desde entonces. Esto
 * compara dos lecturas, como en U3-S6. */
static void escribir_carga_reciente(void)
{
    configRUN_TIME_COUNTER_TYPE total = 0;
    configRUN_TIME_COUNTER_TYPE inactiva[2] = { 0, 0 };
    /* Devuelve 0, sin escribir nada, si hay más tareas que sitios. */
    const UBaseType_t n = uxTaskGetSystemState(estado, MAX_TAREAS, &total);
    for (UBaseType_t i = 0; i < n; i++) {
        for (BaseType_t c = 0; c < 2; c++) {
            if (estado[i].xHandle == xTaskGetIdleTaskHandleForCore(c)) {
                inactiva[c] = estado[i].ulRunTimeCounter;
            }
        }
    }
    if (n == 0 || total_antes == 0) {
        printf("Carga de cada nucleo: primera lectura; vuelve a pedir 'tareas' dentro de unos "
               "segundos para tener la de ese intervalo.\n");
    } else {
        /* Restas sin signo: admiten una vuelta del contador entre dos lecturas. */
        const uint32_t dt = (uint32_t)(total - total_antes);
        printf("Carga de cada nucleo en los ultimos %lu ms:", (unsigned long)(dt / 1000));
        for (int c = 0; c < 2; c++) {
            const uint32_t libre = dt ? (uint32_t)((uint64_t)(uint32_t)(inactiva[c] - inactiva_antes[c])
                                                   * 100u / dt) : 0;
            printf("  nucleo %d, %lu %%", c, (unsigned long)(100u - (libre > 100u ? 100u : libre)));
        }
        printf("\n");
    }
    if (n != 0) {
        inactiva_antes[0] = inactiva[0];
        inactiva_antes[1] = inactiva[1];
        total_antes = total;
    }
}

static int cmd_tareas(int argc, char **argv)
{
    (void)argc; (void)argv;
    printf("\n--- Lista de tareas (vTaskList) ---\n");
    printf("Nombre\t\tEstado\tPrio\tPila\tNum\tNucleo\n");
    vTaskList(texto_tareas);
    printf("%s", texto_tareas);
    printf("Estado: X en ejecucion (la que pide la lista), R lista, B bloqueada,\n"
           "S suspendida o bloqueada sin plazo, D borrada. Pila: minimo libre, en bytes.\n"
           "Nucleo: -1 sin afinidad.\n");

    printf("\n--- Reparto del procesador desde el arranque (vTaskGetRunTimeStats) ---\n");
    printf("Nombre\t\tTiempo (us)\tPorcentaje\n");
    vTaskGetRunTimeStats(texto_tareas);
    printf("%s", texto_tareas);
    printf("Con dos nucleos, los porcentajes suman hasta 200 %%.\n\n");

    escribir_carga_reciente();

    printf("\n--- Tareas propias: pila asignada y marca de agua ---\n");
    printf("%-14s %4s %6s %8s %8s %8s\n", "Nombre", "Prio", "Nucleo", "Pila", "Libre", "Usada");
    for (size_t i = 0; i < sizeof(propias) / sizeof(propias[0]); i++) {
        TaskHandle_t t = xTaskGetHandle(propias[i].nombre);
        if (t == NULL) {
            printf("%-14s no existe: su modulo no arranco\n", propias[i].nombre);
            continue;
        }
        /* En ESP-IDF, la marca de agua y el tamaño de la pila van en bytes. */
        const uint32_t libre = (uint32_t)uxTaskGetStackHighWaterMark(t);
        const BaseType_t nucleo = xTaskGetCoreID(t);   /* tskNO_AFFINITY si no tiene */
        printf("%-14s %4u %6d %8lu %8lu %8lu\n", propias[i].nombre, (unsigned)uxTaskPriorityGet(t),
               (nucleo == tskNO_AFFINITY) ? -1 : (int)nucleo, (unsigned long)propias[i].pila,
               (unsigned long)libre,
               (unsigned long)(propias[i].pila - libre));
    }
    printf("\n");
    return 0;
}

static int cmd_contador(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "cero") == 0) {
        pulsador_reiniciar_contador();
    } else if (argc != 1) {
        printf("uso: contador [cero]\n");
        return 1;
    }
    printf("pulsaciones: %lu\n", (unsigned long)pulsador_contador());
    return 0;
}

/* P3. Latencia de respuesta del pulsador: desde que la rutina anota el
 * flanco hasta que la tarea vuelve de tomar el semáforo. */
static int cmd_latencia(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "cero") == 0) {
        pulsador_latencia_a_cero();
    } else if (argc != 1) {
        printf("uso: latencia [cero]\n");
        return 1;
    }
    pulsador_latencia_t l;
    pulsador_latencia(&l);
    if (l.muestras == 0) {
        printf("latencia: sin muestras desde la ultima puesta a cero\n");
    } else {
        printf("latencia: %lu muestras, minima %lu us, media %lu us, maxima %lu us "
               "(tick: %d us)\n",
               (unsigned long)l.muestras, (unsigned long)l.minima_us,
               (unsigned long)l.media_us, (unsigned long)l.maxima_us,
               1000000 / configTICK_RATE_HZ);
    }
    return 0;
}

/* P4. Cuentas de la cola de sucesos de la guardiana. */
static int cmd_cola(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        printf("uso: cola\n");
        return 1;
    }
    guardiana_escribir_cuentas();
    return 0;
}

/* P4. Escribe o no las líneas de las medidas de la guardiana. */
static int cmd_medidas(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "si") == 0) {
        guardiana_escribir_medidas(true);
    } else if (argc == 2 && strcmp(argv[1], "no") == 0) {
        guardiana_escribir_medidas(false);
    } else if (argc != 1) {
        printf("uso: medidas [si|no]\n");
        return 1;
    }
    printf("lineas de las medidas: %s\n", guardiana_escribe_medidas() ? "si" : "no");
    return 0;
}

/* P3. Flancos que ha contado la rutina, rebotes incluidos. */
static int cmd_flancos(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "cero") == 0) {
        pulsador_flancos_a_cero();
    } else if (argc != 1) {
        printf("uso: flancos [cero]\n");
        return 1;
    }
    printf("flancos: %lu (pulsaciones: %lu)\n", (unsigned long)pulsador_flancos(),
           (unsigned long)pulsador_contador());
    return 0;
}

/* Ajusta el nivel de trazas de una etiqueta, para silenciar un módulo sin
 * tocar el código. No se puede subir por encima del nivel con que se compiló
 * el proyecto, que por omisión es INFO. Las etiquetas son las del TAG de cada
 * fichero: carga, muestreo, aviso, inversion, guardiana, salida, pulsador, temporizadores, bme280,
 * consola y main. */
static int cmd_trazas(int argc, char **argv)
{
    static const struct { const char *nombre; esp_log_level_t nivel; } niveles[] = {
        { "no", ESP_LOG_NONE }, { "error", ESP_LOG_ERROR },
        { "aviso", ESP_LOG_WARN }, { "info", ESP_LOG_INFO },
    };
    if (argc != 3) {
        printf("uso: trazas <etiqueta|*> no|error|aviso|info\n");
        return 1;
    }
    for (size_t i = 0; i < sizeof(niveles) / sizeof(niveles[0]); i++) {
        if (strcmp(argv[2], niveles[i].nombre) == 0) {
            esp_log_level_set(argv[1], niveles[i].nivel);
            printf("trazas de '%s': %s\n", argv[1], niveles[i].nombre);
            return 0;
        }
    }
    printf("nivel no valido: '%s'\n", argv[2]);
    return 1;
}

const consola_comando_t comandos_taller[] = {
    { "ayuda",          "",                       "esta lista",                              cmd_ayuda },
    { "estado",         "",                       "resumen de todos los modulos",            cmd_estado },
    { "registro",       "[cero|espera <ms>|mutex si|no]", "cuentas y modo de prueba del registro (P1)", cmd_registro },
    { "inversion",      "semaforo|mutex [<baja_ms> <media_ms>]", "prueba de inversion de prioridad (P2)", cmd_inversion },
    { "carga",          "[modo]",               "parada, turnos, inanicion o corregida (P1)", cmd_carga },
    { "muestreo",       "",                       "periodo y jitter del sensor (P2)",        cmd_muestreo },
    { "led",            "[siguiente|<0-100>]",    "modo siguiente o ciclo de trabajo en % (P3, P4)", cmd_led },
    { "periodo",        "<ms>",                   "periodo de los dos temporizadores (P4)",  cmd_periodo },
    { "temporizadores", "",                       "periodo y jitter de los temporizadores (P4)", cmd_temporizadores },
    { "tareas",         "",                       "lista de tareas, reparto y pilas",        cmd_tareas },
    { "contador",       "[cero]",                 "consulta o pone a cero las pulsaciones",  cmd_contador },
    { "latencia",       "[cero]",                 "latencia del pulsador, de la rutina a la tarea (P3)", cmd_latencia },
    { "cola",           "",                       "envios, fallidos y ocupacion de la cola de sucesos (P4)", cmd_cola },
    { "medidas",        "[si|no]",                "escribe o no las lineas de las medidas de la guardiana (P4)", cmd_medidas },
    { "flancos",        "[cero]",               "flancos que ha contado la rutina del pulsador (P3)",  cmd_flancos },
    { "trazas",         "<etiqueta> <nivel>",     "nivel de trazas de un modulo",            cmd_trazas },
};

const size_t comandos_taller_n = sizeof(comandos_taller) / sizeof(comandos_taller[0]);
