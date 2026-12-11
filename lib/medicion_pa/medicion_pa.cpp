/* medicion_pa.cpp — ver medicion_pa.h. */
#include "medicion_pa.h"
#include <math.h>
#include <string.h>
#include <stdio.h>

#define HX_MAX   0x7FFFFF
#define HX_MIN   (-0x800000)

/* Calibración del sensor (cuentas/mmHg). -D HX_K_CUENTAS=… con la que salga de las mediciones
 * contra el manómetro (V6); por defecto, la del 21-10-2026, con HX_CAL_VERSION 1.
 * 13-11-2026 (V8): se mantiene. La ganancia no se puede verificar contra el Braun (no muestra la PAM y
 * un error de ganancia no se distingue de un error de R_s/R_d con solo PAS y PAD). Las taras se movieron
 * ~23 000 cuentas entre el 21-10 y el 13-11 (≈ 0,8 mmHg con esta k): es offset, lo absorbe la tara al
 * encender. Si se repite contra una columna de agua (docs/CONTINUAR_V7_2.md §3.1), compilar con
 * -D HX_K_CUENTAS=<nueva> -D HX_CAL_VERSION=2: la versión viaja en cada bloque y en cada resultado. */
#ifndef HX_K_CUENTAS
#define HX_K_CUENTAS -29590.0f
#endif
#ifndef HX_CAL_VERSION
#define HX_CAL_VERSION 1
#endif

medicion_pa_config_t medicion_pa_config_defecto(void)
{
    medicion_pa_config_t c;
    c.k_cuentas = HX_K_CUENTAS;
    c.salto_max_mmhg = 15.0f;
    c.n_tara = 20;
    c.n_descartar_inicio = 2;
    c.cal_version = HX_CAL_VERSION;
    c.fsm = fsm_presion_config_defecto();
    return c;
}

medicion_pa_config_t medicion_pa_config_auto(void)
{
    medicion_pa_config_t c = medicion_pa_config_defecto();
    c.fsm = fsm_presion_config_auto();
    return c;
}

void medicion_pa_iniciar(medicion_pa_t *m, const medicion_pa_config_t *c, float *buf_p, float *buf_o,
                         uint16_t buf_max, uint32_t seq_pre_inicial, uint16_t sesion)
{
    memset(m, 0, sizeof(*m));
    m->c = *c;
    fsm_presion_iniciar(&m->fsm, &c->fsm);
    m->buf_p = buf_p; m->buf_o = buf_o; m->buf_max = buf_max;
    m->n_descartar = c->n_descartar_inicio;
    m->n_tara = c->n_tara;
    m->p_ant = NAN;
    m->seq_pre = seq_pre_inicial;
    m->sesion = sesion;
}

bool medicion_pa_midiendo(const medicion_pa_t *m) { return fsm_presion_midiendo(&m->fsm); }

bool medicion_pa_tara(medicion_pa_t *m)
{
    if (fsm_presion_midiendo(&m->fsm)) return false;
    m->suma_tara = 0;
    m->n_tara = m->c.n_tara;
    m->tarado = false;
    return true;
}

/* ------------------------------------------------------------ bloques FLUJO_PRESION */

static const bloque_t *cerrar_bloque(medicion_pa_t *m)
{
    if (!m->pres_abierto) return NULL;
    cabecera_bloque_t *h = bloque_cabecera(&m->pres);
    if (h->n_items > 1 && m->pres_t_ultima > m->pres_t_primera)
        h->fs_hz = (uint16_t)((h->n_items - 1) * 10000.0f / (float)(m->pres_t_ultima - m->pres_t_primera) + 0.5f);
    bloque_cerrar(&m->pres);
    m->pres_abierto = false;
    return &m->pres;
}

static const bloque_t *agregar_al_bloque(medicion_pa_t *m, float p, bool saturado, uint32_t t, uint64_t t_unix)
{
    if (!m->pres_abierto) {
        bloque_iniciar(&m->pres, FLUJO_PRESION, PRES_FS_X10, m->seq_pre++, t_unix, 4, FE_HX711, m->sesion);
        bloque_cabecera(&m->pres)->cal_version = m->c.cal_version;
        m->pres_abierto = true;
        m->pres_t_primera = t;
    }
    bloque_agregar_i32(&m->pres, (int32_t)lroundf(p * 1000.0f));
    if (saturado) bloque_marcar_calidad(&m->pres, CAL_SATURACION);
    m->pres_t_ultima = t;
    return bloque_lleno(&m->pres) ? cerrar_bloque(m) : NULL;
}

/* ------------------------------------------------------------ muestras */

/* Lo común a los dos inicios (umbral en manual, comando en automático) */
static void al_iniciar(medicion_pa_t *m, uint32_t t)
{
    m->n_medicion++;
    m->n_buf = 0; m->t_ant_ms = 0; m->t0_ms = t; m->descartadas = 0;
    memset(m->hist_dt, 0, sizeof(m->hist_dt));
    m->seq_pre_ini = m->seq_pre;
}

static void resultado_aborto(medicion_pa_t *m, float fc, medicion_pa_salida_t *s)
{
    fsm_presion_resultado_aborto(m->fsm.motivo, fc, &s->resultado);
    s->resultado.seq_bloque_ini = m->seq_pre_ini;
    s->resultado.cal_version = m->c.cal_version;
    s->hay_resultado = true;
}

static void guardar(medicion_pa_t *m, float p, bool saturado, uint32_t t, uint64_t t_unix, float fc,
                    medicion_pa_salida_t *s)
{
    const bloque_t *b = agregar_al_bloque(m, p, saturado, t, t_unix);
    if (b) s->bloque = b;
    if (m->n_buf >= m->buf_max) {                       /* no ocurre con 4000 y 180 s máx. */
        if (fsm_presion_abortar(&m->fsm, FP_MOTIVO_BUFFER_LLENO) == FP_EV_ABORTO) {
            s->evento = FP_EV_ABORTO;
            const bloque_t *c = cerrar_bloque(m);
            if (c) s->bloque = c;
            resultado_aborto(m, fc, s);
        }
        return;
    }
    const uint32_t t_rel = t - m->t0_ms;
    m->buf_p[m->n_buf++] = roundf(p * 1000.0f) / 1000.0f;   /* = lo que va al bloque */
    if (m->n_buf > 1) { const uint32_t dt = t_rel - m->t_ant_ms; m->hist_dt[dt > 255 ? 255 : dt]++; }
    m->t_ant_ms = t_rel;
}

void medicion_pa_muestra(medicion_pa_t *m, int32_t crudo, uint32_t t, uint64_t t_unix, float fc,
                         medicion_pa_salida_t *s)
{
    memset(s, 0, sizeof(*s));
    const bool tras_hueco = m->tarado && m->t_ultima_lectura_ms && t - m->t_ultima_lectura_ms > 300u;
    m->t_ultima_lectura_ms = t;
    if (tras_hueco) {                       /* HX711 reiniciado: lectura del canal A, se descarta */
        m->reinicios_hx++;
        m->descartadas++;
        s->descartada = true;
        s->fase = m->analizando ? (uint8_t)FASE_PRES_ANALIZANDO : fsm_presion_fase(&m->fsm);
        return;
    }
    s->fase = m->analizando ? (uint8_t)FASE_PRES_ANALIZANDO : fsm_presion_fase(&m->fsm);
    if (m->n_descartar) { m->n_descartar--; return; }
    if (m->n_tara) {
        m->suma_tara += crudo;
        if (--m->n_tara == 0) {
            m->offset = m->suma_tara / m->c.n_tara;
            m->tarado = true;
            m->p_ant = NAN;
            s->tara_lista = true;
        }
        return;
    }
    if (!m->tarado) return;

    const bool saturado = crudo >= HX_MAX || crudo <= HX_MIN;
    const float p = (float)((crudo - m->offset) / m->c.k_cuentas);
    if (!saturado && !isnan(m->p_ant) && fabsf(p - m->p_ant) > m->c.salto_max_mmhg && m->seguidas < 3) {
        m->seguidas++;
        m->descartadas++;
        s->descartada = true;
        return;
    }
    m->seguidas = 0;
    m->p_ant = p;
    m->p_actual = p;
    s->muestra_valida = true;
    const float px10 = p * 10.0f;
    s->presion_x10 = (uint16_t)(px10 < 0.0f ? 0.0f : (px10 > 65535.0f ? 65535.0f : px10 + 0.5f));

    /* Con el buffer en análisis no se arranca otra medición (requiere bajar de p_rearme y volver
     * a inflar en < 10 ms: no ocurre, pero se protege igual) */
    if (m->analizando && m->fsm.estado == FP_REPOSO && p > m->fsm.c.p_inicio) return;

    const bool antes = fsm_presion_midiendo(&m->fsm);
    const fp_evento_t ev = fsm_presion_paso(&m->fsm, p, saturado, t);
    s->evento = ev;
    if (ev == FP_EV_INICIO) al_iniciar(m, t);
    if (fsm_presion_midiendo(&m->fsm) || (antes && ev == FP_EV_FIN)) guardar(m, p, saturado, t, t_unix, fc, s);
    if (ev == FP_EV_FIN) {
        const bloque_t *b = cerrar_bloque(m);
        if (b) s->bloque = b;
        m->analizando = true;
        s->analizar = true;
    } else if (ev == FP_EV_ABORTO) {
        const bloque_t *b = cerrar_bloque(m);
        if (b) s->bloque = b;
        resultado_aborto(m, fc, s);
    }
    s->fase = m->analizando ? (uint8_t)FASE_PRES_ANALIZANDO : fsm_presion_fase(&m->fsm);
}

mpa_inicio_t medicion_pa_comenzar(medicion_pa_t *m, uint32_t t, medicion_pa_salida_t *s)
{
    memset(s, 0, sizeof(*s));
    if (!m->c.fsm.inicio_por_comando) return MPA_INICIO_MODO_MANUAL;
    if (!m->tarado || m->n_tara || isnan(m->p_ant)) return MPA_INICIO_SIN_TARA;
    if (m->analizando || m->fsm.estado != FP_REPOSO) return MPA_INICIO_OCUPADO;
    if (fsm_presion_comenzar(&m->fsm, m->p_actual, t) != FP_EV_INICIO) return MPA_INICIO_BRAZALETE_CON_AIRE;
    al_iniciar(m, t);
    s->evento = FP_EV_INICIO;
    s->fase = fsm_presion_fase(&m->fsm);
    const float px10 = m->p_actual * 10.0f;
    s->presion_x10 = (uint16_t)(px10 < 0.0f ? 0.0f : px10 + 0.5f);
    return MPA_INICIO_OK;
}

const char *medicion_pa_inicio_nombre(mpa_inicio_t r)
{
    switch (r) {
    case MPA_INICIO_OK:                 return "ok";
    case MPA_INICIO_MODO_MANUAL:        return "modo manual";
    case MPA_INICIO_SIN_TARA:           return "sin tara o sin lecturas del sensor";
    case MPA_INICIO_OCUPADO:            return "hay una medicion en curso o el brazalete aun no se descarga";
    case MPA_INICIO_BRAZALETE_CON_AIRE: return "el brazalete tiene aire (presion sobre 20 mmHg)";
    }
    return "?";
}

bool medicion_pa_abortar(medicion_pa_t *m, float fc, medicion_pa_salida_t *s)
{
    return medicion_pa_abortar_por(m, FP_MOTIVO_EXTERNO, fc, s);
}

void medicion_pa_describir_aborto(const medicion_pa_t *m, uint32_t t, char *buf, unsigned n)
{
    const fsm_presion_t *f = &m->fsm;
    snprintf(buf, n, "motivo=%s (%s) | estaba=%s | p=%.1f mmHg (max %.1f, objetivo %.0f, sobrepresion %.0f) | "
             "a los %.1f s del inicio | lecturas: %u guardadas, %lu descartadas, %lu huecos > 300 ms | "
             "ultima lectura hace %lu ms",
             fsm_presion_motivo_nombre(f->motivo), fsm_presion_motivo_texto(f->motivo),
             fsm_presion_estado_nombre(f->estado_al_abortar), f->p_al_abortar, f->p_max, f->c.p_objetivo, f->c.p_sobre,
             (t - f->t_inicio_ms) / 1000.0f, m->n_buf, (unsigned long)m->descartadas, (unsigned long)m->reinicios_hx,
             (unsigned long)(t - m->t_ultima_lectura_ms));
}

bool medicion_pa_abortar_por(medicion_pa_t *m, fp_motivo_t motivo, float fc, medicion_pa_salida_t *s)
{
    memset(s, 0, sizeof(*s));
    if (fsm_presion_abortar(&m->fsm, motivo) != FP_EV_ABORTO) return false;
    s->evento = FP_EV_ABORTO;
    s->bloque = cerrar_bloque(m);
    resultado_aborto(m, fc, s);
    s->fase = FASE_PRES_NINGUNA;
    return true;
}

/* ------------------------------------------------------------ análisis */

/* k-ésimo valor (desde 0) del histograma de intervalos */
static float kesimo(const uint32_t *h, uint32_t q)
{
    uint32_t acc = 0;
    for (int i = 0; i < 256; i++) { acc += h[i]; if (acc > q) return (float)i; }
    return 255.0f;
}

/* Intervalo medio entre muestras (ms), robusto. En el firmware la lectura se detecta en los
 * ticks de 4 ms del lazo, así que los intervalos llegan cuantizados (84 u 88 ms para ~87 ms
 * reales) y su mediana (el estimador de holter v4, que muestreaba con 1 ms de resolución) se
 * sesga hasta un 1,4 %. El promedio de los intervalos a ±25 % de la mediana no tiene ese sesgo
 * (los errores de cuantización se cancelan) y sigue ignorando los huecos de las lecturas
 * descartadas (≥ 2 intervalos). */
static float intervalo_ms(const uint32_t *h)
{
    uint32_t total = 0;
    for (int i = 0; i < 256; i++) total += h[i];
    if (total == 0) return NAN;
    const float med = (total % 2) ? kesimo(h, total / 2) : 0.5f * (kesimo(h, total / 2 - 1) + kesimo(h, total / 2));
    double suma = 0;
    uint32_t n = 0;
    for (int i = 0; i < 256; i++) {
        if (i < 0.75f * med || i > 1.25f * med) continue;
        suma += (double)i * h[i];
        n += h[i];
    }
    return n ? (float)(suma / n) : med;
}

void medicion_pa_analizar(medicion_pa_t *m, osc_trabajo_t *w, float fc, resultado_presion_t *out,
                          osc_resultado_t *r_out, float *fs_out, uint32_t *i0_out, uint32_t *i1_out)
{
    osc_resultado_t r;
    memset(&r, 0, sizeof(r));
    float fs = NAN;
    uint32_t i0 = 0, i1 = 0;
    if (m->n_buf < 50) {
        r.codigo = OSC_ERR_PARAMETROS;
    } else {
        fs = 1000.0f / intervalo_ms(m->hist_dt);
        osc_buscar_desinflado(m->buf_p, m->n_buf, fs, 1.0f, m->fsm.c.p_fin, &i0, &i1);
        const osc_config_t cfg = osc_config_defecto();
        osc_analizar(m->buf_p + i0, m->buf_o, (uint16_t)(i1 - i0), fs, &cfg, w, &r);
    }
    fsm_presion_resultado_osc(&r, fc, out);
    out->seq_bloque_ini = m->seq_pre_ini;
    out->cal_version = m->c.cal_version;
    if (r_out) *r_out = r;
    if (fs_out) *fs_out = fs;
    if (i0_out) *i0_out = i0;
    if (i1_out) *i1_out = i1;
    m->analizando = false;
}
