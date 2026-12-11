/* ble_cuidador.cpp — ESQUELETO. Las firmas vienen de ble_cuidador.h.
 *
 * Guía:
 *   1. Escaneo: onResult → si anuncia UUID_SERVICIO_HOLTER, guardar la dirección y detener.
 *      Conectar en la tarea, nunca dentro del callback.
 *   2. Conectar, obtener el servicio, suscribirse a DATOS y VIVO (notify) y ALARMA (indicate).
 *      Si conoce la hora (reloj_cuidador), enviarla con OP_SET_HORA.
 *   3. Reensamblado en el callback de DATOS: idx_frag 0 reinicia el buffer; fragmento fuera de orden
 *      → descartar el bloque; al llegar el último, bloque_verificar y contar seq perdidos.
 *   4. Todo lo recibido va a la cola de salida como msg_puente_t; comandos del web → escribir CTRL.
 *   5. onDisconnect → volver a escanear.
 */
#include "ble_cuidador.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <string.h>
#include "contratos.h"
#include "bloques.h"
#include "mensajes_cuidador.h"
#include "reloj_cuidador.h"

void ble_cuidador_iniciar(const ble_cuidador_colas_t *colas)
{
    /* TODO */
}

ble_cuidador_estado_t ble_cuidador_estado(void)
{
    /* TODO */
    return {};
}

