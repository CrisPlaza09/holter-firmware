/* web_cuidador.cpp — ESQUELETO. Las firmas vienen de web_cuidador.h.
 *
 * Guía:
 *   WiFi.softAP, LittleFS.begin, serveStatic("/") con index.html por defecto, WebSocket en /ws.
 *   Texto entrante: {"op":"hora","t":…} y {"op":"ack","id":…} (parseo simple con strstr/strtoull).
 *   Al conectar un navegador: reenviar el historial. Antes de enviar revisar ws.count() y
 *   availableForWriteAll(). Binario = [tipo][datos].
 */
#include "web_cuidador.h"
#include <Arduino.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <ESPAsyncWebServer.h>
#include <string.h>
#include <stdlib.h>
#include "contratos.h"
#include "mensajes_cuidador.h"
#include "reloj_cuidador.h"
#include "historial.h"

void web_iniciar(QueueHandle_t comandos_portatil)
{
    /* TODO */
}

void web_enviar_binario(uint8_t tipo, const uint8_t *datos, size_t n)
{
    /* TODO */
}

void web_enviar_texto(const char *json)
{
    /* TODO */
}

void web_mantenimiento(void)
{
    /* TODO */
}

uint32_t web_clientes(void)
{
    /* TODO */
    return {};
}

