#pragma once
/* fsm.h — Dos máquinas de estado en paralelo (ARQUITECTURA §8).
 *   Sistema: ARRANQUE → OPERACIÓN → FALLA → APAGADO SEGURO
 *   Presión: REPOSO → INFLADO → DESINFLADO/MEDICIÓN → DESCARGA → REPOSO (+ ABORTO)
 * El ECG corre siempre durante OPERACIÓN. La combinación se traduce a los
 * seis estados del enunciado (enum estado_fsm de contratos.h). */
#include <stdint.h>

enum fsm_sistema { SIS_ARRANQUE = 0, SIS_OPERACION, SIS_FALLA, SIS_APAGADO_SEGURO };
enum fsm_presion { PRE_REPOSO = 0, PRE_INFLADO, PRE_DESINFLADO, PRE_DESCARGA, PRE_ABORTO };
enum fsm_causa   {
    CAUSA_INICIO = 0, CAUSA_PROGRAMADA, CAUSA_FIN_ETAPA, CAUSA_SOBREPRESION,
    CAUSA_TIMEOUT, CAUSA_BATERIA, CAUSA_ERROR_INTERNO
};

void    fsm_iniciar(void);
void    fsm_sistema_ir(uint8_t nuevo, uint8_t causa);   /* publica EV_TRANSICION_FSM */
void    fsm_presion_ir(uint8_t nuevo, uint8_t causa);
uint8_t fsm_sistema(void);
uint8_t fsm_presion(void);
uint8_t fsm_estado_contrato(void);                       /* enum estado_fsm */
const char *fsm_nombre_contrato(uint8_t estado);
