#pragma once
/* medicion_pa.h — Medición de presión con inflado manual, de la lectura cruda del HX711 al
 * resultado del contrato (PRE, V5). Módulo puro: lo usan src/portatil_v5 (en el lazo de 250 Hz
 * y en t_bp), tools/probar_pagina/simular_cuidador y test_medicion_pa.
 *
 *   crudo HX711 ─► descarta las 2 primeras (canal A al encender) ─► tara (20 lecturas)
 *               (V7: también la primera tras un hueco > 300 ms: si el HX711 se reinició, esa
 *                lectura es del canal A con ganancia 128 y no tiene sentido)
 *               ─► mmHg = (crudo − tara) / k ─► descarta lecturas corruptas (salto > 15 mmHg
 *                  que no se repite 3 veces, como holter v4) ─► lib/fsm_presion
 *               ─► entre FP_EV_INICIO y FP_EV_FIN: buffer para osc (redondeado a 0,001 mmHg)
 *                  y bloques FLUJO_PRESION (mmHg × 1000, las mismas muestras)
 *   FP_EV_FIN   ─► salida.analizar: el llamador corre medicion_pa_analizar (7,8 ms en la
 *                  ESP32, MEDIDO en v4: fuera del lazo de 250 Hz)
 *   FP_EV_ABORTO ─► salida.hay_resultado con el código del aborto
 *
 * Mientras se analiza (analizando = true) no empieza otra medición: el buffer está en uso.
 * El llamador entrega los buffers (estáticos: 2 × 4 B × buf_max).
 *
 * V6, inflado automático: con config.fsm = fsm_presion_config_auto() la medición no empieza
 * por umbral sino con medicion_pa_comenzar() (pedido del nodo cuidador). Este módulo no maneja
 * la bomba ni la válvula: eso es lib/neumatica, que mira el estado de la FSM (m->fsm). */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"
#include "bloques.h"
#include "fsm_presion.h"
#include "osc.h"

typedef struct {
    float   k_cuentas;           /* cuentas/mmHg (−29 590, calibración del 21-10-2026)  */
    float   salto_max_mmhg;      /* 15 */
    uint8_t n_tara;              /* 20 lecturas */
    uint8_t n_descartar_inicio;  /* 2: la primera lectura solo pasa del canal A al B   */
    uint8_t cal_version;         /* va en el bloque y en el resultado                  */
    fsm_presion_config_t fsm;
} medicion_pa_config_t;

typedef struct {
    fp_evento_t evento;          /* de fsm_presion en esta muestra (o FP_EV_NINGUNO)    */
    bool     muestra_valida;     /* pasó tara y filtro: hay presión nueva               */
    bool     descartada;         /* lectura corrupta                                    */
    bool     tara_lista;         /* se completó la tara en esta muestra                 */
    const bloque_t *bloque;      /* FLUJO_PRESION que se cerró en esta muestra, o NULL  */
    bool     analizar;           /* terminó el desinflado: llamar a medicion_pa_analizar */
    bool     hay_resultado;      /* aborto: `resultado` listo para EV_PRESION           */
    resultado_presion_t resultado;
    uint16_t presion_x10;        /* para vivo_t                                         */
    uint8_t  fase;               /* enum fase_presion, para vivo_t                      */
} medicion_pa_salida_t;

typedef struct {
    medicion_pa_config_t c;
    fsm_presion_t fsm;
    float   *buf_p, *buf_o;
    uint16_t buf_max, n_buf;
    uint32_t hist_dt[256];       /* intervalos (ms) entre muestras, para la fs (mediana)  */
    uint32_t t0_ms, t_ant_ms;
    double   offset, suma_tara;
    bool     tarado;
    uint8_t  n_descartar, n_tara;
    float    p_ant, p_actual;
    int      seguidas;
    uint32_t descartadas;
    uint32_t t_ultima_lectura_ms;   /* V7: cualquier lectura del HX711, válida o no      */
    uint32_t reinicios_hx;          /* V7: huecos > 300 ms (el HX711 se reinició)        */
    bool     analizando;
    bloque_t pres;
    bool     pres_abierto;
    uint32_t pres_t_primera, pres_t_ultima;
    uint32_t seq_pre, seq_pre_ini;
    uint16_t sesion;
    uint16_t n_medicion;
} medicion_pa_t;

medicion_pa_config_t medicion_pa_config_defecto(void);   /* manual (V5)                  */
medicion_pa_config_t medicion_pa_config_auto(void);      /* inflado automático (V6)      */

/* V6: resultado de medicion_pa_comenzar */
typedef enum {
    MPA_INICIO_OK = 0,
    MPA_INICIO_MODO_MANUAL,       /* la FSM no está en modo automático                    */
    MPA_INICIO_SIN_TARA,          /* tara en curso o sin lecturas del HX711               */
    MPA_INICIO_OCUPADO,           /* midiendo, analizando o sin rearmar (p > p_rearme)    */
    MPA_INICIO_BRAZALETE_CON_AIRE /* p ≥ p_inicio: el brazalete no está descargado        */
} mpa_inicio_t;

void medicion_pa_iniciar(medicion_pa_t *m, const medicion_pa_config_t *c, float *buf_p, float *buf_o,
                         uint16_t buf_max, uint32_t seq_pre_inicial, uint16_t sesion);

/* Una lectura del HX711. t_ms: reloj monótono (millis); t_unix_ms: hora de la cadena (para el
 * t0 de los bloques). fc_lpm: FC válida reciente (0 si no hay), para un resultado de aborto. */
void medicion_pa_muestra(medicion_pa_t *m, int32_t crudo, uint32_t t_ms, uint64_t t_unix_ms, float fc_lpm,
                         medicion_pa_salida_t *s);

/* Análisis del desinflado guardado (en t_bp). Llena el resultado del contrato y, si r no es
 * NULL, el detalle de osc; fs_out (si no es NULL) recibe la fs usada. Libera el buffer. */
void medicion_pa_analizar(medicion_pa_t *m, osc_trabajo_t *w, float fc_lpm, resultado_presion_t *out,
                          osc_resultado_t *r, float *fs_out, uint32_t *i0_out, uint32_t *i1_out);

/* V6: empieza una medición automática ahora (t_ms: millis). Si devuelve MPA_INICIO_OK, `s`
 * trae FP_EV_INICIO para que el llamador lo atienda como cualquier evento de la FSM. */
mpa_inicio_t medicion_pa_comenzar(medicion_pa_t *m, uint32_t t_ms, medicion_pa_salida_t *s);
const char *medicion_pa_inicio_nombre(mpa_inicio_t r);

/* Tara nueva (manguera DESCONECTADA). false si hay una medición en curso. */
bool medicion_pa_tara(medicion_pa_t *m);

/* Aborto pedido (comando). true y resultado en s si había una medición en curso. */
bool medicion_pa_abortar(medicion_pa_t *m, float fc_lpm, medicion_pa_salida_t *s);
/* V7: igual, con la causa (FP_MOTIVO_COMANDO, FP_MOTIVO_SIN_LECTURAS, …). */
bool medicion_pa_abortar_por(medicion_pa_t *m, fp_motivo_t motivo, float fc_lpm, medicion_pa_salida_t *s);

/* V7: una línea para depurar un aborto (llamar justo después de FP_EV_ABORTO):
 * "motivo=… (texto) | estaba=inflando | p=… mmHg (max …, objetivo …) | a los … s | lecturas: …
 *  validas, … descartadas | ultima lectura hace … ms". t_ms: millis() ahora. */
void medicion_pa_describir_aborto(const medicion_pa_t *m, uint32_t t_ms, char *buf, unsigned n);

bool medicion_pa_midiendo(const medicion_pa_t *m);
