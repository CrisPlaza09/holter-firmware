/* Tests de la cadena completa y su empaquetado — pio test -e native -f test_cadena */
#include <unity.h>
#include <string.h>
#include "cadena.h"
#include "ecg_sintetico.h"
#include "fsm_presion.h"

void setUp(void) {}
void tearDown(void) {}

static cadena_t C;
static ecg_sint_t G;

static void iniciar(void)
{
    cadena_config_t cfg = cadena_config_defecto();
    cadena_iniciar(&C, &cfg);
    ecg_sint_config_t e = ecg_sint_config_defecto();
    ecg_sint_iniciar(&G, &e);
}

/* Avanza s segundos; plano = línea de base (pausa), fuera = electrodo suelto */
static const cadena_salida_t *correr(int s, bool plano = false, bool fuera = false)
{
    const cadena_salida_t *sal = NULL;
    for (int i = 0; i < s * 250; i++) {
        bool r;
        float x = ecg_sint_muestra(&G, &r);
        if (plano) x = 1650.0f;
        if (fuera) x = 3124.0f;
        cadena_muestra(&C, x, fuera, &sal);
    }
    return sal;
}

/* Busca un evento de un tipo entre los generados en el último segundo */
static bool buscar(const cadena_salida_t *s, uint8_t tipo, evento_t *out)
{
    for (uint8_t i = 0; i < s->n_evt_seg; i++)
        if (s->evt_seg[i].tipo == tipo) { if (out) *out = s->evt_seg[i]; return true; }
    return false;
}

/* ¿Está el evento con ese id en alguno de los bloques de eventos cerrados en el segundo? */
static bool en_bloque(const cadena_salida_t *s, uint32_t id)
{
    for (uint8_t b = 0; b < s->n_eventos; b++)
        for (uint16_t i = 0; i < bloque_cabecera_c(s->eventos[b])->n_items; i++)
            if (bloque_leer_evento(s->eventos[b], i).id == id) return true;
    return false;
}

void test_un_segundo_produce_bloques_validos(void)
{
    iniciar();
    const cadena_salida_t *s = NULL;
    int cierres = 0;
    for (int i = 0; i < 250 * 3; i++) {
        bool r;
        if (cadena_muestra(&C, ecg_sint_muestra(&G, &r), false, &s)) {
            cierres++;
            TEST_ASSERT_TRUE(bloque_verificar(s->ecg->datos, bloque_largo(s->ecg)));
            TEST_ASSERT_TRUE(bloque_verificar(s->detector->datos, bloque_largo(s->detector)));
            TEST_ASSERT_EQUAL_UINT16(250, bloque_cabecera_c(s->ecg)->n_items);
            TEST_ASSERT_EQUAL_UINT32((uint32_t)(cierres - 1), bloque_cabecera_c(s->ecg)->seq);
            TEST_ASSERT_EQUAL_UINT32(bloque_cabecera_c(s->ecg)->seq, bloque_cabecera_c(s->detector)->seq);
            TEST_ASSERT_TRUE(bloque_cabecera_c(s->ecg)->t0_ms == (uint64_t)(cierres - 1) * 1000u);
            TEST_ASSERT_TRUE(bloque_cabecera_c(s->detector)->t0_ms == bloque_cabecera_c(s->ecg)->t0_ms);
            TEST_ASSERT_EQUAL_UINT8(DET_RESUMEN, bloque_leer_det(s->detector, 0).tipo);
            TEST_ASSERT_EQUAL_UINT8(0, s->n_eventos);                  /* sin urgencias: sin relleno */
            TEST_ASSERT_EQUAL_UINT32(bloque_cabecera_c(s->ecg)->seq, s->vivo.seq_ecg_actual);
            TEST_ASSERT_EQUAL_UINT8(CADENA_SOC_SIN_MEDICION, s->vivo.soc);
        }
    }
    TEST_ASSERT_EQUAL_INT(3, cierres);
}

void test_fc_en_reposo(void)
{
    iniciar();
    const cadena_salida_t *s = correr(20);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, s->clase_calidad);
    TEST_ASSERT_TRUE(s->fc.valida);
    TEST_ASSERT_INT_WITHIN(20, 720, s->vivo.fc_x10);                 /* 72 lpm ± 2 */
    det_item_t r = bloque_leer_det(s->detector, 0);
    TEST_ASSERT_EQUAL_UINT16(s->vivo.fc_x10, r.resumen.fc_x10);      /* la FC del segundo, en el DETECTOR */
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_VALIDA, r.resumen.calidad);
    TEST_ASSERT_TRUE(r.resumen.flags & DET_F_FC_VALIDA);
    TEST_ASSERT_EQUAL_UINT8(0, s->n_urgentes);
}

void test_pausa_alarma_y_confirmacion(void)
{
    iniciar();
    correr(20);
    /* Pausa: línea plana hasta que aparezca la alarma */
    const cadena_salida_t *s = NULL;
    evento_t alarma; memset(&alarma, 0, sizeof alarma);
    bool hay = false;
    for (int k = 0; k < 8 && !hay; k++) {
        s = correr(1, true);
        for (uint8_t i = 0; i < s->n_urgentes; i++)
            if (s->urgentes[i].tipo == EV_ALARMA && s->urgentes[i].p.alarma.codigo == AL_PAUSA) { alarma = s->urgentes[i]; hay = true; }
    }
    TEST_ASSERT_TRUE(hay);
    TEST_ASSERT_EQUAL_UINT8(1, alarma.p.alarma.activa);
    TEST_ASSERT_EQUAL_UINT8(PRIO_ALTA, alarma.p.alarma.prioridad);
    TEST_ASSERT_EQUAL_UINT8(AL_FISIOLOGICA, alarma.p.alarma.clase);
    TEST_ASSERT_EQUAL_UINT8(1, s->n_eventos);                        /* la alarma cierra el bloque */
    TEST_ASSERT_TRUE(en_bloque(s, alarma.id));
    TEST_ASSERT_TRUE(s->vivo.fallas & VIVO_FIS_PAUSA);              /* V9: fisiológica */
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas_tecnicas);
    /* V9: la alarma ya no cambia el estado: sigue en adquisición, sin transición */
    TEST_ASSERT_FALSE(buscar(s, EV_TRANSICION_FSM, NULL));
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, s->vivo.estado_fsm);
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, alarma.estado_fsm);        /* ocurrió estando en adquisición */
    TEST_ASSERT_EQUAL_UINT8(LED_PARPADEO, s->led);
    TEST_ASSERT_EQUAL_UINT8(ALM_PAUSA, s->alarma_principal);

    /* Confirmación desde el cuidador */
    TEST_ASSERT_TRUE(cadena_confirmar(&C, alarma.id, 1));
    s = correr(1, true);
    evento_t ack;
    TEST_ASSERT_TRUE(buscar(s, EV_ACK_ALARMA, &ack));
    TEST_ASSERT_EQUAL_UINT32(alarma.id, ack.p.ack.id_alarma);
    TEST_ASSERT_EQUAL_UINT8(1, ack.p.ack.origen);
    TEST_ASSERT_TRUE(ack.id > alarma.id);                           /* evento nuevo, no modifica */
    TEST_ASSERT_TRUE(en_bloque(s, ack.id));
    TEST_ASSERT_FALSE(alarmas_hay_sin_confirmar(&C.alm));
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, ack.estado_fsm);
    TEST_ASSERT_EQUAL_UINT8(LED_FIJO, s->led);                       /* confirmada: LED fijo */

    /* Vuelve el ritmo: la alarma termina (EV_ALARMA con activa = 0) y el aviso se apaga */
    bool termino = false;
    evento_t fin;
    for (int k = 0; k < 20 && !termino; k++) {
        s = correr(1);
        termino = buscar(s, EV_ALARMA, &fin) && fin.p.alarma.activa == 0;
    }
    TEST_ASSERT_TRUE(termino);
    TEST_ASSERT_EQUAL_UINT8(AL_PAUSA, fin.p.alarma.codigo);
    TEST_ASSERT_EQUAL_UINT8(LED_APAGADO, s->led);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);
}

void test_confirmar_id_inexistente_no_genera_evento(void)
{
    iniciar();
    correr(5);
    cadena_confirmar(&C, 9999, 1);
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_FALSE(buscar(s, EV_ACK_ALARMA, NULL));
}

void test_hora_sincronizada(void)
{
    iniciar();
    correr(3);
    const uint64_t T = 1790000000000ull;
    cadena_fijar_hora(&C, T);                    /* justo entre dos segundos */
    const cadena_salida_t *s = correr(1);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_SYNC_RTC, &e));                   /* no se perdió */
    TEST_ASSERT_TRUE(e.t_ms == T);
    /* salto de "ms desde el encendido" (3000) a hora Unix: ~1,8e12 ms, fuera de un int32 */
    TEST_ASSERT_TRUE(e.p.sync_rtc.delta_ms == (int64_t)T - 3000);
    /* en el borde, el bloque nuevo aún no tenía muestras: t0 corregido y sin marca */
    TEST_ASSERT_TRUE(bloque_cabecera_c(s->ecg)->t0_ms == T);
    TEST_ASSERT_TRUE(bloque_cabecera_c(s->detector)->t0_ms == T);
    TEST_ASSERT_FALSE(bloque_cabecera_c(s->ecg)->calidad & CAL_RTC_AJUSTADO);
    TEST_ASSERT_TRUE(s->n_eventos >= 1 && en_bloque(s, e.id));       /* el cambio de hora cierra el bloque */
    s = correr(1);
    TEST_ASSERT_TRUE(bloque_cabecera_c(s->ecg)->t0_ms == T + 1000);
    TEST_ASSERT_FALSE(bloque_cabecera_c(s->ecg)->calidad & CAL_RTC_AJUSTADO);
    TEST_ASSERT_TRUE(s->vivo.t_ms >= T);
}

void test_hora_a_mitad_de_segundo(void)
{
    iniciar();
    correr(2);
    for (int i = 0; i < 100; i++) { bool r; cadena_muestra(&C, ecg_sint_muestra(&G, &r), false, NULL); }
    cadena_fijar_hora(&C, 1790000000000ull);
    const cadena_salida_t *s = NULL;
    for (int i = 0; i < 150; i++) { bool r; cadena_muestra(&C, ecg_sint_muestra(&G, &r), false, &s); }
    TEST_ASSERT_TRUE(buscar(s, EV_SYNC_RTC, NULL));
    TEST_ASSERT_TRUE(bloque_cabecera_c(s->ecg)->calidad & CAL_RTC_AJUSTADO);
    TEST_ASSERT_TRUE(s->vivo.t_ms == 1790000000000ull + 149 * 4);
}

void test_electrodo_suelto(void)
{
    iniciar();
    correr(10);
    const cadena_salida_t *s = correr(1, false, true);
    TEST_ASSERT_TRUE(bloque_cabecera_c(s->ecg)->calidad & CAL_LEADS_OFF);
    TEST_ASSERT_EQUAL_UINT8(CALIDAD_DESCONECTADO, s->clase_calidad);
    bool alarma = false;
    for (int k = 0; k < 6 && !alarma; k++) {
        s = correr(1, false, true);
        for (uint8_t i = 0; i < s->n_urgentes; i++)
            alarma |= s->urgentes[i].p.alarma.codigo == AL_ELECTRODO && s->urgentes[i].p.alarma.activa;
    }
    TEST_ASSERT_TRUE(alarma);
    TEST_ASSERT_FALSE(C.alm.a[ALM_PAUSA].activa);                   /* línea plana por electrodo ≠ pausa */
}

void test_los_ids_son_unicos_y_crecientes(void)
{
    iniciar();
    uint32_t ultimo = 0;
    for (int k = 0; k < 30; k++) {
        const cadena_salida_t *s = correr(1, k >= 15 && k < 22);
        for (uint8_t i = 0; i < s->n_evt_seg; i++) {
            TEST_ASSERT_TRUE(s->evt_seg[i].id > ultimo);
            ultimo = s->evt_seg[i].id;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(0, C.eventos_perdidos);
}

void test_salida_sigue_valida_hasta_el_proximo_segundo(void)
{
    /* Quien envía por BLE lee el bloque cerrado mientras la cadena ya llena el siguiente */
    iniciar();
    const cadena_salida_t *s = correr(2);
    const bloque_t *ecg = s->ecg, *det = s->detector;
    uint8_t copia[TAM_BLOQUE_ECG], copia_det[TAM_BLOQUE_DET];
    memcpy(copia, ecg->datos, sizeof copia);
    memcpy(copia_det, det->datos, sizeof copia_det);
    for (int i = 0; i < 249; i++) { bool r; cadena_muestra(&C, ecg_sint_muestra(&G, &r), false, NULL); }
    TEST_ASSERT_EQUAL_MEMORY(copia, ecg->datos, sizeof copia);
    TEST_ASSERT_EQUAL_MEMORY(copia_det, det->datos, sizeof copia_det);
}

void test_detector_anota_cada_latido_cerca_del_r_real(void)
{
    iniciar();
    correr(10);                  /* aprendizaje (2 s) y plantilla (8 latidos, ~8 s a 72 lpm) */
    uint32_t r_reales[64]; int nr = 0, qrs = 0, cerca = 0;
    for (int k = 0; k < 20; k++) {
        const cadena_salida_t *s = NULL;
        for (int i = 0; i < 250; i++) {
            bool es_r;
            float x = ecg_sint_muestra(&G, &es_r);
            if (es_r && nr < 64) r_reales[nr++] = C.n;
            cadena_muestra(&C, x, false, &s);
        }
        uint32_t n0 = bloque_cabecera_c(s->detector)->seq * 250;
        for (uint16_t i = 1; i < bloque_cabecera_c(s->detector)->n_items; i++) {
            det_item_t d = bloque_leer_det(s->detector, i);
            TEST_ASSERT_EQUAL_UINT8(DET_CANDIDATO, d.tipo);
            if (d.candidato.decision != QRS_DEC_QRS) continue;
            qrs++;
            int32_t pos = (int32_t)n0 + d.candidato.pos;
            for (int j = 0; j < nr; j++) if (pos - (int32_t)r_reales[j] <= 8 && (int32_t)r_reales[j] - pos <= 8) { cerca++; break; }
            TEST_ASSERT_TRUE(d.candidato.corr_x1000 >= 900);         /* pasó la prueba de forma */
        }
    }
    TEST_ASSERT_INT_WITHIN(1, 24, qrs);                             /* 72 lpm × 20 s */
    TEST_ASSERT_EQUAL_INT(qrs, cerca);                              /* todos a ≤ 32 ms del R real */
}

void test_sin_urgencias_no_se_cierran_bloques_de_eventos(void)
{
    /* En la SD cada bloque de eventos ocupa 512 B: cerrarlo cada segundo sería casi todo relleno */
    iniciar();
    int cerrados = 0;
    for (int k = 0; k < 60; k++) cerrados += correr(1)->n_eventos;
    TEST_ASSERT_EQUAL_INT(0, cerrados);
    /* La pausa cierra un bloque con todo lo acumulado: arranque y alarma (V9: la alarma ya no
     * genera una transición a ALARMA) */
    const cadena_salida_t *s = NULL;
    for (int k = 0; k < 8 && !cerrados; k++) { s = correr(1, true); cerrados += s->n_eventos; }
    TEST_ASSERT_EQUAL_INT(1, cerrados);
    const bloque_t *b = s->eventos[0];
    TEST_ASSERT_EQUAL_UINT16(2, bloque_cabecera_c(b)->n_items);
    evento_t e0 = bloque_leer_evento(b, 0);
    TEST_ASSERT_EQUAL_UINT8(EV_TRANSICION_FSM, e0.tipo);            /* REPOSO → ADQ del segundo 0 */
    TEST_ASSERT_TRUE(bloque_cabecera_c(b)->t0_ms == e0.t_ms);       /* t0 = hora del primer evento */
    TEST_ASSERT_EQUAL_UINT8(EV_ALARMA, bloque_leer_evento(b, 1).tipo);
    TEST_ASSERT_TRUE(bloque_verificar(b->datos, bloque_largo(b)));
}

void test_bloque_de_eventos_lleno_a_mitad_de_segundo(void)
{
    iniciar();
    correr(2);                                                       /* bloque abierto con 1 evento */
    for (int i = 0; i < 16; i++) cadena_fijar_hora(&C, 1790000000000ull + (uint64_t)i);
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(2, s->n_eventos);                        /* uno lleno + el resto al cerrar */
    TEST_ASSERT_EQUAL_UINT16(EVT_POR_BLOQUE, bloque_cabecera_c(s->eventos[0])->n_items);
    TEST_ASSERT_EQUAL_UINT16(2, bloque_cabecera_c(s->eventos[1])->n_items);
    TEST_ASSERT_TRUE(bloque_cabecera_c(s->eventos[1])->seq == bloque_cabecera_c(s->eventos[0])->seq + 1);
    TEST_ASSERT_EQUAL_UINT32(0, C.eventos_perdidos);
}

void test_qrs_recortado_mantiene_calidad_valida(void)
{
    /* La punta de cada QRS toca el borde del ADC (divisor_01): la calidad debe seguir válida y
     * sin alarmas; la máscara del bloque sí registra el recorte */
    iniciar();
    const cadena_salida_t *s = NULL;
    int validos = 0, con_marca = 0;
    for (int k = 0; k < 20; k++) {
        for (int i = 0; i < 250; i++) {
            bool r;
            /* R sintético de 500 mV × 3,5 → 3400 mV: recorta en rachas de ≤ 5 muestras */
            float x = 1650.0f + 3.5f * (ecg_sint_muestra(&G, &r) - 1650.0f);
            if (x > 3100.0f) x = 3100.0f;
            if (x < 142.0f) x = 142.0f;
            cadena_muestra(&C, x, false, &s);
        }
        validos += s->clase_calidad == CALIDAD_VALIDA;
        con_marca += (bloque_cabecera_c(s->ecg)->calidad & CAL_SATURACION) != 0;
    }
    TEST_ASSERT_TRUE(con_marca >= 15);                               /* sí hubo recorte */
    TEST_ASSERT_TRUE(validos >= 16);                                 /* salvo el arranque */
    TEST_ASSERT_TRUE(s->fc.valida);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);
}

void test_continua_una_sesion_guardada(void)
{
    /* Al continuar una sesión de la SD, la cadena parte desde los seq e id que entrega almacen */
    cadena_config_t cfg = cadena_config_defecto();
    cfg.seq_inicial = 500;
    cfg.seq_evt_inicial = 7;
    cfg.id_evento_base = 300;
    cadena_iniciar(&C, &cfg);
    ecg_sint_config_t e = ecg_sint_config_defecto();
    ecg_sint_iniciar(&G, &e);
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_EQUAL_UINT32(500, bloque_cabecera_c(s->ecg)->seq);
    TEST_ASSERT_EQUAL_UINT32(500, bloque_cabecera_c(s->detector)->seq);
    bool hubo_bloque = false;
    uint32_t seq_evt_esperado = 7;
    for (int k = 0; k < 25; k++) {
        s = correr(1, k >= 5);                                        /* pausa: alarma */
        for (uint8_t i = 0; i < s->n_evt_seg; i++) TEST_ASSERT_TRUE(s->evt_seg[i].id > 300);
        for (uint8_t b = 0; b < s->n_eventos; b++) {
            TEST_ASSERT_EQUAL_UINT32(seq_evt_esperado++, bloque_cabecera_c(s->eventos[b])->seq);
            hubo_bloque = true;
        }
    }
    TEST_ASSERT_TRUE(hubo_bloque);
    TEST_ASSERT_EQUAL_UINT32(525, bloque_cabecera_c(s->ecg)->seq);         /* 500 + 26 s − 1 */
}


/* ---------------- V5: batería y presión */
void test_v5_bateria_en_vivo_y_evento(void)
{
    iniciar();
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(CADENA_SOC_SIN_MEDICION, s->vivo.soc);
    cadena_fijar_bateria(&C, 7600, 70, ALM_EXT_NORMAL);
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(70, s->vivo.soc);
    TEST_ASSERT_EQUAL_UINT16(7600, s->vivo.vbat_mv);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_BATERIA, &e));                     /* primera lectura: se publica */
    TEST_ASSERT_EQUAL_UINT8(70, e.p.bateria.soc);
    cadena_fijar_bateria(&C, 7580, 68, ALM_EXT_NORMAL);              /* cambio < 5 puntos: no */
    s = correr(1);
    TEST_ASSERT_FALSE(buscar(s, EV_BATERIA, NULL));
    cadena_fijar_bateria(&C, 7400, 45, ALM_EXT_NORMAL);
    s = correr(1);
    TEST_ASSERT_TRUE(buscar(s, EV_BATERIA, NULL));
    cadena_fijar_bateria(&C, 7290, 45, ALM_EXT_NORMAL);              /* mismo %, −110 mV: también */
    s = correr(1);
    TEST_ASSERT_TRUE(buscar(s, EV_BATERIA, &e));
    TEST_ASSERT_TRUE(en_bloque(s, e.id));                            /* el bloque se cerró: llega ya */
    for (uint8_t i = 0; i < s->n_urgentes; i++) TEST_ASSERT_NOT_EQUAL(EV_BATERIA, s->urgentes[i].tipo);   /* no va por ALARMA */
}

void test_v5_bateria_baja_activa_la_alarma(void)
{
    iniciar();
    correr(12);                                                      /* que pase el aprendizaje */
    cadena_fijar_bateria(&C, 6900, 15, ALM_EXT_FUERA);
    const cadena_salida_t *s = NULL;
    for (int i = 0; i < 6; i++) s = correr(1);
    TEST_ASSERT_TRUE(s->vivo.fallas_tecnicas & VIVO_TEC_BATERIA);  /* V9: técnica */
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, s->vivo.estado_fsm);
}

void test_v5_medicion_estado_vivo_y_evento_presion(void)
{
    iniciar();
    correr(2);
    cadena_fijar_presion_vivo(&C, 1234, FASE_PRES_INFLANDO);
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_EQUAL_UINT16(1234, s->vivo.presion_actual_x10);
    TEST_ASSERT_EQUAL_UINT8(FASE_PRES_INFLANDO, s->vivo.fase_presion);
    TEST_ASSERT_EQUAL_UINT8(EST_MED_PRESION, s->vivo.estado_fsm);
    cadena_fijar_presion_vivo(&C, 280, FASE_PRES_NINGUNA);
    resultado_presion_t r;
    memset(&r, 0, sizeof(r));
    r.sis_x10 = 1232; r.dia_x10 = 708; r.med_x10 = 878; r.fc_x10 = 711; r.codigo = PRES_OK;
    const uint32_t id = cadena_publicar_presion(&C, &r);
    s = correr(1);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_PRESION, &e));
    TEST_ASSERT_EQUAL_UINT32(id, e.id);
    TEST_ASSERT_EQUAL_UINT16(1232, e.p.presion.sis_x10);
    TEST_ASSERT_TRUE(en_bloque(s, id));                              /* urgente: el bloque se cerró */
    bool urgente = false;
    for (uint8_t i = 0; i < s->n_urgentes; i++) if (s->urgentes[i].id == id) urgente = true;
    TEST_ASSERT_TRUE(urgente);                                       /* va también por ALARMA */
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, s->vivo.estado_fsm);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);                      /* 123/71: sin alarma */
}

/* V9: presión alta y baja ya no son alarmas (las informa la página desde EV_PRESION) */
void test_v9_presion_alta_no_es_alarma(void)
{
    iniciar();
    correr(2);
    resultado_presion_t r;
    memset(&r, 0, sizeof(r));
    r.sis_x10 = 1700; r.dia_x10 = 950; r.codigo = PRES_OK;
    cadena_publicar_presion(&C, &r);
    const cadena_salida_t *s = correr(1);
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas_tecnicas);
    r.sis_x10 = 0; r.dia_x10 = 0; r.codigo = PRES_ERR_INFLADO_INSUFICIENTE;   /* del análisis (motivo 0) */
    cadena_publicar_presion(&C, &r);
    correr(1);
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas_tecnicas);
}

/* V9: la caída de presión al inflar (aborto, motivo ≠ 0) es la única alarma de presión */
void test_v9_caida_de_presion_es_alarma_tecnica(void)
{
    iniciar();
    correr(2);
    resultado_presion_t r;
    memset(&r, 0, sizeof(r));
    r.codigo = PRES_ERR_INFLADO_INSUFICIENTE;
    r.motivo = 3;                                                    /* FP_MOTIVO_INFLADO_INSUFICIENTE */
    cadena_publicar_presion(&C, &r);
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_TRUE(s->vivo.fallas_tecnicas & VIVO_TEC_CAIDA_PRESION);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_ALARMA, &e));
    TEST_ASSERT_EQUAL_UINT8(AL_CAIDA_PRESION, e.p.alarma.codigo);
    TEST_ASSERT_EQUAL_UINT8(AL_TECNICA, e.p.alarma.clase);
    TEST_ASSERT_EQUAL_UINT8(LED_PARPADEO, s->led);
}

/* V9: durante la medición se congela el análisis del ECG; el crudo se sigue entregando */
void test_v9_congelamiento_durante_la_medicion(void)
{
    iniciar();
    const cadena_salida_t *s = correr(20);
    TEST_ASSERT_TRUE(s->fc.valida);
    TEST_ASSERT_FALSE(cadena_congelado(&C));
    cadena_fijar_presion_vivo(&C, 500, FASE_PRES_INFLANDO);
    TEST_ASSERT_TRUE(cadena_congelado(&C));
    for (int k = 0; k < 10; k++) {
        s = correr(1);
        TEST_ASSERT_TRUE(s->congelado);
        TEST_ASSERT_FALSE(s->fc.valida);
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_PAUSA_PRESION, s->clase_calidad);
        TEST_ASSERT_EQUAL_UINT8(CALIDAD_PAUSA_PRESION, s->vivo.calidad);
        TEST_ASSERT_EQUAL_UINT16(0, s->vivo.fc_x10);
        TEST_ASSERT_EQUAL_UINT16(250, bloque_cabecera_c(s->ecg)->n_items);          /* crudo completo */
        TEST_ASSERT_TRUE(bloque_cabecera_c(s->ecg)->calidad & CAL_PRESION);
        TEST_ASSERT_EQUAL_UINT8(1, bloque_cabecera_c(s->detector)->n_items);        /* solo el resumen */
        TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);
    }
    TEST_ASSERT_EQUAL_UINT8(EST_MED_PRESION, s->vivo.estado_fsm);
    cadena_fijar_presion_vivo(&C, 30, FASE_PRES_PURGANDO);
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(EST_DESCARGA_BRAZALETE, s->vivo.estado_fsm);
    TEST_ASSERT_TRUE(s->congelado);
    cadena_fijar_presion_vivo(&C, 0, FASE_PRES_NINGUNA);
    s = correr(1);                                                   /* guarda de 2 s */
    TEST_ASSERT_TRUE(s->congelado);
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, s->vivo.estado_fsm);
    s = correr(1);
    TEST_ASSERT_TRUE(s->congelado);
    s = correr(1);
    TEST_ASSERT_FALSE(s->congelado);
    TEST_ASSERT_FALSE(bloque_cabecera_c(s->ecg)->calidad & CAL_PRESION);
    /* el detector reaprende y la FC vuelve, sin alarmas falsas */
    bool vuelve = false;
    for (int k = 0; k < 15 && !vuelve; k++) { s = correr(1); vuelve = s->fc.valida; }
    TEST_ASSERT_TRUE(vuelve);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas);
    TEST_ASSERT_EQUAL_UINT8(0, s->vivo.fallas_tecnicas);
}

/* V9: con esperar_listo, el arranque dura hasta cadena_fijar_listo */
void test_v9_arranque_espera_la_tara(void)
{
    cadena_config_t cfg = cadena_config_defecto();
    cfg.esperar_listo = true;
    cadena_iniciar(&C, &cfg);
    ecg_sint_config_t e = ecg_sint_config_defecto();
    ecg_sint_iniciar(&G, &e);
    const cadena_salida_t *s = correr(5);
    TEST_ASSERT_EQUAL_UINT8(EST_REPOSO, s->vivo.estado_fsm);
    cadena_fijar_listo(&C, true);
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(EST_ADQ_ECG, s->vivo.estado_fsm);
    evento_t tr;
    TEST_ASSERT_TRUE(buscar(s, EV_TRANSICION_FSM, &tr));
    TEST_ASSERT_EQUAL_UINT8(EST_CAUSA_INICIO, tr.p.transicion.causa);
}

/* V9: microSD en fallas_tecnicas */
void test_v9_alarma_de_microsd(void)
{
    iniciar();
    correr(2);
    const cadena_salida_t *s = NULL;
    for (int k = 0; k < 6; k++) { cadena_fijar_almacenamiento(&C, ALM_EXT_FUERA); s = correr(1); }
    TEST_ASSERT_TRUE(s->vivo.fallas_tecnicas & VIVO_TEC_ALMACENAMIENTO);
}

/* V12: los motivos que cadena traduce a alarmas coinciden con fp_motivo_t */
void test_v12_motivos_coinciden(void)
{
    TEST_ASSERT_EQUAL_INT(FP_MOTIVO_SOBREPRESION, CADENA_MOTIVO_SOBREPRESION);
    TEST_ASSERT_EQUAL_INT(FP_MOTIVO_TIEMPO, CADENA_MOTIVO_TIEMPO);
    TEST_ASSERT_EQUAL_INT(FP_MOTIVO_TIEMPO_INFLADO, CADENA_MOTIVO_TIEMPO_INFLADO);
}

/* V12 (ALM-3): cada motivo de aborto da su alarma técnica de falla neumática, con su código */
static void falla_por_motivo(uint8_t motivo, uint8_t codigo_esperado)
{
    iniciar();
    correr(2);
    resultado_presion_t r;
    memset(&r, 0, sizeof(r));
    fsm_presion_resultado_aborto((fp_motivo_t)motivo, 0.0f, &r);
    cadena_publicar_presion(&C, &r);
    const cadena_salida_t *s = correr(1);
    TEST_ASSERT_TRUE(s->vivo.fallas_tecnicas & VIVO_TEC_FALLA_NEUMATICA);
    TEST_ASSERT_FALSE(s->vivo.fallas_tecnicas & VIVO_TEC_CAIDA_PRESION);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_ALARMA, &e));
    TEST_ASSERT_EQUAL_UINT8(codigo_esperado, e.p.alarma.codigo);
    TEST_ASSERT_EQUAL_UINT8(AL_TECNICA, e.p.alarma.clase);
    TEST_ASSERT_EQUAL_UINT8(LED_PARPADEO, s->led);
    s = correr(31);                                   /* aviso de 30 s y se apaga sola */
    TEST_ASSERT_FALSE(s->vivo.fallas_tecnicas & VIVO_TEC_FALLA_NEUMATICA);
}
void test_v12_sobrepresion_es_alarma(void) { falla_por_motivo(FP_MOTIVO_SOBREPRESION, AL_SOBREPRESION); }
void test_v12_bomba_es_alarma(void)        { falla_por_motivo(FP_MOTIVO_TIEMPO_INFLADO, AL_FALLA_BOMBA); }
void test_v12_valvula_es_alarma(void)      { falla_por_motivo(FP_MOTIVO_TIEMPO, AL_FALLA_VALVULA); }

/* V12: la purga que no vacía (la informa el programa) también es falla de válvula */
void test_v12_falla_de_purga(void)
{
    iniciar();
    correr(2);
    cadena_falla_neumatica(&C, AL_FALLA_VALVULA);
    const cadena_salida_t *s = correr(1);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_ALARMA, &e));
    TEST_ASSERT_EQUAL_UINT8(AL_FALLA_VALVULA, e.p.alarma.codigo);
}

/* V12 (PWR-6): batería crítica 30 s → alarma alta; el apagado pasa la FSM a APAGADO_SEGURO */
void test_v12_bateria_critica_y_apagado(void)
{
    iniciar();
    correr(2);
    const cadena_salida_t *s = NULL;
    for (int k = 0; k < 29; k++) { cadena_fijar_bateria_critica(&C, ALM_EXT_FUERA, 6300); s = correr(1); }
    TEST_ASSERT_FALSE(s->vivo.fallas_tecnicas & VIVO_TEC_BATERIA_CRITICA);
    cadena_fijar_bateria_critica(&C, ALM_EXT_FUERA, 6300);
    s = correr(1);
    TEST_ASSERT_TRUE(s->vivo.fallas_tecnicas & VIVO_TEC_BATERIA_CRITICA);
    evento_t e;
    TEST_ASSERT_TRUE(buscar(s, EV_ALARMA, &e));
    TEST_ASSERT_EQUAL_UINT8(AL_BATERIA_CRITICA, e.p.alarma.codigo);
    TEST_ASSERT_EQUAL_UINT8(PRIO_ALTA, e.p.alarma.prioridad);
    cadena_fijar_apagado(&C);
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(EST_APAGADO_SEGURO, s->estado_fsm);
    TEST_ASSERT_EQUAL_UINT8(EST_APAGADO_SEGURO, s->vivo.estado_fsm);
    cadena_fijar_presion_vivo(&C, 0, FASE_PRES_PURGANDO);           /* no sale aunque cambie la fase */
    s = correr(1);
    TEST_ASSERT_EQUAL_UINT8(EST_APAGADO_SEGURO, s->estado_fsm);
}

/* V12: con la lectura desconocida (divisor suelto) no hay batería crítica */
void test_v12_bateria_desconocida_no_apaga(void)
{
    iniciar();
    correr(2);
    const cadena_salida_t *s = NULL;
    for (int k = 0; k < 40; k++) { cadena_fijar_bateria_critica(&C, ALM_EXT_DESCONOCIDA, 0); s = correr(1); }
    TEST_ASSERT_FALSE(s->vivo.fallas_tecnicas & VIVO_TEC_BATERIA_CRITICA);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_un_segundo_produce_bloques_validos);
    RUN_TEST(test_fc_en_reposo);
    RUN_TEST(test_pausa_alarma_y_confirmacion);
    RUN_TEST(test_confirmar_id_inexistente_no_genera_evento);
    RUN_TEST(test_hora_sincronizada);
    RUN_TEST(test_hora_a_mitad_de_segundo);
    RUN_TEST(test_electrodo_suelto);
    RUN_TEST(test_los_ids_son_unicos_y_crecientes);
    RUN_TEST(test_salida_sigue_valida_hasta_el_proximo_segundo);
    RUN_TEST(test_detector_anota_cada_latido_cerca_del_r_real);
    RUN_TEST(test_sin_urgencias_no_se_cierran_bloques_de_eventos);
    RUN_TEST(test_bloque_de_eventos_lleno_a_mitad_de_segundo);
    RUN_TEST(test_qrs_recortado_mantiene_calidad_valida);
    RUN_TEST(test_continua_una_sesion_guardada);
    RUN_TEST(test_v5_bateria_en_vivo_y_evento);
    RUN_TEST(test_v5_bateria_baja_activa_la_alarma);
    RUN_TEST(test_v5_medicion_estado_vivo_y_evento_presion);
    RUN_TEST(test_v9_presion_alta_no_es_alarma);
    RUN_TEST(test_v9_caida_de_presion_es_alarma_tecnica);
    RUN_TEST(test_v9_congelamiento_durante_la_medicion);
    RUN_TEST(test_v9_arranque_espera_la_tara);
    RUN_TEST(test_v9_alarma_de_microsd);
    RUN_TEST(test_v12_motivos_coinciden);
    RUN_TEST(test_v12_sobrepresion_es_alarma);
    RUN_TEST(test_v12_bomba_es_alarma);
    RUN_TEST(test_v12_valvula_es_alarma);
    RUN_TEST(test_v12_falla_de_purga);
    RUN_TEST(test_v12_bateria_critica_y_apagado);
    RUN_TEST(test_v12_bateria_desconocida_no_apaga);
    return UNITY_END();
}
