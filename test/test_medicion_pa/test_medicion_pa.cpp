/* Tests de la medición de presión completa (crudo del HX711 → EV_PRESION) con las capturas
 * reales del banco v4 — pio test -e native -f test_medicion_pa
 *
 * Las capturas (mediciones/ejemplos/brazo1.csv, brazo2.csv) se reproducen con su t_ms y su
 * crudo, como las entregaría el HX711 al lazo de 250 Hz. Antes, 2 lecturas de arranque y 20 de
 * tara con el crudo en el offset de la captura: la tara de v4 se hizo con la manguera
 * desconectada, y así el resultado es comparable con el de v4 y Python (test_osc). */
#include <unity.h>
#include <string.h>
#include <stdio.h>
#include "medicion_pa.h"
#include "datos_medicion_pa.h"

void setUp(void) {}
void tearDown(void) {}

static float BP[4000], BO[4000];
static osc_trabajo_t W;
static medicion_pa_t M;

typedef struct {
    int n_bloques, n_muestras_bloque, eventos[8];
    bool hubo_analisis, hubo_aborto, bloques_ok, seq_consecutivos;
    uint32_t primer_seq, ultimo_seq;
    uint16_t fs_x10;
    resultado_presion_t r;
    osc_resultado_t det;
    uint8_t fase_max;
} corrida_t;

static void anotar(const medicion_pa_salida_t *s, corrida_t *c)
{
    c->eventos[s->evento]++;
    if (s->fase > c->fase_max) c->fase_max = s->fase;
    if (s->bloque) {
        const cabecera_bloque_t *h = bloque_cabecera_c(s->bloque);
        if (!bloque_verificar(s->bloque->datos, bloque_largo(s->bloque)) || h->flujo != FLUJO_PRESION ||
            h->frontend != FE_HX711 || h->bytes_item != 4) c->bloques_ok = false;
        if (c->n_bloques == 0) c->primer_seq = h->seq;
        else if (h->seq != c->ultimo_seq + 1) c->seq_consecutivos = false;
        c->ultimo_seq = h->seq;
        c->n_bloques++;
        c->n_muestras_bloque += h->n_items;
        if (h->n_items == PRES_MUESTRAS_POR_BLOQUE) c->fs_x10 = h->fs_hz;
    }
    if (s->analizar) {
        medicion_pa_analizar(&M, &W, 0.0f, &c->r, &c->det, NULL, NULL, NULL);
        c->hubo_analisis = true;
    }
    if (s->hay_resultado) { c->r = s->resultado; c->hubo_aborto = true; }
}

static bool modo_auto = false;   /* V6: inicio por comando, sin límite de inflado (la pera tardó 95 s) */

static void iniciar(void)
{
    medicion_pa_config_t cfg = modo_auto ? medicion_pa_config_auto() : medicion_pa_config_defecto();
    if (modo_auto) cfg.fsm.t_max_inflado_ms = 0;
    medicion_pa_iniciar(&M, &cfg, BP, BO, 4000, 0, 7);
}

static void tara_desconectada(int32_t offset, corrida_t *c)
{
    medicion_pa_salida_t s;
    for (int i = 0; i < 22; i++) { medicion_pa_muestra(&M, offset, 87u * i, 0, 0, &s); anotar(&s, c); }
}

static bool cuantizar = false;   /* tiempos en múltiplos de 4 ms, como los ve el lazo de 250 Hz */

static void correr(const uint32_t *T, const int32_t *X, int n, int32_t offset, bool cola, corrida_t *c)
{
    memset(c, 0, sizeof(*c));
    c->bloques_ok = c->seq_consecutivos = true;
    iniciar();
    tara_desconectada(offset, c);
    medicion_pa_salida_t s;
    uint32_t t = 0;
    if (modo_auto) {             /* brazalete vacío y el pedido del cuidador antes de la captura */
        medicion_pa_muestra(&M, offset, 1950, 0, 0, &s); anotar(&s, c);
        TEST_ASSERT_EQUAL(MPA_INICIO_OK, medicion_pa_comenzar(&M, 1990, &s));
        anotar(&s, c);
    }
    for (int i = 0; i < n; i++) {
        t = 2000 + T[i];
        if (cuantizar) t = (t + 3) / 4 * 4;
        medicion_pa_muestra(&M, X[i], t, 1790000000000ull + t, 0, &s);
        anotar(&s, c);
    }
    if (cola) {   /* la captura terminó antes de 30 mmHg: se sigue desinflando a la misma tasa */
        float p = (float)((X[n - 1] - offset) / -29590.0);
        while (p > 5.0f) {
            p -= 0.35f; t += 87;
            medicion_pa_muestra(&M, (int32_t)(offset + p * -29590.0f), t, 0, 0, &s);
            anotar(&s, c);
        }
    }
}

void test_brazo1_igual_que_v4_y_python(void)
{
    static corrida_t c;
    correr(CAP0_T, CAP0_CRUDO, CAP0_N, CAP0_OFFSET, false, &c);
    char m[160];
    snprintf(m, sizeof m, "brazo1: %s %.1f/%.1f PAM %.1f pulso %.1f", osc_codigo_nombre(c.det.codigo),
             c.det.pas, c.det.pad, c.det.pam, c.det.pulso_lpm);
    TEST_MESSAGE(m);
    TEST_ASSERT_TRUE(c.hubo_analisis);
    TEST_ASSERT_EQUAL_UINT8(PRES_OK, c.r.codigo);
    /* v4 en la ESP32 y Python (test_osc): 123,2 / 70,8, PAM 87,8 */
    TEST_ASSERT_FLOAT_WITHIN(0.3f, 123.199f, c.det.pas);
    TEST_ASSERT_FLOAT_WITHIN(0.3f, 70.786f, c.det.pad);
    TEST_ASSERT_FLOAT_WITHIN(0.3f, 87.800f, c.det.pam);
    TEST_ASSERT_UINT16_WITHIN(3, 1232, c.r.sis_x10);
    TEST_ASSERT_UINT16_WITHIN(3, 708, c.r.dia_x10);
    TEST_ASSERT_UINT16_WITHIN(5, 711, c.r.fc_x10);       /* sin FC del ECG: pulso oscilométrico */
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_INICIO]);
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_OBJETIVO]);
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_FIN]);
    TEST_ASSERT_EQUAL_INT(0, c.eventos[FP_EV_ABORTO]);
}

void test_brazo1_bloques_de_presion(void)
{
    static corrida_t c;
    correr(CAP0_T, CAP0_CRUDO, CAP0_N, CAP0_OFFSET, false, &c);
    TEST_ASSERT_TRUE(c.bloques_ok);
    TEST_ASSERT_TRUE(c.seq_consecutivos);
    TEST_ASSERT_EQUAL_UINT32(0, c.primer_seq);
    TEST_ASSERT_EQUAL_UINT32(0, c.r.seq_bloque_ini);
    TEST_ASSERT_EQUAL_INT(M.n_buf, c.n_muestras_bloque);   /* cada muestra analizada está en un bloque */
    TEST_ASSERT_EQUAL_INT((M.n_buf + PRES_MUESTRAS_POR_BLOQUE - 1) / PRES_MUESTRAS_POR_BLOQUE, c.n_bloques);
    TEST_ASSERT_UINT16_WITHIN(2, 115, c.fs_x10);          /* 11,5 Hz × 10 */
    TEST_ASSERT_TRUE(c.fase_max >= FASE_PRES_DESINFLANDO);   /* pasó por inflando y desinflando */
}

void test_brazo2_con_objetivo_160(void)
{
    static corrida_t c;
    correr(CAP1_T, CAP1_CRUDO, CAP1_N, CAP1_OFFSET, true, &c);
    char m[160];
    snprintf(m, sizeof m, "brazo2 (+ cola bajo 35 mmHg): %s %.1f/%.1f PAM %.1f pulso %.1f",
             osc_codigo_nombre(c.det.codigo), c.det.pas, c.det.pad, c.det.pam, c.det.pulso_lpm);
    TEST_MESSAGE(m);
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_OBJETIVO]);   /* llegó a 161 */
    TEST_ASSERT_TRUE(c.hubo_analisis);
    TEST_ASSERT_EQUAL_UINT8(PRES_OK, c.r.codigo);
    /* v4 y Python, sobre la captura sin la cola: 126,3 / 82,6, PAM 94,0 */
    TEST_ASSERT_FLOAT_WITHIN(1.5f, 126.33f, c.det.pas);
    TEST_ASSERT_FLOAT_WITHIN(1.5f, 82.59f, c.det.pad);
    TEST_ASSERT_FLOAT_WITHIN(1.5f, 94.01f, c.det.pam);
}

/* El firmware detecta el dato del HX711 en ticks de 4 ms: los intervalos llegan como 84 u 88 ms.
 * La fs y el resultado no deben cambiar por eso */
void test_brazo1_con_tiempos_del_lazo_de_250_hz(void)
{
    static corrida_t a, b;
    cuantizar = false;
    correr(CAP0_T, CAP0_CRUDO, CAP0_N, CAP0_OFFSET, false, &a);
    cuantizar = true;
    correr(CAP0_T, CAP0_CRUDO, CAP0_N, CAP0_OFFSET, false, &b);
    cuantizar = false;
    char m[160];
    snprintf(m, sizeof m, "exactos %.2f/%.2f  cuantizados %.2f/%.2f", a.det.pas, a.det.pad, b.det.pas, b.det.pad);
    TEST_MESSAGE(m);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, a.det.pas, b.det.pas);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, a.det.pad, b.det.pad);
    TEST_ASSERT_FLOAT_WITHIN(0.1f, a.det.pam, b.det.pam);
}

void test_sin_tara_no_hay_medicion(void)
{
    iniciar();
    medicion_pa_salida_t s;
    medicion_pa_muestra(&M, -5000000, 0, 0, 0, &s);
    TEST_ASSERT_FALSE(s.muestra_valida);                   /* 1.ª: canal A */
    medicion_pa_muestra(&M, -5000000, 87, 0, 0, &s);
    TEST_ASSERT_FALSE(s.muestra_valida);                   /* 2.ª */
    for (int i = 0; i < 19; i++) { medicion_pa_muestra(&M, -597672, 200 + 87u * i, 0, 0, &s); TEST_ASSERT_FALSE(s.tara_lista); }
    medicion_pa_muestra(&M, -597672, 2000, 0, 0, &s);
    TEST_ASSERT_TRUE(s.tara_lista);
    TEST_ASSERT_TRUE(M.tarado);
    medicion_pa_muestra(&M, -597672, 2087, 0, 0, &s);
    TEST_ASSERT_TRUE(s.muestra_valida);
    TEST_ASSERT_EQUAL_UINT16(0, s.presion_x10);
}

/* Una lectura corrupta (salto de 100 mmHg que no se repite) se descarta y no inicia nada */
void test_lectura_corrupta(void)
{
    static corrida_t c;
    memset(&c, 0, sizeof(c));
    iniciar();
    tara_desconectada(-597672, &c);
    medicion_pa_salida_t s;
    const int32_t cero = -597672, cien = (int32_t)(-597672 + 100 * -29590.0f);
    medicion_pa_muestra(&M, cero, 1900, 0, 0, &s);        /* sin hueco tras la tara (V7) */
    medicion_pa_muestra(&M, cien, 1987, 0, 0, &s);
    TEST_ASSERT_TRUE(s.descartada);
    medicion_pa_muestra(&M, cero, 2074, 0, 0, &s);
    TEST_ASSERT_TRUE(s.muestra_valida);
    TEST_ASSERT_EQUAL_INT(FP_REPOSO, M.fsm.estado);
}

void test_aborto_por_comando(void)
{
    static corrida_t c;
    memset(&c, 0, sizeof(c));
    iniciar();
    tara_desconectada(-597672, &c);
    medicion_pa_salida_t s;
    uint32_t t = 3000;
    for (float p = 0; p < 100; p += 2, t += 87) medicion_pa_muestra(&M, (int32_t)(-597672 + p * -29590.0f), t, 0, 0, &s);
    TEST_ASSERT_TRUE(medicion_pa_midiendo(&M));
    TEST_ASSERT_TRUE(medicion_pa_abortar(&M, 72.0f, &s));
    TEST_ASSERT_TRUE(s.hay_resultado);
    TEST_ASSERT_EQUAL_UINT8(PRES_ABORTADA, s.resultado.codigo);
    TEST_ASSERT_EQUAL_UINT16(720, s.resultado.fc_x10);
    TEST_ASSERT_NOT_NULL(s.bloque);                        /* el bloque parcial se cierra y se guarda */
    TEST_ASSERT_TRUE(bloque_verificar(s.bloque->datos, bloque_largo(s.bloque)));
    TEST_ASSERT_FALSE(medicion_pa_abortar(&M, 0, &s));    /* ya no hay medición */
    TEST_ASSERT_FALSE(medicion_pa_tara(&M) == false);      /* sin medición se puede tarar */
}

void test_no_se_tara_durante_la_medicion(void)
{
    static corrida_t c;
    memset(&c, 0, sizeof(c));
    iniciar();
    tara_desconectada(-597672, &c);
    medicion_pa_salida_t s;
    uint32_t t = 3000;
    for (float p = 0; p < 60; p += 2, t += 87) medicion_pa_muestra(&M, (int32_t)(-597672 + p * -29590.0f), t, 0, 0, &s);
    TEST_ASSERT_FALSE(medicion_pa_tara(&M));
    TEST_ASSERT_TRUE(M.tarado);
}

/* ------------------------------------------------------------ V6: inicio por comando */

/* La misma captura brazo1 (llegó a 180,5 mmHg) con el inicio por comando: mismo resultado */
void test_auto_brazo1_por_comando(void)
{
    static corrida_t c;
    modo_auto = true;
    correr(CAP0_T, CAP0_CRUDO, CAP0_N, CAP0_OFFSET, false, &c);
    modo_auto = false;
    char m[160];
    snprintf(m, sizeof m, "brazo1 automático: %s %.1f/%.1f PAM %.1f", osc_codigo_nombre(c.det.codigo),
             c.det.pas, c.det.pad, c.det.pam);
    TEST_MESSAGE(m);
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_INICIO]);
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_OBJETIVO]);
    TEST_ASSERT_TRUE(c.hubo_analisis);
    TEST_ASSERT_EQUAL_UINT8(PRES_OK, c.r.codigo);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 123.199f, c.det.pas);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 70.786f, c.det.pad);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 87.800f, c.det.pam);
}

/* brazo2 llegó a 161: con el objetivo de V7.2 (160) la medición por comando es válida y da lo
 * mismo que V5 (126/83) */
void test_auto_brazo2_no_llega_a_180(void)
{
    static corrida_t c;
    modo_auto = true;
    correr(CAP1_T, CAP1_CRUDO, CAP1_N, CAP1_OFFSET, true, &c);
    modo_auto = false;
    TEST_ASSERT_EQUAL_INT(1, c.eventos[FP_EV_OBJETIVO]);
    TEST_ASSERT_TRUE(c.hubo_analisis);
    TEST_ASSERT_EQUAL_UINT8(PRES_OK, c.r.codigo);
    TEST_ASSERT_FLOAT_WITHIN(1.5f, 126.33f, c.det.pas);
    TEST_ASSERT_FLOAT_WITHIN(1.5f, 82.59f, c.det.pad);
}

void test_auto_rechazos_de_comenzar(void)
{
    static corrida_t c;
    memset(&c, 0, sizeof(c));
    medicion_pa_salida_t s;
    iniciar();                                                  /* manual */
    TEST_ASSERT_EQUAL(MPA_INICIO_MODO_MANUAL, medicion_pa_comenzar(&M, 0, &s));
    modo_auto = true;
    iniciar();
    TEST_ASSERT_EQUAL(MPA_INICIO_SIN_TARA, medicion_pa_comenzar(&M, 0, &s));
    tara_desconectada(-597672, &c);
    TEST_ASSERT_EQUAL(MPA_INICIO_SIN_TARA, medicion_pa_comenzar(&M, 2000, &s));   /* aún sin lectura tarada */
    medicion_pa_muestra(&M, (int32_t)(-597672 + 30 * -29590.0f), 2087, 0, 0, &s);
    TEST_ASSERT_EQUAL(MPA_INICIO_BRAZALETE_CON_AIRE, medicion_pa_comenzar(&M, 2100, &s));
    uint32_t t = 2174;
    for (float p = 30; p > 1; p -= 2, t += 87) medicion_pa_muestra(&M, (int32_t)(-597672 + p * -29590.0f), t, 0, 0, &s);
    TEST_ASSERT_EQUAL(MPA_INICIO_OK, medicion_pa_comenzar(&M, t, &s));
    TEST_ASSERT_EQUAL(FP_EV_INICIO, s.evento);
    TEST_ASSERT_EQUAL_UINT8(FASE_PRES_INFLANDO, s.fase);
    TEST_ASSERT_EQUAL(MPA_INICIO_OCUPADO, medicion_pa_comenzar(&M, t, &s));
    TEST_ASSERT_TRUE(medicion_pa_abortar(&M, 0, &s));
    TEST_ASSERT_EQUAL(MPA_INICIO_OCUPADO, medicion_pa_comenzar(&M, t, &s));       /* ABORTADA hasta < 10 */
    modo_auto = false;
}

/* V7: el aborto por falta de lecturas lleva su motivo al resultado y se describe en una línea */
void test_v7_aborto_sin_lecturas_descrito(void)
{
    static corrida_t c;
    memset(&c, 0, sizeof(c));
    modo_auto = true;
    iniciar();
    tara_desconectada(-597672, &c);
    medicion_pa_salida_t s;
    medicion_pa_muestra(&M, -597672, 2087, 0, 0, &s);
    TEST_ASSERT_EQUAL(MPA_INICIO_OK, medicion_pa_comenzar(&M, 2100, &s));
    uint32_t t = 2174;
    for (float p = 0; p < 60; p += 0.4f, t += 87) medicion_pa_muestra(&M, (int32_t)(-597672 + p * -29590.0f), t, 0, 0, &s);
    TEST_ASSERT_TRUE(medicion_pa_abortar_por(&M, FP_MOTIVO_SIN_LECTURAS, 0, &s));
    TEST_ASSERT_EQUAL_UINT8(PRES_ABORTADA, s.resultado.codigo);
    TEST_ASSERT_EQUAL_UINT8(FP_MOTIVO_SIN_LECTURAS, s.resultado.motivo);
    char d[320];
    medicion_pa_describir_aborto(&M, t + 513, d, sizeof d);
    TEST_MESSAGE(d);
    TEST_ASSERT_NOT_NULL(strstr(d, "motivo=sin_lecturas"));
    TEST_ASSERT_NOT_NULL(strstr(d, "estaba=inflando"));
    TEST_ASSERT_NOT_NULL(strstr(d, "ultima lectura hace 600 ms"));
    modo_auto = false;
}

/* V7: tras un hueco > 300 ms (HX711 reiniciado) la primera lectura es del canal A: se descarta */
void test_v7_primera_lectura_tras_hueco(void)
{
    static corrida_t c;
    memset(&c, 0, sizeof(c));
    iniciar();
    tara_desconectada(-597672, &c);
    medicion_pa_salida_t s;
    medicion_pa_muestra(&M, -597672, 1900, 0, 0, &s);
    TEST_ASSERT_TRUE(s.muestra_valida);
    medicion_pa_muestra(&M, 8000000, 2600, 0, 0, &s);      /* 700 ms después: canal A, ganancia 128 */
    TEST_ASSERT_TRUE(s.descartada);
    TEST_ASSERT_EQUAL_UINT32(1, M.reinicios_hx);
    medicion_pa_muestra(&M, -597672, 2687, 0, 0, &s);
    TEST_ASSERT_TRUE(s.muestra_valida);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_brazo1_igual_que_v4_y_python);
    RUN_TEST(test_brazo1_bloques_de_presion);
    RUN_TEST(test_brazo2_con_objetivo_160);
    RUN_TEST(test_brazo1_con_tiempos_del_lazo_de_250_hz);
    RUN_TEST(test_sin_tara_no_hay_medicion);
    RUN_TEST(test_lectura_corrupta);
    RUN_TEST(test_aborto_por_comando);
    RUN_TEST(test_no_se_tara_durante_la_medicion);
    RUN_TEST(test_auto_brazo1_por_comando);
    RUN_TEST(test_auto_brazo2_no_llega_a_180);
    RUN_TEST(test_auto_rechazos_de_comenzar);
    RUN_TEST(test_v7_aborto_sin_lecturas_descrito);
    RUN_TEST(test_v7_primera_lectura_tras_hueco);
    return UNITY_END();
}
