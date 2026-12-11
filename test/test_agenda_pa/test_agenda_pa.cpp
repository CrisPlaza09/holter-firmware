/* Tests de la medición automática de presión (V12) — pio test -e native -f test_agenda_pa */
#include <unity.h>
#include "agenda_pa.h"

void setUp(void) {}
void tearDown(void) {}

#define MIN 60000u
#define H   (60u * MIN)

static agenda_pa_t A;
static void iniciar(void) { agenda_pa_config_t c = agenda_pa_config_defecto(); agenda_pa_iniciar(&A, &c); }

/* Avanza segundo a segundo hasta `hasta`; devuelve el primer instante con acción != NADA (o 0) */
static uint32_t esperar(uint32_t desde, uint32_t hasta, agenda_accion_t *acc, bool bat_baja = false)
{
    for (uint32_t t = desde; t <= hasta; t += 1000) {
        *acc = agenda_pa_paso(&A, t, false, bat_baja);
        if (*acc != AGENDA_NADA) return t;
    }
    *acc = AGENDA_NADA;
    return 0;
}

void test_desarmada_al_encender(void)
{
    iniciar();
    agenda_accion_t acc;
    TEST_ASSERT_EQUAL_UINT32(0, esperar(0, 3 * H, &acc));
    TEST_ASSERT_EQUAL_UINT32(AGENDA_SIN_PROXIMA, agenda_pa_restante_ms(&A, 5000));
}

void test_la_manual_arma_y_mide_cada_hora(void)
{
    iniciar();
    agenda_pa_inicio(&A, 10 * MIN, AGENDA_MANUAL);
    agenda_pa_fin(&A, 12 * MIN, true);
    TEST_ASSERT_EQUAL_UINT32(H - 5 * MIN, agenda_pa_restante_ms(&A, 15 * MIN));
    agenda_accion_t acc;
    const uint32_t t1 = esperar(12 * MIN, 3 * H, &acc);
    TEST_ASSERT_EQUAL(AGENDA_MEDIR, acc);
    TEST_ASSERT_EQUAL_UINT32(10 * MIN + H, t1);
    agenda_pa_inicio(&A, t1, AGENDA_AUTO);
    agenda_pa_fin(&A, t1 + 90000, true);
    const uint32_t t2 = esperar(t1 + 1000, 4 * H, &acc);
    TEST_ASSERT_EQUAL_UINT32(t1 + H, t2);
    TEST_ASSERT_EQUAL_UINT32(1, A.n_manual);
    TEST_ASSERT_EQUAL_UINT32(1, A.n_auto);
}

void test_una_manual_reinicia_la_cuenta(void)
{
    iniciar();
    agenda_pa_inicio(&A, 0, AGENDA_MANUAL);
    agenda_pa_fin(&A, 90000, true);
    agenda_pa_inicio(&A, 40 * MIN, AGENDA_MANUAL);          /* a los 40 min, otra a mano */
    agenda_pa_fin(&A, 42 * MIN, true);
    agenda_accion_t acc;
    TEST_ASSERT_EQUAL_UINT32(40 * MIN + H, esperar(42 * MIN, 3 * H, &acc));
}

void test_automatica_fallida_reintenta_una_vez(void)
{
    iniciar();
    agenda_pa_inicio(&A, 0, AGENDA_MANUAL);
    agenda_pa_fin(&A, 90000, true);
    agenda_accion_t acc;
    uint32_t t = esperar(90000, 2 * H, &acc);               /* t = 1 h */
    agenda_pa_inicio(&A, t, AGENDA_AUTO);
    agenda_pa_fin(&A, t + 30000, false);                     /* se abortó */
    uint32_t r = esperar(t + 31000, 3 * H, &acc);
    TEST_ASSERT_EQUAL_UINT32(t + 30000 + 5 * MIN, r);       /* reintento a los 5 min */
    agenda_pa_inicio(&A, r, AGENDA_AUTO);
    agenda_pa_fin(&A, r + 30000, false);                     /* falla otra vez: no más reintentos */
    uint32_t s = esperar(r + 31000, 4 * H, &acc);
    TEST_ASSERT_EQUAL_UINT32(t + H, s);                     /* la hora se cuenta desde el primer intento */
    TEST_ASSERT_EQUAL_UINT32(1, A.n_reintentos);
}

void test_manual_fallida_no_reintenta(void)
{
    iniciar();
    agenda_pa_inicio(&A, 0, AGENDA_MANUAL);
    agenda_pa_fin(&A, 30000, false);
    agenda_accion_t acc;
    TEST_ASSERT_EQUAL_UINT32(H, esperar(31000, 2 * H, &acc));
}

void test_bateria_baja_salta_la_medicion(void)
{
    iniciar();
    agenda_pa_inicio(&A, 0, AGENDA_MANUAL);
    agenda_pa_fin(&A, 90000, true);
    agenda_accion_t acc;
    uint32_t t = esperar(90000, 2 * H, &acc, true);
    TEST_ASSERT_EQUAL(AGENDA_SALTAR_BATERIA, acc);
    TEST_ASSERT_EQUAL_UINT32(H, t);
    TEST_ASSERT_EQUAL_UINT32(1, A.n_saltadas);
    TEST_ASSERT_EQUAL_UINT32(2 * H, esperar(t + 1000, 3 * H, &acc));   /* la siguiente, una hora después */
    TEST_ASSERT_EQUAL(AGENDA_MEDIR, acc);
}

void test_espera_si_ya_hay_una_medicion(void)
{
    iniciar();
    agenda_pa_inicio(&A, 0, AGENDA_MANUAL);
    agenda_pa_fin(&A, 90000, true);
    TEST_ASSERT_EQUAL(AGENDA_NADA, agenda_pa_paso(&A, H + 1000, true, false));
    TEST_ASSERT_EQUAL(AGENDA_MEDIR, agenda_pa_paso(&A, H + 2000, false, false));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_desarmada_al_encender);
    RUN_TEST(test_la_manual_arma_y_mide_cada_hora);
    RUN_TEST(test_una_manual_reinicia_la_cuenta);
    RUN_TEST(test_automatica_fallida_reintenta_una_vez);
    RUN_TEST(test_manual_fallida_no_reintenta);
    RUN_TEST(test_bateria_baja_salta_la_medicion);
    RUN_TEST(test_espera_si_ya_hay_una_medicion);
    return UNITY_END();
}
