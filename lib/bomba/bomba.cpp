#include "bomba.h"
#include <string.h>

bomba_config_t bomba_config_defecto(void)
{
    bomba_config_t c;
    c.p_corte = 165.0f;
    c.p_sobre = 250.0f;
    c.t_max_ms = 60000;
    c.t_dato_max_ms = 500;
    c.n_rebote = 5;
    return c;
}

void bomba_iniciar(bomba_t *b, const bomba_config_t *c)
{
    memset(b, 0, sizeof(*b));
    b->c = *c;
}

void bomba_presion(bomba_t *b, float p_mmhg, uint32_t t_ms)
{
    b->p = p_mmhg;
    b->t_dato_ms = t_ms;
    b->hay_dato = true;
}

static bool apagar(bomba_t *b, bomba_corte_t motivo, bool bloquear, bomba_corte_t *corte)
{
    if (b->encendida) {
        b->ultimo_corte = motivo;
        if (corte) *corte = motivo;
    }
    b->encendida = false;
    if (bloquear) b->bloqueada = true;
    return false;
}

bool bomba_tick(bomba_t *b, bool boton_crudo, bool permitida, uint32_t t_ms, bomba_corte_t *corte)
{
    if (corte) *corte = BOMBA_CORTE_NINGUNO;

    /* Antirrebote */
    if (boton_crudo == b->boton) b->n_igual = 0;
    else if (++b->n_igual >= b->c.n_rebote) { b->boton = boton_crudo; b->n_igual = 0; }

    if (!b->boton) {                 /* suelto: apagada y desbloqueada */
        b->encendida = false;
        b->bloqueada = false;
        return false;
    }
    if (b->bloqueada) return false;

    if (!permitida) return apagar(b, BOMBA_CORTE_NO_PERMITIDA, false, corte);
    if (!b->hay_dato || t_ms - b->t_dato_ms > b->c.t_dato_max_ms) return apagar(b, BOMBA_CORTE_SIN_DATO, false, corte);
    if (b->p >= b->c.p_sobre) return apagar(b, BOMBA_CORTE_SOBREPRESION, true, corte);
    if (b->p >= b->c.p_corte) return apagar(b, BOMBA_CORTE_OBJETIVO, true, corte);

    if (!b->encendida) { b->encendida = true; b->t_on_ms = t_ms; }
    if (t_ms - b->t_on_ms > b->c.t_max_ms) return apagar(b, BOMBA_CORTE_TIEMPO, true, corte);
    return true;
}

const char *bomba_corte_nombre(bomba_corte_t c)
{
    switch (c) {
    case BOMBA_CORTE_OBJETIVO:      return "objetivo alcanzado";
    case BOMBA_CORTE_SOBREPRESION:  return "sobrepresion";
    case BOMBA_CORTE_TIEMPO:        return "tiempo maximo";
    case BOMBA_CORTE_SIN_DATO:      return "sin lecturas del sensor";
    case BOMBA_CORTE_NO_PERMITIDA:  return "no permitida (sin tara, analizando o desinflando)";
    default:                        return "boton suelto";
    }
}
