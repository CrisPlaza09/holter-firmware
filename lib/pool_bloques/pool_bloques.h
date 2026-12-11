#pragma once
/* pool_bloques.h — Pool fijo de N_POOL_BLOQUES buffers de bloque (ARQUITECTURA §5).
 * Evita malloc en tiempo real: quien necesita un bloque lo toma, quien termina
 * de usarlo lo devuelve. Recorrido de un bloque ECG:
 *   t_acq (toma, llena) → t_logger (SD) → t_comms (BLE) → devuelve al pool. */
#include "bloques.h"

void      pool_iniciar(void);
bloque_t *pool_tomar(void);            /* nullptr si no hay libres (no bloquea) */
void      pool_devolver(bloque_t *b);
uint32_t  pool_libres(void);
uint32_t  pool_agotamientos(void);     /* veces que se pidió y no había */
