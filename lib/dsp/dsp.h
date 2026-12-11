#pragma once
/* dsp.h — Tarea t_dsp (ARQUITECTURA §6 y §8).
 * Por muestra: detector QRS → instantes R → estimador de FC.
 * Cada segundo: FC, clase de calidad (ECG-5), alarmas de FC y técnicas,
 * confirmaciones recibidas, salida GPIO27, evento el bloque DETECTOR y telemetría. */
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

typedef struct {
    QueueHandle_t muestras;        /* muestra_dsp_t desde t_acq            */
    QueueHandle_t confirmaciones;  /* uint32_t id de alarma desde t_comms  */
} dsp_colas_t;

void     dsp_iniciar(const dsp_colas_t *colas);
uint32_t dsp_latidos_totales(void);
