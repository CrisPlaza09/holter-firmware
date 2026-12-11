/* Tests de la cronología de una sesión (V10) — pio test -e native -f test_cronologia */
#include <unity.h>
#include <string.h>
#include "cronologia.h"

void setUp(void) {}
void tearDown(void) {}

static const uint64_t T = 1790000000000ull;   /* hora Unix de referencia */
static crono_bloque_t B[1000];
static cronologia_t C;

void test_todo_con_hora_real(void)
{
    for (uint32_t s = 0; s < 100; s++) { B[s].seq = s; B[s].t0 = T + 1000ull * s; }
    cronologia_armar(&C, B, 100, NULL, 0);
    TEST_ASSERT_EQUAL_UINT8(1, C.n);
    uint8_t tipo;
    TEST_ASSERT_EQUAL_UINT64(T + 5000, cronologia_hora(&C, 5, T + 5000, &tipo));
    TEST_ASSERT_EQUAL_UINT8(CRONO_REAL, tipo);
}

/* Reinicio sin conexión: salto de seq, tramo sin hora y luego la sincronización al reconectar */
void test_reinicio_y_sincronizacion_tardia(void)
{
    uint32_t n = 0;
    for (uint32_t s = 0; s < 100; s++, n++) { B[n].seq = s; B[n].t0 = T + 1000ull * s; }          /* encendido 1 */
    const uint64_t T2 = T + 500000;                       /* se reinició; volvió ~400 s después */
    for (uint32_t s = 160; s < 300; s++, n++) { B[n].seq = s; B[n].t0 = 2000ull + 1000ull * (s - 160); }  /* sin hora */
    for (uint32_t s = 300; s < 350; s++, n++) { B[n].seq = s; B[n].t0 = T2 + 1000ull * (s - 160); }       /* sincronizó */
    cronologia_armar(&C, B, n, NULL, 0);
    TEST_ASSERT_EQUAL_UINT8(3, C.n);
    uint8_t tipo;
    /* el bloque 160 se grabó a los 2000 ms del encendido 2: su hora real es T2 */
    TEST_ASSERT_EQUAL_UINT64(T2, cronologia_hora(&C, 160, 2000, &tipo));
    TEST_ASSERT_EQUAL_UINT8(CRONO_CORREGIDA, tipo);
    TEST_ASSERT_EQUAL_UINT64(T2 + 139000, cronologia_hora(&C, 299, 2000 + 139000, &tipo));
}

/* Faltan bloques dentro del tramo sin hora (aún no llegan): sigue siendo un mismo encendido */
void test_huecos_dentro_del_tramo(void)
{
    uint32_t n = 0;
    for (uint32_t s = 0; s < 200; s++) {
        if (s >= 50 && s < 120) continue;                  /* 70 bloques sin recibir todavía */
        B[n].seq = s;
        B[n].t0 = s < 180 ? 3000ull + 1000ull * s : T + 1000ull * s;
        n++;
    }
    cronologia_armar(&C, B, n, NULL, 0);
    TEST_ASSERT_EQUAL_UINT8(2, C.n);
    uint8_t tipo;
    TEST_ASSERT_EQUAL_UINT64(T + 10000, cronologia_hora(&C, 10, 3000 + 10000, &tipo));
    TEST_ASSERT_EQUAL_UINT8(CRONO_CORREGIDA, tipo);
}

/* Solo el evento EV_SYNC_RTC (los bloques posteriores aún no llegan) */
void test_con_evento_de_sincronizacion(void)
{
    for (uint32_t s = 0; s < 50; s++) { B[s].seq = s; B[s].t0 = 1500ull + 1000ull * s; }
    crono_sync_t sync = { T + 60000, (int64_t)(T + 60000) - (1500 + 50000) };   /* hora llegó tras el bloque 49 */
    cronologia_armar(&C, B, 50, &sync, 1);
    uint8_t tipo;
    TEST_ASSERT_EQUAL_UINT64(T + 60000 - 50000, cronologia_hora(&C, 0, 1500, &tipo));
    TEST_ASSERT_EQUAL_UINT8(CRONO_CORREGIDA, tipo);
}

/* Dos reinicios sin conexión entre ellos: el primero queda estimado */
void test_dos_reinicios_el_primero_estimado(void)
{
    uint32_t n = 0;
    for (uint32_t s = 100; s < 200; s++, n++) { B[n].seq = s; B[n].t0 = 1000ull * (s - 100) + 800; }   /* encendido A */
    for (uint32_t s = 261; s < 360; s++, n++) { B[n].seq = s; B[n].t0 = 1000ull * (s - 261) + 900; }   /* encendido B */
    for (uint32_t s = 360; s < 400; s++, n++) { B[n].seq = s; B[n].t0 = T + 1000ull * s; }             /* sincronizó */
    cronologia_armar(&C, B, n, NULL, 0);
    TEST_ASSERT_EQUAL_UINT8(3, C.n);
    uint8_t ta, tb;
    cronologia_hora(&C, 150, 50800, &ta);
    const uint64_t hb = cronologia_hora(&C, 300, 39900, &tb);
    TEST_ASSERT_EQUAL_UINT8(CRONO_ESTIMADA, ta);
    TEST_ASSERT_EQUAL_UINT8(CRONO_CORREGIDA, tb);
    TEST_ASSERT_EQUAL_UINT64(T + 300000, hb);
}

void test_sin_ninguna_hora(void)
{
    for (uint32_t s = 0; s < 20; s++) { B[s].seq = s; B[s].t0 = 1000ull * s; }
    cronologia_armar(&C, B, 20, NULL, 0);
    uint8_t tipo;
    TEST_ASSERT_EQUAL_UINT64(5000, cronologia_hora(&C, 5, 5000, &tipo));
    TEST_ASSERT_EQUAL_UINT8(CRONO_SIN_HORA, tipo);
    TEST_ASSERT_EQUAL_STRING("sin hora", cronologia_tipo_nombre(tipo));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_todo_con_hora_real);
    RUN_TEST(test_reinicio_y_sincronizacion_tardia);
    RUN_TEST(test_huecos_dentro_del_tramo);
    RUN_TEST(test_con_evento_de_sincronizacion);
    RUN_TEST(test_dos_reinicios_el_primero_estimado);
    RUN_TEST(test_sin_ninguna_hora);
    return UNITY_END();
}
