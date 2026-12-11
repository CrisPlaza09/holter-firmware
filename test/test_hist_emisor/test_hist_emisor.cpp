/* Tests del emisor del histórico (lib/hist_emisor) — pio test -e native -f test_hist_emisor
 * La "tarjeta" es un arreglo: tiene[seq] = el bloque existe; los demás son huecos. */
#include <unity.h>
#include <string.h>
#include "hist_emisor.h"

#define N_SEQ 400
static bool     tiene[FLUJO_N][N_SEQ];
static uint32_t disp[FLUJO_N];
static uint32_t lecturas;
static hist_emisor_t E;
static bloque_t B;

static int leer(void *, uint8_t f, uint32_t seq, bloque_t *out)
{
    lecturas++;
    if (seq >= disp[f]) return HIST_NO_AUN;
    if (seq >= N_SEQ || !tiene[f][seq]) return HIST_HUECO;
    bloque_iniciar(out, f, ECG_FS_HZ, seq, 1000ull * seq, f == FLUJO_ECG ? 2 : (f == FLUJO_PRESION ? 4 : (f == FLUJO_EVENTOS ? sizeof(evento_t) : sizeof(det_item_t))), FE_ECG_ADC_INTERNO, 7);
    if (f == FLUJO_ECG) bloque_agregar_i16(out, (int16_t)seq);
    bloque_cerrar(out);
    return HIST_LEIDO;
}
static uint32_t disponible(void *, uint8_t f) { return disp[f]; }

void setUp(void)
{
    memset(tiene, 0, sizeof tiene);
    memset(disp, 0, sizeof disp);
    lecturas = 0;
    hist_iniciar(&E, 7, leer, disponible, nullptr);
}
void tearDown(void) {}

static uint32_t seq_de(const bloque_t *b) { return bloque_cabecera_c(b)->seq; }

void test_rechaza_otra_sesion_y_rango_vacio(void)
{
    TEST_ASSERT_FALSE(hist_pedir(&E, FLUJO_ECG, 8, 0, 10, 0));
    TEST_ASSERT_FALSE(hist_pedir(&E, FLUJO_ECG, 7, 10, 10, 0));
    TEST_ASSERT_FALSE(hist_pedir(&E, FLUJO_N, 7, 0, 10, 0));
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, 0, &B));
}

void test_ventana_y_ack(void)
{
    for (int i = 0; i < N_SEQ; i++) tiene[FLUJO_ECG][i] = true;
    disp[FLUJO_ECG] = 300;
    TEST_ASSERT_TRUE(hist_pedir(&E, FLUJO_ECG, 7, 10, PEDIDO_ABIERTO, 0));
    for (uint32_t k = 0; k < HIST_VENTANA; k++) {
        TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 0, &B));
        TEST_ASSERT_EQUAL_UINT32(10 + k, seq_de(&B));
        TEST_ASSERT_TRUE(bloque_verificar(B.datos, bloque_largo(&B)));
    }
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, 100, &B));         /* ventana llena */
    hist_ack(&E, FLUJO_ECG, 10 + 19, 200);                          /* confirma 20 */
    for (int k = 0; k < 20; k++) TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 200, &B));
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, 200, &B));
    TEST_ASSERT_EQUAL_UINT32(10 + HIST_VENTANA + 19, seq_de(&B));
}

void test_retransmite_sin_ack(void)
{
    for (int i = 0; i < N_SEQ; i++) tiene[FLUJO_ECG][i] = true;
    disp[FLUJO_ECG] = 5;
    hist_pedir(&E, FLUJO_ECG, 7, 0, PEDIDO_ABIERTO, 0);
    for (int k = 0; k < 5; k++) hist_paso(&E, 0, &B);
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, HIST_REINTENTO_MS - 1, &B));
    TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, HIST_REINTENTO_MS, &B));   /* repite desde 0 */
    TEST_ASSERT_EQUAL_UINT32(0, seq_de(&B));
    TEST_ASSERT_EQUAL_UINT32(1, E.est.retransmisiones);
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, HIST_ABANDONO_MS, &B));      /* sin ningún ACK */
    TEST_ASSERT_FALSE(hist_activo(&E));
    TEST_ASSERT_EQUAL_UINT32(1, E.est.abandonados);
}

void test_huecos_en_una_marca(void)
{
    for (int i = 0; i < 10; i++) tiene[FLUJO_ECG][i] = true;
    for (int i = 71; i < 100; i++) tiene[FLUJO_ECG][i] = true;     /* [10, 70] en cero: reinicio */
    disp[FLUJO_ECG] = 100;
    hist_pedir(&E, FLUJO_ECG, 7, 8, 80, 0);
    TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 0, &B));
    TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 0, &B));
    TEST_ASSERT_EQUAL(HIST_MARCA, hist_paso(&E, 0, &B));
    uint32_t a, b;
    TEST_ASSERT_TRUE(hist_es_marca(&B, &a, &b));
    TEST_ASSERT_EQUAL_UINT32(10, a);
    TEST_ASSERT_EQUAL_UINT32(70, b);
    TEST_ASSERT_TRUE(bloque_verificar(B.datos, bloque_largo(&B)));
    TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 0, &B));          /* 71: 71 − 8 = 63 < 64 */
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, 0, &B));            /* la marca llenó la ventana (en seq) */
    hist_ack(&E, FLUJO_ECG, 70, 1);                                 /* el cuidador la guardó */
    for (int k = 0; k < 8; k++) TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 1, &B));   /* 72..79 */
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, 1, &B));            /* hasta = 80 (exclusivo) */
    hist_ack(&E, FLUJO_ECG, 79, 10);
    hist_paso(&E, 10, &B);
    TEST_ASSERT_FALSE(hist_activo(&E));
    TEST_ASSERT_EQUAL_UINT32(1, E.est.terminados);
    /* un bloque real no es marca */
    leer(nullptr, FLUJO_ECG, 3, &B);
    TEST_ASSERT_FALSE(hist_es_marca(&B, &a, &b));
}

void test_abierto_se_detiene_en_el_vivo_y_salta_lo_confirmado(void)
{
    for (int i = 0; i < N_SEQ; i++) tiene[FLUJO_ECG][i] = true;
    disp[FLUJO_ECG] = 50;
    hist_vivo(&E, FLUJO_ECG, 40);                 /* el vivo de esta conexión empezó en 40 */
    hist_vivo(&E, FLUJO_ECG, 41);                 /* solo cuenta el primero */
    hist_pedir(&E, FLUJO_ECG, 7, 20, PEDIDO_ABIERTO, 0);
    hist_ack(&E, FLUJO_ECG, 29, 0);               /* el cuidador ya tenía hasta 29 */
    int n = 0;
    while (hist_paso(&E, 0, &B) == HIST_BLOQUE) { TEST_ASSERT_TRUE(seq_de(&B) >= 30 && seq_de(&B) < 40); n++; }
    TEST_ASSERT_EQUAL(10, n);
    hist_ack(&E, FLUJO_ECG, 39, 5);
    hist_paso(&E, 5, &B);
    TEST_ASSERT_FALSE(hist_activo(&E));
}

void test_cerrado_dentro_del_vivo_y_espera_disponible(void)
{
    for (int i = 0; i < N_SEQ; i++) tiene[FLUJO_ECG][i] = true;
    disp[FLUJO_ECG] = 100;
    hist_vivo(&E, FLUJO_ECG, 50);
    hist_pedir(&E, FLUJO_ECG, 7, 120, 125, 0);    /* bloques del vivo perdidos, aún sin sincronizar */
    TEST_ASSERT_EQUAL(HIST_NADA, hist_paso(&E, 0, &B));
    TEST_ASSERT_TRUE(hist_activo(&E));
    disp[FLUJO_ECG] = 130;                        /* la portátil sincronizó */
    TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 1, &B));
    TEST_ASSERT_EQUAL_UINT32(120, seq_de(&B));
}

void test_turnos_entre_flujos_y_pedido_por_ctrl(void)
{
    for (int f = 0; f < FLUJO_N; f++) { for (int i = 0; i < N_SEQ; i++) tiene[f][i] = true; disp[f] = 100; }
    ctrl_msg_t m;
    memset(&m, 0, sizeof m);
    m.op = OP_PEDIR_DESDE; m.flujo = FLUJO_EVENTOS; m.desde_seq = 0; m.t_ms = (7ull << 32) | 3;
    TEST_ASSERT_TRUE(hist_pedir_ctrl(&E, &m, 0));
    m.flujo = FLUJO_ECG; m.t_ms = (7ull << 32) | PEDIDO_ABIERTO;
    TEST_ASSERT_TRUE(hist_pedir_ctrl(&E, &m, 0));
    m.t_ms = (9ull << 32) | 3;                    /* otra sesión */
    TEST_ASSERT_FALSE(hist_pedir_ctrl(&E, &m, 0));
    int evt = 0, ecg = 0;
    for (int k = 0; k < 6; k++) {
        TEST_ASSERT_EQUAL(HIST_BLOQUE, hist_paso(&E, 0, &B));
        if (bloque_cabecera_c(&B)->flujo == FLUJO_EVENTOS) evt++; else ecg++;
    }
    TEST_ASSERT_EQUAL(3, evt);                    /* intercalados: no espera a que termine el ECG */
    TEST_ASSERT_EQUAL(3, ecg);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rechaza_otra_sesion_y_rango_vacio);
    RUN_TEST(test_ventana_y_ack);
    RUN_TEST(test_retransmite_sin_ack);
    RUN_TEST(test_huecos_en_una_marca);
    RUN_TEST(test_abierto_se_detiene_en_el_vivo_y_salta_lo_confirmado);
    RUN_TEST(test_cerrado_dentro_del_vivo_y_espera_disponible);
    RUN_TEST(test_turnos_entre_flujos_y_pedido_por_ctrl);
    return UNITY_END();
}
