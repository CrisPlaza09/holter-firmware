/* telemetria.cpp — ESQUELETO. Las firmas vienen de telemetria.h.
 *
 * Guía:
 *   Un vivo_t estático protegido con portMUX. Cada setter modifica solo sus campos.
 *   telemetria_leer copia bajo la sección crítica y completa t_ms (reloj) y estado_fsm (fsm).
 *   soc = 255 significa "sin medición".
 */
#include "telemetria.h"
#include <Arduino.h>
#include <string.h>
#include "reloj.h"
#include "fsm.h"

void telemetria_iniciar(void)
{
    /* TODO */
}

void telemetria_fc(uint16_t fc_x10, uint8_t clase_calidad)
{
    /* TODO */
}

void telemetria_presion(uint16_t presion_x10, bool bomba_on, uint8_t valvula_duty)
{
    /* TODO */
}

void telemetria_bateria(uint16_t vbat_mv, uint8_t soc)
{
    /* TODO */
}

void telemetria_fallas(uint8_t mascara)
{
    /* TODO */
}

void telemetria_seq_ecg(uint32_t seq)
{
    /* TODO */
}

vivo_t telemetria_leer(void)
{
    /* TODO */
    return {};
}

