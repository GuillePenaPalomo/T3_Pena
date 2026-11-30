/*
 * medida.c — Periodo y jitter de una activación periódica (P2 y P4).
 *
 * La forma de medir es la de U3-S5: el periodo se mide entre dos
 * activaciones seguidas, y el jitter es la diferencia entre el intervalo
 * máximo y el mínimo. La media dice si el periodo es el pedido; el máximo,
 * si se cumple también en el peor caso.
 */
#include "medida.h"

#include <inttypes.h>
#include <stdio.h>

#include "esp_timer.h"

static void vaciar(medida_ventana_t *v)
{
    v->n = 0;
    v->suma_us = 0;
    v->minimo_us = UINT32_MAX;
    v->maximo_us = 0;
    v->tardias = 0;
}

void medida_iniciar(medida_ventana_t *v, uint32_t intervalos, uint32_t contexto)
{
    v->objetivo = (intervalos == 0) ? 1 : intervalos;
    v->contexto = contexto;
    v->anterior_us = 0;
    vaciar(v);
}

bool medida_anotar(medida_ventana_t *v, int64_t instante_us, bool tardia,
                   medida_resumen_t *resumen)
{
    if (v->anterior_us == 0) {
        v->anterior_us = instante_us;   /* origen del primer intervalo */
        return false;
    }
    const int64_t intervalo = instante_us - v->anterior_us;
    v->anterior_us = instante_us;
    /* Un intervalo de más de 71 minutos no cabe en 32 bits: no ocurre con
     * los periodos del taller, y si ocurriera se recorta. */
    const uint32_t us = (intervalo > (int64_t)UINT32_MAX) ? UINT32_MAX : (uint32_t)intervalo;

    if (us < v->minimo_us) {
        v->minimo_us = us;
    }
    if (us > v->maximo_us) {
        v->maximo_us = us;
    }
    v->suma_us += us;
    v->n++;
    if (tardia) {
        v->tardias++;
    }

    if (v->n < v->objetivo) {
        return false;
    }
    resumen->intervalos = v->n;
    resumen->medio_us = (uint32_t)(v->suma_us / v->n);
    resumen->minimo_us = v->minimo_us;
    resumen->maximo_us = v->maximo_us;
    resumen->tardias = v->tardias;
    resumen->contexto = v->contexto;
    resumen->fin_us = instante_us;
    vaciar(v);  /* la activación de ahora queda como origen de la siguiente */
    return true;
}

/* Milisegundos con tres decimales y coma decimal, como en los ejemplos de
 * la unidad: «10,002». */
static void ms(char *destino, size_t tam, uint32_t us)
{
    snprintf(destino, tam, "%" PRIu32 ",%03" PRIu32, us / 1000, us % 1000);
}

void medida_escribir(const char *etiqueta, const medida_resumen_t *r, bool con_tardias)
{
    char medio[16], minimo[16], maximo[16], jitter[16];
    ms(medio, sizeof medio, r->medio_us);
    ms(minimo, sizeof minimo, r->minimo_us);
    ms(maximo, sizeof maximo, r->maximo_us);
    ms(jitter, sizeof jitter, r->maximo_us - r->minimo_us);
    printf("  %-22s medio %s ms  min %s ms  max %s ms  jitter %s ms", etiqueta, medio, minimo,
           maximo, jitter);
    if (con_tardias) {
        printf("  activaciones tardias %" PRIu32, r->tardias);
    }
    printf("  (%" PRIu32 " intervalos, hace %lld s)\n", r->intervalos,
           (long long)((esp_timer_get_time() - r->fin_us) / 1000000));
}
