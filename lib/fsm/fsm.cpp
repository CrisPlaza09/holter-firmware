/* fsm.cpp — ESQUELETO. Las firmas vienen de fsm.h.
 *
 * Guía:
 *   Dos variables (sistema, presión) y una función traducir(s, p) → estado del enunciado:
 *     ARRANQUE→REPOSO, FALLA→FALLA, APAGADO→APAGADO; en OPERACIÓN manda la FSM de presión
 *     (INFLADO/DESINFLADO→MED_PRESION, DESCARGA/ABORTO→DESCARGA_BRAZALETE, REPOSO→ADQ_ECG).
 *   Cada cambio publica EV_TRANSICION_FSM si el estado traducido cambió. APAGADO_SEGURO es terminal.
 */
#include "fsm.h"
#include <Arduino.h>
#include "contratos.h"
#include "eventos.h"

void fsm_iniciar(void)
{
    /* TODO */
}

void fsm_sistema_ir(uint8_t nuevo, uint8_t causa)
{
    /* TODO */
}

void fsm_presion_ir(uint8_t nuevo, uint8_t causa)
{
    /* TODO */
}

uint8_t fsm_sistema(void)
{
    /* TODO */
    return {};
}

uint8_t fsm_presion(void)
{
    /* TODO */
    return {};
}

uint8_t fsm_estado_contrato(void)
{
    /* TODO */
    return {};
}

const char *fsm_nombre_contrato(uint8_t estado)
{
    /* TODO */
    return {};
}

