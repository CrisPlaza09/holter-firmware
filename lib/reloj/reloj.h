#pragma once
/* reloj.h — Hora Unix en milisegundos (ARQUITECTURA §5).
 * Etapa 25 %: temporizador interno (esp_timer) + corrección enviada por el nodo
 * cuidador (OP_SET_HORA, que a su vez la toma del navegador).
 * Diseño final: DS3231 + pulso SQW como referencia. */
#include <stdint.h>
#include <stdbool.h>

void     reloj_iniciar(void);
uint64_t reloj_ahora_ms(void);            /* hora Unix (ms) si está sincronizado; si no, ms desde el arranque */
void     reloj_ajustar(uint64_t t_unix_ms); /* devuelve la corrección aplicada vía reloj_ultimo_delta_ms() */
bool     reloj_sincronizado(void);
int32_t  reloj_ultimo_delta_ms(void);
uint32_t reloj_cuenta_ajustes(void);      /* para marcar CAL_RTC_AJUSTADO */
