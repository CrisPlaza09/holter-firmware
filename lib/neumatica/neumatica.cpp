/* neumatica.cpp — ver neumatica.h. */
#include "neumatica.h"
#include <string.h>

neumatica_config_t neumatica_config_defecto(void)
{
    neumatica_config_t c;
    c.p_sobre = 250.0f;
    c.t_dato_max_ms = 500;
#ifdef SIN_ABORTO_SIN_LECTURAS
    c.t_dato_aborto_ms = 0;
#else
    c.t_dato_aborto_ms = 3000;
#endif
    c.p_fin_purga = 5.0f;
    c.t_max_purga_ms = 30000;
#ifdef SIN_BLOQUEO
    c.usar_bloqueo = false;
#else
    c.usar_bloqueo = true;
#endif
    c.u_lazo_abierto = -1.0f;
#ifdef INFLADO_PI
    c.usar_pi = true;
#else
    c.usar_pi = false;
#endif
    c.mantener = false;
    c.pi = inflado_pi_config_defecto();
    return c;
}

void neumatica_iniciar(neumatica_t *n, const neumatica_config_t *c)
{
    memset(n, 0, sizeof(*n));
    n->c = *c;
    inflado_pi_iniciar(&n->pi, &c->pi);
    n->fase = NEU_REPOSO;
}

static bool inflando(const fsm_presion_t *f) { return f->estado == FP_INFLANDO && !f->objetivo; }

void neumatica_muestra(neumatica_t *n, const fsm_presion_t *f, float p, uint32_t t)
{
    n->p = p;
    n->t_dato_ms = t;
    n->hay_dato = true;
    if (!inflando(f)) {
        if (n->pi.activo) inflado_pi_detener(&n->pi);
        n->u = 0.0f;
        return;
    }
    if (!n->pi.activo) { inflado_pi_arrancar(&n->pi, p, t); n->t_inflado_ms = t; }
    const float u_pi = inflado_pi_paso(&n->pi, p, t);   /* también a fondo: deja la rampa en el log */
    if (n->c.u_lazo_abierto >= 0.0f) n->u = n->c.u_lazo_abierto;
    else n->u = n->c.usar_pi ? u_pi : 1.0f;
}

void neumatica_tick(neumatica_t *n, const fsm_presion_t *f, uint32_t t, neu_salida_t *s)
{
    memset(s, 0, sizeof(*s));
    const bool midiendo = fsm_presion_midiendo(f);
    const bool sin_dato = !n->hay_dato || t - n->t_dato_ms > n->c.t_dato_max_ms;
    const neu_fase_t antes = n->fase;

    if (midiendo) {
        n->fase = inflando(f) ? NEU_INFLANDO : NEU_DESINFLANDO;
    } else if (n->midiendo_ant) {                        /* terminó o se abortó: purga */
        n->fase = NEU_PURGANDO;
        n->t_purga_ms = t;
    } else if (n->fase == NEU_PURGANDO) {
        const bool vacio = !sin_dato && n->p < n->c.p_fin_purga;
        if (vacio || t - n->t_purga_ms > n->c.t_max_purga_ms) {
            n->fase = NEU_REPOSO;
            /* V12: se acabó el plazo y la presión (conocida) sigue alta: la válvula no vacía */
            if (!vacio && !sin_dato) { s->purga_incompleta = true; s->p_purga = n->p; }
        }
    } else {
        n->fase = NEU_REPOSO;
    }
    n->midiendo_ant = midiendo;
    s->fase = n->fase;
    s->cambio_fase = n->fase != antes;

    /* Bomba: solo inflando antes del objetivo, con presión conocida y bajo los límites */
    float u = 0.0f;
    if (n->fase == NEU_INFLANDO && n->pi.activo && !sin_dato && n->p < f->c.p_objetivo && n->p < n->c.p_sobre)
        u = n->u;
    if (n->fase != NEU_INFLANDO && n->pi.activo) inflado_pi_detener(&n->pi);
    if (n->c.u_lazo_abierto >= 0.0f) s->duty = (uint8_t)(u * 255.0f + 0.5f);     /* sin compensar */
    else if (n->c.usar_pi) s->duty = inflado_pi_duty(&n->c.pi, u);
    else s->duty = u > 0.0f ? 255 : 0;                                            /* a fondo / apagada */

    /* Válvulas NA (energizada = cerrada). Purga rápida cerrada mientras se mide; bloqueo cerrado
     * solo al inflar, para que el pitutito no fugue hasta que empiece el desinflado. */
    s->purga = midiendo;
    s->bloqueo = n->c.usar_bloqueo && (n->fase == NEU_INFLANDO || (n->c.mantener && midiendo));

    /* V7: hueco de lecturas durante la medición: pausa (bomba en 0, arriba) y aborto si se alarga */
    const bool hueco = midiendo && sin_dato;
    if (hueco && !n->en_pausa) { n->en_pausa = true; n->t_pausa_ms = n->t_dato_ms; s->pausa_empieza = true; }
    if (!hueco && n->en_pausa) {
        n->en_pausa = false;
        s->pausa_termina = true;
        s->pausa_ms = (midiendo ? n->t_dato_ms : t) - n->t_pausa_ms;
    }
    if (hueco && n->c.t_dato_aborto_ms && t - n->t_dato_ms > n->c.t_dato_aborto_ms) {
        s->pedir_aborto = true; s->falla = NEU_FALLA_SIN_DATO;
    }
}

const char *neumatica_fase_nombre(neu_fase_t f)
{
    switch (f) {
    case NEU_REPOSO:      return "reposo";
    case NEU_INFLANDO:    return "inflando";
    case NEU_DESINFLANDO: return "desinflando";
    case NEU_PURGANDO:    return "purgando";
    }
    return "?";
}
