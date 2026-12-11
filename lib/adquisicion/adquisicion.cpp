/* adquisicion.cpp — ESQUELETO. Las firmas vienen de adquisicion.h.
 *
 * Guía:
 *   1. ISR (IRAM_ATTR): solo vTaskNotifyGiveFromISR a t_acq y portYIELD si corresponde.
 *   2. Timer de 1 MHz con alarma cada 4000 µs. La API cambia entre core 2.x y 3.x: aislarla en una
 *      función con #if ESP_ARDUINO_VERSION_MAJOR >= 3. Iniciarlo DENTRO de t_acq para que la
 *      interrupción quede en el núcleo 1.
 *   3. t_acq: ticks = ulTaskNotifyTake(pdTRUE, 20 ms). Si ticks > 1 se perdieron muestras:
 *      repetir la última con CAL_HUECO para que un bloque siga siendo exactamente 1 s.
 *   4. Cada muestra: a la cola de t_dsp (sin bloquear) y al bloque actual.
 *      Bloque k = muestras 250k..250k+249 → seq = n/250. En pos 0 tomar del pool; en pos 249
 *      cerrar (CRC) y enviar a t_logger. Sin buffer libre, ese segundo se pierde y el siguiente
 *      lleva CAL_HUECO.
 *   5. esp_task_wdt_add al empezar y esp_task_wdt_reset una vez por segundo.
 */
#include "adquisicion.h"
#include <Arduino.h>
#include <esp_task_wdt.h>
#if __has_include(<esp_arduino_version.h>)
#include <esp_arduino_version.h>
#endif
#ifndef ESP_ARDUINO_VERSION_MAJOR
#define ESP_ARDUINO_VERSION_MAJOR 2
#endif
#include "config_portatil.h"
#include "contratos.h"
#include "fuente_ecg.h"
#include "pool_bloques.h"
#include "reloj.h"
#include "sesion.h"
#include "telemetria.h"

void adquisicion_iniciar(const adquisicion_colas_t *colas)
{
    /* TODO */
}

uint32_t adquisicion_muestras_perdidas(void)
{
    /* TODO */
    return {};
}

uint32_t adquisicion_descartes_dsp(void)
{
    /* TODO */
    return {};
}

