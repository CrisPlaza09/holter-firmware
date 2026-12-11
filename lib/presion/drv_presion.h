#pragma once
/* drv_presion.h — Interfaz del front-end de presión (ARQUITECTURA §7).
 * Camino cerrado: MPS20N0040D suelto + INA333 (G ≈ 29,7, REF ≈ 1,0 V) → ADS1115 A2–A3.
 * Implementación real en drv_presion.cpp: PENDIENTE hasta que Luis y Thomas
 * armen el circuito. Mientras tanto t_bp funciona en modo simulado.
 *
 * Código crudo en int32 (FLUJO_PRESION, bytes_item = 4). */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    int32_t offset;          /* código a presión atmosférica          */
    float   ganancia;        /* mmHg por cuenta                       */
    uint8_t version;
} cal_presion_t;

bool     presion_drv_iniciar(void);             /* false si el ADS no responde        */
bool     presion_drv_leer(int32_t *codigo);     /* true si hay muestra nueva          */
uint16_t presion_drv_fs_hz(void);               /* 125 Hz durante la medición         */
uint8_t  presion_drv_frontend(void);            /* FE_INA333_ADS                      */

void     presion_drv_bomba(bool encendida);     /* GPIO14 */
void     presion_drv_valvula(uint8_t duty);     /* GPIO13, PWM; 0 = abierta (N/A)     */

/* Calibración lineal de dos o más puntos contra manómetro (PRE-3) */
static inline float presion_a_mmHg(int32_t codigo, const cal_presion_t *cal)
{
    return (float)(codigo - cal->offset) * cal->ganancia;
}
