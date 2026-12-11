#pragma once
/* reloj_cuidador.h — Hora del nodo cuidador. Sin internet (modo punto de
 * acceso) la hora la entrega el navegador al conectarse a la página. */
#include <stdint.h>
#include <stdbool.h>

void     reloj_cuidador_ajustar(uint64_t t_unix_ms);
uint64_t reloj_cuidador_ahora_ms(void);
bool     reloj_cuidador_sincronizado(void);
