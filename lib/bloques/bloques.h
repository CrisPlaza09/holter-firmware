#pragma once
/* bloques.h — Armado, cierre y verificación de bloques (contratos.h §4).
 * Módulo puro: sin dependencias de hardware; se prueba en el entorno native.
 *
 * Un bloque vive en un buffer de TAM_BLOQUE_MAX bytes:
 *   [cabecera_bloque_t (32 B)][payload: n_items * bytes_item]
 * El CRC32 cubre la cabecera (con crc32 = 0) + la parte válida del payload.
 * Por BLE se transmiten solo 32 + n_items*bytes_item bytes (sin relleno). */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "contratos.h"

typedef struct {
    uint8_t datos[TAM_BLOQUE_MAX];
} bloque_t;

/* Inicializa la cabecera de un bloque vacío del flujo indicado. */
void bloque_iniciar(bloque_t *b, uint8_t flujo, uint16_t fs_hz, uint32_t seq,
                    uint64_t t0_ms, uint8_t bytes_item, uint8_t frontend,
                    uint16_t sesion);

cabecera_bloque_t *bloque_cabecera(bloque_t *b);
const cabecera_bloque_t *bloque_cabecera_c(const bloque_t *b);

/* Capacidad en ítems del flujo (ECG 250, presión 125, eventos 15). */
uint16_t bloque_capacidad(uint8_t flujo);

/* Agregan un ítem al payload. Devuelven false si el bloque ya está lleno. */
bool bloque_agregar_i16(bloque_t *b, int16_t v);
bool bloque_agregar_i32(bloque_t *b, int32_t v);
bool bloque_agregar_evento(bloque_t *b, const evento_t *e);
bool bloque_agregar_det(bloque_t *b, const det_item_t *d);       /* FLUJO_DETECTOR */

bool bloque_lleno(const bloque_t *b);

/* Marca bits de la máscara CAL_* en la cabecera. */
void bloque_marcar_calidad(bloque_t *b, uint8_t mascara);

/* Calcula y escribe el CRC32. Llamar una sola vez, al cerrar el bloque. */
void bloque_cerrar(bloque_t *b);

/* Bytes significativos del bloque (cabecera + payload válido). */
size_t bloque_largo(const bloque_t *b);

/* Verifica magic, versión, coherencia de tamaños y CRC de un bloque recibido.
 * `largo` es la cantidad de bytes disponibles en `datos`. */
bool bloque_verificar(const uint8_t *datos, size_t largo);

/* Acceso de lectura al payload. */
int16_t bloque_leer_i16(const bloque_t *b, uint16_t i);
int32_t bloque_leer_i32(const bloque_t *b, uint16_t i);
evento_t bloque_leer_evento(const bloque_t *b, uint16_t i);
det_item_t bloque_leer_det(const bloque_t *b, uint16_t i);
