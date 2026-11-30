/*
 * pulsador.c — Entrada por interrupción con antirrebote en la tarea.
 *
 * Componente del Taller 1. Cambios para el Taller 2: llama a la función
 * al_pulsar de la configuración en cada pulsación válida, la tarea se crea
 * con la prioridad, el núcleo y la pila que da la aplicación, y cada dato
 * que se comparte tiene un solo escritor (véase la nota de los contadores).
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
 */
#include "pulsador.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_timer.h"
#include "esp_log.h"

static const char *TAG = "pulsador";

#define NIVEL_PULSADO   0   /* Pulsador a masa con pull-up externa */
#define LONGITUD_COLA   32  /* Holgura para una ráfaga de rebotes  */

typedef struct {
    int64_t us;             /* Instante del flanco, en microsegundos */
} evento_t;

static pulsador_config_t cfg;
static QueueHandle_t cola;
/*
 * Contadores que se comparten. Cada uno tiene un solo escritor, para que no
 * se pierda ninguna actualización. Si escriben dos, uno puede leer el valor
 * y, antes de guardar el nuevo, el otro escribe el suyo, porque al primero
 * le quitan el procesador o porque el otro corre a la vez en el otro núcleo.
 * Al guardar, el primero borra lo que dejó el otro.
 *  - contador: solo la tarea del pulsador, al contar una pulsación.
 *  - base: solo quien pide la puesta a cero, la consola. No se borra la
 *    cuenta: se anota dónde estaba, y lo que se da es contador - base.
 *  - eventos_perdidos: solo la rutina de interrupción. La tarea no lo pone
 *    a cero: guarda cuántos ha escrito ya en la traza y escribe la
 *    diferencia.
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
static volatile uint32_t eventos_perdidos;

/* La base se lee antes que el contador: el contador solo crece y la base es
 * un valor que el contador ya tuvo, así que la resta nunca sale negativa,
 * la llame quien la llame. */
static uint32_t cuenta(void)
{
    const uint32_t b = base;
    return contador - b;
}

/*
 * Rutina de interrupción: anota el instante y lo entrega. Nada de trazas,
 * esperas ni trabajo. Si la cola está llena el evento se pierde y se
 * cuenta, para que la pérdida no sea silenciosa.
 */
static void IRAM_ATTR isr_pulsador(void *arg)
{
    (void)arg;
    const evento_t e = { .us = esp_timer_get_time() };
    BaseType_t despertada = pdFALSE;
    if (xQueueSendFromISR(cola, &e, &despertada) != pdTRUE) {
        eventos_perdidos++;
    }
    if (despertada) {
        portYIELD_FROM_ISR();
    }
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
    uint32_t perdidos_escritos = 0;     /* Flancos perdidos ya trazados */
    evento_t e;

    for (;;) {
        xQueueReceive(cola, &e, portMAX_DELAY);

        char marca;
        if (e.us - ultimo_us < guarda_us) {
            marca = '.';                    /* Rebote: dentro de la guarda */
        } else {
            /* El instante se anota aunque la confirmación lo rechace: así la
             * guarda empieza a contar en él y el resto de la ráfaga se
             * descarta como rebote. */
            ultimo_us = e.us;
            if (sigue_pulsado(e.us + confirmacion_us)) {
                marca = '*';                /* Pulsación nueva             */
                contador++;
            } else {
                marca = 'x';                /* Suelta: el pin ya no está pulsado */
            }
        }

        if (cfg.trazar_flancos) {
            ESP_LOGI(TAG, "flanco t=%lld us  %c", e.us, marca);
        }
        if (marca == '*') {
            ESP_LOGI(TAG, "pulsacion %lu", (unsigned long)cuenta());
            if (cfg.al_pulsar != NULL) {
                cfg.al_pulsar(cfg.arg);
            }
        }
        /* Se lee una vez: la ISR puede cambiarlo entre la comparación y la traza. */
        const uint32_t perdidos = eventos_perdidos;
        if (perdidos != perdidos_escritos) {
            ESP_LOGW(TAG, "cola llena: %lu flancos perdidos",
                     (unsigned long)(perdidos - perdidos_escritos));
            perdidos_escritos = perdidos;
        }
    }
}

esp_err_t pulsador_iniciar(const pulsador_config_t *config)
{
    if (config == NULL || config->guarda_ms == 0 || config->confirmacion_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    cfg = *config;

    /* La cola se crea antes de instalar la interrupción que la usa. */
    cola = xQueueCreate(LONGITUD_COLA, sizeof(evento_t));
    if (cola == NULL) {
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

    ESP_LOGI(TAG, "pulsador en GPIO%d, guarda %lu ms, confirmacion a %lu ms%s", cfg.pin,
             (unsigned long)cfg.guarda_ms, (unsigned long)cfg.confirmacion_ms,
             cfg.trazar_flancos ? ", trazando flancos" : "");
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
