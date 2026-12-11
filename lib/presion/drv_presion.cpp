/* drv_presion.cpp — ESQUELETO. Las firmas vienen de drv_presion.h.
 *
 * Guía:
 *   Etapa 25 %: configurar GPIO13/14 en bajo y devolver false en iniciar/leer.
 *   Bomba y válvula solo se accionan con -D ACTUADORES_REALES (sin energía la válvula queda abierta).
 */
#include "drv_presion.h"
#include <Arduino.h>
#include "config_portatil.h"
#include "contratos.h"

bool presion_drv_iniciar(void)
{
    /* TODO */
    return {};
}

bool presion_drv_leer(int32_t *codigo)
{
    /* TODO */
    return {};
}

uint16_t presion_drv_fs_hz(void)
{
    /* TODO */
    return {};
}

uint8_t presion_drv_frontend(void)
{
    /* TODO */
    return {};
}

void presion_drv_bomba(bool encendida)
{
    /* TODO */
}

void presion_drv_valvula(uint8_t duty)
{
    /* TODO */
}

