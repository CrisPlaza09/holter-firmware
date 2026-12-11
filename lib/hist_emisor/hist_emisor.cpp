/* hist_emisor.cpp — ver hist_emisor.h. */
#include "hist_emisor.h"
#include <string.h>

static uint8_t bytes_item(uint8_t flujo)
{
    switch (flujo) {
    case FLUJO_ECG:      return 2;
    case FLUJO_PRESION:  return 4;
    case FLUJO_EVENTOS:  return (uint8_t)sizeof(evento_t);
    case FLUJO_DETECTOR: return (uint8_t)sizeof(det_item_t);
    default:             return 0;
    }
}

void hist_armar_marca(bloque_t *out, uint8_t flujo, uint16_t sesion, uint32_t a, uint32_t b)
{
    bloque_iniciar(out, flujo, 0, a, (uint64_t)b, bytes_item(flujo), FE_NINGUNO, sesion);
    bloque_marcar_calidad(out, CAL_HUECO);
    bloque_cerrar(out);
}

bool hist_es_marca(const bloque_t *b, uint32_t *a, uint32_t *hasta_incl)
{
    const cabecera_bloque_t *c = bloque_cabecera_c(b);
    if (c->n_items != 0 || !(c->calidad & CAL_HUECO)) return false;
    if (c->t0_ms < c->seq || c->t0_ms > 0xFFFFFFFFull) return false;
    *a = c->seq;
    *hasta_incl = (uint32_t)c->t0_ms;
    return true;
}

void hist_iniciar(hist_emisor_t *e, uint16_t sesion, hist_leer_fn leer, hist_disponible_fn disponible, void *ctx)
{
    memset(e, 0, sizeof(*e));
    e->sesion = sesion;
    e->leer = leer;
    e->disponible = disponible;
    e->ctx = ctx;
}

bool hist_pedir(hist_emisor_t *e, uint8_t flujo, uint16_t sesion, uint32_t desde, uint32_t hasta, uint32_t ahora_ms)
{
    if (flujo >= FLUJO_N || sesion != e->sesion || hasta <= desde) { e->est.rechazados++; return false; }
    hist_flujo_t *f = &e->f[flujo];
    f->activo = true;
    f->desde = f->sig = f->confirmado = desde;
    f->hasta = hasta;
    f->t_progreso = f->t_ack = ahora_ms;
    e->est.pedidos++;
    return true;
}

bool hist_pedir_ctrl(hist_emisor_t *e, const ctrl_msg_t *m, uint32_t ahora_ms)
{
    if (m->op != OP_PEDIR_DESDE) return false;
    const uint32_t hasta = (uint32_t)(m->t_ms & 0xFFFFFFFFull);
    const uint16_t sesion = (uint16_t)((m->t_ms >> 32) & 0xFFFF);
    return hist_pedir(e, m->flujo, sesion, m->desde_seq, hasta, ahora_ms);
}

void hist_ack(hist_emisor_t *e, uint8_t flujo, uint32_t hasta_seq, uint32_t ahora_ms)
{
    if (flujo >= FLUJO_N) return;
    hist_flujo_t *f = &e->f[flujo];
    if (!f->activo || hasta_seq == 0xFFFFFFFFu) return;
    e->est.acks++;
    f->t_ack = ahora_ms;
    const uint32_t nuevo = hasta_seq + 1;
    if (nuevo > f->confirmado) {
        f->confirmado = nuevo;
        f->t_progreso = ahora_ms;
        if (f->sig < f->confirmado) f->sig = f->confirmado;   /* el cuidador ya lo tenía */
    }
}

void hist_vivo(hist_emisor_t *e, uint8_t flujo, uint32_t seq)
{
    if (flujo >= FLUJO_N) return;
    hist_flujo_t *f = &e->f[flujo];
    if (!f->hay_vivo) { f->hay_vivo = true; f->primer_vivo = seq; }
}

void hist_desconectar(hist_emisor_t *e)
{
    for (int i = 0; i < FLUJO_N; i++) {
        e->f[i].activo = false;
        e->f[i].hay_vivo = false;
    }
}

bool hist_activo(const hist_emisor_t *e)
{
    for (int i = 0; i < FLUJO_N; i++) if (e->f[i].activo) return true;
    return false;
}

static uint32_t limite(const hist_emisor_t *e, uint8_t flujo, bool *fijo)
{
    const hist_flujo_t *f = &e->f[flujo];
    uint32_t lim = e->disponible(e->ctx, flujo);
    *fijo = false;
    if (f->hasta != PEDIDO_ABIERTO) {                   /* cerrado: puede caer dentro del vivo
                                                           (bloques del vivo que no llegaron) */
        if (f->hasta <= lim) { lim = f->hasta; *fijo = true; }
    } else if (f->hay_vivo && f->primer_vivo <= lim) {  /* abierto: hasta donde empezó el vivo */
        lim = f->primer_vivo;
        *fijo = true;
    }
    return lim;
}

/* Intenta enviar algo del flujo i. */
static int paso_flujo(hist_emisor_t *e, uint8_t i, uint32_t ahora, bloque_t *out)
{
    hist_flujo_t *f = &e->f[i];
    if (!f->activo) return HIST_NADA;
    if (ahora - f->t_ack >= HIST_ABANDONO_MS) { f->activo = false; e->est.abandonados++; return HIST_NADA; }

    bool fijo;
    const uint32_t lim = limite(e, i, &fijo);
    if (fijo && f->confirmado >= lim) { f->activo = false; e->est.terminados++; return HIST_NADA; }

    if (f->sig > f->confirmado && ahora - f->t_progreso >= HIST_REINTENTO_MS) {
        f->sig = f->confirmado;                 /* sin avance del ACK: se repite la ventana */
        f->t_progreso = ahora;
        e->est.retransmisiones++;
    }
    if (f->sig - f->confirmado >= HIST_VENTANA || f->sig >= lim) return HIST_NADA;

    const int r = e->leer(e->ctx, i, f->sig, out);
    if (r == HIST_LEIDO) { f->sig++; e->est.bloques++; return HIST_BLOQUE; }
    if (r != HIST_HUECO) return HIST_NADA;

    const uint32_t a = f->sig;
    uint32_t b = a;
    static bloque_t tmp;
    while (b + 1 < lim && b + 1 - a < HIST_ESCANEO_MAX && e->leer(e->ctx, i, b + 1, &tmp) == HIST_HUECO) b++;
    hist_armar_marca(out, i, e->sesion, a, b);
    f->sig = b + 1;
    e->est.marcas++;
    return HIST_MARCA;
}

int hist_paso(hist_emisor_t *e, uint32_t ahora_ms, bloque_t *out)
{
    for (int k = 0; k < FLUJO_N; k++) {          /* por turnos, para que ningún flujo acapare */
        const uint8_t i = (uint8_t)((e->turno + k) % FLUJO_N);
        const int r = paso_flujo(e, i, ahora_ms, out);
        if (r != HIST_NADA) { e->turno = (uint8_t)((i + 1) % FLUJO_N); return r; }
    }
    return HIST_NADA;
}
