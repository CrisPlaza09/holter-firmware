#pragma once
/* crc32.h — CRC-32 estándar (IEEE 802.3, polinomio reflejado 0xEDB88320).
 * Módulo puro: sin dependencias de hardware.
 * Uso incremental: c = crc32_actualizar(CRC32_INICIAL, a, na);
 *                  c = crc32_actualizar(c, b, nb);  crc = crc32_final(c);  */
#include <stdint.h>
#include <stddef.h>

#define CRC32_INICIAL 0xFFFFFFFFu

uint32_t crc32_actualizar(uint32_t crc, const void *datos, size_t n);
static inline uint32_t crc32_final(uint32_t crc) { return crc ^ 0xFFFFFFFFu; }
static inline uint32_t crc32_calcular(const void *datos, size_t n)
{
    return crc32_final(crc32_actualizar(CRC32_INICIAL, datos, n));
}
