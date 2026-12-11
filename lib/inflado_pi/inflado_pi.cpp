/* inflado_pi.cpp — ver inflado_pi.h. */
#include "inflado_pi.h"
#include <string.h>

/* Valores por defecto (compilación: -D PI_KP=… -D PI_KI=… -D PI_V_RAMPA=… -D BOMBA_U_MIN=…,
 * con lo que entregue tools/sintonizar_pi.py tras identificar la bomba). */
#ifndef PI_KP
#define PI_KP        0.233f     /* 2·1·0,5/4,3: ω = 0,5 rad/s, ζ = 1, a = 0, K = 4,3 (ESTIMADO) */
#endif
#ifndef PI_KI
#define PI_KI        0.058f     /* 0,5²/4,3                                                  */
#endif
#ifndef PI_V_RAMPA
#define PI_V_RAMPA   3.0f       /* mmHg/s: con K = 4,3 pide u ≈ 0,7; 0 → 180 en ~60 s         */
#endif
#ifndef BOMBA_U_MIN
#define BOMBA_U_MIN  0.25f      /* zona muerta del motor (ESTIMADO, se identifica)            */
#endif

void inflado_pi_ganancias(float K, float a, float omega, float zeta, float *kp, float *ki)
{
    *kp = (2.0f * zeta * omega - a) / K;
    *ki = omega * omega / K;
}

inflado_pi_config_t inflado_pi_config_defecto(void)
{
    inflado_pi_config_t c;
    c.kp = PI_KP;
    c.ki = PI_KI;
    c.v_rampa = PI_V_RAMPA;
    c.e_max = 10.0f;            /* Kp·e_max > 1: bomba a fondo mientras el brazalete se llena */
    c.p_tope = 185.0f;          /* objetivo 180 + 5: la presión cruza 180 todavía en rampa    */
    c.u_min = BOMBA_U_MIN;
    c.dt_max_s = 0.3f;          /* > 3 lecturas perdidas: no se integra ese paso              */
    return c;
}

void inflado_pi_iniciar(inflado_pi_t *pi, const inflado_pi_config_t *c)
{
    memset(pi, 0, sizeof(*pi));
    pi->c = *c;
}

void inflado_pi_arrancar(inflado_pi_t *pi, float p, uint32_t t_ms)
{
    pi->activo = true;
    pi->primera = true;
    pi->r = p;
    pi->e = 0.0f;
    pi->integ = 0.0f;
    pi->u = 0.0f;
    pi->t_ant_ms = t_ms;
}

void inflado_pi_detener(inflado_pi_t *pi)
{
    pi->activo = false;
    pi->u = 0.0f;
}

static float sat01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

float inflado_pi_paso(inflado_pi_t *pi, float p, uint32_t t_ms)
{
    if (!pi->activo) return 0.0f;
    const inflado_pi_config_t *c = &pi->c;
    float dt = (float)(t_ms - pi->t_ant_ms) / 1000.0f;
    pi->t_ant_ms = t_ms;
    if (pi->primera || dt <= 0.0f || dt > c->dt_max_s) dt = 0.0f;   /* sin Δt confiable */
    pi->primera = false;

    /* Referencia: rampa, sin adelantarse más de e_max a la presión, con techo */
    float r = pi->r + c->v_rampa * dt;
    pi->gobernado = false;
    if (r > p + c->e_max) { r = p + c->e_max; pi->gobernado = true; }
    if (r > c->p_tope) r = c->p_tope;
    pi->r = r;

    const float e = r - p;
    const float u_lin = c->kp * e + pi->integ;
    const float u = sat01(u_lin);
    pi->saturado = u != u_lin;

    /* Anti-windup: integración condicional */
    const bool empuja_afuera = (u_lin > 1.0f && e > 0.0f) || (u_lin < 0.0f && e < 0.0f);
    if (!pi->gobernado && !empuja_afuera) pi->integ = sat01(pi->integ + c->ki * e * dt);

    pi->e = e;
    pi->u = u;
    return u;
}

uint8_t inflado_pi_duty(const inflado_pi_config_t *c, float u)
{
    if (u <= 0.0f) return 0;
    if (u >= 1.0f) return 255;
    const float d = c->u_min + (1.0f - c->u_min) * u;
    return (uint8_t)(d * 255.0f + 0.5f);
}
