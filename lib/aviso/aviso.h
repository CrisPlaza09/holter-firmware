#pragma once
/* aviso.h — LED de alarma de la portátil (V12, 04-12-2026). Módulo puro. Reemplaza a lib/vibrador
 * (el motor vibrador se cambió por un LED en el mismo GPIO; decisión del grupo, 04-12-2026).
 *
 * El LED PARPADEA mientras haya alguna alarma activa SIN confirmar (estado_aviso() = LED_PARPADEO) y
 * se apaga cuando todas se desactivan o se confirman. Patrón "pip – nada – pip" repetido:
 *
 *     encendido on_ms (150) · apagado off_ms (150) · encendido on_ms (150) · apagado hasta periodo_ms (2000)
 *
 * Los tiempos son una decisión de diseño ajustable (ESTIMACIÓN de lo que se nota sin molestar).
 *
 * A diferencia del vibrador (V9), el LED NO se calla durante la medición de presión: la vibración
 * movía el brazo y el motor compartía la alimentación con la bomba; un LED no hace ninguna de las dos
 * cosas. Las alarmas de ECG siguen congeladas durante la medición (lib/alarmas), así que en esa
 * ventana solo pueden parpadear las que ya estaban activas o las técnicas de presión y microSD. */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint16_t on_ms, off_ms;        /* 150, 150 */
    uint16_t periodo_ms;           /* 2000     */
} aviso_config_t;

aviso_config_t aviso_config_defecto(void);

/* modo: led_modo_t de lib/estado (LED_APAGADO, LED_FIJO = todas confirmadas, LED_PARPADEO).
 * t_ms: reloj monótono (millis). Devuelve si el LED va encendido. */
bool aviso_encendido(const aviso_config_t *c, uint8_t modo, uint32_t t_ms);
