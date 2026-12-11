/* sistema.cpp — ESQUELETO. Las firmas vienen de sistema.h.
 *
 * Guía:
 *   Orden: fsm, reloj, telemetría → logger_preparar() (monta la SD, define la sesión y los seq/id
 *   iniciales; crea el pool) → crear las colas → eventos (antes que cualquiera que publique) →
 *   fuente_ecg → dsp (cadena con los seq/id de logger) → logger_iniciar(NUCLEO_TIEMPO_REAL,
 *   PRIO_LOGGER) → presión → seguridad → energía → BLE
 *   → adquisición AL FINAL (si el timer parte antes, las muestras llegan a colas sin lector)
 *   → fsm_sistema_ir(SIS_OPERACION).
 *   El diagrama del flujo va en el comentario: es el mapa del proyecto.
 */
#include "sistema.h"
#include <Arduino.h>
#include "config_portatil.h"
#include "contratos.h"
#include "sesion.h"
#include "reloj.h"
#include "telemetria.h"
#include "fsm.h"
#include "eventos.h"
#include "pool_bloques.h"
#include "fuente_ecg.h"
#include "adquisicion.h"
#include "dsp.h"
#include "logger.h"
#include "presion.h"
#include "seguridad.h"
#include "energia.h"
#include "ble_portatil.h"

void sistema_iniciar(void)
{
    /* TODO */
}

