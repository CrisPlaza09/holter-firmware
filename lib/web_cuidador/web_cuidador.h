#pragma once
/* web_cuidador.h — Dashboard servido por el nodo cuidador (ARQUITECTURA §10).
 * WiFi en modo punto de acceso (sin depender de la red de la universidad),
 * página estática desde LittleFS (data/), WebSocket en /ws.
 *
 * Protocolo WebSocket:
 *   nodo → navegador, binario: [tipo (1 B)][datos]  tipo = enum tipo_msg
 *   nodo → navegador, texto:   {"tipo":"enlace", ...} cada 1 s
 *   navegador → nodo, texto:   {"op":"hora","t":<ms>}  |  {"op":"ack","id":<id>}
 *                              {"op":"presion"}  (medición inmediata; 60 %) */
#include <stdint.h>
#include <stddef.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#define WEB_SSID      "Holter-Cuidador"
#define WEB_CLAVE     "holter-g11"          /* mínimo 8 caracteres para WPA2 */

void web_iniciar(QueueHandle_t comandos_portatil);
void web_enviar_binario(uint8_t tipo, const uint8_t *datos, size_t n);
void web_enviar_texto(const char *json);
void web_mantenimiento(void);               /* limpiar clientes; llamar ~1 vez/s */
uint32_t web_clientes(void);
