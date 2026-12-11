/* Tests del estimador de batería — pio test -e native -f test_bateria */
#include <unity.h>
#include "bateria.h"

void setUp(void) {}
void tearDown(void) {}

static bateria_t B;

static void iniciar(void)
{
    bateria_config_t c = bateria_config_defecto();
    bateria_iniciar(&B, &c);
}

/* mV en el pin para una tensión de batería dada, con el divisor ideal (÷5) */
static uint16_t pin(float vbat) { return (uint16_t)(vbat * 1000.0f / 5.0f + 0.5f); }

void test_tabla_igual_a_la_del_companero(void)
{
    TEST_ASSERT_EQUAL_FLOAT(100.0f, bateria_porcentaje_li2s(8.40f));
    TEST_ASSERT_EQUAL_FLOAT(95.0f, bateria_porcentaje_li2s(8.30f));
    TEST_ASSERT_EQUAL_FLOAT(45.0f, bateria_porcentaje_li2s(7.45f));
    TEST_ASSERT_EQUAL_FLOAT(15.0f, bateria_porcentaje_li2s(7.00f));
    TEST_ASSERT_EQUAL_FLOAT(5.0f, bateria_porcentaje_li2s(6.60f));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 2.5f, bateria_porcentaje_li2s(6.30f));   /* interpolación */
    TEST_ASSERT_EQUAL_FLOAT(0.0f, bateria_porcentaje_li2s(5.90f));
}

void test_sin_lecturas_o_sin_bateria(void)
{
    iniciar();
    TEST_ASSERT_EQUAL_UINT8(BATERIA_SOC_SIN_MEDICION, bateria_soc(&B));
    TEST_ASSERT_EQUAL_INT(BAT_DESCONOCIDA, bateria_estado(&B));
    for (int i = 0; i < 25; i++) bateria_agregar(&B, 40, false);   /* pin flotando: 0,2 V */
    TEST_ASSERT_EQUAL_UINT8(BATERIA_SOC_SIN_MEDICION, bateria_soc(&B));
    TEST_ASSERT_EQUAL_INT(BAT_DESCONOCIDA, bateria_estado(&B));
}

void test_promedio_movil(void)
{
    iniciar();
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(8.0f), false);
    TEST_ASSERT_UINT16_WITHIN(3, 8000, bateria_tension_mv(&B));
    TEST_ASSERT_EQUAL_UINT8(90, bateria_soc(&B));
    for (int i = 0; i < 10; i++) bateria_agregar(&B, pin(7.0f), false);   /* la mitad de la ventana */
    TEST_ASSERT_UINT16_WITHIN(3, 7500, bateria_tension_mv(&B));
    for (int i = 0; i < 10; i++) bateria_agregar(&B, pin(7.0f), false);
    TEST_ASSERT_UINT16_WITHIN(3, 7000, bateria_tension_mv(&B));
}

/* Un pico de ruido de 100 mV en una lectura mueve el promedio 5 mV, no el % */
void test_ruido_no_hace_saltar_el_porcentaje(void)
{
    iniciar();
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(7.70f), false);
    uint8_t soc = bateria_soc(&B);
    bateria_agregar(&B, pin(7.50f), false);
    TEST_ASSERT_EQUAL_UINT8(soc, bateria_soc(&B));
}

void test_congelar_con_carga(void)
{
    iniciar();
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(7.8f), false);
    for (int i = 0; i < 30; i++) bateria_agregar(&B, pin(6.5f), true);    /* bomba: caída bajo carga */
    TEST_ASSERT_UINT16_WITHIN(3, 7800, bateria_tension_mv(&B));
    TEST_ASSERT_EQUAL_UINT32(30, B.congeladas);
    TEST_ASSERT_EQUAL_INT(BAT_NORMAL, bateria_estado(&B));
}

void test_bateria_baja_con_histeresis(void)
{
    iniciar();
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(7.10f), false);
    TEST_ASSERT_EQUAL_INT(BAT_NORMAL, bateria_estado(&B));
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(6.95f), false);
    TEST_ASSERT_EQUAL_INT(BAT_BAJA, bateria_estado(&B));
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(7.10f), false);   /* entre 7,0 y 7,2: sigue baja */
    TEST_ASSERT_EQUAL_INT(BAT_BAJA, bateria_estado(&B));
    for (int i = 0; i < 20; i++) bateria_agregar(&B, pin(7.30f), false);   /* sobre 7,2: se levanta */
    TEST_ASSERT_EQUAL_INT(BAT_NORMAL, bateria_estado(&B));
}

void test_calibracion_dos_puntos(void)
{
    bateria_config_t c = bateria_config_defecto();
    /* ADC que lee 3 % bajo y con 20 mV de offset: el pin marca 0,97·V/5 − 20 */
    const float p1 = 0.97f * 6500.0f / 5.0f - 20.0f, p2 = 0.97f * 8300.0f / 5.0f - 20.0f;
    TEST_ASSERT_TRUE(bateria_calibrar_2p(&c, p1, 6500.0f, p2, 8300.0f));
    bateria_iniciar(&B, &c);
    const float p_med = 0.97f * 7400.0f / 5.0f - 20.0f;
    for (int i = 0; i < 20; i++) bateria_agregar(&B, (uint16_t)(p_med + 0.5f), false);
    TEST_ASSERT_UINT16_WITHIN(5, 7400, bateria_tension_mv(&B));             /* ±0,005 V */
    TEST_ASSERT_FALSE(bateria_calibrar_2p(&c, 1500.0f, 7500.0f, 1510.0f, 7550.0f));   /* muy cerca */
}

/* V12: crítica bajo 6,4 V; bajo 5,0 V la lectura no es creíble (desconocida) */
void test_v12_bateria_critica(void)
{
    bateria_config_t c = bateria_config_defecto();
    bateria_t b;
    bateria_iniciar(&b, &c);
    TEST_ASSERT_EQUAL_UINT8(0, bateria_critica(&b));                 /* sin lecturas */
    for (int i = 0; i < 25; i++) bateria_agregar(&b, 1500, false);   /* 7,5 V */
    TEST_ASSERT_EQUAL_UINT8(1, bateria_critica(&b));
    bateria_iniciar(&b, &c);
    for (int i = 0; i < 25; i++) bateria_agregar(&b, 1260, false);   /* 6,3 V */
    TEST_ASSERT_EQUAL_UINT8(2, bateria_critica(&b));
    bateria_iniciar(&b, &c);
    for (int i = 0; i < 25; i++) bateria_agregar(&b, 700, false);    /* 3,5 V: lectura mala */
    TEST_ASSERT_EQUAL_UINT8(0, bateria_critica(&b));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_tabla_igual_a_la_del_companero);
    RUN_TEST(test_sin_lecturas_o_sin_bateria);
    RUN_TEST(test_promedio_movil);
    RUN_TEST(test_ruido_no_hace_saltar_el_porcentaje);
    RUN_TEST(test_congelar_con_carga);
    RUN_TEST(test_bateria_baja_con_histeresis);
    RUN_TEST(test_calibracion_dos_puntos);
    RUN_TEST(test_v12_bateria_critica);
    return UNITY_END();
}
