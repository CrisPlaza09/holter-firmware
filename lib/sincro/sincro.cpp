/* sincro.cpp — ver sincro.h. */
#include "sincro.h"
#include <string.h>

void sincro_iniciar(sincro_t *s) { memset(s, 0, sizeof(*s)); }

void sincro_conectado(sincro_t *s, uint32_t ahora_ms)
{
    const sincro_estad_t est = s->est;
    const uint32_t paso = s->ack_paso_max;
    const bool pausa = s->pausa_pedida;
    memset(s, 0, sizeof(*s));
    s->est = est;
    s->ack_paso_max = paso;
    s->pausa_pedida = s->pausado = pausa;            /* V11.7: conexión nueva, nada que cancelar */
    s->conectado = true;
    s->t_revisar = ahora_ms;
}

void sincro_desconectado(sincro_t *s)
{
    s->conectado = false;
    s->hay_sesion = false;
    for (int i = 0; i < FLUJO_N; i++) s->f[i].estado = SINCRO_LIBRE;
}

void sincro_vivo(sincro_t *s, uint16_t sesion, uint8_t flujo, uint32_t seq, uint32_t ahora_ms)
{
    (void)ahora_ms;
    if (!s->conectado) return;
    if (!s->hay_sesion || s->sesion != sesion) {     /* primera vez, o la portátil cambió de sesión */
        for (int i = 0; i < FLUJO_N; i++) {
            s->f[i].estado = SINCRO_LIBRE; s->f[i].abierto_hecho = false; s->f[i].sin_respuesta = 0;
            s->f[i].hay_vivo = false;
        }
        s->sesion = sesion;
        s->hay_sesion = true;
    }
    if (flujo < FLUJO_N && !s->f[flujo].hay_vivo) { s->f[flujo].hay_vivo = true; s->f[flujo].primer_vivo = seq; }
}

void sincro_hist(sincro_t *s, uint8_t flujo, bool marca, uint32_t ahora_ms)
{
    if (flujo >= FLUJO_N) return;
    sincro_flujo_t *f = &s->f[flujo];
    f->t_actividad = ahora_ms;
    f->respondio = true;
    f->sin_respuesta = 0;
    if (marca) s->est.marcas++; else s->est.bloques_hist++;
}

void sincro_lleno(sincro_t *s, uint8_t flujo)
{
    if (flujo >= FLUJO_N) return;
    if (s->f[flujo].sin_respuesta < SINCRO_SIN_RESPUESTA_MAX) s->est.desistidos++;
    s->f[flujo].estado = SINCRO_LIBRE;
    s->f[flujo].sin_respuesta = SINCRO_SIN_RESPUESTA_MAX;
}

void sincro_pausar(sincro_t *s, bool pausar) { s->pausa_pedida = pausar; }
bool sincro_pausado(const sincro_t *s) { return s->pausa_pedida || s->pausado; }

bool sincro_activo(const sincro_t *s)
{
    /* V11.7: el reemplazo de 1 seq de la pausa no cuenta (no está recuperando nada) */
    for (int i = 0; i < FLUJO_N; i++) if (s->f[i].estado == SINCRO_PIDIENDO && !s->f[i].cancelando) return true;
    return false;
}

void sincro_armar_pedido(ctrl_msg_t *m, uint8_t flujo, uint16_t sesion, uint32_t desde, uint32_t hasta)
{
    memset(m, 0, sizeof(*m));
    m->op = OP_PEDIR_DESDE;
    m->flujo = flujo;
    m->desde_seq = desde;
    m->t_ms = ((uint64_t)sesion << 32) | hasta;
}

static void pedir(sincro_t *s, uint8_t i, uint32_t desde, uint32_t hasta, uint32_t ahora, sincro_salida_t *out)
{
    sincro_flujo_t *f = &s->f[i];
    f->estado = SINCRO_PIDIENDO;
    f->desde = desde;
    f->hasta = hasta;
    f->t_actividad = f->t_ack = ahora;
    f->hay_ack = false;
    f->respondio = false;
    f->cancelando = false;
    sincro_armar_pedido(&out->pedidos[out->n_pedidos++], i, s->sesion, desde, hasta);
    s->est.pedidos++;
}

/* Huecos bajo el mayor seq conocido (recibidos ∪ ausentes): del inicio del primero al final del
 * último. Se piden juntos; la portátil se salta lo que el cuidador ya tiene gracias al ACK. */
static bool huecos(const deposito_t *d, uint8_t i, uint32_t *a, uint32_t *b)
{
    static intervalos_t u;
    intervalos_unir(&d->recibidos[i], &d->ausentes[i], &u);
    if (u.n == 0) return false;
    if (u.n == 1 && u.v[0].a == 0) return false;
    *a = u.v[0].a == 0 ? u.v[0].b + 1 : 0;
    *b = u.v[u.n - 1].a - 1;
    return true;
}

/* V11.7: aplica un cambio de pausa (ver el punto 7 de sincro.h). */
static void aplicar_pausa(sincro_t *s, const deposito_t *d, uint32_t ahora, sincro_salida_t *out)
{
    s->pausado = s->pausa_pedida;
    if (s->pausado) {
        s->est.pausas++;
        for (uint8_t i = 0; i < FLUJO_N; i++) {
            sincro_flujo_t *f = &s->f[i];
            if (f->estado != SINCRO_PIDIENDO || f->cancelando) continue;
            if (f->hasta == PEDIDO_ABIERTO) f->abierto_hecho = false;      /* se repite al reanudar */
            uint32_t m;
            const uint32_t x = deposito_marca(d, i, f->desde, &m) ? m : f->desde;
            if (x == 0xFFFFFFFFu) { f->estado = SINCRO_LIBRE; continue; }  /* x + 1 no existe */
            const bool respondio = f->respondio;
            pedir(s, i, x, x + 1, ahora, out);
            f->cancelando = true;
            f->respondio = respondio;
            s->est.pedidos--;                        /* no es un pedido de datos */
            s->est.cancelados++;
        }
    } else {
        for (uint8_t i = 0; i < FLUJO_N; i++)        /* un reemplazo aún sin cerrar: lo pisa el pedido nuevo */
            if (s->f[i].estado == SINCRO_PIDIENDO && s->f[i].cancelando) s->f[i].estado = SINCRO_LIBRE;
        s->t_revisar = ahora - SINCRO_REVISAR_MS;    /* los huecos, ahora */
    }
}

void sincro_paso(sincro_t *s, deposito_t *d, uint32_t ahora, sincro_salida_t *out)
{
    out->n_pedidos = out->n_acks = 0;
    if (!s->conectado || !s->hay_sesion) { s->pausado = s->pausa_pedida; return; }   /* nada en curso */
    if (deposito_abrir_sesion(d, s->sesion) != DEP_OK) return;
    if (s->pausado != s->pausa_pedida) aplicar_pausa(s, d, ahora, out);

    const bool revisar = ahora - s->t_revisar >= SINCRO_REVISAR_MS;
    if (revisar) s->t_revisar = ahora;

    for (uint8_t i = 0; i < FLUJO_N; i++) {
        sincro_flujo_t *f = &s->f[i];

        if (f->estado == SINCRO_PIDIENDO) {
            uint32_t m;
            const bool hay = deposito_marca(d, i, f->desde, &m);
            if (hay && s->ack_paso_max) {                         /* V11.4: freno */
                const uint64_t tope = f->hay_ack ? (uint64_t)f->ult_ack + s->ack_paso_max
                                                 : (uint64_t)f->desde + s->ack_paso_max - 1;
                if (m > tope) m = (uint32_t)tope;
            }
            const bool subio = hay && (!f->hay_ack || m > f->ult_ack);
            if (subio) f->t_actividad = ahora;
            const bool cerrado_listo = f->hasta != PEDIDO_ABIERTO && m + 1 >= f->hasta;
            const bool abierto_listo = f->hasta == PEDIDO_ABIERTO && f->hay_vivo && m + 1 >= f->primer_vivo;
            if (hay && (cerrado_listo || abierto_listo)) {               /* pedido completo */
                out->acks[out->n_acks].flujo = i;
                out->acks[out->n_acks++].hasta_seq = m;
                s->est.acks++;
                f->estado = SINCRO_LIBRE;
                s->est.terminados++;
                continue;
            }
            if (hay && ahora - f->t_ack >= SINCRO_ACK_MS && (subio || ahora - f->t_ack >= SINCRO_ACK_REPETIR_MS)) {
                out->acks[out->n_acks].flujo = i;
                out->acks[out->n_acks++].hasta_seq = m;
                f->hay_ack = true;
                f->ult_ack = m;
                f->t_ack = ahora;
                s->est.acks++;
            }
            if (ahora - f->t_actividad >= SINCRO_INACTIVO_MS) {
                f->estado = SINCRO_LIBRE;
                if (f->cancelando) continue;                              /* V11.7: no cuenta como sin respuesta */
                if (f->respondio) s->est.terminados++;
                else if (++f->sin_respuesta >= SINCRO_SIN_RESPUESTA_MAX) s->est.desistidos++;
            }
            continue;
        }

        if (s->pausado) continue;                                         /* V11.7: en pausa no se pide */
        if (f->sin_respuesta >= SINCRO_SIN_RESPUESTA_MAX) continue;
        if (!f->abierto_hecho) {
            uint32_t m;
            const uint32_t desde = deposito_marca(d, i, 0, &m) ? m + 1 : 0;
            f->abierto_hecho = true;
            pedir(s, i, desde, PEDIDO_ABIERTO, ahora, out);
            continue;
        }
        uint32_t a, b;
        if (revisar && huecos(d, i, &a, &b)) pedir(s, i, a, b + 1, ahora, out);
    }
}
