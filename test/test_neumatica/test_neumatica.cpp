/* Tests de la secuencia automática (bomba con PI, solenoide de bloqueo del pitutito y solenoide
 * de purga rápida) en lazo cerrado con una planta simulada (lib/brazalete_sim) —
 * pio test -e native -f test_neumatica
 *
 * La planta: motor con zona muerta y τm = 0,15 s; dp/dt = K(p)·w − fugas·p, donde el pitutito
 * (a = 1/28 s, MEDIDO) fuga solo con el bloqueo abierto y la purga rápida solo sin energía; el
 * brazalete flojo al comienzo; el sensor ve además la oscilación cardíaca. Una lectura cada 87 ms,
 * vista en el tick de 4 ms siguiente (como el lazo de 250 Hz). K0 nominal 4,3 mmHg/s (ESTIMADO):
 * se prueba también ×0,7 y ×2 y una zona muerta distinta de la que supone el controlador, porque
 * la bomba real aún no está identificada. */
#include <unity.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "neumatica.h"
#include "brazalete_sim.h"

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    brazalete_sim_config_t b;
    double   K0, u0;              /* atajos: se copian a b */
    uint32_t t_muere_hx;          /* 0: el HX711 no falla */
    uint32_t t_revive_hx;         /* V7: 0 = no vuelve                         */
} planta_cfg_t;

static planta_cfg_t planta_nominal(void)
{
    planta_cfg_t p;
    p.b = brazalete_sim_config_defecto();
    p.K0 = p.b.K0; p.u0 = p.b.u0;
    p.t_muere_hx = 0;
    p.t_revive_hx = 0;
    return p;
}

typedef struct {
    /* resultados */
    bool     objetivo, fin, aborto, rearme_purga, pidio_aborto;
    fp_motivo_t motivo;
    uint32_t t_inicio, t_objetivo, t_fin, t_reposo, t_pidio_aborto, t_muerte;
    double   p_pico;                     /* presión REAL máxima                             */
    double   tasa_60_160;                /* mmHg/s medidos entre 60 y 160 en el inflado      */
    double   err_rms;                    /* r − p real entre 40 y 170                       */
    int      duty_desinflando_max;       /* debe ser 0                                       */
    int      duty_purga_max;
    bool     valvula_ok;                 /* pines coherentes con la fase en todos los ticks  */
    bool     bloqueo_abre_en_objetivo;   /* en DESINFLANDO el bloqueo está sin energía       */
    double   p_mantenida_min;            /* mantener: presión mínima entre 1 y 30 s          */
    int      n_pausas;                   /* V7 */
    uint32_t pausa_ms;
    bool     bomba_en_hueco;
    int      duty_fijo_min, duty_fijo_max;
    int      duty_inflando_min;          /* con el PI activo, sobre 1 s de inflado          */
} corrida_t;

static bool en_hueco_bomba(const neumatica_t *n) { return n->en_pausa; }

static float simular_objetivo = 0.0f;   /* 0: el de fsm_presion_config_auto (180) */

static void simular(const planta_cfg_t *pc, const neumatica_config_t *nc, corrida_t *r)
{
    memset(r, 0, sizeof(*r));
    r->valvula_ok = true;
    r->bloqueo_abre_en_objetivo = true;
    r->duty_fijo_min = 999;
    r->duty_inflando_min = 999;
    fsm_presion_t f;
    fsm_presion_config_t fc = fsm_presion_config_auto();
    if (simular_objetivo > 0) fc.p_objetivo = simular_objetivo;
    fsm_presion_iniciar(&f, &fc);
    neumatica_t n;
    neumatica_iniciar(&n, nc);

    brazalete_sim_config_t bc = pc->b;
    bc.K0 = pc->K0; bc.u0 = pc->u0;
    brazalete_sim_t B;
    brazalete_sim_iniciar(&B, &bc);
    uint8_t duty = 0;
    bool pin_purga = false, pin_bloqueo = false;
    uint32_t prox_hx = 500, t_hx_listo = 0;
    bool hx_pendiente = false;
    double p_tasa0 = -1, t_tasa0 = 0, e2 = 0;
    int n_e = 0;
    bool comenzo = false;

    for (uint32_t t = 0; t < 400000; t++) {
        /* planta, 1 ms */
        brazalete_sim_paso(&B, duty, pin_purga, pin_bloqueo, 0.001);
        const double p = B.p;
        if (p > r->p_pico && comenzo) r->p_pico = p;

        /* HX711: un dato cada 87 ms (si no se murió) */
        const bool vivo = !pc->t_muere_hx || t < pc->t_muere_hx || (pc->t_revive_hx && t >= pc->t_revive_hx);
        if (t >= prox_hx) { prox_hx += 87; if (vivo) { hx_pendiente = true; t_hx_listo = t; } }
        (void)t_hx_listo;
        if (t % 4) continue;                                 /* lazo de 250 Hz */

        if (hx_pendiente) {
            hx_pendiente = false;
            const float pm = (float)brazalete_sim_medida(&B);
            const fp_evento_t ev = fsm_presion_paso(&f, pm, false, t);
            neumatica_muestra(&n, &f, pm, t);
            if (ev == FP_EV_OBJETIVO) { r->objetivo = true; r->t_objetivo = t; }
            if (ev == FP_EV_FIN) { r->fin = true; r->t_fin = t; }
            if (ev == FP_EV_ABORTO) { r->aborto = true; r->motivo = f.motivo; }
            if (n.fase == NEU_INFLANDO && n.pi.activo) {
                if (p >= 40 && p <= 170) { e2 += pow(n.pi.r - p, 2); n_e++; }
                if (p_tasa0 < 0 && p >= 60) { p_tasa0 = p; t_tasa0 = t; }
                if (p_tasa0 >= 0 && r->tasa_60_160 == 0 && p >= 160) r->tasa_60_160 = (p - p_tasa0) / ((t - t_tasa0) / 1000.0);
            }
        }
        if (!comenzo && t >= 1000 && f.estado == FP_REPOSO) {
            TEST_ASSERT_EQUAL(FP_EV_INICIO, fsm_presion_comenzar(&f, (float)p, t));
            comenzo = true;
            r->t_inicio = t;
        }

        neu_salida_t s;
        neumatica_tick(&n, &f, t, &s);
        if (s.pausa_empieza) r->n_pausas++;
        if (s.pausa_termina) r->pausa_ms = s.pausa_ms;
        if (en_hueco_bomba(&n) && s.duty) r->bomba_en_hueco = true;
        if (s.pedir_aborto && !r->pidio_aborto) {
            r->pidio_aborto = true;
            r->t_pidio_aborto = t;
            if (fsm_presion_abortar(&f, FP_MOTIVO_SIN_LECTURAS) == FP_EV_ABORTO) { r->aborto = true; r->motivo = f.motivo; }
            neumatica_tick(&n, &f, t, &s);                 /* como el firmware: se reaplica tras abortar */
        }
        duty = s.duty;
        pin_purga = s.purga;
        pin_bloqueo = s.bloqueo;

        if (s.fase == NEU_DESINFLANDO && duty > r->duty_desinflando_max) r->duty_desinflando_max = duty;
        if (s.fase == NEU_PURGANDO && duty > r->duty_purga_max) r->duty_purga_max = duty;
        /* V12: el objetivo se confirma con 3 lecturas seguidas (lib/fsm_presion); mientras tanto la
         * bomba ya está cortada (p ≥ objetivo en lib/neumatica): esos ticks no cuentan como inflado */
        const bool bajo_objetivo = n.p < f.c.p_objetivo;
        if (s.fase == NEU_INFLANDO && n.pi.activo && bajo_objetivo && t > r->t_inicio + 1000 && duty < r->duty_inflando_min) r->duty_inflando_min = duty;
        if (nc->u_lazo_abierto >= 0 && s.fase == NEU_INFLANDO && n.pi.activo && bajo_objetivo && t > r->t_inicio + 200) {
            if (duty < r->duty_fijo_min) r->duty_fijo_min = duty;
            if (duty > r->duty_fijo_max) r->duty_fijo_max = duty;
        }
        /* NA: purga energizada (cerrada) solo midiendo; bloqueo energizado solo inflando */
        const bool midiendo = fsm_presion_midiendo(&f);
        if (pin_purga != midiendo) r->valvula_ok = false;
        if (pin_bloqueo != (nc->usar_bloqueo && (s.fase == NEU_INFLANDO || (nc->mantener && midiendo)))) r->valvula_ok = false;
        if (nc->mantener && r->objetivo && !r->aborto && t - r->t_objetivo > 1000 && t - r->t_objetivo < 30000) {
            if (p < r->p_mantenida_min || r->p_mantenida_min == 0) r->p_mantenida_min = p;
        }
        if (nc->mantener && r->objetivo && !r->aborto && t - r->t_objetivo >= 30000) {   /* "a" a los 30 s */
            if (fsm_presion_abortar(&f, FP_MOTIVO_COMANDO) == FP_EV_ABORTO) { r->aborto = true; r->motivo = f.motivo; }
        }
        if (s.fase == NEU_DESINFLANDO && pin_bloqueo) r->bloqueo_abre_en_objetivo = false;

        if (comenzo && (r->fin || r->aborto) && s.fase == NEU_REPOSO && !r->t_reposo) { r->t_reposo = t; break; }
    }
    r->err_rms = n_e ? sqrt(e2 / n_e) : 0;
}

static void informar(const char *nombre, const corrida_t *r)
{
    char m[220];
    snprintf(m, sizeof m, "%s: objetivo %s en %.1f s, pico %.1f mmHg, tasa 60-160 %.1f mmHg/s, err rms %.2f, "
             "fin en %.1f s, reposo en %.1f s, aborto %d (motivo %d)", nombre, r->objetivo ? "si" : "no",
             (r->t_objetivo - r->t_inicio) / 1000.0, r->p_pico, r->tasa_60_160, r->err_rms,
             (r->t_fin - r->t_inicio) / 1000.0, (r->t_reposo - r->t_inicio) / 1000.0, r->aborto, r->motivo);
    TEST_MESSAGE(m);
}

/* Medición completa con la planta nominal y la bomba A FONDO (por defecto): corte en 180 sin
 * sobrepaso, bloqueo abierto (pitutito) en todo el desinflado con la bomba apagada, purga rápida
 * al bajar de 30 */
static void test_medicion_automatica_a_fondo(void)
{
    planta_cfg_t pc = planta_nominal();
    neumatica_config_t nc = neumatica_config_defecto();
    TEST_ASSERT_FALSE(nc.usar_pi);
    corrida_t r;
    simular(&pc, &nc, &r);
    informar("a fondo", &r);
    TEST_ASSERT_TRUE(r.objetivo);
    TEST_ASSERT_FALSE(r.aborto);
    TEST_ASSERT_TRUE(r.fin);
    TEST_ASSERT_TRUE((r.t_objetivo - r.t_inicio) < 60000);
    TEST_ASSERT_TRUE(r.p_pico < 182.0);                   /* se corta en la lectura que pasa 180 */
    TEST_ASSERT_EQUAL_INT(255, r.duty_inflando_min);      /* sin PWM: siempre a fondo */
    TEST_ASSERT_EQUAL_INT(0, r.duty_desinflando_max);
    TEST_ASSERT_EQUAL_INT(0, r.duty_purga_max);
    TEST_ASSERT_TRUE(r.valvula_ok);
    TEST_ASSERT_TRUE(r.bloqueo_abre_en_objetivo);
    TEST_ASSERT_UINT32_WITHIN(5000, 50000, r.t_fin - r.t_objetivo);   /* pitutito: τ·ln 6 ≈ 50 s */
    TEST_ASSERT_TRUE(r.t_reposo > r.t_fin && r.t_reposo - r.t_fin < 8000);
}

/* Con -D INFLADO_PI: rampa de 3 mmHg/s, corte en 180 sin sobrepaso */
static void test_medicion_con_pi(void)
{
    planta_cfg_t pc = planta_nominal();
    neumatica_config_t nc = neumatica_config_defecto();
    nc.usar_pi = true;
    corrida_t r;
    simular_objetivo = 180.0f;                    /* la rampa se evalúa entre 60 y 160 */
    simular(&pc, &nc, &r);
    simular_objetivo = 0.0f;
    informar("PI", &r);
    TEST_ASSERT_TRUE(r.objetivo);
    TEST_ASSERT_FALSE(r.aborto);
    TEST_ASSERT_TRUE((r.t_objetivo - r.t_inicio) < 75000);
    TEST_ASSERT_TRUE(r.p_pico < 183.0);
    TEST_ASSERT_FLOAT_WITHIN(0.5, 3.0, r.tasa_60_160);
    TEST_ASSERT_TRUE(r.err_rms < 2.0);
    TEST_ASSERT_EQUAL_INT(0, r.duty_desinflando_max);
    TEST_ASSERT_TRUE(r.valvula_ok);
}

/* PI con la bomba no identificada: K0 ×0,7 y ×2, y zona muerta mayor que la supuesta. Llega sin
 * sobrepaso. Con K0 = 3 la rampa queda al límite: el gobernador acota el error y se llega más tarde */
static void test_pi_robusto_a_la_bomba(void)
{
    const double K0[] = {3.0, 8.6, 4.3};
    const double u0[] = {0.25, 0.25, 0.40};
    for (int i = 0; i < 3; i++) {
        planta_cfg_t pc = planta_nominal();
        pc.K0 = K0[i]; pc.u0 = u0[i];
        neumatica_config_t nc = neumatica_config_defecto();
        nc.usar_pi = true;
        corrida_t r;
        simular_objetivo = 180.0f;
        simular(&pc, &nc, &r);
        simular_objetivo = 0.0f;
        char nombre[40];
        snprintf(nombre, sizeof nombre, "PI K0=%.1f u0=%.2f", K0[i], u0[i]);
        informar(nombre, &r);
        TEST_ASSERT_TRUE(r.objetivo);
        TEST_ASSERT_FALSE(r.aborto);
        TEST_ASSERT_TRUE((r.t_objetivo - r.t_inicio) < 85000);
        TEST_ASSERT_TRUE(r.p_pico < 184.0);
        if (K0[i] >= 4.0) TEST_ASSERT_TRUE(r.err_rms < 2.5);
        else TEST_ASSERT_TRUE(r.err_rms <= nc.pi.e_max + 0.5f);
        TEST_ASSERT_EQUAL_INT(0, r.duty_desinflando_max);
    }
}

/* Fuga (o el bloqueo no cierra): con el pitutito conectado al inflar, la bomba a fondo se estanca
 * en K0/a ≈ 120 mmHg. V12: aborta por el tiempo máximo de INFLADO (120 s; falla de bomba, ALM-3),
 * apaga la bomba y purga (V7.1–V11: sin ese límite, abortaba por el tiempo total de 300 s) */
static void test_fuga_aborta_por_tiempo(void)
{
    planta_cfg_t pc = planta_nominal();
    pc.b.a_fuga = 1.0 / 28.0;
    neumatica_config_t nc = neumatica_config_defecto();
    corrida_t r;
    simular(&pc, &nc, &r);
    informar("fuga", &r);
    TEST_ASSERT_FALSE(r.objetivo);
    TEST_ASSERT_TRUE(r.aborto);
    TEST_ASSERT_EQUAL(FP_MOTIVO_TIEMPO_INFLADO, r.motivo);
    TEST_ASSERT_TRUE(r.p_pico < 125.0);
    TEST_ASSERT_EQUAL_INT(0, r.duty_purga_max);
    TEST_ASSERT_TRUE(r.valvula_ok);
    TEST_ASSERT_TRUE(r.t_reposo > 0);
}

/* Sin la solenoide de bloqueo (SIN_BLOQUEO): el pin nunca se energiza y el pitutito fuga al
 * inflar; con esta bomba no se llega a 180 (es lo que pasaba antes de agregarla) */
static void test_sin_bloqueo(void)
{
    planta_cfg_t pc = planta_nominal();
    neumatica_config_t nc = neumatica_config_defecto();
    nc.usar_bloqueo = false;
    corrida_t r;
    simular(&pc, &nc, &r);
    informar("sin bloqueo", &r);
    TEST_ASSERT_TRUE(r.valvula_ok);                       /* bloqueo siempre sin energía */
    TEST_ASSERT_FALSE(r.objetivo);
    TEST_ASSERT_TRUE(r.p_pico < 125.0);
}

/* El HX711 deja de responder a mitad del inflado: bomba apagada y aborto en ≤ 500 ms + 1 tick */
static void test_sin_lecturas_apaga_y_aborta(void)
{
    planta_cfg_t pc = planta_nominal();
    pc.t_muere_hx = 20000;
    neumatica_config_t nc = neumatica_config_defecto();
    corrida_t r;
    simular(&pc, &nc, &r);
    TEST_ASSERT_TRUE(r.pidio_aborto);
    TEST_ASSERT_TRUE(r.aborto);
    TEST_ASSERT_EQUAL(FP_MOTIVO_SIN_LECTURAS, r.motivo);
    TEST_ASSERT_EQUAL_INT(1, r.n_pausas);                 /* a los 500 ms: pausa */
    TEST_ASSERT_FALSE(r.bomba_en_hueco);                  /* bomba en 0 durante la pausa */
    TEST_ASSERT_TRUE(r.t_pidio_aborto > 20000 - 87 + 3000 && r.t_pidio_aborto <= 20000 + 3000 + 4);   /* aborto a los 3 s */
    { char m[80]; snprintf(m, sizeof m, "pico %.1f, aborto a los %u ms", r.p_pico, (unsigned)r.t_pidio_aborto); TEST_MESSAGE(m); }
    TEST_ASSERT_TRUE(r.p_pico < 80.0);                    /* no siguió inflando a ciegas */
    TEST_ASSERT_TRUE(r.valvula_ok);
    TEST_ASSERT_TRUE(r.t_reposo > 0);                     /* la purga termina por tiempo */
}

/* Mantener (calibración del sensor): llega a 120 con el PI, apaga la bomba y la presión queda
 * quieta con las dos solenoides cerradas hasta abortar; luego purga */
static void test_mantener_para_calibrar(void)
{
    planta_cfg_t pc = planta_nominal();
    pc.b.amp_pulso = 0.0;                                /* manguito sin brazo: sin pulso */
    neumatica_config_t nc = neumatica_config_defecto();
    nc.mantener = true;
    corrida_t r;
    simular_objetivo = 120.0f;
    simular(&pc, &nc, &r);
    simular_objetivo = 0.0f;
    TEST_ASSERT_TRUE(r.objetivo);
    TEST_ASSERT_TRUE(r.valvula_ok);
    TEST_ASSERT_TRUE(r.p_mantenida_min > 119.0);         /* sin fuga: quieta en ~120 */
    TEST_ASSERT_TRUE(r.aborto);
    TEST_ASSERT_TRUE(r.t_reposo > 0);                    /* y después purga */
}

/* V7: el HX711 se calla 1 s (p. ej. se reinicia al arrancar la bomba) y vuelve: la bomba hace una
 * pausa, la medición sigue y termina bien */
static void test_hueco_corto_solo_pausa(void)
{
    planta_cfg_t pc = planta_nominal();
    pc.t_muere_hx = 10000;
    pc.t_revive_hx = 11000;
    neumatica_config_t nc = neumatica_config_defecto();
    corrida_t r;
    simular(&pc, &nc, &r);
    { char m[80]; snprintf(m, sizeof m, "pausa de %u ms, objetivo %s", (unsigned)r.pausa_ms, r.objetivo ? "si" : "no"); TEST_MESSAGE(m); }
    TEST_ASSERT_EQUAL_INT(1, r.n_pausas);
    TEST_ASSERT_UINT32_WITHIN(150, 1000, r.pausa_ms);
    TEST_ASSERT_FALSE(r.bomba_en_hueco);
    TEST_ASSERT_FALSE(r.pidio_aborto);
    TEST_ASSERT_TRUE(r.objetivo);
    TEST_ASSERT_TRUE(r.fin);
    TEST_ASSERT_TRUE(r.valvula_ok);
}

/* Con t_dato_aborto_ms = 0 (SIN_ABORTO_SIN_LECTURAS) un hueco largo no aborta: la bomba espera */
static void test_sin_aborto_por_lecturas(void)
{
    planta_cfg_t pc = planta_nominal();
    pc.t_muere_hx = 10000;
    pc.t_revive_hx = 16000;
    neumatica_config_t nc = neumatica_config_defecto();
    nc.t_dato_aborto_ms = 0;
    corrida_t r;
    simular(&pc, &nc, &r);
    TEST_ASSERT_FALSE(r.pidio_aborto);
    TEST_ASSERT_FALSE(r.bomba_en_hueco);
    TEST_ASSERT_TRUE(r.objetivo);
    TEST_ASSERT_TRUE(r.fin);
}

/* Lazo abierto (identificación): duty fijo, sin la compensación de zona muerta */
static void test_lazo_abierto_para_identificar(void)
{
    planta_cfg_t pc = planta_nominal();
    neumatica_config_t nc = neumatica_config_defecto();
    nc.u_lazo_abierto = 0.9f;
    corrida_t r;
    simular(&pc, &nc, &r);
    TEST_ASSERT_TRUE(r.objetivo);
    TEST_ASSERT_EQUAL_INT(230, r.duty_fijo_min);
    TEST_ASSERT_EQUAL_INT(230, r.duty_fijo_max);
    TEST_ASSERT_EQUAL_INT(0, r.duty_desinflando_max);
    TEST_ASSERT_TRUE(r.valvula_ok);
}

/* Sin medición, nada se mueve: bomba en 0 y válvula en reposo */
/* V12 (ALM-3): si la purga se acaba por tiempo con presión todavía alta, se informa una vez */
static void test_purga_incompleta_es_falla_de_valvula(void)
{
    fsm_presion_config_t fc = fsm_presion_config_auto();
    fsm_presion_t f; fsm_presion_iniciar(&f, &fc);
    neumatica_config_t nc = neumatica_config_defecto();
    neumatica_t n; neumatica_iniciar(&n, &nc);
    neu_salida_t s;
    uint32_t t = 1000;
    fsm_presion_comenzar(&f, 0.0f, t);
    neumatica_muestra(&n, &f, 0.0f, t);
    neumatica_tick(&n, &f, t, &s);
    TEST_ASSERT_EQUAL(NEU_INFLANDO, s.fase);
    fsm_presion_abortar(&f, FP_MOTIVO_COMANDO);
    int avisos = 0;
    for (int k = 0; k < 400; k++) {                      /* 40 s con la presión quieta en 80 mmHg */
        t += 100;
        neumatica_muestra(&n, &f, 80.0f, t);
        neumatica_tick(&n, &f, t, &s);
        if (s.purga_incompleta) { avisos++; TEST_ASSERT_FLOAT_WITHIN(0.1f, 80.0f, s.p_purga); }
    }
    TEST_ASSERT_EQUAL_INT(1, avisos);
    TEST_ASSERT_EQUAL(NEU_REPOSO, s.fase);
}

/* y si la purga vacía bien, no hay aviso */
static void test_purga_normal_sin_falla(void)
{
    fsm_presion_config_t fc = fsm_presion_config_auto();
    fsm_presion_t f; fsm_presion_iniciar(&f, &fc);
    neumatica_config_t nc = neumatica_config_defecto();
    neumatica_t n; neumatica_iniciar(&n, &nc);
    neu_salida_t s;
    uint32_t t = 1000;
    fsm_presion_comenzar(&f, 0.0f, t);
    neumatica_muestra(&n, &f, 0.0f, t);
    neumatica_tick(&n, &f, t, &s);
    fsm_presion_abortar(&f, FP_MOTIVO_COMANDO);
    float p = 80.0f;
    for (int k = 0; k < 400; k++) {
        t += 100; p *= 0.95f;
        neumatica_muestra(&n, &f, p, t);
        neumatica_tick(&n, &f, t, &s);
        TEST_ASSERT_FALSE(s.purga_incompleta);
    }
}

static void test_reposo(void)
{
    fsm_presion_t f;
    fsm_presion_config_t fc = fsm_presion_config_auto();
    fsm_presion_iniciar(&f, &fc);
    neumatica_t n;
    neumatica_config_t nc = neumatica_config_defecto();
    neumatica_iniciar(&n, &nc);
    neu_salida_t s;
    for (uint32_t t = 0; t < 2000; t += 4) {
        if (t % 88 == 0) neumatica_muestra(&n, &f, 0.5f, t);
        neumatica_tick(&n, &f, t, &s);
        TEST_ASSERT_EQUAL_UINT8(0, s.duty);
        TEST_ASSERT_FALSE(s.purga);
        TEST_ASSERT_FALSE(s.bloqueo);
        TEST_ASSERT_FALSE(s.pedir_aborto);
        TEST_ASSERT_EQUAL(NEU_REPOSO, s.fase);
    }
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_medicion_automatica_a_fondo);
    RUN_TEST(test_medicion_con_pi);
    RUN_TEST(test_pi_robusto_a_la_bomba);
    RUN_TEST(test_fuga_aborta_por_tiempo);
    RUN_TEST(test_sin_bloqueo);
    RUN_TEST(test_sin_lecturas_apaga_y_aborta);
    RUN_TEST(test_lazo_abierto_para_identificar);
    RUN_TEST(test_purga_incompleta_es_falla_de_valvula);
    RUN_TEST(test_purga_normal_sin_falla);
    RUN_TEST(test_mantener_para_calibrar);
    RUN_TEST(test_hueco_corto_solo_pausa);
    RUN_TEST(test_sin_aborto_por_lecturas);
    RUN_TEST(test_reposo);
    return UNITY_END();
}
