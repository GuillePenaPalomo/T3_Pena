# Taller 3 — Concurrencia: mutex, semáforos y colas

SEyTR · Máster Universitario en Robótica y Automática · UCLM · Curso 2026-27

**Integrante**: Guillermo De La Peña Palomo. Trabajo individual: el cableado, la codificación, las pruebas y la documentación son de la misma persona.

No se empieza de cero: se parte del código de referencia del Taller 2, que a su vez se construyó sobre la solución del Taller 1. Se reutilizan los siguientes componentes:

- **Del Taller 1**, ya adaptados en el Taller 2 con los cambios que se indican al principio de los ficheros: `pulsador`, que detecta las pulsaciones por interrupción y resuelve el rebote en una tarea; `sensor_bme280`, que inicializa el sensor y toma las medidas, ya sin tarea propia; y `consola`, que lee los comandos por la UART y los despacha según la tabla que le da la aplicación. En cambio, el componente de la salida digital, `salida_led`, desaparece y su pin pasa a LEDC.
- **Del Taller 2**: `carga`, con dos tareas de cálculo en un mismo núcleo; `muestreo`, la tarea periódica que lee el sensor; `medida`, que calcula el periodo y el *jitter*; `salida_modulada`, que gobierna el brillo del LED con LEDC y sustituye a `salida_led`; y `temporizadores`, que compara una alarma de `esp_timer` con un temporizador software de FreeRTOS.

Este repositorio reúne en un solo proyecto de ESP-IDF las cuatro prácticas del taller, cada una en su componente:

| Práctica | Componente | Qué hace |
| --- | --- | --- |
| P1 · Recurso compartido con mutex | `` |  |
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

### Decisiones tomadas

### ¿Qué se debería ver?

### Resultado observado en placa

## P2 · Inversión de prioridad


## P3 · De la rutina de interrupción a la tarea


## P4 · Colas


## Configuración

La configuración del proyecto es accesible desde Visual Studio Code escribiendo en la paleta de comandos (Ctrl + Shift + P): «ESP-IDF: SDK Configuration Editor (Menuconfig)». Una vez en el menú hay que seleccionar **Taller 3 - Concurrencia** en el panel lateral que contiene el índice.

| Opción | Por omisión | Para qué |
| --- | --- | --- |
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
- Solución de referencia del Taller 2 · FreeRTOS: tareas, prioridades y temporización de Sistemas Empotrados y de Tiempo Real: [SEyTR_T2_freertos](https://github.com/SEyTR-MURA/SEyTR_T2_freertos)
