#include "fsm_presion.h"
#include <string.h>

fsm_presion_config_t fsm_presion_config_defecto(void)
{
    fsm_presion_config_t c;
    c.p_inicio       = 20.0f;
    c.p_objetivo     = 160.0f;
    c.p_fin          = 30.0f;
    c.p_rearme       = 10.0f;
    c.p_sobre        = 250.0f;
    c.caida_pico     = 3.0f;
    c.caida_abandono = 20.0f;
    c.t_max_ms       = 180000u;
    c.n_confirmar    = 3;
    c.inicio_por_comando = false;
    c.t_max_inflado_ms   = 0;
    return c;
}

/* Automático (V6). p_objetivo 180: pedido del grupo (09-11-2026), 20 mmHg sobre el de la pera
 * porque la bomba no cansa al usuario y da margen para PAS altas. t_max_inflado 90 s: con la rampa
 * de 3 mmHg/s del PI se llega en ~65 s (ESTIMADO: la bomba no está identificada, K ≈ 4,3 mmHg/s);
 * el margen cubre el llenado inicial y detecta fugas y bomba débil. t_max_ms 180 s alcanza para
 * 65 s de inflado y ~50 s de desinflado por el pitutito (τ = 28 s, de 180 a 30 mmHg). */
fsm_presion_config_t fsm_presion_config_auto(void)
{
    fsm_presion_config_t c = fsm_presion_config_defecto();
    c.p_objetivo = 160.0f;            /* V8.2 (15-11-2026): FIJO en 160 (decisión del grupo; sin selector).
                                         PAS medible hasta ~140 (ESTIMACIÓN, CONTINUAR_V7_2.md §2); sobre
                                         eso sale inflado insuficiente → alarma de presión alta */
    c.inicio_por_comando = true;
    /* V7.1 (13-11-2026): sin límite de tiempo de inflado, a pedido (la bomba a fondo ya corta en
     * el objetivo; protegen la sobrepresión, la caída de 20 mmHg, la falta de lecturas y el
     * tiempo total). Tiempo total 300 s: inflado lento (brazalete suelto, ~100 s) + desinflado. */
    /* V12 (04-12-2026): vuelve el límite de inflado, ahora como detector de FALLA DE BOMBA (alarma
     * técnica, ALM-3). Medido con la bomba a fondo hasta 180 mmHg: 41–70 s; 120 s ≈ 2 × el peor caso
     * (ESTIMACIÓN). El resto de la FSM es el de V11.9: la confirmación del objetivo con 3 lecturas que
     * se probó en V12 provocaba abortos por "caída" al cortar la bomba en 160 (04-12, en la PCB). */
    c.t_max_inflado_ms = 120000u;
    c.t_max_ms = 300000u;
    return c;
}

void fsm_presion_iniciar(fsm_presion_t *f, const fsm_presion_config_t *c)
{
    f->c = *c;
    f->estado = FP_REPOSO;
    f->motivo = FP_MOTIVO_NINGUNO;
    f->objetivo = false;
    f->p_max = 0.0f;
    f->t_inicio_ms = 0;
    f->n_sobre = 0;
    f->estado_al_abortar = FP_REPOSO;
    f->p_al_abortar = f->p_ultima = 0.0f;
    f->t_al_abortar_ms = f->t_ultima_ms = 0;
}

bool fsm_presion_midiendo(const fsm_presion_t *f)
{
    return f->estado == FP_INFLANDO || f->estado == FP_DESINFLANDO;
}

static fp_evento_t abortar(fsm_presion_t *f, fp_motivo_t m)
{
    f->estado_al_abortar = f->estado;
    f->p_al_abortar = f->p_ultima;
    f->t_al_abortar_ms = f->t_ultima_ms;
    f->estado = FP_ABORTADA;
    f->motivo = m;
    return FP_EV_ABORTO;
}

static fp_evento_t empezar(fsm_presion_t *f, float p, uint32_t t_ms)
{
    f->estado = FP_INFLANDO;
    f->motivo = FP_MOTIVO_NINGUNO;
    f->objetivo = false;
    f->p_max = p;
    f->t_inicio_ms = t_ms;
    f->n_sobre = 0;
    return FP_EV_INICIO;
}

fp_evento_t fsm_presion_comenzar(fsm_presion_t *f, float p, uint32_t t_ms)
{
    if (f->estado != FP_REPOSO || p >= f->c.p_inicio) return FP_EV_NINGUNO;
    return empezar(f, p, t_ms);
}

fp_evento_t fsm_presion_abortar(fsm_presion_t *f, fp_motivo_t motivo)
{
    if (!fsm_presion_midiendo(f)) return FP_EV_NINGUNO;
    return abortar(f, motivo);
}

fp_evento_t fsm_presion_paso(fsm_presion_t *f, float p, bool saturado, uint32_t t_ms)
{
    const fsm_presion_config_t *c = &f->c;
    f->p_ultima = p;
    f->t_ultima_ms = t_ms;

    /* Sobrepresión: en cualquier estado. Desde LISTA/ABORTADA no se repite el evento. */
    if (saturado || p > c->p_sobre) {
        if (f->estado == FP_ABORTADA && f->motivo == FP_MOTIVO_SOBREPRESION) return FP_EV_NINGUNO;
        return abortar(f, FP_MOTIVO_SOBREPRESION);
    }

    switch (f->estado) {
    case FP_REPOSO:
        if (c->inicio_por_comando) return FP_EV_NINGUNO;     /* V6: solo fsm_presion_comenzar */
        if (p > c->p_inicio) {
            if (++f->n_sobre >= c->n_confirmar) return empezar(f, p, t_ms);
        } else {
            f->n_sobre = 0;
        }
        return FP_EV_NINGUNO;

    case FP_INFLANDO:
        if (t_ms - f->t_inicio_ms > c->t_max_ms) return abortar(f, FP_MOTIVO_TIEMPO);
        if (p > f->p_max) f->p_max = p;
        if (!f->objetivo) {
            if (p >= c->p_objetivo) { f->objetivo = true; return FP_EV_OBJETIVO; }
            if (c->t_max_inflado_ms && t_ms - f->t_inicio_ms > c->t_max_inflado_ms) return abortar(f, FP_MOTIVO_TIEMPO_INFLADO);
            if (p < f->p_max - c->caida_abandono) return abortar(f, FP_MOTIVO_INFLADO_INSUFICIENTE);
            return FP_EV_NINGUNO;
        }
        if (p < f->p_max - c->caida_pico) { f->estado = FP_DESINFLANDO; return FP_EV_DESINFLADO; }
        return FP_EV_NINGUNO;

    case FP_DESINFLANDO:
        if (t_ms - f->t_inicio_ms > c->t_max_ms) return abortar(f, FP_MOTIVO_TIEMPO);
        if (p < c->p_fin) { f->estado = FP_LISTA; return FP_EV_FIN; }
        return FP_EV_NINGUNO;

    case FP_LISTA:
    case FP_ABORTADA:
        if (p < c->p_rearme) { f->estado = FP_REPOSO; f->n_sobre = 0; return FP_EV_REARME; }
        return FP_EV_NINGUNO;
    }
    return FP_EV_NINGUNO;
}

uint8_t fsm_presion_fase(const fsm_presion_t *f)
{
    switch (f->estado) {
    case FP_INFLANDO:    return FASE_PRES_INFLANDO;
    case FP_DESINFLANDO: return FASE_PRES_DESINFLANDO;
    default:             return FASE_PRES_NINGUNA;
    }
}

void fsm_presion_resultado_osc(const osc_resultado_t *r, float fc_lpm, resultado_presion_t *out)
{
    memset(out, 0, sizeof(*out));
    osc_a_resultado_presion(r, fc_lpm, out);
    if (r->codigo == OSC_ERR_SIN_CRUCE_PAS) out->codigo = PRES_ERR_INFLADO_INSUFICIENTE;
}

void fsm_presion_resultado_aborto(fp_motivo_t m, float fc_lpm, resultado_presion_t *out)
{
    memset(out, 0, sizeof(*out));
    out->motivo = (uint8_t)m;
    const float fc = fc_lpm > 0.0f ? fc_lpm * 10.0f + 0.5f : 0.0f;
    out->fc_x10 = (uint16_t)(fc > 65535.0f ? 65535.0f : fc);
    switch (m) {
    case FP_MOTIVO_SOBREPRESION:         out->codigo = PRES_ERR_SOBREPRESION; break;
    case FP_MOTIVO_TIEMPO:
    case FP_MOTIVO_TIEMPO_INFLADO:       out->codigo = PRES_ERR_TIMEOUT_INFLADO; break;
    case FP_MOTIVO_INFLADO_INSUFICIENTE: out->codigo = PRES_ERR_INFLADO_INSUFICIENTE; break;
    default:                             out->codigo = PRES_ABORTADA; break;
    }
}

const char *fsm_presion_estado_nombre(fp_estado_t e)
{
    switch (e) {
    case FP_REPOSO:      return "reposo";
    case FP_INFLANDO:    return "inflando";
    case FP_DESINFLANDO: return "desinflando";
    case FP_LISTA:       return "lista";
    case FP_ABORTADA:    return "abortada";
    }
    return "?";
}

const char *fsm_presion_motivo_nombre(fp_motivo_t m)
{
    switch (m) {
    case FP_MOTIVO_NINGUNO:              return "ninguno";
    case FP_MOTIVO_SOBREPRESION:         return "sobrepresion";
    case FP_MOTIVO_TIEMPO:               return "tiempo";
    case FP_MOTIVO_INFLADO_INSUFICIENTE: return "inflado_insuficiente";
    case FP_MOTIVO_EXTERNO:              return "externo";
    case FP_MOTIVO_TIEMPO_INFLADO:       return "tiempo_inflado";
    case FP_MOTIVO_COMANDO:              return "comando";
    case FP_MOTIVO_SIN_LECTURAS:         return "sin_lecturas";
    case FP_MOTIVO_BUFFER_LLENO:         return "buffer_lleno";
    case FP_MOTIVO_BATERIA_BAJA:         return "bateria_baja";
    case FP_MOTIVO_APAGADO:              return "apagado_seguro";
    }
    return "?";
}

const char *fsm_presion_motivo_texto(fp_motivo_t m)
{
    switch (m) {
    case FP_MOTIVO_NINGUNO:              return "sin aborto";
    case FP_MOTIVO_SOBREPRESION:         return "sobrepresion (sobre el limite o sensor saturado)";
    case FP_MOTIVO_TIEMPO:               return "la medicion completa supero el tiempo maximo";
    case FP_MOTIVO_INFLADO_INSUFICIENTE: return "la presion cayo durante el inflado (fuga o bomba detenida)";
    case FP_MOTIVO_EXTERNO:              return "abortada por el programa";
    case FP_MOTIVO_TIEMPO_INFLADO:       return "no llego al objetivo a tiempo (fuga, bomba debil o bloqueo abierto)";
    case FP_MOTIVO_COMANDO:              return "abortada a pedido (boton o comando 'a')";
    case FP_MOTIVO_SIN_LECTURAS:         return "el sensor (HX711) dejo de entregar lecturas";
    case FP_MOTIVO_BUFFER_LLENO:         return "se lleno el buffer de la medicion";
    case FP_MOTIVO_BATERIA_BAJA:         return "bateria baja: no se mide la presion";
    case FP_MOTIVO_APAGADO:              return "apagado seguro por bateria critica";
    }
    return "?";
}
