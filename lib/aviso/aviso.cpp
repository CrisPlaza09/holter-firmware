/* aviso.cpp — ver aviso.h. */
#include "aviso.h"
#include "estado.h"       /* led_modo_t */

aviso_config_t aviso_config_defecto(void)
{
    aviso_config_t c;
    c.on_ms = 150;
    c.off_ms = 150;
    c.periodo_ms = 2000;
    return c;
}

bool aviso_encendido(const aviso_config_t *c, uint8_t modo, uint32_t t_ms)
{
    if (modo != LED_PARPADEO) return false;          /* sin alarmas, o todas confirmadas */
    if (c->periodo_ms == 0) return true;
    const uint32_t f = t_ms % c->periodo_ms;
    if (f < c->on_ms) return true;                                     /* pip  */
    if (f < (uint32_t)c->on_ms + c->off_ms) return false;              /* nada */
    return f < 2u * c->on_ms + c->off_ms;                              /* pip  */
}
