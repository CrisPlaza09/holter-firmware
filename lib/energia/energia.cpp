/* energia.cpp — ESQUELETO. Las firmas vienen de energia.h.
 *
 * Guía:
 *   t_housekeeping cada 10 s: leer batería (solo con -D MEDIR_BATERIA; si no, 0 mV y soc 255),
 *   actualizar telemetría y publicar EV_BATERIA cada 60 s.
 */
#include "energia.h"
#include <Arduino.h>
#include "config_portatil.h"
#include "contratos.h"
#include "telemetria.h"
#include "eventos.h"

void energia_iniciar(void)
{
    /* TODO */
}

