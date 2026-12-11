/* bloques.cpp — ver bloques.h.
 *
 * Regla de acceso: el buffer es un arreglo de bytes sin alineación garantizada.
 * Todo campo de más de un byte se lee y escribe con memcpy. Un puntero casteado
 * (p. ej. *(int32_t *)(datos + 32)) funciona en el PC, pero en el Xtensa del ESP32
 * un acceso desalineado lanza una excepción. Los tests se compilan con
 * -fsanitize=alignment para que ese error también aparezca en el PC. */
#include "bloques.h"
#include <string.h>
#include "crc32.h"

#define OFFSET_CRC  28   /* posición de crc32 dentro de cabecera_bloque_t */

CT_STATIC_ASSERT(__builtin_offsetof(cabecera_bloque_t, crc32) == OFFSET_CRC, "crc32 debe ir en el byte 28");

/* ------------------------------------------------------------------ cabecera */

static cabecera_bloque_t cab_leer(const uint8_t *datos)
{
    cabecera_bloque_t c;
    memcpy(&c, datos, sizeof(c));
    return c;
}

static void cab_escribir(uint8_t *datos, const cabecera_bloque_t *c)
{
    memcpy(datos, c, sizeof(*c));
}

/* bytes_item que corresponde a cada flujo (0 si el flujo no existe) */
static uint8_t bytes_item_de(uint8_t flujo)
{
    switch (flujo) {
    case FLUJO_ECG:     return 2;
    case FLUJO_PRESION: return 4;
    case FLUJO_EVENTOS: return (uint8_t)sizeof(evento_t);
    case FLUJO_DETECTOR: return (uint8_t)sizeof(det_item_t);
    default:            return 0;
    }
}

uint16_t bloque_capacidad(uint8_t flujo)
{
    switch (flujo) {
    case FLUJO_ECG:     return ECG_MUESTRAS_POR_BLOQUE;
    case FLUJO_PRESION: return PRES_MUESTRAS_POR_BLOQUE;
    case FLUJO_EVENTOS: return EVT_POR_BLOQUE;
    case FLUJO_DETECTOR: return DET_ITEMS_POR_BLOQUE;
    default:            return 0;
    }
}

void bloque_iniciar(bloque_t *b, uint8_t flujo, uint16_t fs_hz, uint32_t seq,
                    uint64_t t0_ms, uint8_t bytes_item, uint8_t frontend, uint16_t sesion)
{
    memset(b->datos, 0, sizeof(b->datos));        /* el relleno queda en cero */
    cabecera_bloque_t c;
    memset(&c, 0, sizeof(c));
    c.magic = MAGIC_BLOQUE;
    c.version = FORMATO_VERSION;
    c.flujo = flujo;
    c.fs_hz = fs_hz;
    c.seq = seq;
    c.t0_ms = t0_ms;
    c.n_items = 0;
    c.bytes_item = bytes_item;
    c.frontend = frontend;
    c.sesion = sesion;
    cab_escribir(b->datos, &c);
}

/* Punteros a la cabecera: leer y asignar campos por valor (cab->seq = 5) es seguro
 * porque el struct es packed y el compilador genera accesos byte a byte. Lo que NO
 * es seguro es tomar la dirección de un campo (&cab->seq) y usarla como uint32_t *. */
cabecera_bloque_t *bloque_cabecera(bloque_t *b) { return (cabecera_bloque_t *)b->datos; }
const cabecera_bloque_t *bloque_cabecera_c(const bloque_t *b) { return (const cabecera_bloque_t *)b->datos; }

/* ------------------------------------------------------------------ payload */

/* Agrega un ítem de `tam` bytes si el tipo coincide con el flujo y hay espacio */
static bool agregar(bloque_t *b, const void *item, uint8_t tam)
{
    cabecera_bloque_t c = cab_leer(b->datos);
    if (c.bytes_item != tam || bytes_item_de(c.flujo) != tam) return false;
    if (c.n_items >= bloque_capacidad(c.flujo)) return false;
    memcpy(b->datos + TAM_CABECERA + (size_t)c.n_items * tam, item, tam);
    c.n_items++;
    cab_escribir(b->datos, &c);
    return true;
}

bool bloque_agregar_i16(bloque_t *b, int16_t v)        { return agregar(b, &v, 2); }
bool bloque_agregar_i32(bloque_t *b, int32_t v)        { return agregar(b, &v, 4); }
bool bloque_agregar_evento(bloque_t *b, const evento_t *e) { return agregar(b, e, (uint8_t)sizeof(evento_t)); }
bool bloque_agregar_det(bloque_t *b, const det_item_t *d)  { return agregar(b, d, (uint8_t)sizeof(det_item_t)); }

bool bloque_lleno(const bloque_t *b)
{
    cabecera_bloque_t c = cab_leer(b->datos);
    return c.n_items >= bloque_capacidad(c.flujo);
}

void bloque_marcar_calidad(bloque_t *b, uint8_t mascara)
{
    cabecera_bloque_t c = cab_leer(b->datos);
    c.calidad |= mascara;
    cab_escribir(b->datos, &c);
}

size_t bloque_largo(const bloque_t *b)
{
    cabecera_bloque_t c = cab_leer(b->datos);
    return TAM_CABECERA + (size_t)c.n_items * c.bytes_item;
}

/* CRC de la cabecera (con el campo crc32 en cero) + payload válido */
static uint32_t crc_bloque(const uint8_t *datos, size_t payload)
{
    static const uint8_t ceros[4] = {0, 0, 0, 0};
    uint32_t c = crc32_actualizar(CRC32_INICIAL, datos, OFFSET_CRC);
    c = crc32_actualizar(c, ceros, 4);
    c = crc32_actualizar(c, datos + TAM_CABECERA, payload);
    return crc32_final(c);
}

void bloque_cerrar(bloque_t *b)
{
    cabecera_bloque_t c = cab_leer(b->datos);
    c.crc32 = crc_bloque(b->datos, (size_t)c.n_items * c.bytes_item);
    cab_escribir(b->datos, &c);
}

/* Orden deliberado: TODO lo que determina cuántos bytes se van a leer se valida
 * ANTES de calcular el CRC. Un n_items corrupto (p. ej. 60000) haría que el CRC
 * leyera fuera del buffer. */
bool bloque_verificar(const uint8_t *datos, size_t largo)
{
    if (datos == NULL || largo < TAM_CABECERA) return false;
    cabecera_bloque_t c = cab_leer(datos);
    if (c.magic != MAGIC_BLOQUE || c.version != FORMATO_VERSION) return false;
    if (c.flujo >= FLUJO_N || c.bytes_item != bytes_item_de(c.flujo)) return false;
    if (c.n_items > bloque_capacidad(c.flujo)) return false;
    const size_t payload = (size_t)c.n_items * c.bytes_item;
    if (largo < TAM_CABECERA + payload) return false;     /* llegó incompleto */
    return crc_bloque(datos, payload) == c.crc32;
}

/* ------------------------------------------------------------------ lectura */

/* Copia el ítem i si existe y es del tamaño pedido; si no, deja `out` en cero */
static bool leer(const bloque_t *b, uint16_t i, void *out, uint8_t tam)
{
    memset(out, 0, tam);
    cabecera_bloque_t c = cab_leer(b->datos);
    if (c.bytes_item != tam || i >= c.n_items) return false;
    memcpy(out, b->datos + TAM_CABECERA + (size_t)i * tam, tam);
    return true;
}

int16_t bloque_leer_i16(const bloque_t *b, uint16_t i)  { int16_t v; leer(b, i, &v, 2); return v; }
int32_t bloque_leer_i32(const bloque_t *b, uint16_t i)  { int32_t v; leer(b, i, &v, 4); return v; }
evento_t bloque_leer_evento(const bloque_t *b, uint16_t i)
{
    evento_t e;
    leer(b, i, &e, (uint8_t)sizeof(evento_t));
    return e;
}
det_item_t bloque_leer_det(const bloque_t *b, uint16_t i)
{
    det_item_t d;
    leer(b, i, &d, (uint8_t)sizeof(det_item_t));
    return d;
}
