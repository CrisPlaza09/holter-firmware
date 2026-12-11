/* bateria.cpp — ver bateria.h. */
#include "bateria.h"
#include <string.h>

bateria_config_t bateria_config_defecto(void)
{
    bateria_config_t c;
    c.ganancia = (30000.0f + 7500.0f) / 7500.0f;   /* 5,0: divisor ideal          */
    c.offset_mv = 0.0f;
    c.n_promedio = 20;
    c.v_baja_mv = 7000;                            /* PROVISIONAL (§7.4): ~15 %   */
    c.v_recupera_mv = 7200;
    c.v_presente_mv = 3000;
#ifdef BAT_CRITICA_MV
    c.v_critica_mv = BAT_CRITICA_MV;
#else
    c.v_critica_mv = 6400;                         /* V12: 3,2 V/celda (ESTIMACIÓN) */
#endif
    c.v_plausible_mv = 5000;
    return c;
}

void bateria_iniciar(bateria_t *b, const bateria_config_t *c)
{
    memset(b, 0, sizeof(*b));
    b->c = *c;
    if (b->c.n_promedio == 0) b->c.n_promedio = 1;
    if (b->c.n_promedio > BATERIA_N_MAX) b->c.n_promedio = BATERIA_N_MAX;
}

void bateria_agregar(bateria_t *b, uint16_t mv_pin, bool congelar)
{
    b->ultimo_pin = mv_pin;
    if (congelar) { b->congeladas++; return; }
    float v = b->c.ganancia * (float)mv_pin + b->c.offset_mv;
    if (v < 0.0f) v = 0.0f;
    if (v > 65535.0f) v = 65535.0f;
    const uint16_t mv = (uint16_t)(v + 0.5f);
    if (b->n < b->c.n_promedio) {
        b->muestras[b->n++] = mv;
    } else {
        b->suma -= b->muestras[b->pos];
        b->muestras[b->pos] = mv;
        b->pos = (uint8_t)((b->pos + 1) % b->c.n_promedio);
    }
    b->suma += mv;
    const uint16_t prom = bateria_tension_mv(b);
    if (prom < b->c.v_presente_mv) b->baja = false;
    else if (prom < b->c.v_baja_mv) b->baja = true;
    else if (prom > b->c.v_recupera_mv) b->baja = false;
}

uint16_t bateria_tension_mv(const bateria_t *b)
{
    return b->n ? (uint16_t)((b->suma + b->n / 2) / b->n) : 0;
}

float bateria_porcentaje_li2s(float v)
{
    if (v >= 8.40f) return 100.0f;
    if (v >= 8.20f) return 95.0f;
    if (v >= 8.00f) return 90.0f;
    if (v >= 7.80f) return 80.0f;
    if (v >= 7.60f) return 70.0f;
    if (v >= 7.40f) return 45.0f;
    if (v >= 7.20f) return 25.0f;
    if (v >= 7.00f) return 15.0f;
    if (v >= 6.60f) return 5.0f;
    if (v <  6.00f) return 0.0f;
    return (v - 6.0f) / (6.6f - 6.0f) * 5.0f;      /* 6,0–6,6 V: de 0 a 5 % */
}

uint8_t bateria_soc(const bateria_t *b)
{
    const uint16_t mv = bateria_tension_mv(b);
    if (b->n == 0 || mv < b->c.v_presente_mv) return BATERIA_SOC_SIN_MEDICION;
    return (uint8_t)(bateria_porcentaje_li2s(mv / 1000.0f) + 0.5f);
}

uint8_t bateria_critica(const bateria_t *b)
{
    const uint16_t mv = bateria_tension_mv(b);
    if (b->n == 0 || mv < b->c.v_plausible_mv) return 0;     /* desconocida: no se cree */
    return mv < b->c.v_critica_mv ? 2 : 1;
}

bateria_estado_t bateria_estado(const bateria_t *b)
{
    if (b->n == 0 || bateria_tension_mv(b) < b->c.v_presente_mv) return BAT_DESCONOCIDA;
    return b->baja ? BAT_BAJA : BAT_NORMAL;
}

bool bateria_calibrar_2p(bateria_config_t *c, float pin1, float vbat1, float pin2, float vbat2)
{
    const float dp = pin2 - pin1;
    if (dp < 50.0f && dp > -50.0f) return false;     /* puntos demasiado cercanos */
    const float g = (vbat2 - vbat1) / dp;
    if (g <= 0.0f) return false;
    c->ganancia = g;
    c->offset_mv = vbat1 - g * pin1;
    return true;
}
