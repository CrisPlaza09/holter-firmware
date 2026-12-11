/* Tests del mapa de pines de la PCB (-D MAPA_PCB) — pio test -e native -f test_pines_pcb
 * Comprueba que lib/config/pines_portatil.h coincide con el ruteo de la PCB de una cara
 * (docs/PINES_PCB.md): cada señal en su GPIO, en el lado de la DevKit que da a su módulo y en el
 * mismo orden vertical que los pads del módulo (condición para que las pistas no se crucen). */
#define MAPA_PCB
#include <unity.h>
#include <string.h>
#include "pines_portatil.h"

void setUp(void) {}
void tearDown(void) {}

/* ESP32-DevKitC-32E con la antena hacia arriba: fila 1 arriba, -1 = alimentación o sin GPIO */
static const int J2[19] = {-1, -1, 36, 39, 34, 35, 32, 33, 25, 26, 27, 14, 12, -1, 13, -1, -1, -1, -1};
static const int J3[19] = {-1, 23, 22, 1, 3, 21, -1, 19, 18, 5, 17, 16, 4, 0, 2, 15, -1, -1, -1};

static int fila(const int *lado, int gpio) { for (int i = 0; i < 19; i++) if (lado[i] == gpio) return i + 1; return 0; }
#define IZQ(g) fila(J2, g)
#define DER(g) fila(J3, g)

void test_nombre_del_mapa(void) { TEST_ASSERT_EQUAL_STRING("PCB", MAPA_PINES_NOMBRE); }

void test_gpio_de_cada_senal(void)
{
    TEST_ASSERT_EQUAL_INT(36, PIN_BATERIA); TEST_ASSERT_EQUAL_INT(34, PIN_LO_P); TEST_ASSERT_EQUAL_INT(35, PIN_LO_N);
    TEST_ASSERT_EQUAL_INT(32, PIN_ECG);     TEST_ASSERT_EQUAL_INT(26, PIN_PURGA); TEST_ASSERT_EQUAL_INT(27, PIN_BLOQUEO);
    TEST_ASSERT_EQUAL_INT(14, PIN_BOMBA);   TEST_ASSERT_EQUAL_INT(13, PIN_VIBRADOR);
    TEST_ASSERT_EQUAL_INT(23, PIN_SCL);     TEST_ASSERT_EQUAL_INT(22, PIN_SDA);
    TEST_ASSERT_EQUAL_INT(21, PIN_SD_CS);   TEST_ASSERT_EQUAL_INT(19, PIN_SD_MOSI); TEST_ASSERT_EQUAL_INT(18, PIN_SD_SCK);
    TEST_ASSERT_EQUAL_INT(5, PIN_SD_MISO);  TEST_ASSERT_EQUAL_INT(16, PIN_HX_SCK);  TEST_ASSERT_EQUAL_INT(4, PIN_HX_DT);
}

void test_lado_izquierdo_ecg_bateria_y_actuadores(void)
{
    const int izq[] = {PIN_BATERIA, PIN_LO_P, PIN_LO_N, PIN_ECG, PIN_PURGA, PIN_BLOQUEO, PIN_BOMBA, PIN_VIBRADOR};
    for (int g : izq) { TEST_ASSERT_MESSAGE(IZQ(g) > 0, "señal que debía salir por el lado izquierdo (J2)"); }
}

void test_lado_derecho_oled_sd_hx711(void)
{
    const int der[] = {PIN_SCL, PIN_SDA, PIN_SD_CS, PIN_SD_MOSI, PIN_SD_SCK, PIN_SD_MISO, PIN_HX_SCK, PIN_HX_DT};
    for (int g : der) { TEST_ASSERT_MESSAGE(DER(g) > 0, "señal que debía salir por el lado derecho (J3)"); }
}

/* Orden de los pads de cada módulo, de arriba hacia abajo, tal como quedan en la PCB */
void test_ad8232_en_orden_del_header(void)      /* header girado: SDN, LO+, LO−, OUT, 3V3, GND */
{
    TEST_ASSERT_TRUE(IZQ(PIN_LO_P) < IZQ(PIN_LO_N));
    TEST_ASSERT_TRUE(IZQ(PIN_LO_N) < IZQ(PIN_ECG));
    TEST_ASSERT_EQUAL_INT(1, IZQ(PIN_LO_N) - IZQ(PIN_LO_P));     /* contiguos: pistas rectas */
    TEST_ASSERT_EQUAL_INT(1, IZQ(PIN_ECG) - IZQ(PIN_LO_N));
    TEST_ASSERT_TRUE(IZQ(PIN_BATERIA) < IZQ(PIN_LO_P));            /* la batería pasa sobre el header */
}

void test_actuadores_en_orden_de_los_mosfet(void) /* bloques de arriba a abajo: rápida, lenta, bomba, vibrador */
{
    TEST_ASSERT_TRUE(IZQ(PIN_PURGA) < IZQ(PIN_BLOQUEO));
    TEST_ASSERT_TRUE(IZQ(PIN_BLOQUEO) < IZQ(PIN_BOMBA));
    TEST_ASSERT_TRUE(IZQ(PIN_BOMBA) < IZQ(PIN_VIBRADOR));
}

void test_oled_sd_hx711_en_orden_de_sus_pads(void)
{
    TEST_ASSERT_TRUE(DER(PIN_SCL) < DER(PIN_SDA));                 /* OLED: GND, VCC, SCL, SDA */
    TEST_ASSERT_TRUE(DER(PIN_SDA) < DER(PIN_SD_CS));               /* la OLED va arriba de la SD */
    TEST_ASSERT_TRUE(DER(PIN_SD_CS) < DER(PIN_SD_MOSI));           /* SD: 3V3, CS, MOSI, CLK, MISO, GND */
    TEST_ASSERT_TRUE(DER(PIN_SD_MOSI) < DER(PIN_SD_SCK));
    TEST_ASSERT_TRUE(DER(PIN_SD_SCK) < DER(PIN_SD_MISO));
    TEST_ASSERT_TRUE(DER(PIN_SD_MISO) < DER(PIN_HX_SCK));          /* el HX711 va abajo de la SD */
    TEST_ASSERT_TRUE(DER(PIN_HX_SCK) < DER(PIN_HX_DT));            /* HX711: VCC, SCK, DT, GND */
}

void test_restricciones_electricas(void)
{
    using namespace pines_portatil;
    TEST_ASSERT_TRUE(todos_ok(0));
    TEST_ASSERT_TRUE(sin_repetidos(0));
    TEST_ASSERT_TRUE(es_adc1(PIN_ECG) && es_adc1(PIN_BATERIA));   /* ADC2 no funciona con BLE */
    for (int i = 0; i < N; i++)
        if (MAPA[i].uso == SALIDA || MAPA[i].uso == BIDIR) TEST_ASSERT_FALSE_MESSAGE(solo_entrada(MAPA[i].gpio), MAPA[i].nombre);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nombre_del_mapa);
    RUN_TEST(test_gpio_de_cada_senal);
    RUN_TEST(test_lado_izquierdo_ecg_bateria_y_actuadores);
    RUN_TEST(test_lado_derecho_oled_sd_hx711);
    RUN_TEST(test_ad8232_en_orden_del_header);
    RUN_TEST(test_actuadores_en_orden_de_los_mosfet);
    RUN_TEST(test_oled_sd_hx711_en_orden_de_sus_pads);
    RUN_TEST(test_restricciones_electricas);
    return UNITY_END();
}
