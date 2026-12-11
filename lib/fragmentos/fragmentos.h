#pragma once
/* fragmentos.h — Fragmentación de bloques para BLE y su reensamblado (contratos.h).
 * Módulo puro. Cada notificación = frag_hdr_t (4 B) + hasta `util` bytes del bloque,
 * con util = MTU − 3 (ATT) − 4 (frag_hdr_t), tope BLE_FRAG_DATOS_MAX (240 con MTU 247).
 * Un bloque de 532 B son 3 fragmentos (240 + 240 + 52).
 *
 * El reensamblador acepta solo fragmentos en orden (0, 1, …, n−1). Uno fuera de
 * orden, repetido o que no cabe descarta el bloque en curso; un idx 0 siempre
 * empieza uno nuevo. Entregar un bloque completo NO lo valida: el llamador debe
 * pasarlo por bloque_verificar(). */
#include <stdint.h>
#include <stddef.h>
#include "contratos.h"

/* Bytes de bloque por fragmento para un MTU dado (0 si el MTU no alcanza) */
size_t frag_util(uint16_t mtu);

/* Cantidad de fragmentos de un bloque de `largo` bytes */
uint16_t frag_cantidad(size_t largo, size_t util);

/* Escribe en `out` el fragmento idx (cabecera + datos) y devuelve su largo.
 * `out` debe tener sizeof(frag_hdr_t) + util bytes. */
size_t frag_armar(const uint8_t *bloque, size_t largo, size_t util, uint16_t idx, uint8_t *out);

typedef struct {
    uint8_t  buf[TAM_BLOQUE_MAX];
    size_t   largo;
    uint16_t esperado;              /* próximo idx_frag esperado          */
    uint16_t n_frag;                /* total anunciado por el fragmento 0 */
    bool     activo;                /* hay un bloque en curso             */
    uint32_t descartados;           /* bloques descartados (estadística)  */
} reensamblador_t;

enum { REENS_EN_CURSO = 0, REENS_COMPLETO = 1, REENS_DESCARTADO = -1 };

void reens_iniciar(reensamblador_t *r);

/* Agrega una notificación recibida. Devuelve REENS_COMPLETO cuando el bloque está
 * entero en r->buf (r->largo bytes), REENS_EN_CURSO si faltan fragmentos, y
 * REENS_DESCARTADO si la notificación no encaja (el bloque en curso se pierde). */
int reens_agregar(reensamblador_t *r, const uint8_t *datos, size_t n);
