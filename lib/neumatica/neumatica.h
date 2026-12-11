#pragma once
/* neumatica.h — Bomba y válvulas durante una medición automática (PRE, V6). Módulo puro: decide
 * el duty de la bomba y el nivel de los pines de las dos solenoides; el programa principal solo
 * los escribe en GPIO14 (LEDC), GPIO13 y GPIO26.
 *
 * Circuito neumático (informe de avance 60 %, aclarado el 10-11-2026):
 *
 *   bomba ──┬── brazalete
 *           ├── sensor (HX711)
 *           ├── solenoide de PURGA RÁPIDA (NA) ──────────────── aire
 *           └── solenoide de BLOQUEO (NA) ── "pitutito" (válvula mecánica) ── aire
 *
 *   Las dos solenoides son normalmente abiertas: energizada = cerrada. Sin energía (reposo, reset,
 *   corte) el brazalete se descarga por las dos.
 *   El pitutito fuga en proporción a la presión (τ ≈ 28 s, MEDIDO en brazo1/brazo2). Si quedara
 *   conectado mientras se infla, la bomba a fondo se estanca cerca de 120 mmHg (caudal = fuga): por
 *   eso la solenoide de bloqueo lo aísla durante el inflado y lo conecta al empezar el desinflado.
 *
 * Inflado (decisión del 10-11-2026): la bomba va A FONDO hasta el objetivo y se apaga; el PWM no
 * aporta, porque el desinflado lo hace el pitutito con la bomba apagada. El PI de lib/inflado_pi
 * queda disponible con -D INFLADO_PI (config.usar_pi) para inflar con una rampa controlada.
 *
 * Secuencia (la marca lib/fsm_presion en modo automático; este módulo la mira):
 *
 *   fase          bomba        bloqueo (GPIO26)        purga rápida (GPIO13)
 *   REPOSO        0            sin energía (abierta)    sin energía (abierta)
 *   INFLANDO      a fondo      energizada (cerrada)     energizada (cerrada)
 *   DESINFLANDO   0            sin energía: el pitutito energizada (cerrada)
 *                              desinfla lento
 *   PURGANDO      0            sin energía              sin energía: vacía el brazalete
 *   DESINFLANDO empieza en el objetivo (160 mmHg, fijo desde V8.2) y PURGANDO al bajar de 30 mmHg o ante cualquier
 *   aborto (comando, sobrepresión, tiempo, sin lecturas). PURGANDO termina bajo p_fin_purga (5 mmHg)
 *   o tras t_max_purga_ms.
 *
 * Protecciones propias, aparte de las de la FSM (que aborta por sobrepresión y tiempos):
 *   - bomba apagada si p ≥ p_objetivo o p ≥ p_sobre, aunque la FSM no lo haya visto aún;
 *   - sin lecturas del HX711 por t_dato_max_ms (500 ms; llega una cada ~87 ms): bomba en PAUSA
 *     (sin presión conocida no se infla); si siguen faltando por t_dato_aborto_ms (3 s; V7), se
 *     pide abortar. Con t_dato_aborto_ms = 0 (-D SIN_ABORTO_SIN_LECTURAS) no se aborta nunca por
 *     esto: la bomba solo espera, y los tiempos máximos de la FSM siguen protegiendo;
 *   - la bomba solo funciona inflando antes del objetivo, nunca en el desinflado que analiza
 *     lib/osc (su vibración contaminaría las oscilaciones).
 *
 * Sin la solenoide de bloqueo instalada (-D SIN_BLOQUEO, o config.usar_bloqueo = false), el pin no
 * se energiza nunca: el pitutito queda conectado también al inflar (como en V5).
 *
 * Mantener (calibración del sensor contra el manómetro, prueba_inflado_v6 'k'): con mantener =
 * true, al llegar al objetivo la bomba se apaga pero las dos solenoides siguen cerradas; la
 * presión queda quieta hasta que se aborta (o la FSM llega a su tiempo máximo) y se purga.
 *
 * Lazo abierto (identificación de la planta, tools/sintonizar_pi.py): con u_lazo_abierto en [0, 1]
 * la bomba va a ese duty fijo (sin compensar la zona muerta) en vez del PI. */
#include <stdint.h>
#include <stdbool.h>
#include "fsm_presion.h"
#include "inflado_pi.h"

typedef enum { NEU_REPOSO = 0, NEU_INFLANDO, NEU_DESINFLANDO, NEU_PURGANDO } neu_fase_t;
typedef enum { NEU_FALLA_NINGUNA = 0, NEU_FALLA_SIN_DATO } neu_falla_t;

typedef struct {
    float    p_sobre;            /* mmHg: bomba apagada sobre esto, siempre (250)         */
    uint32_t t_dato_max_ms;      /* 500: bomba en pausa sin lecturas                       */
    uint32_t t_dato_aborto_ms;   /* V7: 3000: aborto sin lecturas (0 = nunca)              */
    float    p_fin_purga;        /* 5 mmHg: fin de PURGANDO                               */
    uint32_t t_max_purga_ms;     /* 30 s: fin de PURGANDO aunque no se vea la presión     */
    bool     usar_bloqueo;       /* hay solenoide antes del pitutito (por defecto sí)     */
    bool     usar_pi;            /* false (por defecto): bomba a fondo; true: PI          */
    bool     mantener;           /* calibración: al llegar al objetivo NO se conecta el
                                    pitutito; la presión queda fija hasta abortar         */
    float    u_lazo_abierto;     /* < 0: PI; 0–1: duty fijo (identificación)              */
    inflado_pi_config_t pi;
} neumatica_config_t;

typedef struct {
    uint8_t     duty;            /* PWM de la bomba (0–255)                               */
    bool        purga;           /* pin de la purga rápida (true = energizada = cerrada)  */
    bool        bloqueo;         /* pin del bloqueo del pitutito (true = cerrada)         */
    neu_fase_t  fase;
    bool        cambio_fase;     /* la fase cambió en este tick                           */
    bool        pedir_aborto;    /* abortar la medición (falla)                           */
    bool        pausa_empieza;   /* V7: dejó de haber lecturas (bomba en pausa)           */
    bool        pausa_termina;   /* V7: volvieron las lecturas                            */
    uint32_t    pausa_ms;        /* V7: duración del hueco (en pausa_termina)             */
    neu_falla_t falla;
    bool        purga_incompleta;/* V12: PURGANDO terminó por tiempo con la presión aún sobre
                                    p_fin_purga: falla de válvula (ALM-3). Una vez por purga.  */
    float       p_purga;         /* V12: presión al terminar esa purga                     */
} neu_salida_t;

typedef struct {
    neumatica_config_t c;
    inflado_pi_t pi;
    neu_fase_t   fase;
    bool         midiendo_ant;
    bool         hay_dato;
    float        p;
    uint32_t     t_dato_ms;
    uint32_t     t_purga_ms;
    uint32_t     t_inflado_ms;   /* inicio del inflado (para informar la duración)        */
    float        u;              /* salida del PI (o el duty fijo) en la última lectura   */
    bool         en_pausa;       /* V7 */
    uint32_t     t_pausa_ms;
} neumatica_t;

neumatica_config_t neumatica_config_defecto(void);
void neumatica_iniciar(neumatica_t *n, const neumatica_config_t *c);

/* Cada lectura válida del HX711 (mmHg, tarada). Corre el PI si se está inflando con usar_pi. */
void neumatica_muestra(neumatica_t *n, const fsm_presion_t *f, float p_mmhg, uint32_t t_ms);

/* Cada tick del lazo (250 Hz), después de procesar la lectura y los comandos. */
void neumatica_tick(neumatica_t *n, const fsm_presion_t *f, uint32_t t_ms, neu_salida_t *s);

const char *neumatica_fase_nombre(neu_fase_t f);
