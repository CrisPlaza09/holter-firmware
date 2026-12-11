#pragma once
/* fsm_presion.h — Fases de una medición de presión (PRE). Módulo puro.
 *
 * V6: dos modos, según config.inicio_por_comando.
 *   - Manual (V5, false): la medición empieza sola cuando la pera sube la presión sobre
 *     p_inicio (diagrama de abajo).
 *   - Automático (V6, true): la medición empieza solo con fsm_presion_comenzar() (pedido del
 *     nodo cuidador); el inflado lo hace la bomba con el PI (lib/inflado_pi, lib/neumatica),
 *     que corta en p_objetivo (180 mmHg). Además, t_max_inflado_ms aborta por TIEMPO si no se
 *     llega al objetivo (bomba sin fuerza o fuga: PRES_ERR_TIMEOUT_INFLADO). El resto de la
 *     FSM es el mismo: DESINFLANDO 3 mmHg bajo el máximo, LISTA bajo p_fin (30 mmHg).
 *   fsm_presion_config_auto() da la configuración del modo automático.
 *
 * Recibe una muestra de presión ya filtrada (sin lecturas corruptas) por cada dato del HX711 y
 * decide en qué parte de la maniobra va el usuario. No guarda muestras: el llamador guarda en
 * su buffer desde el evento FP_EV_INICIO hasta FP_EV_FIN y entonces corre lib/osc.
 *
 *           p > p_inicio (n_confirmar seguidas)
 *   REPOSO ─────────────────────────────────────► INFLANDO ──(p ≥ p_objetivo)──► [objetivo]
 *     ▲                                              │                              │
 *     │                         p < p_max − caida_abandono                 p < p_max − caida_pico
 *     │                         (antes del objetivo)                                ▼
 *     │                                              ▼                         DESINFLANDO
 *     │                                          ABORTADA                           │ p < p_fin
 *     │                                              │                              ▼
 *     └──────────── p < p_rearme ────────────────────┴──────────────────────────  LISTA
 *
 *   En INFLANDO o DESINFLANDO: p > p_sobre o saturado → ABORTADA (sobrepresión);
 *   t − t_inicio > t_max_ms → ABORTADA (tiempo). La sobrepresión también aborta desde REPOSO.
 *
 * Por qué cada umbral (valores por defecto en fsm_presion_config_defecto):
 *   p_inicio 20 mmHg: muy por encima del ruido (~0,01 mmHg) y de la deriva de la tara.
 *   p_objetivo 160: hay que partir sobre la PAS, porque la PAS se lee en el flanco alto de la
 *     envolvente (si no, osc da OSC_ERR_SIN_CRUCE_PAS). Con 180, la captura real brazo2
 *     (máximo 161 mmHg, resultado válido 126/83 en v4) se habría abortado. Decisión del grupo
 *     (25-10-2026). Si alguien tiene una PAS cercana a 160, osc lo detecta como sin_cruce_pas
 *     y hay que repetir inflando más.
 *   caida_pico 3 mmHg: separa "dejó de inflar" del ruido de la pera; solo cambia lo que se
 *     muestra: el segmento a analizar lo vuelve a buscar osc_buscar_desinflado.
 *   caida_abandono 20 mmHg: entre dos apretones de la pera la purga baja unos mmHg; 20 mmHg
 *     bajo el máximo, sin haber llegado al objetivo, es que el usuario soltó (PROVISIONAL).
 *   p_fin 30: igual que el banco v4 (osc_buscar_desinflado(..., 30)), bajo cualquier PAD.
 *   p_rearme 10: después de terminar, el brazalete todavía puede estar sobre p_inicio; sin
 *     esta histéresis se dispararía una medición nueva de inmediato.
 *   p_sobre 250: la saturación del HX711 está en ~267 mmHg con la tara del 21-10-2026.
 *   t_max_ms 180 000: 4000 muestras a 11,5 Hz son 348 s; 180 s deja margen y limita el tiempo
 *     con el brazalete apretado. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"
#include "osc.h"

typedef enum {
    FP_REPOSO = 0, FP_INFLANDO, FP_DESINFLANDO, FP_LISTA, FP_ABORTADA
} fp_estado_t;

/* Causa de un aborto. Va en resultado_presion_t.motivo (V7): no renumerar. */
typedef enum {
    FP_MOTIVO_NINGUNO = 0,
    FP_MOTIVO_SOBREPRESION,         /* p > p_sobre o HX711 saturado                     */
    FP_MOTIVO_TIEMPO,               /* la medición completa pasó t_max_ms               */
    FP_MOTIVO_INFLADO_INSUFICIENTE, /* cayó caida_abandono bajo el máximo sin objetivo  */
    FP_MOTIVO_EXTERNO,              /* el llamador abortó sin decir por qué (V5/V6)     */
    FP_MOTIVO_TIEMPO_INFLADO,       /* V7: no llegó al objetivo en t_max_inflado_ms     */
    FP_MOTIVO_COMANDO,              /* V7: pedido (botón del cuidador o 'a' por serie)  */
    FP_MOTIVO_SIN_LECTURAS,         /* V7: el HX711 dejó de entregar datos (neumatica)  */
    FP_MOTIVO_BUFFER_LLENO,         /* V7: se llenó el buffer de la medición            */
    FP_MOTIVO_BATERIA_BAJA,         /* V12: no se mide con batería baja (se informa como
                                       resultado sin medición)                          */
    FP_MOTIVO_APAGADO               /* V12: apagado seguro por batería crítica          */
} fp_motivo_t;

typedef enum {
    FP_EV_NINGUNO = 0,
    FP_EV_INICIO,      /* empezar a guardar: esta muestra ya es parte de la medición   */
    FP_EV_OBJETIVO,    /* se alcanzó p_objetivo: ya se puede dejar de inflar          */
    FP_EV_DESINFLADO,  /* empezó a bajar desde el máximo                              */
    FP_EV_FIN,         /* p < p_fin: guardar esta muestra y analizar                  */
    FP_EV_ABORTO,      /* descartar lo guardado; ver motivo                           */
    FP_EV_REARME       /* volvió a REPOSO                                             */
} fp_evento_t;

typedef struct {
    float    p_inicio, p_objetivo, p_fin, p_rearme, p_sobre;
    float    caida_pico, caida_abandono;
    uint32_t t_max_ms;
    uint8_t  n_confirmar;
    bool     inicio_por_comando; /* V6: true = automático (no arranca por umbral)       */
    uint32_t t_max_inflado_ms;   /* V6: 0 = sin límite; si no, aborta por TIEMPO si no
                                    se llega a p_objetivo en ese tiempo                   */
} fsm_presion_config_t;

typedef struct {
    fsm_presion_config_t c;
    fp_estado_t estado;
    fp_motivo_t motivo;          /* del último aborto                            */
    fp_estado_t estado_al_abortar; /* V7: en qué estado estaba (para depurar)     */
    float       p_al_abortar;    /* V7: última presión vista por la FSM          */
    uint32_t    t_al_abortar_ms; /* V7                                            */
    float       p_ultima;        /* V7: última presión recibida                  */
    uint32_t    t_ultima_ms;
    bool        objetivo;        /* se alcanzó p_objetivo en esta medición       */
    float       p_max;
    uint32_t    t_inicio_ms;
    uint8_t     n_sobre;         /* muestras seguidas sobre p_inicio en REPOSO   */
} fsm_presion_t;

fsm_presion_config_t fsm_presion_config_defecto(void);   /* manual, objetivo 160 (V5)      */
fsm_presion_config_t fsm_presion_config_auto(void);      /* automático, objetivo fijo 160 (V8.2) */
void fsm_presion_iniciar(fsm_presion_t *f, const fsm_presion_config_t *c);

/* V6: empieza una medición por comando. Solo desde REPOSO (con p < p_inicio: el brazalete
 * ya descargado). Devuelve FP_EV_INICIO, o FP_EV_NINGUNO si no se puede empezar. */
fp_evento_t fsm_presion_comenzar(fsm_presion_t *f, float p_mmhg, uint32_t t_ms);

/* Una muestra. `saturado` = el crudo del HX711 está en el límite del rango. */
fp_evento_t fsm_presion_paso(fsm_presion_t *f, float p_mmhg, bool saturado, uint32_t t_ms);

/* Aborto pedido por el llamador (buffer lleno, comando). Devuelve FP_EV_ABORTO si había una
 * medición en curso, FP_EV_NINGUNO si no. */
fp_evento_t fsm_presion_abortar(fsm_presion_t *f, fp_motivo_t motivo);

/* En medición (hay que guardar las muestras). */
bool fsm_presion_midiendo(const fsm_presion_t *f);

/* enum fase_presion (contratos.h) para vivo_t: inflando / desinflando / ninguna. */
uint8_t fsm_presion_fase(const fsm_presion_t *f);

/* Traducción al contrato (EV_PRESION).
 *   Medición analizada: osc_a_resultado_presion y, además, OSC_ERR_SIN_CRUCE_PAS pasa a
 *   PRES_ERR_INFLADO_INSUFICIENTE (la envolvente no bajó arriba: no se infló sobre la PAS).
 *   Medición abortada: sobrepresión → PRES_ERR_SOBREPRESION, tiempo → PRES_ERR_TIMEOUT_INFLADO,
 *   inflado insuficiente → PRES_ERR_INFLADO_INSUFICIENTE, externo → PRES_ABORTADA.
 * seq_bloque_ini y cal_version los completa el llamador. */
void fsm_presion_resultado_osc(const osc_resultado_t *r, float fc_lpm, resultado_presion_t *out);
void fsm_presion_resultado_aborto(fp_motivo_t m, float fc_lpm, resultado_presion_t *out);

const char *fsm_presion_estado_nombre(fp_estado_t e);
const char *fsm_presion_motivo_nombre(fp_motivo_t m);
/* V7: explicación corta para personas (serie y dashboard) */
const char *fsm_presion_motivo_texto(fp_motivo_t m);
