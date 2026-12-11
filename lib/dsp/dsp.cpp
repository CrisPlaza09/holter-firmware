/* dsp.cpp — ESQUELETO. Las firmas vienen de dsp.h.
 *
 * Guía:
 *   t_dsp bloquea en la cola de muestras. Por muestra:
 *     - con electrodo suelto no alimentar el QRS; al reconectar, qrs_reiniciar.
 *     - qrs_step → si hay latido, fc_agregar_latido.
 *   Una vez por segundo (n % 250 == 249): fc_calcular, calidad_clasificar, telemetria_fc,
 *   publicar el bloque DETECTOR, alarmas_evaluar_1s → publicar cada transición (guardar el id de las
 *   activaciones), atender confirmaciones de la cola y manejar GPIO27.
 *   qrs_estado_t es grande (~1,7 KB): estático, no en el stack.
 */
#include "dsp.h"
#include <Arduino.h>
#include "config_portatil.h"
#include "contratos.h"
#include "adquisicion.h"
#include "qrs.h"
#include "fc.h"
#include "calidad.h"
#include "alarmas.h"
#include "eventos.h"
#include "telemetria.h"

void dsp_iniciar(const dsp_colas_t *colas)
{
    /* TODO */
}

uint32_t dsp_latidos_totales(void)
{
    /* TODO */
    return {};
}

