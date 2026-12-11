/* pool_bloques.cpp — ver pool_bloques.h.
 *
 * Arreglo estático de N_POOL_BLOQUES bloques + una cola de FreeRTOS con los punteros libres.
 * Tomar y devolver son operaciones de cola sin espera: nunca bloquean a quien adquiere.
 * Como la cola es segura entre tareas y núcleos, el que toma (loop o t_dsp, núcleo 1) y el
 * que devuelve (t_logger) pueden estar en núcleos distintos. */
#include "pool_bloques.h"
#include <Arduino.h>
#include "config_portatil.h"

static bloque_t          bloques[N_POOL_BLOQUES];
static QueueHandle_t     libres = nullptr;
static volatile uint32_t agotamientos = 0;

void pool_iniciar(void)
{
    if (libres != nullptr) return;                       /* una sola vez */
    libres = xQueueCreate(N_POOL_BLOQUES, sizeof(bloque_t *));
    for (int i = 0; i < N_POOL_BLOQUES; i++) {
        bloque_t *p = &bloques[i];
        xQueueSend(libres, &p, 0);
    }
}

bloque_t *pool_tomar(void)
{
    bloque_t *p = nullptr;
    if (libres == nullptr || xQueueReceive(libres, &p, 0) != pdTRUE) {
        agotamientos++;
        return nullptr;
    }
    return p;
}

void pool_devolver(bloque_t *b)
{
    if (b == nullptr || libres == nullptr) return;
    if (b < &bloques[0] || b > &bloques[N_POOL_BLOQUES - 1]) return;   /* no es del pool */
    xQueueSend(libres, &b, 0);
}

uint32_t pool_libres(void)
{
    return libres ? (uint32_t)uxQueueMessagesWaiting(libres) : 0;
}

uint32_t pool_agotamientos(void)
{
    return agotamientos;
}
