/* Tests de los modos del nodo cuidador (V11.7) — pio test -e native -f test_modo_cuidador */
#include <unity.h>
#include <string.h>
#include "modo_cuidador.h"

static modo_cuidador_t M;
static modo_entradas_t E;
static modo_salida_t   O;
static uint32_t        T;

static void iniciar(uint8_t politica, uint32_t t0 = 1000)
{
    const modo_config_t c = modo_config_defecto(politica);
    T = t0;
    modo_iniciar(&M, &c, T);
    memset(&E, 0, sizeof E);
    modo_paso(&M, &E, T, &O);
}

/* Avanza `ms` llamando cada 10 ms, como el main */
static void correr(uint32_t ms)
{
    for (uint32_t k = 0; k < ms; k += 10) { T += 10; modo_paso(&M, &E, T, &O); }
}

static void apretar(void) { E.boton = true; correr(100); E.boton = false; correr(100); }

void setUp(void) {}
void tearDown(void) {}

/* ------------------------------------------------------------ política automática */

void test_auto_arranca_en_recoleccion_con_wifi(void)
{
    iniciar(MODO_AUTO);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
    TEST_ASSERT_TRUE_MESSAGE(O.wifi, "en automático el WiFi no se apaga nunca");
    TEST_ASSERT_FALSE(O.led);
    TEST_ASSERT_TRUE_MESSAGE(O.cambio, "el primer paso informa el estado inicial");
    correr(60000);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_FALSE(O.cambio);
}

/* V11.8: un equipo se asocia a la red → histórico en pausa todo el tiempo que siga; se va → libre. */
void test_auto_pausa_mientras_hay_alguien(void)
{
    iniciar(MODO_AUTO);
    E.estaciones = 1;
    correr(10);
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    TEST_ASSERT_TRUE(O.cambio);
    TEST_ASSERT_TRUE(O.led);
    correr(20 * 60000);                              /* 20 min mirando la página */
    E.navegadores = 1;
    correr(5 * 60000);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_HIST_PAUSADO, O.historico, "sigue en pausa mientras haya alguien");
    TEST_ASSERT_UINT32_WITHIN(100, 5 * 60000, O.pausa_ms);      /* le quedan 5 min antes del tope */
    E.estaciones = 0; E.navegadores = 0;             /* se desconecta */
    correr(10);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
    TEST_ASSERT_EQUAL_UINT32(1, M.n_pausas);
}

/* Los pedidos HTTP mantienen la presencia 15 s después del último (el equipo pudo irse sin que el
 * punto de acceso lo note todavía). */
void test_auto_pedidos_mantienen_la_pausa(void)
{
    iniciar(MODO_AUTO);
    for (int k = 0; k < 20; k++) {
        modo_actividad(&M, T);
        correr(5000);
        TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
        TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    }
    modo_carga(&M, T);
    correr(14900);                                   /* 14,9 s desde el último */
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    TEST_ASSERT_TRUE(O.restante_ms <= 200);
    correr(200);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
    TEST_ASSERT_EQUAL_UINT32(0, O.restante_ms);
}

/* Tope: un celular olvidado en la red 30 min → el histórico avanza frenado; al irse y volver, pausa otra vez. */
void test_auto_tope_de_la_pausa(void)
{
    iniciar(MODO_AUTO);
    E.estaciones = 1;
    correr(30 * 60000 - 100);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    correr(200);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_HIST_FRENADO, O.historico, "tras 30 min de presencia continua, frenado");
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    correr(3600000);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_FRENADO, O.historico);
    E.estaciones = 0;
    correr(10);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
    E.estaciones = 1;
    correr(10);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_HIST_PAUSADO, O.historico, "la cuenta del tope empieza de nuevo");
    TEST_ASSERT_EQUAL_UINT32(2, M.n_entradas);
}

void test_auto_sin_tope(void)
{
    modo_config_t c = modo_config_defecto(MODO_AUTO);
    c.t_visual_max_ms = 0;
    T = 0;
    modo_iniciar(&M, &c, T);
    memset(&E, 0, sizeof E);
    E.navegadores = 1;
    correr(3 * 3600000);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    TEST_ASSERT_EQUAL_UINT32(MODO_SIN_LIMITE, O.pausa_ms);
}

/* En automático el botón no hace nada (no hay hardware que confirmar). */
void test_auto_ignora_el_boton(void)
{
    iniciar(MODO_AUTO);
    apretar();
    modo_pulsar(&M);
    correr(100);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_TRUE(O.wifi);
}

/* El contador de milisegundos se desborda (49,7 días): los plazos siguen bien. */
void test_auto_desborde_de_millis(void)
{
    iniciar(MODO_AUTO, 0xFFFFFFFFu - 2000);
    modo_actividad(&M, T);
    correr(4000);                                    /* cruza el desborde */
    TEST_ASSERT_TRUE(T < 5000);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    correr(11100);                                   /* 15,1 s desde la actividad */
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
}

/* Un aviso viejo no revive cuando el contador da la vuelta completa. */
void test_auto_aviso_vencido_no_revive(void)
{
    iniciar(MODO_AUTO);
    modo_carga(&M, T);
    correr(20000);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    T += 0xFFFFFFFFu - 20000 + 2;                    /* casi una vuelta: T queda 1 ms después de la carga */
    modo_paso(&M, &E, T, &O);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
}

/* ------------------------------------------------------------ política con botón (nivel 2) */

void test_boton_arranca_con_wifi_apagado(void)
{
    iniciar(MODO_BOTON);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_FALSE(O.wifi);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
    TEST_ASSERT_FALSE(O.led);
}

void test_boton_entra_y_sale(void)
{
    iniciar(MODO_BOTON);
    apretar();
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_TRUE(O.wifi);
    TEST_ASSERT_TRUE(O.led);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_PAUSADO, O.historico);
    correr(3000);
    apretar();
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_FALSE(O.wifi);
    TEST_ASSERT_EQUAL_UINT8(MODO_HIST_LIBRE, O.historico);
}

/* Rebotes de 5 ms durante 30 ms y luego firme: una sola pulsación. Un pulso de 20 ms: ninguna. */
void test_boton_antirrebote(void)
{
    iniciar(MODO_BOTON);
    for (int k = 0; k < 6; k++) { E.boton = !E.boton; correr(10); }   /* termina suelto */
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    E.boton = true; correr(20); E.boton = false; correr(200);          /* ruido corto */
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_RECOLECCION, O.modo, "un pulso más corto que el antirrebote no cuenta");
    for (int k = 0; k < 5; k++) { E.boton = !E.boton; correr(10); }   /* rebota y queda apretado */
    correr(500);                                                       /* mantenido medio segundo */
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, M.n_entradas, "mantener apretado no repite");
    for (int k = 0; k < 5; k++) { E.boton = !E.boton; correr(10); }   /* rebota al soltar */
    correr(500);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_VISUALIZACION, O.modo, "soltar no cuenta como otra pulsación");
}

void test_boton_apretado_al_arrancar_no_cuenta(void)
{
    const modo_config_t c = modo_config_defecto(MODO_BOTON);
    T = 0;
    modo_iniciar(&M, &c, T);
    memset(&E, 0, sizeof E);
    E.boton = true;
    correr(2000);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    E.boton = false; correr(200);
    apretar();
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
}

/* Nadie se conecta: vuelve sola a RECOLECCIÓN a los 10 min. */
void test_boton_vence_sin_presencia(void)
{
    iniciar(MODO_BOTON);
    modo_pulsar(&M);                                 /* comando por serie */
    correr(10);
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_UINT32_WITHIN(50, 600000, O.restante_ms);
    correr(599000);
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_UINT32_WITHIN(50, 990, O.restante_ms);
    correr(1100);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);
    TEST_ASSERT_FALSE(O.wifi);
    TEST_ASSERT_TRUE(O.restante_ms == 0);
}

/* Con un navegador conectado el plazo se renueva; al irse, corren los 10 min; tope total de 30. */
void test_boton_se_alarga_con_navegador_hasta_el_tope(void)
{
    iniciar(MODO_BOTON);
    modo_pulsar(&M);
    correr(10);
    E.estaciones = 1; E.navegadores = 1;
    correr(15 * 60000);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_VISUALIZACION, O.modo, "con navegador sigue pasados los 10 min");
    TEST_ASSERT_UINT32_WITHIN(100, 15 * 60000, O.restante_ms);        /* lo que queda del tope */
    E.estaciones = 0; E.navegadores = 0;
    correr(9 * 60000);
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_UINT32_WITHIN(100, 60000, O.restante_ms);
    correr(61000);
    TEST_ASSERT_EQUAL_UINT8(MODO_RECOLECCION, O.modo);

    modo_pulsar(&M);                                 /* otra vez, con una pestaña olvidada */
    correr(10);
    E.estaciones = 1; E.navegadores = 1;
    correr(29 * 60000 + 50000);
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    correr(11000);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(MODO_RECOLECCION, O.modo, "tope de 30 min aunque haya navegador");
    TEST_ASSERT_EQUAL_UINT32(2, M.n_entradas);
}

void test_boton_sin_tope(void)
{
    modo_config_t c = modo_config_defecto(MODO_BOTON);
    c.t_visual_max_ms = 0;
    T = 0;
    modo_iniciar(&M, &c, T);
    memset(&E, 0, sizeof E);
    modo_pulsar(&M);
    correr(10);
    E.navegadores = 1;
    correr(3 * 3600000);
    TEST_ASSERT_EQUAL_UINT8(MODO_VISUALIZACION, O.modo);
    TEST_ASSERT_EQUAL_UINT32(MODO_SIN_LIMITE, O.restante_ms);
}

/* `cambio` se enciende exactamente en los pasos en que algo cambia. */
void test_cambio_solo_cuando_cambia(void)
{
    iniciar(MODO_BOTON);
    int cambios = 0;
    modo_pulsar(&M);
    for (int k = 0; k < 500; k++) { T += 10; modo_paso(&M, &E, T, &O); if (O.cambio) cambios++; }
    TEST_ASSERT_EQUAL_INT(1, cambios);
    modo_pulsar(&M);
    for (int k = 0; k < 500; k++) { T += 10; modo_paso(&M, &E, T, &O); if (O.cambio) cambios++; }
    TEST_ASSERT_EQUAL_INT(2, cambios);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_auto_arranca_en_recoleccion_con_wifi);
    RUN_TEST(test_auto_pausa_mientras_hay_alguien);
    RUN_TEST(test_auto_pedidos_mantienen_la_pausa);
    RUN_TEST(test_auto_tope_de_la_pausa);
    RUN_TEST(test_auto_sin_tope);
    RUN_TEST(test_auto_ignora_el_boton);
    RUN_TEST(test_auto_desborde_de_millis);
    RUN_TEST(test_auto_aviso_vencido_no_revive);
    RUN_TEST(test_boton_arranca_con_wifi_apagado);
    RUN_TEST(test_boton_entra_y_sale);
    RUN_TEST(test_boton_antirrebote);
    RUN_TEST(test_boton_apretado_al_arrancar_no_cuenta);
    RUN_TEST(test_boton_vence_sin_presencia);
    RUN_TEST(test_boton_se_alarga_con_navegador_hasta_el_tope);
    RUN_TEST(test_boton_sin_tope);
    RUN_TEST(test_cambio_solo_cuando_cambia);
    return UNITY_END();
}
