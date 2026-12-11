/* Tests de los conjuntos de intervalos (V10) — pio test -e native -f test_intervalos */
#include <unity.h>
#include <stdlib.h>
#include <string.h>
#include "intervalos.h"

void setUp(void) {}
void tearDown(void) {}

void test_agregar_y_fusionar(void)
{
    intervalos_t s; intervalos_iniciar(&s);
    for (uint32_t x = 0; x < 30; x++) TEST_ASSERT_TRUE(intervalos_agregar(&s, x, x));
    TEST_ASSERT_EQUAL_UINT16(1, s.n);                       /* [0,29] */
    TEST_ASSERT_TRUE(intervalos_agregar(&s, 45, 60));
    TEST_ASSERT_EQUAL_UINT16(2, s.n);
    TEST_ASSERT_TRUE(intervalos_agregar(&s, 30, 44));       /* llena el hueco: se fusiona todo */
    TEST_ASSERT_EQUAL_UINT16(1, s.n);
    TEST_ASSERT_EQUAL_UINT32(0, s.v[0].a);
    TEST_ASSERT_EQUAL_UINT32(60, s.v[0].b);
    TEST_ASSERT_TRUE(intervalos_agregar(&s, 10, 20));       /* ya contenido */
    TEST_ASSERT_EQUAL_UINT16(1, s.n);
    TEST_ASSERT_EQUAL_UINT64(61, intervalos_total(&s));
}

/* La demo: 30 s, desconexión de 15 s (llega el vivo desde 45), luego el histórico */
void test_marca_de_agua_de_la_demo(void)
{
    intervalos_t s; intervalos_iniciar(&s);
    TEST_ASSERT_FALSE(intervalos_hay_marca(&s, 0));
    for (uint32_t x = 0; x < 30; x++) intervalos_agregar(&s, x, x);
    TEST_ASSERT_EQUAL_UINT32(29, intervalos_marca(&s, 0));
    for (uint32_t x = 45; x < 50; x++) intervalos_agregar(&s, x, x);   /* vivo al reconectar */
    TEST_ASSERT_EQUAL_UINT32(29, intervalos_marca(&s, 0));            /* la marca no salta el hueco */
    intervalo_t f[4];
    TEST_ASSERT_EQUAL_UINT16(1, intervalos_faltantes(&s, 0, 49, f, 4));
    TEST_ASSERT_EQUAL_UINT32(30, f[0].a);
    TEST_ASSERT_EQUAL_UINT32(44, f[0].b);
    for (uint32_t x = 30; x < 45; x++) intervalos_agregar(&s, x, x);   /* histórico */
    TEST_ASSERT_EQUAL_UINT32(49, intervalos_marca(&s, 0));
    TEST_ASSERT_EQUAL_UINT16(0, intervalos_faltantes(&s, 0, 49, f, 4));
}

void test_faltantes_en_los_bordes(void)
{
    intervalos_t s; intervalos_iniciar(&s);
    intervalo_t f[8];
    TEST_ASSERT_EQUAL_UINT16(1, intervalos_faltantes(&s, 5, 9, f, 8));     /* vacío: todo falta */
    TEST_ASSERT_EQUAL_UINT32(5, f[0].a); TEST_ASSERT_EQUAL_UINT32(9, f[0].b);
    intervalos_agregar(&s, 3, 6);
    intervalos_agregar(&s, 9, 12);
    TEST_ASSERT_EQUAL_UINT16(1, intervalos_faltantes(&s, 5, 10, f, 8));
    TEST_ASSERT_EQUAL_UINT32(7, f[0].a); TEST_ASSERT_EQUAL_UINT32(8, f[0].b);
    TEST_ASSERT_EQUAL_UINT16(3, intervalos_faltantes(&s, 0, 20, f, 8));
    TEST_ASSERT_EQUAL_UINT32(0, f[0].a); TEST_ASSERT_EQUAL_UINT32(2, f[0].b);
    TEST_ASSERT_EQUAL_UINT32(13, f[2].a); TEST_ASSERT_EQUAL_UINT32(20, f[2].b);
    TEST_ASSERT_EQUAL_UINT32(2, intervalos_marca(&s, 3) - 4);              /* marca(3) = 6 */
}

/* Lleno: rechaza (y lo cuenta), nunca afirma tener lo que no tiene */
void test_lleno_rechaza_sin_mentir(void)
{
    intervalos_t s; intervalos_iniciar(&s);
    for (uint32_t i = 0; i < INTERVALOS_MAX; i++) TEST_ASSERT_TRUE(intervalos_agregar(&s, 10 * i, 10 * i));
    TEST_ASSERT_FALSE(intervalos_agregar(&s, 5, 5));
    TEST_ASSERT_EQUAL_UINT32(1, s.rechazados);
    TEST_ASSERT_FALSE(intervalos_contiene(&s, 5));
    TEST_ASSERT_TRUE(intervalos_agregar(&s, 11, 11));                     /* toca a [10,10]: cabe */
    TEST_ASSERT_TRUE(intervalos_contiene(&s, 11));
}

/* Orden aleatorio por trozos de 10 seq (así llegan: el vivo avanza y el histórico va en orden;
 * 500 números sueltos al azar sí podrían pasar de INTERVALOS_MAX trozos a la vez y se rechazarían) */
void test_orden_aleatorio(void)
{
    srand(7);
    static uint32_t orden[50];
    for (uint32_t i = 0; i < 50; i++) orden[i] = i;
    for (uint32_t i = 49; i > 0; i--) { uint32_t j = (uint32_t)rand() % (i + 1); uint32_t t = orden[i]; orden[i] = orden[j]; orden[j] = t; }
    intervalos_t s; intervalos_iniciar(&s);
    for (uint32_t i = 0; i < 50; i++)
        for (uint32_t k = 0; k < 10; k++) {
            const uint32_t x = orden[i] * 10 + k;
            if (x % 100 == 50) continue;                                     /* 5 huecos */
            TEST_ASSERT_TRUE(intervalos_agregar(&s, x, x));
        }
    TEST_ASSERT_EQUAL_UINT16(6, s.n);
    TEST_ASSERT_EQUAL_UINT64(495, intervalos_total(&s));
    TEST_ASSERT_EQUAL_UINT32(49, intervalos_marca(&s, 0));
    intervalos_t u; intervalos_iniciar(&u);
    for (uint32_t k = 0; k < 5; k++) intervalos_agregar(&u, 100 * k + 50, 100 * k + 50);   /* "ausentes" */
    intervalos_unir(&s, &u, &u);
    TEST_ASSERT_EQUAL_UINT16(1, u.n);
    TEST_ASSERT_EQUAL_UINT32(499, intervalos_marca(&u, 0));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_agregar_y_fusionar);
    RUN_TEST(test_marca_de_agua_de_la_demo);
    RUN_TEST(test_faltantes_en_los_bordes);
    RUN_TEST(test_lleno_rechaza_sin_mentir);
    RUN_TEST(test_orden_aleatorio);
    return UNITY_END();
}
