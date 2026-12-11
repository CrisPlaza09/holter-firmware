#include "ecg_sintetico.h"
#include <math.h>

ecg_sint_config_t ecg_sint_config_defecto(void)
{
    ecg_sint_config_t c;
    c.fs_hz = 250.0f;  c.fc_lpm = 72.0f;  c.variabilidad = 0.03f;
    c.amp_r_mv = 500.0f;  c.amp_t_rel = -0.44f;  c.t_onda_t_s = 0.208f;
    c.offset_mv = 1650.0f;  c.ruido_mv = 10.0f;  c.deriva_mv = 50.0f;  c.red_mv = 0.0f;
    c.semilla = 12345u;
    return c;
}

static float aleatorio(ecg_sint_t *g)          /* uniforme en [-1, 1) */
{
    g->rng = g->rng * 1664525u + 1013904223u;  /* LCG determinista */
    return (float)((g->rng >> 8) & 0xFFFFFF) / 8388608.0f - 1.0f;
}

static double siguiente_rr(ecg_sint_t *g)
{
    double rr = 60.0 / g->cfg.fc_lpm;
    return rr * (1.0 + g->cfg.variabilidad * aleatorio(g));
}

void ecg_sint_iniciar(ecg_sint_t *g, const ecg_sint_config_t *cfg)
{
    g->cfg = *cfg;
    g->n = 0;
    g->rng = cfg->semilla ? cfg->semilla : 1u;
    g->r_prev = -10.0;                 /* sin latido previo */
    g->r_next = 0.5;
}

static float gauss(double dt, double centro, double ancho)
{
    double u = (dt - centro) / ancho;
    return (float)exp(-0.5 * u * u);
}

static float latido(const ecg_sint_config_t *c, double dt)   /* dt = t - t_R */
{
    if (dt < -0.35 || dt > 0.6) return 0.0f;
    float a = c->amp_r_mv;
    return a * ( 0.10f * gauss(dt, -0.200, 0.025)            /* P */
               - 0.12f * gauss(dt, -0.035, 0.010)            /* Q */
               + 1.00f * gauss(dt,  0.000, 0.012)            /* R */
               - 0.25f * gauss(dt,  0.035, 0.010)            /* S */
               + c->amp_t_rel * gauss(dt, c->t_onda_t_s, 0.045)          /* T principal */
               - 0.25f * c->amp_t_rel * gauss(dt, c->t_onda_t_s - 0.09, 0.03)); /* lóbulo opuesto */
}

float ecg_sint_muestra(ecg_sint_t *g, bool *es_r)
{
    const double ts = 1.0 / g->cfg.fs_hz;
    double t = g->n * ts;
    bool r = false;
    if (t + 0.5 * ts >= g->r_next) {   /* esta muestra es la más cercana al R */
        r = true;
        g->r_prev = g->r_next;
        g->r_next = g->r_prev + siguiente_rr(g);
    }
    float v = g->cfg.offset_mv
            + latido(&g->cfg, t - g->r_prev)
            + latido(&g->cfg, t - g->r_next)
            + g->cfg.deriva_mv * (float)sin(2.0 * 3.14159265358979323846 * 0.25 * t)
            + g->cfg.red_mv * (float)sin(2.0 * 3.14159265358979323846 * 50.0 * t)
            + g->cfg.ruido_mv * aleatorio(g);
    g->n++;
    if (es_r) *es_r = r;
    return v;
}
