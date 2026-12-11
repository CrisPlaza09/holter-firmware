/* agenda_pa.cpp — ver agenda_pa.h. */
#include "agenda_pa.h"
#include <string.h>

agenda_pa_config_t agenda_pa_config_defecto(void)
{
    agenda_pa_config_t c;
#ifdef PA_INTERVALO_MIN
    c.intervalo_ms = (uint32_t)(PA_INTERVALO_MIN) * 60000u;   /* -D PA_INTERVALO_MIN=10 para pruebas */
#else
    c.intervalo_ms = 3600000u;
#endif
#ifdef PA_REINTENTO_MIN
    c.reintento_ms = (uint32_t)(PA_REINTENTO_MIN) * 60000u;
#else
    c.reintento_ms = 300000u;
#endif
    c.max_reintentos = 1;
    return c;
}

void agenda_pa_iniciar(agenda_pa_t *a, const agenda_pa_config_t *c)
{
    memset(a, 0, sizeof(*a));
    a->c = *c;
}

agenda_accion_t agenda_pa_paso(agenda_pa_t *a, uint32_t t_ms, bool midiendo, bool bateria_baja)
{
    if (!a->armada || midiendo) return AGENDA_NADA;
    const bool toca_hora = t_ms - a->t_ref_ms >= a->c.intervalo_ms;
    const bool toca_reintento = a->reintento && (int32_t)(t_ms - a->t_reintento_ms) >= 0;
    if (!toca_hora && !toca_reintento) return AGENDA_NADA;
    if (bateria_baja) {
        agenda_pa_saltar(a, t_ms);
        return AGENDA_SALTAR_BATERIA;
    }
    return AGENDA_MEDIR;
}

void agenda_pa_inicio(agenda_pa_t *a, uint32_t t_ms, agenda_origen_t origen)
{
    if (origen == AGENDA_MANUAL) {
        a->armada = true;
        a->t_ref_ms = t_ms;                  /* la manual reinicia la cuenta */
        a->reintento = false;
        a->reintentos = 0;
        a->n_manual++;
    } else if (a->reintento) {               /* reintento: la hora sigue contada desde el primero */
        a->reintento = false;
        a->n_reintentos++;
    } else {
        a->t_ref_ms = t_ms;
        a->reintentos = 0;
        a->n_auto++;
    }
    a->ultima_auto = origen == AGENDA_AUTO;
}

void agenda_pa_fin(agenda_pa_t *a, uint32_t t_ms, bool con_resultado)
{
    if (!a->ultima_auto) return;             /* una manual fallida no se reintenta */
    if (con_resultado || a->reintentos >= a->c.max_reintentos) return;
    a->reintentos++;
    a->reintento = true;
    a->t_reintento_ms = t_ms + a->c.reintento_ms;
}

void agenda_pa_saltar(agenda_pa_t *a, uint32_t t_ms)
{
    a->t_ref_ms = t_ms;
    a->reintento = false;
    a->reintentos = 0;
    a->n_saltadas++;
}

uint32_t agenda_pa_restante_ms(const agenda_pa_t *a, uint32_t t_ms)
{
    if (!a->armada) return AGENDA_SIN_PROXIMA;
    uint32_t r = a->c.intervalo_ms - (t_ms - a->t_ref_ms);
    if (t_ms - a->t_ref_ms >= a->c.intervalo_ms) r = 0;
    if (a->reintento) {
        const int32_t d = (int32_t)(a->t_reintento_ms - t_ms);
        const uint32_t rr = d > 0 ? (uint32_t)d : 0;
        if (rr < r) r = rr;
    }
    return r;
}
