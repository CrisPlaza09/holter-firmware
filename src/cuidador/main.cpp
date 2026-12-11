/* Nodo cuidador — Holter G11
 * Toda la lógica vive en lib/. Ver ARQUITECTURA.md y lib/cuidador/cuidador.cpp. */
#include <Arduino.h>
#include "cuidador.h"

void setup() { cuidador_iniciar(); }
void loop()  { vTaskDelete(nullptr); }
