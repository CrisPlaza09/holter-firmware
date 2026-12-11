#pragma once
/* seguridad.h — Tarea t_safety, prioridad máxima (ARQUITECTURA §8, capa 2).
 * Cada 100 ms: sobrepresión, tiempo máximo de inflado, (futuro) válvula
 * trabada y batería crítica. Ante falla: bomba OFF + válvula abierta, alarma
 * técnica y transición de FSM. Registrada en el watchdog de tareas (capa 3). */
void seguridad_iniciar(void);
