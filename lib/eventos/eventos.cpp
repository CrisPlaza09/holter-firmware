/* eventos.cpp — ESQUELETO. Las firmas vienen de eventos.h.
 *
 * Guía:
 *   eventos_publicar: id correlativo (bajo sección crítica), t_ms, estado_fsm, y xQueueSend con
 *   timeout 0 (nunca bloquear a quien publica). Si la cola está llena, contar la pérdida y devolver 0.
 */
#include "eventos.h"
#include <Arduino.h>
#include <string.h>
#include "reloj.h"
#include "fsm.h"

void eventos_iniciar(QueueHandle_t cola_eventos)
{
    /* TODO */
}

uint32_t eventos_publicar(evento_t *e)
{
    /* TODO */
    return {};
}

evento_t eventos_nuevo(uint8_t tipo)
{
    /* TODO */
    return {};
}

uint32_t eventos_perdidos(void)
{
    /* TODO */
    return {};
}

