/* Tests de la FSM del sistema (V9) — pio test -e native -f test_estado */
#include <unity.h>
#include <string.h>
#include "estado.h"

void setUp(void) {}
void tearDown(void) {}

static estado_t E;
static estado_transicion_t T;

/* Arranque: REPOSO hasta que la tara esté lista */
void test_arranque_espera_la_tara(void)
{
    estado_iniciar(&E);
    TEST_ASSERT_EQUAL_UINT8(EST_REPOSO, E.estado);
    for (int i = 0; i < 5; i++) TEST_ASSERT_FALSE(estado_actualizar(&E, &T));
    estado_fijar_listo(&E, true);
    TEST_ASSERT_TRUE(estado_actualizar(&E, &T));
    TEST_ASSERT_EQUAL_UINT8(EST_REPOSO, T.desde);
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, T.hacia);
    TEST_ASSERT_EQUAL_UINT8(EST_CAUSA_INICIO, T.causa);
    TEST_ASSERT_FALSE(estado_actualizar(&E, &T));
}

/* Una medición completa: monitoreo → medición → descarga → monitoreo */
void test_ciclo_de_una_medicion(void)
{
    estado_iniciar(&E);
    estado_fijar_listo(&E, true);
    estado_actualizar(&E, &T);
    estado_fijar_fase(&E, FASE_PRES_INFLANDO);
    TEST_ASSERT_TRUE(estado_actualizar(&E, &T));
    TEST_ASSERT_EQUAL_UINT8(EST_MED_PRESION, T.hacia);
    TEST_ASSERT_EQUAL_UINT8(EST_CAUSA_INICIO_PRESION, T.causa);
    estado_fijar_fase(&E, FASE_PRES_DESINFLANDO);
    TEST_ASSERT_FALSE(estado_actualizar(&E, &T));              /* sigue midiendo */
    estado_fijar_fase(&E, FASE_PRES_ANALIZANDO);
    TEST_ASSERT_FALSE(estado_actualizar(&E, &T));
    estado_fijar_fase(&E, FASE_PRES_PURGANDO);
    TEST_ASSERT_TRUE(estado_actualizar(&E, &T));
    TEST_ASSERT_EQUAL_UINT8(EST_MED_PRESION, T.desde);
    TEST_ASSERT_EQUAL_UINT8(EST_DESCARGA_BRAZALETE, T.hacia);
    TEST_ASSERT_EQUAL_UINT8(EST_CAUSA_DESCARGA, T.causa);
    estado_fijar_fase(&E, FASE_PRES_NINGUNA);
    TEST_ASSERT_TRUE(estado_actualizar(&E, &T));
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, T.hacia);
    TEST_ASSERT_EQUAL_UINT8(EST_CAUSA_FIN_PRESION, T.causa);
}

/* Una medición que empieza durante el arranque no saca de REPOSO antes de la tara */
void test_fase_no_salta_el_arranque(void)
{
    estado_iniciar(&E);
    estado_fijar_fase(&E, FASE_PRES_INFLANDO);
    TEST_ASSERT_FALSE(estado_actualizar(&E, &T));
    TEST_ASSERT_EQUAL_UINT8(EST_REPOSO, E.estado);
}

/* El aviso depende solo de las alarmas; nunca se emite EST_ALARMA */
void test_aviso_independiente_del_modo(void)
{
    alarmas_config_t c = alarmas_config_defecto();
    alarmas_t A; alarmas_iniciar(&A, &c);
    estado_iniciar(&E);
    estado_fijar_listo(&E, true);
    estado_actualizar(&E, &T);
    TEST_ASSERT_EQUAL_INT(LED_APAGADO, estado_aviso(&A));
    A.a[ALM_FC_ALTA].activa = true;
    TEST_ASSERT_EQUAL_INT(LED_PARPADEO, estado_aviso(&A));
    estado_fijar_fase(&E, FASE_PRES_INFLANDO);
    estado_actualizar(&E, &T);
    TEST_ASSERT_EQUAL_UINT8(EST_MED_PRESION, E.estado);        /* la alarma no tapa la medición */
    A.a[ALM_FC_ALTA].confirmada = true;
    TEST_ASSERT_EQUAL_INT(LED_FIJO, estado_aviso(&A));
    A.a[ALM_FC_ALTA].activa = false;
    TEST_ASSERT_EQUAL_INT(LED_APAGADO, estado_aviso(&A));
    TEST_ASSERT_NOT_EQUAL(EST_ALARMA, E.estado);
}

void test_nombres(void)
{
    TEST_ASSERT_EQUAL_STRING("arranque", estado_nombre(EST_REPOSO));
    TEST_ASSERT_EQUAL_STRING("monitoreo", estado_nombre(EST_ADQ_ECG));
    TEST_ASSERT_EQUAL_STRING("descarga del brazalete", estado_nombre(EST_DESCARGA_BRAZALETE));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_arranque_espera_la_tara);
    RUN_TEST(test_ciclo_de_una_medicion);
    RUN_TEST(test_fase_no_salta_el_arranque);
    RUN_TEST(test_aviso_independiente_del_modo);
    RUN_TEST(test_nombres);
    return UNITY_END();
}
