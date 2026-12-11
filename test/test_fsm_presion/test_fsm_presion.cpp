/* Tests de la FSM de medición manual — pio test -e native -f test_fsm_presion */
#include <unity.h>
#include <string.h>
#include "fsm_presion.h"

void setUp(void) {}
void tearDown(void) {}

/* Banco: muestras a ~11,5 Hz (87 ms) y conteo de eventos */
typedef struct {
    fsm_presion_t f;
    uint32_t t;
    int n_ev[7];
    fp_evento_t ultimo;
} banco_t;

static void iniciar(banco_t *b)
{
    fsm_presion_config_t c = fsm_presion_config_defecto();
    fsm_presion_iniciar(&b->f, &c);
    b->t = 1000;
    for (int i = 0; i < 7; i++) b->n_ev[i] = 0;
    b->ultimo = FP_EV_NINGUNO;
}

static fp_evento_t muestra(banco_t *b, float p, bool sat = false)
{
    b->t += 87;
    fp_evento_t e = fsm_presion_paso(&b->f, p, sat, b->t);
    b->n_ev[e]++;
    if (e != FP_EV_NINGUNO) b->ultimo = e;
    return e;
}

/* Rampa lineal de p0 a p1 en `seg` segundos */
static void rampa(banco_t *b, float p0, float p1, float seg)
{
    int n = (int)(seg * 11.5f);
    for (int i = 1; i <= n; i++) muestra(b, p0 + (p1 - p0) * i / n);
}

/* Inflado manual: apretones de +15 mmHg con 1 s de purga (−3 mmHg) entre medio */
static void inflar_con_pera(banco_t *b, float p0, float p1)
{
    float p = p0;
    while (p < p1) {
        rampa(b, p, p + 15.0f, 0.4f); p += 15.0f;
        rampa(b, p, p - 3.0f, 1.0f);  p -= 3.0f;
    }
}

/* 160 exacto cuenta como alcanzado; 159 no. V12: con 3 lecturas seguidas */
static void test_umbral_del_objetivo(void)
{
    banco_t b; iniciar(&b);
    inflar_con_pera(&b, 0, 150);
    rampa(&b, 150, 159, 2);
    TEST_ASSERT_FALSE(b.f.objetivo);
    rampa(&b, 159, 160, 0.2f);
    rampa(&b, 160, 160, 0.3f);                       /* se mantiene en 160 */
    TEST_ASSERT_TRUE(b.f.objetivo);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_OBJETIVO]);
}

static void test_medicion_completa(void)
{
    banco_t b; iniciar(&b);
    rampa(&b, 0, 5, 2);                      /* reposo con la manguera conectada */
    TEST_ASSERT_EQUAL(FP_REPOSO, b.f.estado);
    inflar_con_pera(&b, 5, 185);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_INICIO]);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_OBJETIVO]);
    TEST_ASSERT_TRUE(b.f.objetivo);
    rampa(&b, 185, 25, 50);                  /* desinflado a ~3 mmHg/s */
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_DESINFLADO]);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_FIN]);
    TEST_ASSERT_EQUAL(0, b.n_ev[FP_EV_ABORTO]);
    TEST_ASSERT_EQUAL(FP_LISTA, b.f.estado);
}

/* Los apretones de la pera (purga de 3 mmHg entre ellos) no cuentan como desinflado */
static void test_pausas_de_la_pera_no_terminan_el_inflado(void)
{
    banco_t b; iniciar(&b);
    inflar_con_pera(&b, 0, 140);
    TEST_ASSERT_EQUAL(FP_INFLANDO, b.f.estado);
    TEST_ASSERT_EQUAL(0, b.n_ev[FP_EV_DESINFLADO]);
    TEST_ASSERT_EQUAL(0, b.n_ev[FP_EV_ABORTO]);
}

static void test_inflado_insuficiente(void)
{
    banco_t b; iniciar(&b);
    inflar_con_pera(&b, 0, 130);             /* no llega a 160 y suelta */
    rampa(&b, 130, 100, 10);
    TEST_ASSERT_EQUAL(FP_ABORTADA, b.f.estado);
    TEST_ASSERT_EQUAL(FP_MOTIVO_INFLADO_INSUFICIENTE, b.f.motivo);
    TEST_ASSERT_EQUAL(0, b.n_ev[FP_EV_FIN]);
}

static void test_sobrepresion_y_saturacion(void)
{
    banco_t b; iniciar(&b);
    inflar_con_pera(&b, 0, 240);
    rampa(&b, 240, 255, 2);
    TEST_ASSERT_EQUAL(FP_ABORTADA, b.f.estado);
    TEST_ASSERT_EQUAL(FP_MOTIVO_SOBREPRESION, b.f.motivo);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_ABORTO]);  /* no se repite mientras siga alta */

    banco_t s; iniciar(&s);
    inflar_con_pera(&s, 0, 100);
    muestra(&s, 100, true);
    TEST_ASSERT_EQUAL(FP_MOTIVO_SOBREPRESION, s.f.motivo);
}

static void test_tiempo_maximo(void)
{
    banco_t b; iniciar(&b);
    inflar_con_pera(&b, 0, 185);
    rampa(&b, 185, 150, 200);                /* desinflado demasiado lento */
    TEST_ASSERT_EQUAL(FP_ABORTADA, b.f.estado);
    TEST_ASSERT_EQUAL(FP_MOTIVO_TIEMPO, b.f.motivo);
}

/* Al terminar con el brazalete a 25 mmHg no se dispara otra medición hasta bajar de 10 */
static void test_rearme_con_histeresis(void)
{
    banco_t b; iniciar(&b);
    inflar_con_pera(&b, 0, 185);
    rampa(&b, 185, 25, 50);
    TEST_ASSERT_EQUAL(FP_LISTA, b.f.estado);
    rampa(&b, 25, 25, 3);
    TEST_ASSERT_EQUAL(FP_LISTA, b.f.estado);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_INICIO]);
    rampa(&b, 25, 5, 3);
    TEST_ASSERT_EQUAL(FP_REPOSO, b.f.estado);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_REARME]);
    inflar_con_pera(&b, 5, 60);
    TEST_ASSERT_EQUAL(2, b.n_ev[FP_EV_INICIO]);
}

/* Un pico aislado sobre p_inicio (golpe a la manguera) no inicia la medición */
static void test_inicio_requiere_confirmacion(void)
{
    banco_t b; iniciar(&b);
    muestra(&b, 2); muestra(&b, 25); muestra(&b, 2); muestra(&b, 25); muestra(&b, 25);
    TEST_ASSERT_EQUAL(FP_REPOSO, b.f.estado);
    muestra(&b, 25);
    TEST_ASSERT_EQUAL(FP_INFLANDO, b.f.estado);
}

static void test_aborto_externo(void)
{
    banco_t b; iniciar(&b);
    TEST_ASSERT_EQUAL(FP_EV_NINGUNO, fsm_presion_abortar(&b.f, FP_MOTIVO_EXTERNO));
    inflar_con_pera(&b, 0, 60);
    TEST_ASSERT_EQUAL(FP_EV_ABORTO, fsm_presion_abortar(&b.f, FP_MOTIVO_EXTERNO));
    TEST_ASSERT_EQUAL(FP_MOTIVO_EXTERNO, b.f.motivo);
}

static void test_traduccion_al_contrato(void)
{
    resultado_presion_t r;
    fsm_presion_resultado_aborto(FP_MOTIVO_SOBREPRESION, 72.0f, &r);
    TEST_ASSERT_EQUAL(PRES_ERR_SOBREPRESION, r.codigo);
    TEST_ASSERT_EQUAL(720, r.fc_x10);
    TEST_ASSERT_EQUAL(0, r.sis_x10);
    fsm_presion_resultado_aborto(FP_MOTIVO_TIEMPO, 0, &r);
    TEST_ASSERT_EQUAL(PRES_ERR_TIMEOUT_INFLADO, r.codigo);
    fsm_presion_resultado_aborto(FP_MOTIVO_INFLADO_INSUFICIENTE, 0, &r);
    TEST_ASSERT_EQUAL(PRES_ERR_INFLADO_INSUFICIENTE, r.codigo);
    fsm_presion_resultado_aborto(FP_MOTIVO_EXTERNO, 0, &r);
    TEST_ASSERT_EQUAL(PRES_ABORTADA, r.codigo);

    osc_resultado_t o;
    memset(&o, 0, sizeof(o));
    o.codigo = OSC_OK; o.pas = 123.2f; o.pad = 70.8f; o.pam = 87.8f; o.pulso_lpm = 71.1f; o.n_validos = 61;
    fsm_presion_resultado_osc(&o, 0, &r);
    TEST_ASSERT_EQUAL(PRES_OK, r.codigo);
    TEST_ASSERT_EQUAL(1232, r.sis_x10);
    TEST_ASSERT_EQUAL(708, r.dia_x10);
    TEST_ASSERT_EQUAL(711, r.fc_x10);                 /* sin FC del ECG: el pulso oscilométrico */
    o.codigo = OSC_ERR_SIN_CRUCE_PAS;
    fsm_presion_resultado_osc(&o, 75.0f, &r);
    TEST_ASSERT_EQUAL(PRES_ERR_INFLADO_INSUFICIENTE, r.codigo);
    TEST_ASSERT_EQUAL(0, r.sis_x10);
    TEST_ASSERT_EQUAL(750, r.fc_x10);
}

static void test_fase_para_vivo(void)
{
    banco_t b; iniciar(&b);
    TEST_ASSERT_EQUAL(FASE_PRES_NINGUNA, fsm_presion_fase(&b.f));
    inflar_con_pera(&b, 0, 100);
    TEST_ASSERT_EQUAL(FASE_PRES_INFLANDO, fsm_presion_fase(&b.f));
    inflar_con_pera(&b, 100, 165);
    rampa(&b, 165, 120, 10);
    TEST_ASSERT_EQUAL(FASE_PRES_DESINFLANDO, fsm_presion_fase(&b.f));
    rampa(&b, 120, 20, 30);
    TEST_ASSERT_EQUAL(FASE_PRES_NINGUNA, fsm_presion_fase(&b.f));
}

/* ------------------------------------------------------------ V6: modo automático */

static void iniciar_auto(banco_t *b)
{
    fsm_presion_config_t c = fsm_presion_config_auto();
    fsm_presion_iniciar(&b->f, &c);
    b->t = 1000;
    for (int i = 0; i < 7; i++) b->n_ev[i] = 0;
    b->ultimo = FP_EV_NINGUNO;
}

/* En automático la pera (o cualquier subida) no inicia una medición: solo el comando */
static void test_auto_no_arranca_por_umbral(void)
{
    banco_t b; iniciar_auto(&b);
    rampa(&b, 0, 100, 5);
    TEST_ASSERT_EQUAL(FP_REPOSO, b.f.estado);
    TEST_ASSERT_EQUAL(0, b.n_ev[FP_EV_INICIO]);
}

static void test_auto_comenzar(void)
{
    banco_t b; iniciar_auto(&b);
    TEST_ASSERT_EQUAL(FP_EV_NINGUNO, fsm_presion_comenzar(&b.f, 25.0f, b.t));   /* brazalete con aire */
    TEST_ASSERT_EQUAL(FP_EV_INICIO, fsm_presion_comenzar(&b.f, 1.0f, b.t));
    TEST_ASSERT_EQUAL(FP_INFLANDO, b.f.estado);
    TEST_ASSERT_EQUAL(FP_EV_NINGUNO, fsm_presion_comenzar(&b.f, 1.0f, b.t));    /* ya midiendo */
    rampa(&b, 1, 159, 50);
    TEST_ASSERT_FALSE(b.f.objetivo);
    rampa(&b, 159, 160.5f, 0.2f);
    rampa(&b, 160.5f, 160.5f, 0.3f);                                            /* V12: 3 lecturas seguidas */
    TEST_ASSERT_TRUE(b.f.objetivo);                                             /* objetivo 160 (V7.2) */
    rampa(&b, 160, 29, 50);
    TEST_ASSERT_EQUAL(FP_LISTA, b.f.estado);
    TEST_ASSERT_EQUAL(1, b.n_ev[FP_EV_FIN]);
    TEST_ASSERT_EQUAL(FP_EV_NINGUNO, fsm_presion_comenzar(&b.f, 1.0f, b.t));    /* sin rearmar */
    rampa(&b, 29, 5, 3);
    TEST_ASSERT_EQUAL(FP_REPOSO, b.f.estado);
    TEST_ASSERT_EQUAL(FP_EV_INICIO, fsm_presion_comenzar(&b.f, 5.0f, b.t));
}

/* V7.1–V11: sin límite de tiempo de inflado. V12: el límite vuelve (120 s, falla de bomba); este
 * test lo quita para comprobar que el tiempo TOTAL (300 s) sigue protegiendo */
static void test_auto_tiempo_maximo_de_inflado(void)
{
    banco_t b; iniciar_auto(&b);
    TEST_ASSERT_EQUAL_UINT32(120000, b.f.c.t_max_inflado_ms);
    b.f.c.t_max_inflado_ms = 0;
    TEST_ASSERT_EQUAL_UINT32(300000, b.f.c.t_max_ms);
    fsm_presion_comenzar(&b.f, 0.0f, b.t);
    rampa(&b, 0, 150, 40);
    rampa(&b, 150, 155, 200);                      /* 240 s inflando: antes abortaba a los 90 */
    TEST_ASSERT_EQUAL(FP_INFLANDO, b.f.estado);
    rampa(&b, 155, 156, 61);
    TEST_ASSERT_EQUAL(FP_ABORTADA, b.f.estado);
    TEST_ASSERT_EQUAL(FP_MOTIVO_TIEMPO, b.f.motivo);
    resultado_presion_t r;
    fsm_presion_resultado_aborto(b.f.motivo, 0, &r);
    TEST_ASSERT_EQUAL(PRES_ERR_TIMEOUT_INFLADO, r.codigo);
}

/* El modo manual no cambia: sin límite de inflado propio y arranque por umbral */
static void test_manual_sin_cambios(void)
{
    fsm_presion_config_t c = fsm_presion_config_defecto();
    TEST_ASSERT_FALSE(c.inicio_por_comando);
    TEST_ASSERT_EQUAL_UINT32(0, c.t_max_inflado_ms);
    TEST_ASSERT_EQUAL_FLOAT(160.0f, c.p_objetivo);
}

/* V7: el aborto guarda en qué estado estaba y la presión, y el motivo va al contrato */
static void test_v7_detalle_del_aborto(void)
{
    banco_t b; iniciar_auto(&b);
    fsm_presion_comenzar(&b.f, 0.0f, b.t);
    rampa(&b, 0, 95, 30);
    TEST_ASSERT_EQUAL(FP_EV_ABORTO, fsm_presion_abortar(&b.f, FP_MOTIVO_SIN_LECTURAS));
    TEST_ASSERT_EQUAL(FP_INFLANDO, b.f.estado_al_abortar);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 95.0f, b.f.p_al_abortar);
    resultado_presion_t r;
    fsm_presion_resultado_aborto(b.f.motivo, 0, &r);
    TEST_ASSERT_EQUAL(PRES_ABORTADA, r.codigo);
    TEST_ASSERT_EQUAL(FP_MOTIVO_SIN_LECTURAS, r.motivo);
    fsm_presion_resultado_aborto(FP_MOTIVO_TIEMPO_INFLADO, 0, &r);
    TEST_ASSERT_EQUAL(PRES_ERR_TIMEOUT_INFLADO, r.codigo);
    TEST_ASSERT_EQUAL(FP_MOTIVO_TIEMPO_INFLADO, r.motivo);
    for (int m = FP_MOTIVO_NINGUNO; m <= FP_MOTIVO_BUFFER_LLENO; m++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", fsm_presion_motivo_nombre((fp_motivo_t)m)));
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", fsm_presion_motivo_texto((fp_motivo_t)m)));
    }
    /* Una medición válida no lleva motivo */
    osc_resultado_t o; memset(&o, 0, sizeof o); o.codigo = OSC_OK;
    fsm_presion_resultado_osc(&o, 70, &r);
    TEST_ASSERT_EQUAL(0, r.motivo);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_umbral_del_objetivo);
    RUN_TEST(test_medicion_completa);
    RUN_TEST(test_pausas_de_la_pera_no_terminan_el_inflado);
    RUN_TEST(test_inflado_insuficiente);
    RUN_TEST(test_sobrepresion_y_saturacion);
    RUN_TEST(test_tiempo_maximo);
    RUN_TEST(test_rearme_con_histeresis);
    RUN_TEST(test_inicio_requiere_confirmacion);
    RUN_TEST(test_aborto_externo);
    RUN_TEST(test_traduccion_al_contrato);
    RUN_TEST(test_fase_para_vivo);
    RUN_TEST(test_auto_no_arranca_por_umbral);
    RUN_TEST(test_auto_comenzar);
    RUN_TEST(test_auto_tiempo_maximo_de_inflado);
    RUN_TEST(test_manual_sin_cambios);
    RUN_TEST(test_v7_detalle_del_aborto);
    return UNITY_END();
}
