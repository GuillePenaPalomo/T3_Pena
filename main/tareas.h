/*
 * tareas.h — Prioridad, núcleo y pila de cada tarea del Taller 3.
 *
 * Es el ÚNICO sitio del proyecto donde aparece una prioridad, una afinidad
 * o un tamaño de pila. Los componentes no lo incluyen: reciben esos datos
 * como parámetros de inicialización desde main.c, igual que los pines. La
 * tabla de tareas del README copia estos valores y añade la marca de agua
 * medida con el comando «tareas».
 *
 * Criterio (U3-S5): a plazo más corto, más prioridad. Las cifras de cada
 * plazo y su porqué están en el README, en «Prioridades».
 *
 * Regla del taller: todas las tareas que tienen que seguir funcionando
 * cuando la carga acapara el núcleo 0 (modo de inanición) tienen más
 * prioridad que la carga en ese modo, PRIO_CARGA_INANICION. Solo quedan por
 * debajo la otra tarea de carga, la tarea de servicio de los temporizadores
 * software (prioridad 1) y la tarea inactiva del núcleo 0: son las que la
 * prueba quiere dejar sin procesador.
 *
 * Tareas del sistema que conviene tener presentes: la de esp_timer, con
 * prioridad 22 y fijada al núcleo 0 por omisión; la de servicio de los
 * temporizadores software, con prioridad 1, que sdkconfig.defaults fija al
 * núcleo 0; y las inactivas, con prioridad 0, una por núcleo.
 */
#pragma once

#include "freertos/FreeRTOS.h"

/* Núcleos. La carga y lo que se mide frente a ella, en el 0. Las tareas que
 * observan y cuyo trabajo no se mide, en el 1: así observar no altera lo que
 * se observa. */
#define NUCLEO_CARGA          0
#define NUCLEO_OBSERVACION    1
#define SIN_AFINIDAD          tskNO_AFFINITY

/* Pulsador (P3): confirma una pulsación unas decenas de milisegundos después
 * del flanco. Es el plazo más corto de las tareas propias. Valor del
 * Taller 1.
 *
 * Va fijada al núcleo 0 porque su rutina de interrupción se ejecuta en él:
 * se instala desde app_main, que se ejecuta en el núcleo 0. En el otro
 * núcleo, a la latencia se sumaría el aviso de un núcleo a otro. Con 6 tiene
 * más prioridad que todas las demás tareas propias que pueden ejecutarse en
 * el núcleo 0: muestreo (5), consola y salida (4, sin afinidad) y la carga,
 * también en inanición (3). */
#define PRIO_PULSADOR         6
#define NUCLEO_PULSADOR       NUCLEO_CARGA
#define PILA_PULSADOR         3072

/* Muestreo del sensor (P2): el instante de cada muestra tiene que llegar a
 * su hora, con un margen de pocos milisegundos. Va en el núcleo de la carga,
 * por encima de ella. */
#define PRIO_MUESTREO         5
#define NUCLEO_MUESTREO       NUCLEO_CARGA
#define PILA_MUESTREO         4096

/* Medida de los temporizadores (P4): recoge los instantes que le mandan las
 * dos funciones de respuesta. Tiene que vaciar la cola antes de que se
 * llene. No se mide su propio retraso: el instante ya viene tomado. */
#define PRIO_MEDIDA_TEMPO     5
#define NUCLEO_MEDIDA_TEMPO   NUCLEO_OBSERVACION
#define PILA_MEDIDA_TEMPO     3072

/* Salida modulada (P3): aplica un cambio de modo o de ciclo de trabajo. Su
 * plazo es el de la vista de una persona, unas décimas de segundo. */
#define PRIO_SALIDA           4
#define NUCLEO_SALIDA         SIN_AFINIDAD
#define PILA_SALIDA           3072

/* Consola: responde a lo que se teclea, también a escala humana. Por encima
 * de la carga en inanición, para que siga respondiendo en ese modo. */
#define PRIO_CONSOLA          4
#define NUCLEO_CONSOLA        SIN_AFINIDAD
#define PILA_CONSOLA          4096

/* Informe de la carga (P1): una línea por segundo con lo que ha avanzado
 * cada tarea de carga. */
#define PRIO_INFORME_CARGA    4
#define NUCLEO_INFORME_CARGA  NUCLEO_OBSERVACION
#define PILA_INFORME_CARGA    3072

/* Aviso por umbral (P1): segundo lector del registro, cada 97 ms. Su plazo
 * es el de una persona que lee el aviso. Observa, así que va en el núcleo 1.
 * Con prioridad 4 quedan libres en ese núcleo las prioridades 1, 2 y 3 para
 * las tres tareas de la inversión de prioridad (P2). */
#define PRIO_AVISO            4
#define NUCLEO_AVISO          NUCLEO_OBSERVACION
#define PILA_AVISO            3072

/* Guardiana de los sucesos (P4): la única que escribe cada medida y cada
 * flanco. Tiene que seguir escribiendo con la carga en inanición: con 4 está
 * por encima de la carga en ese modo (3). Va en el núcleo 0 y por debajo de
 * quienes le envían desde ese núcleo, muestreo (5) y la tarea del pulsador
 * (6) con su rutina, así que no retrasa el periodo del sensor ni la latencia
 * de P3. No va en el núcleo 1 porque cada línea, unos 5 ms, se metería en
 * las pruebas de P2. Más pila: escribe con printf y coma flotante. */
#define PRIO_GUARDIANA        4
#define NUCLEO_GUARDIANA      NUCLEO_CARGA
#define PILA_GUARDIANA        4096

/* Inversión de prioridad (P2): tres tareas en un mismo núcleo, que solo se
 * ejecutan durante una prueba lanzada desde la consola. Van en el núcleo 1
 * porque en el 0 están la carga (2 y 3, con ráfagas de 20 ms) y la tarea de
 * servicio de los temporizadores (1). En el 1, ninguna otra tarea que pueda
 * ejecutarse en él tiene prioridad entre 1 y 3, y todas las demás tareas
 * propias que pueden ejecutarse allí tienen 4 o más y se ejecutan solo un
 * momento cada vez (aviso, informe_carga, medida_tempo y las sin afinidad). */
#define NUCLEO_INVERSION      NUCLEO_OBSERVACION
#define PRIO_INV_BAJA         1
#define PRIO_INV_MEDIA        2
#define PRIO_INV_ALTA         3
#define PILA_INVERSION        3072

/* Carga (P1): cálculo de fondo, sin plazo. Por encima de la tarea inactiva y
 * de la de servicio de los temporizadores (1), como pide P4, y por debajo de
 * todas las demás. En inanición, carga_b sube a PRIO_CARGA_INANICION y deja
 * de bloquearse. En corregida, conserva esa prioridad y vuelve a bloquearse. */
#define PRIO_CARGA            2
#define PRIO_CARGA_INANICION  3
#define NUCLEO_CARGA_TAREAS   NUCLEO_CARGA
#define PILA_CARGA            3072
