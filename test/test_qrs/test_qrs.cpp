/* Tests del detector QRS sobre ECG sintético con verdad conocida.
 * pio test -e native -f test_qrs
 * Criterios: sensibilidad y predictividad positiva ≥ 99 % tras el aprendizaje,
 * y FC dentro de ±2 lpm (ECG-4). */
#include <unity.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include "qrs.h"
#include "fc.h"
#include "ecg_sintetico.h"

void setUp(void) {}
void tearDown(void) {}

#define TOL_MUESTRAS 10   /* ±40 ms para emparejar detección con R verdadero */

typedef struct { int vp, fn, fp; float fc_media, fc_error_max; } resultado_t;

static resultado_t correr(const ecg_sint_config_t *cfg, int segundos)
{
    ecg_sint_t g; ecg_sint_iniciar(&g, cfg);
    qrs_estado_t q; qrs_iniciar(&q);
    fc_estado_t f;  fc_iniciar(&f);
    int N = segundos * 250;
    uint32_t *verdad = (uint32_t *)malloc(sizeof(uint32_t) * 400);
    uint32_t *det    = (uint32_t *)malloc(sizeof(uint32_t) * 400);
    int nv = 0, nd = 0;
    float suma_fc = 0; int n_fc = 0; float err_max = 0;
    const int inicio = 3 * 250;                     /* ignorar aprendizaje */
    for (int n = 0; n < N; n++) {
        bool es_r;
        float x = ecg_sint_muestra(&g, &es_r);
        if (es_r && n >= inicio && nv < 400) verdad[nv++] = (uint32_t)n;
        uint32_t nr;
        if (qrs_step(&q, x, (uint32_t)n, &nr)) {
            fc_agregar_latido(&f, nr);
            if ((int)nr >= inicio && nd < 400) det[nd++] = nr;
        }
        if (n % 250 == 0 && n > 10 * 250) {
            fc_resultado_t r = fc_calcular(&f, (uint32_t)n);
            if (r.valida) {
                suma_fc += r.fc_lpm; n_fc++;
                float e = fabsf(r.fc_lpm - cfg->fc_lpm);
                if (e > err_max) err_max = e;
            }
        }
    }
    /* Emparejar (el retardo nominal ya está compensado por QRS_RETARDO_R) */
    resultado_t res = {0, 0, 0, n_fc ? suma_fc / n_fc : 0, err_max};
    int j = 0;
    for (int i = 0; i < nv; i++) {
        while (j < nd && (int)det[j] < (int)verdad[i] - TOL_MUESTRAS) { res.fp++; j++; }
        if (j < nd && abs((int)det[j] - (int)verdad[i]) <= TOL_MUESTRAS) { res.vp++; j++; }
        else res.fn++;
    }
    while (j < nd) {
        if ((int)det[j] <= (int)verdad[nv - 1] + TOL_MUESTRAS) res.fp++;
        j++;
    }
    free(verdad); free(det);
    return res;
}

static void verificar(const resultado_t *r, float fc_ref, bool revisar_fc)
{
    float se  = (float)r->vp / (float)(r->vp + r->fn);
    float ppv = (float)r->vp / (float)(r->vp + r->fp);
    char msg[160];
    snprintf(msg, sizeof(msg), "VP=%d FN=%d FP=%d Se=%.3f P+=%.3f FC=%.2f (ref %.1f) errmax=%.2f",
             r->vp, r->fn, r->fp, se, ppv, r->fc_media, fc_ref, r->fc_error_max);
    TEST_MESSAGE(msg);
    TEST_ASSERT_TRUE_MESSAGE(se >= 0.99f, msg);
    TEST_ASSERT_TRUE_MESSAGE(ppv >= 0.99f, msg);
    if (revisar_fc) TEST_ASSERT_TRUE_MESSAGE(fabsf(r->fc_media - fc_ref) <= 2.0f, msg);
}

void test_reposo_72lpm_onda_t_grande(void)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();   /* T = −0,44 R a 208 ms (como D3) */
    resultado_t r = correr(&c, 120);
    verificar(&r, c.fc_lpm, true);
}

void test_bradicardia_45lpm(void)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    c.fc_lpm = 45; c.variabilidad = 0.02f;
    resultado_t r = correr(&c, 180);
    verificar(&r, c.fc_lpm, true);
}

void test_taquicardia_150lpm(void)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    c.fc_lpm = 150; c.variabilidad = 0.01f; c.t_onda_t_s = 0.16f;
    resultado_t r = correr(&c, 120);
    verificar(&r, c.fc_lpm, true);
}

void test_onda_t_positiva_alta(void)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    c.amp_t_rel = 0.6f;                                /* T positiva de 60 % de R */
    resultado_t r = correr(&c, 120);
    verificar(&r, c.fc_lpm, true);
}

void test_con_interferencia_de_red(void)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    c.red_mv = 300.0f;                                 /* 50 Hz de 60 % de R */
    resultado_t r = correr(&c, 120);
    verificar(&r, c.fc_lpm, true);
}

/* ---------------------------------------------------------------- v2.1
 * Control externo del reaprendizaje (lo usa calidad a través de dsp). */

/* 10 s de ECG sintético y después 8 s de línea plana (sin latidos) */
static uint32_t correr_ecg_y_plano(qrs_estado_t *q, bool bloquear)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    c.ruido_mv = 0; c.deriva_mv = 0;
    ecg_sint_t g; ecg_sint_iniciar(&g, &c);
    qrs_iniciar(q);
    uint32_t n = 0;
    for (; n < 10 * 250; n++) { bool r; qrs_step(q, ecg_sint_muestra(&g, &r), n, NULL); }
    qrs_bloquear_reaprendizaje(q, bloquear);
    for (; n < 18 * 250; n++) qrs_step(q, c.offset_mv, n, NULL);
    return n;
}

void test_bloqueo_impide_el_reaprendizaje(void)
{
    static qrs_estado_t q;
    correr_ecg_y_plano(&q, false);
    uint32_t sin_bloqueo = q.cuenta_reaprendizajes;
    float spki_sin = q.spki;
    TEST_ASSERT_TRUE_MESSAGE(sin_bloqueo >= 1, "sin bloqueo debe reaprender tras 3 s sin latidos");

    correr_ecg_y_plano(&q, true);
    TEST_ASSERT_EQUAL_UINT32(0, q.cuenta_reaprendizajes);
    TEST_ASSERT_FALSE(qrs_aprendiendo(&q));
    TEST_ASSERT_TRUE(qrs_plantilla_lista(&q));           /* la plantilla no caducó      */
    TEST_ASSERT_TRUE(q.spki > 10.0f * spki_sin);         /* SPKI del ECG, no de la línea plana */
}

void test_reaprender_no_reinicia_filtros(void)
{
    /* Dos detectores sobre la misma señal; solo uno reaprende a los 10 s. Los
     * filtros deben seguir idénticos y, tras 2 s de aprendizaje, las detecciones
     * deben volver a coincidir. */
    ecg_sint_config_t c = ecg_sint_config_defecto();
    ecg_sint_t g; ecg_sint_iniciar(&g, &c);
    static qrs_estado_t a, b;
    qrs_iniciar(&a); qrs_iniciar(&b);
    int det_a = 0, det_b = 0;
    for (uint32_t n = 0; n < 30 * 250; n++) {
        bool r; float x = ecg_sint_muestra(&g, &r);
        bool la = qrs_step(&a, x, n, NULL);
        bool lb = qrs_step(&b, x, n, NULL);
        if (n == 10 * 250) {
            qrs_reaprender(&b, n);
            TEST_ASSERT_TRUE(qrs_aprendiendo(&b));
            TEST_ASSERT_TRUE(qrs_plantilla_lista(&b));   /* la plantilla se conserva */
        }
        TEST_ASSERT_EQUAL_FLOAT(qrs_etapas(&a)->mwi, qrs_etapas(&b)->mwi);
        if (n >= 14 * 250) { det_a += la; det_b += lb; }
    }
    TEST_ASSERT_FALSE(qrs_aprendiendo(&b));
    TEST_ASSERT_TRUE(det_a > 15);
    TEST_ASSERT_EQUAL_INT(det_a, det_b);
}

/* ---------------------------------------------------------------- v2.2
 * Saturación: solo cuenta una racha sostenida (≥ QRS_SAT_RACHA_MIN muestras). */

/* ECG sintético escalado alrededor de su línea base y recortado como el ADC (142–3100 mV) */
static int correr_recortado(float escala, uint32_t n_seg, int *artefactos_sat, int *recortadas)
{
    ecg_sint_config_t c = ecg_sint_config_defecto();
    ecg_sint_t g; ecg_sint_iniciar(&g, &c);
    static qrs_estado_t q; qrs_iniciar(&q);
    qrs_configurar_saturacion(&q, 200.0f, 3050.0f);
    int latidos = 0; *artefactos_sat = 0; *recortadas = 0;
    for (uint32_t n = 0; n < n_seg * 250; n++) {
        bool r;
        float x = c.offset_mv + escala * (ecg_sint_muestra(&g, &r) - c.offset_mv);
        if (x < 142.0f) x = 142.0f;
        if (x > 3100.0f) x = 3100.0f;
        if (x >= 3050.0f || x <= 200.0f) (*recortadas)++;
        uint32_t nr;
        if (qrs_step(&q, x, n, &nr) && n > 3 * 250) latidos++;
        const qrs_etapas_t *e = qrs_etapas(&q);
        if (e->decision == QRS_DEC_ARTEFACTO && e->motivo == QRS_ART_SATURACION) (*artefactos_sat)++;
    }
    return latidos;
}

void test_recorte_breve_del_qrs_no_es_saturacion(void)
{
    /* Como la captura divisor_01: la punta del QRS toca el borde unas pocas muestras por latido.
     * El R sintético mide 500 mV: ×3,5 lo lleva a 3400 mV y el recorte deja rachas de ≤ 5 muestras */
    int art, rec;
    int latidos = correr_recortado(3.5f, 30, &art, &rec);
    int sin_recorte_art, sin_rec;
    int referencia = correr_recortado(1.0f, 30, &sin_recorte_art, &sin_rec);   /* misma señal, sin recorte */
    TEST_ASSERT_TRUE_MESSAGE(rec > 30, "el test debe recortar de verdad (al menos 1 muestra por latido)");
    TEST_ASSERT_EQUAL_INT(0, sin_rec);
    TEST_ASSERT_EQUAL_INT(0, sin_recorte_art);
    TEST_ASSERT_EQUAL_INT(0, art);
    TEST_ASSERT_INT_WITHIN(1, referencia, latidos);
}

void test_saturacion_sostenida_invalida_candidatos(void)
{
    /* Un tramo pegado al borde (como el movimiento de reposo_01) sí descarta lo que haya cerca */
    ecg_sint_config_t c = ecg_sint_config_defecto();
    ecg_sint_t g; ecg_sint_iniciar(&g, &c);
    static qrs_estado_t q; qrs_iniciar(&q);
    qrs_configurar_saturacion(&q, 200.0f, 3050.0f);
    int art_sat = 0;
    bool vio_sostenida = false;
    for (uint32_t n = 0; n < 20 * 250; n++) {
        bool r;
        float x = ecg_sint_muestra(&g, &r);
        if (n >= 12 * 250 && n < 12 * 250 + 40) x = 3100.0f;        /* 160 ms en el borde */
        qrs_step(&q, x, n, NULL);
        vio_sostenida |= qrs_saturacion_sostenida(&q);
        const qrs_etapas_t *e = qrs_etapas(&q);
        if (e->decision == QRS_DEC_ARTEFACTO && e->motivo == QRS_ART_SATURACION) art_sat++;
    }
    TEST_ASSERT_TRUE(vio_sostenida);
    TEST_ASSERT_TRUE(art_sat >= 1);
    /* una racha de QRS_SAT_RACHA_MIN − 1 muestras no alcanza */
    qrs_iniciar(&q); qrs_configurar_saturacion(&q, 200.0f, 3050.0f);
    for (uint32_t n = 0; n < QRS_SAT_RACHA_MIN - 1; n++) { qrs_step(&q, 3100.0f, n, NULL); TEST_ASSERT_FALSE(qrs_saturacion_sostenida(&q)); }
    qrs_step(&q, 3100.0f, QRS_SAT_RACHA_MIN, NULL);
    TEST_ASSERT_TRUE(qrs_saturacion_sostenida(&q));
    qrs_step(&q, 1650.0f, QRS_SAT_RACHA_MIN + 1, NULL);              /* sale del borde: se corta */
    TEST_ASSERT_FALSE(qrs_saturacion_sostenida(&q));

    /* Bordes medidos con datos reales: la racha de saturación más corta del movimiento en
     * reposo_01 fue de 9 muestras y debe contar; el recorte de divisor_01 llegó a 4 y no debe */
    qrs_iniciar(&q); qrs_configurar_saturacion(&q, 200.0f, 3050.0f);
    bool contada = false;
    for (uint32_t n = 0; n < 9; n++) { qrs_step(&q, 142.0f, n, NULL); contada |= qrs_saturacion_sostenida(&q); }
    TEST_ASSERT_TRUE_MESSAGE(contada, "una racha de 9 muestras (movimiento real) debe ser saturación");
    qrs_iniciar(&q); qrs_configurar_saturacion(&q, 200.0f, 3050.0f);
    contada = false;
    for (uint32_t n = 0; n < 4; n++) { qrs_step(&q, 142.0f, n, NULL); contada |= qrs_saturacion_sostenida(&q); }
    TEST_ASSERT_FALSE_MESSAGE(contada, "un recorte de 4 muestras (QRS real) no debe ser saturación");
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_reposo_72lpm_onda_t_grande);
    RUN_TEST(test_bradicardia_45lpm);
    RUN_TEST(test_taquicardia_150lpm);
    RUN_TEST(test_onda_t_positiva_alta);
    RUN_TEST(test_con_interferencia_de_red);
    RUN_TEST(test_bloqueo_impide_el_reaprendizaje);
    RUN_TEST(test_reaprender_no_reinicia_filtros);
    RUN_TEST(test_recorte_breve_del_qrs_no_es_saturacion);
    RUN_TEST(test_saturacion_sostenida_invalida_candidatos);
    return UNITY_END();
}
