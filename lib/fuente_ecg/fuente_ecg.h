#pragma once
/* fuente_ecg.h — Abstracción de la fuente de ECG (ARQUITECTURA §5).
 * t_acq llama a fuente_ecg_leer() una vez por tick; no sabe de dónde viene
 * la muestra. La variante se elige con un flag en platformio.ini:
 *   -D FUENTE_ECG_ADC_INTERNO  AD8232 → GPIO34 (analogReadMilliVolts), en mV
 *   -D FUENTE_ECG_SINTETICA    generador ecg_sintetico (demo sin electrodos)
 *   -D FUENTE_ECG_ADS1115      AD8232 → ADS1115 A0–A1 (TODO: cuando llegue el ADS)
 * Se llama SIEMPRE desde una tarea, nunca desde la ISR. */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    int16_t valor;        /* mV (ADC interno / sintética) o cuentas (ADS1115) */
    bool    lo_p, lo_n;   /* electrodos desconectados */
    bool    saturada;     /* fuera del rango útil del conversor */
} muestra_ecg_t;

void          fuente_ecg_iniciar(void);
muestra_ecg_t fuente_ecg_leer(void);
uint8_t       fuente_ecg_frontend(void);   /* enum frontend (contratos.h) */
const char   *fuente_ecg_nombre(void);
