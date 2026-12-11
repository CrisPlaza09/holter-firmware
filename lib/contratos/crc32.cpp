/* crc32.cpp — CRC-32/IEEE 802.3 (el mismo de zlib, Ethernet y PNG). Ver crc32.h.
 *
 * Forma reflejada, polinomio 0xEDB88320, procesando de a 4 bits con una tabla de
 * 16 entradas (64 B): la mitad de rápido que la tabla de 256 (1 kB), pero cabe en
 * cualquier parte. Un bloque de 532 B son 1064 pasos de tabla: del orden de decenas
 * de µs en el ESP32, una vez por segundo por flujo. */
#include "crc32.h"

static const uint32_t TABLA[16] = {
    0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu,
    0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
    0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
    0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu
};

uint32_t crc32_actualizar(uint32_t crc, const void *datos, size_t n)
{
    const uint8_t *p = (const uint8_t *)datos;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ TABLA[crc & 0x0Fu];
        crc = (crc >> 4) ^ TABLA[crc & 0x0Fu];
    }
    return crc;
}
