#pragma once
/* eventos.h — Publicación de eventos (evento_t) desde cualquier tarea.
 * Asigna id correlativo, marca de tiempo y estado de la FSM, y deja el
 * evento en la cola que consume t_logger (que arma los bloques de eventos
 * y reenvía las alarmas al enlace BLE de inmediato). */
#include <stdint.h>
#include "contratos.h"
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

void     eventos_iniciar(QueueHandle_t cola_eventos);

/* Completa id, t_ms y estado_fsm y encola. Devuelve el id asignado
 * (0 si la cola estaba llena y el evento se perdió). No bloquea. */
uint32_t eventos_publicar(evento_t *e);

/* Crea un evento vacío del tipo indicado (resto en cero). */
evento_t eventos_nuevo(uint8_t tipo);

uint32_t eventos_perdidos(void);
