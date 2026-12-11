/* Tests del CRC32 — entorno native: pio test -e native -f test_crc */
#include <unity.h>
#include <string.h>
#include "crc32.h"

void setUp(void) {}
void tearDown(void) {}

void test_vector_estandar(void)
{
    /* Valor de verificación estándar del CRC-32/IEEE: "123456789" → 0xCBF43926 */
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, crc32_calcular("123456789", 9));
}

void test_incremental_igual_a_total(void)
{
    const char *s = "Holter Grupo 11";
    uint32_t c = crc32_actualizar(CRC32_INICIAL, s, 6);
    c = crc32_actualizar(c, s + 6, strlen(s) - 6);
    TEST_ASSERT_EQUAL_HEX32(crc32_calcular(s, strlen(s)), crc32_final(c));
}

void test_vacio_y_otros_vectores(void)
{
    /* Valores de referencia calculados con zlib.crc32 de Python */
    TEST_ASSERT_EQUAL_HEX32(0x00000000u, crc32_calcular("", 0));
    TEST_ASSERT_EQUAL_HEX32(0x414FA339u, crc32_calcular("The quick brown fox jumps over the lazy dog", 43));
    uint8_t b[256];
    for (int i = 0; i < 256; i++) b[i] = (uint8_t)i;
    TEST_ASSERT_EQUAL_HEX32(0x29058C73u, crc32_calcular(b, sizeof b));
}

void test_detecta_cualquier_bit(void)
{
    /* Cambiar un solo bit en cualquier posición siempre cambia el CRC */
    uint8_t b[64];
    for (int i = 0; i < 64; i++) b[i] = (uint8_t)(i * 37);
    uint32_t ref = crc32_calcular(b, sizeof b);
    for (int i = 0; i < 64 * 8; i++) {
        b[i / 8] ^= (uint8_t)(1u << (i % 8));
        TEST_ASSERT_NOT_EQUAL(ref, crc32_calcular(b, sizeof b));
        b[i / 8] ^= (uint8_t)(1u << (i % 8));
    }
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_vector_estandar);
    RUN_TEST(test_incremental_igual_a_total);
    RUN_TEST(test_vacio_y_otros_vectores);
    RUN_TEST(test_detecta_cualquier_bit);
    return UNITY_END();
}
