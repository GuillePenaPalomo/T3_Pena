# Taller 3 — Concurrencia: mutex, semáforos y colas

SEyTR · Máster Universitario en Robótica y Automática · UCLM · Curso 2026-27

**Integrante**: Guillermo De La Peña Palomo. Trabajo individual: el cableado, la codificación, las pruebas y la documentación son de la misma persona.

No se empieza de cero: se parte del código de referencia del Taller 2, que a su vez se construyó sobre la solución del Taller 1. Se reutilizan los siguientes componentes:

- **Del Taller 1**, ya adaptados en el Taller 2 con los cambios que se indican al principio de los ficheros: `pulsador`, que detecta las pulsaciones por interrupción y resuelve el rebote en una tarea; `sensor_bme280`, que inicializa el sensor y toma las medidas, ya sin tarea propia; y `consola`, que lee los comandos por la UART y los despacha según la tabla que le da la aplicación. En cambio, el componente de la salida digital, `salida_led`, desaparece y su pin pasa a LEDC.
- **Del Taller 2**: `carga`, con dos tareas de cálculo en un mismo núcleo; `muestreo`, la tarea periódica que lee el sensor; `medida`, que calcula el periodo y el *jitter*; `salida_modulada`, que gobierna el brillo del LED con LEDC y sustituye a `salida_led`; y `temporizadores`, que compara una alarma de `esp_timer` con un temporizador software de FreeRTOS.

Este repositorio reúne en un solo proyecto de ESP-IDF las cuatro prácticas del taller, cada una en su componente:

| Práctica | Componente | Qué hace |
| --- | --- | --- |
| P1 · Recurso compartido con mutex | `registro`, `aviso` | La última medida del sensor en un registro protegido con un mutex con plazo, y una tarea que avisa cuando la temperatura cruza un umbral |
| P2 · Inversión de prioridad | `inversion` | Tres tareas en el núcleo 1 que miden la espera de la alta con un semáforo binario y con un mutex como cerrojo |
| P3 · De la rutina de interrupción a la tarea | `pulsador` | La rutina avisa a la tarea con un semáforo binario; latencia de respuesta y contador de flancos |
| P4 · Colas | `guardiana` | Una tarea guardiana, la única que escribe los sucesos del sensor y del pulsador, que le llegan por una cola |
| Integración | `consola`, `main/comandos.c` | Un comando por prueba, la lista de tareas y el reparto del procesador |

## Índice

- [Hardware](#hardware)
  - [Tabla de pines](#tabla-de-pines)
- [Tabla de tareas](#tabla-de-tareas)
  - [La lista de tareas](#la-lista-de-tareas)
- [Tabla de recursos y mecanismos](#tabla-de-recursos-y-mecanismos)
- [Compilar, grabar y monitorizar](#compilar-grabar-y-monitorizar)
- [P1 · Recurso compartido con mutex](#p1--recurso-compartido-con-mutex)
- [P2 · Inversión de prioridad](#p2--inversión-de-prioridad)
- [P3 · De la rutina de interrupción a la tarea](#p3--de-la-rutina-de-interrupción-a-la-tarea)
- [P4 · Colas](#p4--colas)
- [Comandos de la consola](#comandos-de-la-consola)
- [Configuración](#configuración)
- [Estructura](#estructura)
- [Fuentes](#fuentes)

Cada práctica tiene los mismos apartados: qué se construye, las decisiones tomadas, qué se debería ver y el resultado observado en placa.

## Hardware

El del Taller 1, sin cambios:

- Placa **ESP32-S3-DevKitC-1**, o una equivalente con el mismo chip.
- LED con su resistencia limitadora, de unos cientos de ohmios.
- Pulsador, con una resistencia de *pull-up* de 10 kΩ a 3V3.
- Módulo **BME280** con las resistencias de *pull-up* del bus incorporadas.

### Tabla de pines

Es la que se declara en `main/pines.h`, el único fichero del proyecto donde aparece un número de pin.

| Señal | GPIO | Conexión |
| --- | --- | --- |
| LED | 4 | Pin → resistencia → ánodo del LED; cátodo a GND. Ahora lo gobierna LEDC |
| Pulsador | 5 | Pin → pulsador → GND, y resistencia de 10 kΩ del pin a 3V3. En reposo lee 1 y pulsado lee 0 |
| I2C SCL | 6 | SCL del módulo BME280 |
| I2C SDA | 7 | SDA del módulo BME280 |
| Alimentación del sensor | 3V3 | VCC del módulo. **Nunca 5 V** |
| Masa | GND | GND del módulo, común con la placa |

> [!WARNING]
> Monta y recablea siempre con la placa desconectada del USB.

## Tabla de tareas

La prioridad, el núcleo y la pila de cada tarea están en `main/tareas.h`, que es el único fichero donde aparecen.

| Tarea | Prioridad | Activación | Núcleo | Pila (bytes) | Marca de agua (bytes) | Razón de la prioridad |
| --- | --- | --- | --- | --- | --- | --- |
| `pulsador` | 6 | Aviso de la rutina, por un semáforo binario | 0, el de su rutina | 3072 | 1940 | Confirma la pulsación unas decenas de milisegundos después del flanco: el plazo más corto. Por encima de todas las tareas propias que pueden ejecutarse en el núcleo 0 |
| `muestreo` | 5 | Periódica, 1000 ms | 0 | 4096 | 2548 | El instante de cada muestra tiene que llegar a su hora, con un margen de pocos milisegundos |
| `medida_tempo` | 5 | Cada muestra de los temporizadores, cada 10 ms por cada uno | 1 | 3072 | 2228 | Tiene que vaciar su cola antes de que se llene |
| `salida` | 4 | Orden de cambio del LED | Sin afinidad | 3072 | 1628 | Responde a una persona: unas décimas de segundo |
| `consola` | 4 | Línea tecleada | Sin afinidad, hasta que usa la coma flotante (véase «La lista de tareas») | 4096 | 2428 | Responde a una persona. Por encima de la carga en inanición |
| `aviso` | 4 | Periódica, 97 ms | 1 | 3072 | 1600 | Avisa a una persona: unas décimas de segundo. Deja libres las prioridades 1 a 3 del núcleo 1 para la P2 |
| `guardiana` | 4 | Cada mensaje de la cola de sucesos | 0 | 4096 | 2748 | Escribe a la velocidad de la consola. Por encima de la carga en inanición, para seguir escribiendo, y por debajo de quienes le envían desde el núcleo 0 (P4) |
| `informe_carga` | 4 | Periódica, 1000 ms | 1 | 3072 | 1656 | Una línea por segundo; por encima de la carga en inanición |
| `inv_alta` | 3 | Aviso de `inv_baja`, en cada prueba | 1 | 3072 | 2352 | Alta de la prueba de inversión (P2) |
| `inv_media` | 2 | Aviso de `inv_baja`, en cada prueba | 1 | 3072 | 2344 | Media de la prueba de inversión (P2) |
| `inv_baja` | 1 | Aviso de la consola, en cada prueba | 1 | 3072 | 2348 | Baja de la prueba de inversión (P2). Por encima solo de `IDLE1` |
| `carga_a`, `carga_b` | 2 (`carga_b`, 3 en inanición y corregida) | Ciclo de 47 ms: 20 de cálculo y 27 bloqueadas | 0 | 3072 | 2344 y 2336 | Cálculo de fondo, sin plazo |

En esta lista de tareas se pueden añadir algunas propias del sistema: `ipc0` e `ipc1`, que ESP-IDF usa para pedir trabajo de un núcleo a otro; `esp_timer`, con prioridad 22 y fijada al núcleo 0 por omisión; `Tmr Svc`, la tarea de servicio de los temporizadores software, con prioridad 1 y fijada al núcleo 0 por `sdkconfig.defaults`; e `IDLE0` e `IDLE1`, con prioridad 0.

> [!NOTE]
> La marca de agua es el mínimo de pila expresado en bytes que le ha quedado libre a la tarea. Se mide con `uxTaskGetStackHighWaterMark()` en el comando `tareas` con todo el programa en marcha. El valor medido con la marca de agua es el resultado de una prueba en la placa y no un valor garantizado: puede bajar algo. Por esta razón se deja un margen amplio en cada pila.

### La lista de tareas

Capturada con el comando `tareas` en la placa, con todo el programa en marcha y después de una prueba de inversión con cada cerrojo y de pedir `estado`, `registro`, `latencia`, `muestreo` y `temporizadores`. La segunda llamada se hizo 6 s después, con la carga en turnos. La salida completa está en [`resultados/tareas.txt`](resultados/tareas.txt).

| Tarea | Estado | Prio | Núcleo | Pila | Libre | Usada |
| --- | --- | --- | --- | --- | --- | --- |
| `pulsador` | B | 6 | 0 | 3072 | 1940 | 1132 |
| `muestreo` | B | 5 | 0 | 4096 | 2548 | 1548 |
| `medida_tempo` | B | 5 | 1 | 3072 | 2228 | 844 |
| `guardiana` | B | 4 | 0 | 4096 | 2748 | 1348 |
| `consola` | X | 4 | 0 | 4096 | 2428 | 1668 |
| `salida` | B | 4 | sin afinidad | 3072 | 1628 | 1444 |
| `aviso` | B | 4 | 1 | 3072 | 1600 | 1472 |
| `informe_carga` | B | 4 | 1 | 3072 | 1656 | 1416 |
| `inv_alta` | S | 3 | 1 | 3072 | 2352 | 720 |
| `inv_media` | S | 2 | 1 | 3072 | 2344 | 728 |
| `inv_baja` | S | 1 | 1 | 3072 | 2348 | 724 |
| `carga_a` | B | 2 | 0 | 3072 | 2344 | 728 |
| `carga_b` | B | 2 | 0 | 3072 | 2336 | 736 |

Lo que se comprueba en ella:

- **Las tres tareas de P2 están en el núcleo 1, con prioridades 1, 2 y 3.** En ese núcleo, ninguna otra tarea que pueda ejecutarse en él tiene una prioridad entre 1 y 3. `Tmr Svc` (1) está en el núcleo 0, y las demás tareas propias del núcleo 1 tienen 4 o 5. Salen con estado `S` porque esperan una notificación sin plazo, que `vTaskList()` escribe como suspendida.
- **La tarea del pulsador está en el núcleo 0**, el de su rutina, con la prioridad más alta de las propias (6).
- **La guardiana está en el núcleo 0 con prioridad 4.** Sale con estado `B` porque espera la cola sin plazo.
- **La consola sale en el núcleo 0 aunque se creó sin afinidad.** En el ESP32-S3, una tarea que usa la unidad de coma flotante queda fijada al núcleo en que se está ejecutando, y la consola usa `float` al escribir la medida del sensor.
- **Las pilas tienen margen.** La que menos tiene libre es `aviso`, con 1600 de 3072 bytes, casi la mitad. La guardiana usa 1348 de sus 4096 bytes: con `printf` y coma flotante gasta más que una tarea sencilla, pero le sobran más de 2,7 KB.
- **El reparto del procesador.** Desde el arranque, las tareas inactivas se llevan el 95 % del núcleo 0 y el 99 % del núcleo 1: el programa está casi siempre esperando. En los 6 s con la carga en turnos, el núcleo 0 estuvo ocupado el 47 %: las ráfagas de 20 ms de cada ciclo de 47 ms (43 %), más `esp_timer`, `Tmr Svc`, `muestreo` y la guardiana. El núcleo 1, el 1 %.

## Tabla de recursos y mecanismos

Una fila por cada dato que se comparte o mensaje que se pasa entre tareas, o entre una tarea y una rutina de interrupción, incluido lo que viene del Taller 2.

| Qué es | Escribe o envía | Lee o recibe | Mecanismo | Por qué | Plazo |
| --- | --- | --- | --- | --- | --- |
| Registro de la última medida: 4 campos con su número de medida (P1) | `muestreo` | `aviso`, consola (`estado`) | Mutex dentro de `registro_escribir()` y `registro_leer()` | Varios campos que tienen que leerse de la misma medida; un mutex con plazo deja a quien espera bloqueado, sin gastar procesador, y tiene herencia de prioridad | 10 ms. Si vence, la escritura pierde esa medida y el lector lo intenta en su vuelta siguiente |
| Modo de prueba del registro: `con_mutex`, `espera_ms` (P1) | Consola | `muestreo`, `aviso`, consola | Un solo escritor | Palabras de 32 bits o menos. Cada operación copia el modo al empezar | — |
| Cuentas del registro: lecturas, mezcladas, plazos vencidos (P1) | `muestreo`, `aviso`, consola | Consola | `atomic_uint_fast32_t` | Varios escritores: un `++` normal perdería incrementos | — |
| Cerrojo de la prueba de inversión: semáforo binario o mutex (P2) | `inv_baja`, `inv_alta` | `inv_baja`, `inv_alta` | El que se elige en la consola | Es lo que se mide: la herencia de prioridad solo la tiene el mutex | `inv_alta`: trabajo de la baja + cálculo de la media + 100 ms |
| Parámetros de la prueba de inversión (P2) | Consola | Las tres tareas | Notificación de tarea después de escribirlos | El aviso ordena los accesos: las tareas leen después de recibirlo | — |
| Resultado de la prueba de inversión (P2) | Cada campo, una sola tarea | Consola | Semáforo contador `fin`, que la consola toma tres veces | La consola lee cuando las tres han terminado | Baja + media + 1100 ms |
| Aviso de flanco, de la rutina a la tarea del pulsador (P3) | Rutina del pulsador | Tarea `pulsador` | Semáforo binario | Es un aviso sin datos; un semáforo binario guarda un solo aviso pendiente, y el antirrebote solo necesita el primer flanco de cada ráfaga | Sin plazo: es un aviso, no un cerrojo |
| Instante del flanco, `flanco_us` (P3) | Rutina del pulsador | Tarea `pulsador` | Un solo escritor, 32 bits | Se escribe y se lee de una vez; solo se escribe si no hay aviso pendiente | — |
| Contador de flancos y su base (P3) | `flancos`: la rutina; `base_flancos`: la consola | Consola | Un solo escritor por variable | La consola no pone a cero: guarda la base y da la diferencia | — |
| Estadística de latencia: muestras, mínima, máxima, suma (P3) | Tarea `pulsador`, consola (puesta a cero) | Consola | Sección crítica con *spinlock* `cerrojo_lat` | Cuatro palabras que se leen juntas, con dos escritores que pueden estar en núcleos distintos | — |
| Contador de pulsaciones y su base | `contador`: tarea `pulsador`; `base`: consola | Consola | Un solo escritor por variable | Igual que el contador de flancos | — |
| Cola de sucesos, mensaje `suceso_t` de 24 bytes: instante, tipo, número y temperatura (P4) | `muestreo`, rutina del pulsador | `guardiana` | Cola de 32 mensajes | La cola copia el mensaje: no hay memoria compartida ni cerrojo. Quien produce no espera a la consola. Longitud justificada en P4 | `muestreo`: plazo 0. Rutina: no puede esperar. Si no cabe, los dos descartan y cuentan |
| Cuentas de la cola: envíos y fallidos por origen, recibidos, ocupación máxima (P4) | Cada una, un solo escritor: `muestreo`, la rutina o la guardiana | Consola | Un solo escritor por variable | Palabras de 32 bits | — |
| Órdenes de la salida modulada | Consola, tarea `pulsador` (`al_pulsar`), rutina de fin de transición de LEDC | Tarea `salida` | Cola de 8 órdenes | La tarea es la única que toca LEDC | Plazo 0 desde las tareas; si no cabe, la orden se pierde y se avisa |
| Estado de la salida: modo y ciclo de trabajo | Tarea `salida` | Consola | Un solo escritor, 32 bits | — | — |
| Muestras de los temporizadores | Tarea de `esp_timer`, `Tmr Svc` | `medida_tempo` | Cola de 64 muestras | Hace falta el instante, que toma la función de respuesta | Plazo 0; las perdidas se cuentan |
| Último resumen de periodo y *jitter* de cada modo de la carga | `muestreo`, `medida_tempo` | Consola | Buzón: cola de 1 con `xQueueOverwrite()` y `xQueuePeek()` | Un resumen son varias palabras; el buzón las copia enteras | Plazo 0 |
| Modo de la carga | Consola | `carga_a`, `carga_b`, `informe_carga`, `muestreo`, `medida_tempo` | Un solo escritor | Una palabra | — |
| Trabajo acumulado de cada tarea de carga | Cada contador, su tarea | `informe_carga`, consola | Un solo escritor por variable | Palabras de 32 bits | — |

**Orden de los cerrojos.** Ningún código toma un cerrojo mientras tiene otro: el mutex del registro, el cerrojo de la prueba de inversión y el *spinlock* de la latencia se toman siempre solos, y dentro solo se copian datos. Sin dos cerrojos tomados a la vez no puede haber interbloqueo entre ellos. Por la misma razón, ninguna tarea escribe una traza con un cerrojo propio tomado: escribir en la consola toma los cerrojos de la consola.

## Compilar, grabar y monitorizar

Con ESP-IDF v6.1 y la extensión de VS Code, como en el resto de la asignatura: fija el destino `esp32s3` y el puerto en la barra inferior, y usa «ESP-IDF: Build, Flash and Start a Monitor on Your Device». Conecta la placa por el conector USB marcado como UART, que es por donde lee la consola.

`sdkconfig.defaults` fija el chip, el *tick* a 1000 Hz y **solo se aplica cuando se genera la configuración**: al fijar el destino o tras borrar `build/`. Si lo cambias con el proyecto ya configurado, vuelve a fijar el destino. La primera línea del programa dice a qué frecuencia va el *tick*, y si no es 1000 Hz avisa.

Al arrancar puede salir un aviso de `spi_flash`: `Detected size(16384k) larger than the size in the binary image header(2048k)`. Dice que la memoria *flash* de la placa es mayor que la que declara la configuración de partida, 2 MB, y que el programa usa solo esos 2 MB. No afecta al taller: el programa cabe de sobra.

## P1 · Recurso compartido con mutex

### ¿Qué se construye?

El buzón del sensor de los talleres anteriores desaparece. La última medida pasa a un **registro** en su propio componente, `registro`, con su mutex y dos funciones de acceso con plazo: `registro_escribir()` y `registro_leer()`. Nadie toca el registro sin pasar por ellas.

- **Escritor**: la tarea `muestreo` (núcleo 0, prioridad 5, cada 1000 ms). Mide en una variable local con `sensor_bme280_medir()` y la escribe en el registro.
- **Lectores**: la tarea `aviso` (núcleo 1, prioridad 4, cada 97 ms), que escribe «sube de» o «baja de» cuando la temperatura cruza el umbral, y la consola, con el comando `estado`.

Cada campo del registro guarda su valor y el número de la medida que lo escribió. Una copia con números distintos ha mezclado dos medidas. `registro_leer()` lo comprueba después de soltar el mutex y lo cuenta.

Para la prueba, el comando `registro` permite quitar el mutex (`registro mutex no`) y alargar la escritura con una espera entre campos (`registro espera <ms>`). El registro cuenta las lecturas, las lecturas mezcladas y los plazos vencidos de escritura y de lectura.

### Decisiones tomadas

- **Plazo del mutex, 10 ms.** Un uso normal sostiene el mutex unos pocos microsegundos, así que 10 ms solo vence si algo va mal. Además, es mucho menor que el periodo del lector (97 ms) y del sensor (1000 ms).
- **Espera máxima entre campos, 200 ms.** Hay tres esperas por escritura: con 200 ms suman 600 ms, que caben con holgura en el periodo de 1000 ms del sensor.
- **El modo se copia al empezar cada operación.** Si `registro_escribir()` mirara `con_mutex` otra vez al devolver, un `registro mutex si` tecleado a mitad de una escritura sin mutex haría un *give* sin *take*, y la placa se reiniciaría en `xTaskPriorityDisinherit`.
- **Ningún `return` entre el *take* y el *give*, y ninguna traza con el mutex tomado.** Los lectores copian y sueltan, y después comprueban y escriben con la copia.
- **Las cuentas son `atomic_uint_fast32_t`.** Las incrementan varias tareas (`muestreo`, `aviso` y la consola), y un `++` normal puede perder incrementos.
- **Periodo de `aviso`, 97 ms.** Es primo, así que no comparte divisores con los 1000 ms del sensor: sus lecturas recorren todos los puntos del ciclo de escritura.
- **Histéresis de 0,2 °C en el aviso.** Con la temperatura justo en el umbral, el ruido del sensor daría un aviso en cada medida.

### ¿Qué se debería ver?

Cada caso dura un minuto y empieza con `registro cero`. `aviso` lee unas 60 000 / 97 ≈ 618 veces por minuto.

| Caso | Comandos | Se espera |
| --- | --- | --- |
| 6 · Uso normal | `registro mutex si`, `registro espera 0` | 0 mezcladas y 0 plazos vencidos |
| 7 · Sin mutex | `registro mutex no`, `registro espera 5` | Lecturas mezcladas. La escritura queda a medias 3 × 5 = 15 ms de cada 1000, así que unas 618 × 15 / 1000 ≈ 9 por minuto |
| 8 · Con mutex, escritura más larga que el plazo | `registro mutex si`, `registro espera 20` | 0 mezcladas. La escritura sostiene el mutex 60 ms. Un lector que llega cuando faltan más de 10 ms agota el plazo: es una ventana de 50 ms por segundo, unos 618 × 50 / 1000 ≈ 31 plazos vencidos de lectura por minuto |

### Resultado observado en placa

Con el BME280 conectado, cada caso empieza con `registro cero`, dura un minuto y termina con `registro`. Las salidas completas están en [`resultados/p1_caso6.txt`](resultados/p1_caso6.txt), [`p1_caso7.txt`](resultados/p1_caso7.txt) y [`p1_caso8.txt`](resultados/p1_caso8.txt). El arranque de la placa está en [`resultados/arranque.txt`](resultados/arranque.txt).

| Caso | Lecturas | Mezcladas | Plazos vencidos (escritura / lectura) | Estimado |
| --- | --- | --- | --- | --- |
| 6 · Mutex, espera 0 | 630 | **0** | 0 / 0 | 0 y 0 |
| 7 · Sin mutex, espera 5 ms | 629 | **9** | 0 / 0 | ≈ 9 mezcladas |
| 8 · Mutex, espera 20 ms | 601 | **0** | 0 / **30** | 0 mezcladas, ≈ 31 plazos vencidos de lectura |

Los tres casos coinciden con la estimación:

- **Caso 6.** Sin espera, el escritor sostiene el mutex unos pocos microsegundos. Ningún lector lo encuentra tomado más de 10 ms, así que no vence ningún plazo y no hay mezclas.
- **Caso 7.** Sin mutex, la escritura queda a medias durante sus tres esperas: 15 ms de cada segundo. `aviso` lee cada 97 ms, y como 97 y 1000 no tienen divisores comunes, sus lecturas recorren todos los puntos del ciclo. En un minuto hace unas 629 lecturas, de las que cabe esperar que 629 × 15 / 1000 ≈ 9,4 caigan dentro de la escritura. Se contaron 9.
- **Caso 8.** Con el mutex no hay ninguna mezcla. La escritura sostiene el mutex unos 60 ms (tres esperas de 20 ms). Un lector que llega cuando faltan más de 10 ms para que termine agota su plazo: es una ventana de unos 50 ms por segundo, así que vencen unos 610 × 50 / 1000 ≈ 30 plazos. Se contaron 30, **todos de lectura**. El escritor nunca espera más de unos microsegundos, porque los lectores solo copian con el mutex tomado. Cada lectura con el plazo vencido no se hace: `aviso` lo intenta en su vuelta siguiente, 97 ms después.

Lecturas de más o de menos respecto a 60 000 / 97 ≈ 619 se deben a que cada caso dura algo más de un minuto, por los comandos.

**La tarea de aviso por umbral** se comprobó calentando el sensor con el dedo y dejándolo enfriar después. La salida está en [`resultados/p1_aviso_umbral.txt`](resultados/p1_aviso_umbral.txt):

```
W (242351) aviso: sube de 25.0 C: 25.44 C (medida #242)
I (302394) aviso: baja de 25.0 C: 24.78 C (medida #302)
```

La temperatura pasó de 22,2 °C a un máximo de 29,6 °C y volvió a bajar. La tarea avisa una sola vez en cada cruce, con una medida nueva. Al bajar no avisa a 24,9 °C, sino a 24,78 °C, por debajo de 25,0 − 0,2 °C, por la histéresis.

## P2 · Inversión de prioridad

### ¿Qué se construye?

El componente `inversion` crea tres tareas fijadas al núcleo 1: `inv_baja` (prioridad 1), `inv_media` (2) e `inv_alta` (3). La baja y la alta comparten un recurso de prueba protegido por un cerrojo, y la media no lo usa. Hay dos cerrojos, un semáforo binario y un mutex, creados al arrancar antes que las tareas. Cada prueba usa el que se elige en la consola:

```
inversion semaforo|mutex [<baja_ms> <media_ms>]
```

Las tres tareas existen desde el arranque y esperan una notificación. El orden de la prueba lo encadenan los avisos, no ningún tiempo:

1. La consola escribe los parámetros y avisa a la baja.
2. La baja toma el cerrojo y avisa a la alta. La alta, con más prioridad y en el mismo núcleo, se ejecuta enseguida: anota el instante, pide el cerrojo y se bloquea.
3. La baja lee su prioridad con `uxTaskPriorityGet(NULL)` y avisa a la media.
4. La baja hace su trabajo, devuelve el cerrojo y vuelve a leer su prioridad. La alta toma el cerrojo y anota su espera. La media calcula y anota cuándo empieza y termina.
5. Cada tarea da un semáforo contador `fin` al terminar, y la consola escribe el resultado cuando lo ha tomado tres veces.

El trabajo de la baja y el cálculo de la media son tiempo de procesador propio. Usan la unidad de la carga del Taller 2, exportada como `carga_trabajar_ms()`: una espera activa que solo cuenta el tiempo en que la tarea se ejecuta. Lo que la interrumpen otras tareas se suma a su duración. Durante la prueba, las tres tareas no escriben nada: anotan, y la consola lo escribe todo al final.

### Decisiones tomadas

- **Núcleo 1, con prioridades 1, 2 y 3.** El núcleo 0 no sirve. En él están `carga_a` y `carga_b`, con prioridades 2 y 3 y ráfagas de 20 ms, y `Tmr Svc`, con prioridad 1, que `sdkconfig.defaults` fija a ese núcleo. Esas tareas se meterían en la prueba, y con la carga en inanición las tres tareas no llegarían a ejecutarse. En el núcleo 1 ninguna otra tarea que pueda ejecutarse en él tiene prioridad entre 1 y 3. Las demás tareas propias que pueden ejecutarse en él (`aviso`, `informe_carga`, `medida_tempo`, y `consola`, `salida` y `pulsador`, sin afinidad) tienen prioridad 4 o más y se ejecutan solo un momento cada vez. Por eso `aviso` se puso en la P1 con prioridad 4.
- **El trabajo, en unidades de procesador.** Si la baja trabajara «hasta que pasen 50 ms de reloj», terminaría a la misma hora aunque la media la interrumpiera, y la espera de la alta no crecería con el semáforo. Con tiempo propio, la interrupción se suma.
- **Duraciones de 1 a 500 ms.** Mientras dura la prueba no se ejecuta `IDLE1`, y el *watchdog* de tareas, que vigila las tareas inactivas de los dos núcleos, avisa a los 5 s. Con dos duraciones de 500 ms como máximo, la prueba dura menos de 1 s.
- **Plazo de la alta: el trabajo de la baja más el cálculo de la media, más 100 ms.** Es el peor caso, el del semáforo, con margen. El resultado dice si el plazo ha vencido.
- **El resultado no lleva cerrojo.** Cada campo lo escribe una sola tarea, y la consola lo lee después de tomar `fin` tres veces, así que el semáforo ordena los accesos.

### ¿Qué se debería ver?

Con la baja trabajando 50 ms:

| Prueba | Cerrojo | Prioridad de la baja (durante / después) | Espera de la alta | Tarea media, desde que la alta pide |
| --- | --- | --- | --- | --- |
| (Tarea) Media de 100 ms | Semáforo | 1 / 1 | ≈ 50 + 100 = 150 ms | de ≈ 0 a ≈ 100 ms |
| Media de 100 ms | Mutex | **3** / 1 | ≈ 50 ms | de ≈ 50 a ≈ 150 ms |
| Media de 200 ms | Semáforo | 1 / 1 | ≈ 250 ms: crece con la media | de ≈ 0 a ≈ 200 ms |
| Media de 200 ms | Mutex | **3** / 1 | ≈ 50 ms: no cambia | de ≈ 50 a ≈ 250 ms |

Con el semáforo no hay herencia. La media, con más prioridad que la baja, se ejecuta en cuanto la baja la avisa y hace todo su cálculo mientras la baja tiene el cerrojo. La alta espera el trabajo de la baja y además el cálculo de una tarea que ni siquiera usa el recurso: eso es la inversión de prioridad. Con el mutex, al bloquearse la alta, la baja hereda su prioridad 3. La media, con 2, ya no puede quitarle el procesador. La alta espera solo el trabajo de la baja, y la media calcula después.

La herencia no elimina la espera de la alta mientras la baja usa el recurso: la acota a la sección crítica de la baja. Sobre las cifras se suman unas decenas de microsegundos por las tareas de más prioridad del núcleo 1.

### Resultado observado en placa

Las salidas completas están en [`resultados/p2_inversion.txt`](resultados/p2_inversion.txt) y, para la extensión con la carga en turnos, en [`resultados/p2_inversion_carga_turnos.txt`](resultados/p2_inversion_carga_turnos.txt). Todas las pruebas usan un trabajo de la baja de 50 ms. Ningún plazo de la alta venció.

| Prueba | Cerrojo | Prioridad de la baja (durante / después) | Espera de la alta | La baja tuvo el cerrojo | La media, desde que la alta pide |
| --- | --- | --- | --- | --- | --- |
| Media 100 ms, 1 | Semáforo | 1 / 1 | 150,322 ms | 150,330 ms | 0,043 → 100,192 ms |
| Media 100 ms, 2 | Semáforo | 1 / 1 | 150,305 ms | 150,311 ms | 0,038 → 100,185 ms |
| Media 100 ms, 3 | Semáforo | 1 / 1 | 150,343 ms | 150,347 ms | 0,082 → 100,231 ms |
| Media 100 ms, 1 | Mutex | **3** / 1 | 50,177 ms | 50,183 ms | 50,220 → 150,362 ms |
| Media 100 ms, 2 | Mutex | **3** / 1 | 50,146 ms | 50,146 ms | 50,182 → 150,373 ms |
| Media 100 ms, 3 | Mutex | **3** / 1 | 50,210 ms | 50,218 ms | 50,243 → 150,412 ms |
| Media 200 ms | Semáforo | 1 / 1 | **250,481 ms** | 250,490 ms | 0,039 → 200,364 ms |
| Media 200 ms | Mutex | **3** / 1 | **50,152 ms** | 50,152 ms | 50,185 → 250,457 ms |
| Media 100 ms, carga en turnos | Semáforo | 1 / 1 | 150,343 ms | 150,350 ms | 0,041 → 100,192 ms |
| Media 100 ms, carga en turnos | Mutex | **3** / 1 | 50,141 ms | 50,137 ms | 50,177 → 150,331 ms |

Cómo se explica cada espera:

- **Con el semáforo binario, la espera de la alta es el trabajo de la baja más el cálculo de la media**: 50 + 100 = 150 ms, y 50 + 200 = 250 ms cuando la media calcula 200 ms. La baja sigue con prioridad 1 mientras la alta espera, porque un semáforo binario no tiene dueño y no hay herencia. En cuanto la baja avisa a la media, la media (2) le quita el procesador: empieza a los 0,04 ms y hace todo su cálculo. Solo después la baja termina sus 50 ms y suelta el cerrojo. La alta (3) espera el cálculo de una tarea que ni siquiera usa el recurso: eso es la inversión de prioridad. Por eso la espera **crece con el cálculo de la media**.
- **Con el mutex, la espera de la alta es solo el trabajo de la baja**: unos 50 ms, con la media a 100 ms y a 200 ms. Al bloquearse la alta en el mutex, la baja **hereda su prioridad, 3**, y se lee así mientras tiene el cerrojo. La media, con 2, ya no puede quitarle el procesador. La baja termina, devuelve el mutex y vuelve a su prioridad 1. La alta toma el cerrojo enseguida, y la media calcula después: empieza a los 50 ms y termina a los 150 o 250 ms.
- **Qué no cambia la herencia:** la alta sigue esperando la sección crítica de la baja, los 50 ms de su trabajo. La herencia acota la espera a esa sección crítica, pero no la elimina.
- **Los microsegundos de más**, entre 0,1 y 0,5 ms, son las tareas de más prioridad del núcleo 1, que se ejecutan un momento cada vez (`aviso`, `medida_tempo` cada 10 ms e `informe_carga`), más los cambios de contexto. Se suman a los tiempos porque el trabajo se mide en tiempo de procesador propio.
- **Con la carga en turnos, las cifras son las mismas.** La carga está en el núcleo 0 y las tres tareas en el 1, que es lo que justificaba la elección del núcleo.


## P3 · De la rutina de interrupción a la tarea

### ¿Qué se construye?

En el Taller 2, la rutina de interrupción del pulsador enviaba el instante de cada flanco por una cola. Ahora avisa a su tarea con un **semáforo binario**, y el instante va aparte, en una variable de 32 bits. Todo está en el componente `pulsador`.

La rutina hace, en este orden:

1. Pone `despertada = pdFALSE` y toma el instante con `esp_timer_get_time()`.
2. Suma uno al contador de flancos.
3. Si el semáforo no está disponible (`uxSemaphoreGetCountFromISR() == 0`), guarda el instante y da el semáforo con `xSemaphoreGiveFromISR()`. Si ya está disponible, la tarea todavía no ha recogido el aviso anterior: no toca el instante, que es el de ese aviso.
4. Al salir, pide el cambio de tarea con `portYIELD_FROM_ISR(despertada)`.

La tarea toma el semáforo sin plazo, porque es un aviso y no un cerrojo. Al volver, lee primero el instante del flanco y después su reloj, y resta. Con el instante del flanco en 64 bits, reconstruido como el reloj menos la latencia, hace el antirrebote de los talleres anteriores.

Comandos:

- `latencia [cero]`: muestras, latencia mínima, media y máxima desde la última puesta a cero.
- `flancos [cero]`: flancos que ha contado la rutina, rebotes incluidos, junto a las pulsaciones.

### Decisiones tomadas

- **La tarea va en el núcleo 0, con prioridad 6.** La rutina se ejecuta en el núcleo desde el que se configura la interrupción, y `pulsador_iniciar()` se llama desde `app_main`, que se ejecuta en el núcleo 0. Si la tarea estuviera en el otro núcleo, a la latencia se sumaría el aviso entre núcleos. Con prioridad 6 queda por encima de todas las demás tareas propias que pueden ejecutarse en el núcleo 0: `muestreo` (5), `consola` y `salida` (4, sin afinidad) y la carga, también en inanición (3).
- **El instante del flanco, en 32 bits.** Lo escribe la rutina y lo lee la tarea. Un dato de 32 bits se escribe y se lee con una sola instrucción y no se puede leer a medias, como uno de 64. La resta sin signo de dos instantes de 32 bits es correcta mientras entre ellos pasen menos de 71 minutos.
- **Primero el instante, después el reloj.** En cuanto la tarea toma el semáforo, este deja de estar disponible, y un rebote podría reescribir el instante con uno posterior a un reloj ya leído. La latencia saldría enorme.
- **Los avisos que encuentran la tarea ocupada no se cuentan.** Antes de tomar el semáforo, la tarea mira si ya está disponible con `uxSemaphoreGetCount()`. Si lo está, el aviso llegó mientras atendía el anterior, por ejemplo durante la confirmación del nivel, y lo que tarde no es latencia de respuesta.
- **El contador de flancos tiene un solo escritor.** Solo la rutina incrementa `flancos`. La consola no lo pone a cero: guarda su valor en `base_flancos`, que solo escribe ella, y da la diferencia. Si la consola pusiera `flancos` a 0, un flanco que la rutina sumara entre la lectura y la puesta a cero se borraría sin haberse leído. Con un solo escritor por variable no hay carrera. Las dos variables son de 32 bits, así que cada lectura y cada escritura es una sola instrucción. Es el mismo patrón que ya usaba el contador de pulsaciones.
- **La estadística de latencia, en una sección crítica.** Son cuatro palabras (muestras, mínima, máxima y suma) que se leen juntas y que tienen dos escritores: la tarea, que anota cada muestra, y la consola, que las pone a cero. Van en una sección crítica corta con su *spinlock* (`taskENTER_CRITICAL(&cerrojo_lat)`), porque la consola puede estar ejecutándose en el otro núcleo. Dentro solo se copia o se actualiza, y la media se calcula fuera.

### ¿Qué se debería ver?

| Prueba | Comandos | Se espera |
| --- | --- | --- |
| 7 · Latencia | `latencia cero`, diez pulsaciones, `latencia` | Unos pocos microsegundos, muy por debajo del *tick* de 1000 µs: la rutina pide el cambio de tarea al salir, y la tarea está en el núcleo de su rutina con la prioridad más alta de las propias |
| 8 · Con la carga en inanición | `carga inanicion`, `latencia cero`, diez pulsaciones, `latencia`, `carga parada` | Prácticamente la misma: la carga en inanición tiene prioridad 3, y la tarea del pulsador, 6, así que le quita el procesador en cuanto despierta |
| 9 · Flancos y pulsaciones | `flancos`, `flancos cero`, `flancos` | Al menos un flanco por pulsación, con el contador de pulsaciones contando una por pulsación. Tras la puesta a cero, 0, y el programa sigue funcionando |

Si se quitara `portYIELD_FROM_ISR()`, la tarea no se ejecutaría hasta el siguiente *tick*, y las latencias se repartirían entre 0 y 1 ms.

### Resultado observado en placa

Diez pulsaciones en cada caso, con `latencia cero`, `flancos cero` y `contador cero` al empezar. Las salidas completas están en [`resultados/p3_latencia_sin_carga.txt`](resultados/p3_latencia_sin_carga.txt) y [`resultados/p3_latencia_inanicion.txt`](resultados/p3_latencia_inanicion.txt).

| Caso | Pulsaciones | Flancos | Muestras | Mínima | Media | Máxima |
| --- | --- | --- | --- | --- | --- | --- |
| 7 · Sin carga | 10 | 11 | 11 | 21 µs | 23 µs | 25 µs |
| 8 · Carga en inanición | 10 | 12 | 11 | 18 µs | 23 µs | 25 µs |

- **La latencia es de unos 23 µs, unas 40 veces menos que el *tick* de 1000 µs.** La rutina pide el cambio de tarea al salir con `portYIELD_FROM_ISR()`, así que la tarea del pulsador se ejecuta en cuanto termina la rutina, sin esperar al siguiente *tick*. Además, está en el núcleo de su rutina, sin aviso entre núcleos, y tiene la prioridad más alta de las tareas propias del núcleo 0. Los 20 µs que quedan son la salida de la rutina, el cambio de contexto y la vuelta de `xSemaphoreTake()`. La dispersión es pequeña, entre 18 y 25 µs.
- **Con la carga en inanición, la latencia no cambia.** `carga_b` acapara el núcleo 0 con prioridad 3, pero la tarea del pulsador tiene 6 y le quita el procesador en cuanto el semáforo la despierta. La alargaría una tarea de más prioridad ejecutándose en ese núcleo, o la tarea en el otro núcleo. Durante la inanición aparecen los avisos `task_wdt` de `IDLE0`, que son los esperados: la tarea inactiva del núcleo 0 no se ejecuta, que es lo que muestra ese modo.
- **Flancos y pulsaciones.** Hay al menos un flanco por pulsación: 11 y 12 flancos para 10 pulsaciones. Los de más son rebotes al soltar, que el antirrebote descarta, y el contador de pulsaciones cuenta una por pulsación. En el segundo caso, dos rebotes llegaron con 0,7 ms de diferencia. El segundo encontró el aviso pendiente y no dio otro, así que hay 12 flancos y 11 muestras de latencia. Tras `flancos cero`, la cuenta queda en 0 y el programa sigue funcionando.

**Primer intento, descartado.** En la primera prueba, la entrada del pulsador estaba mal conectada y quedó flotante. Entraban flancos cada ~20 ms, a 50 Hz, el zumbido de la red. En 3,5 s se contaron 781 flancos y 59 «pulsaciones», una cada 40 ms: la guarda (30 ms) más la confirmación (20 ms). Se corrigió el cableado y se repitió la prueba. La captura se conserva en [`resultados/p3_intento1_entrada_flotante.txt`](resultados/p3_intento1_entrada_flotante.txt). La avalancha llenó además la cola de sucesos de P4: ocupación de 32 y 295 envíos fallidos de la rutina. Así se vio que la política de cola llena y las cuentas funcionan: envíos menos fallidos, 916, iguales a los recibidos.


## P4 · Colas

### ¿Qué se construye?

Una tarea **guardiana**, en el componente `guardiana`, es la única que escribe en la consola los sucesos del sensor y de la rutina del pulsador: cada medida, cada lectura fallida y cada flanco. Quien produce un suceso rellena un mensaje pequeño, lo envía por una **cola** y sigue con lo suyo:

```c
typedef struct {
    int64_t       instante_us;    /* Cuándo ocurrió el suceso */
    suceso_tipo_t tipo;           /* Medida, lectura fallida o flanco */
    uint32_t      numero;         /* Número de la medida o del flanco */
    float         temperatura_c;  /* Solo en las medidas */
} suceso_t;
```

- **La tarea `muestreo`**, después de medir, envía la medida con el instante que tomó el sensor, o la lectura fallida, con `guardiana_enviar()`, que usa `xQueueSend()` con plazo 0. Ya no escribe sus medidas.
- **La rutina del pulsador** hace dos cosas: da el semáforo de P3 y envía el flanco con `guardiana_enviar_desde_isr()`, que usa `xQueueSendFromISR()`. Las dos llamadas usan la **misma** variable `despertada`, que se pone a `pdFALSE` una sola vez, al principio. La rutina pide el cambio de tarea una sola vez, al final, con `portYIELD_FROM_ISR(despertada)`. Las funciones `FromISR` solo ponen la variable a `pdTRUE`, así que al final dice si alguna de las dos despertó a una tarea de más prioridad.
- **La guardiana** espera en la cola sin plazo. Al recibir, mide la ocupación, cuenta el mensaje y escribe una línea:

```
[sensor]   medida #123  t=123,456789 s  T=23,45 C
[pulsador] flanco #17  t=130,002113 s
```

El pulsador ya no traza sus flancos: se quitan la opción `T3_TRAZAR_FLANCOS` y su campo en la configuración del pulsador. Las trazas de estado, como las de arranque, los errores, «pulsacion N» o los resúmenes de `muestreo`, no son sucesos y siguen donde estaban.

La cola copia el mensaje al enviarlo y al recibirlo, así que quien envía y la guardiana no comparten memoria y no hace falta ningún cerrojo.

El comando `cola` escribe la longitud, la ocupación máxima y la actual, los envíos y los fallidos de cada origen, los recibidos, y la comprobación de que cuadran.

### Decisiones tomadas

- **La cola, antes que la guardiana, y la guardiana, antes que los productores.** En `guardiana_iniciar()` se guarda el manejador de la cola antes de crear la tarea: una tarea recién creada puede empezar a ejecutarse dentro de la propia llamada de creación, y con la cola aún a `NULL`, `xQueueReceive()` reiniciaría la placa. En `app_main`, `guardiana_iniciar()` va antes que `muestreo_iniciar()` y que `pulsador_iniciar()`.
- **Política de cola llena, por origen.** Los dos descartan el mensaje nuevo y lo cuentan como fallido:
  - **La rutina del pulsador** no puede esperar. Perder la línea de un flanco no afecta al antirrebote ni a la cuenta de pulsaciones, que van por el semáforo de P3.
  - **La tarea del sensor** podría esperar con un plazo, pero tiene un periodo de 1000 ms que cumplir, y esperar retrasaría su activación siguiente. Además, la medida ya está guardada en el registro de P1: si el mensaje no cabe, se pierde la línea, no el dato. Por eso envía con plazo 0.
- **Longitud de la cola, 32**, en la opción `T3_LONGITUD_COLA_SUCESOS`. La cuenta de ritmos y ráfagas:
  - Escribir una línea de unos 60 caracteres a 115 200 baudios tarda unos 5 ms, así que la guardiana saca unos 200 mensajes por segundo.
  - El sensor envía uno por segundo: solo, no llena nada.
  - Una pulsación con rebotes da una ráfaga de varios flancos en menos de un milisegundo, cada uno con su mensaje, mucho más deprisa de lo que la guardiana saca. La cola tiene que poder guardar una ráfaga entera, más una medida que coincida con ella. La cola del pulsador del Taller 2 ya era de 32 por esta razón.
  - La ocupación máxima medida confirma la longitud.
- **La guardiana, en el núcleo 0 con prioridad 4.**
  - Tiene que seguir escribiendo con la carga en inanición: con 4 está por encima de la carga en ese modo (3).
  - Está por debajo de quienes le envían desde su mismo núcleo: `muestreo` (5), la tarea del pulsador (6) y la rutina. Así no retrasa el periodo del sensor ni la latencia de P3.
  - No va en el núcleo 1 porque allí están las tres tareas de P2: cada línea, unos 5 ms, se metería en medio de una prueba de inversión.
  - La consecuencia es que, en una ráfaga de rebotes, los mensajes se acumulan mientras la guardiana escribe el primero, así que la ocupación máxima pasa de 1.
- **La ocupación se mide justo después de recibir**: lo que queda en la cola (`uxQueueMessagesWaiting()`) más el mensaje que se acaba de sacar, sin pasar de la longitud. Como solo la guardiana saca mensajes, entre dos recepciones la cola solo puede crecer, y su valor más alto es el de justo antes de sacar.
- **Las cuentas tienen un solo escritor cada una**: los envíos y fallidos del sensor, solo `muestreo`; los de la rutina, solo la rutina; los recibidos y la ocupación máxima, solo la guardiana. Son palabras de 32 bits y la consola solo las lee.
- **Más pila para la guardiana, 4096 bytes**, porque escribe con `printf` y coma flotante.

### ¿Qué se debería ver?

| Prueba | Comandos | Se espera |
| --- | --- | --- |
| 10 · Con la longitud elegida | Un minuto con algunas pulsaciones, y `cola` | Las líneas de la guardiana, una por medida y una por flanco, y ninguna otra traza de flanco. Envíos menos fallidos, sumando los dos orígenes, igual a los recibidos más los que estén en la cola en ese momento. Ningún fallido. Ocupación máxima mayor que 1 después de pulsar, y bastante menor que 32 |
| 11 · Explicación | — | La ocupación máxima es la ráfaga más larga de flancos que se ha acumulado mientras la guardiana escribía, más alguna medida si coincidió. Cada origen descarta y cuenta cuando no cabe |
| Extensión, que no puntúa | `T3_LONGITUD_COLA_SUCESOS = 1` y varias pulsaciones seguidas | Envíos fallidos de la rutina, y la cuenta sigue cuadrando |

En la lista de tareas, la guardiana sale en el núcleo 0, con prioridad 4 y estado `B`, porque espera una cola sin plazo.

### Resultado observado en placa

Se reinició la placa para que las cuentas empezaran de cero. Durante un minuto, con 8 pulsaciones, algunas muy seguidas, se ejecutó `cola`. La salida completa está en [`resultados/p4_cola.txt`](resultados/p4_cola.txt).

```
cola de sucesos: longitud 32, ocupacion maxima 2, ahora 0
  sensor:  64 envios, 0 fallidos
  rutina:  16 envios, 0 fallidos
  guardiana: 80 recibidos
  comprobacion: envios - fallidos = 80; recibidos + en cola = 80
```

- **La cuenta cuadra.** (64 − 0) del sensor + (16 − 0) de la rutina = 80 recibidos, con la cola vacía en ese momento. Hay 16 flancos para 8 pulsaciones, y cada uno es una línea `[pulsador] flanco #N` de la guardiana. No sale ninguna otra traza de flanco. El sensor envió una medida por segundo.
- **La ocupación máxima es 2.** La ráfaga más larga fueron tres flancos en medio milisegundo (#11, #12 y #13). La guardiana estaba libre y sacó el primero en cuanto llegó. Mientras escribía su línea, unos 5 ms, llegaron los otros dos, así que al sacar el segundo quedaba uno en la cola: 1 + 1 = 2. Se ve porque la guardiana tiene menos prioridad que quienes le envían desde su núcleo y escribe más despacio de lo que llega una ráfaga. Con el pulsador bien montado, las ráfagas son de muy pocos flancos y la longitud de 32 tiene mucho margen.
- **La política de cola llena se vio funcionar** en el primer intento de P3, con la entrada del pulsador flotante. Entraban flancos a 50 Hz, unos 220 por segundo, más deprisa de lo que la guardiana escribe. La cola llegó a la ocupación de 32 y la rutina descartó y contó 295 envíos. La cuenta siguió cuadrando: envíos menos fallidos, 916, iguales a los recibidos. La medida del sensor nunca falló: su único mensaje por segundo encontró sitio.
- **Con la carga en inanición, la guardiana siguió escribiendo** (véase [`resultados/p3_latencia_inanicion.txt`](resultados/p3_latencia_inanicion.txt)): con prioridad 4, está por encima de `carga_b` en ese modo.

La extensión con la cola de longitud 1 no se hizo, porque no puntúa.

## Comandos de la consola

La consola lee los comandos por la UART, a 115 200 baudios. `ayuda` escribe esta misma lista en el monitor. Los parámetros entre corchetes son opcionales, y `a|b` quiere decir una de las dos formas.

| Comando | Sintaxis | Qué hace | Práctica |
| --- | --- | --- | --- |
| `ayuda` | `ayuda` | Lista de comandos | — |
| `estado` | `estado` | Resumen de todos los módulos, con la última medida del sensor leída del registro. Marca `MEZCLADA` si la copia mezcla dos medidas | P1 |
| `registro` | `registro` | Escribe el modo (con o sin mutex), la espera entre campos y las cuentas: lecturas, mezcladas y plazos vencidos de escritura y de lectura | P1 |
| | `registro cero` | Pone las cuentas a cero, al empezar cada caso de prueba | P1 |
| | `registro espera <ms>` | Espera entre campos al escribir, de 0 a 200 ms | P1 |
| | `registro mutex si\|no` | Pone o quita el mutex del registro | P1 |
| `inversion` | `inversion semaforo\|mutex [<baja_ms> <media_ms>]` | Lanza una prueba de inversión con el cerrojo elegido. Las duraciones van de 1 a 500 ms; sin ellas, 50 y 100 ms. Escribe la prioridad de la baja durante y después, la espera de la alta, cuánto tuvo la baja el cerrojo, y cuándo empezó y terminó la media | P2 |
| `latencia` | `latencia [cero]` | Latencia del pulsador, de la rutina a la tarea: muestras, mínima, media y máxima en µs, junto al *tick*. Con `cero`, la pone a cero | P3 |
| `flancos` | `flancos [cero]` | Flancos que ha contado la rutina, rebotes incluidos, junto a las pulsaciones. Con `cero`, los pone a cero | P3 |
| `cola` | `cola` | Cola de sucesos: longitud, ocupación máxima y actual, envíos y fallidos de cada origen, recibidos, y la comprobación de que cuadran | P4 |
| `medidas` | `medidas [si\|no]` | Escribe o no las líneas `[sensor] medida #N` de la guardiana. Arranca en `si`. Con `no`, las medidas se siguen recibiendo y contando en `cola`, y las lecturas fallidas y los flancos se siguen escribiendo | P4 |
| `contador` | `contador [cero]` | Pulsaciones válidas. Con `cero`, las pone a cero | Taller 2 |
| `carga` | `carga [parada\|turnos\|inanicion\|corregida]` | Sin parámetro, el modo y el trabajo acumulado de cada tarea de carga; con él, cambia de modo. P3 la usa para medir la latencia en inanición | Taller 2 |
| `muestreo` | `muestreo` | Periodo y *jitter* de la tarea del sensor, con el último resumen de cada modo de la carga | Taller 2 |
| `led` | `led [siguiente\|<0-100>]` | Sin parámetro, el estado de la salida; con él, pasa al modo siguiente o fija el ciclo de trabajo en % | Taller 2 |
| `periodo` | `periodo <ms>` | Periodo de la alarma y del temporizador software, de 1 a 1000 ms | Taller 2 |
| `temporizadores` | `temporizadores` | Periodo y *jitter* de los dos temporizadores | Taller 2 |
| `tareas` | `tareas` | Lista de tareas (`vTaskList`), reparto del procesador desde el arranque, carga de cada núcleo desde la llamada anterior, y pila asignada y marca de agua de cada tarea propia | Integración |
| `trazas` | `trazas <etiqueta\|*> no\|error\|aviso\|info` | Nivel de trazas de un módulo. Etiquetas: `carga`, `muestreo`, `aviso`, `inversion`, `guardiana`, `salida`, `pulsador`, `temporizadores`, `bme280`, `consola` y `main`; `*` las cambia todas | Integración |

## Configuración

La configuración del proyecto es accesible desde Visual Studio Code escribiendo en la paleta de comandos (Ctrl + Shift + P): «ESP-IDF: SDK Configuration Editor (Menuconfig)». Una vez en el menú hay que seleccionar **Taller 3 - Concurrencia** en el panel lateral que contiene el índice.

| Opción | Por omisión | Para qué |
| --- | --- | --- |
| `T3_PERIODO_AVISO_MS` | 97 | Periodo de la tarea `aviso` (P1) |
| `T3_UMBRAL_DECIMAS_C` | 250 | Umbral del aviso, en décimas de °C: 250 = 25,0 °C (P1) |
| `T3_INVERSION_TRABAJO_BAJA_MS` | 50 | Trabajo de la baja con el cerrojo, si el comando `inversion` no lo da (P2) |
| `T3_INVERSION_CALCULO_MEDIA_MS` | 100 | Cálculo de la media, si el comando `inversion` no lo da (P2) |
| `T3_LONGITUD_COLA_SUCESOS` | 32 | Longitud de la cola de sucesos de la guardiana (P4) |
|  |  |  |
|  |  |  |
|  |  |  |
|  |  |  |
|  |  |  |
|  |  |  |
|  |  |  |
|  |  |  |
|  |  |  |

## Estructura

```
T3_Pena/
├── .gitignore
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
    ├── registro/           P1: la última medida, protegida con un mutex
    ├── aviso/              P1: tarea de aviso por umbral de temperatura
    ├── inversion/          P2: las tres tareas de la prueba de inversión
    ├── guardiana/          P4: la cola de sucesos y su tarea guardiana
    ├── carga/              del Taller 2; exporta su unidad de trabajo para P2
    ├── muestreo/           del Taller 2
    ├── medida/             del Taller 2
    ├── salida_modulada/    del Taller 2
    ├── temporizadores/     del Taller 2
    ├── pulsador/           del Taller 1
    ├── sensor_bme280/      del Taller 1, sin tarea propia
    └── consola/            del Taller 1
```

Los componentes no incluyen `pines.h` ni `tareas.h` porque reciben su pin, su prioridad, su núcleo y su pila como parámetros de inicialización desde `main.c`.

## Fuentes

- Ejemplos de la unidad 4 de la asignatura: `SEyTR_XXX` (U4-SX) para XXX
- Material de la asignatura para la preparación, elaboración y apoyo al alumno del Taller 3.
- Herramienta de asistencia: Claude Code (Anthropic), como apoyo durante el desarrollo. El planteamiento de cada práctica a partir del guion, el código de partida de cada componente, el montaje y su depuración (la entrada flotante del pulsador en P3), la ejecución de todas las pruebas en la placa y la revisión final son trabajo propio. El asistente se usó para revisar el código que iba escribiendo y señalar errores, explicar errores de compilación (el destino `esp32s3` mal fijado), proponer un plan por pasos de cada práctica, completar y corregir partes del código de los componentes `registro`, `aviso`, `inversion`, `pulsador` y `guardiana`, automatizar la captura de la consola durante las pruebas y redactar parte de este README. Todo lo que propuso se revisó, se compiló y se comprobó en la placa.
- Solución de referencia del Taller 2 · FreeRTOS: tareas, prioridades y temporización de Sistemas Empotrados y de Tiempo Real: [SEyTR_T2_freertos](https://github.com/SEyTR-MURA/SEyTR_T2_freertos)
