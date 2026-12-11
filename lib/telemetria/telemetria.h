#pragma once
/* telemetria.h — Última "foto" del estado del equipo (vivo_t, contratos.h).
 * Cada tarea actualiza sus campos; t_comms la lee a 1 Hz para la
 * característica VIVO. Protegida con sección crítica: es el único estado
 * compartido y está encapsulado aquí. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"

void   telemetria_iniciar(void);
void   telemetria_fc(uint16_t fc_x10, uint8_t clase_calidad);
void   telemetria_presion(uint16_t presion_x10, bool bomba_on, uint8_t valvula_duty);
void   telemetria_bateria(uint16_t vbat_mv, uint8_t soc);
void   telemetria_fallas(uint8_t mascara);
void   telemetria_seq_ecg(uint32_t seq);
vivo_t telemetria_leer(void);          /* completa t_ms y estado_fsm al leer */
