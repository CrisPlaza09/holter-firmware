/* brazalete_sim.cpp — ver brazalete_sim.h. */
#include "brazalete_sim.h"
#include <math.h>
#include <string.h>

brazalete_sim_config_t brazalete_sim_config_defecto(void)
{
    brazalete_sim_config_t c;
    c.K0 = 4.3;
    c.a = 1.0 / 28.0;
    c.a_purga = 1.0 / 1.5;
    c.a_fuga = 0.0;
    c.u0 = 0.25;
    c.tau_m = 0.15;
    c.amp_pulso = 0.8;      /* máximo de 0,1–0,8 mmHg del informe del 60 % */
    c.f_pulso_hz = 1.2;
    return c;
}

void brazalete_sim_iniciar(brazalete_sim_t *b, const brazalete_sim_config_t *c)
{
    memset(b, 0, sizeof(*b));
    b->c = *c;
}

void brazalete_sim_paso(brazalete_sim_t *b, uint8_t duty, bool pin_purga, bool pin_bloqueo, double dt)
{
    const brazalete_sim_config_t *c = &b->c;
    const double d = duty / 255.0;
    const double wobj = d > c->u0 ? (d - c->u0) / (1.0 - c->u0) : 0.0;
    b->w += (wobj - b->w) * dt / c->tau_m;
    const double K = c->K0 * (0.25 + 0.75 * (1.0 - exp(-b->p / 15.0)));
    const double fuga = c->a_fuga + (pin_bloqueo ? 0.0 : c->a) + (pin_purga ? 0.0 : c->a_purga);
    b->p += (K * b->w - fuga * b->p) * dt;
    if (b->p < 0.0) b->p = 0.0;
    b->t_s += dt;
}

double brazalete_sim_medida(const brazalete_sim_t *b)
{
    const double x = (b->p - 90.0) / 35.0;
    return b->p + b->c.amp_pulso * exp(-x * x) * sin(2.0 * M_PI * b->c.f_pulso_hz * b->t_s);
}
