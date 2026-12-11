/* Tests del PI de inflado (unidad) — pio test -e native -f test_inflado_pi
 * El lazo cerrado con la planta simulada está en test_neumatica. */
#include <unity.h>
#include <math.h>
#include "inflado_pi.h"

void setUp(void) {}
void tearDown(void) {}

static inflado_pi_config_t cfg(void)
{
    inflado_pi_config_t c = inflado_pi_config_defecto();
    c.kp = 0.1f; c.ki = 0.05f; c.v_rampa = 10.0f; c.e_max = 10.0f; c.p_tope = 185.0f; c.u_min = 0.25f;
    return c;
}

/* Asignación de polos: s² + (a + K·Kp)s + K·Ki = (s + ω)² con ζ = 1 */
static void test_ganancias_por_asignacion_de_polos(void)
{
    float kp, ki;
    const float K = 20.0f, a = 1.0f / 28.0f;                 /* con fuga (sin bloqueo) */
    inflado_pi_ganancias(K, a, 1.0f, 1.0f, &kp, &ki);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, (2.0f - a) / 20.0f, kp);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.05f, ki);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 2.0f, a + K * kp);       /* 2ζω */
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f, K * ki);           /* ω²  */
    /* Los valores por defecto del firmware: integrador (bloqueo cerrado, a = 0), K = 4,3 ESTIMADO,
     * ω = 0,5 rad/s */
    inflado_pi_ganancias(4.3f, 0.0f, 0.5f, 1.0f, &kp, &ki);
    inflado_pi_config_t d = inflado_pi_config_defecto();
    TEST_ASSERT_FLOAT_WITHIN(0.002f, kp, d.kp);
    TEST_ASSERT_FLOAT_WITHIN(0.002f, ki, d.ki);
}

/* La rampa avanza v·Δt con Δt medido; sin Δt confiable (primer paso o hueco) no avanza */
static void test_rampa_con_dt_medido(void)
{
    inflado_pi_t pi;
    inflado_pi_config_t c = cfg();
    inflado_pi_iniciar(&pi, &c);
    inflado_pi_arrancar(&pi, 50.0f, 1000);
    inflado_pi_paso(&pi, 50.0f, 1000);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 50.0f, pi.r);
    inflado_pi_paso(&pi, 50.5f, 1088);                     /* Δt = 88 ms (tick de 4 ms) */
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 50.88f, pi.r);
    inflado_pi_paso(&pi, 51.0f, 1172);                     /* 84 ms */
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 51.72f, pi.r);
    inflado_pi_paso(&pi, 51.0f, 1700);                     /* hueco de 528 ms: no avanza ni integra */
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 51.72f, pi.r);
}

/* Brazalete flojo: la presión no sube. La referencia queda a e_max de p (gobernador), la bomba
 * va a Kp·e_max y la integral NO se carga: cuando la presión empieza a subir no hay sobrepaso */
static void test_gobernador_evita_windup(void)
{
    inflado_pi_t pi;
    inflado_pi_config_t c = cfg();
    inflado_pi_iniciar(&pi, &c);
    inflado_pi_arrancar(&pi, 2.0f, 0);
    float u = 0, integ_2s = -1;
    for (uint32_t t = 0; t <= 20000; t += 87) {
        u = inflado_pi_paso(&pi, 2.0f, t);
        if (t >= 2000 && integ_2s < 0) integ_2s = pi.integ;   /* ya gobernada (r llegó a p + e_max en 1 s) */
    }
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 12.0f, pi.r);          /* p + e_max */
    TEST_ASSERT_TRUE(pi.gobernado);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, integ_2s, pi.integ);   /* integral quieta los 18 s siguientes */
    TEST_ASSERT_TRUE(pi.integ < 0.3f);                     /* solo lo del primer segundo */
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 1.0f, u);              /* Kp·e_max + I ≥ 1: a fondo */
}

/* Integración condicional: saturado arriba con error positivo, la integral no crece */
static void test_anti_windup_en_saturacion(void)
{
    inflado_pi_t pi;
    inflado_pi_config_t c = cfg();
    c.e_max = 1000.0f;                                     /* sin gobernador */
    inflado_pi_iniciar(&pi, &c);
    inflado_pi_arrancar(&pi, 100.0f, 0);
    pi.r = 140.0f;                                         /* error grande: u_lin = 4 */
    for (uint32_t t = 87; t <= 5000; t += 87) inflado_pi_paso(&pi, 100.0f, t);
    TEST_ASSERT_TRUE(pi.saturado);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0f, pi.integ);
    /* Error negativo con u saturada en 0: tampoco se descarga bajo 0 */
    inflado_pi_arrancar(&pi, 100.0f, 0);
    pi.integ = 0.0f;
    for (uint32_t t = 87; t <= 5000; t += 87) { pi.r = 80.0f; inflado_pi_paso(&pi, 100.0f, t); }
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.0f, pi.integ);
}

/* Techo de la referencia: objetivo + 5 */
static void test_tope_de_la_referencia(void)
{
    inflado_pi_t pi;
    inflado_pi_config_t c = cfg();
    inflado_pi_iniciar(&pi, &c);
    inflado_pi_arrancar(&pi, 180.0f, 0);
    for (uint32_t t = 0; t <= 3000; t += 87) inflado_pi_paso(&pi, 183.0f, t);
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 185.0f, pi.r);
}

/* Zona muerta: u = 0 apaga; u > 0 arranca en u_min */
static void test_duty_con_zona_muerta(void)
{
    inflado_pi_config_t c = cfg();
    TEST_ASSERT_EQUAL_UINT8(0, inflado_pi_duty(&c, 0.0f));
    TEST_ASSERT_EQUAL_UINT8(0, inflado_pi_duty(&c, -0.3f));
    TEST_ASSERT_UINT8_WITHIN(1, 64, inflado_pi_duty(&c, 0.001f));     /* 0,25·255 */
    TEST_ASSERT_UINT8_WITHIN(1, 159, inflado_pi_duty(&c, 0.5f));      /* 0,625·255 */
    TEST_ASSERT_EQUAL_UINT8(255, inflado_pi_duty(&c, 1.0f));
    TEST_ASSERT_EQUAL_UINT8(255, inflado_pi_duty(&c, 1.7f));
}

static void test_detenido_no_entrega_nada(void)
{
    inflado_pi_t pi;
    inflado_pi_config_t c = cfg();
    inflado_pi_iniciar(&pi, &c);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, inflado_pi_paso(&pi, 50.0f, 100));
    inflado_pi_arrancar(&pi, 0.0f, 0);
    inflado_pi_paso(&pi, 0.0f, 87);
    inflado_pi_paso(&pi, 0.0f, 174);
    TEST_ASSERT_TRUE(pi.u > 0.0f);
    inflado_pi_detener(&pi);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, inflado_pi_paso(&pi, 0.0f, 261));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_ganancias_por_asignacion_de_polos);
    RUN_TEST(test_rampa_con_dt_medido);
    RUN_TEST(test_gobernador_evita_windup);
    RUN_TEST(test_anti_windup_en_saturacion);
    RUN_TEST(test_tope_de_la_referencia);
    RUN_TEST(test_duty_con_zona_muerta);
    RUN_TEST(test_detenido_no_entrega_nada);
    return UNITY_END();
}
