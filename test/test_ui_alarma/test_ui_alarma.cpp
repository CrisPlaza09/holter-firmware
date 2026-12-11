/* Tests del contenido de la OLED — pio test -e native -f test_ui_alarma */
#include <unity.h>
#include <string.h>
#include "ui_alarma.h"
#include "contratos.h"

void setUp(void) {}
void tearDown(void) {}

static ui_alarma_entrada_t entrada(uint8_t estado, uint8_t codigo, uint8_t prio, bool conf, uint8_t n, int32_t v)
{
    ui_alarma_entrada_t e;
    e.estado_fsm = estado; e.codigo = codigo; e.prioridad = prio;
    e.confirmada = conf; e.n_activas = n; e.valor = v;
    return e;
}

void test_apagada_fuera_de_alarma(void)
{
    ui_alarma_pantalla_t p;
    ui_alarma_entrada_t e = entrada(EST_ADQ_ECG, UI_SIN_ALARMA, 0, false, 0, 0);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_FALSE(p.encendida);
    e = entrada(EST_MED_PRESION, UI_SIN_ALARMA, 0, false, 0, 0);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_FALSE(p.encendida);
}

/* V9: la pantalla depende de las alarmas, no del estado (ya no existe EST_ALARMA como estado) */
void test_v9_encendida_en_cualquier_estado(void)
{
    ui_alarma_pantalla_t p;
    ui_alarma_entrada_t e = entrada(EST_ADQ_ECG, AL_CAIDA_PRESION, PRIO_MEDIA, false, 1, 0);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_TRUE(p.encendida);
    TEST_ASSERT_EQUAL_STRING("CAIDA PA", p.l2);
    e = entrada(EST_MED_PRESION, AL_ALMACENAMIENTO, PRIO_MEDIA, true, 1, 0);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_TRUE(p.encendida);
    TEST_ASSERT_EQUAL_STRING("MICROSD", p.l2);
}

void test_fc_alta_con_valor(void)
{
    ui_alarma_pantalla_t p;
    ui_alarma_entrada_t e = entrada(EST_ALARMA, AL_FC_ALTA, PRIO_MEDIA, false, 1, 1354);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_TRUE(p.encendida);
    TEST_ASSERT_EQUAL_STRING("FC ALTA", p.l2);
    TEST_ASSERT_EQUAL_STRING("ALARMA MEDIA 135 lpm", p.l1);
    TEST_ASSERT_EQUAL_STRING("sin confirmar", p.l3);
}

void test_varias_y_confirmada(void)
{
    ui_alarma_pantalla_t p;
    ui_alarma_entrada_t e = entrada(EST_ALARMA, AL_PAUSA, PRIO_ALTA, true, 3, 3400);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_EQUAL_STRING("PAUSA", p.l2);
    TEST_ASSERT_EQUAL_STRING("ALARMA ALTA 3.4 s", p.l1);
    TEST_ASSERT_EQUAL_STRING("confirmada  +2", p.l3);
}

void test_textos_caben_y_son_ascii(void)
{
    for (uint8_t c = 0; c <= AL_PAUSA; c++) {
        const char *n = ui_alarma_nombre_corto(c);
        TEST_ASSERT_TRUE(strlen(n) <= 10);                       /* texto 2×: 10 caracteres */
        for (const char *q = n; *q; q++) TEST_ASSERT_TRUE((unsigned char)*q < 128);
    }
    ui_alarma_pantalla_t p;
    ui_alarma_entrada_t e = entrada(EST_ALARMA, AL_BATERIA_BAJA, PRIO_MEDIA, false, 8, 6950);
    ui_alarma_armar(&e, &p);
    TEST_ASSERT_EQUAL_STRING("ALARMA MEDIA 6.95 V", p.l1);
    TEST_ASSERT_TRUE(strlen(p.l1) <= 21);
    TEST_ASSERT_TRUE(strlen(p.l3) <= 21);
}

void test_igual_detecta_cambios(void)
{
    ui_alarma_pantalla_t a, b;
    ui_alarma_entrada_t e = entrada(EST_ALARMA, AL_FC_BAJA, PRIO_MEDIA, false, 1, 380);
    ui_alarma_armar(&e, &a);
    ui_alarma_armar(&e, &b);
    TEST_ASSERT_TRUE(ui_alarma_igual(&a, &b));
    e.confirmada = true;
    ui_alarma_armar(&e, &b);
    TEST_ASSERT_FALSE(ui_alarma_igual(&a, &b));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_apagada_fuera_de_alarma);
    RUN_TEST(test_v9_encendida_en_cualquier_estado);
    RUN_TEST(test_fc_alta_con_valor);
    RUN_TEST(test_varias_y_confirmada);
    RUN_TEST(test_textos_caben_y_son_ascii);
    RUN_TEST(test_igual_detecta_cambios);
    return UNITY_END();
}
