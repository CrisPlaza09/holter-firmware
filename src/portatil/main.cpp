/* Dispositivo portátil — Holter G11
 * Toda la lógica vive en lib/. Ver ARQUITECTURA.md y lib/sistema/sistema.cpp. */
#include <Arduino.h>
#include "sistema.h"

void setup() { sistema_iniciar(); }
void loop()  { vTaskDelete(nullptr); }   /* todo corre en tareas FreeRTOS */
