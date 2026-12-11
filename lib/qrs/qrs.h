#pragma once
/* qrs.h — Detector QRS Pan-Tompkins modificado, fs = 250 Hz (ARQUITECTURA §6).
 * Módulo puro: sin hardware. Todo el estado vive en qrs_estado_t.
 *
 * Cadena por muestra (una función estática por etapa en qrs.cpp):
 *
 *   x ─► [1] promedio móvil N=5 ─► [2] pasa-banda 5–15 Hz ─► [3] derivada 5 puntos
 *        (cero en 50 Hz)             (2 biquads DF2T)            │
 *                                                                ▼
 *   latido ◄─ [6] decisión ◄─ [5] integración 150 ms ◄─ [4] cuadrado
 *             (picos, umbrales, onda T, ubicación de R)
 *
 * v2 — Rechazo de artefactos por plausibilidad fisiológica (Orphanidou et al., 2015,
 * IEEE JBHI 19(3):832–838): un candidato que supera el umbral se descarta como
 * ARTEFACTO, sin tocar SPKI ni NPKI, si
 *   (a) hubo saturación SOSTENIDA del ADC cerca del candidato (racha ≥ QRS_SAT_RACHA_MIN
 *       muestras; requiere qrs_configurar_saturacion),
 *   (b) su joroba es más de QRS_PICO_MAX_REL veces la típica de los latidos aceptados, o
 *   (c) su forma (bp alrededor de R) correlaciona menos de QRS_CORR_MIN con la plantilla.
 * La plantilla se construye promediando los primeros QRS_PLANTILLA_LATIDOS latidos
 * aceptados y después se actualiza lentamente; (b) y (c) solo actúan con plantilla lista.
 *
 * Diferencias con el algoritmo original (decididas):
 *   - Umbral único sobre la integración (sin el umbral paralelo sobre la señal filtrada).
 *   - Sin búsqueda hacia atrás (v2). En su lugar: si pasan 3 s sin latidos
 *     se reaprenden los umbrales, sin reiniciar los filtros.
 *   - Los filtros se "ceban" con la primera muestra para evitar el transitorio
 *     del escalón de continua (~1,65 V) que inflaría los umbrales aprendidos.
 *
 * Salidas intermedias: después de cada qrs_step(), qrs_etapas() devuelve lo que
 * produjo cada etapa para la muestra n (para graficar la cadena completa, p. ej.
 * con Teleplot o volcando un CSV en el entorno native).
 *
 * Índices: el llamador entrega el índice absoluto de muestra `n` (consecutivo).
 * El pico R se devuelve en ese mismo eje, corregido por el retardo nominal de
 * los filtros. Un error constante en ese retardo no afecta los intervalos RR. */
#include <stdint.h>
#include <stdbool.h>

#define QRS_FS_HZ             250
#define QRS_N_MA              5
#define QRS_N_INT             38    /* 0,150 s × 250 Hz = 37,5            */
#define QRS_SEMI_VENTANA_PICO 25    /* ±100 ms para declarar máximo local */
#define QRS_REFRACTARIO       50    /* 200 ms                              */
#define QRS_VENTANA_ONDA_T    90    /* 360 ms                              */
#define QRS_APRENDIZAJE       500   /* 2 s                                 */
/* 3 s sin latidos → reaprender. Se cuenta desde el pico de la integración del último
 * QRS y la decisión llega QRS_SEMI_VENTANA_PICO muestras después del pico siguiente:
 * sin sumar ese retardo, un RR de 2,9 s (≈ 21 lpm) disparaba el reaprendizaje antes
 * de que se alcanzara a decidir el latido. Así, todo RR ≤ 3 s se detecta. */
#define QRS_SIN_LATIDO_MAX    (750 + QRS_SEMI_VENTANA_PICO)
#define QRS_RETARDO_R         12    /* retardo nominal MA (2) + pasa-banda (~10) */
#define QRS_BUF               128   /* potencia de 2                       */

/* v2: rechazo de artefactos. Umbrales ajustados con UNA captura (reposo_01):
 * latidos reales con correlación ≥ 0,96 y pico ≤ 1,3× la referencia; artefactos
 * con correlación ≤ 0,88 o pico ≥ 3,9×. Revisar con más capturas. */
#define QRS_PLANTILLA_N        35    /* 140 ms de pasa-banda alrededor de R      */
#define QRS_PLANTILLA_ANTES    15    /* muestras antes del máximo |bp|           */
#define QRS_PLANTILLA_LATIDOS  8     /* latidos promediados para la plantilla    */
#define QRS_PLANTILLA_ALFA     0.0625f /* 1/16: actualización con cada latido    */
#define QRS_CORR_MIN           0.90f /* Orphanidou usa 0,66 (ver informe)        */
#define QRS_PICO_MAX_REL       3.0f  /* pico > 3 × referencia → artefacto        */
#define QRS_VENTANA_SAT        80    /* 320 ms: saturación que invalida un candidato */
/* v2.2: solo cuenta como saturación una RACHA de al menos QRS_SAT_RACHA_MIN muestras seguidas en
 * el borde del rango. Un QRS grande que recorta en su punta dura 1–4 muestras (captura divisor_01,
 * 54 latidos: máximo 4); el movimiento o un electrodo que salta, 9–71 muestras (reposo_01). Con
 * cualquier muestra, cada latido recortado se descartaba como artefacto (39 de ~57 en divisor_01)
 * y la calidad quedaba en SATURACION permanente. Umbral entre ambos: 8 muestras = 32 ms. */
#define QRS_SAT_RACHA_MIN       8
#define QRS_PLANTILLA_CADUCA   1500  /* 6 s sin latidos aceptados → rehacer plantilla */
#define QRS_CORR_NO_EVALUADA   (-2.0f)

/* Retardos nominales de cada etapa (muestras), para alinear gráficos.
 * Las salidas de qrs_etapas() NO están alineadas: todas corresponden a la
 * muestra de entrada n, y cada etapa arrastra el retardo acumulado de las
 * anteriores. El pasa-banda no es de fase lineal: ~10 muestras a 10 Hz,
 * entre ~8 y ~22 en la banda de 5–15 Hz. */
#define QRS_RETARDO_MA        2     /* (N_MA - 1) / 2                      */
#define QRS_RETARDO_BP        10    /* retardo de grupo a ~10 Hz           */
#define QRS_RETARDO_DERIVADA  2     /* coeficientes antisimétricos en 0..4 */
#define QRS_RETARDO_INT       18    /* (N_INT - 1) / 2 = 18,5              */

/* Qué se decidió en esta muestra sobre el candidato a pico (ver qrs_etapas_t). */
typedef enum {
    QRS_DEC_NINGUNA = 0,    /* no hubo máximo local de la integración       */
    QRS_DEC_APRENDIENDO,    /* se están aprendiendo los umbrales            */
    QRS_DEC_REAPRENDIZAJE,  /* 3 s sin latidos: se reinició el aprendizaje  */
    QRS_DEC_RUIDO,          /* pico bajo el umbral → actualiza NPKI         */
    QRS_DEC_REFRACTARIO,    /* pico a < 200 ms del QRS previo → ignorado    */
    QRS_DEC_ONDA_T,         /* 200–360 ms y pendiente baja → actualiza NPKI */
    QRS_DEC_QRS,            /* latido confirmado → actualiza SPKI           */
    QRS_DEC_ARTEFACTO       /* v2: supera el umbral pero no es plausible    */
} qrs_decision_t;

/* v2: por qué se descartó un candidato como artefacto. */
typedef enum {
    QRS_ART_NINGUNO = 0,
    QRS_ART_SATURACION,     /* el ADC saturó cerca del candidato            */
    QRS_ART_AMPLITUD,       /* joroba demasiado grande                      */
    QRS_ART_FORMA           /* no se parece a la plantilla                  */
} qrs_motivo_artefacto_t;

/* Salida de cada etapa para la última muestra procesada. */
typedef struct {
    uint32_t n;              /* índice de la muestra de entrada               */
    /* [1]–[5] cadena de filtros, todas evaluadas en la muestra n */
    float    x;              /* entrada cruda                                 */
    float    ma;             /* [1] promedio móvil                            */
    float    bp;             /* [2] pasa-banda                                */
    float    derivada;       /* [3] derivada (con signo)                      */
    float    cuadrado;       /* [4] derivada²                                 */
    float    mwi;            /* [5] integración (moving window integration)   */
    /* [6] umbrales vigentes tras procesar la muestra */
    float    spki, npki, thr1;
    /* [6] decisión sobre el candidato. Si decision ≥ QRS_DEC_RUIDO, el
     * candidato es la muestra n_candidato = n − QRS_SEMI_VENTANA_PICO,
     * máximo local de la integración en ±100 ms. */
    uint8_t  decision;       /* qrs_decision_t                                */
    uint32_t n_candidato;
    float    pico;           /* mwi en el candidato                           */
    float    pendiente;      /* máx |derivada| del candidato (0 si no se evaluó) */
    uint32_t n_r;            /* pico R estimado; válido solo si decision == QRS_DEC_QRS */
    /* v2 */
    float    correlacion;    /* con la plantilla; QRS_CORR_NO_EVALUADA si no se calculó */
    uint8_t  motivo;         /* qrs_motivo_artefacto_t si decision == QRS_DEC_ARTEFACTO */
} qrs_etapas_t;

typedef struct {
    /* [1] promedio móvil */
    float    ma_buf[QRS_N_MA];
    uint8_t  ma_idx;
    /* [2] pasa-banda: estados de las 2 secciones biquad (DF2T) */
    float    bq_z[2][2];
    /* [3] derivada: bp[n-1..n-4] */
    float    d_hist[4];
    /* [5] integración */
    float    int_buf[QRS_N_INT];
    uint8_t  int_idx;
    /* historia reciente para la decisión (índice = n & (QRS_BUF-1)) */
    float    bp[QRS_BUF];
    float    dabs[QRS_BUF];
    float    mwi[QRS_BUF];
    /* control */
    bool     cebado;
    uint32_t n_inicio;              /* primera muestra tras el último reinicio  */
    uint32_t n_inicio_aprendizaje;
    bool     aprendiendo;
    float    apr_max, apr_suma;
    uint32_t apr_cuenta;
    /* umbrales */
    float    spki, npki, thr1;
    /* último QRS */
    bool     hay_qrs;
    uint32_t ultimo_qrs;            /* índice del pico de la integración        */
    float    pendiente_ultimo_qrs;
    /* v2: saturación */
    bool     sat_configurada;
    float    sat_min, sat_max;
    bool     hay_saturacion;
    uint32_t ultima_saturacion;     /* última muestra de una racha sostenida    */
    uint16_t racha_sat;             /* muestras seguidas en el borde (v2.2)     */
    /* v2: plantilla */
    float    plantilla[QRS_PLANTILLA_N];
    uint8_t  plantilla_cuenta;      /* latidos acumulados mientras se construye */
    bool     plantilla_lista;
    float    pico_ref;              /* joroba típica de los latidos aceptados   */
    uint32_t n_ultimo_latido;       /* para la caducidad de la plantilla        */
    /* v2.1: control externo del reaprendizaje (lo maneja calidad, vía dsp) */
    bool     reaprendizaje_bloqueado;
    /* estadísticas (para calidad) */
    uint32_t cuenta_ondas_t;
    uint32_t cuenta_reaprendizajes;
    uint32_t cuenta_artefactos;
    /* salidas de la última muestra */
    qrs_etapas_t etapas;
} qrs_estado_t;

/* Deja el detector en estado inicial (filtros sin cebar, aprendiendo). */
void qrs_iniciar(qrs_estado_t *st);

/* Reinicio completo (filtros, umbrales y plantilla). Usar tras desconexión de
 * electrodo. Conserva las estadísticas y la configuración de saturación. */
void qrs_reiniciar(qrs_estado_t *st);

/* v2: valores de x (en las unidades de la entrada) a partir de los cuales la
 * muestra se considera saturada: x <= x_min o x >= x_max. Sin llamarla, la
 * regla de saturación queda desactivada. */
void qrs_configurar_saturacion(qrs_estado_t *st, float x_min, float x_max);

/* v2.2: true si la última muestra procesada pertenece a una racha de saturación sostenida
 * (≥ QRS_SAT_RACHA_MIN muestras seguidas en el borde). Es el criterio que debe usar la calidad
 * para contar "muestras saturadas", para que coincida con el del detector. */
bool qrs_saturacion_sostenida(const qrs_estado_t *st);

/* Procesa una muestra. Devuelve true si se confirmó un latido; en ese caso
 * *n_r recibe el índice absoluto estimado del pico R (n_r puede ser NULL).
 * La decisión llega con ~100 ms de retardo (ventana de búsqueda de picos). */
bool qrs_step(qrs_estado_t *st, float x, uint32_t n, uint32_t *n_r);

/* Salidas de todas las etapas para la última muestra procesada. */
const qrs_etapas_t *qrs_etapas(const qrs_estado_t *st);

/* Nombre corto de una decisión, para depurar ("ruido", "onda_t", ...). */
const char *qrs_decision_nombre(uint8_t decision);

/* v2: nombre corto del motivo de artefacto ("saturacion", "amplitud", "forma"). */
const char *qrs_motivo_nombre(uint8_t motivo);

/* v2: true cuando la plantilla ya está construida (reglas de amplitud y forma activas). */
bool qrs_plantilla_lista(const qrs_estado_t *st);

/* v2.1: mientras está bloqueado, NO se reaprende por 3 s sin latidos ni caduca la
 * plantilla. Se usa mientras la calidad es SATURACION o DESCONECTADO: la señal de
 * ese intervalo no representa el ECG y aprender de ella deja umbrales inservibles
 * (reposo_01: SPKI 2347 → 465 tras reaprender durante el movimiento).
 * Se conserva a través de qrs_reiniciar(). */
void qrs_bloquear_reaprendizaje(qrs_estado_t *st, bool bloquear);

/* v2.1: reaprende los umbrales desde la muestra siguiente a n, SIN reiniciar los
 * filtros ni descartar la plantilla (reinicia el plazo de caducidad de esta).
 * Se usa al recuperarse la calidad: tras un movimiento el electrodo pudo
 * desplazarse y cambiar la amplitud. n = índice de la última muestra procesada. */
void qrs_reaprender(qrs_estado_t *st, uint32_t n);

/* true mientras se aprenden los umbrales (2 s tras inicio o reaprendizaje). */
bool qrs_aprendiendo(const qrs_estado_t *st);

/* NPKI/SPKI: estimación de la relación ruido/señal del propio algoritmo.
 * > 0,5 se considera exceso de ruido (ECG-5). */
float qrs_relacion_ruido(const qrs_estado_t *st);

/* Compatibilidad: pasa-banda e integración de una muestra reciente
 * (válido para las últimas QRS_BUF muestras). */
float qrs_ultima_bp(const qrs_estado_t *st, uint32_t n);
float qrs_ultima_mwi(const qrs_estado_t *st, uint32_t n);
