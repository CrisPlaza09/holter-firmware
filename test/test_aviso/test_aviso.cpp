/* Tests del LED de alarma (V12) — pio test -e native -f test_aviso */
#include <unity.h>
#include "aviso.h"
#include "estado.h"

void setUp(void) {}
void tearDown(void) {}

static uint32_t encendido_ms(const aviso_config_t *c, uint8_t modo, uint32_t ms)
{
    uint32_t on = 0;
    for (uint32_t t = 0; t < ms; t++) on += aviso_encendido(c, modo, t) ? 1 : 0;
    return on;
}

void test_apagado_sin_alarma_y_con_todas_confirmadas(void)
{
    aviso_config_t c = aviso_config_defecto();
    TEST_ASSERT_EQUAL_UINT32(0, encendido_ms(&c, LED_APAGADO, 10000));
    TEST_ASSERT_EQUAL_UINT32(0, encendido_ms(&c, LED_FIJO, 10000));      /* confirmar = apagar */
}

void test_doble_destello_cada_2_s(void)
{
    aviso_config_t c = aviso_config_defecto();
    TEST_ASSERT_EQUAL_UINT32(5 * 300, encendido_ms(&c, LED_PARPADEO, 10000));   /* 2 × 150 ms por ciclo */
    TEST_ASSERT_TRUE(aviso_encendido(&c, LED_PARPADEO, 0));       /* pip   */
    TEST_ASSERT_TRUE(aviso_encendido(&c, LED_PARPADEO, 149));
    TEST_ASSERT_FALSE(aviso_encendido(&c, LED_PARPADEO, 150));    /* nada  */
    TEST_ASSERT_FALSE(aviso_encendido(&c, LED_PARPADEO, 299));
    TEST_ASSERT_TRUE(aviso_encendido(&c, LED_PARPADEO, 300));     /* pip   */
    TEST_ASSERT_TRUE(aviso_encendido(&c, LED_PARPADEO, 449));
    TEST_ASSERT_FALSE(aviso_encendido(&c, LED_PARPADEO, 450));    /* hasta 2 s */
    TEST_ASSERT_FALSE(aviso_encendido(&c, LED_PARPADEO, 1999));
    TEST_ASSERT_TRUE(aviso_encendido(&c, LED_PARPADEO, 2000));    /* se repite */
}

/* Hay exactamente dos flancos de subida por período */
void test_dos_pulsos_por_periodo(void)
{
    aviso_config_t c = aviso_config_defecto();
    int subidas = 0;
    bool antes = false;
    for (uint32_t t = 0; t < 2000; t++) {
        const bool e = aviso_encendido(&c, LED_PARPADEO, t);
        if (e && !antes) subidas++;
        antes = e;
    }
    TEST_ASSERT_EQUAL_INT(2, subidas);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_apagado_sin_alarma_y_con_todas_confirmadas);
    RUN_TEST(test_doble_destello_cada_2_s);
    RUN_TEST(test_dos_pulsos_por_periodo);
    return UNITY_END();
}
