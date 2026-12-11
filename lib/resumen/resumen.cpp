/* resumen.cpp — ver resumen.h. */
#include "resumen.h"
#include <string.h>

CT_STATIC_ASSERT(sizeof(resumen_minuto_t) == 14, "resumen_minuto_t debe medir 14 B");
CT_STATIC_ASSERT(sizeof(registro_alarma_t) == 36, "registro_alarma_t debe medir 36 B");
CT_STATIC_ASSERT(sizeof(resumen_cabecera_t) == 76, "resumen_cabecera_t debe medir 76 B");
CT_STATIC_ASSERT(sizeof(registro_presion_t) == 24, "registro_presion_t debe medir 24 B");
CT_STATIC_ASSERT(sizeof(resumen_bateria_t) == 36, "resumen_bateria_t debe medir 36 B");

#define MS_MIN 60000ull

void resumen_iniciar(resumen_t *r)
{
    memset(r, 0, sizeof(*r));
    r->cab.version = RESUMEN_VERSION;
}

static void nueva_sesion(resumen_t *r, uint16_t sesion, uint64_t t)
{
    uint32_t b = r->cab.bloques, p = r->cab.perdidos, c = r->cab.crc_malos;
    resumen_iniciar(r);
    r->cab.bloques = b; r->cab.perdidos = p; r->cab.crc_malos = c;   /* el enlace no se reinicia */
    r->cab.sesion = sesion;
    r->cab.t_inicio_ms = t;
    r->cab.t_ultimo_ms = t;
    r->hay_datos = true;
}

/* Por valor: los structs son packed y un puntero a uno de sus campos puede quedar
 * desalineado (en el Xtensa, excepción al leerlo). */
static uint16_t min_nz(uint16_t actual, uint16_t v) { return (actual == 0 || v < actual) ? v : actual; }
static uint16_t max_u(uint16_t actual, uint16_t v) { return v > actual ? v : actual; }

static void agregar_det(resumen_t *r, uint64_t t0, const det_resumen_t *d)
{
    resumen_cabecera_t *c = &r->cab;
    /* Si la sesión la abrió un evento (llegan antes que el DETECTOR del mismo segundo), el
     * inicio puede retroceder mientras no haya minutos: el registro de alarmas usa tiempos
     * absolutos y no depende de t_inicio */
    if (r->minuto_total == 0 && t0 < c->t_inicio_ms) c->t_inicio_ms = t0;
    if (t0 < c->t_inicio_ms) return;                    /* anterior al inicio: no se ubica */
    uint32_t m = (uint32_t)((t0 - c->t_inicio_ms) / MS_MIN);
    while (r->minuto_total <= m) {                     /* abrir minutos (también los vacíos) */
        memset(&r->min[r->minuto_total % RESUMEN_MAX_MIN], 0, sizeof(resumen_minuto_t));
        r->minuto_total++;
    }
    if (m + RESUMEN_MAX_MIN < r->minuto_total) return;      /* minuto ya descartado */
    resumen_minuto_t *x = &r->min[m % RESUMEN_MAX_MIN];
    uint8_t cal = d->calidad < RESUMEN_N_CALIDAD ? d->calidad : (uint8_t)CALIDAD_RUIDO;
    if (x->s_calidad[cal] < 255) x->s_calidad[cal]++;
    c->s_calidad[cal]++;
    c->s_recibidos++;
    if (t0 > c->t_ultimo_ms) c->t_ultimo_ms = t0;
    uint16_t fc = d->fc_x10;
    if (fc > 0) {
        if (x->s_fc_validos < 255) x->s_fc_validos++;
        x->fc_suma_x10 += fc;
        x->fc_min_x10 = min_nz(x->fc_min_x10, fc);
        x->fc_max_x10 = max_u(x->fc_max_x10, fc);
        c->s_fc_validos++;
        c->fc_suma_x10 += fc;
        c->fc_min_x10 = min_nz(c->fc_min_x10, fc);
        c->fc_max_x10 = max_u(c->fc_max_x10, fc);
    }
}

static void agregar_alarma(resumen_t *r, const evento_t *e)
{
    if (e->p.alarma.activa) {
        for (uint16_t i = 0; i < r->n_al; i++) if (r->al[i].id == e->id) return;   /* repetido */
        if (r->n_al >= RESUMEN_MAX_ALARMAS) {             /* se descarta la más antigua ya terminada */
            uint16_t k = 0;
            while (k < r->n_al && r->al[k].t_fin_ms == 0) k++;
            if (k == r->n_al) { r->alarmas_descartadas++; return; }
            memmove(&r->al[k], &r->al[k + 1], (size_t)(r->n_al - k - 1) * sizeof(registro_alarma_t));
            r->n_al--;
            r->alarmas_descartadas++;
        }
        registro_alarma_t *a = &r->al[r->n_al++];
        memset(a, 0, sizeof(*a));
        a->id = e->id;
        a->t_inicio_ms = e->t_ms;
        a->codigo = e->p.alarma.codigo;
        a->clase = e->p.alarma.clase;
        a->prioridad = e->p.alarma.prioridad;
        a->valor = e->p.alarma.valor;
    } else {
        for (int i = (int)r->n_al - 1; i >= 0; i--)        /* la más reciente abierta del mismo código */
            if (r->al[i].codigo == e->p.alarma.codigo && r->al[i].t_fin_ms == 0) { r->al[i].t_fin_ms = e->t_ms; return; }
    }
}

static void agregar_ack(resumen_t *r, const evento_t *e)
{
    for (uint16_t i = 0; i < r->n_al; i++)
        if (r->al[i].id == e->p.ack.id_alarma && r->al[i].t_ack_ms == 0) { r->al[i].t_ack_ms = e->t_ms; return; }
}

static void agregar_presion(resumen_t *r, const evento_t *e)
{
    for (uint16_t i = 0; i < r->n_pa; i++) if (r->pa[i].id == e->id) return;   /* repetido */
    if (r->n_pa >= RESUMEN_MAX_PRESIONES) {
        memmove(&r->pa[0], &r->pa[1], (size_t)(r->n_pa - 1) * sizeof(registro_presion_t));
        r->n_pa--;
    }
    registro_presion_t *x = &r->pa[r->n_pa++];
    memset(x, 0, sizeof(*x));
    resultado_presion_t p;
    memcpy(&p, &e->p.presion, sizeof(p));       /* por valor: el struct es packed */
    x->id = e->id;
    x->t_ms = e->t_ms;
    x->sis_x10 = p.sis_x10; x->dia_x10 = p.dia_x10; x->med_x10 = p.med_x10; x->fc_x10 = p.fc_x10;
    x->codigo = p.codigo;
    x->n_oscilaciones = p.n_oscilaciones;
}

static void agregar_bateria(resumen_t *r, const evento_t *e)
{
    const uint16_t mv = e->p.bateria.vbat_mv;
    const uint8_t soc = e->p.bateria.soc;
    if (soc == 255) return;                      /* sin medición */
    resumen_bateria_t *b = &r->bat;
    if (!b->hay) {
        b->hay = 1;
        b->soc_primera = b->soc_min = soc; b->mv_primera = b->mv_min = mv; b->t_primera = b->t_min = e->t_ms;
    }
    if (e->t_ms >= b->t_ultima) { b->soc_ultima = soc; b->mv_ultima = mv; b->t_ultima = e->t_ms; }
    if (mv < b->mv_min) { b->mv_min = mv; b->soc_min = soc; b->t_min = e->t_ms; }
    b->n_eventos++;
}

static void correr_tiempos(resumen_t *r, int64_t d)
{
    r->cab.t_inicio_ms = (uint64_t)((int64_t)r->cab.t_inicio_ms + d);
    r->cab.t_ultimo_ms = (uint64_t)((int64_t)r->cab.t_ultimo_ms + d);
    for (uint16_t i = 0; i < r->n_al; i++) {
        registro_alarma_t *a = &r->al[i];
        a->t_inicio_ms = (uint64_t)((int64_t)a->t_inicio_ms + d);
        if (a->t_ack_ms) a->t_ack_ms = (uint64_t)((int64_t)a->t_ack_ms + d);
        if (a->t_fin_ms) a->t_fin_ms = (uint64_t)((int64_t)a->t_fin_ms + d);
    }
    for (uint16_t i = 0; i < r->n_pa; i++) r->pa[i].t_ms = (uint64_t)((int64_t)r->pa[i].t_ms + d);
    if (r->bat.hay) {
        r->bat.t_primera = (uint64_t)((int64_t)r->bat.t_primera + d);
        r->bat.t_ultima = (uint64_t)((int64_t)r->bat.t_ultima + d);
        r->bat.t_min = (uint64_t)((int64_t)r->bat.t_min + d);
    }
    r->cab.hora_sincronizada = 1;
}

static void empezar_si_hace_falta(resumen_t *r, uint64_t t)
{
    if (r->hay_datos) return;
    nueva_sesion(r, r->cab.sesion, t);
    r->cab.hora_sincronizada = t >= 1000000000000ull;
}

void resumen_agregar_evento(resumen_t *r, const evento_t *e)
{
    if (!r->hay_datos) {
        empezar_si_hace_falta(r, e->t_ms);
        if (e->tipo == EV_SYNC_RTC) return;             /* su t ya está en el reloj nuevo */
    }
    switch (e->tipo) {
    case EV_ALARMA:     agregar_alarma(r, e); break;
    case EV_ACK_ALARMA: agregar_ack(r, e); break;
    case EV_PRESION:    agregar_presion(r, e); break;
    case EV_BATERIA:    agregar_bateria(r, e); break;
    case EV_SYNC_RTC:   correr_tiempos(r, e->p.sync_rtc.delta_ms); break;
    default: break;
    }
}

void resumen_agregar_segundo(resumen_t *r, uint64_t t0, const det_resumen_t *d)
{
    empezar_si_hace_falta(r, t0);
    agregar_det(r, t0, d);
}

/* ¿Es este bloque de una sesión nueva, un repetido (se ignora) o uno normal? */
enum { B_NORMAL, B_REPETIDO, B_NUEVA_SESION };

static int clasificar(const resumen_t *r, const cabecera_bloque_t *h, bool det)
{
    if (!r->hay_datos) return B_NORMAL;
    if (h->sesion != r->cab.sesion) return B_NUEVA_SESION;
    bool visto = det ? r->hay_det : r->hay_evt;
    uint32_t ult = det ? r->ultimo_seq_det : r->ultimo_seq_evt;
    if (!visto || h->seq > ult) return B_NORMAL;
    /* seq que no avanza: repetido, o la portátil se reinició (seq y reloj vuelven a 0).
     * Solo el DETECTOR (uno por segundo) permite distinguirlo por el tiempo. */
    if (det && h->t0_ms + MS_MIN < r->cab.t_ultimo_ms) return B_NUEVA_SESION;
    return B_REPETIDO;
}

void resumen_agregar_bloque(resumen_t *r, const uint8_t *bloque, size_t largo)
{
    cabecera_bloque_t h;
    if (largo < sizeof(h)) return;
    memcpy(&h, bloque, sizeof(h));
    const bool det = h.flujo == FLUJO_DETECTOR && h.bytes_item == sizeof(det_item_t);
    const bool evt = h.flujo == FLUJO_EVENTOS && h.bytes_item == sizeof(evento_t);
    if (!det && !evt) return;
    if (TAM_CABECERA + (size_t)h.n_items * h.bytes_item > largo) return;

    int k = clasificar(r, &h, det);
    if (k == B_REPETIDO) return;
    if (k == B_NUEVA_SESION) r->hay_datos = false;
    if (!r->hay_datos) r->cab.sesion = h.sesion;

    if (det) {
        if (h.n_items == 0) return;
        det_item_t d;
        memcpy(&d, bloque + TAM_CABECERA, sizeof(d));
        if (d.tipo != DET_RESUMEN) return;
        if (r->hay_datos && r->hay_det && h.seq > r->ultimo_seq_det) {
            /* Defensa: si se perdió el EV_SYNC_RTC, el salto de reloj se ve en el t0 */
            int64_t esperado = (int64_t)r->cab.t_ultimo_ms + (int64_t)(h.seq - r->ultimo_seq_det) * 1000;
            int64_t salto = (int64_t)h.t0_ms - esperado;
            if (salto > 2000 || salto < -2000) correr_tiempos(r, salto);
        }
        resumen_agregar_segundo(r, h.t0_ms, &d.resumen);
        r->hay_det = true;
        r->ultimo_seq_det = h.seq;
    } else {
        for (uint16_t i = 0; i < h.n_items; i++) {
            evento_t e;
            memcpy(&e, bloque + TAM_CABECERA + (size_t)i * sizeof(evento_t), sizeof(e));
            resumen_agregar_evento(r, &e);
        }
        r->hay_evt = true;
        r->ultimo_seq_evt = h.seq;
    }
}

void resumen_enlace(resumen_t *r, uint32_t bloques, uint32_t perdidos, uint32_t crc_malos)
{
    r->cab.bloques = bloques;
    r->cab.perdidos = perdidos;
    r->cab.crc_malos = crc_malos;
}

static uint32_t minutos_enviados(const resumen_t *r)
{
    return r->minuto_total < RESUMEN_MAX_MIN ? r->minuto_total : RESUMEN_MAX_MIN;
}

size_t resumen_tamano(const resumen_t *r)
{
    return sizeof(resumen_cabecera_t) + minutos_enviados(r) * sizeof(resumen_minuto_t)
         + r->n_al * sizeof(registro_alarma_t) + r->n_pa * sizeof(registro_presion_t)
         + sizeof(resumen_bateria_t);
}

size_t resumen_serializar(const resumen_t *r, uint8_t *buf, size_t max)
{
    size_t n = resumen_tamano(r);
    if (n > max) return 0;
    resumen_cabecera_t c = r->cab;
    uint32_t nm = minutos_enviados(r);
    c.primer_minuto = (uint16_t)(r->minuto_total - nm);
    c.n_minutos = (uint16_t)nm;
    c.n_alarmas = r->n_al;
    c.n_presiones = r->n_pa;
    uint8_t *p = buf;
    memcpy(p, &c, sizeof(c)); p += sizeof(c);
    for (uint32_t i = 0; i < nm; i++) {
        memcpy(p, &r->min[(c.primer_minuto + i) % RESUMEN_MAX_MIN], sizeof(resumen_minuto_t));
        p += sizeof(resumen_minuto_t);
    }
    memcpy(p, r->al, r->n_al * sizeof(registro_alarma_t));
    p += r->n_al * sizeof(registro_alarma_t);
    memcpy(p, r->pa, r->n_pa * sizeof(registro_presion_t));
    p += r->n_pa * sizeof(registro_presion_t);
    memcpy(p, &r->bat, sizeof(resumen_bateria_t));
    return n;
}
