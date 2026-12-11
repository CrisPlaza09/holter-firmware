/* Tests de la pausa del histórico en lib/sincro (V11.7) — pio test -e native -f test_sincro
 * Los escenarios completos (con la portátil y el enlace) están en test_hist_sim; aquí se verifica,
 * mensaje a mensaje, lo que el cuidador le escribe a la portátil al pausar y al reanudar. */
#include <unity.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "sincro.h"
#include "hist_emisor.h"

static char RAIZ[128];
static deposito_t D;
static sincro_t S;
static sincro_salida_t O;
static const uint16_t SES = 4;

void setUp(void)
{
    snprintf(RAIZ, sizeof RAIZ, "/tmp/test_sincro_%d_%ld", (int)getpid(), (long)rand());
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_iniciar(&D, RAIZ));
    sincro_iniciar(&S);
}
void tearDown(void)
{
    deposito_cerrar(&D);
    char c[256]; snprintf(c, sizeof c, "rm -rf '%s'", RAIZ); (void)!system(c);
}

static void guardar(uint8_t flujo, uint32_t seq)
{
    bloque_t b;
    if (flujo == FLUJO_ECG) {
        bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, seq, 1000ull * seq, 2, FE_ECG_ADC_INTERNO, SES);
        for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(&b, (int16_t)(seq + i));
    } else {
        bloque_iniciar(&b, FLUJO_DETECTOR, ECG_FS_HZ, seq, 1000ull * seq, sizeof(det_item_t), FE_ECG_ADC_INTERNO, SES);
        det_item_t d; memset(&d, 0, sizeof d);
        bloque_agregar_det(&b, &d);
    }
    bloque_cerrar(&b);
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_escribir(&D, &b));
}

static void paso(uint32_t t)
{
    TEST_ASSERT_EQUAL_INT(DEP_OK, deposito_sincronizar(&D));
    sincro_paso(&S, &D, t, &O);
}

static const ctrl_msg_t *pedido_de(uint8_t flujo)
{
    for (int i = 0; i < O.n_pedidos; i++) if (O.pedidos[i].flujo == flujo) return &O.pedidos[i];
    return NULL;
}
static const ack_msg_t *ack_de(uint8_t flujo)
{
    for (int i = 0; i < O.n_acks; i++) if (O.acks[i].flujo == flujo) return &O.acks[i];
    return NULL;
}
static uint32_t hasta_de(const ctrl_msg_t *m) { return (uint32_t)(m->t_ms & 0xFFFFFFFFull); }

/* Conexión con el ECG 0–9 ya guardado y el vivo empezando en 100: queda el pedido abierto desde 10 */
static void conectar_con_atraso(void)
{
    for (uint32_t s = 0; s < 10; s++) guardar(FLUJO_ECG, s);
    sincro_conectado(&S, 0);
    guardar(FLUJO_ECG, 100);
    sincro_vivo(&S, SES, FLUJO_ECG, 100, 0);
    paso(500);
    const ctrl_msg_t *p = pedido_de(FLUJO_ECG);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_UINT32(10, p->desde_seq);
    TEST_ASSERT_EQUAL_UINT32(PEDIDO_ABIERTO, hasta_de(p));
}

/* Con parte del pedido ya recibida: reemplazo de 1 seq en la marca + su ACK, en el mismo paso. */
void test_pausar_reemplaza_el_pedido_y_lo_cierra(void)
{
    conectar_con_atraso();
    for (uint32_t s = 10; s < 40; s++) { guardar(FLUJO_ECG, s); sincro_hist(&S, FLUJO_ECG, false, 600); }
    paso(1000);
    TEST_ASSERT_EQUAL_UINT32(39, ack_de(FLUJO_ECG)->hasta_seq);

    sincro_pausar(&S, true);
    paso(1500);
    const ctrl_msg_t *p = pedido_de(FLUJO_ECG);
    TEST_ASSERT_NOT_NULL_MESSAGE(p, "al pausar se reemplaza el pedido en curso");
    TEST_ASSERT_EQUAL_UINT8(OP_PEDIR_DESDE, p->op);
    TEST_ASSERT_EQUAL_UINT32(39, p->desde_seq);
    TEST_ASSERT_EQUAL_UINT32(40, hasta_de(p));
    TEST_ASSERT_EQUAL_UINT16(SES, (uint16_t)(p->t_ms >> 32));
    TEST_ASSERT_NOT_NULL(ack_de(FLUJO_ECG));
    TEST_ASSERT_EQUAL_UINT32(39, ack_de(FLUJO_ECG)->hasta_seq);
    TEST_ASSERT_EQUAL_UINT8(SINCRO_LIBRE, S.f[FLUJO_ECG].estado);
    TEST_ASSERT_FALSE(sincro_activo(&S));

    /* la portátil real, con ese pedido y ese ACK, termina sin enviar nada */
    hist_emisor_t H;
    auto leer = [](void *, uint8_t, uint32_t, bloque_t *) -> int { return HIST_LEIDO; };
    auto disp = [](void *, uint8_t) -> uint32_t { return 95; };
    hist_iniciar(&H, SES, leer, disp, NULL);
    TEST_ASSERT_TRUE(hist_pedir(&H, FLUJO_ECG, SES, 10, PEDIDO_ABIERTO, 0));
    TEST_ASSERT_TRUE(hist_pedir_ctrl(&H, p, 1500));
    hist_ack(&H, FLUJO_ECG, ack_de(FLUJO_ECG)->hasta_seq, 1500);
    static bloque_t b;
    TEST_ASSERT_EQUAL_INT(HIST_NADA, hist_paso(&H, 1510, &b));
    TEST_ASSERT_FALSE(hist_activo(&H));
    TEST_ASSERT_EQUAL_UINT32(0, H.est.bloques);
}

/* En pausa no sale nada: ni pedidos, ni ACK, ni la revisión de huecos. */
void test_en_pausa_no_pide_ni_confirma(void)
{
    conectar_con_atraso();
    sincro_pausar(&S, true);
    paso(1000);
    for (uint32_t t = 1500; t < 60000; t += 500) {
        if (t % 1000 == 0) { guardar(FLUJO_ECG, 100 + t / 1000); sincro_vivo(&S, SES, FLUJO_ECG, 100 + t / 1000, t); }
        paso(t);
        if (t > 14000) {                             /* tras vencer el reemplazo sin respuesta (12 s) */
            TEST_ASSERT_EQUAL_UINT8(0, O.n_pedidos);
            TEST_ASSERT_EQUAL_UINT8(0, O.n_acks);
        }
    }
    TEST_ASSERT_FALSE(sincro_activo(&S));
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, S.f[FLUJO_ECG].sin_respuesta, "el reemplazo vencido no cuenta como 'sin respuesta'");
    TEST_ASSERT_EQUAL_UINT32(0, S.est.desistidos);
}

/* Sin nada recibido del pedido: el reemplazo es el primer seq pedido, sin ACK. */
void test_pausar_sin_nada_recibido(void)
{
    conectar_con_atraso();
    sincro_pausar(&S, true);
    paso(1000);
    const ctrl_msg_t *p = pedido_de(FLUJO_ECG);
    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL_UINT32(10, p->desde_seq);
    TEST_ASSERT_EQUAL_UINT32(11, hasta_de(p));
    TEST_ASSERT_NULL(ack_de(FLUJO_ECG));
    /* si ese bloque llega, se confirma y el reemplazo termina */
    guardar(FLUJO_ECG, 10);
    sincro_hist(&S, FLUJO_ECG, false, 1200);
    paso(1500);
    TEST_ASSERT_EQUAL_UINT32(10, ack_de(FLUJO_ECG)->hasta_seq);
    TEST_ASSERT_FALSE(sincro_activo(&S));
}

/* Al reanudar: el abierto interrumpido se repite desde la marca + 1, de inmediato. */
void test_reanudar_retoma_desde_la_marca(void)
{
    conectar_con_atraso();
    for (uint32_t s = 10; s < 40; s++) { guardar(FLUJO_ECG, s); sincro_hist(&S, FLUJO_ECG, false, 600); }
    sincro_pausar(&S, true);
    paso(1000);
    paso(1500);
    sincro_pausar(&S, false);
    paso(2000);
    const ctrl_msg_t *p = pedido_de(FLUJO_ECG);
    TEST_ASSERT_NOT_NULL_MESSAGE(p, "al reanudar se pide en el mismo paso");
    TEST_ASSERT_EQUAL_UINT32(40, p->desde_seq);
    TEST_ASSERT_EQUAL_UINT32(PEDIDO_ABIERTO, hasta_de(p));
    for (uint32_t s = 40; s < 100; s++) { guardar(FLUJO_ECG, s); sincro_hist(&S, FLUJO_ECG, false, 2100); }
    paso(2500);
    TEST_ASSERT_EQUAL_UINT32(100, ack_de(FLUJO_ECG)->hasta_seq);
    TEST_ASSERT_EQUAL_UINT8(SINCRO_LIBRE, S.f[FLUJO_ECG].estado);
}

/* Un hueco del vivo (pedido cerrado ya terminado el abierto) también espera a que termine la pausa. */
void test_los_huecos_esperan_a_reanudar(void)
{
    for (uint32_t s = 0; s < 50; s++) if (s < 20 || s > 24) guardar(FLUJO_ECG, s);   /* falta 20–24 */
    sincro_conectado(&S, 0);
    sincro_vivo(&S, SES, FLUJO_ECG, 0, 0);
    paso(500);                                       /* abierto desde 20 … */
    paso(1000);                                      /* … que termina: la marca desde 20 no existe, pero hay vivo en 0 */
    sincro_pausar(&S, true);
    for (uint32_t t = 1500; t < 40000; t += 500) paso(t);
    TEST_ASSERT_FALSE(sincro_activo(&S));
    sincro_pausar(&S, false);
    paso(40000);
    const ctrl_msg_t *p = pedido_de(FLUJO_ECG);
    TEST_ASSERT_NOT_NULL_MESSAGE(p, "al reanudar se revisan los huecos sin esperar los 10 s");
    TEST_ASSERT_EQUAL_UINT32(20, p->desde_seq);
}

/* La pausa se conserva al reconectar (la página sigue abierta): no se pide el abierto. */
void test_la_pausa_sobrevive_a_la_reconexion(void)
{
    conectar_con_atraso();
    sincro_pausar(&S, true);
    paso(1000);
    sincro_desconectado(&S);
    sincro_conectado(&S, 5000);
    guardar(FLUJO_ECG, 200);
    sincro_vivo(&S, SES, FLUJO_ECG, 200, 5000);
    for (uint32_t t = 5500; t < 9000; t += 500) { paso(t); TEST_ASSERT_EQUAL_UINT8(0, O.n_pedidos); }
    TEST_ASSERT_TRUE(sincro_pausado(&S));
    sincro_pausar(&S, false);
    paso(9000);
    TEST_ASSERT_NOT_NULL(pedido_de(FLUJO_ECG));
    TEST_ASSERT_EQUAL_UINT32(10, pedido_de(FLUJO_ECG)->desde_seq);
    TEST_ASSERT_EQUAL_UINT32(PEDIDO_ABIERTO, hasta_de(pedido_de(FLUJO_ECG)));
}

/* Pausar y reanudar entre dos pasos no cambia nada (no se emite un reemplazo inútil). */
void test_pausa_que_no_alcanza_a_aplicarse(void)
{
    conectar_con_atraso();
    sincro_pausar(&S, true);
    sincro_pausar(&S, false);
    paso(1000);
    TEST_ASSERT_EQUAL_UINT8(0, O.n_pedidos);
    TEST_ASSERT_EQUAL_UINT8(SINCRO_PIDIENDO, S.f[FLUJO_ECG].estado);
    TEST_ASSERT_EQUAL_UINT32(PEDIDO_ABIERTO, S.f[FLUJO_ECG].hasta);
    TEST_ASSERT_EQUAL_UINT32(0, S.est.pausas);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_pausar_reemplaza_el_pedido_y_lo_cierra);
    RUN_TEST(test_en_pausa_no_pide_ni_confirma);
    RUN_TEST(test_pausar_sin_nada_recibido);
    RUN_TEST(test_reanudar_retoma_desde_la_marca);
    RUN_TEST(test_los_huecos_esperan_a_reanudar);
    RUN_TEST(test_la_pausa_sobrevive_a_la_reconexion);
    RUN_TEST(test_pausa_que_no_alcanza_a_aplicarse);
    return UNITY_END();
}
