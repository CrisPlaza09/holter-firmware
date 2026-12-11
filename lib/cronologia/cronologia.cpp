/* cronologia.cpp — ver cronologia.h. */
#include "cronologia.h"
#include <string.h>

static bool real(uint64_t t0) { return t0 >= CRONO_HORA_REAL_MIN; }

/* ¿b sigue a a en el mismo encendido sin hora? (el reloj avanza 1000 ms por seq) */
static bool mismo_encendido(const crono_bloque_t *a, const crono_bloque_t *b)
{
    if (real(a->t0) || real(b->t0) || b->seq <= a->seq) return false;
    const int64_t esperado = (int64_t)(b->seq - a->seq) * 1000;
    const int64_t d = (int64_t)(b->t0 - a->t0) - esperado;
    return d >= -CRONO_TOL_MS && d <= CRONO_TOL_MS;
}

void cronologia_armar(cronologia_t *c, const crono_bloque_t *b, uint32_t n, const crono_sync_t *syncs, uint16_t n_sync)
{
    memset(c, 0, sizeof(*c));
    uint32_t i = 0;
    while (i < n) {
        /* tramo [i, k]: todo con hora real, o un mismo encendido sin hora */
        uint32_t k = i;
        if (real(b[i].t0)) { while (k + 1 < n && real(b[k + 1].t0)) k++; }
        else { while (k + 1 < n && mismo_encendido(&b[k], &b[k + 1])) k++; }
        if (c->n >= CRONO_MAX_EPOCAS) { c->desborde = true; break; }
        crono_epoca_t *e = &c->e[c->n++];
        e->seq_ini = b[i].seq; e->seq_fin = b[k].seq;
        e->t_ini = b[i].t0;    e->t_fin = b[k].t0;
        e->delta_ms = 0;
        e->tipo = CRONO_REAL;
        if (!real(b[i].t0)) {
            e->tipo = CRONO_SIN_HORA;
            const bool hay_sig = k + 1 < n;
            /* 1. el bloque con hora real siguiente, en el mismo encendido */
            if (hay_sig && real(b[k + 1].t0) && b[k + 1].seq - b[k].seq <= CRONO_SALTO) {
                e->delta_ms = (int64_t)b[k + 1].t0 - ((int64_t)b[k].t0 + 1000 * (int64_t)(b[k + 1].seq - b[k].seq));
                e->tipo = CRONO_CORREGIDA;
            }
            /* 2. un EV_SYNC_RTC cuyo instante local cae dentro del tramo (o justo después) */
            if (e->tipo != CRONO_CORREGIDA) {
                const uint64_t lim = hay_sig ? b[k].t0 + 1000ull * (b[k + 1].seq - b[k].seq) : UINT64_MAX;
                for (uint16_t s = 0; s < n_sync; s++) {
                    const int64_t antes = (int64_t)syncs[s].t_ms - syncs[s].delta_ms;
                    if (antes >= (int64_t)b[i].t0 && (uint64_t)antes <= lim) {
                        e->delta_ms = syncs[s].delta_ms;
                        e->tipo = CRONO_CORREGIDA;
                        break;
                    }
                }
            }
            /* 3. estimación desde el bloque con hora real más cercano */
            if (e->tipo != CRONO_CORREGIDA) {
                uint32_t j = k + 1;
                while (j < n && !real(b[j].t0)) j++;
                if (j < n) {
                    e->delta_ms = (int64_t)b[j].t0 - ((int64_t)b[k].t0 + 1000 * (int64_t)(b[j].seq - b[k].seq));
                    e->tipo = CRONO_ESTIMADA;
                } else if (i > 0) {
                    int32_t p = (int32_t)i - 1;
                    while (p >= 0 && !real(b[p].t0)) p--;
                    if (p >= 0) {
                        e->delta_ms = (int64_t)b[p].t0 + 1000 * (int64_t)(b[i].seq - b[p].seq) - (int64_t)b[i].t0;
                        e->tipo = CRONO_ESTIMADA;
                    }
                }
            }
        }
        i = k + 1;
    }
}

uint64_t cronologia_hora(const cronologia_t *c, uint32_t seq, uint64_t t0, uint8_t *tipo)
{
    if (real(t0)) { if (tipo) *tipo = CRONO_REAL; return t0; }
    for (uint8_t k = 0; k < c->n; k++) {
        const crono_epoca_t *e = &c->e[k];
        if (e->tipo == CRONO_REAL || seq < e->seq_ini || seq > e->seq_fin) continue;
        if (tipo) *tipo = e->tipo;
        return (uint64_t)((int64_t)t0 + e->delta_ms);
    }
    if (tipo) *tipo = CRONO_SIN_HORA;
    return t0;
}

const char *cronologia_tipo_nombre(uint8_t tipo)
{
    switch (tipo) {
    case CRONO_REAL:      return "real";
    case CRONO_CORREGIDA: return "corregida";
    case CRONO_ESTIMADA:  return "estimada";
    case CRONO_SIN_HORA:  return "sin hora";
    default:              return "?";
    }
}
