#pragma once
/* calidad.h — Clasificación de calidad de señal ECG, una vez por segundo (ECG-5).
 * Módulo puro: no llama a qrs; devuelve acciones que aplica quien orquesta
 * (dsp en el firmware, tools/arnes en el PC).
 *
 * 1. Evidencia del segundo (prioridad de arriba hacia abajo):
 *      DESCONECTADO  ≥ 1 muestra con LO+ o LO−
 *      SATURACION    ≥ 1 muestra fuera del rango útil del ADC
 *      RUIDO         NPKI/SPKI > CALIDAD_UMBRAL_RUIDO, o
 *                    ≥ CALIDAD_ARTEFACTOS_RUIDO artefactos por amplitud o forma
 *    La validez de la FC NO es evidencia: una pausa real deja la FC inválida con
 *    la señal limpia, y etiquetarla como ruido suprimiría su alarma.
 *
 * 2. Persistencia asimétrica: se degrada en el mismo segundo en que aparece la
 *    evidencia; se vuelve solo tras CALIDAD_S_RECUPERACION segundos limpios
 *    seguidos, conservando mientras tanto la clase mala.
 *
 * 3. APRENDIENDO = el detector aprende umbrales tras el inicio o tras una
 *    recuperación (incluida la reconexión de electrodos). Dura mientras
 *    qrs_aprendiendo() sea true. Un reaprendizaje espontáneo del QRS (3 s sin
 *    latidos, p. ej. una pausa) NO cambia la clase: sigue VALIDA.
 *
 * 4. Acciones sobre el QRS:
 *      bloquear_reaprendizaje  mientras la clase sea SATURACION o DESCONECTADO.
 *                              No en RUIDO: la evidencia de ruido sale de los
 *                              propios umbrales del QRS, y congelarlos podría
 *                              dejar la clase atrapada en RUIDO para siempre.
 *      reaprender              una vez, al recuperarse (clase mala → APRENDIENDO). */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"

#define CALIDAD_UMBRAL_RUIDO      0.5f  /* NPKI/SPKI (ARQUITECTURA §6)                 */
#define CALIDAD_ARTEFACTOS_RUIDO  2     /* por segundo; sin ajustar con datos (ver .cpp) */
#define CALIDAD_S_RECUPERACION    3     /* segundos limpios para salir de una clase mala */

typedef struct {
    uint16_t muestras_fuera;       /* muestras del segundo con LO+ o LO−             */
    uint16_t muestras_saturadas;   /* muestras del segundo fuera del rango del ADC   */
    uint16_t artefactos_forma;     /* artefactos por amplitud o forma (no saturación) */
    float    relacion_ruido;       /* qrs_relacion_ruido(): 0 mientras aprende       */
    bool     qrs_aprendiendo;      /* qrs_aprendiendo() al cierre del segundo        */
} calidad_entrada_t;

typedef struct {
    uint8_t clase;                 /* enum clase_calidad vigente                     */
    uint8_t segundos_limpios;      /* racha de segundos sin evidencia (en clase mala) */
} calidad_estado_t;

typedef struct {
    uint8_t clase;                   /* enum clase_calidad                           */
    bool    bloquear_reaprendizaje;  /* → qrs_bloquear_reaprendizaje()                */
    bool    reaprender;              /* → qrs_reaprender() (flanco, una sola vez)     */
} calidad_salida_t;

/* Estado inicial: APRENDIENDO (el QRS arranca aprendiendo). */
void calidad_iniciar(calidad_estado_t *st);

/* Evalúa un segundo. */
calidad_salida_t calidad_evaluar_1s(calidad_estado_t *st, const calidad_entrada_t *e);

/* true para DESCONECTADO, SATURACION y RUIDO. */
bool calidad_es_mala(uint8_t clase);

const char *calidad_nombre(uint8_t clase);
