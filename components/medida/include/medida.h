/*
 * medida.h — Periodo y jitter de una activación periódica (P2 y P4).
 *
 * Se anota el instante de cada activación, tomado con esp_timer_get_time()
 * justo al activarse. Cada intervalo entre dos activaciones seguidas entra
 * en una ventana de un número fijo de intervalos. Cuando la ventana se
 * llena, sale un resumen: intervalo medio, mínimo y máximo, jitter (máximo
 * menos mínimo) y activaciones tardías, y la ventana vuelve a empezar.
 *
 * Una ventana la escribe una sola tarea. El resumen es una copia: quien lo
 * recibe puede pasarlo a otra tarea sin compartir la ventana.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t intervalos;    /* Intervalos que resume                         */
    uint32_t medio_us;
    uint32_t minimo_us;
    uint32_t maximo_us;
    uint32_t tardias;       /* xTaskDelayUntil() devolvió pdFALSE            */
    uint32_t contexto;      /* Lo que la aplicación quiera: aquí, el modo de
                               la carga durante toda la ventana              */
    int64_t  fin_us;        /* Instante de la última activación de la ventana */
} medida_resumen_t;

typedef struct {
    uint32_t objetivo;      /* Intervalos por ventana                        */
    uint32_t n;
    uint64_t suma_us;
    uint32_t minimo_us;
    uint32_t maximo_us;
    uint32_t tardias;
    uint32_t contexto;
    int64_t  anterior_us;   /* 0: todavía no hay activación anterior         */
} medida_ventana_t;

/* Empieza una ventana vacía. La activación siguiente solo sirve de origen
 * del primer intervalo. */
void medida_iniciar(medida_ventana_t *v, uint32_t intervalos, uint32_t contexto);

/* Anota una activación. Devuelve true si con ella se ha llenado la ventana:
 * entonces copia el resumen en «resumen» y empieza la siguiente ventana, que
 * toma esta activación como origen. */
bool medida_anotar(medida_ventana_t *v, int64_t instante_us, bool tardia,
                   medida_resumen_t *resumen);

/* Escribe un resumen en una línea, con los tiempos en milisegundos. Las
 * activaciones tardías solo se escriben si «con_tardias»: no tienen sentido
 * para un temporizador. */
void medida_escribir(const char *etiqueta, const medida_resumen_t *r, bool con_tardias);
