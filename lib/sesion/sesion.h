#pragma once
/* sesion.h — Identificador de sesión (una instalación del equipo en el paciente).
 * Etapa 25 %: aleatorio en cada arranque. Con SD: se leerá/creará en SESION.BIN. */
#include <stdint.h>

void     sesion_iniciar(void);
uint16_t sesion_id(void);
