/* Tests del módulo oscilométrico (lib/osc).
 * pio test -e native -f test_osc
 *
 * Tres niveles de verificación:
 *   1. Implementación: el diseño de los filtros y filtfilt coinciden con scipy.
 *   2. Equivalencia: sobre las capturas reales del brazo (22-10), el C entrega los mismos
 *      latidos y la misma PAM/PAS/PAD que tools/oscilometria.py (datos_osc.h).
 *   3. Método: con señales sintéticas de envolvente conocida, el algoritmo recupera la
 *      PAS y la PAD que se construyeron, y aborta cuando debe (inflado insuficiente, fin
 *      prematuro, sin oscilaciones, movimiento).
 * Ojo: (3) verifica que el algoritmo hace lo que dice, NO que las razones R_s y R_d sean
 * correctas para una persona: eso solo se mide contra un equipo de referencia. */
#include <unity.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "osc.h"
#include "datos_osc.h"

void setUp(void) {}
void tearDown(void) {}

#define N_MAX 6000
static float g_p[N_MAX], g_o[N_MAX];
static osc_trabajo_t g_w;

/* =========================================================================
 * 1. Implementación
 * ========================================================================= */

static void comparar_biquad(const osc_biquad_t *s, const double *ref, const char *que)
{
    const double c[5] = {s->b0, s->b1, s->b2, s->a1, s->a2};
    for (int i = 0; i < 5; i++) {
        double tol = 1e-6 * fabs(ref[i]) + 1e-9;   /* fc y fs llegan como float */
        char msg[96];
        snprintf(msg, sizeof(msg), "%s coef %d: %.12g vs scipy %.12g", que, i, c[i], ref[i]);
        TEST_ASSERT_TRUE_MESSAGE(fabs(c[i] - ref[i]) <= tol, msg);
    }
}

void test_coeficientes_iguales_a_scipy(void)
{
    for (size_t k = 0; k < sizeof(REF_COEF) / sizeof(REF_COEF[0]); k++) {
        osc_biquad_t lp, bp[2];
        osc_butter_pasabajos(OSC_FC_PRESION_HZ, REF_COEF[k].fs, &lp);
        osc_butter_pasabanda(OSC_BANDA_BAJA_HZ, OSC_BANDA_ALTA_HZ, REF_COEF[k].fs, bp);
        comparar_biquad(&lp, REF_COEF[k].lp, "pasa-bajos");
        comparar_biquad(&bp[0], REF_COEF[k].bp[0], "pasa-banda s0");
        comparar_biquad(&bp[1], REF_COEF[k].bp[1], "pasa-banda s1");
    }
}

void test_filtfilt_igual_a_scipy(void)
{
    const int n = sizeof(FF_X) / sizeof(FF_X[0]);
    float x[sizeof(FF_X) / sizeof(FF_X[0])];
    osc_biquad_t lp, bp[2];
    osc_butter_pasabajos(OSC_FC_PRESION_HZ, FF_FS, &lp);
    osc_butter_pasabanda(OSC_BANDA_BAJA_HZ, OSC_BANDA_ALTA_HZ, FF_FS, bp);

    memcpy(x, FF_X, sizeof(x));
    TEST_ASSERT_TRUE(osc_filtfilt(&lp, 1, x, (uint16_t)n));
    float emax = 0;
    for (int i = 0; i < n; i++) emax = fmaxf(emax, fabsf(x[i] - FF_LP[i]));
    char msg[64];
    snprintf(msg, sizeof(msg), "pasa-bajos: error máx %.2e mmHg", emax);
    TEST_MESSAGE(msg);
    TEST_ASSERT_TRUE_MESSAGE(emax < 2e-4f, msg);         /* float de 150 mmHg: ulp ≈ 1,5e-5 */

    memcpy(x, FF_X, sizeof(x));
    TEST_ASSERT_TRUE(osc_filtfilt(bp, 2, x, (uint16_t)n));
    emax = 0;
    for (int i = 0; i < n; i++) emax = fmaxf(emax, fabsf(x[i] - FF_BP[i]));
    snprintf(msg, sizeof(msg), "pasa-banda: error máx %.2e mmHg", emax);
    TEST_MESSAGE(msg);
    TEST_ASSERT_TRUE_MESSAGE(emax < 2e-4f, msg);
}

void test_filtfilt_rechaza_senal_corta(void)
{
    osc_biquad_t bp[2];
    osc_butter_pasabanda(OSC_BANDA_BAJA_HZ, OSC_BANDA_ALTA_HZ, 11.5f, bp);
    float x[15] = {0};
    TEST_ASSERT_FALSE(osc_filtfilt(bp, 2, x, 15));       /* padlen = 15: necesita n > 15 */
}

/* =========================================================================
 * 2. Equivalencia con la referencia Python sobre las capturas reales
 * ========================================================================= */

void test_capturas_iguales_a_python(void)
{
    const osc_config_t cfg = osc_config_defecto();
    for (int k = 0; k < N_REF_CAPTURAS; k++) {
        const ref_captura_t *c = &REF_CAPTURAS[k];
        uint32_t i0, i1;
        osc_buscar_desinflado(c->p, c->n, c->fs, 1.0f, 30.0f, &i0, &i1);
        TEST_ASSERT_EQUAL_UINT32(c->i0, i0);
        TEST_ASSERT_EQUAL_UINT32(c->i1, i1);

        const uint16_t n = (uint16_t)(i1 - i0);
        memcpy(g_p, c->p + i0, n * sizeof(float));
        osc_resultado_t r;
        osc_analizar(g_p, g_o, n, c->fs, &cfg, &g_w, &r);

        char msg[200];
        snprintf(msg, sizeof(msg), "%s: %s PAM %.2f PAS %.2f PAD %.2f (Python %.2f %.2f %.2f) "
                 "latidos %u/%u rechazados %u/%u pulso %.1f", c->nombre, osc_codigo_nombre(r.codigo),
                 r.pam, r.pas, r.pad, c->pam, c->pas, c->pad, r.n_latidos, c->n_latidos,
                 r.n_rechazados, c->n_rechazados, r.pulso_lpm);
        TEST_MESSAGE(msg);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c->codigo, osc_codigo_nombre(r.codigo), msg);
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(c->n_latidos, r.n_latidos, msg);
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(c->n_rechazados, r.n_rechazados, msg);
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(c->n_validos, r.n_validos, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c->pam, r.pam, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c->pas, r.pas, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.01f, c->pad, r.pad, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, c->a_max, r.a_max, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.05f, c->pulso, r.pulso_lpm, msg);
        /* latido a latido */
        for (int i = 0; i < r.n_validos; i++) {
            TEST_ASSERT_EQUAL_UINT16_MESSAGE(c->idx[i], g_w.latido_idx[i], msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.005f, c->P[i], g_w.P[i], msg);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.001f, c->A[i], g_w.A[i], msg);
        }
    }
}

/* =========================================================================
 * 3. Método: señales sintéticas con envolvente conocida
 *
 * Desinflado exponencial P(t) = p0·e^(−t/τ) (como la purga medida, τ ≈ 33–36 s) y, en cada
 * latido, un pulso de forma fija escalado por A(P). La envolvente es una gaussiana asimétrica
 * con máximo en la PAM y anchos elegidos para que A(PAS) = R_s·A_max y A(PAD) = R_d·A_max:
 *     σ_alto = (PAS − PAM) / √(−2 ln R_s),   σ_bajo = (PAM − PAD) / √(−2 ln R_d)
 * Así la PAS y la PAD "verdaderas" de esta señal son exactamente las que se pidieron.
 * ========================================================================= */

typedef struct {
    float fs, p0, p_fin, tau;
    float pas, pam, pad, a_max, fc_lpm;
    float ruido;                 /* mmHg rms (en reposo se midió 0,011) */
    int   artefacto_cada;        /* golpe de +3 mmHg cada k latidos (0 = ninguno) */
    float movimiento_hz;         /* golpes al azar, NO sincronizados con el pulso: tasa media */
    uint32_t semilla;
} sint_t;

static sint_t sint_defecto(void)
{
    sint_t s = {11.5f, 170.0f, 30.0f, 36.0f, 120.0f, 93.0f, 80.0f, 0.7f, 75.0f, 0.011f, 0, 0.0f, 1};
    return s;
}

static uint32_t g_sem;
static float azar(void)                     /* uniforme en [0, 1) */
{
    g_sem ^= g_sem << 13; g_sem ^= g_sem >> 17; g_sem ^= g_sem << 5;
    return (float)(g_sem & 0xFFFFFF) / 16777216.0f;
}
static float gauss(void)
{
    float a = 0; for (int i = 0; i < 12; i++) a += azar(); return a - 6.0f;
}

static float envolvente(const sint_t *s, float P, float r_s, float r_d)
{
    const float sh = (s->pas - s->pam) / sqrtf(-2.0f * logf(r_s));
    const float sl = (s->pam - s->pad) / sqrtf(-2.0f * logf(r_d));
    const float d = P - s->pam, sg = d > 0 ? sh : sl;
    return s->a_max * expf(-0.5f * d * d / (sg * sg));
}

/* Pulso de forma fija (subida rápida, bajada lenta), máximo 1 en τ = 0,12 s. */
static float pulso(float tb)
{
    if (tb < 0) return 0;
    if (tb < 0.12f) return sinf(1.5707963f * tb / 0.12f);
    return expf(-(tb - 0.12f) / 0.25f);
}

static uint16_t sintetizar(const sint_t *s, float *p)
{
    g_sem = s->semilla ? s->semilla : 1;
    const float rr = 60.0f / s->fc_lpm;
    float t_lat = 0.2f, amp = 0;
    float t_prev = -10;
    int k_lat = 0;
    float t_mov = -10, a_mov = 0, d_mov = 0.3f;
    uint16_t n = 0;
    for (;; n++) {
        const float t = n / s->fs;
        const float P = s->p0 * expf(-t / s->tau);
        if (P < s->p_fin || n >= N_MAX) break;
        if (t >= t_lat) {
            t_prev = t_lat;
            amp = envolvente(s, P, 0.50f, 0.70f);
            if (s->artefacto_cada && ++k_lat % s->artefacto_cada == 0) amp += 3.0f;
            t_lat += rr * (1.0f + 0.03f * gauss());
        }
        p[n] = P + amp * pulso(t - t_prev) + s->ruido * gauss();
        /* movimiento: medio seno de 0,2–0,6 s y 0,5–3 mmHg, de signo al azar */
        if (s->movimiento_hz > 0 && t - t_mov > d_mov && azar() < s->movimiento_hz / s->fs) {
            t_mov = t; d_mov = 0.2f + 0.4f * azar();
            a_mov = (0.5f + 2.5f * azar()) * (azar() < 0.5f ? -1.0f : 1.0f);
        }
        if (t - t_mov < d_mov) p[n] += a_mov * sinf(3.14159265f * (t - t_mov) / d_mov);
    }
    return n;
}

static osc_resultado_t correr(const sint_t *s)
{
    const uint16_t n = sintetizar(s, g_p);
    const osc_config_t cfg = osc_config_defecto();
    osc_resultado_t r;
    osc_analizar(g_p, g_o, n, s->fs, &cfg, &g_w, &r);
    char msg[200];
    snprintf(msg, sizeof(msg), "verdad %.0f/%.0f (PAM %.0f) fs %.1f FC %.0f → %s PAS %.1f PAD %.1f "
             "PAM %.1f, latidos %u (rech. %u), flancos %u/%u", s->pas, s->pad, s->pam, s->fs,
             s->fc_lpm, osc_codigo_nombre(r.codigo), r.pas, r.pad, r.pam, r.n_latidos,
             r.n_rechazados, r.flanco_bajo, r.flanco_alto);
    TEST_MESSAGE(msg);
    return r;
}

/* Tolerancias, de 200 casos sintéticos (5 combinaciones × 40 semillas, test_estadistica):
 * a 11,5 Hz el error máximo fue 2,1 mmHg en la PAS, 1,7 en la PAD y 6,5 en la PAM. La PAM es
 * la menos precisa en POSICIÓN porque la envolvente es plana en su máximo: el ruido de cada
 * latido (~2 % de A) mueve el argmax varios mmHg. PAS y PAD se interpolan en los flancos,
 * donde la pendiente es alta. */
#define TOL_MMHG     3.0f
#define TOL_PAM_MMHG 7.0f

static void verificar_ok(const sint_t *s, const osc_resultado_t *r)
{
    TEST_ASSERT_EQUAL_STRING("ok", osc_codigo_nombre(r->codigo));
    TEST_ASSERT_FLOAT_WITHIN(TOL_MMHG, s->pas, r->pas);
    TEST_ASSERT_FLOAT_WITHIN(TOL_MMHG, s->pad, r->pad);
    TEST_ASSERT_FLOAT_WITHIN(TOL_PAM_MMHG, s->pam, r->pam);
    TEST_ASSERT_FLOAT_WITHIN(2.0f, s->fc_lpm, r->pulso_lpm);
}

void test_sintetico_normal(void)
{
    sint_t s = sint_defecto();
    osc_resultado_t r = correr(&s);
    verificar_ok(&s, &r);
}

void test_sintetico_varias_presiones_y_fc(void)
{
    const float casos[][4] = {      /* PAS, PAM, PAD, FC */
        {105, 80, 65, 60}, {120, 93, 80, 90}, {140, 105, 90, 70}, {160, 118, 95, 80},
    };
    for (size_t i = 0; i < sizeof(casos) / sizeof(casos[0]); i++) {
        sint_t s = sint_defecto();
        s.pas = casos[i][0]; s.pam = casos[i][1]; s.pad = casos[i][2]; s.fc_lpm = casos[i][3];
        s.p0 = s.pas + 40; s.semilla = 10 + (uint32_t)i;
        osc_resultado_t r = correr(&s);
        verificar_ok(&s, &r);
    }
}

void test_sintetico_80hz(void)
{
    sint_t s = sint_defecto();
    s.fs = 80.0f;
    osc_resultado_t r = correr(&s);
    verificar_ok(&s, &r);
}

void test_artefactos_aislados_se_rechazan(void)
{
    sint_t s = sint_defecto();
    s.artefacto_cada = 25;                          /* 3 golpes en ~80 latidos */
    osc_resultado_t r = correr(&s);
    TEST_ASSERT_TRUE(r.n_rechazados >= 2);
    verificar_ok(&s, &r);
}

/* Movimiento sostenido: golpes al azar (0,5–3 mmHg) durante todo el desinflado, a 0,5 por
 * segundo, sin relación con el pulso. Lo que importa es no ENTREGAR una presión errada: el
 * resultado debe ser un error (movimiento casi siempre; a veces la envolvente deformada falla
 * antes por otra causa) o, si sale "ok", estar a ≤ 5 mmHg de la verdad. */
void test_movimiento_sostenido(void)
{
    int movimiento = 0;
    for (uint32_t sem = 1; sem <= 20; sem++) {
        sint_t s = sint_defecto();
        s.movimiento_hz = 0.5f; s.semilla = sem;
        osc_resultado_t r = correr(&s);
        char msg[120];
        snprintf(msg, sizeof(msg), "irregularidad %.3f, rechazados %u de %u", r.irregularidad,
                 r.n_rechazados, r.n_latidos);
        TEST_MESSAGE(msg);
        if (r.codigo == OSC_ERR_MOVIMIENTO) movimiento++;
        if (r.codigo == OSC_OK)
            TEST_ASSERT_TRUE_MESSAGE(fabsf(r.pas - s.pas) <= 5 && fabsf(r.pad - s.pad) <= 5, msg);
    }
    TEST_ASSERT_TRUE(movimiento >= 15);
}

/* Sesgo y dispersión del método sobre 200 casos: verifica que el algoritmo no tenga un sesgo
 * sistemático respecto de la envolvente con que se construyó la señal. */
void test_estadistica(void)
{
    const float casos[][4] = {{105, 80, 65, 60}, {120, 93, 80, 75}, {120, 93, 80, 90},
                              {140, 105, 90, 70}, {160, 118, 95, 80}};
    double suma[3] = {0}, suma2[3] = {0};
    int N = 0;
    for (size_t c = 0; c < sizeof(casos) / sizeof(casos[0]); c++) {
        for (int sem = 1; sem <= 40; sem++) {
            sint_t s = sint_defecto();
            s.pas = casos[c][0]; s.pam = casos[c][1]; s.pad = casos[c][2]; s.fc_lpm = casos[c][3];
            s.p0 = s.pas + 40; s.semilla = (uint32_t)(sem * 7 + 1);
            const uint16_t n = sintetizar(&s, g_p);
            const osc_config_t cfg = osc_config_defecto();
            osc_resultado_t r;
            osc_analizar(g_p, g_o, n, s.fs, &cfg, &g_w, &r);
            TEST_ASSERT_EQUAL_STRING("ok", osc_codigo_nombre(r.codigo));
            const float d[3] = {r.pas - s.pas, r.pam - s.pam, r.pad - s.pad};
            for (int k = 0; k < 3; k++) { suma[k] += d[k]; suma2[k] += d[k] * d[k]; }
            N++;
        }
    }
    const char *nom[3] = {"PAS", "PAM", "PAD"};
    const float max_sesgo[3] = {1.0f, 1.0f, 1.0f}, max_de[3] = {1.5f, 3.0f, 1.5f};
    for (int k = 0; k < 3; k++) {
        const double m = suma[k] / N, de = sqrt(suma2[k] / N - m * m);
        char msg[96];
        snprintf(msg, sizeof(msg), "%s: sesgo %+.2f DE %.2f mmHg (N = %d)", nom[k], m, de, N);
        TEST_MESSAGE(msg);
        TEST_ASSERT_TRUE_MESSAGE(fabs(m) <= max_sesgo[k] && de <= max_de[k], msg);
    }
}

void test_inflado_insuficiente(void)
{
    sint_t s = sint_defecto();
    s.p0 = 118;                                     /* bajo la PAS de 120 */
    osc_resultado_t r = correr(&s);
    TEST_ASSERT_TRUE(r.codigo == OSC_ERR_SIN_CRUCE_PAS || r.codigo == OSC_ERR_SIN_MAXIMO);
}

void test_fin_antes_de_la_pad(void)
{
    sint_t s = sint_defecto();
    s.p_fin = 84;                                   /* se corta sobre la PAD de 80 */
    osc_resultado_t r = correr(&s);
    TEST_ASSERT_TRUE(r.codigo == OSC_ERR_SIN_CRUCE_PAD || r.codigo == OSC_ERR_SIN_MAXIMO);
}

void test_sin_oscilaciones(void)
{
    sint_t s = sint_defecto();
    s.a_max = 0.0f;                                 /* solo la rampa y el ruido */
    osc_resultado_t r = correr(&s);
    TEST_ASSERT_EQUAL_STRING("amplitud_baja", osc_codigo_nombre(r.codigo));
}

void test_fs_insuficiente(void)
{
    float p[100] = {0}, o[100];
    const osc_config_t cfg = osc_config_defecto();
    osc_resultado_t r;
    TEST_ASSERT_EQUAL(OSC_ERR_PARAMETROS, osc_analizar(p, o, 100, 8.0f, &cfg, &g_w, &r));
    TEST_ASSERT_EQUAL(OSC_ERR_PARAMETROS, osc_analizar(p, o, 10, 11.5f, &cfg, &g_w, &r));
}

void test_traduccion_al_contrato(void)
{
    osc_resultado_t r;
    memset(&r, 0, sizeof(r));
    r.codigo = OSC_OK; r.pas = 123.24f; r.pad = 70.75f; r.pam = 87.8f; r.pulso_lpm = 76.6f;
    r.n_validos = 65;
    resultado_presion_t out;
    memset(&out, 0, sizeof(out));
    osc_a_resultado_presion(&r, 0.0f, &out);
    TEST_ASSERT_EQUAL_UINT16(1232, out.sis_x10);
    TEST_ASSERT_EQUAL_UINT16(708, out.dia_x10);
    TEST_ASSERT_EQUAL_UINT16(878, out.med_x10);
    TEST_ASSERT_EQUAL_UINT16(766, out.fc_x10);      /* sin FC del ECG: pulso oscilométrico */
    TEST_ASSERT_EQUAL_UINT8(PRES_OK, out.codigo);
    TEST_ASSERT_EQUAL_UINT8(65, out.n_oscilaciones);
    osc_a_resultado_presion(&r, 72.0f, &out);
    TEST_ASSERT_EQUAL_UINT16(720, out.fc_x10);      /* con FC del ECG */

    r.codigo = OSC_ERR_MOVIMIENTO;
    osc_a_resultado_presion(&r, 72.0f, &out);
    TEST_ASSERT_EQUAL_UINT8(PRES_ERR_MOVIMIENTO, out.codigo);
    TEST_ASSERT_EQUAL_UINT16(0, out.sis_x10);
    r.codigo = OSC_ERR_SIN_CRUCE_PAS;
    osc_a_resultado_presion(&r, 72.0f, &out);
    TEST_ASSERT_EQUAL_UINT8(PRES_ERR_SIN_OSCILACIONES, out.codigo);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_coeficientes_iguales_a_scipy);
    RUN_TEST(test_filtfilt_igual_a_scipy);
    RUN_TEST(test_filtfilt_rechaza_senal_corta);
    RUN_TEST(test_capturas_iguales_a_python);
    RUN_TEST(test_sintetico_normal);
    RUN_TEST(test_sintetico_varias_presiones_y_fc);
    RUN_TEST(test_sintetico_80hz);
    RUN_TEST(test_artefactos_aislados_se_rechazan);
    RUN_TEST(test_movimiento_sostenido);
    RUN_TEST(test_estadistica);
    RUN_TEST(test_inflado_insuficiente);
    RUN_TEST(test_fin_antes_de_la_pad);
    RUN_TEST(test_sin_oscilaciones);
    RUN_TEST(test_fs_insuficiente);
    RUN_TEST(test_traduccion_al_contrato);
    return UNITY_END();
}
