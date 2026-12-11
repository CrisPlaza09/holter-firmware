#pragma once
/* vibrador.h — Patrón del motor vibrador de alarma (ALM, V5). Módulo puro.
 *
 * Reemplaza al LED de GPIO27. A partir del modo de lib/estado (led_modo_t), de la prioridad
 * de la alarma principal y de si hay una medición de presión en curso, entrega el duty de PWM
 * (0–255) que el programa escribe con LEDC en GPIO27 (MOSFET AO3400A, INTEGRACION_ESP32.md §5.2):
 *
 *   LED_APAGADO   → 0
 *   LED_PARPADEO  → pulsos de `on_ms` cada `periodo_ms` (300 ms cada 1 s) a `duty`
 *                   (alguna alarma activa sin confirmar)
 *   LED_FIJO      → todas confirmadas: un pulso de `on_ms` cada `recordatorio_ms`, o nada si
 *                   recordatorio_ms = 0 (por defecto: confirmar es silenciar; decisión §7.3)
 *
 * Inhibición durante la medición de presión (V9): mientras `midiendo` (la ventana de
 * congelamiento de lib/cadena: medición, descarga y 2 s de guarda) el vibrador se calla SIEMPRE.
 * La vibración mueve el brazo (artefactos en las oscilaciones) y el motor comparte la
 * alimentación con la bomba. Hasta V8 la prioridad ALTA (pausa) era una excepción; ya no: durante
 * esa ventana las alarmas de ECG están congeladas y no pueden activarse.
 *
 * duty por defecto 230/255 de 3,3 V ≈ 3,0 V medios para un motor de 3 V (ESTIMADO: ajustar
 * al motor real, §7.5). */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    uint8_t  duty;
    uint16_t on_ms, periodo_ms;
    uint32_t recordatorio_ms;      /* 0 = sin recordatorio con todo confirmado */
} vibrador_config_t;

vibrador_config_t vibrador_config_defecto(void);

/* modo: led_modo_t de lib/estado; prioridad: enum prioridad_alarma de la principal (o 0 si no
 * hay); t_ms: reloj monótono (millis). */
uint8_t vibrador_duty(const vibrador_config_t *c, uint8_t modo, uint8_t prioridad, bool midiendo, uint32_t t_ms);
