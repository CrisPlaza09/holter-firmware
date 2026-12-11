#pragma once
/* mensajes_cuidador.h — Mensajes internos del nodo cuidador entre la tarea
 * BLE (entrada) y el servidor web (salida), y comandos en sentido inverso.
 * El primer byte de cada mensaje binario por WebSocket es `tipo`. */
#include <stdint.h>
#include "contratos.h"

enum tipo_msg {
    MSG_BLOQUE = 1,     /* bloque completo verificado (cabecera + payload válido) */
    MSG_VIVO   = 2,     /* vivo_t                                                  */
    MSG_EVENTO = 3      /* evento_t suelto (alarma, confirmación, presión)          */
};

typedef struct {
    uint8_t  tipo;
    uint16_t largo;
    uint8_t  datos[TAM_BLOQUE_MAX];
} msg_puente_t;

/* Comandos del navegador hacia el portátil (se escriben en CTRL) */
typedef struct {
    ctrl_msg_t ctrl;
} cmd_portatil_t;
