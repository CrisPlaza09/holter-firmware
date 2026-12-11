/* reloj_cuidador.cpp — ESQUELETO. Las firmas vienen de reloj_cuidador.h.
 *
 * Guía:
 *   Igual que reloj del portátil: offset respecto de esp_timer, protegido con portMUX.
 */
#include "reloj_cuidador.h"
#include <Arduino.h>
#include <esp_timer.h>

void reloj_cuidador_ajustar(uint64_t t_unix_ms)
{
    /* TODO */
}

uint64_t reloj_cuidador_ahora_ms(void)
{
    /* TODO */
    return {};
}

bool reloj_cuidador_sincronizado(void)
{
    /* TODO */
    return {};
}

