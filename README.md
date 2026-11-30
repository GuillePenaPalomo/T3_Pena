# SEyTR_T2_freertos

Código de referencia del **Taller 2 · FreeRTOS: tareas, prioridades y temporización** de Sistemas Empotrados y de Tiempo Real.

Parte del código de referencia del Taller 1 y reúne en un solo proyecto de ESP-IDF las cuatro prácticas del taller, cada una en su componente:

| Práctica | Componente | Qué hace |
| --- | --- | --- |
| P1 · Tareas y prioridades | `carga` | Dos tareas de cálculo en el núcleo 0, con cuatro modos: parada, turnos, inanición y corregida |
| P2 · Tarea periódica con el sensor | `muestreo`, `medida` | Lee el BME280 con espera absoluta y mide el periodo, el *jitter* y las activaciones tardías |
| P3 · Salida modulada con LEDC | `salida_modulada`, `pulsador` | Brillo del LED con LEDC, cinco modos que se recorren con el pulsador, uno con transición por hardware |
| P4 · Temporizadores | `temporizadores`, `medida` | Alarma de `esp_timer` y temporizador software con el mismo periodo, y su *jitter* con carga y sin ella |
| Integración | `consola`, `main/comandos.c` | Un comando por prueba, la lista de tareas y el reparto del procesador |

Los componentes `consola`, `pulsador` y `sensor_bme280` son los del Taller 1, con los cambios que se indican al principio de cada fichero. El de la salida digital, `salida_led`, desaparece: su pin pasa a LEDC.

No es la única forma correcta de resolver el taller. Tómalo como una referencia con la que contrastar tu solución, y como punto de partida para el proyecto final.

## Hardware

El del Taller 1, sin cambios:

- Placa **ESP32-S3-DevKitC-1**, o una equivalente con el mismo chip.
- LED con su resistencia limitadora, de unos cientos de ohmios.
- Pulsador, con una resistencia de *pull-up* de 10 kΩ a 3V3.
- Módulo **BME280** con las resistencias de *pull-up* del bus incorporadas.

### Asignación de pines

Es la misma que declara `main/pines.h`, el único fichero del proyecto donde aparece un número de pin.

| Señal | GPIO | Conexión |
| --- | --- | --- |
| LED | 4 | Pin → resistencia → ánodo del LED; cátodo a GND. Ahora lo gobierna LEDC |
| Pulsador | 5 | Pin → pulsador → GND, y resistencia de 10 kΩ del pin a 3V3. En reposo lee 1 y pulsado lee 0 |
| I2C SCL | 6 | SCL del módulo BME280 |
| I2C SDA | 7 | SDA del módulo BME280 |
| Alimentación del sensor | 3V3 | VCC del módulo. **Nunca 5 V** |
| Masa | GND | GND del módulo, común con la placa |

**Monta y recablea siempre con la placa desconectada del USB.**

Sin el sensor, el programa arranca igual: la tarea de P2 mide su periodo sin leer nada, y el arranque dice que el sensor no responde.

## Compilar, grabar y monitorizar

Con ESP-IDF v6.1 y la extensión de VS Code, como en el resto de la asignatura: fija el destino `esp32s3` y el puerto en la barra inferior, y usa «ESP-IDF: Build, Flash and Start a Monitor on Your Device». Conecta la placa por el conector USB marcado como UART, que es por donde lee la consola.

`sdkconfig.defaults` fija el chip, el *tick* a 1000 Hz, las herramientas de inspección de FreeRTOS que usa el comando `tareas` y la afinidad de la tarea de servicio de temporizadores de P4. **Solo se aplica cuando se genera la configuración**: al fijar el destino o tras borrar `build/`. Si lo cambias con el proyecto ya configurado, vuelve a fijar el destino. La primera línea del programa dice a qué frecuencia va el *tick*, y si no es 1000 Hz avisa.

Al arrancar puede salir un aviso de `spi_flash`: `Detected size(16384k) larger than the size in the binary image header(2048k)`. Dice que la memoria *flash* de la placa es mayor que la que declara la configuración de partida, 2 MB, y que el programa usa solo esos 2 MB. No afecta al taller: el programa cabe de sobra.

## Comandos de la consola

Se teclean en el monitor y se envían con Intro.

| Comando | Práctica | Qué hace |
| --- | --- | --- |
| `ayuda` | | Lista los comandos |
| `estado` | | Modo de la carga, LED, pulsaciones, periodo de los temporizadores y última medida del sensor |
| `carga` · `carga parada` · `carga turnos` · `carga inanicion` · `carga corregida` | P1 | Consulta o cambia el modo de la carga |
| `muestreo` | P2 | Último resumen de periodo y *jitter* del sensor con cada modo de la carga |
| `led` · `led siguiente` · `led <0-100>` | P3, P4 | Estado del LED, modo siguiente, como el pulsador, o un ciclo de trabajo fijo en porcentaje |
| `periodo <ms>` | P4 | Periodo de los dos temporizadores, entre 1 y 1000 ms |
| `temporizadores` | P4 | Último resumen de periodo y *jitter* de cada temporizador con cada modo de la carga |
| `tareas` | Integración | Lista de tareas, reparto del procesador, carga de cada núcleo y pila de cada tarea propia |
| `contador` · `contador cero` | | Pulsaciones válidas |
| `trazas <etiqueta> <nivel>` | | Nivel de trazas de un módulo: `no`, `error`, `aviso` o `info`. Por ejemplo, `trazas carga no`. Las etiquetas son `carga`, `muestreo`, `salida`, `pulsador`, `temporizadores`, `bme280`, `consola` y `main`, y `*` las cambia todas |

## Tabla de tareas

La prioridad, el núcleo y la pila de cada tarea están en `main/tareas.h`, el único fichero donde aparecen. La marca de agua es el mínimo de pila que le ha quedado libre a la tarea, en bytes, medido con `uxTaskGetStackHighWaterMark()` en el comando `tareas` con todo el programa en marcha: la carga en turnos, el LED en transición y después de usar todos los comandos. Es la medida de una prueba en placa, no un valor garantizado: con otro uso puede bajar algo, y por eso cada pila deja un margen amplio.

| Tarea | Prioridad | Activación | Núcleo | Pila (bytes) | Marca de agua (bytes) | Razón de la prioridad |
| --- | --- | --- | --- | --- | --- | --- |
| `pulsador` | 6 | Flanco del pulsador | Sin afinidad | 3072 | 1904 | Confirma la pulsación unas decenas de milisegundos después del flanco: el plazo más corto |
| `muestreo` | 5 | Periódica, 1000 ms | 0 | 4096 | 2608 | El instante de cada muestra tiene que llegar a su hora, con un margen de pocos milisegundos |
| `medida_tempo` | 5 | Cada muestra de los temporizadores, cada 10 ms por cada uno | 1 | 3072 | 2232 | Tiene que vaciar su cola antes de que se llene |
| `salida` | 4 | Orden de cambio del LED | Sin afinidad | 3072 | 1616 | Responde a una persona: unas décimas de segundo |
| `consola` | 4 | Línea tecleada | Sin afinidad, hasta que usa la coma flotante (véase «La lista de tareas») | 4096 | 2416 | Responde a una persona. Por encima de la carga en inanición |
| `informe_carga` | 4 | Periódica, 1000 ms | 1 | 3072 | 1656 | Una línea por segundo; por encima de la carga en inanición |
| `carga_a`, `carga_b` | 2 (`carga_b`, 3 en inanición y corregida) | Ciclo de 47 ms: 20 de cálculo y 27 bloqueadas | 0 | 3072 | 2344 y 2336 | Cálculo de fondo, sin plazo |

Tareas del sistema que aparecen en la lista: `ipc0` e `ipc1`, que ESP-IDF usa para pedir trabajo de un núcleo a otro; `esp_timer`, con prioridad 22 y fijada al núcleo 0 por omisión; `Tmr Svc`, la tarea de servicio de los temporizadores software, con prioridad 1 y fijada al núcleo 0 por `sdkconfig.defaults`; e `IDLE0` e `IDLE1`, con prioridad 0.

### Prioridades

El criterio es el de U3-S5: **a plazo más corto, más prioridad**, y la importancia no cuenta.

- La **carga** es cálculo de fondo: nadie espera su resultado en un plazo. Por eso va en lo más bajo que permite la prueba: por encima de la tarea inactiva y de la de servicio de temporizadores (1), como pide P4, y por debajo de todas las demás tareas propias.
- **Todas las tareas que deben seguir funcionando en inanición tienen más prioridad que la carga en ese modo**, 3. Solo quedan por debajo `carga_a`, `Tmr Svc` e `IDLE0`, que son las que la prueba quiere dejar sin procesador. La consola no tiene afinidad, y mientras el núcleo 1 tenga tiempo libre se ejecutaría en él aunque tuviera menos prioridad que la carga (U3-S3). Con 4, sigue respondiendo también cuando le toca el núcleo 0, sin depender de dónde se ejecute.
- El **muestreo** va en el núcleo de la carga, como pide P2, y por encima de ella, porque su plazo, el de tomar la muestra a su hora, es más corto que cualquiera de la carga. La extensión de P2 invierte esta relación: cambia `PRIO_MUESTREO` a 1 en `tareas.h` y compara.
- El **pulsador** conserva la prioridad del Taller 1, la más alta de las propias.
- Las tareas que **observan**, el informe de la carga y la medida de los temporizadores, van fijadas al núcleo 1. Así no compiten con lo que miden, y la medida de los temporizadores no altera el instante, que ya viene tomado.

## P1 · Tareas y prioridades

**Qué se construye.** Dos tareas, `carga_a` y `carga_b`, fijadas al núcleo 0 con `xTaskCreatePinnedToCore()`. Cada 47 ms calculan durante 20 ms y se bloquean el resto. Cuentan el trabajo que hacen en milisegundos de procesador propio, y `informe_carga`, en el núcleo 1, escribe cada segundo cuánto ha avanzado cada una. El comando `carga` cambia de modo sin compilar.

**Decisiones.**

- La ráfaga se mide en tiempo de reloj, como las tareas de cálculo de U3-S3: con las dos turnándose, una ráfaga medida en tiempo propio duraría el doble.
- La espera, 27 ms, es más larga que la ráfaga. Así, aunque las dos ráfagas quedaran desfasadas, juntas no cubrirían el ciclo, y la tarea inactiva del núcleo siempre tendría tiempo.
- Las dos tareas siguen la misma rejilla, los múltiplos de 47 en la cuenta de *ticks*, y empiezan sus ráfagas en el mismo *tick*. Así compiten en la misma ventana, el planificador las turna mientras las dos están listas, y el tiempo libre queda en un solo bloque al final de cada ciclo. Al entrar en un modo con ráfagas, cada tarea espera al comienzo del ciclo siguiente.
- **El ciclo, 47 ms, no es divisor del periodo del sensor, 1000 ms, ni múltiplo del de los temporizadores, 10 ms.** Si lo fuera, cada activación caería siempre en el mismo punto del ciclo de la carga: o siempre fuera de la ráfaga, o siempre igual de dentro. El retraso sería constante y no se vería en el *jitter*, que compara un intervalo con otro. Con 47 ms, cada activación cae en un punto distinto del ciclo.
- En inanición, `carga_b` sube a prioridad 3 con `vTaskPrioritySet()` y deja de bloquearse. En corregida, conserva la prioridad 3, pero vuelve a su ráfaga y su espera: es la corrección del paso 5 de P1. Al volver a turnos, baja a 2. Si al volver de su espera `xTaskDelayUntil()` devuelve `pdFALSE`, la tarea vuelve a la rejilla en lugar de recuperar los ciclos perdidos: `carga_a`, tras unos segundos sin procesador, los ejecutaría seguidos sin dejar tiempo libre.
- La carga arranca parada, para que P2 y P4 midan primero sin ella.

**Qué deberías ver.**

- **Turnos.** Los dos contadores avanzan lo mismo, algo más de 200 ms por segundo cada uno: 20 ms de reloj compartidos entre dos dan 10 ms de procesador por ciclo de 47 ms, unos 213 ms por segundo. Avanzan porque ninguna acapara el núcleo, y mientras coinciden listas el planificador las turna en cada *tick*. No sale ningún aviso.
- **Inanición.** El contador de `carga_a` se queda en 0 y el de `carga_b` se acerca a 1000 ms por segundo. Unos 5 s después sale el aviso del *watchdog* de tareas: «Task watchdog got triggered. The following tasks/users did not reset the watchdog in time:», con `IDLE0 (CPU 0)`, después «Tasks currently running:», con `CPU 0: carga_b`, y la traza de llamadas del núcleo 0 («Print CPU 0 (current core) backtrace» o «Print CPU 0 backtrace», según el núcleo que atienda el aviso). Se repite mientras dure el modo, y la placa no se reinicia, porque con la configuración de partida el aviso no provoca pánico. La consola sigue respondiendo.
- **Corregida.** `carga_b` calcula primero en cada ciclo, porque tiene más prioridad, y `carga_a` cuando aquella se bloquea. Los dos contadores avanzan, unos 425 ms por segundo cada uno, porque ya no comparten la ráfaga, y el aviso deja de salir: la tarea inactiva tiene los 7 ms que quedan de cada ciclo. Bloquearse corrige la inanición aunque las prioridades sigan siendo distintas.
- **De vuelta a turnos**, los dos contadores vuelven a avanzar a la par.

**Observado en placa.** Como se espera en los cuatro modos, con un detalle en turnos: cada contador avanza algo más de lo calculado. La ráfaga solo mira el reloj entre una unidad de trabajo y la siguiente, así que la unidad que está en curso cuando vence la ráfaga se termina igual, y eso añade, de media, medio milisegundo de procesador por tarea y ciclo. En inanición, el primer aviso sale unos 5 s después del cambio de modo y se repite cada 5 s, con `IDLE0 (CPU 0)`, `CPU 0: carga_b` y una traza que pasa por `trabajar_unidad` y `tarea_carga`, en `carga.c`. La consola sigue respondiendo, y `tareas` da el núcleo 0 al 100 %. En corregida, los avisos cesan.

## P2 · Tarea periódica con el sensor

**Qué se construye.** La tarea `muestreo`, fijada al núcleo 0 con prioridad 5, espera con `xTaskDelayUntil()` y en cada activación lee el sensor con `sensor_bme280_medir()`. El componente del sensor ya no tiene tarea propia ni deja una traza por medida.

**Cómo se mide.** El instante de cada activación se toma con `esp_timer_get_time()` justo al volver de la espera y antes de leer el sensor. Si se tomara después, el intervalo incluiría la variación de la lectura, que espera unos 10 ms a que termine la conversión. Cada 50 intervalos sale un resumen: medio, mínimo, máximo, *jitter*, que es el máximo menos el mínimo, y activaciones tardías, o rebases del periodo, las veces que `xTaskDelayUntil()` devolvió `pdFALSE`. Solo se escribe el resumen, no una traza por activación, que alteraría lo que se mide. Cada resumen se hace entero con un mismo modo de la carga: si el modo cambia a mitad, la medida vuelve a empezar. El comando `muestreo` da el último resumen con cada modo.

**Periodo de muestreo: 1 s.** La temperatura y la humedad de una sala cambian mucho más despacio. Para monitorización meteorológica, la hoja de datos de Bosch propone una medida por minuto. Se baja de los 2 s del Taller 1 para que una medida de 50 intervalos dure menos de un minuto y quepa, sin carga y con ella, en el tramo de P2.

**Qué deberías ver.** El intervalo medio, en 1000 ms. Sin carga y con la carga en turnos, *jitter* pequeño y ninguna activación tardía: la tarea tiene más prioridad que la carga y la expulsa en cuanto despierta. Con la prioridad invertida, la extensión, una activación que cae dentro de una ráfaga espera a que las dos tareas de carga se bloqueen, hasta unos 20 ms, y otra que cae fuera no espera. Como cada activación cae en un punto distinto del ciclo de la carga, los intervalos van de unos 980 a unos 1020 ms, y el *jitter* puede llegar a unos 40 ms.

**Observado en placa.** Como se espera. Sin carga y con la carga en turnos, el intervalo medio sale en 1000 ms, el *jitter* en milésimas de milisegundo y ninguna activación tardía. Con la prioridad invertida, el *jitter* sube a varias decenas de milisegundos, sin pasar del máximo calculado, la media sigue en 1000 ms y tampoco hay activaciones tardías. Si la carga pasa menos de 50 s en un modo, como suele ocurrir con la inanición y la corregida, no sale ningún resumen con ese modo: cada uno necesita 50 intervalos seguidos con el mismo modo. Sin el sensor, los resúmenes salen igual, y `muestreo` no da la línea de lecturas fallidas.

## P3 · Salida modulada con LEDC

**Qué se construye.** El LED pasa a LEDC, con un temporizador en `LEDC_LOW_SPEED_MODE`, el único modo del ESP32-S3, y un canal en su pin. Cinco modos, que se recorren con el pulsador: apagado, 10 %, 50 %, 100 % y transición, en la que el brillo sube y baja solo, por hardware, con `ledc_set_fade_time_and_start()` y `LEDC_FADE_NO_WAIT`. El comando `led <0-100>` fija un ciclo de trabajo, en modo manual, y la pulsación siguiente vuelve a apagado.

**Una sola tarea maneja LEDC**, la tarea `salida`, como en el ejemplo de U3-S6. El pulsador, la consola y la interrupción de fin de transición le piden los cambios por una cola, sin esperar. La rutina de interrupción del pulsador sigue siendo la del Taller 1: avisa a la tarea `pulsador`, que hace el antirrebote y, en cada pulsación válida, pide a `salida` el modo siguiente. Hay dos razones para no llamar a LEDC desde varias tareas:

- `ledc.h` declara seguras entre tareas `ledc_set_duty_and_update()` y `ledc_set_fade_time_and_start()`, pero no `ledc_fade_stop()`, que hay que llamar antes de cambiar el ciclo de trabajo durante una transición.
- `ledc_set_duty_and_update()` espera a que termine la transición en curso: toma un semáforo que la interrupción de LEDC devuelve al final de la transición (`ledc.c`). Llamada desde la consola, la dejaría sin responder mientras dura.

**Frecuencia: 5 kHz.** Muy por encima de la frecuencia a la que el ojo distingue el parpadeo: se ve la luz media.

**Resolución: 13 bits.** El temporizador cuenta 2^bits niveles en cada periodo, así que necesita un reloj de al menos frecuencia × 2^bits. Con el reloj de 80 MHz, a 5 kHz caben 16 000 niveles: 13 bits, que son 8192, caben, y 14, que son 16 384, no. Es la resolución más alta posible a esa frecuencia, y da transiciones sin saltos visibles. El 100 % es el ciclo de trabajo 8192. Con 14 bits, el máximo sería 2^14 − 1, porque 2^14 desborda el contador interno. Si pides en el menú una combinación que no cabe, el arranque dice que `salida_modulada` no arranca y el controlador escribe el motivo. El resto del programa funciona: `led` dice que LEDC no está iniciado, y cada pulsación escribe un aviso de que se ignora.

**Qué deberías ver.** Cada pulsación pasa al modo siguiente, sin saltarse ninguno, y el monitor escribe el modo y el ciclo de trabajo. La transición sube y baja sin parpadeo visible, y cada tramo dura unos 1,64 s, no los 1,5 pedidos. El tiempo real puede apartarse del pedido, como explica `ledc.h`, y aquí se puede calcular con `ledc.c`: 1,5 s a 5 kHz son 7500 periodos, menos que los 8192 niveles del tramo, así que LEDC avanza un nivel por periodo, y 8192 periodos a 5 kHz son 1,64 s. Una pulsación a mitad de una transición la corta y pasa a apagado.

**Observado en placa.** Como se espera: ningún modo saltado ni repetido, la transición sin parpadeo, y cada tramo con la duración calculada, sin diferencias apreciables entre uno y otro. Una pulsación a mitad de una subida o de una bajada deja el LED apagado, y la consola responde enseguida aunque haya una transición en curso. Con 14 bits a 5 kHz, el controlador escribe `requested frequency 5000 and duty resolution 14 can not be achieved, try reducing freq_hz or duty_resolution` y el arranque, `salida_modulada: no arranca (ESP_FAIL)`.

## P4 · Temporizadores

**Qué se construye.** Una alarma periódica de `esp_timer`, creada con `esp_timer_create()` y arrancada con `esp_timer_start_periodic()`, con el periodo en microsegundos, y un temporizador software de FreeRTOS, creado con `xTimerCreate()`, periódico, y arrancado con `xTimerStart()`, con el periodo en *ticks*. Los dos, de 10 ms. Cada función de respuesta toma el instante y lo manda, con su origen, a la tarea `medida_tempo` por una cola, sin esperar. La tarea calcula el periodo y el *jitter* de cada uno con la misma medida que P2. El comando `periodo <ms>` cambia el de los dos, con `esp_timer_restart()` y `xTimerChangePeriod()`, y la medida vuelve a empezar.

**Decisiones.**

- **Cola y no notificación**: la notificación no lleva el instante. La tarea de medida lo tomaría al despertar, y su propio retraso entraría en la medida de los dos temporizadores. Es la regla de U2-S2: si hace falta el instante, cola.
- **Las muestras que no caben en la cola se cuentan**, y la siguiente que entra lo indica: la medida empieza de nuevo en ella, porque una muestra perdida juntaría dos intervalos en uno.
- **Cada muestra del temporizador software lleva el periodo con que venció.** Tras `xTimerChangePeriod()`, la tarea de servicio puede ejecutar antes llamadas atrasadas con el periodo anterior, y esas muestras se descartan.
- **`Tmr Svc` al núcleo 0**, el de la carga, con `CONFIG_FREERTOS_TIMER_TASK_AFFINITY_CPU0=y` en `sdkconfig.defaults`. Por omisión no tiene afinidad, y se ejecutaría en el núcleo 1, donde la carga no la retrasa. La tarea de `esp_timer` ya está en el núcleo 0 por omisión.
- **El periodo, 10 ms**, como en la variante 9 de U3-S5. El ciclo de la carga, 47 ms, no es múltiplo suyo, así que los vencimientos caen en puntos distintos del ciclo y unos coinciden con la ráfaga y otros no (P1, «Decisiones»).

**Qué deberías ver.**

- **Sin carga**, los dos con el intervalo medio en 10 ms y *jitter* pequeño.
- **Con la carga en turnos**, la alarma sigue igual: la tarea de `esp_timer`, de prioridad 22, expulsa a la carga en cuanto vence. El temporizador software mantiene la media cerca de 10 ms, pero su *jitter* crece hasta unos 30 ms. La tarea de servicio, de prioridad 1, espera a que las dos tareas de carga se bloqueen, y entonces ejecuta seguidas las llamadas pendientes (`prvReloadTimer()` en `timers.c`). Eso da intervalos de casi 0 y otros de hasta la ráfaga más un periodo.
- **En inanición**, el temporizador software se para, porque `Tmr Svc` no llega a ejecutarse, y no hay resumen suyo con ese modo. Al salir de ese modo, `Tmr Svc` ejecuta de golpe todas las llamadas pendientes de esos segundos. Llegan cientos de muestras seguidas, y si `medida_tempo` no las saca a tiempo, el contador de muestras perdidas sube. La cola es común a los dos temporizadores, así que pueden perderse también muestras de la alarma. Es ese comportamiento, no un fallo de la medida. Los primeros resúmenes después de salir pueden salir alterados por esas muestras seguidas, con intervalos de casi 0: conviene esperar un par de segundos.

**Observado en placa.** Como se espera. La alarma no nota la carga, ni en turnos ni en inanición. El temporizador software, con la carga en turnos, da intervalos de casi 0 y otros de unos 30 ms ya desde el primer resumen después del cambio de modo. Al salir de una inanición de varios segundos se pierden casi todas las llamadas atrasadas del temporizador software, porque llenan la cola, y alguna muestra de la alarma. Los dos primeros resúmenes del temporizador software salen con una media de casi 0, formados por esas llamadas seguidas, y el tercero ya es normal. Con `periodo 25` y la carga en turnos, su *jitter* llega a la ráfaga más un periodo. Una vez, sin carga y mientras se usaba la consola, un resumen del temporizador software dio unos milisegundos de *jitter* en lugar de décimas. La tarea de servicio tiene prioridad 1 y cede el núcleo 0 a cualquier otra tarea que lo necesite, pero qué tarea fue en ese caso no se ha comprobado.

## La lista de tareas y el reparto del procesador

El comando `tareas` escribe:

1. La salida de `vTaskList()`: estado, prioridad, pila mínima libre, número y núcleo de cada tarea. Su búfer necesita unos 40 bytes por tarea, según su documentación en `task.h`.
2. La salida de `vTaskGetRunTimeStats()`: el tiempo de ejecución de cada tarea **desde el arranque**. Con dos núcleos, los porcentajes suman hasta 200 %.
3. La carga de cada núcleo **desde la vez anterior que se pidió `tareas`**: el 100 % menos lo que se ejecutó su tarea inactiva en ese intervalo. El reparto desde el arranque mezcla todos los modos que hayas usado, así que, para interpretar un modo, pide `tareas`, espera unos segundos en ese modo y vuelve a pedirlo. El contador de tiempo es de 32 bits en microsegundos y da la vuelta a los 71 minutos y medio, así que entre las dos lecturas no puede pasar más de eso.
4. La tabla de las tareas propias, con la prioridad, el núcleo, la pila asignada en `tareas.h`, la mínima libre y la usada. De ahí sale la marca de agua de la tabla de tareas.

**Observado en placa.** Como se espera: `Tmr Svc` en el núcleo 0 con prioridad 1, `esp_timer` en el núcleo 0 con prioridad 22, y con la carga en turnos el núcleo 0 algo por encima de lo que pide la carga, por la unidad de trabajo que se termina al final de cada ráfaga (P1) y por las otras tareas del núcleo, y el núcleo 1 casi libre. Un detalle: después de `estado`, `consola` aparece fijada al núcleo en que se estaba ejecutando, el 0 en la prueba, en `vTaskList()` y en la tabla de las tareas propias. `estado` escribe la medida del sensor con `%f`, y en el ESP32-S3 una tarea sin afinidad que usa la unidad de coma flotante queda fijada al núcleo en que se ejecuta («Floating Point Usage», en la página de FreeRTOS en ESP-IDF). No cambia la prueba: la consola sigue por encima de la carga en cualquier modo. Por la misma razón, `carga.c` no usa coma flotante.

## Configuración

«ESP-IDF: SDK Configuration Editor (Menuconfig)», menú **Taller 2 - FreeRTOS**:

| Opción | Por omisión | Para qué |
| --- | --- | --- |
| Ráfaga de cálculo de cada tarea de carga | 20 ms | Tiempo de reloj que calcula cada una en cada ciclo |
| Resto del ciclo, con las dos tareas bloqueadas | 27 ms | Tiempo libre del núcleo 0 en cada ciclo, en turnos. El ciclo no debe ser divisor de 1000 ms ni múltiplo de 10 |
| Periodo de muestreo del sensor | 1000 ms | P2 |
| Intervalos por resumen | 50 | De cada medida de periodo y *jitter*, en P2 y en P4 |
| Ventana de antirrebote y espera de confirmación | 30 y 20 ms | Las del Taller 1 |
| Trazar el instante de cada flanco | No | Como en el Taller 1 |
| Frecuencia y resolución de la salida modulada | 5000 Hz y 13 bits | P3 |
| Duración pedida de cada tramo de la transición | 1500 ms | P3. La real, con 13 bits a 5 kHz, es de 1,64 s |
| Periodo de los temporizadores | 10 ms | P4. Se cambia en ejecución con `periodo` |

## Estructura

```
SEyTR_T2_freertos/
├── CMakeLists.txt
├── sdkconfig.defaults
├── README.md
├── main/
│   ├── main.c              solo inicializa y arranca
│   ├── comandos.c/.h       tabla de comandos de esta aplicación
│   ├── pines.h             los pines, en un único sitio
│   ├── tareas.h            prioridades, núcleos y pilas, en un único sitio
│   └── Kconfig.projbuild   opciones del menú de configuración
└── components/
    ├── carga/              P1
    ├── muestreo/           P2
    ├── medida/             periodo y jitter, para P2 y P4
    ├── salida_modulada/    P3
    ├── temporizadores/     P4
    ├── pulsador/           del Taller 1
    ├── sensor_bme280/      del Taller 1, sin tarea propia
    └── consola/            del Taller 1
```

Los componentes no incluyen `pines.h` ni `tareas.h`: reciben su pin, su prioridad, su núcleo y su pila como parámetros de inicialización desde `main.c`.

## Fuentes

- Espressif, guía de programación de ESP-IDF v6.1 para ESP32-S3: [FreeRTOS en ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/system/freertos_idf.html), [vigilantes (*watchdogs*)](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/system/wdts.html), [LEDC](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/peripherals/ledc.html), [ESP Timer](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/system/esp_timer.html) y [sistema de compilación](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-guides/build-system.html), para cuándo se aplica `sdkconfig.defaults`.
- Espressif, código de ESP-IDF v6.1: [`task.h`](https://github.com/espressif/esp-idf/blob/v6.1/components/freertos/FreeRTOS-Kernel/include/freertos/task.h), para `xTaskDelayUntil()`, `vTaskList()` y `uxTaskGetStackHighWaterMark()`; [`timers.c`](https://github.com/espressif/esp-idf/blob/v6.1/components/freertos/FreeRTOS-Kernel/timers.c), para la recuperación de las llamadas pendientes; el [`Kconfig` de FreeRTOS](https://github.com/espressif/esp-idf/blob/v6.1/components/freertos/Kconfig), para la prioridad y la afinidad de la tarea de servicio de temporizadores; [`ledc.h`](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_driver_ledc/include/driver/ledc.h), para qué funciones de LEDC son seguras entre tareas; [`ledc.c`](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_driver_ledc/src/ledc.c), para la espera de `ledc_set_duty_and_update()` y la duración real de una transición; y [`task_wdt.c`](https://github.com/espressif/esp-idf/blob/v6.1/components/esp_system/task_wdt/task_wdt.c), para el texto del aviso del *watchdog*.
- R. Barry, [*Mastering the FreeRTOS Real Time Kernel*, capítulo 6](https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/ch06.md), sobre los temporizadores software y la tarea de servicio.
- Bosch Sensortec, [hoja de datos del BME280](https://www.bosch-sensortec.com/media/boschsensortec/downloads/datasheets/bst-bme280-ds002.pdf), para el modo forzado y la frecuencia de medida que propone para monitorización meteorológica.
- El código de referencia del Taller 1, `SEyTR_T1_perifericos`, y los ejemplos de la unidad: `SEyTR_planificacion_de_tareas` (U3-S3 y U3-S5) para la carga y la medida de periodo y *jitter*, y `SEyTR_depuracion_de_tareas` (U3-S6) para LEDC y la inspección de tareas.
