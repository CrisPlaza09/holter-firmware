#pragma once
/* ble_portatil.h — Periférico BLE del dispositivo portátil (ARQUITECTURA §9).
 * Librería: NimBLE-Arduino 2.x. Tarea t_comms en el núcleo 0.
 *
 * Servicio UUID_SERVICIO_HOLTER con:
 *   CTRL   (write)    ctrl_msg_t: OP_SET_HORA, OP_CONFIRMAR_ALARMA (resto: 60 %)
 *   DATOS  (notify)   bloques fragmentados: frag_hdr_t + ≤ 240 B
 *   ACK    (write)    ack_msg_t (marca de agua: 60 %)
 *   VIVO   (notify)   vivo_t a 1 Hz
 *   ALARMA (indicate) evento_t urgentes: alarmas, confirmaciones, presión
 *
 * Modo en vivo (25 %): mientras hay conexión se envía todo lo que llega;
 * sin conexión los bloques se descartan (la SD los guardará en el 60 %).
 * Con -D PRUEBA_THROUGHPUT se envían bloques ficticios a máxima velocidad. */
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

typedef struct {
    QueueHandle_t bloques;          /* bloque_t* desde t_logger (se devuelven al pool) */
    QueueHandle_t eventos_urgentes; /* evento_t  desde t_logger                        */
    QueueHandle_t confirmaciones;   /* uint32_t  hacia t_dsp                           */
} ble_portatil_colas_t;

void ble_portatil_iniciar(const ble_portatil_colas_t *colas);
bool ble_portatil_conectado(void);
