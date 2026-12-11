#pragma once
/* agenda_pa.h — Medición automática de la presión (V12, 04-12-2026). Módulo puro.
 *
 * Regla (decisión del grupo, 04-12-2026):
 *   1. Al encender, la agenda está DESARMADA: el equipo no mide solo. La primera medición se pide a
 *      mano (botón "Medir presión" de la página del cuidador, o 'p' por serie).
 *   2. Desde que empieza esa medición, el equipo mide solo cada `intervalo_ms` (1 h).
 *   3. Cualquier medición pedida a mano, en cualquier momento, reinicia la cuenta desde que empieza.
 *
 * Casos borde (propuestos el 04-12-2026, ajustables):
 *   - Una medición AUTOMÁTICA que termina sin resultado (aborto por movimiento, caída, falla) se
 *     reintenta una vez a los `reintento_ms` (5 min). Si vuelve a fallar, espera la hora siguiente
 *     (contada desde el primer intento). Una manual fallida no se reintenta: la persona la repite.
 *   - Si toca medir con batería baja, la medición se SALTA (la bomba es la carga mayor y el riel de
 *     6 V no alcanza) y la cuenta sigue desde ese instante.
 *   - Si toca medir mientras ya hay una medición (p. ej. una manual en curso), se espera.
 *   - Tras un reinicio del equipo la agenda vuelve a estar desarmada (regla 1).
 *
 * Uso, una vez por segundo y en cada inicio y fin de medición:
 *     agenda_pa_paso() → AGENDA_MEDIR: el programa intenta empezar; si empieza, agenda_pa_inicio(AUTO),
 *                        si no puede (sensor deshabilitado…), agenda_pa_saltar().
 *                      → AGENDA_SALTAR_BATERIA: ya quedó registrado; el programa lo informa.
 *     agenda_pa_inicio(MANUAL) al empezar una medición pedida a mano; agenda_pa_fin() al terminar. */
#include <stdint.h>
#include <stdbool.h>

#define AGENDA_SIN_PROXIMA 0xFFFFFFFFu

typedef enum { AGENDA_MANUAL = 0, AGENDA_AUTO = 1 } agenda_origen_t;
typedef enum { AGENDA_NADA = 0, AGENDA_MEDIR, AGENDA_SALTAR_BATERIA } agenda_accion_t;

typedef struct {
    uint32_t intervalo_ms;      /* 3 600 000 (1 h)          */
    uint32_t reintento_ms;      /* 300 000 (5 min)          */
    uint8_t  max_reintentos;    /* 1                        */
} agenda_pa_config_t;

typedef struct {
    agenda_pa_config_t c;
    bool     armada;            /* ya hubo una medición manual                              */
    uint32_t t_ref_ms;          /* inicio de la última medición (o de la que se saltó)      */
    bool     ultima_auto;       /* la última que empezó fue automática                      */
    bool     reintento;         /* hay un reintento pendiente                               */
    uint32_t t_reintento_ms;
    uint8_t  reintentos;        /* reintentos usados desde el último intento programado     */
    uint32_t n_manual, n_auto, n_reintentos, n_saltadas;   /* estadística                  */
} agenda_pa_t;

agenda_pa_config_t agenda_pa_config_defecto(void);
void agenda_pa_iniciar(agenda_pa_t *a, const agenda_pa_config_t *c);

/* Una vez por segundo. midiendo: hay una medición en curso (o purgando). */
agenda_accion_t agenda_pa_paso(agenda_pa_t *a, uint32_t t_ms, bool midiendo, bool bateria_baja);

void agenda_pa_inicio(agenda_pa_t *a, uint32_t t_ms, agenda_origen_t origen);
void agenda_pa_fin(agenda_pa_t *a, uint32_t t_ms, bool con_resultado);
void agenda_pa_saltar(agenda_pa_t *a, uint32_t t_ms);

/* ms hasta la próxima automática (0 = ya toca), o AGENDA_SIN_PROXIMA si está desarmada. */
uint32_t agenda_pa_restante_ms(const agenda_pa_t *a, uint32_t t_ms);
