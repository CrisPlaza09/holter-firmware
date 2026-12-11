/* seguridad.cpp — ESQUELETO. Las firmas vienen de seguridad.h.
 *
 * Guía:
 *   t_safety, prioridad 24, cada 100 ms: sobrepresión (> 280 mmHg) y tiempo máximo de inflado (30 s).
 *   Ante falla: presion_emergencia + EV_ALARMA técnica. Registrar en el watchdog.
 */
#include "seguridad.h"
#include <Arduino.h>
#include <esp_task_wdt.h>
#include "config_portatil.h"
#include "contratos.h"
#include "presion.h"
#include "fsm.h"
#include "eventos.h"

void seguridad_iniciar(void)
{
    /* TODO */
}

