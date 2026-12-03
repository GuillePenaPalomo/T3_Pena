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
| P4 · Colas | `` |  |
| Integración | `consola`, `main/comandos.c` | Un comando por prueba, la lista de tareas y el reparto del procesador |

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
| `pulsador` | 6 | Aviso de la rutina, por un semáforo binario | 0, el de su rutina | 3072 | Pendiente de medir | Confirma la pulsación unas decenas de milisegundos después del flanco: el plazo más corto. Por encima de todas las tareas propias que pueden ejecutarse en el núcleo 0 |
| `muestreo` | 5 | Periódica, 1000 ms | 0 | 4096 | 2608 | El instante de cada muestra tiene que llegar a su hora, con un margen de pocos milisegundos |
| `medida_tempo` | 5 | Cada muestra de los temporizadores, cada 10 ms por cada uno | 1 | 3072 | 2232 | Tiene que vaciar su cola antes de que se llene |
| `salida` | 4 | Orden de cambio del LED | Sin afinidad | 3072 | 1616 | Responde a una persona: unas décimas de segundo |
| `consola` | 4 | Línea tecleada | Sin afinidad, hasta que usa la coma flotante (véase «La lista de tareas») | 4096 | 2416 | Responde a una persona. Por encima de la carga en inanición |
| `aviso` | 4 | Periódica, 97 ms | 1 | 3072 | Pendiente de medir | Avisa a una persona: unas décimas de segundo. Deja libres las prioridades 1 a 3 del núcleo 1 para la P2 |
| `informe_carga` | 4 | Periódica, 1000 ms | 1 | 3072 | 1656 | Una línea por segundo; por encima de la carga en inanición |
| `inv_alta` | 3 | Aviso de `inv_baja`, en cada prueba | 1 | 3072 | Pendiente de medir | Alta de la prueba de inversión (P2) |
| `inv_media` | 2 | Aviso de `inv_baja`, en cada prueba | 1 | 3072 | Pendiente de medir | Media de la prueba de inversión (P2) |
| `inv_baja` | 1 | Aviso de la consola, en cada prueba | 1 | 3072 | Pendiente de medir | Baja de la prueba de inversión (P2). Por encima solo de `IDLE1` |
| `carga_a`, `carga_b` | 2 (`carga_b`, 3 en inanición y corregida) | Ciclo de 47 ms: 20 de cálculo y 27 bloqueadas | 0 | 3072 | 2344 y 2336 | Cálculo de fondo, sin plazo |

En esta lista de tareas se pueden añadir algunas propias del sistema: `ipc0` e `ipc1`, que ESP-IDF usa para pedir trabajo de un núcleo a otro; `esp_timer`, con prioridad 22 y fijada al núcleo 0 por omisión; `Tmr Svc`, la tarea de servicio de los temporizadores software, con prioridad 1 y fijada al núcleo 0 por `sdkconfig.defaults`; e `IDLE0` e `IDLE1`, con prioridad 0.

> [!NOTE]
> La marca de agua es el mínimo de pila expresado en bytes que le ha quedado libre a la tarea. Se mide con `uxTaskGetStackHighWaterMark()` en el comando `tareas` con todo el programa en marcha. El valor medido con la marca de agua es el resultado de una prueba en la placa y no un valor garantizado: puede bajar algo. Por esta razón se deja un margen amplio en cada pila.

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

*Pendiente de completar con las salidas del comando `registro` en cada caso.*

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

*Pendiente: tres pruebas con cada cerrojo con `inversion semaforo 50 100` e `inversion mutex 50 100`, y una con cada cerrojo con la media a 200 ms. Las salidas van en `resultados/p2_*.txt`.*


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

*Pendiente: salidas de `latencia` sin carga y con la carga en inanición, y de `flancos`, en `resultados/p3_*.txt`.*


## P4 · Colas


## Configuración

La configuración del proyecto es accesible desde Visual Studio Code escribiendo en la paleta de comandos (Ctrl + Shift + P): «ESP-IDF: SDK Configuration Editor (Menuconfig)». Una vez en el menú hay que seleccionar **Taller 3 - Concurrencia** en el panel lateral que contiene el índice.

| Opción | Por omisión | Para qué |
| --- | --- | --- |
| `T3_PERIODO_AVISO_MS` | 97 | Periodo de la tarea `aviso` (P1) |
| `T3_UMBRAL_DECIMAS_C` | 250 | Umbral del aviso, en décimas de °C: 250 = 25,0 °C (P1) |
| `T3_INVERSION_TRABAJO_BAJA_MS` | 50 | Trabajo de la baja con el cerrojo, si el comando `inversion` no lo da (P2) |
| `T3_INVERSION_CALCULO_MEDIA_MS` | 100 | Cálculo de la media, si el comando `inversion` no lo da (P2) |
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
- Herramienta de asistencia: Claude Code (Anthropic), usado para revisar el código de la P1, explicar errores de compilación y redactar parte de los componentes `registro` y `aviso` y de esta sección.
- Solución de referencia del Taller 2 · FreeRTOS: tareas, prioridades y temporización de Sistemas Empotrados y de Tiempo Real: [SEyTR_T2_freertos](https://github.com/SEyTR-MURA/SEyTR_T2_freertos)
