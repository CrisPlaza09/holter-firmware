#pragma once
/* ===========================================================================
 * contratos.h — Contrato de datos compartido: dispositivo portátil <-> nodo cuidador
 * Versión de formato 1 (firmware v3, sep 2026). Todo cambio de layout debe incrementar
 * FORMATO_VERSION. Cambios respecto de la versión 0:
 *   - flujo DETECTOR (3) y sus ítems det_item_t; EV_FC deja de emitirse;
 *   - EV_SYNC_RTC.delta_ms pasa de int32 a int64 (evento_t sigue midiendo 32 B);
 *   - alarma: el byte reservado pasa a ser `prioridad`; AL_PAUSA; enum prioridad_alarma;
 *   - EST_ALARMA (FSM de demostración); vivo_t.fallas = máscara por índice ALM_*;
 *   - política de cierre del bloque de eventos (al llenarse o ante un evento urgente).
 * V5 (oct 2026), SIN cambios de layout (FORMATO_VERSION sigue en 1: ningún struct cambia de
 * tamaño ni de posición de campos; solo se agregan valores de enum y se define el flujo PRESION):
 *   - FLUJO_PRESION: payload = presión en mmHg × 1000 (int32) ya calibrada, las mismas muestras
 *     que analizó lib/osc; cabecera.fs_hz = fs medida × 10 (décimas de Hz); frontend FE_HX711;
 *   - FE_HX711; PRES_ERR_INFLADO_INSUFICIENTE; OP_TARA_PRESION y OP_ABORTAR_PRESION;
 *   - vivo_t.bomba_on pasa a ser vivo_t.fase_presion (enum fase_presion), mismo byte;
 *   - vivo_t.fallas: bits 5–7 = batería baja, presión alta, presión baja (lib/alarmas);
 *   - EST_MED_PRESION se usa (lib/fsm_demo) mientras dura una medición.
 * V9 (15-11-2026), SIN cambio de layout (FORMATO_VERSION sigue en 1; cambia el significado de campos):
 *   - vivo_t.fallas = solo alarmas FISIOLÓGICAS (bit VIVO_FIS_*); vivo_t.bomba_duty pasa a ser
 *     vivo_t.fallas_tecnicas (mismo byte, bits VIVO_TEC_*): el duty era redundante (bomba a fondo:
 *     255 ⇔ inflando). Las alarmas de presión alta/baja dejan de existir (la página las informa
 *     desde EV_PRESION); se agregan AL_CAIDA_PRESION y AL_ALMACENAMIENTO;
 *   - EST_ALARMA deja de emitirse (el aviso sale de los bits de alarma, no del estado); se usan
 *     EST_DESCARGA_BRAZALETE (purga) y EST_REPOSO = arranque hasta la tara del HX711;
 *   - CALIDAD_PAUSA_PRESION y CAL_PRESION: el análisis del ECG se congela durante la medición de
 *     presión (interferencia de la bomba); el crudo se sigue guardando y enviando.
 * V7.1 (13-11-2026), sin cambio de layout: OP_FIJAR_OBJETIVO_PRESION. V8.2 (15-11-2026): obsoleto (el
 *   objetivo es fijo en 160 mmHg); se conserva el valor para no renumerar y la portátil lo ignora.
 * V7 (10-11-2026), sin cambio de layout: resultado_presion_t.reservado pasa a ser `motivo`, la
 *   causa precisa de un aborto (varias causas comparten PRES_ABORTADA o PRES_ERR_TIMEOUT_INFLADO).
 * V6 (nov 2026), tampoco cambia el layout (FORMATO_VERSION sigue en 1):
 *   - OP_INICIAR_PRESION: el nodo cuidador pide una medición con inflado automático;
 *   - FASE_PRES_PURGANDO: terminó (o se abortó) la medición y la válvula descarga el brazalete;
 *   - vivo_t.valvula_duty pasa a ser vivo_t.bomba_duty (mismo byte): duty PWM de la bomba que
 *     fija el PI de inflado (la válvula de purga es on/off y el desinflado lento es mecánico).
 *
 * Idea central: TODO dato persistente o transmitido viaja en un BLOQUE
 * (cabecera fija + payload). Hay cuatro flujos independientes, cada uno con su
 * propio correlativo `seq`. La SD, el enlace BLE y el servidor del dashboard
 * manejan exactamente la misma unidad.
 *
 * Qué se guarda y por qué (v3):
 *   ECG       crudo, 1 bloque por segundo. La señal filtrada NO se guarda: es
 *             reproducible desde el crudo con el mismo código (tools/arnes).
 *   DETECTOR  1 bloque por segundo, mismo seq que el ECG del mismo segundo: FC,
 *             calidad y estado del detector, y cada candidato con su decisión.
 *             Es lo que NO se puede reconstruir sin volver a correr el algoritmo:
 *             qué decidió el equipo en ese momento (validación, OFF-3, ECG-4).
 *   EVENTOS   solo hechos discretos (alarmas, confirmaciones, transiciones, hora,
 *             presión, batería). El bloque se cierra al llenarse (15 eventos) o
 *             cuando entra un evento urgente; así casi no hay relleno en la SD.
 *   PRESION   presión del brazalete (mmHg × 1000) durante cada medición: las
 *             mismas muestras que analiza lib/osc, así el resultado se reproduce
 *             offline sin conocer la tara (V5).
 * Orden de envío y escritura en cada segundo: EVENTOS (si se cerró) antes que
 * ECG y DETECTOR, para que un cambio de hora llegue antes que los bloques que
 * ya usan el reloj nuevo.
 * ======================================================================== */
#include <stdint.h>

#ifdef __cplusplus
#define CT_STATIC_ASSERT(c, m) static_assert(c, m)
#else
#define CT_STATIC_ASSERT(c, m) _Static_assert(c, m)
#endif

#define FORMATO_VERSION   1
#define MAGIC_BLOQUE      0x52544C48u   /* en disco se lee "HLTR" (little-endian) */

/* ---------------------------------------------------------------------------
 * Flujos
 * -------------------------------------------------------------------------*/
enum flujo {
    FLUJO_ECG      = 0,   /* payload: int16 crudos del ADC, 250 por bloque (1 s)   */
    FLUJO_PRESION  = 1,   /* payload: int32 presión en mmHg × 1000 (V5, ver arriba) */
    FLUJO_EVENTOS  = 2,   /* payload: N x evento_t                                  */
    FLUJO_DETECTOR = 3,   /* payload: 1 det_item_t resumen + hasta 11 candidatos    */
    FLUJO_N
};

#define ECG_FS_HZ                 250
#define ECG_MUESTRAS_POR_BLOQUE   250   /* 1 bloque = 1 s de ECG => seq ECG ~ segundos */
#define PRES_FS_X10               115   /* HX711 con RATE = 0: ~11,5 Hz (fs × 10)     */
#define PRES_FS_HZ                PRES_FS_X10   /* nombre de v3; en FLUJO_PRESION la
                                           cabecera lleva fs_hz = fs medida × 10       */
#define PRES_MUESTRAS_POR_BLOQUE  125   /* 1 bloque ≈ 10,9 s de presión a 11,5 Hz    */
#define EVT_POR_BLOQUE            15    /* 32 + 15*32 = 512 B                        */
#define DET_ITEMS_POR_BLOQUE      12    /* 32 + 12*8 = 128 B: 1 resumen + 11 candidatos */

/* Tamaño FIJO de bloque por flujo: permite ubicar cualquier seq en O(1)
 *   archivo = seq / BLOQUES_POR_ARCHIVO,  offset = (seq % BLOQUES_POR_ARCHIVO) * TAM_BLOQUE
 * Un bloque incompleto (fin de medición de presión, flush de eventos) se
 * rellena con ceros y n_items indica cuántos ítems son válidos. */
#define TAM_BLOQUE_ECG            532   /* 32 + 250*2 */
#define TAM_BLOQUE_PRES           532   /* 32 + 125*4 */
#define TAM_BLOQUE_EVT            512   /* 32 + 15*32 */
#define TAM_BLOQUE_DET            128   /* 32 + 12*8  */
#define BLOQUES_POR_ARCHIVO       3600  /* ECG: 1 archivo = 1 h de registro         */

/* Máscara de calidad del bloque (OR de lo ocurrido dentro del bloque).
 * El marcado fino por segmento (OFF-4) se hace offline sobre el crudo. */
#define CAL_LEADS_OFF     0x01  /* LO+ o LO- activos en alguna muestra              */
#define CAL_SATURACION    0x02  /* alguna muestra en el límite del rango del ADC    */
#define CAL_RUIDO         0x04  /* detector online de artefactos (si existe)        */
#define CAL_HUECO         0x08  /* se perdieron muestras (overrun del buffer)       */
#define CAL_RTC_AJUSTADO  0x10  /* el RTC se corrigió durante el bloque             */
#define CAL_PRESION       0x20  /* V9: medición de presión en curso (bomba/válvulas): el
                                   detector no analizó estas muestras                  */

/* Clase de calidad de señal ECG (ECG-5). Se usa en EV_FC.calidad y vivo_t.calidad.
 * (La cabecera de bloque usa, en cambio, la máscara CAL_*.) */
enum clase_calidad {
    CALIDAD_VALIDA        = 0,
    CALIDAD_DESCONECTADO  = 1,
    CALIDAD_SATURACION    = 2,
    CALIDAD_RUIDO         = 3,
    CALIDAD_APRENDIENDO   = 4,   /* umbrales en aprendizaje tras inicio o recuperación (incl. reconexión) */
    CALIDAD_PAUSA_PRESION = 5    /* V9: análisis congelado durante una medición de presión */
};

/* Fuente/front-end que generó el bloque (define la escala a aplicar offline).
 * Se usa en FLUJO_ECG y FLUJO_PRESION. */
enum frontend {
    FE_NINGUNO          = 0,
    FE_HX710            = 1,   /* descartado (sep 2026), se conserva el código     */
    FE_INA333_ADS       = 2,   /* no se usa desde V5 (sin ADS1115)                 */
    FE_ECG_ADC_INTERNO  = 3,   /* ECG: AD8232 -> ADC1 de la ESP32 (mV), etapa 25 % */
    FE_ECG_ADS1115      = 4,   /* ECG: AD8232 -> ADS1115 (cuentas), diseño final   */
    FE_INYECTOR         = 5,   /* muestras reproducidas desde un registro          */
    FE_HX711            = 6    /* presión: sensor 40 kPa + HX711 canal B, ganancia 32 (V5) */
};

/* ---------------------------------------------------------------------------
 * Cabecera de bloque — 32 bytes
 * -------------------------------------------------------------------------*/
typedef struct __attribute__((packed)) {
    uint32_t magic;          /* MAGIC_BLOQUE                                         */
    uint8_t  version;        /* FORMATO_VERSION                                      */
    uint8_t  flujo;          /* enum flujo                                           */
    uint16_t fs_hz;          /* frecuencia de muestreo (0 en FLUJO_EVENTOS)          */
    uint32_t seq;            /* correlativo por flujo, monótono, nunca se reinicia   */
    uint64_t t0_ms;          /* tiempo Unix (ms) de la primera muestra/evento        */
    uint16_t n_items;        /* muestras o eventos en el payload                     */
    uint8_t  bytes_item;     /* 2, 4 o sizeof(evento_t)                              */
    uint8_t  calidad;        /* máscara CAL_*                                        */
    uint8_t  frontend;       /* enum frontend                                         */
    uint8_t  cal_version;    /* versión de calibración vigente (PRE-3)               */
    uint16_t sesion;         /* id de sesión: el bloque se identifica solo, aunque
                                llegue al servidor por distintos nodos cuidadores     */
    uint32_t crc32;          /* CRC32 de cabecera (con crc32 = 0) + payload          */
} cabecera_bloque_t;

CT_STATIC_ASSERT(sizeof(cabecera_bloque_t) == 32, "cabecera_bloque_t debe medir 32 B");

/* ---------------------------------------------------------------------------
 * Estados de la FSM (EMB-5)
 * -------------------------------------------------------------------------*/
enum estado_fsm {
    EST_REPOSO = 0, EST_ADQ_ECG, EST_MED_PRESION, EST_DESCARGA_BRAZALETE,
    EST_FALLA, EST_APAGADO_SEGURO,
    EST_ALARMA             /* v3–V8 (lib/fsm_demo). OBSOLETO desde V9: no se emite (ver lib/estado) */
};

/* ---------------------------------------------------------------------------
 * Resultado de una medición de presión — 16 bytes
 * Valores en mmHg x10 para evitar floats en el formato.
 * -------------------------------------------------------------------------*/
enum codigo_presion {
    PRES_OK = 0, PRES_ERR_MOVIMIENTO, PRES_ERR_SOBREPRESION,
    PRES_ERR_TIMEOUT_INFLADO,        /* posible fuga */
    PRES_ERR_SIN_OSCILACIONES, PRES_ABORTADA,
    PRES_ERR_INFLADO_INSUFICIENTE    /* V5: no se infló sobre la PAS (osc sin cruce PAS, o
                                        se soltó antes del objetivo de lib/fsm_presion) */
};

/* Fase de una medición (vivo_t.fase_presion, V5; PURGANDO desde V6) */
enum fase_presion {
    FASE_PRES_NINGUNA = 0, FASE_PRES_INFLANDO, FASE_PRES_DESINFLANDO, FASE_PRES_ANALIZANDO,
    FASE_PRES_PURGANDO       /* V6: válvula de purga rápida abierta tras terminar o abortar */
};

typedef struct __attribute__((packed)) {
    uint16_t sis_x10;
    uint16_t dia_x10;
    uint16_t med_x10;
    uint16_t fc_x10;          /* FC durante la medición                          */
    uint32_t seq_bloque_ini;  /* primer bloque FLUJO_PRESION de esta medición    */
    uint8_t  codigo;          /* enum codigo_presion                             */
    uint8_t  n_oscilaciones;
    uint8_t  cal_version;
    uint8_t  motivo;          /* V7: si se abortó, la causa (fp_motivo_t de lib/fsm_presion;
                                 0 = no abortada). Era `reservado` (siempre 0)          */
} resultado_presion_t;

CT_STATIC_ASSERT(sizeof(resultado_presion_t) == 16, "resultado_presion_t debe medir 16 B");

/* ---------------------------------------------------------------------------
 * Evento — 32 bytes, tamaño fijo
 * Registro append-only: una confirmación de alarma NO modifica la alarma,
 * se registra como un evento EV_ACK_ALARMA nuevo que referencia su id (ALM-5).
 * -------------------------------------------------------------------------*/
enum tipo_evento {
    EV_FC = 0,            /* v3: ya no se emite (la FC por segundo va en FLUJO_DETECTOR);
                             se conserva el valor para no renumerar                */
    EV_PRESION,           /* resultado_presion_t                                 */
    EV_ALARMA,
    EV_ACK_ALARMA,
    EV_BATERIA,
    EV_TRANSICION_FSM,
    EV_SYNC_RTC           /* el nodo cuidador corrigió la hora                   */
};

enum clase_alarma  { AL_FISIOLOGICA = 0, AL_TECNICA = 1 };
enum codigo_alarma {
    AL_FC_ALTA = 0, AL_FC_BAJA, AL_PRESION_ALTA, AL_PRESION_BAJA,
    AL_BATERIA_BAJA, AL_ELECTRODO, AL_CALIDAD_SENAL, AL_SOBREPRESION,
    AL_FALLA_BOMBA, AL_FALLA_VALVULA, AL_SIN_COMUNICACION,
    AL_PAUSA,              /* > 3 s sin latidos con señal válida (AAMI EC13: cardiac standstill) */
    AL_CAIDA_PRESION,      /* V9: la presión cayó al inflar (> 20 mmHg bajo el máximo): medición abortada */
    AL_ALMACENAMIENTO,     /* V9: microSD sin montar o con fallas de escritura                */
    AL_BATERIA_CRITICA     /* V12: batería crítica: dispara el apagado seguro (V9: reservado)   */
};
/* AL_PRESION_ALTA/BAJA (V5–V8) ya no se emiten desde V9. V12 (04-12-2026, ALM-3): AL_SOBREPRESION,
 * AL_FALLA_BOMBA y AL_FALLA_VALVULA los emite la alarma de falla neumática de la portátil (un solo
 * bit en vivo_t, VIVO_TEC_FALLA_NEUMATICA; el código del EV_ALARMA dice cuál). AL_SIN_COMUNICACION
 * no la emite la portátil (trabaja desconectada a propósito): la muestra la página del cuidador. */

/* Prioridad según IEC 60601-1-8: por el daño posible si no se responde y su rapidez */
enum prioridad_alarma { PRIO_BAJA = 0, PRIO_MEDIA = 1, PRIO_ALTA = 2 };

typedef struct __attribute__((packed)) {
    uint32_t id;             /* id del evento (distinto del seq del bloque que lo
                                contiene); las alarmas se referencian por este id */
    uint64_t t_ms;           /* tiempo Unix (ms)                                */
    uint8_t  tipo;           /* enum tipo_evento                                */
    uint8_t  estado_fsm;     /* estado del dispositivo al ocurrir (ALM-5)       */
    uint16_t reservado;
    union {
        struct __attribute__((packed)) { uint16_t fc_x10; uint8_t calidad; uint8_t n_rr_validos; } fc;
        resultado_presion_t presion;
        struct __attribute__((packed)) { uint8_t clase; uint8_t codigo; uint8_t activa; uint8_t prioridad; int32_t valor; } alarma;
        struct __attribute__((packed)) { uint32_t id_alarma; uint8_t origen; } ack;  /* origen: nodo cuidador / dashboard */
        struct __attribute__((packed)) { uint16_t vbat_mv; uint8_t soc; uint8_t fallas; } bateria;
        struct __attribute__((packed)) { uint8_t desde; uint8_t hacia; uint8_t causa; } transicion;
        struct __attribute__((packed)) { int64_t delta_ms; } sync_rtc;   /* int64: la primera
                                sincronización salta de "ms desde el encendido" a hora Unix
                                (~1,8e12 ms), fuera del rango de un int32 (±24,8 días) */
        uint8_t raw[16];
    } p;
} evento_t;

CT_STATIC_ASSERT(sizeof(evento_t) == 32, "evento_t debe medir 32 B");

/* ---------------------------------------------------------------------------
 * Ítems del flujo DETECTOR — 8 bytes cada uno (v3)
 * El ítem 0 de cada bloque es el resumen del segundo; los siguientes, los
 * candidatos del detector en orden. Las posiciones son relativas a la primera
 * muestra del bloque ECG con el mismo seq (pueden ser negativas: el R de un
 * candidato decidido al comienzo del segundo cae en el segundo anterior).
 * -------------------------------------------------------------------------*/
enum tipo_det { DET_RESUMEN = 0, DET_CANDIDATO = 1 };

#define DET_F_APRENDIENDO   0x01   /* el detector estaba aprendiendo umbrales      */
#define DET_F_BLOQUEADO     0x02   /* reaprendizaje bloqueado por la calidad       */
#define DET_F_DESBORDE      0x04   /* hubo más candidatos de los que caben (11)    */
#define DET_F_FC_VALIDA     0x08

typedef struct __attribute__((packed)) {
    uint8_t  tipo;                 /* DET_RESUMEN */
    uint8_t  calidad;              /* enum clase_calidad del segundo */
    uint16_t fc_x10;               /* 0 si la FC es inválida         */
    uint16_t ruido_x1000;          /* NPKI/SPKI × 1000               */
    uint8_t  n_rr_validos;
    uint8_t  flags;                /* DET_F_*                        */
} det_resumen_t;

typedef struct __attribute__((packed)) {
    uint8_t  tipo;                 /* DET_CANDIDATO                                   */
    uint8_t  decision;             /* qrs_decision_t (lib/qrs): 3 ruido, 4 refractario,
                                      5 onda_t, 6 qrs, 7 artefacto                     */
    int16_t  pos;                  /* QRS: muestra del R; otros: muestra del candidato,
                                      relativa al inicio del bloque ECG del mismo seq */
    int16_t  corr_x1000;           /* correlación con la plantilla × 1000 (−2000 si no hubo) */
    uint8_t  motivo;               /* si es artefacto: qrs_motivo_t                   */
    uint8_t  reservado;
} det_candidato_t;

typedef union {
    uint8_t         tipo;
    det_resumen_t   resumen;
    det_candidato_t candidato;
    uint8_t         raw[8];
} det_item_t;

CT_STATIC_ASSERT(sizeof(det_item_t) == 8, "det_item_t debe medir 8 B");

/* ---------------------------------------------------------------------------
 * Metadatos de sesión — archivo SESION.BIN, un registro por sesión
 * Una sesión = una instalación del equipo en el paciente (registro de 24 h).
 * -------------------------------------------------------------------------*/
typedef struct __attribute__((packed)) {
    uint32_t magic;              /* MAGIC_BLOQUE                                  */
    uint8_t  version;            /* FORMATO_VERSION                               */
    uint8_t  fw_mayor, fw_menor;
    uint8_t  reservado0;
    uint16_t sesion;
    uint16_t intervalo_presion_s;/* 900 = cada 15 min                             */
    uint64_t t_inicio_ms;
    int32_t  cal_offset;         /* calibración de presión vigente (PRE-3)        */
    float    cal_ganancia;
    uint8_t  cal_version;
    uint8_t  reservado1[3];
    uint16_t umbral_fc_min_x10, umbral_fc_max_x10;   /* ALM-1                     */
    uint16_t umbral_sis_max_x10, umbral_sis_min_x10;
    uint16_t umbral_dia_max_x10, t_min_alarma_s;     /* ALM-2: persistencia mínima */
    uint32_t crc32;
} sesion_meta_t;

CT_STATIC_ASSERT(sizeof(sesion_meta_t) == 48, "sesion_meta_t debe medir 48 B");

/* ---------------------------------------------------------------------------
 * Protocolo BLE (GATT) — la portátil es periférico, el nodo cuidador es central
 *   CTRL   (write)    : el nodo cuidador pide datos           -> ctrl_msg_t
 *   DATOS  (notify)   : bloques fragmentados al MTU           -> frag + bloque
 *   ACK    (write)    : confirma bloques recibidos            -> ack_msg_t
 *   VIVO   (notify)   : telemetría a 1 Hz mientras hay enlace -> vivo_t
 * -------------------------------------------------------------------------*/
#define UUID_SERVICIO_HOLTER  "9b08dc67-4d58-4752-8a80-45791c3afe48"
#define UUID_CAR_CTRL         "a91823ae-0bb4-4fef-8713-902cd2c5c39e"
#define UUID_CAR_DATOS        "5014560a-f3ca-4cf4-81b6-acbe28b7073d"
#define UUID_CAR_ACK          "56198f93-fa97-4dca-b240-835345ab900a"
#define UUID_CAR_VIVO         "d57d377c-abd6-4703-8a6e-60d6b8f075c0"
#define UUID_CAR_ALARMA       "792bf1eb-e81e-4a36-8b73-0276d7ee9660"
#define UUID_CAR_HIST         "6b196597-96dd-435a-9269-dafd1a58c804"
/* V10, fase 2 (agregado, sin cambio de layout): HIST (notify) lleva el histórico leído de la microSD
 * de la portátil, fragmentado igual que DATOS. Va aparte para que el cuidador no lo mezcle con el
 * vivo (la página solo ve DATOS) y para que los fragmentos de uno y otro no se intercalen.
 *
 * OP_PEDIR_DESDE (cuidador → portátil): pide los seq [desde_seq, hasta) del flujo `flujo` de la sesión.
 *   t_ms bits 0–31  = hasta (exclusivo); PEDIDO_ABIERTO = "todo lo que tengas, hasta donde empezó
 *                     el vivo de esta conexión"
 *   t_ms bits 32–47 = sesión (la portátil ignora el pedido si no es la suya)
 * ACK (cuidador → portátil): ack_msg_t, hasta_seq = mayor m con [desde_seq, m] ya en la microSD del
 *   cuidador (después del fsync). La portátil salta lo confirmado aunque no lo haya enviado.
 * MARCA DE HUECO (por HIST): bloque con n_items = 0 y calidad CAL_HUECO; los seq [seq, t0_ms] no
 *   existen en la portátil (casillas en cero: reinicio o tarjeta ausente). */
#define PEDIDO_ABIERTO        0xFFFFFFFFu

#define TAM_CABECERA          32
#define TAM_BLOQUE_MAX        532   /* el mayor de los tres flujos */
#define BLE_FRAG_DATOS_MAX    240   /* 247 (MTU) - 3 (ATT) - 4 (frag_hdr_t) */
enum op_ctrl {
    OP_PEDIR_DESDE = 0, OP_MODO_VIVO_ON, OP_MODO_VIVO_OFF, OP_SET_HORA,
    OP_CONFIRMAR_ALARMA,     /* desde_seq = id del evento de alarma */
    OP_TARA_PRESION,         /* V5: repetir la tara (manguera desconectada)     */
    OP_ABORTAR_PRESION,      /* V5: abortar la medición de presión en curso     */
    OP_INICIAR_PRESION,      /* V6: medir ahora (inflado automático con el PI)  */
    OP_FIJAR_OBJETIVO_PRESION /* V7.1; OBSOLETO desde V8.2 (objetivo fijo): la portátil lo ignora */
};

typedef struct __attribute__((packed)) {
    uint8_t  op;             /* enum op_ctrl                                    */
    uint8_t  flujo;
    uint32_t desde_seq;      /* OP_PEDIR_DESDE                                  */
    uint64_t t_ms;           /* OP_SET_HORA (hora NTP del nodo cuidador)        */
} ctrl_msg_t;

typedef struct __attribute__((packed)) {
    uint8_t  flujo;
    uint32_t hasta_seq;      /* todo seq <= hasta_seq quedó a salvo en el cuidador */
} ack_msg_t;

typedef struct __attribute__((packed)) {
    uint16_t idx_frag;       /* 0..n_frag-1                                     */
    uint16_t n_frag;
} frag_hdr_t;               /* antecede a cada notificación de DATOS           */

typedef struct __attribute__((packed)) {
    uint64_t t_ms;
    uint16_t fc_x10;
    uint16_t presion_actual_x10;   /* presión del brazalete en vivo            */
    uint16_t vbat_mv;
    uint8_t  soc;
    uint8_t  calidad;              /* enum clase_calidad (ECG-5)               */
    uint8_t  estado_fsm;
    uint8_t  fase_presion;         /* enum fase_presion (v3: bomba_on, sin uso) */
    uint8_t  fallas_tecnicas;      /* V9: alarmas TÉCNICAS activas (bits VIVO_TEC_*). V6–V8: bomba_duty */
    uint8_t  fallas;               /* V9: alarmas FISIOLÓGICAS activas (bits VIVO_FIS_*). V5–V8: bit i =
                                      índice ALM_i, incluidas las técnicas y presión alta/baja */
    uint32_t seq_ecg_actual;       /* permite al cuidador saber cuánto falta   */
} vivo_t;

CT_STATIC_ASSERT(sizeof(vivo_t) == 24, "vivo_t debe medir 24 B");

/* V9: bits de vivo_t.fallas (fisiológicas) y vivo_t.fallas_tecnicas */
#define VIVO_FIS_PAUSA        0x01
#define VIVO_FIS_FC_ALTA      0x02
#define VIVO_FIS_FC_BAJA      0x04
#define VIVO_TEC_ELECTRODO    0x01
#define VIVO_TEC_CALIDAD      0x02
#define VIVO_TEC_BATERIA      0x04
#define VIVO_TEC_CAIDA_PRESION 0x08
#define VIVO_TEC_ALMACENAMIENTO 0x10
#define VIVO_TEC_BATERIA_CRITICA 0x20  /* V12: batería crítica (apagado seguro)              */
#define VIVO_TEC_FALLA_NEUMATICA 0x40  /* V12: sobrepresión, falla de bomba o de válvula     */
CT_STATIC_ASSERT(sizeof(ctrl_msg_t) == 14, "ctrl_msg_t debe medir 14 B");
