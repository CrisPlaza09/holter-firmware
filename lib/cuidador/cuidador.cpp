/* cuidador.cpp — ESQUELETO. Las firmas vienen de cuidador.h.
 *
 * Guía:
 *   Crear las dos colas, web_iniciar, ble_cuidador_iniciar y t_puente:
 *   recibir msg_puente_t → actualizar historial → reenviar al navegador; cada 1 s enviar el
 *   JSON de estado del enlace (conectado, bloques, CRC, perdidos, kB/s) y limpiar clientes.
 */
#include "cuidador.h"
#include <Arduino.h>
#include "contratos.h"
#include "mensajes_cuidador.h"
#include "ble_cuidador.h"
#include "web_cuidador.h"
#include "historial.h"

void cuidador_iniciar(void)
{
    /* TODO */
}

