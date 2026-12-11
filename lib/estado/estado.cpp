/* estado.cpp — ver estado.h. */
#include "estado.h"

void estado_iniciar(estado_t *e) { e->estado = EST_REPOSO; e->listo = false; e->fase = FASE_PRES_NINGUNA; e->apagando = false; }

void estado_fijar_apagado(estado_t *e) { e->apagando = true; }

void estado_fijar_listo(estado_t *e, bool listo) { e->listo = listo; }

void estado_fijar_fase(estado_t *e, uint8_t fase_presion) { e->fase = fase_presion; }

/* Modo que corresponde a la fase de la medición (fuera del arranque) */
static uint8_t modo_de_fase(uint8_t fase)
{
    switch (fase) {
    case FASE_PRES_INFLANDO:
    case FASE_PRES_DESINFLANDO:
    case FASE_PRES_ANALIZANDO: return EST_MED_PRESION;
    case FASE_PRES_PURGANDO:   return EST_DESCARGA_BRAZALETE;
    default:                   return EST_ADQ_ECG;
    }
}

bool estado_actualizar(estado_t *e, estado_transicion_t *t)
{
    uint8_t hacia = e->estado, causa = 0;
    if (e->apagando) {                                   /* V12: sin salida */
        hacia = EST_APAGADO_SEGURO; causa = EST_CAUSA_APAGADO;
    } else if (e->estado == EST_REPOSO) {
        if (e->listo) { hacia = EST_ADQ_ECG; causa = EST_CAUSA_INICIO; }
    } else {
        hacia = modo_de_fase(e->fase);
        if (hacia == EST_MED_PRESION) causa = EST_CAUSA_INICIO_PRESION;
        else if (hacia == EST_DESCARGA_BRAZALETE) causa = EST_CAUSA_DESCARGA;
        else causa = EST_CAUSA_FIN_PRESION;
    }
    if (hacia == e->estado) return false;
    if (t) { t->desde = e->estado; t->hacia = hacia; t->causa = causa; }
    e->estado = hacia;
    return true;
}

led_modo_t estado_aviso(const alarmas_t *al)
{
    if (!alarmas_hay_activa(al)) return LED_APAGADO;
    return alarmas_hay_sin_confirmar(al) ? LED_PARPADEO : LED_FIJO;
}

const char *estado_nombre(uint8_t estado)
{
    switch (estado) {
    case EST_REPOSO:             return "arranque";
    case EST_ADQ_ECG:            return "monitoreo";
    case EST_MED_PRESION:        return "medicion de presion";
    case EST_DESCARGA_BRAZALETE: return "descarga del brazalete";
    case EST_FALLA:              return "falla";
    case EST_APAGADO_SEGURO:     return "apagado seguro";
    case EST_ALARMA:             return "alarma (v3-V8)";
    default:                     return "?";
    }
}
