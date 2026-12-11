/* ui_alarma.cpp — ver ui_alarma.h. */
#include "ui_alarma.h"
#include "contratos.h"
#include <stdio.h>
#include <string.h>

const char *ui_alarma_nombre_corto(uint8_t codigo)
{
    switch (codigo) {
    case AL_FC_ALTA:          return "FC ALTA";
    case AL_FC_BAJA:          return "FC BAJA";
    case AL_PRESION_ALTA:     return "PA ALTA";
    case AL_PRESION_BAJA:     return "PA BAJA";
    case AL_BATERIA_BAJA:     return "BATERIA";
    case AL_ELECTRODO:        return "ELECTRODO";
    case AL_CALIDAD_SENAL:    return "RUIDO ECG";
    case AL_SOBREPRESION:     return "SOBREPRES.";
    case AL_FALLA_BOMBA:      return "BOMBA";
    case AL_FALLA_VALVULA:    return "VALVULA";
    case AL_SIN_COMUNICACION: return "SIN ENLACE";
    case AL_PAUSA:            return "PAUSA";
    case AL_CAIDA_PRESION:    return "CAIDA PA";
    case AL_ALMACENAMIENTO:   return "MICROSD";
    case AL_BATERIA_CRITICA:  return "BAT CRITICA";
    default:                  return "ALARMA";
    }
}

static const char *prio(uint8_t p)
{
    return p == PRIO_ALTA ? "ALTA" : (p == PRIO_MEDIA ? "MEDIA" : "BAJA");
}

/* Valor de la activación en texto corto (vacío si no aporta). Acotado a 5 cifras: ningún
 * valor real (FC×10, mV, PAS×10, ms) las supera, y así el texto siempre cabe */
static void valor(uint8_t codigo, int32_t v, char *out, size_t n)
{
    out[0] = '\0';
    if (v > 99999) v = 99999;
    switch (codigo) {
    case AL_FC_ALTA: case AL_FC_BAJA:
        if (v > 0) snprintf(out, n, "%d lpm", (int)((v + 5) / 10));
        break;
    case AL_PRESION_ALTA: case AL_PRESION_BAJA:
        if (v > 0) snprintf(out, n, "PAS %d", (int)((v + 5) / 10));
        break;
    case AL_BATERIA_BAJA:
        if (v > 0) snprintf(out, n, "%d.%02d V", (int)(v / 1000), (int)((v % 1000) / 10));
        break;
    case AL_PAUSA:
        if (v > 0) snprintf(out, n, "%d.%d s", (int)(v / 1000), (int)((v % 1000) / 100));
        break;
    default: break;
    }
}

void ui_alarma_armar(const ui_alarma_entrada_t *e, ui_alarma_pantalla_t *p)
{
    memset(p, 0, sizeof(*p));
    if (e->codigo == UI_SIN_ALARMA) return;   /* apagada (V9: depende de las alarmas, no del estado) */
    p->encendida = true;
    char v[16];
    valor(e->codigo, e->valor, v, sizeof v);
    if (v[0]) snprintf(p->l1, sizeof p->l1, "ALARMA %s %.8s", prio(e->prioridad), v);
    else      snprintf(p->l1, sizeof p->l1, "ALARMA  prio %s", prio(e->prioridad));
    snprintf(p->l2, sizeof p->l2, "%s", ui_alarma_nombre_corto(e->codigo));
    const char *est = e->confirmada ? "confirmada" : "sin confirmar";
    if (e->n_activas > 1) snprintf(p->l3, sizeof p->l3, "%s  +%u", est, (unsigned)(e->n_activas - 1));
    else snprintf(p->l3, sizeof p->l3, "%s", est);
}

bool ui_alarma_igual(const ui_alarma_pantalla_t *a, const ui_alarma_pantalla_t *b)
{
    return a->encendida == b->encendida && !strcmp(a->l1, b->l1) && !strcmp(a->l2, b->l2) && !strcmp(a->l3, b->l3);
}
