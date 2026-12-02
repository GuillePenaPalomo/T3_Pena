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
| P2 · Inversión de prioridad | `` |  |
| P3 · De la rutina de interrupción a la tarea | `` |  |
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
| `pulsador` | 6 | Flanco del pulsador | Sin afinidad | 3072 | 1904 | Confirma la pulsación unas decenas de milisegundos después del flanco: el plazo más corto |
| `muestreo` | 5 | Periódica, 1000 ms | 0 | 4096 | 2608 | El instante de cada muestra tiene que llegar a su hora, con un margen de pocos milisegundos |
| `medida_tempo` | 5 | Cada muestra de los temporizadores, cada 10 ms por cada uno | 1 | 3072 | 2232 | Tiene que vaciar su cola antes de que se llene |
| `salida` | 4 | Orden de cambio del LED | Sin afinidad | 3072 | 1616 | Responde a una persona: unas décimas de segundo |
| `consola` | 4 | Línea tecleada | Sin afinidad, hasta que usa la coma flotante (véase «La lista de tareas») | 4096 | 2416 | Responde a una persona. Por encima de la carga en inanición |
| `aviso` | 4 | Periódica, 97 ms | 1 | 3072 | Pendiente de medir | Avisa a una persona: unas décimas de segundo. Deja libres las prioridades 1 a 3 del núcleo 1 para la P2 |
| `informe_carga` | 4 | Periódica, 1000 ms | 1 | 3072 | 1656 | Una línea por segundo; por encima de la carga en inanición |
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


## P3 · De la rutina de interrupción a la tarea


## P4 · Colas


## Configuración

La configuración del proyecto es accesible desde Visual Studio Code escribiendo en la paleta de comandos (Ctrl + Shift + P): «ESP-IDF: SDK Configuration Editor (Menuconfig)». Una vez en el menú hay que seleccionar **Taller 3 - Concurrencia** en el panel lateral que contiene el índice.

| Opción | Por omisión | Para qué |
| --- | --- | --- |
| `T3_PERIODO_AVISO_MS` | 97 | Periodo de la tarea `aviso` (P1) |
| `T3_UMBRAL_DECIMAS_C` | 250 | Umbral del aviso, en décimas de °C: 250 = 25,0 °C (P1) |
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
    ├── carga/              del Taller 2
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
