/* Tests del resumen acumulado (reporte) — pio test -e native -f test_resumen */
#include <unity.h>
#include <string.h>
#include "resumen.h"
#include "cadena.h"
#include "ecg_sintetico.h"

void setUp(void) {}
void tearDown(void) {}

static resumen_t R;
static cadena_t C;
static ecg_sint_t G;

static void iniciar(uint16_t sesion = 1)
{
    resumen_iniciar(&R);
    cadena_config_t cfg = cadena_config_defecto();
    cfg.detectar_saturacion = false;
    cfg.sesion = sesion;
    cadena_iniciar(&C, &cfg);
    ecg_sint_config_t e = ecg_sint_config_defecto();
    ecg_sint_iniciar(&G, &e);
}

/* Lo que hace el cuidador con los bloques de un segundo, en el orden en que llegan */
static void recibir(const cadena_salida_t *sal, bool con_eventos = true)
{
    if (con_eventos)
        for (uint8_t i = 0; i < sal->n_eventos; i++)
            resumen_agregar_bloque(&R, sal->eventos[i]->datos, bloque_largo(sal->eventos[i]));
    resumen_agregar_bloque(&R, sal->ecg->datos, bloque_largo(sal->ecg));          /* se ignora */
    resumen_agregar_bloque(&R, sal->detector->datos, bloque_largo(sal->detector));
}

/* s segundos de la portátil; el cuidador recibe los bloques si `recibe` */
static void correr(int s, bool plano = false, bool recibe = true, bool con_eventos = true)
{
    for (int k = 0; k < s; k++) {
        const cadena_salida_t *sal = NULL;
        for (int i = 0; i < 250; i++) {
            bool r;
            float x = ecg_sint_muestra(&G, &r);
            if (plano) x = 1650.0f;
            cadena_muestra(&C, x, false, &sal);
        }
        if (recibe) recibir(sal, con_eventos);
    }
}

void test_acumula_por_minuto(void)
{
    iniciar();
    correr(125);
    TEST_ASSERT_EQUAL_UINT32(125, R.cab.s_recibidos);
    TEST_ASSERT_EQUAL_UINT32(3, R.minuto_total);                    /* 0–59, 60–119, 120–124 */
    uint32_t suma = 0;
    for (int c = 0; c < RESUMEN_N_CALIDAD; c++) suma += R.cab.s_calidad[c];
    TEST_ASSERT_EQUAL_UINT32(125, suma);
    uint32_t en_min0 = 0;
    for (int c = 0; c < RESUMEN_N_CALIDAD; c++) en_min0 += R.min[0].s_calidad[c];
    TEST_ASSERT_EQUAL_UINT32(60, en_min0);
    TEST_ASSERT_TRUE(R.cab.s_fc_validos > 110);                      /* salvo el aprendizaje inicial */
    float media = (float)R.cab.fc_suma_x10 / R.cab.s_fc_validos / 10.0f;
    TEST_ASSERT_FLOAT_WITHIN(2.0f, 72.0f, media);
    TEST_ASSERT_TRUE(R.min[1].fc_min_x10 >= 650 && R.min[1].fc_max_x10 <= 800);
}

void test_sincronizacion_de_hora_mantiene_la_sesion_continua(void)
{
    iniciar();
    correr(2);
    const uint64_t T = 1790000000000ull;
    cadena_fijar_hora(&C, T);
    correr(118);
    TEST_ASSERT_EQUAL_UINT8(1, R.cab.hora_sincronizada);
    /* el segundo 0 empieza en t = 0; la hora se fijó en t = 2000 ms → inicio en T − 2000 */
    TEST_ASSERT_TRUE(R.cab.t_inicio_ms == T - 2000);                 /* se corrió al reloj nuevo */
    TEST_ASSERT_EQUAL_UINT32(2, R.minuto_total);                     /* sin un salto de años en minutos */
    TEST_ASSERT_TRUE(R.cab.t_ultimo_ms == T + 117 * 1000);          /* inicio del segundo 119 */
}

void test_salto_de_reloj_sin_el_evento_de_sincronizacion(void)
{
    /* Se pierden los bloques de eventos: el salto se detecta en el t0 del DETECTOR */
    iniciar();
    correr(2, false, true, false);
    const uint64_t T = 1790000000000ull;
    cadena_fijar_hora(&C, T);
    correr(118, false, true, false);
    TEST_ASSERT_TRUE(R.cab.t_inicio_ms == T - 2000);
    TEST_ASSERT_EQUAL_UINT32(2, R.minuto_total);
    TEST_ASSERT_EQUAL_UINT32(120, R.cab.s_recibidos);
}

void test_registro_de_alarma_completo(void)
{
    iniciar();
    correr(20);
    correr(8, true);                                                 /* pausa */
    TEST_ASSERT_EQUAL_UINT16(1, R.n_al);
    registro_alarma_t a = R.al[0];
    TEST_ASSERT_EQUAL_UINT8(AL_PAUSA, a.codigo);
    TEST_ASSERT_EQUAL_UINT8(PRIO_ALTA, a.prioridad);
    TEST_ASSERT_TRUE(a.t_ack_ms == 0 && a.t_fin_ms == 0);
    cadena_confirmar(&C, a.id, 1);
    correr(1, true);
    TEST_ASSERT_TRUE(R.al[0].t_ack_ms > a.t_inicio_ms);
    correr(20);                                                      /* vuelve el ritmo */
    TEST_ASSERT_TRUE(R.al[0].t_fin_ms > R.al[0].t_ack_ms);
}

void test_bloque_repetido_no_se_cuenta_dos_veces(void)
{
    /* Tras 5 s, llega de nuevo el último bloque: debe ignorarse (ni contarse dos veces, ni
     * confundirse con un reinicio de la portátil, que borraría los 5 s) */
    iniciar();
    const cadena_salida_t *sal = NULL;
    for (int k = 0; k < 5; k++) {
        for (int i = 0; i < 250; i++) { bool r; cadena_muestra(&C, ecg_sint_muestra(&G, &r), false, &sal); }
        recibir(sal);
    }
    resumen_agregar_bloque(&R, sal->detector->datos, bloque_largo(sal->detector));
    TEST_ASSERT_EQUAL_UINT32(5, R.cab.s_recibidos);
}

void test_reinicio_de_la_portatil_empieza_otra_sesion(void)
{
    iniciar();
    correr(150);
    TEST_ASSERT_EQUAL_UINT32(150, R.cab.s_recibidos);
    /* la portátil se reinicia: seq y reloj vuelven a 0, misma sesión en el contrato */
    cadena_config_t cfg = cadena_config_defecto();
    cfg.detectar_saturacion = false;
    cadena_iniciar(&C, &cfg);
    correr(10);
    TEST_ASSERT_EQUAL_UINT32(10, R.cab.s_recibidos);
    TEST_ASSERT_TRUE(R.cab.t_inicio_ms == 0);                        /* primer segundo de la sesión nueva */
}

void test_otro_id_de_sesion_empieza_otra_sesion(void)
{
    iniciar(1);
    correr(30);
    cadena_config_t cfg = cadena_config_defecto();
    cfg.sesion = 2;
    cadena_iniciar(&C, &cfg);
    correr(5);
    TEST_ASSERT_EQUAL_UINT16(2, R.cab.sesion);
    TEST_ASSERT_EQUAL_UINT32(5, R.cab.s_recibidos);
}

void test_hueco_sin_conexion_baja_la_cobertura(void)
{
    iniciar();
    correr(60);
    correr(90, false, false);                                        /* cuidador fuera de alcance */
    correr(30);
    TEST_ASSERT_EQUAL_UINT32(90, R.cab.s_recibidos);
    TEST_ASSERT_EQUAL_UINT32(3, R.minuto_total);
    uint32_t en_min1 = 0;
    for (int c = 0; c < RESUMEN_N_CALIDAD; c++) en_min1 += R.min[1].s_calidad[c];
    TEST_ASSERT_EQUAL_UINT32(0, en_min1);                            /* el minuto del hueco existe, vacío */
    uint32_t en_min2 = 0;
    for (int c = 0; c < RESUMEN_N_CALIDAD; c++) en_min2 += R.min[2].s_calidad[c];
    TEST_ASSERT_EQUAL_UINT32(30, en_min2);                           /* 150–179 s: ninguno perdido */
    uint64_t dur_s = (R.cab.t_ultimo_ms - R.cab.t_inicio_ms) / 1000 + 1;
    TEST_ASSERT_EQUAL_UINT32(180, (uint32_t)dur_s);                  /* cobertura 90/180 = 50 % */
}

void test_alarma_en_el_primer_bloque_recibido(void)
{
    /* El cuidador se conecta justo cuando se activa una alarma: en el bloque, la alarma va antes
     * que el EV_FC y no debe perderse */
    iniciar();
    correr(20, false, false);
    bool hay = false;
    for (int k = 0; k < 8 && !hay; k++) {
        const cadena_salida_t *sal = NULL;
        for (int i = 0; i < 250; i++) { bool r; ecg_sint_muestra(&G, &r); cadena_muestra(&C, 1650.0f, false, &sal); }
        for (uint8_t i = 0; i < sal->n_urgentes; i++) hay |= sal->urgentes[i].tipo == EV_ALARMA;
        if (hay) recibir(sal);                     /* eventos primero: la sesión la abre un evento */
    }
    TEST_ASSERT_TRUE(hay);
    TEST_ASSERT_EQUAL_UINT16(1, R.n_al);
    TEST_ASSERT_EQUAL_UINT32(1, R.cab.s_recibidos);
}

void test_serializacion(void)
{
    iniciar();
    correr(20); correr(8, true); correr(100);
    static uint8_t buf[sizeof(resumen_cabecera_t) + RESUMEN_MAX_MIN * 14 + RESUMEN_MAX_ALARMAS * 36
                       + sizeof(resumen_bateria_t)];
    size_t n = resumen_serializar(&R, buf, sizeof buf);
    TEST_ASSERT_EQUAL_UINT32(resumen_tamano(&R), n);
    TEST_ASSERT_EQUAL_UINT32(76 + 3 * 14 + 1 * 36 + 36, n);          /* + batería (versión 3) */
    resumen_cabecera_t c; memcpy(&c, buf, sizeof c);
    TEST_ASSERT_EQUAL_UINT8(RESUMEN_VERSION, c.version);
    TEST_ASSERT_EQUAL_UINT16(3, c.n_minutos);
    TEST_ASSERT_EQUAL_UINT16(1, c.n_alarmas);
    TEST_ASSERT_EQUAL_UINT16(0, c.primer_minuto);
    registro_alarma_t a; memcpy(&a, buf + 76 + 3 * 14, sizeof a);
    TEST_ASSERT_EQUAL_UINT8(AL_PAUSA, a.codigo);
    TEST_ASSERT_EQUAL_UINT32(0, resumen_serializar(&R, buf, n - 1));  /* no cabe: 0, sin escribir de más */
}

void test_mas_minutos_que_el_maximo(void)   /* V11.3: el máximo es RESUMEN_MAX_MIN (4 h; era 24 h) */
{
    resumen_iniciar(&R);
    det_resumen_t d; memset(&d, 0, sizeof d);
    d.fc_x10 = 700;
    for (uint32_t s = 0; s < 25 * 3600; s++) resumen_agregar_segundo(&R, (uint64_t)s * 1000, &d);
    TEST_ASSERT_EQUAL_UINT32(1500, R.minuto_total);
    static uint8_t buf[sizeof(resumen_cabecera_t) + RESUMEN_MAX_MIN * 14 + RESUMEN_MAX_ALARMAS * 36
                       + sizeof(resumen_bateria_t)];
    size_t n = resumen_serializar(&R, buf, sizeof buf);
    resumen_cabecera_t c; memcpy(&c, buf, sizeof c);
    TEST_ASSERT_EQUAL_UINT16(RESUMEN_MAX_MIN, c.n_minutos);
    TEST_ASSERT_EQUAL_UINT16(1500 - RESUMEN_MAX_MIN, c.primer_minuto); /* se descartaron los más antiguos */
    TEST_ASSERT_EQUAL_UINT32(76 + RESUMEN_MAX_MIN * 14 + 36, n);    /* + batería (versión 3) */
    TEST_ASSERT_EQUAL_UINT32(25 * 3600, R.cab.s_recibidos);          /* los totales sí son de 25 h */
}

void test_limite_de_alarmas_conserva_las_activas(void)
{
    resumen_iniciar(&R);
    det_resumen_t d; memset(&d, 0, sizeof d);
    resumen_agregar_segundo(&R, 0, &d);
    evento_t e; memset(&e, 0, sizeof e);
    uint32_t id = 2;
    /* una alarma que queda activa, y luego 80 que se activan y terminan */
    e.tipo = EV_ALARMA; e.p.alarma.codigo = AL_ELECTRODO; e.p.alarma.activa = 1; e.id = id++; e.t_ms = 1000;
    resumen_agregar_evento(&R, &e);
    for (int k = 0; k < 80; k++) {
        e.p.alarma.codigo = AL_FC_ALTA;
        e.p.alarma.activa = 1; e.id = id++; e.t_ms += 1000; resumen_agregar_evento(&R, &e);
        e.p.alarma.activa = 0; e.id = id++; e.t_ms += 1000; resumen_agregar_evento(&R, &e);
    }
    TEST_ASSERT_EQUAL_UINT16(RESUMEN_MAX_ALARMAS, R.n_al);
    TEST_ASSERT_EQUAL_UINT8(AL_ELECTRODO, R.al[0].codigo);           /* la activa sigue */
    TEST_ASSERT_TRUE(R.al[0].t_fin_ms == 0);
    TEST_ASSERT_EQUAL_UINT32(80 - (RESUMEN_MAX_ALARMAS - 1), R.alarmas_descartadas);
}


/* ---------------- V5: mediciones de presión */
static evento_t ev_presion(uint32_t id, uint64_t t, uint16_t sis, uint16_t dia, uint8_t codigo)
{
    evento_t e;
    memset(&e, 0, sizeof(e));
    e.id = id; e.t_ms = t; e.tipo = EV_PRESION;
    e.p.presion.sis_x10 = sis; e.p.presion.dia_x10 = dia; e.p.presion.med_x10 = 900;
    e.p.presion.fc_x10 = 720; e.p.presion.codigo = codigo; e.p.presion.n_oscilaciones = 61;
    return e;
}

void test_v5_registra_mediciones_y_serializa(void)
{
    static resumen_t r;
    resumen_iniciar(&r);
    evento_t e = ev_presion(10, 5000, 1232, 708, PRES_OK);
    resumen_agregar_evento(&r, &e);
    resumen_agregar_evento(&r, &e);                                  /* repetido: se ignora */
    e = ev_presion(11, 90000, 0, 0, PRES_ERR_MOVIMIENTO);
    resumen_agregar_evento(&r, &e);
    TEST_ASSERT_EQUAL_UINT16(2, r.n_pa);
    static uint8_t buf[RESUMEN_MAX_PRESIONES * 24 + 4096];
    size_t n = resumen_serializar(&r, buf, sizeof buf);
    TEST_ASSERT_EQUAL(resumen_tamano(&r), n);
    resumen_cabecera_t c;
    memcpy(&c, buf, sizeof c);
    TEST_ASSERT_EQUAL_UINT8(RESUMEN_VERSION, c.version);
    TEST_ASSERT_EQUAL_UINT16(2, c.n_presiones);
    registro_presion_t x;
    memcpy(&x, buf + sizeof(c) + c.n_minutos * sizeof(resumen_minuto_t) + c.n_alarmas * sizeof(registro_alarma_t), sizeof x);
    TEST_ASSERT_EQUAL_UINT32(10, x.id);
    TEST_ASSERT_EQUAL_UINT16(1232, x.sis_x10);
    TEST_ASSERT_EQUAL_UINT8(61, x.n_oscilaciones);
}

void test_v5_presion_corre_con_la_hora(void)
{
    static resumen_t r;
    resumen_iniciar(&r);
    evento_t e = ev_presion(10, 5000, 1232, 708, PRES_OK);
    resumen_agregar_evento(&r, &e);
    evento_t s;
    memset(&s, 0, sizeof(s));
    s.id = 11; s.t_ms = 1800000000000ull; s.tipo = EV_SYNC_RTC; s.p.sync_rtc.delta_ms = 1800000000000ll - 6000;
    resumen_agregar_evento(&r, &s);
    TEST_ASSERT_TRUE(r.pa[0].t_ms == 1800000000000ull - 1000);
}

void test_v5_descarta_la_mas_antigua(void)
{
    static resumen_t r;
    resumen_iniciar(&r);
    for (uint32_t i = 0; i < RESUMEN_MAX_PRESIONES + 3; i++) {
        evento_t e = ev_presion(100 + i, 1000 * (i + 1), 1200, 800, PRES_OK);
        resumen_agregar_evento(&r, &e);
    }
    TEST_ASSERT_EQUAL_UINT16(RESUMEN_MAX_PRESIONES, r.n_pa);
    TEST_ASSERT_EQUAL_UINT32(103, r.pa[0].id);
}


static evento_t ev_bat(uint32_t id, uint64_t t, uint16_t mv, uint8_t soc)
{
    evento_t e;
    memset(&e, 0, sizeof(e));
    e.id = id; e.t_ms = t; e.tipo = EV_BATERIA;
    e.p.bateria.vbat_mv = mv; e.p.bateria.soc = soc;
    return e;
}

void test_v5_bateria_inicio_ultima_y_minima(void)
{
    static resumen_t r;
    resumen_iniciar(&r);
    evento_t e = ev_bat(1, 1000, 7800, 80);  resumen_agregar_evento(&r, &e);
    e = ev_bat(2, 600000, 7300, 25);          resumen_agregar_evento(&r, &e);
    e = ev_bat(3, 900000, 7500, 45);          resumen_agregar_evento(&r, &e);   /* se cargó */
    e = ev_bat(4, 950000, 0, 255);            resumen_agregar_evento(&r, &e);   /* sin medición: no cuenta */
    TEST_ASSERT_EQUAL_UINT8(1, r.bat.hay);
    TEST_ASSERT_EQUAL_UINT8(80, r.bat.soc_primera);
    TEST_ASSERT_EQUAL_UINT8(45, r.bat.soc_ultima);
    TEST_ASSERT_EQUAL_UINT16(7300, r.bat.mv_min);
    TEST_ASSERT_EQUAL_UINT8(25, r.bat.soc_min);
    TEST_ASSERT_EQUAL_UINT16(3, r.bat.n_eventos);
    static uint8_t buf[8192];
    size_t n = resumen_serializar(&r, buf, sizeof buf);
    TEST_ASSERT_EQUAL(resumen_tamano(&r), n);
    resumen_bateria_t b;
    memcpy(&b, buf + n - sizeof(b), sizeof b);
    TEST_ASSERT_EQUAL_UINT16(7500, b.mv_ultima);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_acumula_por_minuto);
    RUN_TEST(test_sincronizacion_de_hora_mantiene_la_sesion_continua);
    RUN_TEST(test_salto_de_reloj_sin_el_evento_de_sincronizacion);
    RUN_TEST(test_registro_de_alarma_completo);
    RUN_TEST(test_bloque_repetido_no_se_cuenta_dos_veces);
    RUN_TEST(test_reinicio_de_la_portatil_empieza_otra_sesion);
    RUN_TEST(test_otro_id_de_sesion_empieza_otra_sesion);
    RUN_TEST(test_hueco_sin_conexion_baja_la_cobertura);
    RUN_TEST(test_alarma_en_el_primer_bloque_recibido);
    RUN_TEST(test_serializacion);
    RUN_TEST(test_mas_minutos_que_el_maximo);
    RUN_TEST(test_limite_de_alarmas_conserva_las_activas);
    RUN_TEST(test_v5_registra_mediciones_y_serializa);
    RUN_TEST(test_v5_presion_corre_con_la_hora);
    RUN_TEST(test_v5_descarta_la_mas_antigua);
    RUN_TEST(test_v5_bateria_inicio_ultima_y_minima);
    return UNITY_END();
}
