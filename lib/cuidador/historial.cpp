/* historial.cpp — ESQUELETO. Las firmas vienen de historial.h.
 *
 * Guía:
 *   Buffer circular de 40 evento_t (solo alarma, confirmación y presión), sin repetir id+tipo,
 *   protegido con portMUX. historial_agregar_desde_bloque recorre los eventos de un bloque EVENTOS.
 */
#include "historial.h"
#include <Arduino.h>
#include <ESPAsyncWebServer.h>
#include <string.h>
#include "mensajes_cuidador.h"

void historial_agregar(const evento_t *e)
{
    /* TODO */
}

void historial_agregar_desde_bloque(const uint8_t *bloque, size_t largo)
{
    /* TODO */
}

void historial_reenviar(AsyncWebSocketClient *cliente)
{
    /* TODO */
}

