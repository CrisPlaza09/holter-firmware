/* Tests del mapa de pines del protoboard (sin MAPA_PCB) — pio test -e native -f test_pines
 * El mapa por defecto debe seguir siendo exactamente el de V5–V7 (INTEGRACION_ESP32.md §4),
 * para que portatil_v7 en el protoboard no cambie. */
#include <unity.h>
#include "pines_portatil.h"

void setUp(void) {}
void tearDown(void) {}

void test_mapa_protoboard_sin_cambios(void)
{
    TEST_ASSERT_EQUAL_STRING("protoboard", MAPA_PINES_NOMBRE);
    TEST_ASSERT_EQUAL_INT(34, PIN_ECG);  TEST_ASSERT_EQUAL_INT(4, PIN_LO_P);   TEST_ASSERT_EQUAL_INT(16, PIN_LO_N);
    TEST_ASSERT_EQUAL_INT(33, PIN_HX_DT); TEST_ASSERT_EQUAL_INT(25, PIN_HX_SCK); TEST_ASSERT_EQUAL_INT(32, PIN_BATERIA);
    TEST_ASSERT_EQUAL_INT(21, PIN_SDA);  TEST_ASSERT_EQUAL_INT(22, PIN_SCL);   TEST_ASSERT_EQUAL_INT(27, PIN_VIBRADOR);
    TEST_ASSERT_EQUAL_INT(14, PIN_BOMBA); TEST_ASSERT_EQUAL_INT(13, PIN_PURGA); TEST_ASSERT_EQUAL_INT(26, PIN_BLOQUEO);
    TEST_ASSERT_EQUAL_INT(5, PIN_SD_CS); TEST_ASSERT_EQUAL_INT(18, PIN_SD_SCK); TEST_ASSERT_EQUAL_INT(19, PIN_SD_MISO);
    TEST_ASSERT_EQUAL_INT(23, PIN_SD_MOSI); TEST_ASSERT_EQUAL_INT(2, PIN_LED_PLACA);
}

void test_restricciones_electricas(void)
{
    using namespace pines_portatil;
    TEST_ASSERT_TRUE(todos_ok(0));
    TEST_ASSERT_TRUE(sin_repetidos(0));
}

void test_las_reglas_detectan_errores(void)
{
    using namespace pines_portatil;
    TEST_ASSERT_FALSE(pin_ok(Pin{25, ENTRADA_ADC, "ADC2"}));    /* ADC2: no sirve con BLE        */
    TEST_ASSERT_FALSE(pin_ok(Pin{35, SALIDA, "solo entrada"}));  /* 34–39 no pueden ser salidas   */
    TEST_ASSERT_FALSE(pin_ok(Pin{12, SALIDA, "strapping"}));     /* voltaje de la flash           */
    TEST_ASSERT_FALSE(pin_ok(Pin{9, SALIDA, "flash"}));
    TEST_ASSERT_FALSE(pin_ok(Pin{37, ENTRADA_ADC, "no expuesto"}));
    TEST_ASSERT_TRUE(pin_ok(Pin{36, ENTRADA_ADC, "VP"}));
    TEST_ASSERT_TRUE(pin_ok(Pin{34, ENTRADA_DIG, "LO"}));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_mapa_protoboard_sin_cambios);
    RUN_TEST(test_restricciones_electricas);
    RUN_TEST(test_las_reglas_detectan_errores);
    return UNITY_END();
}
