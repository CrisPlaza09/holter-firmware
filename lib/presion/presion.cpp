/* presion.cpp — ESQUELETO. Las firmas vienen de presion.h.
 *
 * Guía:
 *   Etapa 25 %: ciclo simulado cada 100 ms que recorre la FSM de presión real:
 *   REPOSO (espera el intervalo) → INFLADO (+25 mmHg/s hasta 170) → DESINFLADO (-2,5 mmHg/s con
 *   oscilación de 1,2 Hz cuya amplitud es máxima en la presión media) → publicar EV_PRESION →
 *   DESCARGA → REPOSO. presion_emergencia apaga bomba, abre válvula y marca aborto.
 *   Ojo: separar la "base" de la rampa de la presión mostrada, o la oscilación se acumula.
 */
#include "presion.h"
#include <Arduino.h>
#include <math.h>
#include "config_portatil.h"
#include "contratos.h"
#include "drv_presion.h"
#include "eventos.h"
#include "fsm.h"
#include "telemetria.h"

void presion_iniciar(void)
{
    /* TODO */
}

void presion_solicitar_medicion(void)
{
    /* TODO */
}

void presion_emergencia(uint8_t causa)
{
    /* TODO */
}

uint16_t presion_actual_x10(void)
{
    /* TODO */
    return {};
}

