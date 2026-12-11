/* Tests de la clasificación de calidad (ECG-5) — pio test -e native -f test_calidad */
#include <unity.h>
#include "calidad.h"

void setUp(void) {}
void tearDown(void) {}

/* Entrada de un segundo limpio; cada test modifica lo que necesita */
static calidad_entrada_t limpio(bool aprendiendo = false)
{
    calidad_entrada_t e = {0, 0, 0, 0.1f, aprendiendo};
    return e;
}

/* Lleva el estado a VALIDA: inicio → el QRS termina de aprender */
static void a_valida(calidad_estado_t *c)
{
    calidad_iniciar(c);
    calidad_entrada_t e = limpio(true);
    calidad_evaluar_1s(c, &e);
    e = limpio(false);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, calidad_evaluar_1s(c, &e).clase);
}

void test_inicio_aprendiendo_hasta_que_el_qrs_termina(void)
{
    calidad_estado_t c; calidad_iniciar(&c);
    calidad_entrada_t e = limpio(true);
    for (int s = 0; s < 2; s++) {
        calidad_salida_t o = calidad_evaluar_1s(&c, &e);
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_APRENDIENDO, o.clase);
        TEST_ASSERT_FALSE(o.reaprender);
        TEST_ASSERT_FALSE(o.bloquear_reaprendizaje);
    }
    e = limpio(false);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, calidad_evaluar_1s(&c, &e).clase);
}

void test_prioridad(void)
{
    calidad_estado_t c;
    calidad_entrada_t e;

    a_valida(&c); e = limpio(); e.muestras_fuera = 1; e.muestras_saturadas = 10; e.relacion_ruido = 0.9f;
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_DESCONECTADO, calidad_evaluar_1s(&c, &e).clase);

    a_valida(&c); e = limpio(); e.muestras_saturadas = 1; e.relacion_ruido = 0.9f; e.artefactos_forma = 5;
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_SATURACION, calidad_evaluar_1s(&c, &e).clase);

    a_valida(&c); e = limpio(); e.relacion_ruido = 0.51f;
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_RUIDO, calidad_evaluar_1s(&c, &e).clase);

    a_valida(&c); e = limpio(); e.artefactos_forma = CALIDAD_ARTEFACTOS_RUIDO;
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_RUIDO, calidad_evaluar_1s(&c, &e).clase);
}

void test_bordes_de_ruido(void)
{
    calidad_estado_t c; calidad_entrada_t e;
    a_valida(&c); e = limpio(); e.relacion_ruido = CALIDAD_UMBRAL_RUIDO;       /* > estricto */
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, calidad_evaluar_1s(&c, &e).clase);
    a_valida(&c); e = limpio(); e.artefactos_forma = CALIDAD_ARTEFACTOS_RUIDO - 1; /* p. ej. una extrasístole */
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, calidad_evaluar_1s(&c, &e).clase);
}

void test_degrada_en_el_mismo_segundo_y_bloquea(void)
{
    calidad_estado_t c; a_valida(&c);
    calidad_entrada_t e = limpio(); e.muestras_saturadas = 149;
    calidad_salida_t o = calidad_evaluar_1s(&c, &e);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_SATURACION, o.clase);
    TEST_ASSERT_TRUE(o.bloquear_reaprendizaje);
    TEST_ASSERT_FALSE(o.reaprender);
}

void test_recuperacion_completa(void)
{
    calidad_estado_t c; a_valida(&c);
    calidad_entrada_t e = limpio(); e.muestras_saturadas = 70;
    calidad_evaluar_1s(&c, &e);

    /* N−1 segundos limpios: se conserva la clase mala y el bloqueo */
    e = limpio();
    for (int s = 0; s < CALIDAD_S_RECUPERACION - 1; s++) {
        calidad_salida_t o = calidad_evaluar_1s(&c, &e);
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_SATURACION, o.clase);
        TEST_ASSERT_TRUE(o.bloquear_reaprendizaje);
        TEST_ASSERT_FALSE(o.reaprender);
    }
    /* N-ésimo: se recupera, desbloquea y pide reaprender una vez */
    calidad_salida_t o = calidad_evaluar_1s(&c, &e);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_APRENDIENDO, o.clase);
    TEST_ASSERT_FALSE(o.bloquear_reaprendizaje);
    TEST_ASSERT_TRUE(o.reaprender);
    /* El QRS aprende: sigue APRENDIENDO sin volver a pedirlo */
    e = limpio(true);
    for (int s = 0; s < 2; s++) {
        o = calidad_evaluar_1s(&c, &e);
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_APRENDIENDO, o.clase);
        TEST_ASSERT_FALSE(o.reaprender);
    }
    e = limpio(false);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, calidad_evaluar_1s(&c, &e).clase);
}

void test_evidencia_durante_la_racha_la_reinicia(void)
{
    calidad_estado_t c; a_valida(&c);
    calidad_entrada_t malo = limpio(); malo.muestras_saturadas = 2;
    calidad_entrada_t ok = limpio();
    calidad_evaluar_1s(&c, &malo);
    for (int s = 0; s < CALIDAD_S_RECUPERACION - 1; s++) calidad_evaluar_1s(&c, &ok);
    calidad_evaluar_1s(&c, &malo);                        /* vuelve a saturar */
    for (int s = 0; s < CALIDAD_S_RECUPERACION - 1; s++)
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_SATURACION, calidad_evaluar_1s(&c, &ok).clase);
    TEST_ASSERT_TRUE(calidad_evaluar_1s(&c, &ok).reaprender);
}

void test_cambio_entre_clases_malas(void)
{
    calidad_estado_t c; a_valida(&c);
    calidad_entrada_t e = limpio(); e.relacion_ruido = 0.7f;
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_RUIDO, calidad_evaluar_1s(&c, &e).clase);
    e = limpio(); e.muestras_fuera = 250;
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_DESCONECTADO, calidad_evaluar_1s(&c, &e).clase);
    /* Reconexión: la racha se cuenta desde el primer segundo sin evidencia */
    e = limpio(true);                                     /* qrs_reiniciar() ya lo puso a aprender */
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_DESCONECTADO, calidad_evaluar_1s(&c, &e).clase);
}

void test_ruido_no_bloquea(void)
{
    /* La evidencia de ruido sale de los umbrales del QRS: bloquearlos podría
     * dejar la clase atrapada en RUIDO. */
    calidad_estado_t c; a_valida(&c);
    calidad_entrada_t e = limpio(); e.relacion_ruido = 0.8f;
    calidad_salida_t o = calidad_evaluar_1s(&c, &e);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_RUIDO, o.clase);
    TEST_ASSERT_FALSE(o.bloquear_reaprendizaje);
}

void test_pausa_con_senal_limpia_sigue_valida(void)
{
    /* 3 s sin latidos: el QRS reaprende por su cuenta. La señal está limpia, así
     * que la clase debe seguir VALIDA para que la alarma fisiológica no se suprima. */
    calidad_estado_t c; a_valida(&c);
    calidad_entrada_t e = limpio(true);                   /* reaprendizaje espontáneo */
    e.relacion_ruido = 0.0f;                              /* ciega mientras aprende   */
    for (int s = 0; s < 5; s++) {
        calidad_salida_t o = calidad_evaluar_1s(&c, &e);
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, o.clase);
        TEST_ASSERT_FALSE(o.reaprender);
    }
}

void test_nombres(void)
{
    TEST_ASSERT_EQUAL_STRING("valida", calidad_nombre(CALIDAD_VALIDA));
    TEST_ASSERT_EQUAL_STRING("desconectado", calidad_nombre(CALIDAD_DESCONECTADO));
    TEST_ASSERT_EQUAL_STRING("saturacion", calidad_nombre(CALIDAD_SATURACION));
    TEST_ASSERT_EQUAL_STRING("ruido", calidad_nombre(CALIDAD_RUIDO));
    TEST_ASSERT_EQUAL_STRING("aprendiendo", calidad_nombre(CALIDAD_APRENDIENDO));
    TEST_ASSERT_EQUAL_STRING("?", calidad_nombre(99));
    TEST_ASSERT_TRUE(calidad_es_mala(CALIDAD_RUIDO));
    TEST_ASSERT_FALSE(calidad_es_mala(CALIDAD_APRENDIENDO));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_inicio_aprendiendo_hasta_que_el_qrs_termina);
    RUN_TEST(test_prioridad);
    RUN_TEST(test_bordes_de_ruido);
    RUN_TEST(test_degrada_en_el_mismo_segundo_y_bloquea);
    RUN_TEST(test_recuperacion_completa);
    RUN_TEST(test_evidencia_durante_la_racha_la_reinicia);
    RUN_TEST(test_cambio_entre_clases_malas);
    RUN_TEST(test_ruido_no_bloquea);
    RUN_TEST(test_pausa_con_senal_limpia_sigue_valida);
    RUN_TEST(test_nombres);
    return UNITY_END();
}
