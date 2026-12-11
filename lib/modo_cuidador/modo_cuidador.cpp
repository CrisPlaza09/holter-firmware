/* modo_cuidador.cpp — ver modo_cuidador.h. */
#include "modo_cuidador.h"
#include <string.h>

modo_config_t modo_config_defecto(uint8_t politica)
{
    modo_config_t c;
    c.politica = politica;
    c.t_carga_ms = 5000;
    c.t_inactivo_ms = 15000;
    c.t_visual_ms = 10ul * 60 * 1000;
    c.t_visual_max_ms = 30ul * 60 * 1000;
    c.t_rebote_ms = 50;
    return c;
}

void modo_iniciar(modo_cuidador_t *m, const modo_config_t *cfg, uint32_t ahora_ms)
{
    memset(m, 0, sizeof(*m));
    m->cfg = *cfg;
    m->modo = MODO_RECOLECCION;
    m->t_boton = ahora_ms;
}

void modo_carga(modo_cuidador_t *m, uint32_t ahora_ms)
{
    m->hay_carga = true;
    m->t_carga = ahora_ms;
    modo_actividad(m, ahora_ms);
}

void modo_actividad(modo_cuidador_t *m, uint32_t ahora_ms)
{
    m->hay_actividad = true;
    m->t_actividad = ahora_ms;
}

void modo_pulsar(modo_cuidador_t *m) { m->pulso = true; }

/* Antirrebote: el nivel vale cuando lleva t_rebote_ms sin cambiar. Devuelve true una vez por cada
 * vez que el botón pasa de suelto a apretado. El primer nivel leído se toma tal cual: un botón que
 * ya estaba apretado al arrancar no cuenta hasta soltarlo y volver a apretarlo. */
static bool flanco_boton(modo_cuidador_t *m, bool crudo, uint32_t ahora)
{
    if (!m->boton_visto) { m->boton_visto = true; m->boton_crudo = m->boton_estable = crudo; m->t_boton = ahora; return false; }
    if (crudo != m->boton_crudo) { m->boton_crudo = crudo; m->t_boton = ahora; return false; }
    if (crudo == m->boton_estable || ahora - m->t_boton < m->cfg.t_rebote_ms) return false;
    m->boton_estable = crudo;
    return crudo;
}

/* Lo que le queda a un plazo de `plazo` ms que empezó en `desde` (0 si ya venció) */
static uint32_t queda(uint32_t ahora, uint32_t desde, uint32_t plazo)
{
    const uint32_t pasado = ahora - desde;
    return pasado >= plazo ? 0 : plazo - pasado;
}

static void entrar(modo_cuidador_t *m, uint32_t ahora)
{
    m->modo = MODO_VISUALIZACION;
    m->t_entrada = m->t_presencia = ahora;
    m->n_entradas++;
}

void modo_paso(modo_cuidador_t *m, const modo_entradas_t *e, uint32_t ahora, modo_salida_t *out)
{
    const bool flanco = flanco_boton(m, e->boton, ahora);
    const bool pulso = flanco || m->pulso;
    m->pulso = false;

    /* los avisos vencidos se olvidan (si no, tras 49 días de millis volverían a parecer recientes) */
    if (m->hay_carga && ahora - m->t_carga >= m->cfg.t_carga_ms) m->hay_carga = false;
    if (m->hay_actividad && ahora - m->t_actividad >= m->cfg.t_inactivo_ms) m->hay_actividad = false;

    memset(out, 0, sizeof(*out));

    if (m->cfg.politica == MODO_BOTON) {
        const bool presencia = e->estaciones > 0 || e->navegadores > 0 || m->hay_actividad;
        if (m->modo == MODO_RECOLECCION) {
            if (pulso) entrar(m, ahora);
        } else {
            if (presencia) m->t_presencia = ahora;
            const bool vencido = queda(ahora, m->t_presencia, m->cfg.t_visual_ms) == 0 ||
                                 (m->cfg.t_visual_max_ms && queda(ahora, m->t_entrada, m->cfg.t_visual_max_ms) == 0);
            if (pulso || vencido) {
                m->modo = MODO_RECOLECCION;
                m->hay_carga = m->hay_actividad = false;
            }
        }
        if (m->modo == MODO_VISUALIZACION) {
            const uint32_t r_pres = queda(ahora, m->t_presencia, m->cfg.t_visual_ms);
            const uint32_t r_max = m->cfg.t_visual_max_ms ? queda(ahora, m->t_entrada, m->cfg.t_visual_max_ms)
                                                          : MODO_SIN_LIMITE;
            /* con presencia el plazo corto se renueva solo: lo que manda es el tope */
            out->restante_ms = presencia ? r_max : (r_pres < r_max ? r_pres : r_max);
        }
        const bool vis = m->modo == MODO_VISUALIZACION;
        out->wifi = vis;
        out->historico = vis ? MODO_HIST_PAUSADO : MODO_HIST_LIBRE;
    } else {
        /* V11.8: con alguien presente, histórico en pausa; tope por si la presencia no se corta nunca */
        const bool presencia = e->estaciones > 0 || e->navegadores > 0 || m->hay_actividad || m->hay_carga;
        if (presencia && m->modo == MODO_RECOLECCION) entrar(m, ahora);
        if (!presencia) m->modo = MODO_RECOLECCION;
        out->wifi = true;
        if (!presencia) out->historico = MODO_HIST_LIBRE;
        else {
            const uint32_t r_max = m->cfg.t_visual_max_ms ? queda(ahora, m->t_entrada, m->cfg.t_visual_max_ms)
                                                          : MODO_SIN_LIMITE;
            out->historico = r_max ? MODO_HIST_PAUSADO : MODO_HIST_FRENADO;
            out->pausa_ms = r_max;
            uint32_t r = MODO_SIN_LIMITE;              /* lo que falta para RECOLECCIÓN si nadie hace nada */
            if (!(e->estaciones > 0 || e->navegadores > 0)) {
                r = m->hay_actividad ? queda(ahora, m->t_actividad, m->cfg.t_inactivo_ms) : 0;
                if (m->hay_carga) { const uint32_t c = queda(ahora, m->t_carga, m->cfg.t_carga_ms); if (c > r) r = c; }
            }
            out->restante_ms = r;
        }
    }
    m->estaciones_ant = e->estaciones;

    out->modo = m->modo;
    out->led = m->modo == MODO_VISUALIZACION;
    out->cambio = !m->hay_salida || out->modo != m->ult_modo || out->historico != m->ult_hist || out->wifi != m->ult_wifi;
    if (out->historico == MODO_HIST_PAUSADO && (!m->hay_salida || m->ult_hist != MODO_HIST_PAUSADO)) m->n_pausas++;
    m->hay_salida = true;
    m->ult_modo = out->modo;
    m->ult_hist = out->historico;
    m->ult_wifi = out->wifi;
}

const char *modo_nombre(uint8_t modo) { return modo == MODO_VISUALIZACION ? "VISUALIZACIÓN" : "RECOLECCIÓN"; }

const char *modo_hist_nombre(uint8_t h)
{
    return h == MODO_HIST_PAUSADO ? "en pausa" : h == MODO_HIST_FRENADO ? "frenado" : "libre";
}
