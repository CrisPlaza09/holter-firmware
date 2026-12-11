/* fuente_ecg.cpp — ESQUELETO. Las firmas vienen de fuente_ecg.h.
 *
 * Guía:
 *   Tres variantes con #if defined(FUENTE_ECG_ADC_INTERNO) / FUENTE_ECG_SINTETICA / FUENTE_ECG_ADS1115.
 *   ADC interno: analogReadResolution(12), atenuación 11 dB en GPIO34, analogReadMilliVolts,
 *   LO+/LO- con digitalRead, saturada si mV fuera de [150, 3100].
 *   Sintética: ecg_sint_iniciar con semilla esp_random() y ecg_sint_muestra en cada lectura.
 */
#include "fuente_ecg.h"
#include <Arduino.h>
#include "config_portatil.h"
#include "contratos.h"
#include "ecg_sintetico.h"   /* para la variante FUENTE_ECG_SINTETICA */

void fuente_ecg_iniciar(void)
{
    /* TODO */
}

muestra_ecg_t fuente_ecg_leer(void)
{
    /* TODO */
    return {};
}

uint8_t fuente_ecg_frontend(void)
{
    /* TODO */
    return {};
}

const char *fuente_ecg_nombre(void)
{
    /* TODO */
    return {};
}

