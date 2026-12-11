#pragma once
/* estado.h — FSM del sistema de la portátil (V9, 15-11-2026). Módulo puro. Reemplaza a
 * lib/fsm_demo (25 %), que mezclaba en una sola variable el modo de operación y las alarmas.
 *
 * Dos cosas separadas:
 *   1. MODO de operación (esta FSM, vivo_t.estado_fsm, EV_TRANSICION_FSM):
 *
 *        REPOSO ──(tara lista)──► ADQ_ECG ──(empieza una medición)──► MED_PRESION
 *        (arranque)                  ▲                                   │ p < 30 o aborto
 *                                    │                                   ▼
 *                                    └──────(p < 5 mmHg o 30 s)──── DESCARGA_BRAZALETE
 *
 *      El modo sale directamente de la fase de la medición (vivo_t.fase_presion):
 *        NINGUNA → ADQ_ECG;  INFLANDO, DESINFLANDO, ANALIZANDO → MED_PRESION;  PURGANDO → DESCARGA.
 *      V12: EST_APAGADO_SEGURO con estado_fijar_apagado() (batería crítica): desde cualquier modo,
 *      sin salida (después el equipo duerme). EST_FALLA sigue sin uso. EST_ALARMA ya no se emite.
 *   2. AVISO (estado_aviso()): depende solo de las alarmas, no del modo.
 *        sin alarmas activas                → LED_APAGADO
 *        alguna activa sin confirmar        → LED_PARPADEO (vibrador, OLED "sin confirmar")
 *        todas las activas confirmadas      → LED_FIJO     (silencio; OLED "confirmada")
 *      Que el vibrador se calle durante la medición lo decide lib/vibrador (congelado).
 *
 * Arranque (REPOSO): hasta que el llamador diga que está listo (tara del HX711). Sin presión
 * (o en las pruebas) se declara listo de entrada y REPOSO dura el primer segundo, como antes.
 *
 * Cada transición se informa para registrarla como EV_TRANSICION_FSM con una causa EST_CAUSA_*. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"
#include "alarmas.h"

#define EST_CAUSA_INICIO          0xFF   /* REPOSO → ADQ_ECG (arranque terminado)          */
#define EST_CAUSA_INICIO_PRESION  0xFD   /* ADQ_ECG → MED_PRESION                           */
#define EST_CAUSA_FIN_PRESION     0xFC   /* DESCARGA (o MED_PRESION) → ADQ_ECG              */
#define EST_CAUSA_DESCARGA        0xFB   /* MED_PRESION → DESCARGA_BRAZALETE (fin o aborto) */
#define EST_CAUSA_APAGADO         0xFA   /* V12: cualquiera → APAGADO_SEGURO (batería crítica) */

/* Nombres de v3–V8 que siguen usando los programas */
typedef enum { LED_APAGADO = 0, LED_FIJO = 1, LED_PARPADEO = 2 } led_modo_t;
#define FSM_SIN_PRINCIPAL ALARMAS_SIN_PRINCIPAL

typedef struct {
    uint8_t estado;                   /* enum estado_fsm (contratos.h)          */
    bool    listo;                    /* arranque terminado (tara del HX711)    */
    uint8_t fase;                     /* enum fase_presion (vivo_t)             */
    bool    apagando;                 /* V12: apagado seguro en curso (no se sale) */
} estado_t;

typedef struct {
    uint8_t desde, hacia, causa;
} estado_transicion_t;

void estado_iniciar(estado_t *e);
void estado_fijar_listo(estado_t *e, bool listo);
void estado_fijar_fase(estado_t *e, uint8_t fase_presion);
/* V12 (PWR-6, EMB-5): entra a EST_APAGADO_SEGURO en la próxima actualización y no sale más. */
void estado_fijar_apagado(estado_t *e);

/* Una vez por segundo. Devuelve true si hubo transición y la describe en *t. */
bool estado_actualizar(estado_t *e, estado_transicion_t *t);

/* Modo de aviso según las alarmas (ver arriba) */
led_modo_t estado_aviso(const alarmas_t *al);

const char *estado_nombre(uint8_t estado);
