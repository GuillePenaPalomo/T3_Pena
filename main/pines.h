/*
 * pines.h — Asignación de pines del Taller 3.
 *
 * Es el ÚNICO sitio del proyecto donde aparece un número de pin. Los
 * componentes no lo incluyen: reciben su pin como parámetro de
 * inicialización desde main.c. Si cambias un pin, cambias esta línea y
 * la tabla del README, y nada más.
 *
 * Valores elegidos para la ESP32-S3-DevKitC-1. Antes de usarlos en otra
 * placa, compruébalos contra su esquema. En el ESP32-S3 conviene evitar
 * los pines de arranque (GPIO0, 3, 45 y 46), los de la memoria externa
 * (GPIO26 a 32, y 33 a 37 en módulos con flash o PSRAM octal), los del
 * USB (GPIO19 y 20) y los de la consola UART0 (GPIO43 y 44).
 */
#pragma once

#include "driver/gpio.h"

#define PIN_LED        GPIO_NUM_4   /* Salida modulada (LEDC): LED con su resistencia a masa */
#define PIN_PULSADOR   GPIO_NUM_5   /* Entrada: pulsador a masa, pull-up externa   */
#define PIN_I2C_SCL    GPIO_NUM_6   /* Bus I2C: reloj                               */
#define PIN_I2C_SDA    GPIO_NUM_7   /* Bus I2C: datos                               */
