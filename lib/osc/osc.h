#pragma once
/* osc.h — Estimación oscilométrica de la presión arterial (PRE-5). Módulo puro: sin hardware.
 *
 * Entrada: el segmento de MEDICIÓN (desinflado con la bomba apagada) ya en mmHg, muestreado a
 * fs uniforme. Se procesa en bloque al terminar el desinflado: el filtrado es de fase cero
 * (adelante + atrás), así que no hay retardo que compensar entre presión y oscilación.
 *
 *   p[n] ─┬─► [1] pasa-bajos 0,4 Hz, fase cero ─────────► P_c(t)  presión del brazalete
 *         └─► [2] pasa-banda 0,5–4 Hz, fase cero ───────► o(t)    oscilaciones
 *                       │
 *   [3] latidos: máximos de o(t) separados ≥ 0,45 s, sin los picos débiles (ruido en la cola
 *       diastólica); A_k = máx − mín previo; P_k = P_c en el máx.
 *   [4] orden por P (el eje es la presión, no el tiempo: el desinflado no es lineal)
 *   [5] rechazo de atípicos: A_k ≥ 2 × mediana de los 4 latidos vecinos
 *   [6] envolvente A_s: mediana de 3 y luego media de 3 (bordes replicados)
 *   [7] PAM = P en el máximo de A_s
 *       PAS = cruce de R_s·A_max por encima de la PAM; PAD = cruce de R_d·A_max por debajo
 *       (interpolación lineal entre los dos latidos que rodean el cruce)
 *
 * Justificación de cada etapa: docs/OSCILOMETRIA.md. La misma especificación está escrita en
 * Python en tools/oscilometria.py; el test test_osc verifica que coinciden.
 *
 * Los filtros se diseñan en tiempo de ejecución para la fs real (Butterworth por transformación
 * bilineal con pre-distorsión, igual que scipy.signal.butter) y se aplican como
 * scipy.signal.filtfilt: extensión impar de 3·(orden+1) muestras en cada borde y estado
 * inicial en régimen permanente. Así el resultado coincide con la referencia Python.
 *
 * Memoria: el llamador entrega p[] y o[] (n floats cada uno) y un osc_trabajo_t (11,5 KB),
 * ambos estáticos: nada grande va al stack. A 11,5 Hz, 90 s de desinflado son 1035 muestras
 * (8 KB entre p y o); a 80 Hz serían 7200 (58 KB): ahí conviene diezmar antes. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"

/* ---------- Filtros ---------- */
#define OSC_FC_PRESION_HZ     0.4f   /* bajo la FC mínima (40 lpm = 0,67 Hz)                    */
#define OSC_BANDA_BAJA_HZ     0.5f   /* quita la rampa: 2,5–6 mmHg por latido, del orden de A   */
#define OSC_BANDA_ALTA_HZ     4.0f   /* deja la fundamental y los primeros armónicos del pulso  */
#define OSC_PAD_MAX           15     /* extensión de filtfilt: 3 × (4 + 1) para el pasa-banda   */

/* ---------- Latidos ---------- */
#define OSC_DIST_MIN_S        0.45f  /* separación mínima entre picos: 133 lpm                   */
#define OSC_PICO_REL_MIN      0.25f  /* pico débil: subida < 0,25 × la de sus dos vecinos        */
#define OSC_MAX_PICOS         512    /* máximos locales de o(t) antes de filtrar por distancia   */
#define OSC_MAX_LATIDOS       256    /* 90 s a 170 lpm                                           */
#define OSC_MAX_MUESTRAS      65535  /* índices en uint16_t                                      */

/* Resultado del análisis. Los códigos ≠ OSC_OK son motivos de aborto o repetición. */
typedef enum {
    OSC_OK = 0,
    OSC_ERR_PARAMETROS,       /* n muy corto, n > OSC_MAX_MUESTRAS o fs ≤ 2,1 × 4 Hz         */
    OSC_ERR_DEMASIADOS_PICOS, /* > OSC_MAX_PICOS máximos locales o > OSC_MAX_LATIDOS latidos */
    OSC_ERR_POCOS_LATIDOS,    /* < min_latidos latidos                                        */
    OSC_ERR_MOVIMIENTO,       /* atípicos > max_rechazados o irregularidad > máx.           */
    OSC_ERR_AMPLITUD_BAJA,    /* A_max < a_min_mmhg: no hay oscilaciones distinguibles       */
    OSC_ERR_SIN_MAXIMO,       /* el máximo de A_s está a < min_flanco latidos de un extremo  */
    OSC_ERR_SIN_CRUCE_PAS,    /* A_s no baja de R_s·A_max arriba: se infló poco              */
    OSC_ERR_SIN_CRUCE_PAD     /* A_s no baja de R_d·A_max abajo: se terminó antes de la PAD  */
} osc_codigo_t;

/* Avisos que no invalidan la medición (OR de bits en osc_resultado_t.avisos). */
#define OSC_AVISO_TASA_ALTA   0x01   /* desinflado medio > tasa_max: pocos latidos por mmHg       */
#define OSC_AVISO_TASA_BAJA   0x02   /* desinflado medio < tasa_min: medición larga              */

typedef struct {
    float r_s;               /* razón sistólica  (0,50; literatura 0,45–0,57)                    */
    float r_d;               /* razón diastólica (0,70; literatura 0,6–0,82)                     */
    float rechazo_rel;       /* atípico si A ≥ rechazo_rel × mediana de 4 vecinos (2,0)          */
    float max_rechazados;    /* fracción de atípicos sobre la que se declara movimiento (0,15)   */
    float max_irregularidad; /* irregularidad sobre la que se declara movimiento (0,12)          */
    /* Estos dos umbrales salen de 500 desinflados sintéticos con y sin golpes al azar
     * (docs/OSCILOMETRIA.md §5) y de solo dos capturas reales (brazo1: 0,066 y 6 %;
     * brazo2: 0,028 y 0 %). PROVISIONALES: revisar con cada captura nueva. */
    float a_min_mmhg;        /* A_max mínima (0,15 mmHg ≈ 14 × el ruido en reposo)               */
    uint8_t min_latidos;     /* latidos detectados mínimos (6)                                   */
    uint8_t min_flanco;      /* latidos válidos mínimos a cada lado del máximo (4)               */
    float tasa_min, tasa_max;/* mmHg/s para los avisos (1 y 6)                                   */
} osc_config_t;

typedef struct {
    uint8_t  codigo;         /* osc_codigo_t                                                      */
    uint8_t  avisos;         /* OSC_AVISO_*                                                       */
    float    pam, pas, pad;  /* mmHg; NAN si no se pudo calcular                                  */
    float    a_max;          /* mmHg pico a pico, en la envolvente suavizada                      */
    float    irregularidad;  /* RMS(A − A_s) / A_max: dispersión de los latidos en torno a la
                                envolvente (brazo1 0,066; brazo2 0,028; sintético limpio ≤ 0,02)   */
    float    pulso_lpm;      /* 60 / promedio de los intervalos a ≤ 20 % de su mediana            */
    float    tasa_mmhg_s;    /* desinflado medio entre el primer y el último latido válido        */
    uint16_t n_latidos;      /* detectados                                                        */
    uint16_t n_rechazados;   /* atípicos                                                          */
    uint16_t n_validos;      /* usados en la envolvente                                           */
    uint16_t flanco_alto;    /* latidos válidos sobre la PAM                                      */
    uint16_t flanco_bajo;    /* latidos válidos bajo la PAM                                       */
} osc_resultado_t;

/* Sección biquad: y = (b0 + b1 z⁻¹ + b2 z⁻²) / (1 + a1 z⁻¹ + a2 z⁻²). */
typedef struct { double b0, b1, b2, a1, a2; } osc_biquad_t;

/* Espacio de trabajo. Después de osc_analizar, la envolvente queda disponible en
 * latido_idx/P/A/As[0 .. n_validos−1], ordenada por presión ascendente (para graficar o
 * guardar). Las primeras n_latidos entradas de A_det y valido son TODOS los latidos
 * detectados, en ese mismo orden por presión, antes del rechazo. */
typedef struct {
    uint16_t pico[OSC_MAX_PICOS];
    uint16_t orden[OSC_MAX_PICOS];
    uint8_t  conservar[OSC_MAX_PICOS];
    uint16_t latido_idx[OSC_MAX_LATIDOS];  /* índice de muestra del máximo de o(t)             */
    float    P[OSC_MAX_LATIDOS];           /* presión del brazalete en ese máximo              */
    float    A[OSC_MAX_LATIDOS];           /* amplitud pico a pico                             */
    float    As[OSC_MAX_LATIDOS];          /* envolvente suavizada                             */
    float    rr[OSC_MAX_LATIDOS];          /* muestras desde el latido anterior (en el tiempo) */
    float    A_det[OSC_MAX_LATIDOS];
    uint8_t  valido[OSC_MAX_LATIDOS];
    float    tmp[OSC_MAX_LATIDOS];
    float    subida[OSC_MAX_PICOS];
} osc_trabajo_t;

osc_config_t osc_config_defecto(void);

/* Analiza un segmento de medición.
 *   p  : ENTRADA presión en mmHg (n muestras). SALIDA: P_c(t), la presión filtrada.
 *   o  : SALIDA o(t), las oscilaciones (n muestras).
 *   fs : frecuencia de muestreo real (Hz), p. ej. 11,5 con el HX711 en RATE = 0.
 * Devuelve r->codigo. Con OSC_OK, pam/pas/pad son válidos. */
osc_codigo_t osc_analizar(float *p, float *o, uint16_t n, float fs, const osc_config_t *cfg,
                          osc_trabajo_t *w, osc_resultado_t *r);

/* Para analizar un registro COMPLETO (inflado + desinflado), p. ej. una captura del banco:
 * [i0, i1) va desde asentamiento_s después del máximo hasta que la presión baja de p_fin.
 * En el firmware no se usa: la FSM de presión ya sabe cuándo empieza y termina la medición. */
void osc_buscar_desinflado(const float *p, uint32_t n, float fs, float asentamiento_s,
                           float p_fin, uint32_t *i0, uint32_t *i1);

/* Traduce al contrato: sis/dia/med/fc ×10, codigo (enum codigo_presion) y n_oscilaciones.
 * seq_bloque_ini y cal_version los pone el llamador. Si fc_lpm ≤ 0 se usa el pulso
 * oscilométrico. */
void osc_a_resultado_presion(const osc_resultado_t *r, float fc_lpm, resultado_presion_t *out);

/* Nombre corto del código ("ok", "sin_cruce_pas", ...), para depurar. */
const char *osc_codigo_nombre(uint8_t codigo);

/* --- Expuestas para los tests (comparación con scipy) --------------------------------- */
/* Butterworth de orden 2, como scipy.signal.butter(2, fc, 'low', fs=fs, output='sos'). */
void osc_butter_pasabajos(float fc, float fs, osc_biquad_t *s);
/* Butterworth de orden 2 por borde, como butter(2, [f1, f2], 'band', fs=fs, output='sos'):
 * s[0] tiene los ceros en z = −1 y s[1] en z = +1 (mismo orden que scipy). */
void osc_butter_pasabanda(float f1, float f2, float fs, osc_biquad_t s[2]);
/* Filtrado de fase cero en el lugar, como scipy.signal.filtfilt(b, a, x) con el filtro
 * equivalente en forma b/a: padlen = 3 × (2·n_sec + 1). Requiere n > padlen. */
bool osc_filtfilt(const osc_biquad_t *s, int n_sec, float *x, uint16_t n);
