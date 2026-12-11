/* fragmentos.cpp — ver fragmentos.h. Todo acceso a frag_hdr_t con memcpy: la
 * notificación llega en un buffer de la pila BLE sin alineación garantizada. */
#include "fragmentos.h"
#include <string.h>

size_t frag_util(uint16_t mtu)
{
    if (mtu < 3 + sizeof(frag_hdr_t) + 1) return 0;
    size_t u = (size_t)mtu - 3 - sizeof(frag_hdr_t);
    return u > BLE_FRAG_DATOS_MAX ? BLE_FRAG_DATOS_MAX : u;
}

uint16_t frag_cantidad(size_t largo, size_t util)
{
    return util ? (uint16_t)((largo + util - 1) / util) : 0;
}

size_t frag_armar(const uint8_t *bloque, size_t largo, size_t util, uint16_t idx, uint8_t *out)
{
    frag_hdr_t h;
    h.n_frag = frag_cantidad(largo, util);
    h.idx_frag = idx;
    if (idx >= h.n_frag) return 0;
    size_t off = (size_t)idx * util;
    size_t n = (largo - off < util) ? largo - off : util;
    memcpy(out, &h, sizeof(h));
    memcpy(out + sizeof(h), bloque + off, n);
    return sizeof(h) + n;
}

void reens_iniciar(reensamblador_t *r)
{
    memset(r, 0, sizeof(*r));
}

static int descartar(reensamblador_t *r)
{
    if (r->activo) r->descartados++;
    r->activo = false;
    return REENS_DESCARTADO;
}

int reens_agregar(reensamblador_t *r, const uint8_t *datos, size_t n)
{
    if (datos == NULL || n < sizeof(frag_hdr_t)) return descartar(r);
    frag_hdr_t h;
    memcpy(&h, datos, sizeof(h));
    const size_t carga = n - sizeof(h);
    if (h.n_frag == 0 || h.idx_frag >= h.n_frag) return descartar(r);

    if (h.idx_frag == 0) {                         /* siempre empieza un bloque nuevo */
        if (r->activo) r->descartados++;           /* el anterior quedó incompleto   */
        r->activo = true; r->largo = 0; r->esperado = 0; r->n_frag = h.n_frag;
    }
    if (!r->activo || h.idx_frag != r->esperado || h.n_frag != r->n_frag ||
        r->largo + carga > sizeof(r->buf))
        return descartar(r);

    memcpy(r->buf + r->largo, datos + sizeof(h), carga);
    r->largo += carga;
    r->esperado++;
    if (r->esperado == r->n_frag) {
        r->activo = false;
        return REENS_COMPLETO;
    }
    return REENS_EN_CURSO;
}
