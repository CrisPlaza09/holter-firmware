/* Tests de fragmentación y reensamblado BLE — pio test -e native -f test_fragmentos */
#include <unity.h>
#include <string.h>
#include "fragmentos.h"
#include "bloques.h"

void setUp(void) {}
void tearDown(void) {}

static bloque_t B;
static uint8_t  F[8][4 + BLE_FRAG_DATOS_MAX];
static size_t   FL[8];

/* Bloque ECG con n muestras, fragmentado con el MTU dado; devuelve la cantidad */
static uint16_t preparar(uint16_t n_muestras, uint16_t mtu)
{
    bloque_iniciar(&B, FLUJO_ECG, ECG_FS_HZ, 1234, 99, 2, FE_ECG_ADC_INTERNO, 3);
    for (int i = 0; i < n_muestras; i++) bloque_agregar_i16(&B, (int16_t)(i * 7 - 300));
    bloque_cerrar(&B);
    size_t u = frag_util(mtu);
    uint16_t k = frag_cantidad(bloque_largo(&B), u);
    for (uint16_t i = 0; i < k && i < 8; i++) FL[i] = frag_armar(B.datos, bloque_largo(&B), u, i, F[i]);
    return k;
}

void test_util_por_mtu(void)
{
    TEST_ASSERT_EQUAL_UINT32(240, frag_util(247));
    TEST_ASSERT_EQUAL_UINT32(240, frag_util(517));      /* tope del contrato */
    TEST_ASSERT_EQUAL_UINT32(16, frag_util(23));        /* MTU por defecto de BLE */
    TEST_ASSERT_EQUAL_UINT32(0, frag_util(7));
    TEST_ASSERT_EQUAL_UINT16(3, frag_cantidad(532, 240));
}

void test_ida_y_vuelta_bloque_lleno(void)
{
    uint16_t k = preparar(250, 247);
    TEST_ASSERT_EQUAL_UINT16(3, k);
    TEST_ASSERT_EQUAL_UINT32(4 + 52, FL[2]);
    reensamblador_t r; reens_iniciar(&r);
    TEST_ASSERT_EQUAL_INT(REENS_EN_CURSO, reens_agregar(&r, F[0], FL[0]));
    TEST_ASSERT_EQUAL_INT(REENS_EN_CURSO, reens_agregar(&r, F[1], FL[1]));
    TEST_ASSERT_EQUAL_INT(REENS_COMPLETO, reens_agregar(&r, F[2], FL[2]));
    TEST_ASSERT_EQUAL_UINT32(532, r.largo);
    TEST_ASSERT_TRUE(bloque_verificar(r.buf, r.largo));
    TEST_ASSERT_EQUAL_MEMORY(B.datos, r.buf, 532);
}

void test_todos_los_largos_y_mtu(void)
{
    /* Cualquier cantidad de muestras (bloques parciales) con varios MTU */
    const uint16_t mtus[] = {27, 64, 185, 247};
    for (uint16_t m : mtus) {
        size_t u = frag_util(m);
        for (int ns = 0; ns <= 250; ns += 1) {
            bloque_iniciar(&B, FLUJO_ECG, ECG_FS_HZ, (uint32_t)ns, 0, 2, FE_ECG_ADC_INTERNO, 3);
            for (int i = 0; i < ns; i++) bloque_agregar_i16(&B, (int16_t)i);
            bloque_cerrar(&B);
            size_t largo = bloque_largo(&B);
            uint16_t k = frag_cantidad(largo, u);
            reensamblador_t r; reens_iniciar(&r);
            int res = REENS_EN_CURSO;
            static uint8_t f[4 + BLE_FRAG_DATOS_MAX];
            for (uint16_t i = 0; i < k; i++) res = reens_agregar(&r, f, frag_armar(B.datos, largo, u, i, f));
            TEST_ASSERT_EQUAL_INT(REENS_COMPLETO, res);
            TEST_ASSERT_TRUE(bloque_verificar(r.buf, r.largo));
        }
    }
}

void test_fragmento_perdido_descarta(void)
{
    preparar(250, 247);
    reensamblador_t r; reens_iniciar(&r);
    reens_agregar(&r, F[0], FL[0]);
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, F[2], FL[2]));   /* falta el 1 */
    TEST_ASSERT_EQUAL_UINT32(1, r.descartados);
    /* el bloque siguiente se recibe bien */
    for (int i = 0; i < 2; i++) reens_agregar(&r, F[i], FL[i]);
    TEST_ASSERT_EQUAL_INT(REENS_COMPLETO, reens_agregar(&r, F[2], FL[2]));
}

void test_repetido_y_sin_inicio(void)
{
    preparar(250, 247);
    reensamblador_t r; reens_iniciar(&r);
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, F[1], FL[1]));   /* sin el 0 */
    reens_agregar(&r, F[0], FL[0]);
    reens_agregar(&r, F[1], FL[1]);
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, F[1], FL[1]));   /* repetido */
}

void test_nuevo_inicio_a_mitad_de_bloque(void)
{
    /* Se cortó la conexión a mitad de un bloque y el emisor reenvía desde el 0 */
    preparar(250, 247);
    reensamblador_t r; reens_iniciar(&r);
    reens_agregar(&r, F[0], FL[0]);
    reens_agregar(&r, F[0], FL[0]);
    TEST_ASSERT_EQUAL_UINT32(1, r.descartados);
    reens_agregar(&r, F[1], FL[1]);
    TEST_ASSERT_EQUAL_INT(REENS_COMPLETO, reens_agregar(&r, F[2], FL[2]));
    TEST_ASSERT_TRUE(bloque_verificar(r.buf, r.largo));
}

void test_cabeceras_invalidas(void)
{
    reensamblador_t r; reens_iniciar(&r);
    uint8_t x[8] = {0};
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, x, 3));          /* muy corto   */
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, x, 8));          /* n_frag = 0  */
    frag_hdr_t h = {5, 3};                                                    /* idx ≥ n_frag */
    memcpy(x, &h, 4);
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, x, 8));
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, NULL, 8));
}

void test_desborde_protegido(void)
{
    /* Fragmentos que anuncian más datos de los que caben en un bloque */
    reensamblador_t r; reens_iniciar(&r);
    static uint8_t f[4 + 240];
    memset(f, 0x55, sizeof f);
    int res = REENS_EN_CURSO;
    for (uint16_t i = 0; i < 4 && res != REENS_DESCARTADO; i++) {
        frag_hdr_t h = {i, 4};                                                /* 4 × 240 = 960 B */
        memcpy(f, &h, 4);
        res = reens_agregar(&r, f, sizeof f);
    }
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, res);
    TEST_ASSERT_TRUE(r.largo <= sizeof(r.buf));
}

void test_n_frag_cambia_a_mitad(void)
{
    preparar(250, 247);
    reensamblador_t r; reens_iniciar(&r);
    reens_agregar(&r, F[0], FL[0]);
    frag_hdr_t h; memcpy(&h, F[1], 4); h.n_frag = 5; memcpy(F[1], &h, 4);
    TEST_ASSERT_EQUAL_INT(REENS_DESCARTADO, reens_agregar(&r, F[1], FL[1]));
}

void test_notificacion_desalineada(void)
{
    /* La pila BLE entrega el buffer en cualquier dirección */
    preparar(250, 247);
    static uint8_t buf[4 + 240 + 8];
    reensamblador_t r; reens_iniciar(&r);
    int res = 0;
    for (int i = 0; i < 3; i++) { memcpy(buf + 1, F[i], FL[i]); res = reens_agregar(&r, buf + 1, FL[i]); }
    TEST_ASSERT_EQUAL_INT(REENS_COMPLETO, res);
    TEST_ASSERT_TRUE(bloque_verificar(r.buf, r.largo));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_util_por_mtu);
    RUN_TEST(test_ida_y_vuelta_bloque_lleno);
    RUN_TEST(test_todos_los_largos_y_mtu);
    RUN_TEST(test_fragmento_perdido_descarta);
    RUN_TEST(test_repetido_y_sin_inicio);
    RUN_TEST(test_nuevo_inicio_a_mitad_de_bloque);
    RUN_TEST(test_cabeceras_invalidas);
    RUN_TEST(test_desborde_protegido);
    RUN_TEST(test_n_frag_cambia_a_mitad);
    RUN_TEST(test_notificacion_desalineada);
    return UNITY_END();
}
