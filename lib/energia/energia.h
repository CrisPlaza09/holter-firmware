#pragma once
/* energia.h — Tarea t_housekeeping: batería y (futuro) gestión de frecuencia de CPU.
 * Batería: módulo divisor 30 k / 7,5 k siempre conectado, señal en GPIO32 (sin habilitación;
 * decisión del 26-10-2026). En V5 lo lee lib/bateria desde src/portatil_v5.
 * Compilar con -D MEDIR_BATERIA cuando el divisor exista; si no, se informa
 * "sin medición" (soc = 255). */
void energia_iniciar(void);
