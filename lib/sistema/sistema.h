#pragma once
/* sistema.h — Arranque del dispositivo portátil (FSM: ARRANQUE → OPERACIÓN).
 * Crea las colas, inicializa los módulos en orden de dependencia y lanza las
 * tareas. main.cpp solo llama a sistema_iniciar(). */
void sistema_iniciar(void);
