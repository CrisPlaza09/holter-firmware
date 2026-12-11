#pragma once
/* resumen.h — Resumen acumulado de la sesión en el nodo cuidador (reporte del dashboard).
 * Módulo puro.
 *
 * Se alimenta con bloques verificados (no con las indicaciones de ALARMA, que repiten los
 * mismos eventos), en el orden en que llegan (eventos antes que ECG/DETECTOR):
 *   FLUJO_DETECTOR (1 por segundo) → minuto: FC mín/media/máx, segundos con FC válida,
 *                     segundos por clase de calidad; y los mismos totales de la sesión.
 *   FLUJO_EVENTOS  → EV_ALARMA / EV_ACK: registro de cada alarma (inicio, confirmación, fin).
 *                    EV_PRESION (V5): registro de cada medición de presión, válida o no.
 *                    EV_SYNC_RTC: corre todos los tiempos guardados por delta_ms, para que la
 *                    sesión siga siendo continua al pasar de "ms desde el encendido" a hora Unix.
 * Defensa si se pierde el bloque con EV_SYNC_RTC: los bloques DETECTOR llegan cada segundo con
 * seq consecutivo, así que un t0 que se aparta más de 2 s de lo esperado es un cambio de reloj
 * y se corrige igual.
 * Solo contiene lo que el cuidador RECIBIÓ: la cobertura (segundos recibidos / duración)
 * dice cuánto falta. El histórico completo necesita la SD y la descarga (60 %).
 *
 * El reporte viaja por el WebSocket como un mensaje binario (little-endian):
 *   [resumen_cabecera_t][n_minutos × resumen_minuto_t][n_alarmas × registro_alarma_t]
 *   [n_presiones × registro_presion_t]                               (V5, RESUMEN_VERSION 2)
 *   [resumen_bateria_t]                                               (V5, RESUMEN_VERSION 3)
 * Batería: de los EV_BATERIA, que la portátil publica con la primera lectura y cada vez que el %
 * cambia 5 puntos o la tensión 100 mV (lib/cadena): la resolución del reporte es esa. */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "contratos.h"

#define RESUMEN_VERSION     3         /* 2: tabla de presión; 3: batería (V5) */
#define RESUMEN_MAX_MIN     240           /* V11.3: 4 h (era 1440 = 24 h, 20 kB de RAM del cuidador); lo
                                             anterior queda en la microSD (reporte acumulado) */
#define RESUMEN_MAX_ALARMAS 64
#define RESUMEN_N_CALIDAD   5             /* enum clase_calidad */
#define RESUMEN_MAX_PRESIONES 128         /* 24 h a una cada 15 min = 96 */

typedef struct __attribute__((packed)) {
    uint16_t fc_min_x10, fc_max_x10;      /* 0 si no hubo FC válida en el minuto */
    uint32_t fc_suma_x10;                 /* suma sobre los segundos con FC válida */
    uint8_t  s_fc_validos;
    uint8_t  s_calidad[RESUMEN_N_CALIDAD];/* segundos recibidos por clase de calidad */
} resumen_minuto_t;                       /* 14 B */

typedef struct __attribute__((packed)) {
    uint32_t id;                          /* id del evento de activación */
    uint64_t t_inicio_ms;
    uint64_t t_ack_ms;                    /* 0 = sin confirmar */
    uint64_t t_fin_ms;                    /* 0 = sigue activa  */
    uint8_t  codigo, clase, prioridad, reservado;
    int32_t  valor;
} registro_alarma_t;                      /* 36 B */

typedef struct __attribute__((packed)) {
    uint32_t id;                          /* id del EV_PRESION */
    uint64_t t_ms;
    uint16_t sis_x10, dia_x10, med_x10, fc_x10;
    uint8_t  codigo;                      /* enum codigo_presion */
    uint8_t  n_oscilaciones;
    uint16_t reservado;
} registro_presion_t;                     /* 24 B */

typedef struct __attribute__((packed)) {
    uint8_t  hay;                         /* 0: ningún EV_BATERIA recibido          */
    uint8_t  soc_primera, soc_ultima, soc_min;
    uint16_t mv_primera, mv_ultima, mv_min;
    uint16_t n_eventos;
    uint64_t t_primera, t_ultima, t_min;
} resumen_bateria_t;                      /* 36 B */

typedef struct __attribute__((packed)) {
    uint8_t  version;                     /* RESUMEN_VERSION */
    uint8_t  hora_sincronizada;
    uint16_t sesion;
    uint64_t t_inicio_ms;                 /* inicio del primer segundo recibido (minuto 0) */
    uint64_t t_ultimo_ms;                 /* inicio del último segundo recibido            */
    uint32_t s_recibidos;                 /* bloques DETECTOR recibidos (segundos)         */
    uint32_t s_fc_validos;
    uint16_t fc_min_x10, fc_max_x10;
    uint32_t fc_suma_x10;
    uint32_t s_calidad[RESUMEN_N_CALIDAD];
    uint32_t bloques, perdidos, crc_malos;/* los llena el cuidador (enlace) */
    uint16_t primer_minuto;               /* índice del primer minuto enviado (> 0 si se descartaron) */
    uint16_t n_minutos, n_alarmas;
    uint16_t n_presiones;                 /* V5 (era reservado) */
} resumen_cabecera_t;                     /* 76 B */

typedef struct {
    resumen_cabecera_t cab;
    resumen_minuto_t   min[RESUMEN_MAX_MIN];   /* circular: min[i % RESUMEN_MAX_MIN] */
    uint32_t           minuto_total;           /* minutos desde el inicio (índice del último + 1) */
    registro_alarma_t  al[RESUMEN_MAX_ALARMAS];
    uint16_t           n_al;
    bool               hay_datos;
    bool               hay_det, hay_evt;
    uint32_t           ultimo_seq_det, ultimo_seq_evt;
    uint32_t           alarmas_descartadas;
    registro_presion_t pa[RESUMEN_MAX_PRESIONES];   /* V5; al llenarse se descarta la más antigua */
    uint16_t           n_pa;
    resumen_bateria_t  bat;                         /* V5 */
} resumen_t;

void resumen_iniciar(resumen_t *r);

/* Procesa un bloque ya verificado (bloque_verificar) de FLUJO_DETECTOR o FLUJO_EVENTOS;
 * los demás se ignoran. Un bloque de otra sesión, o un DETECTOR cuyo seq y tiempo retroceden
 * (la portátil se reinició), empieza una sesión nueva. Un bloque repetido se ignora. */
void resumen_agregar_bloque(resumen_t *r, const uint8_t *bloque, size_t largo);

/* Procesa un evento o un segundo sueltos (para pruebas; el cuidador usa resumen_agregar_bloque).
 * t0_ms es el inicio del segundo que describe el resumen del detector. */
void resumen_agregar_evento(resumen_t *r, const evento_t *e);
void resumen_agregar_segundo(resumen_t *r, uint64_t t0_ms, const det_resumen_t *d);

/* Estadística del enlace que va en la cabecera del reporte */
void resumen_enlace(resumen_t *r, uint32_t bloques, uint32_t perdidos, uint32_t crc_malos);

/* Tamaño del reporte serializado */
size_t resumen_tamano(const resumen_t *r);

/* Escribe el reporte en buf (hasta max bytes). Devuelve los bytes escritos (0 si no cabe). */
size_t resumen_serializar(const resumen_t *r, uint8_t *buf, size_t max);
