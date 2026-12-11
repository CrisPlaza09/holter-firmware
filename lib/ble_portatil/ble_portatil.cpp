/* ble_portatil.cpp — ESQUELETO. Las firmas vienen de ble_portatil.h.
 *
 * Guía:
 *   NimBLE-Arduino 2.x (los callbacks reciben NimBLEConnInfo&):
 *     1. init, setMTU(247), servidor, servicio y 5 características (propiedades según el .h).
 *     2. Callbacks del servidor: onConnect (conectado, pedir intervalo 30–60 ms),
 *        onDisconnect (volver a anunciar), onMTUChange (guardar MTU).
 *     3. CTRL onWrite: OP_SET_HORA → reloj_ajustar + EV_SYNC_RTC; OP_CONFIRMAR_ALARMA → cola a t_dsp.
 *     4. Anunciar el UUID del servicio (nombre en la respuesta de escaneo).
 *     5. t_comms (núcleo 0): bloque → fragmentar en trozos de MTU-3-4 bytes con frag_hdr_t y
 *        notificar (reintentar si notify() falla) → devolver al pool; urgentes por indicate;
 *        vivo_t cada 1 s.
 *   Primera prueba: la app nRF Connect del celular, antes de tener el nodo cuidador.
 */
#include "ble_portatil.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <string.h>
#include "config_portatil.h"
#include "contratos.h"
#include "bloques.h"
#include "pool_bloques.h"
#include "telemetria.h"
#include "reloj.h"
#include "eventos.h"

void ble_portatil_iniciar(const ble_portatil_colas_t *colas)
{
    /* TODO */
}

bool ble_portatil_conectado(void)
{
    /* TODO */
    return {};
}

