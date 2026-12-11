/* cadena.cpp — ver cadena.h. */
#include "cadena.h"
#include <string.h>

#define FS_HZ 250
#define MS_MUESTRA (1000 / FS_HZ)

cadena_config_t cadena_config_defecto(void)
{
    cadena_config_t c;
    c.sesion = 1;
    c.frontend = FE_ECG_ADC_INTERNO;
    c.detectar_saturacion = true;
    c.sat_min = 200.0f;
    c.sat_max = 3050.0f;
    c.alarmas = alarmas_config_defecto();
    c.esperar_listo = false;
    c.guarda_presion_s = 2;   /* ESTIMACIÓN: transitorio al soltar las válvulas + filtros */
    c.seq_inicial = 0;
    c.seq_evt_inicial = 0;
    c.id_evento_base = 0;
    return c;
}

uint64_t cadena_tiempo_ms(const cadena_t *c, uint32_t n)
{
    return (uint64_t)(c->offset_ms + (int64_t)n * MS_MUESTRA);
}

/* ------------------------------------------------------------ bloques */

static void abrir_segundo(cadena_t *c)
{
    const uint32_t seq = c->seq_ecg++;
    const uint64_t t0 = cadena_tiempo_ms(c, c->n);
    bloque_iniciar(&c->ecg[c->actual], FLUJO_ECG, FS_HZ, seq, t0, 2, c->cfg.frontend, c->cfg.sesion);
    bloque_iniciar(&c->det[c->actual], FLUJO_DETECTOR, FS_HZ, seq, t0, (uint8_t)sizeof(det_item_t),
                   c->cfg.frontend, c->cfg.sesion);
    c->n_cand = 0;
    c->cand_desborde = false;
}

static void abrir_eventos(cadena_t *c)
{
    bloque_iniciar(&c->evt[c->evt_actual], FLUJO_EVENTOS, 0, c->seq_evt++, 0,
                   (uint8_t)sizeof(evento_t), FE_NINGUNO, c->cfg.sesion);
}

/* Cierra el bloque de eventos abierto (si tiene algo) y abre el siguiente buffer */
static void cerrar_eventos(cadena_t *c)
{
    bloque_t *b = &c->evt[c->evt_actual];
    if (bloque_cabecera_c(b)->n_items == 0) return;
    if (c->n_evt_cerrados >= 2) { c->eventos_perdidos++; return; }   /* no ocurre con < 30 eventos/s */
    bloque_cerrar(b);
    c->evt_cerrados[c->n_evt_cerrados++] = b;
    c->evt_actual = (uint8_t)((c->evt_actual + 1) % 3);
    abrir_eventos(c);
}

void cadena_iniciar(cadena_t *c, const cadena_config_t *cfg)
{
    memset(c, 0, sizeof(*c));
    c->cfg = *cfg;
    qrs_iniciar(&c->qrs);
    if (cfg->detectar_saturacion) qrs_configurar_saturacion(&c->qrs, cfg->sat_min, cfg->sat_max);
    fc_iniciar(&c->fc);
    calidad_iniciar(&c->cal);
    alarmas_iniciar(&c->alm, &cfg->alarmas);
    estado_iniciar(&c->est);
    estado_fijar_listo(&c->est, !cfg->esperar_listo);
    c->seq_ecg = cfg->seq_inicial;
    c->seq_evt = cfg->seq_evt_inicial;
    c->id_evento = cfg->id_evento_base;
    c->soc = CADENA_SOC_SIN_MEDICION;
    c->soc_publicado = -1;
    abrir_segundo(c);
    abrir_eventos(c);
}

/* ------------------------------------------------------------ eventos */

/* Nuevo evento con id propio (los id empiezan en 1: 0 = sin asignar) */
static evento_t nuevo_evento(cadena_t *c, uint8_t tipo)
{
    evento_t e;
    memset(&e, 0, sizeof(e));
    e.id = ++c->id_evento;
    e.t_ms = cadena_tiempo_ms(c, c->n);
    e.tipo = tipo;
    e.estado_fsm = c->est.estado;                 /* estado del dispositivo al ocurrir (ALM-5) */
    return e;
}

/* Agrega el evento al bloque abierto (cerrándolo antes si está lleno). Si es urgente,
 * además va a la lista de urgentes y hará cerrar el bloque al final del segundo. */
static void publicar(cadena_t *c, const evento_t *e, bool urgente)
{
    if (bloque_cabecera_c(&c->evt[c->evt_actual])->n_items >= EVT_POR_BLOQUE) cerrar_eventos(c);
    bloque_t *b = &c->evt[c->evt_actual];
    if (bloque_cabecera_c(b)->n_items == 0) bloque_cabecera(b)->t0_ms = e->t_ms;   /* t0 = primer evento */
    if (!bloque_agregar_evento(b, e)) c->eventos_perdidos++;
    if (c->n_seg_evt < CADENA_MAX_EVT_SEG) c->seg_evt[c->n_seg_evt++] = *e; else c->eventos_perdidos++;
    if (urgente) {
        c->evt_urgente = true;
        if (c->n_urg < CADENA_MAX_URGENTES) c->urg[c->n_urg++] = *e;
        else c->eventos_perdidos++;
    }
}

bool cadena_confirmar(cadena_t *c, uint32_t id_alarma, uint8_t origen)
{
    if (c->n_conf >= CADENA_MAX_CONFIRMACIONES) return false;
    c->conf_pend[c->n_conf] = id_alarma;
    c->conf_origen[c->n_conf] = origen;
    c->n_conf++;
    return true;
}

void cadena_fijar_hora(cadena_t *c, uint64_t t_unix_ms)
{
    int64_t antes = (int64_t)cadena_tiempo_ms(c, c->n);
    c->offset_ms = (int64_t)t_unix_ms - (int64_t)c->n * MS_MUESTRA;
    c->hora_sincronizada = true;
    if (bloque_cabecera_c(&c->ecg[c->actual])->n_items == 0) {
        /* Aún sin muestras: el segundo entero queda en el reloj nuevo */
        bloque_cabecera(&c->ecg[c->actual])->t0_ms = t_unix_ms;
        bloque_cabecera(&c->det[c->actual])->t0_ms = t_unix_ms;
    } else {
        bloque_marcar_calidad(&c->ecg[c->actual], CAL_RTC_AJUSTADO);   /* el bloque cruza el cambio */
    }
    evento_t e = nuevo_evento(c, EV_SYNC_RTC);
    e.p.sync_rtc.delta_ms = (int64_t)t_unix_ms - antes;
    publicar(c, &e, false);
    c->evt_urgente = true;          /* no va por ALARMA, pero cierra el bloque: debe llegar antes
                                       que los bloques que ya usan el reloj nuevo */
}

/* ------------------------------------------------------------ V5: batería y presión */

void cadena_fijar_bateria(cadena_t *c, uint16_t vbat_mv, uint8_t soc, uint8_t ext)
{
    c->vbat_mv = vbat_mv;
    c->soc = soc;
    alarmas_fijar_bateria(&c->alm, ext, vbat_mv);
    if (soc == CADENA_SOC_SIN_MEDICION) return;
    const int d = (int)soc - (int)c->soc_publicado;
    const int dmv = (int)vbat_mv - (int)c->mv_publicado;
    if (c->soc_publicado < 0 || d >= 5 || d <= -5 || dmv >= 100 || dmv <= -100) {
        evento_t e = nuevo_evento(c, EV_BATERIA);
        e.p.bateria.vbat_mv = vbat_mv;
        e.p.bateria.soc = soc;
        e.p.bateria.fallas = ext == ALM_EXT_FUERA ? 1 : 0;
        publicar(c, &e, false);
        c->evt_urgente = true;      /* no va por ALARMA, pero cierra el bloque: si no, esperaría a 15
                                       eventos (horas) sin llegar al cuidador ni a la SD. Son pocos
                                       (cada ~100 mV), así que el relleno extra es despreciable */
        c->soc_publicado = soc;
        c->mv_publicado = vbat_mv;
    }
}

void cadena_fijar_presion_vivo(cadena_t *c, uint16_t presion_x10, uint8_t fase)
{
    c->presion_x10 = presion_x10;
    c->fase_presion = fase;
    estado_fijar_fase(&c->est, fase);
    const bool activa = fase != FASE_PRES_NINGUNA;
    if (!activa && c->presion_activa) { c->hubo_fin_presion = true; c->n_fin_presion = c->n; }
    c->presion_activa = activa;
}

void cadena_fijar_bomba_vivo(cadena_t *c, uint8_t duty) { (void)c; (void)duty; }

void cadena_fijar_listo(cadena_t *c, bool listo) { estado_fijar_listo(&c->est, listo); }

bool cadena_congelado(const cadena_t *c)
{
    if (c->presion_activa) return true;
    return c->hubo_fin_presion && c->n - c->n_fin_presion < (uint32_t)c->cfg.guarda_presion_s * FS_HZ;
}

void cadena_fijar_almacenamiento(cadena_t *c, uint8_t ext) { alarmas_fijar_almacenamiento(&c->alm, ext); }

void cadena_fijar_bateria_critica(cadena_t *c, uint8_t ext, uint16_t vbat_mv)
{
    alarmas_fijar_bateria_critica(&c->alm, ext, vbat_mv);
}

void cadena_falla_neumatica(cadena_t *c, uint8_t codigo_alarma) { alarmas_falla_neumatica(&c->alm, codigo_alarma); }

void cadena_fijar_apagado(cadena_t *c) { estado_fijar_apagado(&c->est); }

uint32_t cadena_publicar_presion(cadena_t *c, const resultado_presion_t *r)
{
    evento_t e = nuevo_evento(c, EV_PRESION);
    e.p.presion = *r;
    publicar(c, &e, true);
    /* V9: aborto porque la presión cayó al inflar. V12 (ALM-3): fallas neumáticas por el motivo */
    if (r->codigo == PRES_ERR_INFLADO_INSUFICIENTE && r->motivo != 0) alarmas_caida_presion(&c->alm);
    switch (r->motivo) {                 /* fp_motivo_t de lib/fsm_presion (no se renumera; test_cadena) */
    case CADENA_MOTIVO_SOBREPRESION:   alarmas_falla_neumatica(&c->alm, AL_SOBREPRESION); break;
    case CADENA_MOTIVO_TIEMPO_INFLADO: alarmas_falla_neumatica(&c->alm, AL_FALLA_BOMBA); break;
    case CADENA_MOTIVO_TIEMPO:         alarmas_falla_neumatica(&c->alm, AL_FALLA_VALVULA); break;
    default: break;
    }
    return e.id;
}

/* ------------------------------------------------------------ cierre del segundo */

static void cerrar_segundo(cadena_t *c)
{
    const uint32_t n = c->n;
    cadena_salida_t *s = &c->sal;

    const bool congelado = c->s_congelado > 0;      /* V9: el segundo tuvo muestras congeladas */
    s->congelado = congelado;
    s->fc = fc_calcular(&c->fc, n);
    if (congelado) { s->fc.valida = false; s->fc.fc_lpm = 0.0f; s->fc.n_rr_validos = 0; }

    calidad_entrada_t ce;
    ce.muestras_fuera = c->s_fuera;
    ce.muestras_saturadas = c->s_sat;
    ce.artefactos_forma = c->s_art_forma;
    ce.relacion_ruido = qrs_relacion_ruido(&c->qrs);
    ce.qrs_aprendiendo = qrs_aprendiendo(&c->qrs);
    calidad_salida_t cs;
    if (congelado) {                                /* la calidad no evalúa lo que no se analizó */
        cs.clase = CALIDAD_PAUSA_PRESION;
        cs.bloquear_reaprendizaje = false;
        cs.reaprender = false;
    } else {
        cs = calidad_evaluar_1s(&c->cal, &ce);
        qrs_bloquear_reaprendizaje(&c->qrs, cs.bloquear_reaprendizaje);
        if (cs.reaprender) qrs_reaprender(&c->qrs, n);
    }
    s->clase_calidad = cs.clase;

    alarmas_entrada_t ae;
    ae.fc_valida = s->fc.valida;
    ae.fc_x10 = s->fc.valida ? (uint16_t)(s->fc.fc_lpm * 10.0f + 0.5f) : 0;
    ae.clase_calidad = cs.clase;
    ae.n_ahora = n;
    ae.hay_r = c->hay_r;
    ae.n_ultimo_r = c->n_ultimo_r;
    ae.congelado = congelado;
    alarma_transicion_t tr[ALM_N];
    uint8_t k = alarmas_evaluar_1s(&c->alm, &ae, tr);
    for (uint8_t i = 0; i < k; i++) {
        const alarma_estado_t *a = &c->alm.a[tr[i].indice];
        evento_t e = nuevo_evento(c, EV_ALARMA);
        e.p.alarma.clase = a->clase;
        e.p.alarma.codigo = a->codigo;
        e.p.alarma.activa = tr[i].activa ? 1 : 0;
        e.p.alarma.prioridad = a->prioridad;
        e.p.alarma.valor = tr[i].valor;
        if (tr[i].activa) alarmas_asignar_id(&c->alm, tr[i].indice, e.id);
        publicar(c, &e, true);
    }

    for (uint8_t i = 0; i < c->n_conf; i++) {
        if (alarmas_confirmar(&c->alm, c->conf_pend[i]) < 0) continue;   /* id que no está activo */
        evento_t e = nuevo_evento(c, EV_ACK_ALARMA);
        e.p.ack.id_alarma = c->conf_pend[i];
        e.p.ack.origen = c->conf_origen[i];
        publicar(c, &e, true);
    }
    c->n_conf = 0;

    /* V9: FSM del sistema (modo de operación). Las transiciones no son urgentes: el estado
     * vigente viaja en vivo_t y el evento queda en el bloque de eventos (SD y cuidador). */
    estado_transicion_t t;
    if (estado_actualizar(&c->est, &t)) {
        evento_t e = nuevo_evento(c, EV_TRANSICION_FSM);   /* ya lleva el estado nuevo */
        e.p.transicion.desde = t.desde;
        e.p.transicion.hacia = t.hacia;
        e.p.transicion.causa = t.causa;
        publicar(c, &e, false);
    }
    s->estado_fsm = c->est.estado;
    s->led = (uint8_t)estado_aviso(&c->alm);
    s->alarma_principal = alarmas_principal(&c->alm);

    /* Bloque DETECTOR: resumen del segundo y candidatos */
    bloque_t *det = &c->det[c->actual];
    det_item_t r;
    memset(&r, 0, sizeof(r));
    r.resumen.tipo = DET_RESUMEN;
    r.resumen.calidad = cs.clase;
    r.resumen.fc_x10 = ae.fc_x10;
    float rr = ce.relacion_ruido * 1000.0f;
    r.resumen.ruido_x1000 = (uint16_t)(rr > 65535.0f ? 65535.0f : (rr < 0.0f ? 0.0f : rr));
    r.resumen.n_rr_validos = s->fc.n_rr_validos;
    r.resumen.flags = (uint8_t)((ce.qrs_aprendiendo ? DET_F_APRENDIENDO : 0) |
                                (cs.bloquear_reaprendizaje ? DET_F_BLOQUEADO : 0) |
                                (c->cand_desborde ? DET_F_DESBORDE : 0) |
                                (s->fc.valida ? DET_F_FC_VALIDA : 0));
    bloque_agregar_det(det, &r);
    for (uint8_t i = 0; i < c->n_cand; i++) bloque_agregar_det(det, &c->cand[i]);

    vivo_t *v = &s->vivo;
    memset(v, 0, sizeof(*v));
    v->t_ms = cadena_tiempo_ms(c, n);
    v->fc_x10 = ae.fc_x10;
    v->soc = c->soc;
    v->vbat_mv = c->vbat_mv;
    v->presion_actual_x10 = c->presion_x10;
    v->fase_presion = c->fase_presion;
    v->calidad = cs.clase;
    v->estado_fsm = c->est.estado;
    alarmas_vivo(&c->alm, &v->fallas, &v->fallas_tecnicas);
    v->seq_ecg_actual = bloque_cabecera_c(&c->ecg[c->actual])->seq;

    bloque_cerrar(&c->ecg[c->actual]);
    bloque_cerrar(det);
    s->ecg = &c->ecg[c->actual];
    s->detector = det;
    c->actual ^= 1;

    /* EVENTOS: se cierra al llenarse o si hubo algo urgente en el segundo */
    if (c->evt_urgente || bloque_cabecera_c(&c->evt[c->evt_actual])->n_items >= EVT_POR_BLOQUE) cerrar_eventos(c);
    c->evt_urgente = false;
    s->n_eventos = c->n_evt_cerrados;
    for (uint8_t i = 0; i < c->n_evt_cerrados; i++) s->eventos[i] = c->evt_cerrados[i];
    c->n_evt_cerrados = 0;

    s->n_evt_seg = c->n_seg_evt;
    memcpy(s->evt_seg, c->seg_evt, c->n_seg_evt * sizeof(evento_t));
    c->n_seg_evt = 0;
    s->n_urgentes = c->n_urg;
    memcpy(s->urgentes, c->urg, c->n_urg * sizeof(evento_t));
    c->n_urg = 0;

    c->s_fuera = c->s_sat = c->s_art_forma = 0;
    c->s_congelado = 0;
}

/* ------------------------------------------------------------ por muestra */

static void anotar_candidato(cadena_t *c, const qrs_etapas_t *e)
{
    if (c->n_cand >= CADENA_MAX_CANDIDATOS) { c->cand_desborde = true; return; }
    const uint32_t n0 = bloque_cabecera_c(&c->ecg[c->actual])->seq * (uint32_t)FS_HZ;
    const uint32_t pos = e->decision == QRS_DEC_QRS ? e->n_r : e->n_candidato;
    det_item_t d;
    memset(&d, 0, sizeof(d));
    d.candidato.tipo = DET_CANDIDATO;
    d.candidato.decision = e->decision;
    d.candidato.pos = (int16_t)((int32_t)pos - (int32_t)n0);
    float cr = e->correlacion * 1000.0f;
    d.candidato.corr_x1000 = (int16_t)(cr > 32767.0f ? 32767.0f : (cr < -32768.0f ? -32768.0f : cr));
    d.candidato.motivo = e->decision == QRS_DEC_ARTEFACTO ? e->motivo : 0;
    c->cand[c->n_cand++] = d;
}

bool cadena_muestra(cadena_t *c, float x, bool fuera, const cadena_salida_t **sal)
{
    bloque_t *ecg = &c->ecg[c->actual];

    /* V9: congelamiento durante la medición de presión (ver cadena.h). El crudo se guarda igual. */
    const bool congelado = cadena_congelado(c);
    if (congelado) { c->s_congelado++; bloque_marcar_calidad(ecg, CAL_PRESION); }
    else if (c->estaba_congelado) { qrs_reiniciar(&c->qrs); fc_iniciar(&c->fc); }   /* al salir */
    c->estaba_congelado = congelado;

    if (!fuera && c->estaba_fuera) qrs_reiniciar(&c->qrs);
    c->estaba_fuera = fuera;
    if (fuera) { bloque_marcar_calidad(ecg, CAL_LEADS_OFF); if (!congelado) c->s_fuera++; }
    /* La máscara del bloque registra cualquier muestra en el borde (dato crudo: hubo recorte);
     * la calidad cuenta solo la saturación sostenida, con el mismo criterio que el detector */
    if (c->cfg.detectar_saturacion && (x <= c->cfg.sat_min || x >= c->cfg.sat_max))
        bloque_marcar_calidad(ecg, CAL_SATURACION);
    if (!fuera && !congelado) {
        uint32_t nr;
        if (qrs_step(&c->qrs, x, c->n, &nr)) {
            fc_agregar_latido(&c->fc, nr);
            c->hay_r = true;
            c->n_ultimo_r = nr;
        }
        if (qrs_saturacion_sostenida(&c->qrs)) c->s_sat++;
        const qrs_etapas_t *e = qrs_etapas(&c->qrs);
        if (e->decision >= QRS_DEC_RUIDO) anotar_candidato(c, e);
        if (e->decision == QRS_DEC_ARTEFACTO && (e->motivo == QRS_ART_AMPLITUD || e->motivo == QRS_ART_FORMA))
            c->s_art_forma++;
    }
    float xr = x < -32768.0f ? -32768.0f : (x > 32767.0f ? 32767.0f : x);
    bloque_agregar_i16(ecg, (int16_t)xr);

    bool cierra = (c->n % FS_HZ) == FS_HZ - 1;
    if (cierra) {
        cerrar_segundo(c);
        if (sal) *sal = &c->sal;
    }
    c->n++;
    /* El segundo siguiente se abre de inmediato (en el otro buffer): así un evento que llegue
     * entre dos muestras, p. ej. la hora, encuentra sus bloques abiertos. */
    if (cierra) abrir_segundo(c);
    return cierra;
}
