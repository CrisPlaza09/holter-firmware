#pragma once
/* historial.h — Últimos eventos relevantes (alarmas, confirmaciones y
 * presiones) guardados en RAM del nodo cuidador, para que un navegador que
 * abre la página tarde los vea igual. Sin duplicados (por id de evento).
 * TODO(60 %): persistir en LittleFS; histórico completo de ECG → microSD. */
#include <stddef.h>
#include "contratos.h"

class AsyncWebSocketClient;

#define HISTORIAL_MAX 40

void historial_agregar(const evento_t *e);          /* ignora tipos no relevantes */
void historial_agregar_desde_bloque(const uint8_t *bloque, size_t largo);
void historial_reenviar(AsyncWebSocketClient *cliente);
