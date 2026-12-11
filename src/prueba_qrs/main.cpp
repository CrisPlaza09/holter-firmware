/* src/prueba_qrs/main.cpp — Banco de prueba del detector QRS (Pan-Tompkins).
 *
 * Lee el ECG a 250 Hz, lo pasa por qrs_step() y envía por serie la salida de
 * todas las etapas, en uno de dos modos (build_flags del entorno prueba_qrs):
 *
 *   (por defecto)        CSV, una línea por muestra → tools/guardar_qrs.py lo guarda en una carpeta
 *                        (python tools/guardar_qrs.py --puerto COM5 --carpeta capturas/reposo_01)
 *   -D SALIDA_TELEPLOT   formato ">nombre:t_ms:valor" → abrir Teleplot en el puerto serie
 *   -D PRUEBA_SINTETICA  ECG sintético en vez del AD8232 (combinable con cualquiera)
 *
 *   pio run -e prueba_qrs -t upload
 *
 * Columnas del modo CSV (deben coincidir con COLUMNAS en guardar_qrs.py):
 *   n,x,ma,bp,derivada,cuadrado,mwi,spki,npki,thr1,decision,n_candidato,n_r,fuera,correlacion,motivo */
#include <Arduino.h>
#include "qrs.h"
#include "ecg_sintetico.h"

#define FS_HZ       250
#define PERIODO_US  (1000000UL / FS_HZ)   /* 4000 µs */
#define PIN_ECG     34                    /* salida del AD8232 */
#define PIN_LO_P    4                     /* leads-off + */
#define PIN_LO_N    16                    /* leads-off − */

/* Saturación del ADC con 11 dB: en reposo_01 la señal quedó pegada en ~142 y
 * ~3124 mV. Se deja margen para marcar como saturado lo que está en el límite. */
#define X_SAT_MIN_MV  200.0f
#define X_SAT_MAX_MV  3050.0f

static qrs_estado_t qrs;
#ifdef PRUEBA_SINTETICA
static ecg_sint_t sint;
#endif
static uint32_t n = 0;
static uint32_t proximo_us;
static bool     estaba_fuera = false;

static float leer_muestra(bool *fuera)
{
#ifdef PRUEBA_SINTETICA
    bool es_r;
    *fuera = false;
    return ecg_sint_muestra(&sint, &es_r);
#else
    *fuera = digitalRead(PIN_LO_P) || digitalRead(PIN_LO_N);
    return (float)analogReadMilliVolts(PIN_ECG);
#endif
}

void setup()
{
    Serial.begin(921600);
#ifdef PRUEBA_SINTETICA
    ecg_sint_config_t c = ecg_sint_config_defecto();
    ecg_sint_iniciar(&sint, &c);
#else
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_ECG, ADC_11db);   /* rango útil ≈ 150–3100 mV */
    pinMode(PIN_LO_P, INPUT);
    pinMode(PIN_LO_N, INPUT);
#endif
    qrs_iniciar(&qrs);
#ifndef PRUEBA_SINTETICA
    qrs_configurar_saturacion(&qrs, X_SAT_MIN_MV, X_SAT_MAX_MV);
#endif
    proximo_us = micros();
}

void loop()
{
    /* 1. Esperar el instante de la muestra: avanza 4000 µs exactos, sin acumular error */
    while ((int32_t)(micros() - proximo_us) < 0) { }
    proximo_us += PERIODO_US;
    if ((int32_t)(micros() - proximo_us) > (int32_t)PERIODO_US)
        proximo_us = micros() + PERIODO_US;       /* atraso: re-anclar (se ve como salto en n vs tiempo) */

    /* 2. Adquirir */
    bool fuera;
    float x = leer_muestra(&fuera);

    /* 3. Detector. Tras una desconexión se reinicia: los umbrales aprendidos ya no sirven */
    if (!fuera && estaba_fuera) qrs_reiniciar(&qrs);
    estaba_fuera = fuera;
    uint32_t n_r;
    if (!fuera) qrs_step(&qrs, x, n, &n_r);
    qrs_etapas_t e_copia = *qrs_etapas(&qrs);     /* con electrodos fuera: última muestra válida... */
    if (fuera) e_copia.decision = QRS_DEC_NINGUNA; /* ...pero sin repetir su decisión */
    const qrs_etapas_t *e = &e_copia;

    /* 4. Salida (~75–80 B por muestra → ~20 kB/s; cabe holgado a 921600 baudios) */
#ifdef SALIDA_TELEPLOT
    unsigned long t = (unsigned long)n * (1000UL / FS_HZ);   /* tiempo de adquisición, ms */
    Serial.printf(">x:%lu:%.0f\n>bp:%lu:%.2f\n>der2:%lu:%.4f\n>mwi:%lu:%.4f\n>thr1:%lu:%.4f\n",
                  t, x, t, e->bp, t, e->cuadrado, t, e->mwi, t, e->thr1);
    if (e->decision == QRS_DEC_QRS)   /* marca en el instante estimado del R */
        Serial.printf(">latido:%lu:1\n", (unsigned long)e->n_r * (1000UL / FS_HZ));
    if (e->decision == QRS_DEC_ARTEFACTO)   /* marca en el instante del candidato */
        Serial.printf(">artefacto:%lu:1\n", (unsigned long)e->n_candidato * (1000UL / FS_HZ));
#else
    Serial.printf("%lu,%.1f,%.2f,%.3f,%.4f,%.5f,%.5f,%.5f,%.5f,%.5f,%u,%lu,%lu,%d,%.3f,%u\n",
                  (unsigned long)n, x, e->ma, e->bp, e->derivada, e->cuadrado, e->mwi,
                  e->spki, e->npki, e->thr1, e->decision,
                  (unsigned long)e->n_candidato, (unsigned long)e->n_r, (int)fuera,
                  e->correlacion, e->motivo);
#endif
    n++;
}
