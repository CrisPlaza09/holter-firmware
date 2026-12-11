/* qrs.cpp — Detector QRS Pan-Tompkins modificado, v2. Ver qrs.h.
 * Una función estática por etapa; qrs_step() solo las encadena.
 * v2 agrega el rechazo de artefactos (saturación, amplitud, forma) en la etapa [6]. */
#include "qrs.h"
#include <string.h>
#include <math.h>

/* Butterworth pasa-banda orden 2 por borde, 5–15 Hz, fs = 250 Hz.
 * scipy.signal.butter(2, [5, 15], btype='band', fs=250, output='sos')
 * Cada fila: b0 b1 b2 a1 a2 (a0 = 1). Atenuación en 50 Hz ≈ −29,8 dB. */
static const float SOS[2][5] = {
    {0.013359200028f, 0.026718400056f, 0.013359200028f, -1.681353856955f, 0.779892143960f},
    {1.0f,           -2.0f,            1.0f,            -1.879593595876f, 0.898709887792f},
};

#define M (QRS_BUF - 1)   /* máscara del buffer circular: k & M == k % QRS_BUF */

/* =========================================================================
 * Utilidades
 * ========================================================================= */

/* Una sección biquad en forma directa II transpuesta. z[] es su estado. */
static float biquad(float z[2], const float c[5], float x)
{
    float y = c[0] * x + z[0];
    z[0] = c[1] * x - c[3] * y + z[1];
    z[1] = c[2] * x - c[4] * y;
    return y;
}

static void actualizar_umbral(qrs_estado_t *st)
{
    st->thr1 = st->npki + 0.25f * (st->spki - st->npki);
}

static void empezar_aprendizaje(qrs_estado_t *st, uint32_t n)
{
    st->aprendiendo = true;
    st->n_inicio_aprendizaje = n;
    st->apr_max = 0.0f;
    st->apr_suma = 0.0f;
    st->apr_cuenta = 0;
    st->hay_qrs = false;
}

/* Lleva los filtros a su régimen permanente para una entrada constante x0,
 * para que el escalón de continua no produzca un transitorio. */
static void cebar(qrs_estado_t *st, float x0, uint32_t n)
{
    for (int i = 0; i < QRS_N_MA; i++) st->ma_buf[i] = x0;
    memset(st->bq_z, 0, sizeof(st->bq_z));
    float y = 0.0f;
    for (int i = 0; i < 2000; i++) {                 /* régimen del pasa-banda */
        y = biquad(st->bq_z[0], SOS[0], x0);
        y = biquad(st->bq_z[1], SOS[1], y);
    }
    for (int i = 0; i < 4; i++) st->d_hist[i] = y;
    memset(st->int_buf, 0, sizeof(st->int_buf));
    memset(st->bp, 0, sizeof(st->bp));
    memset(st->dabs, 0, sizeof(st->dabs));
    memset(st->mwi, 0, sizeof(st->mwi));
    st->cebado = true;
    st->n_inicio = n;
    empezar_aprendizaje(st, n);
}

/* =========================================================================
 * Etapas de filtrado [1]–[5]
 * ========================================================================= */

/* [1] Promedio móvil N = 5: cero exacto en 50 Hz a fs = 250 Hz.
 * Suma directa (sin acumulador que arrastre error de redondeo en 24 h). */
static float etapa_promedio_movil(qrs_estado_t *st, float x)
{
    st->ma_buf[st->ma_idx] = x;
    st->ma_idx = (uint8_t)((st->ma_idx + 1) % QRS_N_MA);
    float s = 0.0f;
    for (int i = 0; i < QRS_N_MA; i++) s += st->ma_buf[i];
    return s / QRS_N_MA;
}

/* [2] Pasa-banda 5–15 Hz: elimina la deriva de línea base (< 5 Hz) y
 * atenúa la onda T y el ruido muscular. Dos biquads en cascada. */
static float etapa_pasabanda(qrs_estado_t *st, float x_ma, uint32_t n)
{
    float y = biquad(st->bq_z[0], SOS[0], x_ma);
    y = biquad(st->bq_z[1], SOS[1], y);
    st->bp[n & M] = y;                   /* historia para ubicar el pico R */
    return y;
}

/* [3] Derivada de 5 puntos: (2y[n] + y[n-1] - y[n-3] - 2y[n-4]) / 8.
 * Resalta las pendientes fuertes del QRS frente a P y T. */
static float etapa_derivada(qrs_estado_t *st, float y, uint32_t n)
{
    float d = (2.0f * y + st->d_hist[0] - st->d_hist[2] - 2.0f * st->d_hist[3]) * 0.125f;
    st->d_hist[3] = st->d_hist[2];
    st->d_hist[2] = st->d_hist[1];
    st->d_hist[1] = st->d_hist[0];
    st->d_hist[0] = y;
    st->dabs[n & M] = fabsf(d);          /* historia para la regla de onda T */
    return d;
}

/* [4] Cuadrado: todo positivo y amplifica las pendientes grandes. */
static float etapa_cuadrado(float d)
{
    return d * d;
}

/* [5] Integración con ventana móvil de 150 ms: una joroba por QRS. */
static float etapa_integracion(qrs_estado_t *st, float d2, uint32_t n)
{
    st->int_buf[st->int_idx] = d2;
    st->int_idx = (uint8_t)((st->int_idx + 1) % QRS_N_INT);
    float acc = 0.0f;
    for (int i = 0; i < QRS_N_INT; i++) acc += st->int_buf[i];
    float mwi = acc / QRS_N_INT;
    st->mwi[n & M] = mwi;                /* historia para buscar máximos */
    return mwi;
}

/* =========================================================================
 * Etapa [6]: decisión
 * ========================================================================= */

/* ¿mwi[k] es máximo local en ±QRS_SEMI_VENTANA_PICO? Estricto a la izquierda y
 * no estricto a la derecha: en una meseta se elige una sola muestra. */
static bool es_maximo_local(const qrs_estado_t *st, uint32_t k)
{
    float v = st->mwi[k & M];
    if (v <= 0.0f) return false;
    for (uint32_t j = 1; j <= QRS_SEMI_VENTANA_PICO; j++) {
        if (st->mwi[(k - j) & M] >= v) return false;
        if (st->mwi[(k + j) & M] >  v) return false;
    }
    return true;
}

/* v2: ¿hubo una muestra saturada en las últimas QRS_VENTANA_SAT muestras antes
 * de k (o después)? Diferencia con signo: funciona aunque k < QRS_VENTANA_SAT. */
static bool saturacion_cerca(const qrs_estado_t *st, uint32_t k)
{
    return st->hay_saturacion &&
           (int32_t)(st->ultima_saturacion - k) >= -(int32_t)QRS_VENTANA_SAT;
}

/* [6a] Aprendizaje: acumula máximo y media de la integración durante 2 s y
 * fija SPKI, NPKI y THR1. Devuelve true mientras sigue aprendiendo. */
static bool decision_aprender(qrs_estado_t *st, float mwi, uint32_t n)
{
    /* v2: lo que pasa cerca de una saturación no representa la señal: no se aprende de ello */
    if (n - st->n_inicio >= QRS_N_INT && !saturacion_cerca(st, n)) {   /* integrador ya lleno */
        if (mwi > st->apr_max) st->apr_max = mwi;
        st->apr_suma += mwi;
        st->apr_cuenta++;
    }
    if (n - st->n_inicio_aprendizaje >= QRS_APRENDIZAJE && st->apr_cuenta > 0) {
        st->spki = 0.25f * st->apr_max;
        st->npki = 0.5f * (st->apr_suma / (float)st->apr_cuenta);
        actualizar_umbral(st);
        st->aprendiendo = false;
        st->hay_qrs = false;
        st->ultimo_qrs = n;                          /* referencia para el temporizador de 3 s */
    }
    return st->aprendiendo;
}

/* Pendiente del candidato: máx |derivada| en la ventana de la integración. */
static float pendiente_candidato(const qrs_estado_t *st, uint32_t k)
{
    float pend = 0.0f;
    for (uint32_t j = 0; j < QRS_N_INT; j++) {
        float v = st->dabs[(k - j) & M];
        if (v > pend) pend = v;
    }
    return pend;
}

/* Pico R en el eje del pasa-banda: máximo de |bp| en la ventana de la integración
 * que termina en k. Para el eje del crudo hay que restar QRS_RETARDO_R. */
static uint32_t ubicar_r_bp(const qrs_estado_t *st, uint32_t k)
{
    uint32_t mejor = k;
    float vmax = -1.0f;
    for (uint32_t j = 0; j <= QRS_N_INT + 2; j++) {
        float v = fabsf(st->bp[(k - j) & M]);
        if (v > vmax) { vmax = v; mejor = k - j; }
    }
    return mejor;
}

/* =========================================================================
 * v2: plantilla del latido
 * ========================================================================= */

/* Copia en seg[] el pasa-banda alrededor de R: [r_bp − ANTES, r_bp − ANTES + N).
 * Lo más reciente que lee es r_bp + 19 ≤ k ≤ n − 25: ya está en la historia. */
static void segmento(const qrs_estado_t *st, uint32_t r_bp, float seg[QRS_PLANTILLA_N])
{
    uint32_t ini = r_bp - QRS_PLANTILLA_ANTES;
    for (int i = 0; i < QRS_PLANTILLA_N; i++) seg[i] = st->bp[(ini + (uint32_t)i) & M];
}

/* Coeficiente de correlación de Pearson entre seg y la plantilla, en [−1, 1].
 * Es invariante a la escala: compara forma, no tamaño. */
static float correlacion(const qrs_estado_t *st, const float seg[QRS_PLANTILLA_N])
{
    float ma = 0.0f, mb = 0.0f;
    for (int i = 0; i < QRS_PLANTILLA_N; i++) { ma += seg[i]; mb += st->plantilla[i]; }
    ma /= QRS_PLANTILLA_N;
    mb /= QRS_PLANTILLA_N;
    float sab = 0.0f, saa = 0.0f, sbb = 0.0f;
    for (int i = 0; i < QRS_PLANTILLA_N; i++) {
        float a = seg[i] - ma, b = st->plantilla[i] - mb;
        sab += a * b;
        saa += a * a;
        sbb += b * b;
    }
    if (saa <= 0.0f || sbb <= 0.0f) return 0.0f;
    return sab / sqrtf(saa * sbb);
}

/* Incorpora un latido aceptado: los primeros QRS_PLANTILLA_LATIDOS se promedian;
 * después, promedio exponencial con peso QRS_PLANTILLA_ALFA (sigue cambios lentos
 * de forma, p. ej. de postura). Lo mismo para la altura de referencia. */
static void actualizar_plantilla(qrs_estado_t *st, const float seg[QRS_PLANTILLA_N], float pico)
{
    if (!st->plantilla_lista) {
        for (int i = 0; i < QRS_PLANTILLA_N; i++) st->plantilla[i] += seg[i];
        st->pico_ref += pico;
        if (++st->plantilla_cuenta >= QRS_PLANTILLA_LATIDOS) {
            for (int i = 0; i < QRS_PLANTILLA_N; i++) st->plantilla[i] /= QRS_PLANTILLA_LATIDOS;
            st->pico_ref /= QRS_PLANTILLA_LATIDOS;
            st->plantilla_lista = true;
        }
        return;
    }
    const float a = QRS_PLANTILLA_ALFA;
    for (int i = 0; i < QRS_PLANTILLA_N; i++) st->plantilla[i] += a * (seg[i] - st->plantilla[i]);
    st->pico_ref += a * (pico - st->pico_ref);
}

static void descartar_plantilla(qrs_estado_t *st)
{
    memset(st->plantilla, 0, sizeof(st->plantilla));
    st->plantilla_cuenta = 0;
    st->plantilla_lista = false;
    st->pico_ref = 0.0f;
}

/* [6b] Clasifica el candidato k (máximo local de la integración) y actualiza
 * los umbrales. Escribe el detalle en e. */
static qrs_decision_t decision_clasificar(qrs_estado_t *st, uint32_t k, qrs_etapas_t *e)
{
    float pico = st->mwi[k & M];
    e->n_candidato = k;
    e->pico = pico;

    if (pico <= st->thr1) {                          /* pico de ruido */
        st->npki = 0.125f * pico + 0.875f * st->npki;
        actualizar_umbral(st);
        return QRS_DEC_RUIDO;
    }

    /* Refractario: dentro de 200 ms del QRS anterior se ignora */
    if (st->hay_qrs && k - st->ultimo_qrs < QRS_REFRACTARIO) return QRS_DEC_REFRACTARIO;

    /* v2: saturación del ADC cerca del candidato → artefacto. Un artefacto no
     * actualiza SPKI ni NPKI (no infla el umbral) ni cuenta como "último QRS"
     * (no bloquea al latido real siguiente). */
    if (saturacion_cerca(st, k)) {
        e->motivo = QRS_ART_SATURACION;
        st->cuenta_artefactos++;
        return QRS_DEC_ARTEFACTO;
    }

    float pend = pendiente_candidato(st, k);
    e->pendiente = pend;

    /* Onda T: 200–360 ms tras el QRS previo y pendiente < ½ de la de ese QRS */
    if (st->hay_qrs && k - st->ultimo_qrs < QRS_VENTANA_ONDA_T &&
        pend < 0.5f * st->pendiente_ultimo_qrs) {
        st->cuenta_ondas_t++;
        st->npki = 0.125f * pico + 0.875f * st->npki;
        actualizar_umbral(st);
        return QRS_DEC_ONDA_T;
    }

    /* v2: amplitud y forma, solo con plantilla lista */
    uint32_t r_bp = ubicar_r_bp(st, k);
    float seg[QRS_PLANTILLA_N];
    segmento(st, r_bp, seg);
    if (st->plantilla_lista) {
        e->correlacion = correlacion(st, seg);
        uint8_t motivo = QRS_ART_NINGUNO;
        if (pico > QRS_PICO_MAX_REL * st->pico_ref)   motivo = QRS_ART_AMPLITUD;
        else if (e->correlacion < QRS_CORR_MIN)       motivo = QRS_ART_FORMA;
        if (motivo != QRS_ART_NINGUNO) {
            e->motivo = motivo;
            st->cuenta_artefactos++;
            return QRS_DEC_ARTEFACTO;
        }
    }

    /* QRS confirmado */
    st->spki = 0.125f * pico + 0.875f * st->spki;
    actualizar_umbral(st);
    st->hay_qrs = true;
    st->ultimo_qrs = k;
    st->pendiente_ultimo_qrs = pend;
    st->n_ultimo_latido = k;
    actualizar_plantilla(st, seg, pico);
    e->n_r = r_bp - QRS_RETARDO_R;
    return QRS_DEC_QRS;
}

/* [6] Decisión completa para la muestra n. */
static qrs_decision_t etapa_decision(qrs_estado_t *st, float mwi, uint32_t n, qrs_etapas_t *e)
{
    if (st->aprendiendo) {
        return decision_aprender(st, mwi, n) ? QRS_DEC_APRENDIENDO : QRS_DEC_NINGUNA;
    }

    /* v2: si la plantilla no acepta nada por mucho tiempo, puede que la forma del
     * latido haya cambiado (o que naciera mala): se rehace desde cero. */
    if (!st->reaprendizaje_bloqueado &&
        st->plantilla_lista && n - st->n_ultimo_latido > QRS_PLANTILLA_CADUCA) {
        descartar_plantilla(st);
    }

    /* Sin latidos por mucho tiempo → reaprender (sustituto simple de la búsqueda hacia atrás).
     * v2.1: no mientras la calidad lo bloquee (señal saturada o electrodo suelto). */
    if (!st->reaprendizaje_bloqueado && n - st->ultimo_qrs > QRS_SIN_LATIDO_MAX) {
        st->cuenta_reaprendizajes++;
        empezar_aprendizaje(st, n);
        st->n_inicio = n - QRS_N_INT;                /* el integrador ya está lleno */
        return QRS_DEC_REAPRENDIZAJE;
    }

    /* ¿La muestra de hace 100 ms es un máximo local de la integración? */
    if (n - st->n_inicio < 2 * QRS_SEMI_VENTANA_PICO + QRS_N_INT) return QRS_DEC_NINGUNA;
    uint32_t k = n - QRS_SEMI_VENTANA_PICO;
    if (!es_maximo_local(st, k)) return QRS_DEC_NINGUNA;

    return decision_clasificar(st, k, e);
}

/* =========================================================================
 * API pública
 * ========================================================================= */

void qrs_iniciar(qrs_estado_t *st)
{
    memset(st, 0, sizeof(*st));      /* incluye plantilla vacía y saturación desactivada */
    st->cebado = false;
    st->aprendiendo = true;
}

void qrs_reiniciar(qrs_estado_t *st)
{
    uint32_t t = st->cuenta_ondas_t, r = st->cuenta_reaprendizajes, a = st->cuenta_artefactos;
    bool sc = st->sat_configurada, bloq = st->reaprendizaje_bloqueado;
    float smin = st->sat_min, smax = st->sat_max;
    qrs_iniciar(st);                 /* electrodo recolocado: la forma puede cambiar */
    st->reaprendizaje_bloqueado = bloq;
    st->cuenta_ondas_t = t;
    st->cuenta_reaprendizajes = r;
    st->cuenta_artefactos = a;
    st->sat_configurada = sc;
    st->sat_min = smin;
    st->sat_max = smax;
}

bool qrs_saturacion_sostenida(const qrs_estado_t *st)
{
    return st->sat_configurada && st->racha_sat >= QRS_SAT_RACHA_MIN;
}

void qrs_configurar_saturacion(qrs_estado_t *st, float x_min, float x_max)
{
    st->sat_configurada = true;
    st->sat_min = x_min;
    st->sat_max = x_max;
}

bool qrs_step(qrs_estado_t *st, float x, uint32_t n, uint32_t *n_r)
{
    if (!st->cebado) cebar(st, x, n);

    qrs_etapas_t *e = &st->etapas;
    memset(e, 0, sizeof(*e));
    e->n = n;
    e->x = x;
    e->correlacion = QRS_CORR_NO_EVALUADA;

    /* v2.2: registrar saturación del ADC solo si es sostenida (ver QRS_SAT_RACHA_MIN) */
    if (st->sat_configurada && (x <= st->sat_min || x >= st->sat_max)) {
        if (st->racha_sat < 0xFFFF) st->racha_sat++;
    } else {
        st->racha_sat = 0;
    }
    if (st->racha_sat >= QRS_SAT_RACHA_MIN) {
        st->hay_saturacion = true;
        st->ultima_saturacion = n;
    }

    /* [1]–[5] cadena de filtros */
    e->ma       = etapa_promedio_movil(st, x);
    e->bp       = etapa_pasabanda(st, e->ma, n);
    e->derivada = etapa_derivada(st, e->bp, n);
    e->cuadrado = etapa_cuadrado(e->derivada);
    e->mwi      = etapa_integracion(st, e->cuadrado, n);

    /* [6] decisión */
    e->decision = (uint8_t)etapa_decision(st, e->mwi, n, e);
    e->spki = st->spki;
    e->npki = st->npki;
    e->thr1 = st->thr1;

    if (e->decision != QRS_DEC_QRS) return false;
    if (n_r) *n_r = e->n_r;
    return true;
}

const qrs_etapas_t *qrs_etapas(const qrs_estado_t *st) { return &st->etapas; }

const char *qrs_decision_nombre(uint8_t decision)
{
    switch (decision) {
    case QRS_DEC_NINGUNA:       return "ninguna";
    case QRS_DEC_APRENDIENDO:   return "aprendiendo";
    case QRS_DEC_REAPRENDIZAJE: return "reaprendizaje";
    case QRS_DEC_RUIDO:         return "ruido";
    case QRS_DEC_REFRACTARIO:   return "refractario";
    case QRS_DEC_ONDA_T:        return "onda_t";
    case QRS_DEC_QRS:           return "qrs";
    case QRS_DEC_ARTEFACTO:     return "artefacto";
    default:                    return "?";
    }
}

const char *qrs_motivo_nombre(uint8_t motivo)
{
    switch (motivo) {
    case QRS_ART_NINGUNO:    return "";
    case QRS_ART_SATURACION: return "saturacion";
    case QRS_ART_AMPLITUD:   return "amplitud";
    case QRS_ART_FORMA:      return "forma";
    default:                 return "?";
    }
}

void qrs_bloquear_reaprendizaje(qrs_estado_t *st, bool bloquear)
{
    st->reaprendizaje_bloqueado = bloquear;
}

void qrs_reaprender(qrs_estado_t *st, uint32_t n)
{
    if (!st->cebado) return;                         /* aún no hay filtros: ya está aprendiendo */
    empezar_aprendizaje(st, n);
    st->n_inicio = n - QRS_N_INT;                    /* el integrador ya está lleno */
    st->n_ultimo_latido = n;                         /* la plantilla caduca desde ahora */
}

bool qrs_plantilla_lista(const qrs_estado_t *st) { return st->plantilla_lista; }

bool qrs_aprendiendo(const qrs_estado_t *st) { return st->aprendiendo; }

float qrs_relacion_ruido(const qrs_estado_t *st)
{
    if (st->aprendiendo || st->spki <= 0.0f) return 0.0f;
    return st->npki / st->spki;
}

float qrs_ultima_bp(const qrs_estado_t *st, uint32_t n)  { return st->bp[n & M]; }
float qrs_ultima_mwi(const qrs_estado_t *st, uint32_t n) { return st->mwi[n & M]; }
