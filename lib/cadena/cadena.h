#pragma once
/* cadena.h — Procesamiento completo del ECG y empaquetado según contratos.h (v3). Módulo puro.
 *
 * Por muestra: qrs → (latido) fc; cada candidato del detector se anota.
 * Al cerrar cada segundo: fc → calidad (y sus acciones sobre el QRS) → alarmas →
 * confirmaciones → FSM de demostración, y se entregan:
 *   - el bloque ECG del segundo (250 muestras crudas, máscara CAL_*, CRC);
 *   - el bloque DETECTOR del segundo (mismo seq): resumen (FC, calidad, estado del detector)
 *     y cada candidato con su decisión y posición;
 *   - 0, 1 o 2 bloques de EVENTOS: el bloque se cierra al llenarse (15) o si en el segundo
 *     hubo un evento urgente (alarma, confirmación, transición de la FSM, cambio de hora);
 *   - el vivo_t de telemetría y los eventos urgentes (para la característica ALARMA);
 *   - la lista de eventos generados en el segundo (para registro y pruebas).
 * Orden para enviar o guardar: EVENTOS primero, luego ECG y DETECTOR (ver contratos.h).
 *
 * Tiempo: t(n) = offset + 4·n ms. Sin hora sincronizada, offset = 0 (ms desde el encendido).
 *
 * V5: el programa principal informa, entre muestras, lo que mide fuera del ECG:
 *   cadena_fijar_bateria()      cada segundo: tensión, % y condición de batería baja
 *                               (alarma ALM_BATERIA; EV_BATERIA cuando el % cambia ≥ 5 puntos
 *                               o la tensión ≥ 100 mV, para que el reporte siga la descarga);
 *   cadena_fijar_presion_vivo() en cada dato del HX711: presión y fase de la medición (vivo_t
 *                               y estado EST_MED_PRESION de la FSM);
 *   cadena_publicar_presion()   al terminar una medición: EV_PRESION (urgente) y alarmas de
 *                               presión alta/baja si la medición es válida.
 * V6: cadena_fijar_bomba_vivo() con el duty de la bomba (V9: sin efecto; ver abajo).
 *
 * V9 (15-11-2026):
 *   - FSM del sistema = lib/estado (antes lib/fsm_demo): el modo de operación sale de la fase de
 *     la medición de presión; las alarmas ya no son un estado (aviso = estado_aviso()).
 *   - CONGELAMIENTO durante la medición de presión: desde que la fase deja de ser NINGUNA hasta
 *     `guarda_presion_s` después de que vuelve a NINGUNA (fin de la purga), la bomba y las
 *     válvulas meten interferencia. Mientras tanto: el crudo del ECG se sigue guardando (bloques
 *     con CAL_PRESION), pero el detector no se alimenta, la FC es inválida, la calidad del segundo
 *     es CALIDAD_PAUSA_PRESION y las alarmas de ECG y de batería quedan desconocidas (no cambian).
 *     Al salir, el QRS y la FC se reinician (como al reconectar un electrodo). El programa
 *     principal consulta cadena_congelado() para no promediar la batería y callar el vibrador.
 *   - Presión alta/baja ya no son alarmas: cadena_publicar_presion() solo activa la alarma de
 *     caída de presión (aborto por caída al inflar). cadena_fijar_almacenamiento(): microSD. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"
#include "qrs.h"
#include "fc.h"
#include "calidad.h"
#include "alarmas.h"
#include "bloques.h"
#include "estado.h"

#define CADENA_MAX_URGENTES        8
#define CADENA_MAX_EVT_SEG         16
#define CADENA_MAX_CONFIRMACIONES  4
#define CADENA_MAX_CANDIDATOS      (DET_ITEMS_POR_BLOQUE - 1)   /* 11 */
#define CADENA_SOC_SIN_MEDICION    255

typedef struct {
    uint16_t sesion;
    uint8_t  frontend;                 /* enum frontend (contratos.h)            */
    bool     detectar_saturacion;
    float    sat_min, sat_max;         /* en las unidades de la entrada (mV)     */
    alarmas_config_t alarmas;
    bool     esperar_listo;            /* V9: REPOSO (arranque) hasta cadena_fijar_listo(true);
                                          false (por defecto) = listo de entrada              */
    uint8_t  guarda_presion_s;         /* V9: segundos congelados tras la medición (2)          */
    /* Continuación de una sesión guardada (lib/almacen): por defecto 0, 0, 0 */
    uint32_t seq_inicial;              /* seq del primer bloque ECG y DETECTOR   */
    uint32_t seq_evt_inicial;          /* seq del primer bloque de EVENTOS       */
    uint32_t id_evento_base;           /* los id de evento parten en base + 1    */
} cadena_config_t;

typedef struct {
    const bloque_t *ecg;               /* cerrados; válidos hasta el próximo segundo */
    const bloque_t *detector;
    uint8_t         n_eventos;         /* bloques de eventos cerrados en este segundo (0–2) */
    const bloque_t *eventos[2];
    vivo_t          vivo;
    fc_resultado_t  fc;
    uint8_t         clase_calidad;
    uint8_t         estado_fsm;        /* enum estado_fsm (lib/estado)                */
    uint8_t         led;               /* led_modo_t                                  */
    uint8_t         alarma_principal;  /* índice ALM_* o ALARMAS_SIN_PRINCIPAL        */
    bool            congelado;         /* V9: hubo muestras congeladas en el segundo  */
    uint8_t         n_urgentes;
    evento_t        urgentes[CADENA_MAX_URGENTES];
    uint8_t         n_evt_seg;         /* todos los eventos generados en el segundo   */
    evento_t        evt_seg[CADENA_MAX_EVT_SEG];
} cadena_salida_t;

typedef struct {
    cadena_config_t  cfg;
    qrs_estado_t     qrs;
    fc_estado_t      fc;
    calidad_estado_t cal;
    alarmas_t        alm;
    estado_t         est;              /* V9: FSM del sistema (lib/estado)            */
    bloque_t         ecg[2], det[2];   /* doble buffer: el cerrado sigue válido un segundo */
    uint8_t          actual;
    bloque_t         evt[3];           /* abierto + hasta 2 cerrados en el mismo segundo    */
    uint8_t          evt_actual, n_evt_cerrados;
    const bloque_t  *evt_cerrados[2];
    bool             evt_urgente;      /* hubo un evento urgente desde el último cierre     */
    uint32_t         n;                /* índice de la próxima muestra           */
    uint32_t         seq_ecg, seq_evt, id_evento;
    bool             estaba_fuera, hay_r;
    uint32_t         n_ultimo_r;
    uint16_t         s_fuera, s_sat, s_art_forma;
    det_item_t       cand[CADENA_MAX_CANDIDATOS];
    uint8_t          n_cand;
    bool             cand_desborde;
    int64_t          offset_ms;
    bool             hora_sincronizada;
    uint32_t         conf_pend[CADENA_MAX_CONFIRMACIONES];
    uint8_t          conf_origen[CADENA_MAX_CONFIRMACIONES];
    uint8_t          n_conf;
    evento_t         seg_evt[CADENA_MAX_EVT_SEG];   /* acumulados del segundo en curso: */
    uint8_t          n_seg_evt;                     /* se copian a la salida al cerrarlo */
    evento_t         urg[CADENA_MAX_URGENTES];
    uint8_t          n_urg;
    uint32_t         eventos_perdidos;  /* no cupieron (bloque, urgentes o lista)  */
    uint16_t         vbat_mv;           /* V5: último valor informado               */
    uint8_t          soc;               /* CADENA_SOC_SIN_MEDICION hasta el primero */
    int16_t          soc_publicado;     /* −1: aún no se publica EV_BATERIA         */
    uint16_t         mv_publicado;
    uint16_t         presion_x10;
    uint8_t          fase_presion;      /* enum fase_presion                        */
    bool             presion_activa;    /* V9: fase ≠ NINGUNA                       */
    bool             hubo_fin_presion;
    uint32_t         n_fin_presion;     /* muestra en que la fase volvió a NINGUNA   */
    bool             estaba_congelado;
    uint16_t         s_congelado;       /* muestras congeladas en el segundo        */
    cadena_salida_t  sal;
} cadena_t;

cadena_config_t cadena_config_defecto(void);
void cadena_iniciar(cadena_t *c, const cadena_config_t *cfg);

/* Procesa una muestra. Devuelve true si con ella se cerró un segundo; en ese caso
 * *sal apunta a lo entregado (válido hasta la próxima llamada que devuelva true). */
bool cadena_muestra(cadena_t *c, float x, bool electrodo_fuera, const cadena_salida_t **sal);

/* Pide confirmar la alarma cuyo evento de activación tiene ese id. Se procesa al cerrar
 * el segundo en curso (genera EV_ACK_ALARMA si la alarma está activa). origen: libre
 * (p. ej. 1 = nodo cuidador). Devuelve false si la cola de pedidos está llena. */
bool cadena_confirmar(cadena_t *c, uint32_t id_alarma, uint8_t origen);

/* Fija la hora Unix (ms) de la próxima muestra. Genera EV_SYNC_RTC (urgente: cierra el
 * bloque de eventos al final del segundo). Si el bloque ECG en curso ya tiene muestras,
 * lo marca con CAL_RTC_AJUSTADO; si está vacío, solo corrige su t0 (y el del DETECTOR). */
void cadena_fijar_hora(cadena_t *c, uint64_t t_unix_ms);

/* V5 — ver arriba. `ext` = ALM_EXT_* (lib/alarmas): desconocida, normal o fuera (baja). */
void cadena_fijar_bateria(cadena_t *c, uint16_t vbat_mv, uint8_t soc, uint8_t ext);
void cadena_fijar_presion_vivo(cadena_t *c, uint16_t presion_x10, uint8_t fase);
/* V6: duty de la bomba. V9: SIN EFECTO (el byte de vivo_t es ahora fallas_tecnicas); se conserva
 * para que compilen los programas de V6. */
void cadena_fijar_bomba_vivo(cadena_t *c, uint8_t duty);
/* V9: arranque terminado (tara del HX711). Solo importa con cfg.esperar_listo. */
void cadena_fijar_listo(cadena_t *c, bool listo);
/* V9: true si la muestra siguiente cae en la ventana de congelamiento (ver arriba). */
bool cadena_congelado(const cadena_t *c);
/* V9: condición de la microSD (ALM_EXT_*), una vez por segundo. */
void cadena_fijar_almacenamiento(cadena_t *c, uint8_t ext);
/* V12: valores de fp_motivo_t (lib/fsm_presion) que usa cadena_publicar_presion, sin depender de
 * ese módulo (test_cadena comprueba que coinciden) */
#define CADENA_MOTIVO_SOBREPRESION   1
#define CADENA_MOTIVO_TIEMPO         2
#define CADENA_MOTIVO_TIEMPO_INFLADO 5

/* V12: condición de batería crítica (ALM_EXT_*) con su tensión, una vez por segundo. */
void cadena_fijar_bateria_critica(cadena_t *c, uint8_t ext, uint16_t vbat_mv);
/* V12 (ALM-3): falla neumática que no sale de un resultado (p. ej. la purga no vació el brazalete:
 * AL_FALLA_VALVULA). Las demás las deduce cadena_publicar_presion() del motivo del aborto. */
void cadena_falla_neumatica(cadena_t *c, uint8_t codigo_alarma);
/* V12: apagado seguro: la FSM pasa a EST_APAGADO_SEGURO al cerrar el segundo. */
void cadena_fijar_apagado(cadena_t *c);
/* Publica el resultado (EV_PRESION, urgente). Devuelve el id del evento.
 * V12, alarmas por el motivo del aborto: caída al inflar → ALM_CAIDA_PRESION; sobrepresión →
 * falla neumática AL_SOBREPRESION; sin llegar al objetivo a tiempo → AL_FALLA_BOMBA; tiempo total
 * de la medición (no desinfla) → AL_FALLA_VALVULA. */
uint32_t cadena_publicar_presion(cadena_t *c, const resultado_presion_t *r);

/* Hora (ms) de la muestra n según el reloj vigente */
uint64_t cadena_tiempo_ms(const cadena_t *c, uint32_t n);
