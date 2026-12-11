#pragma once
/* adquisicion.h — Timer de 250 Hz + tarea t_acq (ARQUITECTURA §5).
 * La ISR del timer solo notifica a t_acq. t_acq, en el núcleo 1:
 *   1. lee la fuente de ECG,
 *   2. si se perdieron ticks, repite la última muestra y marca CAL_HUECO,
 *   3. envía cada muestra a t_dsp (cola de muestras),
 *   4. arma bloques de 1 s (seq = n / 250) y los entrega a t_logger.
 * Es la única tarea que usará el bus I²C cuando exista el ADS1115. */
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

/* Muestra que viaja a t_dsp */
typedef struct {
    uint32_t n;          /* índice absoluto de muestra desde el arranque */
    int16_t  valor;
    uint8_t  flags;      /* máscara CAL_* de esta muestra */
} muestra_dsp_t;

typedef struct {
    QueueHandle_t muestras_dsp;   /* muestra_dsp_t → t_dsp       */
    QueueHandle_t bloques;        /* bloque_t*     → t_logger    */
} adquisicion_colas_t;

void     adquisicion_iniciar(const adquisicion_colas_t *colas);
uint32_t adquisicion_muestras_perdidas(void);   /* ticks perdidos (rellenados) */
uint32_t adquisicion_descartes_dsp(void);       /* cola a t_dsp llena */
