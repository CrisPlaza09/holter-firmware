/* Tests del estimador de FC — pio test -e native -f test_fc */
#include <unity.h>
#include "fc.h"

void setUp(void) {}
void tearDown(void) {}

void test_ritmo_regular_exacto(void)
{
    fc_estado_t f; fc_iniciar(&f);
    for (int i = 0; i < 10; i++) fc_agregar_latido(&f, 1000 + i * 200);   /* 200 muestras = 0,8 s = 75 lpm */
    fc_resultado_t r = fc_calcular(&f, 1000 + 9 * 200 + 10);
    TEST_ASSERT_TRUE(r.valida);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 75.0f, r.fc_lpm);
}

void test_cuantizacion_telescopica(void)
{
    /* 150 lpm = 100 muestras; R con error alternado de ±1 muestra (±4 ms) */
    fc_estado_t f; fc_iniciar(&f);
    for (int i = 0; i < 12; i++) fc_agregar_latido(&f, 1000 + i * 100 + ((i % 2) ? 1 : -1));
    fc_resultado_t r = fc_calcular(&f, 1000 + 11 * 100 + 5);
    TEST_ASSERT_TRUE(r.valida);
    TEST_ASSERT_FLOAT_WITHIN(2.0f, 150.0f, r.fc_lpm);
}

void test_latido_extra_rechazado(void)
{
    fc_estado_t f; fc_iniciar(&f);
    uint32_t t = 1000;
    for (int i = 0; i < 10; i++) {
        fc_agregar_latido(&f, t);
        if (i == 5) fc_agregar_latido(&f, t + 60);   /* falsa detección (onda T) */
        t += 200;
    }
    fc_resultado_t r = fc_calcular(&f, t - 190);
    TEST_ASSERT_TRUE(r.valida);
    TEST_ASSERT_TRUE(r.n_rr_rechazados >= 2);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 75.0f, r.fc_lpm);
}

void test_sin_latidos_recientes_invalida(void)
{
    fc_estado_t f; fc_iniciar(&f);
    for (int i = 0; i < 10; i++) fc_agregar_latido(&f, 1000 + i * 200);
    fc_resultado_t r = fc_calcular(&f, 1000 + 9 * 200 + 800);   /* > 3 s sin latidos */
    TEST_ASSERT_FALSE(r.valida);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_ritmo_regular_exacto);
    RUN_TEST(test_cuantizacion_telescopica);
    RUN_TEST(test_latido_extra_rechazado);
    RUN_TEST(test_sin_latidos_recientes_invalida);
    return UNITY_END();
}
