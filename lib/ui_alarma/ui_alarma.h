#pragma once
/* ui_alarma.h — Contenido de la OLED local: solo con alarma activa (V5). Módulo puro.
 *
 * La pantalla está APAGADA mientras no hay ninguna alarma activa (V9: antes, mientras la FSM no
 * estaba en EST_ALARMA). Con alguna activa muestra:
 *
 *   línea 1 (texto 1×, 21 car.): "ALARMA  prio ALTA"            + el valor si lo hay
 *   línea 2 (texto 2×, 10 car.): nombre corto de la alarma principal ("FC ALTA", "PAUSA")
 *   línea 3 (texto 1×, 21 car.): "sin confirmar" / "confirmada", y "+N" si hay más activas
 *
 * La principal es la misma que eligen alarmas_principal() y el aviso del dashboard (mayor prioridad;
 * a igual prioridad, menor índice). Solo ASCII: la fuente por defecto de Adafruit GFX no
 * trae tildes. ui_alarma_igual() permite redibujar solo cuando cambia lo que se muestra
 * (cada display() son ~25 ms de I2C, ESTIMADO; se mide en la fase 0). */
#include <stdint.h>
#include <stdbool.h>

#define UI_SIN_ALARMA 0xFF

typedef struct {
    uint8_t estado_fsm;        /* enum estado_fsm                                  */
    uint8_t codigo;            /* enum codigo_alarma de la principal, o UI_SIN_ALARMA */
    uint8_t prioridad;         /* enum prioridad_alarma                            */
    bool    confirmada;        /* la principal                                     */
    uint8_t n_activas;
    int32_t valor;             /* el de la activación: FC×10, mV, PAS×10, ms…      */
} ui_alarma_entrada_t;

typedef struct {
    bool encendida;
    char l1[22], l2[11], l3[22];
} ui_alarma_pantalla_t;

void ui_alarma_armar(const ui_alarma_entrada_t *e, ui_alarma_pantalla_t *p);
bool ui_alarma_igual(const ui_alarma_pantalla_t *a, const ui_alarma_pantalla_t *b);
const char *ui_alarma_nombre_corto(uint8_t codigo);
