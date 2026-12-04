/*
 * pulsador.c — Entrada por interrupción con antirrebote en la tarea.
 *
 * Componente del Taller 1. Cambios para el Taller 2: llama a la función
 * al_pulsar de la configuración en cada pulsación válida, la tarea se crea
 * con la prioridad, el núcleo y la pila que da la aplicación, y cada dato
 * que se comparte tiene un solo escritor (véase la nota de los contadores).
 *
 * Cambios para el Taller 3 (P3): la rutina avisa a la tarea con un semáforo
 * binario en lugar de una cola, y el instante del flanco va aparte, en una
 * variable de 32 bits. La tarea mide la latencia de respuesta, desde que la
 * rutina anota el flanco hasta que la tarea vuelve de tomar el semáforo, y
 * la rutina cuenta los flancos.
 *
 * Cambios para el Taller 3 (P4): la rutina envía además cada flanco a la
 * guardiana por su cola, con la misma variable «despertada» que el semáforo.
 * La guardiana es la única que escribe los flancos: el pulsador ya no los
 * traza.
 *
 * Hardware: pulsador entre el pin y masa, con su resistencia de pull-up
 * externa a 3V3 montada en la protoboard. En reposo el pin lee 1 y pulsado
 * lee 0: el pulsador es activo a nivel bajo. Las resistencias internas se
 * dejan desactivadas: la polarización la pone el montaje.
 *
 * El antirrebote es el de U2-S2 y el del Taller 1, y se
 * hace en la tarea, nunca en la rutina de interrupción:
 *
 *  1. Tiempo de guarda. Un flanco que llega antes de que pase la guarda
 *     desde el último flanco aceptado es rebote y se descarta.
 *  2. Confirmación del nivel. Un flanco fuera de la guarda puede ser una
 *     pulsación nueva o el rebote de la suelta, que también da flancos de
 *     bajada. Se espera algo más que la duración del rebote y se lee el pin
 *     con gpio_get_level(): solo si sigue pulsado se cuenta.
 *
 * Sin el segundo paso, el rebote al soltar se cuenta como otra pulsación en
 * cualquier pulsación más larga que la guarda.
 *
 * Un semáforo binario guarda un solo aviso pendiente: los flancos que llegan
 * mientras hay uno no dan otro. El antirrebote no pierde nada, porque solo
 * necesita el primer flanco de cada ráfaga; los demás son rebotes.
 */
#include "pulsador.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "guardiana.h"

static const char *TAG = "pulsador";

#define NIVEL_PULSADO   0   /* Pulsador a masa con pull-up externa */

static pulsador_config_t cfg;
static SemaphoreHandle_t aviso;     /* De la rutina a la tarea: «ha llegado un flanco» */

/*
 * Contadores que se comparten. Cada uno tiene un solo escritor, para que no
 * se pierda ninguna actualización. Si escriben dos, uno puede leer el valor
 * y, antes de guardar el nuevo, el otro escribe el suyo, porque al primero
 * le quitan el procesador o porque el otro corre a la vez en el otro núcleo.
 * Al guardar, el primero borra lo que dejó el otro.
 *  - contador: solo la tarea del pulsador, al contar una pulsación.
 *  - base: solo quien pide la puesta a cero, la consola. No se borra la
 *    cuenta: se anota dónde estaba, y lo que se da es contador - base.
 *  - flancos: solo la rutina de interrupción, en cada flanco.
 *  - base_flancos: solo la consola, al poner a cero los flancos, con el
 *    mismo truco que base. Si la consola pusiera flancos a 0, un flanco
 *    que la rutina sumara entre la lectura y la puesta a cero se borraría
 *    sin haberse leído.
 *  - flanco_us: solo la rutina, y solo cuando no hay un aviso pendiente.
 * Son palabras de 32 bits alineadas: cada lectura y cada escritura es una
 * sola instrucción, que nada puede partir. El incremento, en cambio, es
 * leer, sumar y escribir, y por eso cada contador tiene un solo escritor.
 * La resta sin signo da bien la diferencia aunque el contador pase de
 * 4 294 967 295 a 0, siempre que la diferencia real quepa en 32 bits.
 * Una pulsación que coincide con la puesta a cero puede salir en la traza
 * con la cuenta de antes; la cuenta no se pierde.
 */
static volatile uint32_t contador;
static volatile uint32_t base;
static volatile uint32_t flancos;
static volatile uint32_t base_flancos;
static volatile uint32_t flanco_us;     /* Instante del flanco del aviso pendiente */

/*
 * Estadística de la latencia, desde la última puesta a cero. Son varias
 * palabras que se leen juntas, y tienen dos escritores: la tarea, que anota
 * cada muestra, y la consola, que las pone a cero. Por eso van en una
 * sección crítica corta, con su spinlock: la consola puede estar a la vez
 * en el otro núcleo. Dentro solo se copia o se actualiza, nunca una traza.
 */
static portMUX_TYPE cerrojo_lat = portMUX_INITIALIZER_UNLOCKED;
static struct {
    uint32_t muestras;
    uint32_t minima_us;
    uint32_t maxima_us;
    uint64_t suma_us;       /* 64 bits para que la suma no desborde */
} lat;

/* La base se lee antes que el contador: el contador solo crece y la base es
 * un valor que el contador ya tuvo, así que la resta nunca sale negativa,
 * la llame quien la llame. */
static uint32_t cuenta(void)
{
    const uint32_t b = base;
    return contador - b;
}

/* Anota una muestra de latencia. Solo la llama la tarea. */
static void anotar_latencia(uint32_t lat_us)
{
    taskENTER_CRITICAL(&cerrojo_lat);
    lat.muestras++;
    lat.suma_us += lat_us;
    if (lat.muestras == 1 || lat_us < lat.minima_us) {
        lat.minima_us = lat_us;
    }
    if (lat_us > lat.maxima_us) {
        lat.maxima_us = lat_us;
    }
    taskEXIT_CRITICAL(&cerrojo_lat);
}

/*
 * Rutina de interrupción: cuenta el flanco y, si la tarea ya recogió el
 * aviso anterior, anota el instante y da el semáforo. Nada de trazas,
 * esperas ni trabajo.
 */
static void IRAM_ATTR isr_pulsador(void *arg)
{
    (void)arg;
    BaseType_t despertada = pdFALSE;                /* Una sola vez, al principio */
    const int64_t ahora = esp_timer_get_time();     /* Se toma una sola vez */
    const uint32_t numero = ++flancos;

    if (uxSemaphoreGetCountFromISR(aviso) == 0) {
        /* No hay aviso pendiente: la tarea ya recogió el anterior. Este
         * flanco es un aviso nuevo, con su instante en 32 bits. */
        flanco_us = (uint32_t)ahora;
        xSemaphoreGiveFromISR(aviso, &despertada);
    }
    /* Si hay un aviso pendiente, la tarea aún no ha leído su instante: no
     * se toca. Este flanco es un rebote de la misma ráfaga. */

    /* P4: el suceso del flanco, a la guardiana. Con la MISMA variable
     * «despertada»: las funciones FromISR solo la ponen a pdTRUE, así que al
     * final dice si alguna de las dos llamadas despertó a una tarea de más
     * prioridad. Si no cabe en la cola, se descarta y se cuenta. */
    const suceso_t s = {
        .instante_us = ahora,
        .tipo = SUCESO_FLANCO,
        .numero = numero,
    };
    guardiana_enviar_desde_isr(&s, &despertada);

    portYIELD_FROM_ISR(despertada);                 /* Una sola vez, al final */
}

/* Espera hasta el instante dado y dice si el pin sigue pulsado. La espera
 * está en la tarea, que no tiene otra cosa que hacer. */
static bool sigue_pulsado(int64_t instante_us)
{
    const int64_t falta_us = instante_us - esp_timer_get_time();
    if (falta_us > 0) {
        vTaskDelay(pdMS_TO_TICKS((uint32_t)((falta_us + 999) / 1000)) + 1);
    }
    return gpio_get_level(cfg.pin) == NIVEL_PULSADO;
}

static void tarea_pulsador(void *arg)
{
    (void)arg;
    const int64_t guarda_us = (int64_t)cfg.guarda_ms * 1000;
    const int64_t confirmacion_us = (int64_t)cfg.confirmacion_ms * 1000;
    /* Muy en el pasado, para que el primer flanco quede fuera de la guarda.
     * No es el mínimo de int64_t porque la resta se saldría del tipo. */
    int64_t ultimo_us = INT64_MIN / 2;

    for (;;) {
        /* Si el aviso ya está dado antes de esperar, llegó mientras la tarea
         * atendía el anterior: lo que tarde no es latencia de respuesta. */
        const bool ocupada = uxSemaphoreGetCount(aviso) > 0;
        xSemaphoreTake(aviso, portMAX_DELAY);       /* Sin plazo: es un aviso */

        /* Primero el instante del flanco y después el reloj: en cuanto la
         * tarea toma el semáforo, un rebote puede escribir un instante
         * nuevo, posterior al reloj si este ya se hubiera leído. */
        const uint32_t f = flanco_us;
        const int64_t ahora = esp_timer_get_time();
        const uint32_t latencia_us = (uint32_t)ahora - f;  /* Resta sin signo */
        const int64_t e_us = ahora - latencia_us;          /* El flanco, en 64 bits */

        if (!ocupada) {
            anotar_latencia(latencia_us);
        }

        /* Un flanco dentro de la guarda es un rebote y se descarta. Cada
         * flanco ya lo escribe la guardiana (P4): aquí no se traza. */
        bool pulsacion = false;
        if (e_us - ultimo_us >= guarda_us) {
            /* El instante se anota aunque la confirmación lo rechace: así la
             * guarda empieza a contar en él y el resto de la ráfaga se
             * descarta como rebote. Si el pin ya no está pulsado, era el
             * rebote de la suelta. */
            ultimo_us = e_us;
            if (sigue_pulsado(e_us + confirmacion_us)) {
                pulsacion = true;           /* Pulsación nueva */
                contador++;
            }
        }

        if (pulsacion) {
            ESP_LOGI(TAG, "pulsacion %lu", (unsigned long)cuenta());
            if (cfg.al_pulsar != NULL) {
                cfg.al_pulsar(cfg.arg);
            }
        }
    }
}

esp_err_t pulsador_iniciar(const pulsador_config_t *config)
{
    if (config == NULL || config->guarda_ms == 0 || config->confirmacion_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;

    /* El semáforo se crea antes de instalar la interrupción que lo usa: si
     * llegara un flanco antes, la rutina lo daría sin que existiera. */
    aviso = xSemaphoreCreateBinary();
    if (aviso == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* Flanco de bajada: el de pulsar, con el pulsador a masa. Las
     * resistencias internas, desactivadas: la pull-up es externa. */
    const gpio_config_t io = {
        .pin_bit_mask = (1ULL << cfg.pin),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) {
        return err;
    }

    /* La tarea se crea antes de habilitar la interrupción, para que no
     * se acumulen flancos sin nadie que los recoja. */
    if (xTaskCreatePinnedToCore(tarea_pulsador, "pulsador", cfg.pila, NULL, cfg.prioridad, NULL,
                                cfg.nucleo) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    /* El servicio se instala una vez por proyecto. Si otro módulo ya lo
     * instaló, la llamada devuelve ESP_ERR_INVALID_STATE y no es un fallo. */
    err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    err = gpio_isr_handler_add(cfg.pin, isr_pulsador, NULL);
    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGI(TAG, "pulsador en GPIO%d, guarda %lu ms, confirmacion a %lu ms", cfg.pin,
             (unsigned long)cfg.guarda_ms, (unsigned long)cfg.confirmacion_ms);
    return ESP_OK;
}

uint32_t pulsador_contador(void)
{
    return cuenta();
}

void pulsador_reiniciar_contador(void)
{
    base = contador;
}

uint32_t pulsador_flancos(void)
{
    /* La base primero, como en cuenta(): la resta nunca sale negativa. */
    const uint32_t b = base_flancos;
    return flancos - b;
}

void pulsador_flancos_a_cero(void)
{
    base_flancos = flancos;
}

void pulsador_latencia(pulsador_latencia_t *l)
{
    if (l == NULL) {
        return;
    }
    /* Se copia dentro y se calcula fuera: la sección crítica, lo más corta
     * posible. */
    taskENTER_CRITICAL(&cerrojo_lat);
    const uint32_t muestras = lat.muestras;
    const uint32_t minima = lat.minima_us;
    const uint32_t maxima = lat.maxima_us;
    const uint64_t suma = lat.suma_us;
    taskEXIT_CRITICAL(&cerrojo_lat);

    l->muestras = muestras;
    l->minima_us = minima;
    l->maxima_us = maxima;
    l->media_us = (muestras > 0) ? (uint32_t)(suma / muestras) : 0;
}

void pulsador_latencia_a_cero(void)
{
    taskENTER_CRITICAL(&cerrojo_lat);
    lat.muestras = 0;
    lat.minima_us = 0;
    lat.maxima_us = 0;
    lat.suma_us = 0;
    taskEXIT_CRITICAL(&cerrojo_lat);
}
