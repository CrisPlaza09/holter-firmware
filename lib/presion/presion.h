#pragma once
/* presion.h — Tarea t_bp: ciclo de medición de presión (ARQUITECTURA §7).
 * Etapa 25 %: ciclo SIMULADO (inflado → desinflado a 2,5 mmHg/s con
 * oscilaciones sintéticas → descarga) que recorre la FSM de presión real,
 * publica EV_PRESION y actualiza la telemetría. Sirve para desarrollar el
 * dashboard y las transiciones antes de tener el circuito.
 * Por planificar (60 %): control PI, envolvente, razones características. */
#include <stdint.h>
#include <stdbool.h>

void presion_iniciar(void);
void presion_solicitar_medicion(void);   /* medición inmediata (p. ej. desde el dashboard) */
void presion_emergencia(uint8_t causa);  /* llamada por t_safety: bomba OFF, válvula abierta */
uint16_t presion_actual_x10(void);
