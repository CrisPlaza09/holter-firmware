/* Tests del depósito del nodo cuidador (V10) — pio test -e native -f test_deposito
 * Trabaja en una carpeta temporal del PC con las mismas funciones de C que usa la ESP32. */
#include <unity.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "deposito.h"
#include "almacen.h"

static char RAIZ[128];
static deposito_t D;

static void borrar(const char *dir) { char c[256]; snprintf(c, sizeof c, "rm -rf '%s'", dir); (void)!system(c); }

void setUp(void)
{
    snprintf(RAIZ, sizeof RAIZ, "/tmp/test_deposito_%d", (int)getpid());
    borrar(RAIZ);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(&D, RAIZ));
}
void tearDown(void) { deposito_cerrar(&D); borrar(RAIZ); }

/* Bloque ECG con una rampa que depende del seq (para reconocerlo al leer) */
static void ecg(bloque_t *b, uint16_t sesion, uint32_t seq)
{
    bloque_iniciar(b, FLUJO_ECG, 250, seq, 1790000000000ull + 1000ull * seq, 2, FE_ECG_ADC_INTERNO, sesion);
    for (int i = 0; i < 250; i++) bloque_agregar_i16(b, (int16_t)(seq * 3 + i));
    bloque_cerrar(b);
}

void test_escritura_desordenada_y_lectura(void)
{
    bloque_t b, r;
    /* vivo de 30 a 44 primero, después el histórico 0–29 (orden inverso) */
    for (uint32_t s = 30; s < 45; s++) { ecg(&b, 7, s); TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b)); }
    for (int s = 29; s >= 0; s--) { ecg(&b, 7, (uint32_t)s); TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b)); }
    uint32_t m = 0;
    TEST_ASSERT_TRUE(deposito_marca(&D, FLUJO_ECG, 0, &m));
    TEST_ASSERT_EQUAL_UINT32(44, m);
    for (uint32_t s = 0; s < 45; s++) {
        TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(&D, 7, FLUJO_ECG, s, &r));
        TEST_ASSERT_EQUAL_INT16((int16_t)(s * 3 + 100), bloque_leer_i16(&r, 100));
    }
    TEST_ASSERT_EQUAL_INT(DEP_ERR_NO_DISPONIBLE, deposito_leer(&D, 7, FLUJO_ECG, 45, &r));
}

void test_repetido_no_se_reescribe(void)
{
    bloque_t b;
    ecg(&b, 1, 5);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b));
    TEST_ASSERT_EQUAL_INT(DEP_REPETIDO, deposito_escribir(&D, &b));
    TEST_ASSERT_EQUAL_UINT32(1, D.est.escritos);
    TEST_ASSERT_EQUAL_UINT32(1, D.est.repetidos);
}

void test_bloque_corrupto_se_rechaza(void)
{
    bloque_t b;
    ecg(&b, 1, 0);
    b.datos[100] ^= 0x40;                                   /* un bit dañado: el CRC32 no calza */
    TEST_ASSERT_EQUAL_INT(DEP_ERR_BLOQUE, deposito_escribir(&D, &b));
    uint32_t m;
    TEST_ASSERT_FALSE(deposito_marca(&D, FLUJO_ECG, 0, &m));
}

/* Lo sincronizado sobrevive a un reinicio del cuidador (la demo: apagarlo y volver a encenderlo) */
void test_rangos_sobreviven_al_reinicio(void)
{
    bloque_t b, r;
    for (uint32_t s = 0; s < 30; s++) { ecg(&b, 3, s); deposito_escribir(&D, &b); }
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_sincronizar(&D));
    for (uint32_t s = 30; s < 35; s++) { ecg(&b, 3, s); deposito_escribir(&D, &b); }   /* sin sincronizar */
    deposito_t *otro = (deposito_t *)malloc(sizeof(deposito_t));
    /* "corte": se abandona D sin cerrar y se abre otro depósito sobre la misma tarjeta */
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(otro, RAIZ));
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_abrir_sesion(otro, 3));
    uint32_t m = 0;
    TEST_ASSERT_TRUE(deposito_marca(otro, FLUJO_ECG, 0, &m));
    TEST_ASSERT_EQUAL_UINT32(29, m);                        /* lo no sincronizado se volverá a pedir */
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(otro, 3, FLUJO_ECG, 29, &r));
    deposito_cerrar(otro);
    free(otro);
}

/* Las dos copias de los rangos: la más nueva válida gana; una copia dañada no rompe nada */
void test_copia_de_rangos_dañada(void)
{
    bloque_t b;
    for (uint32_t s = 0; s < 10; s++) { ecg(&b, 4, s); deposito_escribir(&D, &b); }
    deposito_sincronizar(&D);                               /* versión 1 → A */
    for (uint32_t s = 10; s < 20; s++) { ecg(&b, 4, s); deposito_escribir(&D, &b); }
    deposito_sincronizar(&D);                               /* versión 2 → B */
    char ruta[256];
    snprintf(ruta, sizeof ruta, "%s/S0004/RANGOS_B.BIN", RAIZ);
    FILE *f = fopen(ruta, "r+b"); fseek(f, 12, SEEK_SET); fputc(0x55, f); fclose(f);   /* corte a mitad */
    deposito_t *otro = (deposito_t *)malloc(sizeof(deposito_t));
    deposito_iniciar(otro, RAIZ);
    deposito_abrir_sesion(otro, 4);
    uint32_t m = 0;
    TEST_ASSERT_TRUE(deposito_marca(otro, FLUJO_ECG, 0, &m));
    TEST_ASSERT_EQUAL_UINT32(9, m);                         /* vuelve a la copia A, la anterior */
    deposito_cerrar(otro);
    free(otro);
}

/* Huecos reales (la portátil se reinició): la marca los salta */
void test_ausentes_y_marca(void)
{
    bloque_t b;
    for (uint32_t s = 0; s < 10; s++) { ecg(&b, 2, s); deposito_escribir(&D, &b); }
    for (uint32_t s = 71; s < 80; s++) { ecg(&b, 2, s); deposito_escribir(&D, &b); }
    uint32_t m = 0;
    deposito_marca(&D, FLUJO_ECG, 0, &m);
    TEST_ASSERT_EQUAL_UINT32(9, m);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_marcar_ausentes(&D, 2, FLUJO_ECG, 10, 70));
    deposito_marca(&D, FLUJO_ECG, 0, &m);
    TEST_ASSERT_EQUAL_UINT32(79, m);
}

/* Varias sesiones y el mismo formato de casillas que lib/almacen */
void test_sesiones_y_formato(void)
{
    bloque_t b;
    ecg(&b, 12, 3600); deposito_escribir(&D, &b);           /* segundo archivo (índice 1) */
    ecg(&b, 5, 0);     deposito_escribir(&D, &b);
    deposito_sincronizar(&D);
    uint16_t lista[8];
    TEST_ASSERT_EQUAL_INT(2, deposito_sesiones(&D, lista, 8));
    TEST_ASSERT_EQUAL_UINT16(5, lista[0]);
    TEST_ASSERT_EQUAL_UINT16(12, lista[1]);
    char ruta[256];
    snprintf(ruta, sizeof ruta, "%s/S0012/ECG00001.BIN", RAIZ);
    FILE *f = fopen(ruta, "rb");
    TEST_ASSERT_NOT_NULL(f);
    fseek(f, 0, SEEK_END);
    TEST_ASSERT_EQUAL_INT(almacen_casilla(FLUJO_ECG), (int)ftell(f));   /* casilla de 532 B */
    fclose(f);
}

/* ------------------------------------------------------------ V11.7 */

static void det(bloque_t *b, uint16_t sesion, uint32_t seq)
{
    bloque_iniciar(b, FLUJO_DETECTOR, 250, seq, 1790000000000ull + 1000ull * seq, sizeof(det_item_t), FE_ECG_ADC_INTERNO, sesion);
    det_item_t d; memset(&d, 0, sizeof d);
    d.resumen.tipo = DET_RESUMEN; d.resumen.fc_x10 = (uint16_t)(600 + seq);
    bloque_agregar_det(b, &d);
    bloque_cerrar(b);
}
static void evt(bloque_t *b, uint16_t sesion, uint32_t seq)
{
    bloque_iniciar(b, FLUJO_EVENTOS, 0, seq, 1790000000000ull + 1000ull * seq, sizeof(evento_t), FE_NINGUNO, sesion);
    evento_t e; memset(&e, 0, sizeof e);
    e.id = 100 + seq;
    bloque_agregar_evento(b, &e);
    bloque_cerrar(b);
}
static int abiertos(void) { int n = 0; for (int f = 0; f < FLUJO_N; f++) if (D.f[f]) n++; return n; }

/* Con 2 archivos a la vez (lo que permite montar la microSD con 3 en vez de 5): tres flujos
 * alternados se guardan y se leen igual, y lo sincronizado sobrevive a un reinicio. */
void test_limite_de_archivos_abiertos(void)
{
    bloque_t b, r;
    deposito_limitar_abiertos(&D, 2);
    for (uint32_t s = 0; s < 40; s++) {
        ecg(&b, 5, s); TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b));
        TEST_ASSERT_TRUE(abiertos() <= 2);
        det(&b, 5, s); TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b));
        TEST_ASSERT_TRUE(abiertos() <= 2);
        if (s % 4 == 0) { evt(&b, 5, s / 4); TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b)); }
        TEST_ASSERT_TRUE(abiertos() <= 2);
    }
    /* ECG y DET solos no se cierran entre sí: solo el tercer flujo obliga a reabrir */
    TEST_ASSERT_TRUE(D.est.cierres_lru >= 10);
    /* cada bloque de eventos cuesta 3 cierres: sale ECG, al volver ECG sale DET y al volver DET sale EVT */
    TEST_ASSERT_EQUAL_UINT32(3 * 10, D.est.cierres_lru);
    TEST_ASSERT_EQUAL_UINT32(0, D.est.errores_es);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_sincronizar(&D));
    for (uint32_t s = 0; s < 40; s++) {
        TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(&D, 5, FLUJO_ECG, s, &r));
        TEST_ASSERT_EQUAL_INT16((int16_t)(s * 3 + 7), bloque_leer_i16(&r, 7));
        TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(&D, 5, FLUJO_DETECTOR, s, &r));
        TEST_ASSERT_EQUAL_UINT32(s, bloque_cabecera_c(&r)->seq);
        TEST_ASSERT_TRUE(abiertos() <= 2);
    }
    for (uint32_t s = 0; s < 10; s++) TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(&D, 5, FLUJO_EVENTOS, s, &r));

    deposito_t *otro = (deposito_t *)malloc(sizeof(deposito_t));        /* "reinicio" sin cerrar */
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(otro, RAIZ));
    deposito_limitar_abiertos(otro, 2);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_abrir_sesion(otro, 5));
    uint32_t m = 0;
    TEST_ASSERT_TRUE(deposito_marca(otro, FLUJO_ECG, 0, &m));      TEST_ASSERT_EQUAL_UINT32(39, m);
    TEST_ASSERT_TRUE(deposito_marca(otro, FLUJO_DETECTOR, 0, &m)); TEST_ASSERT_EQUAL_UINT32(39, m);
    TEST_ASSERT_TRUE(deposito_marca(otro, FLUJO_EVENTOS, 0, &m));  TEST_ASSERT_EQUAL_UINT32(9, m);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(otro, 5, FLUJO_ECG, 39, &r));
    deposito_cerrar(otro);
    free(otro);
}

/* Bajar el límite con archivos ya abiertos cierra los que sobran; con 1 también funciona. */
void test_limite_de_un_archivo(void)
{
    bloque_t b, r;
    ecg(&b, 2, 0); deposito_escribir(&D, &b);
    det(&b, 2, 0); deposito_escribir(&D, &b);
    evt(&b, 2, 0); deposito_escribir(&D, &b);
    TEST_ASSERT_EQUAL_INT(3, abiertos());
    deposito_limitar_abiertos(&D, 1);
    TEST_ASSERT_EQUAL_INT(1, abiertos());
    TEST_ASSERT_NOT_NULL_MESSAGE(D.f[FLUJO_EVENTOS], "queda abierto el último que se usó");
    for (uint32_t s = 1; s < 10; s++) {
        ecg(&b, 2, s); deposito_escribir(&D, &b);
        det(&b, 2, s); deposito_escribir(&D, &b);
        TEST_ASSERT_EQUAL_INT(1, abiertos());
    }
    for (uint32_t s = 0; s < 10; s++) {
        TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(&D, 2, FLUJO_ECG, s, &r));
        TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_leer(&D, 2, FLUJO_DETECTOR, s, &r));
    }
}

/* La copia más nueva de los rangos está dañada: se usa la otra (V11.7: sin temporales en RAM). */
void test_rangos_copia_nueva_danada(void)
{
    bloque_t b;
    for (uint32_t s = 0; s < 10; s++) { ecg(&b, 9, s); deposito_escribir(&D, &b); }
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_sincronizar(&D));            /* versión 1 → RANGOS_A: 0–9  */
    for (uint32_t s = 10; s < 20; s++) { ecg(&b, 9, s); deposito_escribir(&D, &b); }
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_sincronizar(&D));            /* versión 2 → RANGOS_B: 0–19 */
    for (uint32_t s = 20; s < 30; s++) { ecg(&b, 9, s); deposito_escribir(&D, &b); }
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_sincronizar(&D));            /* versión 3 → RANGOS_A: 0–29 */
    deposito_cerrar(&D);

    uint32_t m = 0;
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(&D, RAIZ));
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_abrir_sesion(&D, 9));
    TEST_ASSERT_TRUE(deposito_marca(&D, FLUJO_ECG, 0, &m));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(29, m, "sanas las dos: la más nueva (A, versión 3)");
    TEST_ASSERT_EQUAL_UINT32(3, D.version_rangos);
    deposito_cerrar(&D);

    char ruta[200];
    snprintf(ruta, sizeof ruta, "%s/S0009/RANGOS_A.BIN", RAIZ);         /* corte a media escritura de A */
    FILE *f = fopen(ruta, "r+b");
    TEST_ASSERT_NOT_NULL(f);
    fseek(f, 14, SEEK_SET);
    const uint8_t basura[4] = {0xFF, 0xFF, 0xFF, 0x7F};
    fwrite(basura, 1, 4, f);
    fclose(f);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(&D, RAIZ));
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_abrir_sesion(&D, 9));
    TEST_ASSERT_TRUE(deposito_marca(&D, FLUJO_ECG, 0, &m));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(19, m, "A dañada: vale B (versión 2); nunca afirma tener 20–29");
    TEST_ASSERT_EQUAL_UINT32(2, D.version_rangos);
    deposito_cerrar(&D);

    snprintf(ruta, sizeof ruta, "%s/S0009/RANGOS_B.BIN", RAIZ);         /* y B truncada */
    TEST_ASSERT_EQUAL_INT(0, truncate(ruta, 20));
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(&D, RAIZ));
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_abrir_sesion(&D, 9));
    TEST_ASSERT_FALSE_MESSAGE(deposito_marca(&D, FLUJO_ECG, 0, &m), "sin copia válida: vacío (se vuelve a pedir todo)");
    TEST_ASSERT_EQUAL_UINT32(0, D.version_rangos);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_escritura_desordenada_y_lectura);
    RUN_TEST(test_repetido_no_se_reescribe);
    RUN_TEST(test_bloque_corrupto_se_rechaza);
    RUN_TEST(test_rangos_sobreviven_al_reinicio);
    RUN_TEST(test_copia_de_rangos_dañada);
    RUN_TEST(test_ausentes_y_marca);
    RUN_TEST(test_sesiones_y_formato);
    RUN_TEST(test_limite_de_archivos_abiertos);
    RUN_TEST(test_limite_de_un_archivo);
    RUN_TEST(test_rangos_copia_nueva_danada);
    return UNITY_END();
}
