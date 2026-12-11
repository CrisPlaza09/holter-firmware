#pragma once
/* alarmas.h — Lógica de alarmas (ALM-1 a ALM-5, ARQUITECTURA §8). Módulo puro.
 *
 * Conjunto de V9 (15-11-2026; referencias: AAMI EC13, IEC 60601-2-27, IEC 60601-1-8):
 *
 *   índice              clase        prioridad  condición
 *   ALM_PAUSA           fisiológica  alta       > 3 s sin R con calidad válida
 *   ALM_FC_ALTA         fisiológica  media      FC válida > fc_max durante 3 s
 *   ALM_FC_BAJA         fisiológica  media      FC válida < fc_min durante 3 s
 *   ALM_ELECTRODO       técnica      media      calidad DESCONECTADO durante 5 s
 *   ALM_CALIDAD         técnica      baja       calidad RUIDO o SATURACION durante 15 s
 *   ALM_BATERIA         técnica      media      lib/bateria declara batería baja (5 s)
 *   ALM_CAIDA_PRESION   técnica      media      V9: una medición se abortó porque la presión cayó
 *                                              al inflar (> 20 mmHg bajo el máximo: movimiento o fuga)
 *   ALM_ALMACENAMIENTO  técnica      media      V9: microSD sin montar o con fallas de escritura (5 s)
 *   ALM_FALLA_NEUMATICA técnica      media      V12 (ALM-3): sobrepresión, falla de bomba (no llegó al
 *                                              objetivo a tiempo) o de válvula (no desinfla, o la purga
 *                                              no vacía el brazalete). Hecho puntual, como la caída; el
 *                                              código del evento dice cuál (AL_SOBREPRESION, …)
 *   ALM_BATERIA_CRITICA técnica      alta       V12 (PWR-6): batería bajo v_crítico durante 30 s, sin carga.
 *                                              Al activarse, el programa hace el apagado seguro
 *
 * Presión alta y baja (V5–V8) dejaron de ser alarmas en V9: la página las informa a partir de
 * EV_PRESION. En vivo_t van separadas: fallas = fisiológicas, fallas_tecnicas = técnicas
 * (alarmas_vivo()).
 *
 * Ciclo de vida: condición → persistencia → ACTIVA → (confirmación) → se desactiva cuando la
 * condición falta durante `histeresis_s` segundos seguidos. Cada segundo la condición de cada
 * alarma es VERDADERA, FALSA o DESCONOCIDA; desconocida congela ambos contadores. Las
 * fisiológicas son desconocidas si la calidad no es VALIDA (y FC alta/baja también si la FC es
 * inválida): un artefacto no puede ni activarlas ni apagar una que ya esté activa.
 *
 * V9, medición de presión (entrada.congelado): la bomba y las válvulas meten interferencia en el
 * ECG y en la tensión de la batería, así que mientras dura la medición (y unos segundos después)
 * las alarmas de ECG (pausa, FC alta/baja, electrodo, calidad) y la de batería son DESCONOCIDAS:
 * no se activan ni se apagan. La referencia de la pausa se mueve al final del congelamiento.
 *
 * Caída de presión: es un hecho puntual, no una condición que dure. Se activa en la evaluación
 * siguiente a alarmas_caida_presion() y queda activa durante t_aviso_caida_s segundos FUERA del
 * congelamiento (así el vibrador, que está callado durante la medición y la descarga, alcanza a
 * avisar), luego se apaga sola. Confirmarla la silencia antes. El evento queda en la microSD.
 *
 * Histéresis en valor (FC): se activa sobre fc_max y solo cuenta para apagarse bajo
 * fc_max − histeresis_fc; en la banda intermedia la alarma activa no cambia.
 *
 * Pausa: se mide desde el último R detectado o desde el último segundo con calidad no válida
 * (lo más reciente), para no declarar pausa al recuperarse la señal. Se exige además
 * `margen_decision` muestras: el QRS decide cada latido hasta ~280 ms después del R. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"

enum indice_alarma {
    ALM_PAUSA = 0, ALM_FC_ALTA, ALM_FC_BAJA, ALM_ELECTRODO, ALM_CALIDAD,
    ALM_BATERIA,                        /* V5 */
    ALM_CAIDA_PRESION, ALM_ALMACENAMIENTO,   /* V9 (reemplazan a presión alta/baja) */
    ALM_FALLA_NEUMATICA, ALM_BATERIA_CRITICA, /* V12 */
    ALM_N
};

typedef struct {
    uint16_t fc_max_x10;              /* 1200 = 120 lpm                        */
    uint16_t fc_min_x10;              /* 400  = 40 lpm                         */
    uint16_t histeresis_fc_x10;       /* 50   = 5 lpm                          */
    uint16_t pausa_muestras;          /* 750  = 3 s (= FC_RR_MAX de fc)        */
    uint16_t margen_decision;         /* 100  = 400 ms (retardo máx. del QRS)  */
    uint16_t persistencia_fc_s;       /* ALM-2: FC alta y baja                 */
    uint16_t persistencia_electrodo_s;
    uint16_t persistencia_calidad_s;
    uint16_t histeresis_s;            /* segundos sin condición para apagarse  */
    uint16_t persistencia_bateria_s;  /* V5 (lib/bateria ya promedia 20 s)     */
    uint16_t t_aviso_caida_s;         /* V9: duración del aviso de caída de presión (30 s) */
    uint16_t persistencia_almacenamiento_s;  /* V9: microSD (5 s)              */
    uint16_t t_aviso_falla_s;         /* V12: duración del aviso de falla neumática (30 s) */
    uint16_t persistencia_bateria_critica_s; /* V12: 30 s                      */
} alarmas_config_t;

/* Condición externa (batería, microSD): 0 = desconocida, valor de iniciar */
enum { ALM_EXT_DESCONOCIDA = 0, ALM_EXT_NORMAL = 1, ALM_EXT_FUERA = 2 };

/* Lo que alarmas necesita saber de cada segundo (lo arma la cadena) */
typedef struct {
    bool     fc_valida;
    uint16_t fc_x10;
    uint8_t  clase_calidad;           /* enum clase_calidad                    */
    uint32_t n_ahora;                 /* última muestra del segundo evaluado   */
    bool     hay_r;                   /* ya se detectó al menos un R           */
    uint32_t n_ultimo_r;              /* instante del último R (si hay_r)      */
    bool     congelado;               /* V9: medición de presión en curso (o recién terminada) */
} alarmas_entrada_t;

typedef struct {
    uint8_t  codigo;                  /* enum codigo_alarma (contratos.h) */
    uint8_t  clase;                   /* AL_FISIOLOGICA / AL_TECNICA      */
    uint8_t  prioridad;               /* enum prioridad_alarma            */
    bool     activa;
    bool     confirmada;
    uint16_t cont_on, cont_off;
    uint32_t id_evento;               /* id del EV_ALARMA de activación   */
    int32_t  valor;                   /* valor que la gatilló             */
} alarma_estado_t;

typedef struct {
    alarmas_config_t cfg;
    alarma_estado_t  a[ALM_N];
    uint32_t         n_ultima_invalida;  /* referencia de la pausa (ver arriba) */
    uint8_t          ext_bateria;        /* ALM_EXT_* (V5)                       */
    int32_t          valor_bateria;      /* mV                                   */
    bool             caida_pendiente;    /* V9: llegó un aborto por caída        */
    uint16_t         caida_restante_s;   /* V9: segundos de aviso que quedan     */
    uint8_t          ext_almacenamiento; /* V9: ALM_EXT_*                         */
    bool             falla_pendiente;    /* V12: llegó una falla neumática        */
    uint8_t          falla_codigo;       /* V12: AL_SOBREPRESION / AL_FALLA_BOMBA / AL_FALLA_VALVULA */
    uint16_t         falla_restante_s;
    uint8_t          ext_bateria_critica;/* V12: ALM_EXT_*                         */
    int32_t          valor_bateria_critica;
} alarmas_t;

typedef struct {
    uint8_t indice;                   /* enum indice_alarma                        */
    bool    activa;                   /* true = se activó; false = se desactivó    */
    int32_t valor;                    /* FC ×10, ms sin R, mV…                     */
} alarma_transicion_t;

alarmas_config_t alarmas_config_defecto(void);
void alarmas_iniciar(alarmas_t *al, const alarmas_config_t *cfg);

/* Evalúa un segundo. Escribe las transiciones en `out` (máx. ALM_N) y devuelve cuántas hubo. */
uint8_t alarmas_evaluar_1s(alarmas_t *al, const alarmas_entrada_t *e, alarma_transicion_t *out);

/* Registra el id del evento publicado para una activación. */
void alarmas_asignar_id(alarmas_t *al, uint8_t indice, uint32_t id_evento);

/* Marca como confirmada la alarma activa cuyo evento de activación tiene ese id. Devuelve el
 * índice, o -1 si no corresponde a una alarma activa (los id empiezan en 1: 0 nunca confirma). */
int alarmas_confirmar(alarmas_t *al, uint32_t id_evento);

/* true si hay alguna alarma activa sin confirmar / alguna activa */
bool alarmas_hay_sin_confirmar(const alarmas_t *al);
bool alarmas_hay_activa(const alarmas_t *al);

/* Índice ALM_* de la alarma activa de mayor prioridad (a igual prioridad, el menor índice), o
 * ALARMAS_SIN_PRINCIPAL. Decide la OLED, el patrón del vibrador y el aviso del dashboard. */
#define ALARMAS_SIN_PRINCIPAL 0xFF
uint8_t alarmas_principal(const alarmas_t *al);

/* V9: máscaras de vivo_t: fisiológicas (VIVO_FIS_*) y técnicas (VIVO_TEC_*) */
void alarmas_vivo(const alarmas_t *al, uint8_t *fisiologicas, uint8_t *tecnicas);

const char *alarmas_nombre(uint8_t indice);

/* V5. Condición de batería baja según lib/bateria: desconocida, normal o baja. valor en mV. */
void alarmas_fijar_bateria(alarmas_t *al, uint8_t ext, int32_t vbat_mv);

/* V9. Una medición se abortó por caída de presión al inflar (resultado con
 * codigo PRES_ERR_INFLADO_INSUFICIENTE y motivo ≠ 0). */
void alarmas_caida_presion(alarmas_t *al);

/* V9. Condición de la microSD (ALM_EXT_*); sin llamarla queda desconocida (p. ej. -D SIN_SD). */
void alarmas_fijar_almacenamiento(alarmas_t *al, uint8_t ext);

/* V9. Condición de la microSD a partir de lo que informa lib/logger, una vez por segundo:
 * FUERA si no hay tarjeta montada o si el total de errores (fallas + descartados + rechazados)
 * creció desde la llamada anterior; NORMAL si no. *errores_ant guarda el total anterior. */
uint8_t alarmas_condicion_almacenamiento(bool montada, uint32_t errores, uint32_t *errores_ant);

/* V12 (ALM-3). Falla neumática: codigo = AL_SOBREPRESION, AL_FALLA_BOMBA o AL_FALLA_VALVULA. Si ya hay
 * una activa, cambia el código del aviso solo en la próxima activación (se reinicia el plazo). */
void alarmas_falla_neumatica(alarmas_t *al, uint8_t codigo);

/* V12 (PWR-6). Condición de batería crítica (ALM_EXT_*), en mV. Desconocida durante la medición. */
void alarmas_fijar_bateria_critica(alarmas_t *al, uint8_t ext, int32_t vbat_mv);
