/* alarmas.cpp — ver alarmas.h. */
#include "alarmas.h"
#include <string.h>

enum { COND_FALSA = 0, COND_VERDADERA = 1, COND_DESCONOCIDA = 2 };

alarmas_config_t alarmas_config_defecto(void)
{
    alarmas_config_t c;
    c.fc_max_x10 = 1200;
    c.fc_min_x10 = 400;
    c.histeresis_fc_x10 = 50;
    c.pausa_muestras = 750;
    c.margen_decision = 100;
    c.persistencia_fc_s = 3;          /* tiempo hasta la alarma medido: FC alta 6–7 s, baja 10 s */
    c.persistencia_electrodo_s = 5;
    c.persistencia_calidad_s = 15;    /* provisional: revisar con caminar_01        */
    c.histeresis_s = 5;
    c.persistencia_bateria_s = 5;
    c.t_aviso_caida_s = 30;           /* V9: decisión de diseño (ajustable): alcanza para notar
                                         la vibración después de la descarga del brazalete */
    c.persistencia_almacenamiento_s = 5;
    c.t_aviso_falla_s = 30;           /* V12: igual que la caída */
    c.persistencia_bateria_critica_s = 30;   /* V12: CONTINUAR_V7_2 §6.5 (diseño) */
    return c;
}

/* Bit de cada alarma en vivo_t (V9): fisiológicas en `fallas`, técnicas en `fallas_tecnicas` */
static const uint8_t BIT_VIVO[ALM_N] = {
    VIVO_FIS_PAUSA, VIVO_FIS_FC_ALTA, VIVO_FIS_FC_BAJA,
    VIVO_TEC_ELECTRODO, VIVO_TEC_CALIDAD, VIVO_TEC_BATERIA, VIVO_TEC_CAIDA_PRESION, VIVO_TEC_ALMACENAMIENTO,
    VIVO_TEC_FALLA_NEUMATICA, VIVO_TEC_BATERIA_CRITICA,
};

void alarmas_iniciar(alarmas_t *al, const alarmas_config_t *cfg)
{
    memset(al, 0, sizeof(*al));
    al->cfg = *cfg;
    static const struct { uint8_t codigo, clase, prioridad; } def[ALM_N] = {
        { AL_PAUSA,          AL_FISIOLOGICA, PRIO_ALTA  },
        { AL_FC_ALTA,        AL_FISIOLOGICA, PRIO_MEDIA },
        { AL_FC_BAJA,        AL_FISIOLOGICA, PRIO_MEDIA },
        { AL_ELECTRODO,      AL_TECNICA,     PRIO_MEDIA },
        { AL_CALIDAD_SENAL,  AL_TECNICA,     PRIO_BAJA  },
        { AL_BATERIA_BAJA,   AL_TECNICA,     PRIO_MEDIA },
        { AL_CAIDA_PRESION,  AL_TECNICA,     PRIO_MEDIA },
        { AL_ALMACENAMIENTO, AL_TECNICA,     PRIO_MEDIA },
        { AL_FALLA_BOMBA,    AL_TECNICA,     PRIO_MEDIA },   /* V12: el código cambia con la falla */
        { AL_BATERIA_CRITICA, AL_TECNICA,    PRIO_ALTA  },   /* V12 */
    };
    for (int i = 0; i < ALM_N; i++) {
        al->a[i].codigo = def[i].codigo;
        al->a[i].clase = def[i].clase;
        al->a[i].prioridad = def[i].prioridad;
    }
}

/* Avanza una alarma un segundo. cond_activar mientras está inactiva, cond_apagar mientras
 * está activa: cada una VERDADERA / FALSA / DESCONOCIDA. */
static bool avanzar(alarma_estado_t *a, int cond, uint16_t persistencia, uint16_t histeresis,
                    int32_t valor, uint8_t indice, alarma_transicion_t *out, uint8_t *n)
{
    if (cond == COND_DESCONOCIDA) return false;          /* congela contadores */
    if (!a->activa) {
        if (cond == COND_VERDADERA) {
            if (++a->cont_on >= persistencia) {
                a->activa = true; a->confirmada = false;
                a->cont_on = 0; a->cont_off = 0;
                a->valor = valor; a->id_evento = 0;
                out[*n].indice = indice; out[*n].activa = true; out[*n].valor = valor; (*n)++;
                return true;
            }
        } else {
            a->cont_on = 0;
        }
    } else {
        /* aquí cond == VERDADERA significa "la condición para apagarse se cumple" */
        if (cond == COND_VERDADERA) {
            if (++a->cont_off >= histeresis) {
                a->activa = false; a->confirmada = false;
                a->cont_on = 0; a->cont_off = 0;
                out[*n].indice = indice; out[*n].activa = false; out[*n].valor = valor; (*n)++;
                return true;
            }
        } else {
            a->cont_off = 0;
        }
    }
    return false;
}

/* Condición de una alarma de estado externo (batería, microSD) */
static int cond_externa(uint8_t ext, bool activa)
{
    if (ext == ALM_EXT_DESCONOCIDA) return COND_DESCONOCIDA;
    return ((ext == ALM_EXT_FUERA) != activa) ? COND_VERDADERA : COND_FALSA;
}

uint8_t alarmas_evaluar_1s(alarmas_t *al, const alarmas_entrada_t *e, alarma_transicion_t *out)
{
    const alarmas_config_t *c = &al->cfg;
    const bool congelado = e->congelado;
    const bool valida = !congelado && e->clase_calidad == CALIDAD_VALIDA;
    uint8_t n = 0;

    /* ---- Pausa: referencia = último R o último segundo con calidad no válida (o congelado) */
    if (!valida) al->n_ultima_invalida = e->n_ahora;
    uint32_t ref = al->n_ultima_invalida;
    if (e->hay_r && e->n_ultimo_r > ref) ref = e->n_ultimo_r;
    const uint32_t sin_r = e->n_ahora - ref;
    const bool pausa = sin_r > (uint32_t)c->pausa_muestras + c->margen_decision;
    const int32_t sin_r_ms = (int32_t)(sin_r * 4u);
    {
        alarma_estado_t *a = &al->a[ALM_PAUSA];
        int cond = !valida ? COND_DESCONOCIDA
                 : (!a->activa ? (pausa ? COND_VERDADERA : COND_FALSA)
                               : (pausa ? COND_FALSA : COND_VERDADERA));
        avanzar(a, cond, 1, c->histeresis_s, sin_r_ms, ALM_PAUSA, out, &n);
    }

    /* ---- FC alta y baja */
    const bool fc_conocida = valida && e->fc_valida;
    {
        alarma_estado_t *a = &al->a[ALM_FC_ALTA];
        int cond;
        if (!fc_conocida) cond = COND_DESCONOCIDA;
        else if (!a->activa) cond = e->fc_x10 > c->fc_max_x10 ? COND_VERDADERA : COND_FALSA;
        else cond = e->fc_x10 < c->fc_max_x10 - c->histeresis_fc_x10 ? COND_VERDADERA : COND_FALSA;
        avanzar(a, cond, c->persistencia_fc_s, c->histeresis_s, e->fc_x10, ALM_FC_ALTA, out, &n);
    }
    {
        alarma_estado_t *a = &al->a[ALM_FC_BAJA];
        int cond;
        if (!fc_conocida) cond = COND_DESCONOCIDA;
        else if (!a->activa) cond = e->fc_x10 < c->fc_min_x10 ? COND_VERDADERA : COND_FALSA;
        else cond = e->fc_x10 > c->fc_min_x10 + c->histeresis_fc_x10 ? COND_VERDADERA : COND_FALSA;
        avanzar(a, cond, c->persistencia_fc_s, c->histeresis_s, e->fc_x10, ALM_FC_BAJA, out, &n);
    }

    /* ---- Técnicas del ECG (desconocidas mientras se mide la presión) */
    {
        alarma_estado_t *a = &al->a[ALM_ELECTRODO];
        bool suelto = e->clase_calidad == CALIDAD_DESCONECTADO;
        int cond = congelado ? COND_DESCONOCIDA : ((suelto != a->activa) ? COND_VERDADERA : COND_FALSA);
        avanzar(a, cond, c->persistencia_electrodo_s, c->histeresis_s, e->clase_calidad,
                ALM_ELECTRODO, out, &n);
    }
    {
        alarma_estado_t *a = &al->a[ALM_CALIDAD];
        bool mala = e->clase_calidad == CALIDAD_RUIDO || e->clase_calidad == CALIDAD_SATURACION;
        /* Con el electrodo suelto, la señal no dice nada de su calidad: esa es otra alarma */
        int cond = (congelado || e->clase_calidad == CALIDAD_DESCONECTADO) ? COND_DESCONOCIDA
                 : ((mala != a->activa) ? COND_VERDADERA : COND_FALSA);
        avanzar(a, cond, c->persistencia_calidad_s, c->histeresis_s, e->clase_calidad,
                ALM_CALIDAD, out, &n);
    }

    /* ---- Batería (desconocida mientras se mide: la bomba hace caer la tensión) */
    {
        alarma_estado_t *a = &al->a[ALM_BATERIA];
        int cond = congelado ? COND_DESCONOCIDA : cond_externa(al->ext_bateria, a->activa);
        avanzar(a, cond, c->persistencia_bateria_s, c->persistencia_bateria_s, al->valor_bateria,
                ALM_BATERIA, out, &n);
    }

    /* ---- V9: caída de presión (hecho puntual; ver alarmas.h) */
    {
        alarma_estado_t *a = &al->a[ALM_CAIDA_PRESION];
        int cond = !a->activa ? (al->caida_pendiente ? COND_VERDADERA : COND_FALSA)
                              : (al->caida_restante_s == 0 ? COND_VERDADERA : COND_FALSA);
        al->caida_pendiente = false;
        avanzar(a, cond, 1, 1, 0, ALM_CAIDA_PRESION, out, &n);
        if (a->activa && !congelado && al->caida_restante_s) al->caida_restante_s--;
    }

    /* ---- V12: falla neumática (hecho puntual, igual que la caída; el código lo fija la falla) */
    {
        alarma_estado_t *a = &al->a[ALM_FALLA_NEUMATICA];
        if (!a->activa && al->falla_pendiente) a->codigo = al->falla_codigo;
        int cond = !a->activa ? (al->falla_pendiente ? COND_VERDADERA : COND_FALSA)
                              : (al->falla_restante_s == 0 ? COND_VERDADERA : COND_FALSA);
        al->falla_pendiente = false;
        avanzar(a, cond, 1, 1, a->codigo, ALM_FALLA_NEUMATICA, out, &n);
        if (a->activa && !congelado && al->falla_restante_s) al->falla_restante_s--;
    }

    /* ---- V12: batería crítica (desconocida mientras se mide, como la batería baja) */
    {
        alarma_estado_t *a = &al->a[ALM_BATERIA_CRITICA];
        int cond = congelado ? COND_DESCONOCIDA : cond_externa(al->ext_bateria_critica, a->activa);
        avanzar(a, cond, c->persistencia_bateria_critica_s, c->persistencia_bateria_critica_s,
                al->valor_bateria_critica, ALM_BATERIA_CRITICA, out, &n);
    }

    /* ---- V9: microSD (no depende de la medición) */
    {
        alarma_estado_t *a = &al->a[ALM_ALMACENAMIENTO];
        avanzar(a, cond_externa(al->ext_almacenamiento, a->activa), c->persistencia_almacenamiento_s,
                c->persistencia_almacenamiento_s, 0, ALM_ALMACENAMIENTO, out, &n);
    }
    return n;
}

void alarmas_fijar_bateria(alarmas_t *al, uint8_t ext, int32_t vbat_mv)
{
    al->ext_bateria = ext;
    al->valor_bateria = vbat_mv;
}

void alarmas_caida_presion(alarmas_t *al)
{
    al->caida_pendiente = true;
    al->caida_restante_s = al->cfg.t_aviso_caida_s;   /* una caída nueva reinicia el aviso */
}

void alarmas_fijar_almacenamiento(alarmas_t *al, uint8_t ext) { al->ext_almacenamiento = ext; }

void alarmas_falla_neumatica(alarmas_t *al, uint8_t codigo)
{
    al->falla_pendiente = true;
    al->falla_codigo = codigo;
    al->falla_restante_s = al->cfg.t_aviso_falla_s;
}

void alarmas_fijar_bateria_critica(alarmas_t *al, uint8_t ext, int32_t vbat_mv)
{
    al->ext_bateria_critica = ext;
    al->valor_bateria_critica = vbat_mv;
}

uint8_t alarmas_condicion_almacenamiento(bool montada, uint32_t errores, uint32_t *errores_ant)
{
    const bool crecieron = errores > *errores_ant;
    *errores_ant = errores;
    return (!montada || crecieron) ? ALM_EXT_FUERA : ALM_EXT_NORMAL;
}

void alarmas_asignar_id(alarmas_t *al, uint8_t indice, uint32_t id_evento)
{
    if (indice < ALM_N) al->a[indice].id_evento = id_evento;
}

int alarmas_confirmar(alarmas_t *al, uint32_t id_evento)
{
    for (int i = 0; i < ALM_N; i++) {
        alarma_estado_t *a = &al->a[i];
        if (a->activa && a->id_evento == id_evento && id_evento != 0) {
            a->confirmada = true;
            return i;
        }
    }
    return -1;
}

bool alarmas_hay_sin_confirmar(const alarmas_t *al)
{
    for (int i = 0; i < ALM_N; i++)
        if (al->a[i].activa && !al->a[i].confirmada) return true;
    return false;
}

bool alarmas_hay_activa(const alarmas_t *al)
{
    for (int i = 0; i < ALM_N; i++)
        if (al->a[i].activa) return true;
    return false;
}

uint8_t alarmas_principal(const alarmas_t *al)
{
    uint8_t mejor = ALARMAS_SIN_PRINCIPAL;
    for (uint8_t i = 0; i < ALM_N; i++) {
        if (!al->a[i].activa) continue;
        if (mejor == ALARMAS_SIN_PRINCIPAL || al->a[i].prioridad > al->a[mejor].prioridad) mejor = i;
    }
    return mejor;
}

void alarmas_vivo(const alarmas_t *al, uint8_t *fisiologicas, uint8_t *tecnicas)
{
    uint8_t f = 0, t = 0;
    for (int i = 0; i < ALM_N; i++) {
        if (!al->a[i].activa) continue;
        if (al->a[i].clase == AL_FISIOLOGICA) f |= BIT_VIVO[i]; else t |= BIT_VIVO[i];
    }
    *fisiologicas = f;
    *tecnicas = t;
}

const char *alarmas_nombre(uint8_t indice)
{
    switch (indice) {
    case ALM_PAUSA:          return "pausa";
    case ALM_FC_ALTA:        return "fc_alta";
    case ALM_FC_BAJA:        return "fc_baja";
    case ALM_ELECTRODO:      return "electrodo";
    case ALM_CALIDAD:        return "calidad";
    case ALM_BATERIA:        return "bateria";
    case ALM_CAIDA_PRESION:  return "caida_presion";
    case ALM_ALMACENAMIENTO: return "almacenamiento";
    case ALM_FALLA_NEUMATICA: return "falla_neumatica";
    case ALM_BATERIA_CRITICA: return "bateria_critica";
    default:                 return "?";
    }
}
