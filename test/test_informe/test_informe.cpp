/* Tests del desglose del reporte (lib/informe) — pio test -e native -f test_informe */
#include <unity.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string>
#include "informe.h"

static char RAIZ[128];
static deposito_t D;
static char J[8192];
static const uint64_t T = 1790000000000ull;   /* hora Unix de referencia (ms) */

void setUp(void)
{
    snprintf(RAIZ, sizeof RAIZ, "/tmp/holter_informe_%d_%ld", (int)getpid(), (long)rand());
    TEST_ASSERT_EQUAL(DEP_OK, deposito_iniciar(&D, RAIZ));
}
void tearDown(void)
{
    deposito_cerrar(&D);
    char c[256]; snprintf(c, sizeof c, "rm -rf '%s'", RAIZ); (void)!system(c);
}

static void ecg(uint32_t seq, uint64_t t0)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, seq, t0, 2, FE_ECG_ADC_INTERNO, 3);
    for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(&b, (int16_t)(seq + i));
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL(DEP_OK, deposito_escribir(&D, &b));
}

static std::string campo(const char *clave)          /* texto que sigue a "clave": hasta , o } */
{
    const char *p = strstr(J, clave);
    if (!p) return "";
    p += strlen(clave);
    const char *q = p;
    while (*q && *q != ',' && *q != '}') q++;
    return std::string(p, q);
}

void test_tramos_con_cambio_de_hora_y_reinicio(void)
{
    /* encendido 1: 0–29 sin hora (ms desde el encendido), 30–59 con hora (la recibió en el 30) */
    for (uint32_t s = 0; s < 30; s++) ecg(s, 2000 + 1000ull * s);
    for (uint32_t s = 30; s < 60; s++) ecg(s, T + 1000ull * (s - 30));
    /* reinicio: 60–119 no existen; encendido 2 sin hora (no se conectó) */
    deposito_marcar_ausentes(&D, 3, FLUJO_ECG, 60, 119);
    for (uint32_t s = 120; s < 141; s++) ecg(s, 1500 + 1000ull * (s - 120));
    const size_t n = informe_cobertura(&D, J, sizeof J);
    TEST_ASSERT_TRUE(n > 0);
    printf("%s\n", J);
    TEST_ASSERT_NOT_NULL(strstr(J, "\"ecg\":{\"n\":81,\"max\":140,\"recibidos\":[[0,59],[120,140]],\"ausentes\":[[60,119]]}"));
    /* tramo 1: el bloque 0 se grabó 30 s antes de recibir la hora → T − 30 000, "corregida" */
    char esperado[160];
    snprintf(esperado, sizeof esperado, "{\"a\":0,\"b\":59,\"t_ini\":%llu,\"t_fin\":%llu,\"hora\":1}",
             (unsigned long long)(T - 30000), (unsigned long long)(T + 29000));
    TEST_ASSERT_NOT_NULL(strstr(J, esperado));
    /* tramo 2: otro encendido sin hora: estimada desde el tramo con hora más cercano */
    TEST_ASSERT_NOT_NULL(strstr(J, "\"a\":120,\"b\":140,"));
    TEST_ASSERT_NOT_NULL(strstr(J, "\"hora\":2}"));
}

void test_presion_y_eventos(void)
{
    for (uint32_t s = 0; s < 3; s++) {
        bloque_t b;
        bloque_iniciar(&b, FLUJO_PRESION, PRES_FS_X10, s, T + 10000ull * s, 4, FE_HX711, 3);
        for (int i = 0; i < (s < 2 ? PRES_MUESTRAS_POR_BLOQUE : 50); i++) bloque_agregar_i32(&b, 100000 - i);
        bloque_cerrar(&b);
        TEST_ASSERT_EQUAL(DEP_OK, deposito_escribir(&D, &b));
    }
    bloque_t b;
    bloque_iniciar(&b, FLUJO_EVENTOS, 0, 0, T, sizeof(evento_t), FE_NINGUNO, 3);
    evento_t e; memset(&e, 0, sizeof e);
    e.id = 1; e.tipo = EV_PRESION; e.p.presion.codigo = PRES_OK; bloque_agregar_evento(&b, &e);
    e.id = 2; e.p.presion.codigo = PRES_ERR_MOVIMIENTO; bloque_agregar_evento(&b, &e);
    memset(&e, 0, sizeof e);
    e.id = 3; e.tipo = EV_ALARMA; e.p.alarma.activa = 1; bloque_agregar_evento(&b, &e);
    e.id = 4; e.p.alarma.activa = 0; bloque_agregar_evento(&b, &e);   /* término: no cuenta */
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL(DEP_OK, deposito_escribir(&D, &b));
    TEST_ASSERT_TRUE(informe_cobertura(&D, J, sizeof J) > 0);
    /* (125 + 125 + 50) muestras / 11,5 Hz = 26,1 s */
    TEST_ASSERT_EQUAL_STRING("3", campo("\"presion\":{\"bloques\":").c_str());
    TEST_ASSERT_EQUAL_STRING("26.1", campo("\"s\":").c_str());
    TEST_ASSERT_EQUAL_STRING("2", campo("\"mediciones\":").c_str());
    TEST_ASSERT_EQUAL_STRING("1", campo("\"correctas\":").c_str());
    TEST_ASSERT_EQUAL_STRING("4", campo("\"eventos\":{\"n\":").c_str());
    TEST_ASSERT_EQUAL_STRING("1", campo("\"alarmas\":").c_str());
    TEST_ASSERT_NOT_NULL(strstr(J, "\"sesiones\":[3]"));
}

void test_ecg_concatenado_y_espacio(void)
{
    for (uint32_t s = 0; s < 10; s++) if (s != 4) ecg(s, T + 1000ull * s);
    static uint8_t buf[INFORME_ECG_MAX * TAM_BLOQUE_ECG];
    const size_t n = informe_ecg(&D, 2, 5, buf, sizeof buf);            /* 2,3,5,6 (falta el 4) */
    TEST_ASSERT_EQUAL(4 * TAM_BLOQUE_ECG, n);
    cabecera_bloque_t c;
    memcpy(&c, buf + 2 * TAM_BLOQUE_ECG, sizeof c);
    TEST_ASSERT_EQUAL_UINT32(5, c.seq);
    TEST_ASSERT_TRUE(bloque_verificar(buf + 2 * TAM_BLOQUE_ECG, TAM_BLOQUE_ECG));
    TEST_ASSERT_EQUAL(TAM_BLOQUE_ECG, informe_ecg(&D, 0, 10, buf, TAM_BLOQUE_ECG + 100));   /* no cabe más */
    TEST_ASSERT_EQUAL(0, informe_cobertura(&D, J, 40));                   /* JSON truncado → 0 */
}

/* V11.7: sin bloques nuevos de presión ni de eventos, la consulta siguiente no relee la microSD;
 * con uno nuevo se recalcula. El ECG que sigue llegando no invalida esos totales. */
void test_totales_recordados_entre_consultas(void)
{
    auto evento = [](uint32_t seq, uint32_t id, bool alarma) {
        bloque_t b;
        bloque_iniciar(&b, FLUJO_EVENTOS, 0, seq, T + seq, sizeof(evento_t), FE_NINGUNO, 3);
        evento_t e; memset(&e, 0, sizeof e);
        e.id = id; e.tipo = alarma ? EV_ALARMA : EV_PRESION; e.p.alarma.activa = alarma ? 1 : 0;
        if (!alarma) e.p.presion.codigo = PRES_OK;
        bloque_agregar_evento(&b, &e);
        bloque_cerrar(&b);
        TEST_ASSERT_EQUAL(DEP_OK, deposito_escribir(&D, &b));
    };
    evento(0, 1, true);
    for (uint32_t s = 0; s < 5; s++) ecg(s, T + 1000ull * s);
    const uint32_t a0 = informe_memo_aciertos();
    TEST_ASSERT_TRUE(informe_cobertura(&D, J, sizeof J) > 0);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(a0, informe_memo_aciertos(), "la primera consulta lee la tarjeta");
    TEST_ASSERT_EQUAL_STRING("1", campo("\"alarmas\":").c_str());
    const std::string primero = J;

    TEST_ASSERT_TRUE(informe_cobertura(&D, J, sizeof J) > 0);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(a0 + 1, informe_memo_aciertos(), "la segunda no");
    TEST_ASSERT_EQUAL_STRING(primero.c_str(), J);

    for (uint32_t s = 5; s < 9; s++) ecg(s, T + 1000ull * s);            /* llega ECG: los totales valen */
    TEST_ASSERT_TRUE(informe_cobertura(&D, J, sizeof J) > 0);
    TEST_ASSERT_EQUAL_UINT32(a0 + 2, informe_memo_aciertos());
    TEST_ASSERT_NOT_NULL(strstr(J, "\"recibidos\":[[0,8]]"));

    evento(1, 2, true);                                                  /* otra alarma: se recalcula */
    TEST_ASSERT_TRUE(informe_cobertura(&D, J, sizeof J) > 0);
    TEST_ASSERT_EQUAL_UINT32(a0 + 2, informe_memo_aciertos());
    TEST_ASSERT_EQUAL_STRING("2", campo("\"eventos\":{\"n\":").c_str());
    TEST_ASSERT_EQUAL_STRING("2", campo("\"alarmas\":").c_str());
}

/* V11.8: la cobertura liviana dice lo mismo que la completa sobre los rangos, sin leer la tarjeta. */
void test_cobertura_liviana(void)
{
    for (uint32_t s = 0; s < 30; s++) ecg(s, T + 1000ull * s);
    for (uint32_t s = 45; s < 60; s++) ecg(s, T + 1000ull * s);          /* 30–44: aún no llega */
    deposito_marcar_ausentes(&D, 3, FLUJO_ECG, 60, 119);                  /* reinicio */
    for (uint32_t s = 120; s < 130; s++) ecg(s, T + 1000ull * s);
    deposito_marcar_ausentes(&D, 3, FLUJO_ECG, 130, 140);                 /* marca más allá del máximo */
    const uint32_t escritos = D.est.escritos;
    const size_t n = informe_cobertura_liviana(&D, J, sizeof J);
    TEST_ASSERT_TRUE(n > 0);
    printf("%s\n", J);
    TEST_ASSERT_NOT_NULL(strstr(J, "\"ecg\":{\"n\":55,\"max\":129,\"aus\":60,\"faltan\":15,"
                                   "\"recibidos\":[[0,29],[45,59],[120,129]],\"ausentes\":[[60,119],[130,140]]}"));
    TEST_ASSERT_NOT_NULL(strstr(J, "\"pre\":{\"n\":0,\"max\":-1,\"aus\":0,\"faltan\":0}"));
    TEST_ASSERT_NOT_NULL(strstr(J, "\"listas\":true"));
    TEST_ASSERT_EQUAL_UINT32(escritos, D.est.escritos);
    /* sin lugar para las listas: quedan los números */
    char chico[220];
    TEST_ASSERT_TRUE(informe_cobertura_liviana(&D, chico, sizeof chico) > 0);
    TEST_ASSERT_NOT_NULL(strstr(chico, "\"listas\":false"));
    TEST_ASSERT_NOT_NULL(strstr(chico, "\"faltan\":15"));
    TEST_ASSERT_NULL(strstr(chico, "recibidos"));
    /* sin sesión abierta */
    deposito_t *otro = (deposito_t *)calloc(1, sizeof(deposito_t));
    TEST_ASSERT_EQUAL(DEP_OK, deposito_iniciar(otro, RAIZ));
    TEST_ASSERT_TRUE(informe_cobertura_liviana(otro, J, sizeof J) > 0);
    TEST_ASSERT_EQUAL_STRING("{\"sesion\":null}", J);
    deposito_cerrar(otro);
    free(otro);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_tramos_con_cambio_de_hora_y_reinicio);
    RUN_TEST(test_presion_y_eventos);
    RUN_TEST(test_ecg_concatenado_y_espacio);
    RUN_TEST(test_totales_recordados_entre_consultas);
    RUN_TEST(test_cobertura_liviana);
    return UNITY_END();
}
