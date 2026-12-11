/* reloj.cpp — ESQUELETO. Las firmas vienen de reloj.h.
 *
 * Guía:
 *   hora = esp_timer_get_time()/1000 + offset. reloj_ajustar calcula el offset nuevo, guarda la
 *   diferencia con el anterior (delta) y cuenta el ajuste. El offset es de 64 bits y lo leen varias
 *   tareas: protegerlo con portENTER_CRITICAL/portEXIT_CRITICAL (en 32 bits no es atómico).
 */
#include "reloj.h"
#include <Arduino.h>
#include <esp_timer.h>

void reloj_iniciar(void)
{
    /* TODO */
}

uint64_t reloj_ahora_ms(void)
{
    /* TODO */
    return {};
}

void reloj_ajustar(uint64_t t_unix_ms)
{
    /* TODO */
}

bool reloj_sincronizado(void)
{
    /* TODO */
    return {};
}

int32_t reloj_ultimo_delta_ms(void)
{
    /* TODO */
    return {};
}

uint32_t reloj_cuenta_ajustes(void)
{
    /* TODO */
    return {};
}

