/* Tests del patrón del vibrador — pio test -e native -f test_vibrador */
#include <unity.h>
#include "vibrador.h"
#include "estado.h"

void setUp(void) {}
void tearDown(void) {}

/* Milisegundos encendido en una ventana de `ms` */
static uint32_t encendido(const vibrador_config_t *c, uint8_t modo, uint8_t prio, bool midiendo, uint32_t ms)
{
    uint32_t on = 0;
    for (uint32_t t = 0; t < ms; t++) on += vibrador_duty(c, modo, prio, midiendo, t) > 0;
    return on;
}

void test_apagado_sin_alarma(void)
{
    vibrador_config_t c = vibrador_config_defecto();
    TEST_ASSERT_EQUAL_UINT32(0, encendido(&c, LED_APAGADO, PRIO_ALTA, false, 5000));
}

void test_parpadeo_300_ms_cada_segundo(void)
{
    vibrador_config_t c = vibrador_config_defecto();
    TEST_ASSERT_EQUAL_UINT32(1500, encendido(&c, LED_PARPADEO, PRIO_MEDIA, false, 5000));
    TEST_ASSERT_EQUAL_UINT8(230, vibrador_duty(&c, LED_PARPADEO, PRIO_MEDIA, false, 100));
    TEST_ASSERT_EQUAL_UINT8(0, vibrador_duty(&c, LED_PARPADEO, PRIO_MEDIA, false, 500));
}

void test_confirmada_se_calla_o_recuerda(void)
{
    vibrador_config_t c = vibrador_config_defecto();
    TEST_ASSERT_EQUAL_UINT32(0, encendido(&c, LED_FIJO, PRIO_MEDIA, false, 60000));
    c.recordatorio_ms = 30000;
    TEST_ASSERT_EQUAL_UINT32(600, encendido(&c, LED_FIJO, PRIO_MEDIA, false, 60000));   /* 2 × 300 ms */
}

/* V9: durante la medición de presión se calla siempre, también con prioridad alta */
void test_inhibido_durante_la_medicion_sin_excepcion(void)
{
    vibrador_config_t c = vibrador_config_defecto();
    TEST_ASSERT_EQUAL_UINT32(0, encendido(&c, LED_PARPADEO, PRIO_MEDIA, true, 5000));
    TEST_ASSERT_EQUAL_UINT32(0, encendido(&c, LED_PARPADEO, PRIO_BAJA, true, 5000));
    TEST_ASSERT_EQUAL_UINT32(0, encendido(&c, LED_PARPADEO, PRIO_ALTA, true, 5000));
    TEST_ASSERT_EQUAL_UINT32(1500, encendido(&c, LED_PARPADEO, PRIO_ALTA, false, 5000));   /* al terminar, vuelve */
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_apagado_sin_alarma);
    RUN_TEST(test_parpadeo_300_ms_cada_segundo);
    RUN_TEST(test_confirmada_se_calla_o_recuerda);
    RUN_TEST(test_inhibido_durante_la_medicion_sin_excepcion);
    return UNITY_END();
}
