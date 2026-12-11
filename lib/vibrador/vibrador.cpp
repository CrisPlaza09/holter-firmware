/* vibrador.cpp — ver vibrador.h. */
#include "vibrador.h"
#include "estado.h"       /* led_modo_t */
#include "contratos.h"    /* prioridad_alarma */

vibrador_config_t vibrador_config_defecto(void)
{
    vibrador_config_t c;
    c.duty = 230;
    c.on_ms = 300;
    c.periodo_ms = 1000;
    c.recordatorio_ms = 0;
    return c;
}

uint8_t vibrador_duty(const vibrador_config_t *c, uint8_t modo, uint8_t prioridad, bool midiendo, uint32_t t_ms)
{
    if (modo == LED_APAGADO) return 0;
    (void)prioridad;               /* V9: sin excepción por prioridad durante la medición */
    if (midiendo) return 0;
    if (modo == LED_PARPADEO) {
        if (c->periodo_ms == 0) return c->duty;
        return (t_ms % c->periodo_ms) < c->on_ms ? c->duty : 0;
    }
    /* LED_FIJO: todas confirmadas */
    if (c->recordatorio_ms == 0) return 0;
    return (t_ms % c->recordatorio_ms) < c->on_ms ? c->duty : 0;
}
