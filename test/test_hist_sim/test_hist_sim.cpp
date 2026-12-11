/* Simulador de los dos nodos (V10, fase 2) — pio test -e native -f test_hist_sim
 *
 * Portátil: genera ECG y DETECTOR (1 bloque/s cada uno) y EVENTOS (cada 15 s), los guarda con
 * lib/almacen real (f_sync cada 10 s) y, si hay enlace, los envía en vivo. lib/hist_emisor atiende
 * los pedidos leyendo con almacen_leer.
 * Enlace: ENLACE_BPS bytes/s (33 kB/s medidos en V7.2 a −76 dBm, sin WiFi), sin pérdidas, con
 * prioridad para el vivo (como t_comms). Paso de 10 ms.
 * Cuidador: lib/deposito real + lib/sincro; fsync, pedidos y ACK cada 500 ms (como t_deposito).
 *
 * Al final se compara bloque a bloque la tarjeta de la portátil con la del cuidador. */
#include <unity.h>
#include <string.h>
#include <stdio.h>
#include <filesystem>
#include <string>
#include <deque>
#include <vector>
#include "almacen.h"
#include "deposito.h"
#include "hist_emisor.h"
#include "sincro.h"

namespace fs = std::filesystem;

#define PASO_MS      10
#define ENLACE_BPS   33000
#define SINC_CUID_MS 500

static fs::path RAIZ;
static std::string RP, RC;
static int contador = 0;

/* ------------------------------------------------------------ portátil */
static almacen_t     A;
static hist_emisor_t H;
static uint32_t      seq_ecg, seq_det, seq_evt;
static uint16_t      sesion;
static uint32_t      id_evt;

static int leer(void *, uint8_t f, uint32_t seq, bloque_t *out)
{
    const int r = almacen_leer(&A, f, seq, out);
    if (r == ALM_OK) return HIST_LEIDO;
    return seq < A.fl[f].seq_sinc ? HIST_HUECO : HIST_NO_AUN;
}
static uint32_t disponible(void *, uint8_t f) { return A.fl[f].seq_sinc; }

static void abrir_portatil(int como)
{
    almacen_config_t c = almacen_config_defecto(RP.c_str());
    TEST_ASSERT_EQUAL(ALM_OK, almacen_abrir(&A, &c, como));
    sesion = almacen_sesion(&A);
    seq_ecg = almacen_seq_siguiente(&A, FLUJO_ECG);
    seq_det = almacen_seq_siguiente(&A, FLUJO_DETECTOR);
    seq_evt = almacen_seq_siguiente(&A, FLUJO_EVENTOS);
    id_evt = almacen_id_evento_base(&A);
    hist_iniciar(&H, sesion, leer, disponible, nullptr);
}

/* ------------------------------------------------------------ enlace y cuidador */
struct msg { bool hist; bloque_t b; };
static std::deque<msg> cola_vivo, cola_hist;
static bool    enlace = false, cuidador_encendido = true;
static double  presupuesto = 0;
static deposito_t D;
static sincro_t   S;
static uint32_t   t_sinc_cuid = 0;
static uint32_t   hist_recibidos = 0, marcas_recibidas = 0, vivos_recibidos = 0;
static uint32_t   perder_vivo_cada = 0, n_vivo = 0, vivos_perdidos = 0;   /* 0 = sin pérdidas */
static bool       portatil_muda = false;   /* no atiende pedidos (sin microSD) */

static void conectar(uint32_t t)
{
    enlace = true;
    hist_desconectar(&H);
    sincro_conectado(&S, t);
    cola_vivo.clear(); cola_hist.clear();
}
static void desconectar(void)
{
    enlace = false;
    hist_desconectar(&H);
    sincro_desconectado(&S);
    cola_vivo.clear(); cola_hist.clear();
}

/* Corte de energía del cuidador: lo no sincronizado de los rangos se pierde */
static void apagar_cuidador(void)
{
    desconectar();
    for (int f = 0; f < FLUJO_N; f++) if (D.f[f]) { fclose(D.f[f]); D.f[f] = NULL; }
    cuidador_encendido = false;
}
static void encender_cuidador(void)
{
    TEST_ASSERT_EQUAL(DEP_OK, deposito_iniciar(&D, RC.c_str()));
    sincro_iniciar(&S);
    cuidador_encendido = true;
}

static void cuidador_recibe(const msg &m, uint32_t t)
{
    const cabecera_bloque_t *c = bloque_cabecera_c(&m.b);
    if (!m.hist) {
        vivos_recibidos++;
        deposito_escribir(&D, &m.b);
        sincro_vivo(&S, c->sesion, c->flujo, c->seq, t);
        return;
    }
    uint32_t a, b;
    if (hist_es_marca(&m.b, &a, &b)) {
        marcas_recibidas++;
        deposito_marcar_ausentes(&D, c->sesion, c->flujo, a, b);
        sincro_hist(&S, c->flujo, true, t);
    } else {
        hist_recibidos++;
        deposito_escribir(&D, &m.b);
        sincro_hist(&S, c->flujo, false, t);
    }
}

/* ------------------------------------------------------------ generación */
static void guardar_y_enviar(const bloque_t &b)
{
    TEST_ASSERT_EQUAL(ALM_OK, almacen_escribir(&A, &b));
    if (enlace) {
        cola_vivo.push_back({false, b});
        hist_vivo(&H, bloque_cabecera_c(&b)->flujo, bloque_cabecera_c(&b)->seq);
    }
}

static void generar_segundo(uint32_t t)
{
    bloque_t b;
    bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, seq_ecg, t, 2, FE_ECG_ADC_INTERNO, sesion);
    for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(&b, (int16_t)(seq_ecg * 31 + i));
    bloque_cerrar(&b);
    seq_ecg++;
    guardar_y_enviar(b);

    bloque_iniciar(&b, FLUJO_DETECTOR, ECG_FS_HZ, seq_det, t, sizeof(det_item_t), FE_ECG_ADC_INTERNO, sesion);
    det_item_t d; memset(&d, 0, sizeof d);
    d.resumen.tipo = DET_RESUMEN; d.resumen.fc_x10 = (uint16_t)(700 + seq_det % 40);
    bloque_agregar_det(&b, &d);
    bloque_cerrar(&b);
    seq_det++;
    guardar_y_enviar(b);

    if ((t / 1000) % 15 == 0) {
        bloque_iniciar(&b, FLUJO_EVENTOS, 0, seq_evt, t, sizeof(evento_t), FE_NINGUNO, sesion);
        evento_t e; memset(&e, 0, sizeof e);
        e.id = ++id_evt;
        bloque_agregar_evento(&b, &e);
        bloque_cerrar(&b);
        seq_evt++;
        guardar_y_enviar(b);
    }
}

/* ------------------------------------------------------------ un paso de 10 ms */
static void paso(uint32_t t)
{
    if (t % 1000 == 0) generar_segundo(t);

    if (enlace) {
        presupuesto += ENLACE_BPS * PASO_MS / 1000.0;
        for (;;) {                                  /* t_comms: primero el vivo */
            if (presupuesto <= 0) break;
            msg m;
            if (!cola_vivo.empty()) {
                m = cola_vivo.front(); cola_vivo.pop_front();
                if (perder_vivo_cada && ++n_vivo % perder_vivo_cada == 0) { vivos_perdidos++; continue; }
            }
            else {
                m.hist = true;
                if (hist_paso(&H, t, &m.b) == HIST_NADA) break;
            }
            presupuesto -= (double)bloque_largo(&m.b) + 3.0 * ((bloque_largo(&m.b) + BLE_FRAG_DATOS_MAX - 1) / BLE_FRAG_DATOS_MAX + 1);
            cuidador_recibe(m, t);
        }
        if (presupuesto > 0) presupuesto = 0;       /* no se acumula ancho de banda sin uso */
    }

    if (cuidador_encendido && t - t_sinc_cuid >= SINC_CUID_MS) {
        t_sinc_cuid = t;
        deposito_sincronizar(&D);
        sincro_salida_t s;
        sincro_paso(&S, &D, t, &s);
        if (enlace) {
            for (int i = 0; i < s.n_pedidos; i++) if (!portatil_muda) hist_pedir_ctrl(&H, &s.pedidos[i], t);
            for (int i = 0; i < s.n_acks; i++) hist_ack(&H, s.acks[i].flujo, s.acks[i].hasta_seq, t);
        }
    }
}

/* ------------------------------------------------------------ comparación */
struct cobertura { uint32_t iguales, ausentes, faltan, distintos; };

static cobertura comparar(uint8_t f)
{
    cobertura c = {0, 0, 0, 0};
    deposito_sincronizar(&D);
    bloque_t p, q;
    for (uint32_t seq = 0; seq < A.fl[f].seq_sinc; seq++) {
        if (almacen_leer(&A, f, seq, &p) == ALM_OK) {
            if (deposito_leer(&D, sesion, f, seq, &q) != DEP_OK) { c.faltan++; continue; }
            if (memcmp(p.datos, q.datos, bloque_largo(&p)) == 0) c.iguales++; else c.distintos++;
        } else if (intervalos_contiene(&D.ausentes[f], seq)) c.ausentes++;
        else c.faltan++;
    }
    return c;
}

static uint32_t marca_ecg(void)
{
    uint32_t m;
    deposito_abrir_sesion(&D, sesion);
    return deposito_marca(&D, FLUJO_ECG, 0, &m) ? m : 0xFFFFFFFFu;
}

void setUp(void)
{
    RAIZ = fs::temp_directory_path() / ("holter_sim_" + std::to_string(contador++) + "_" +
                                         std::to_string((long)fs::file_time_type::clock::now().time_since_epoch().count()));
    fs::create_directories(RAIZ / "portatil");
    RP = (RAIZ / "portatil").string();
    RC = (RAIZ / "cuidador").string();
    memset(&A, 0, sizeof A);
    abrir_portatil(ALMACEN_SESION_NUEVA);
    encender_cuidador();
    enlace = false;
    t_sinc_cuid = 0; presupuesto = 0;
    hist_recibidos = marcas_recibidas = vivos_recibidos = 0;
    perder_vivo_cada = n_vivo = vivos_perdidos = 0;
    S.ack_paso_max = 0;
    portatil_muda = false;
    sincro_pausar(&S, false);
}

void tearDown(void)
{
    deposito_cerrar(&D);
    almacen_cerrar(&A);
    std::error_code ec;
    fs::remove_all(RAIZ, ec);
}

/* Demo pedida: 30 s conectados, cuidador apagado 15 s, reconexión. */
void test_demo_30_mas_15(void)
{
    uint32_t t = 0, t_continuo = 0;
    conectar(0);
    for (; t < 30000; t += PASO_MS) paso(t);
    apagar_cuidador();
    for (; t < 45000; t += PASO_MS) paso(t);
    encender_cuidador();
    conectar(t);
    for (; t < 90000; t += PASO_MS) {
        paso(t);
        const uint32_t m = marca_ecg();
        if (!t_continuo && m != 0xFFFFFFFFu && m >= 44) t_continuo = t;     /* 0..44 = 45 s seguidos */
    }
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR), v = comparar(FLUJO_EVENTOS);
    printf("demo: ECG %u iguales, %u faltan, %u distintos | DET %u/%u | EVT %u/%u | 45 s seguidos a los %.1f s "
           "de reconectar | hist %u bloques, %u marcas | emisor: %u pedidos, %u retrans., %u abandonos\n",
           e.iguales, e.faltan, e.distintos, d.iguales, d.faltan, v.iguales, v.faltan,
           (t_continuo - 45000) / 1000.0, hist_recibidos, marcas_recibidas, H.est.pedidos,
           H.est.retransmisiones, H.est.abandonados);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos + d.faltan + d.distintos + v.faltan + v.distintos);
    TEST_ASSERT_EQUAL_UINT32(A.fl[FLUJO_ECG].seq_sinc, e.iguales);
    TEST_ASSERT_TRUE(t_continuo > 0);
    TEST_ASSERT_TRUE(t_continuo - 45000 <= 12000);  /* espera el f_sync de la portátil (≤ 10 s) */
    TEST_ASSERT_FALSE_MESSAGE(sincro_activo(&S), "V11.6: el cuidador debe volver a 'al día' con el vivo llegando");
}

/* La portátil se reinicia mientras está desconectada: 60 seq saltados → marca de hueco. */
void test_reinicio_de_la_portatil(void)
{
    uint32_t t = 0;
    conectar(0);
    for (; t < 20000; t += PASO_MS) paso(t);
    desconectar();
    for (; t < 25000; t += PASO_MS) paso(t);
    almacen_cerrar(&A);
    abrir_portatil(ALMACEN_SESION_ULTIMA);          /* misma sesión, seq + 1 + 60 */
    TEST_ASSERT_TRUE(seq_ecg >= 25 + ALMACEN_SALTO_REINICIO);
    for (; t < 35000; t += PASO_MS) paso(t);
    conectar(t);
    for (; t < 80000; t += PASO_MS) paso(t);
    const cobertura e = comparar(FLUJO_ECG);
    printf("reinicio: ECG %u iguales, %u ausentes (marcados), %u faltan | marcas %u\n",
           e.iguales, e.ausentes, e.faltan, marcas_recibidas);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos);
    TEST_ASSERT_EQUAL_UINT32(ALMACEN_SALTO_REINICIO, e.ausentes);
    TEST_ASSERT_TRUE(marcas_recibidas >= 1);
    TEST_ASSERT_TRUE(marca_ecg() >= A.fl[FLUJO_ECG].seq_sinc - 1);   /* la marca pasa el hueco (y llega al vivo) */
}

/* ~10 minutos sin conexión y reconexión: cuánto tarda en ponerse al día. */
void test_diez_minutos_sin_conexion(void)
{
    uint32_t t = 0, t_al_dia = 0;
    conectar(0);
    for (; t < 10000; t += PASO_MS) paso(t);
    desconectar();
    for (; t < 610000; t += PASO_MS) paso(t);
    conectar(t);
    const uint32_t t_rec = t;
    const uint32_t objetivo = A.fl[FLUJO_ECG].seq_sinc - 1;     /* lo sincronizado al reconectar */
    for (; t < 700000; t += PASO_MS) {
        paso(t);
        if (!t_al_dia) { const uint32_t m = marca_ecg(); if (m != 0xFFFFFFFFu && m >= objetivo) t_al_dia = t; }
    }
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR);
    const double tr = (t_al_dia - t_rec) / 1000.0;
    printf("10 min: ECG %u iguales, %u faltan | DET %u, %u faltan | al día en %.1f s (%.1f kB/s útiles) | "
           "retrans. %u\n", e.iguales, e.faltan, d.iguales, d.faltan, tr,
           (objetivo + 1) * (TAM_BLOQUE_ECG + 40.0) / 1000.0 / tr, H.est.retransmisiones);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos + d.faltan + d.distintos);
    TEST_ASSERT_TRUE(t_al_dia > 0);
    TEST_ASSERT_TRUE(tr < 40.0);
    TEST_ASSERT_FALSE_MESSAGE(sincro_activo(&S), "V11.6: al día tras 10 min");
}

/* El vivo pierde 1 de cada 7 bloques (descartes de t_comms): el cuidador ve los huecos y los pide. */
void test_vivo_con_perdidas(void)
{
    uint32_t t = 0;
    perder_vivo_cada = 7;
    conectar(0);
    for (; t < 120000; t += PASO_MS) paso(t);
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR);
    printf("pérdidas: %u bloques del vivo perdidos | ECG %u iguales, %u faltan | DET %u, %u faltan | "
           "pedidos del cuidador %u\n", vivos_perdidos, e.iguales, e.faltan, d.iguales, d.faltan, S.est.pedidos);
    TEST_ASSERT_TRUE(vivos_perdidos > 20);
    /* lo perdido en los últimos ~20 s puede estar aún por pedir (revisión cada 10 s + f_sync) */
    uint32_t faltan_viejos = 0;
    bloque_t p, q;
    for (uint32_t seq = 0; seq + 25 < A.fl[FLUJO_ECG].seq_sinc; seq++)
        if (almacen_leer(&A, FLUJO_ECG, seq, &p) == ALM_OK && deposito_leer(&D, sesion, FLUJO_ECG, seq, &q) != DEP_OK) faltan_viejos++;
    TEST_ASSERT_EQUAL_UINT32(0, faltan_viejos);
    TEST_ASSERT_EQUAL_UINT32(0, e.distintos + d.distintos);
}

/* Portátil sin microSD (no responde pedidos): el cuidador deja de pedir tras 3 intentos. */
void test_portatil_sin_respuesta(void)
{
    uint32_t t = 0;
    portatil_muda = true;
    perder_vivo_cada = 5;                           /* hay huecos que pedir */
    conectar(0);
    for (; t < 200000; t += PASO_MS) paso(t);
    printf("sin respuesta: %u pedidos, %u desistidos\n", S.est.pedidos, S.est.desistidos);
    TEST_ASSERT_TRUE(S.est.desistidos >= 1);
    TEST_ASSERT_TRUE(S.est.pedidos <= FLUJO_N * SINCRO_SIN_RESPUESTA_MAX);
    TEST_ASSERT_FALSE(sincro_activo(&S));
}

/* V11.4: freno del histórico (alguien usa la página): ~10 bloques/s por flujo, pero termina igual */
void test_freno_del_historico(void)
{
    uint32_t t = 0, t_al_dia = 0;
    conectar(0);
    for (; t < 10000; t += PASO_MS) paso(t);
    desconectar();
    for (; t < 130000; t += PASO_MS) paso(t);       /* 2 min sin conexión */
    S.ack_paso_max = 5;
    conectar(t);
    const uint32_t t_rec = t, objetivo = A.fl[FLUJO_ECG].seq_sinc - 1;
    uint32_t bytes_max_1s = 0, bytes_seg = 0, hist_ant = 0;
    for (; t < 400000; t += PASO_MS) {
        paso(t);
        if (t % 1000 == 0) {
            bytes_seg = (hist_recibidos - hist_ant) * 532u;
            hist_ant = hist_recibidos;
            if (t > t_rec + 3000 && !t_al_dia && bytes_seg > bytes_max_1s) bytes_max_1s = bytes_seg;
        }
        if (!t_al_dia) { const uint32_t m = marca_ecg(); if (m != 0xFFFFFFFFu && m >= objetivo) t_al_dia = t; }
    }
    const cobertura e = comparar(FLUJO_ECG);
    const double tr = (t_al_dia - t_rec) / 1000.0;
    printf("freno: al día en %.1f s (sin freno serían ~2 s); máx. tras el arranque ~%.1f kB/s de histórico; ECG %u iguales, %u faltan\n",
           tr, bytes_max_1s / 1000.0, e.iguales, e.faltan);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos);
    TEST_ASSERT_TRUE(t_al_dia > 0);
    TEST_ASSERT_TRUE(tr > 4.0);                       /* el freno actúa: 64 de golpe (la ventana) y luego ~10/s */
    TEST_ASSERT_TRUE(bytes_max_1s <= 12000);          /* ~10 bloques/s por flujo, no 33 kB/s */
}

/* ------------------------------------------------------------ V11.7: pausa del histórico */

/* Corre hasta `hasta` y devuelve cuántos bloques llegaron por HIST en ese lapso */
static uint32_t correr(uint32_t *t, uint32_t hasta)
{
    const uint32_t antes = hist_recibidos + marcas_recibidas;
    for (; *t < hasta; *t += PASO_MS) paso(*t);
    return hist_recibidos + marcas_recibidas - antes;
}

/* Etapa 1: con 2 min de atraso por recuperar, pausa de 60 s con el vivo andando. Durante la pausa no
 * llega histórico (la portátil no repite su ventana ni abandona); al reanudar se pone al día. */
void test_pausa_de_60_s(void)
{
    uint32_t t = 0;
    conectar(0);
    correr(&t, 10000);
    desconectar();
    correr(&t, 130000);                              /* 2 min sin conexión */
    S.ack_paso_max = 5;                              /* con freno: si no, se pone al día en ~2 s */
    conectar(t);
    correr(&t, 133000);
    const uint32_t m_antes = marca_ecg(), retrans = H.est.retransmisiones, aband = H.est.abandonados;
    TEST_ASSERT_TRUE_MESSAGE(sincro_activo(&S), "debe quedar histórico por recuperar al pausar");
    TEST_ASSERT_TRUE(m_antes + 30 < A.fl[FLUJO_ECG].seq_sinc);

    sincro_pausar(&S, true);
    const uint32_t vivos_antes = vivos_recibidos;
    const uint32_t en_vuelo = correr(&t, 134000);    /* lo que ya estaba en la ventana */
    const uint32_t en_pausa = correr(&t, 193000);    /* 59 s más */
    TEST_ASSERT_TRUE(sincro_pausado(&S));
    TEST_ASSERT_FALSE_MESSAGE(sincro_activo(&S), "en pausa no queda ningún pedido en curso");
    TEST_ASSERT_FALSE_MESSAGE(hist_activo(&H), "la portátil dio por terminados los pedidos");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, en_pausa, "no llega histórico durante la pausa");
    TEST_ASSERT_EQUAL_UINT32(retrans, H.est.retransmisiones);
    /* un flujo sin nada recibido de su pedido (eventos) queda con el reemplazo de 1 seq que la portátil
       no tiene: lo abandona a los 15 s sin haber enviado nada */
    TEST_ASSERT_TRUE(H.est.abandonados - aband <= FLUJO_N);
    TEST_ASSERT_TRUE_MESSAGE(vivos_recibidos - vivos_antes >= 2 * 59, "el vivo sigue (ECG + DET cada segundo)");
    const uint32_t m_pausa = marca_ecg();
    TEST_ASSERT_TRUE_MESSAGE(m_pausa + 30 < A.fl[FLUJO_ECG].seq_sinc, "la marca no avanza hasta el vivo en pausa");

    sincro_pausar(&S, false);
    S.ack_paso_max = 0;
    uint32_t t_al_dia = 0;
    const uint32_t t_rean = t, objetivo = A.fl[FLUJO_ECG].seq_sinc - 1;
    for (; t < 260000; t += PASO_MS) {
        paso(t);
        if (!t_al_dia) { const uint32_t m = marca_ecg(); if (m != 0xFFFFFFFFu && m >= objetivo) t_al_dia = t; }
    }
    TEST_ASSERT_FALSE_MESSAGE(sincro_activo(&S), "vuelve a 'al día'");
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR), v = comparar(FLUJO_EVENTOS);
    printf("pausa 60 s: en vuelo al pausar %u bloques, durante la pausa %u | marca ECG %u → %u en pausa | "
           "ECG al día %.1f s después de reanudar | ECG %u iguales, %u faltan | DET %u faltan | EVT %u faltan | "
           "cancelados %u, desistidos %u\n", en_vuelo, en_pausa, m_antes, m_pausa, (t_al_dia - t_rean) / 1000.0,
           e.iguales, e.faltan, d.faltan, v.faltan, S.est.cancelados, S.est.desistidos);
    TEST_ASSERT_TRUE(en_vuelo <= 2 * HIST_VENTANA);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos + d.faltan + d.distintos + v.faltan + v.distintos);
    TEST_ASSERT_EQUAL_UINT32(A.fl[FLUJO_ECG].seq_sinc, e.iguales);
    TEST_ASSERT_TRUE(t_al_dia > 0);
    TEST_ASSERT_EQUAL_UINT32(0, S.est.desistidos);
}

/* La página ya estaba abierta al reconectar: en pausa no se pide nada; al reanudar, todo. */
void test_pausa_desde_antes_de_conectar(void)
{
    uint32_t t = 0;
    conectar(0);
    correr(&t, 10000);
    desconectar();
    correr(&t, 70000);
    sincro_pausar(&S, true);
    conectar(t);
    const uint32_t pedidos = H.est.pedidos;
    const uint32_t en_pausa = correr(&t, 100000);
    TEST_ASSERT_EQUAL_UINT32(0, en_pausa);
    TEST_ASSERT_EQUAL_UINT32(pedidos, H.est.pedidos);
    TEST_ASSERT_FALSE(sincro_activo(&S));
    sincro_pausar(&S, false);
    correr(&t, 140000);
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR), v = comparar(FLUJO_EVENTOS);
    printf("pausa antes de conectar: ECG %u iguales, %u faltan | DET %u faltan | EVT %u faltan\n",
           e.iguales, e.faltan, d.faltan, v.faltan);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos + d.faltan + d.distintos + v.faltan + v.distintos);
    TEST_ASSERT_FALSE(sincro_activo(&S));
}

/* Página que se recarga una y otra vez: pausas de 4 s cada 6 s. Avanza en los 2 s libres, no se
 * desiste de ningún flujo y al final no falta nada. */
void test_pausas_repetidas(void)
{
    uint32_t t = 0;
    conectar(0);
    correr(&t, 10000);
    desconectar();
    correr(&t, 310000);                              /* 5 min sin conexión */
    conectar(t);
    for (int k = 0; k < 20; k++) {
        sincro_pausar(&S, true);
        correr(&t, t + 4000);
        sincro_pausar(&S, false);
        correr(&t, t + 2000);
    }
    correr(&t, t + 30000);
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR), v = comparar(FLUJO_EVENTOS);
    printf("pausas repetidas: ECG %u iguales, %u faltan | DET %u faltan | EVT %u faltan | pausas %u, cancelados %u, "
           "desistidos %u | emisor: %u retrans., %u abandonos\n", e.iguales, e.faltan, d.faltan, v.faltan,
           S.est.pausas, S.est.cancelados, S.est.desistidos, H.est.retransmisiones, H.est.abandonados);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos + d.faltan + d.distintos + v.faltan + v.distintos);
    TEST_ASSERT_EQUAL_UINT32(0, S.est.desistidos);
    TEST_ASSERT_FALSE(sincro_activo(&S));
}

/* Pausa con un vivo que pierde bloques: los huecos esperan y se piden al reanudar. */
void test_pausa_con_perdidas_del_vivo(void)
{
    uint32_t t = 0;
    perder_vivo_cada = 7;
    conectar(0);
    correr(&t, 20000);
    sincro_pausar(&S, true);
    correr(&t, 21000);
    const uint32_t en_pausa = correr(&t, 80000);
    TEST_ASSERT_EQUAL_UINT32(0, en_pausa);
    sincro_pausar(&S, false);
    perder_vivo_cada = 0;
    correr(&t, 120000);
    const cobertura e = comparar(FLUJO_ECG), d = comparar(FLUJO_DETECTOR);
    printf("pausa con pérdidas: %u del vivo perdidos | ECG %u iguales, %u faltan | DET %u faltan\n",
           vivos_perdidos, e.iguales, e.faltan, d.faltan);
    TEST_ASSERT_TRUE(vivos_perdidos > 10);
    TEST_ASSERT_EQUAL_UINT32(0, e.faltan + e.distintos + d.faltan + d.distintos);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_demo_30_mas_15);
    RUN_TEST(test_reinicio_de_la_portatil);
    RUN_TEST(test_diez_minutos_sin_conexion);
    RUN_TEST(test_vivo_con_perdidas);
    RUN_TEST(test_portatil_sin_respuesta);
    RUN_TEST(test_freno_del_historico);
    RUN_TEST(test_pausa_de_60_s);
    RUN_TEST(test_pausa_desde_antes_de_conectar);
    RUN_TEST(test_pausas_repetidas);
    RUN_TEST(test_pausa_con_perdidas_del_vivo);
    return UNITY_END();
}
