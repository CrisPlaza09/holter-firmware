#pragma once
/* logger.h — Tarea t_logger: guarda en la microSD cada bloque cerrado (ARQUITECTURA §4).
 *
 *   quien cierra bloques ──logger_guardar()──► pool + cola ──► t_logger ──► almacen ──► SD
 *       (nunca espera: copia y encola)                         (puede quedar esperando a la
 *                                                               tarjeta hasta ~500 ms)
 *
 * Arranque, en este orden (en setup):
 *   1. logger_preparar(sesion)   monta la SD, abre o crea la sesión y recupera desde dónde
 *                                seguir. Entrega la sesión y los seq e id iniciales que debe
 *                                usar la cadena (cadena_config_t.sesion, seq_inicial, …).
 *   2. cadena_iniciar(...)
 *   3. logger_iniciar(nucleo, prioridad)   lanza t_logger.
 *
 * Sin tarjeta al arrancar, el equipo funciona solo en vivo hasta el próximo reinicio (con una
 * sesión ≥ 10000, que no corresponde a ninguna carpeta). Si la tarjeta falla durante la
 * sesión, t_logger cierra todo, descarta bloques mientras tanto y reintenta montarla cada
 * SD_REINTENTO_MS; al lograrlo continúa la MISMA sesión, sin salto de seq (la cadena siguió
 * numerando), y el tiempo sin tarjeta queda como un hueco de casillas en cero.
 *
 * Núcleo y prioridad: el driver SD de Arduino espera a la tarjeta preguntándole en un lazo,
 * sin ceder la CPU, hasta 500 ms (sdWait en sd_diskio.cpp). t_logger debe quedar donde eso no
 * le quite la CPU a la adquisición: en prueba_portatil (muestreo con espera activa en loop(),
 * prioridad 1, núcleo 1) va en el núcleo 0 con prioridad baja; en la arquitectura final, en
 * el núcleo 1 por debajo de t_acq y t_dsp.
 *
 * V10 (fase 2): el HISTÓRICO también pasa por t_logger (almacen no es seguro entre tareas).
 * t_comms le avisa con logger_hist_evento() (pedidos, ACK, primer bloque en vivo, desconexión);
 * t_logger decide con lib/hist_emisor qué leer, lo lee con almacen_leer y deja el bloque en una
 * cola corta que t_comms vacía con logger_hist_tomar() cuando no hay vivo que enviar. */
#include <stdint.h>
#include <stdbool.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "bloques.h"
#include "almacen.h"
#include "hist_emisor.h"

typedef struct {
    bool     tarjeta;           /* se montó la SD y la sesión quedó abierta                 */
    bool     sesion_creada;     /* la sesión es nueva                                        */
    bool     continua;          /* se recuperó un registro anterior de la misma sesión       */
    int      error;             /* resultado de almacen_abrir si la tarjeta montó pero falló */
    uint8_t  tipo_tarjeta;      /* sdcard_type_t de la librería SD                           */
    uint32_t tamano_mb;
    uint16_t sesion;            /* para cadena_config_t.sesion                               */
    uint32_t seq_inicial;       /* para cadena_config_t.seq_inicial                          */
    uint32_t seq_evt_inicial;   /* para cadena_config_t.seq_evt_inicial                      */
    uint32_t seq_pre_inicial;   /* V5: primer seq de FLUJO_PRESION (lo numera el programa)   */
    uint32_t id_evento_base;    /* para cadena_config_t.id_evento_base                       */
    uint32_t descartados_recuperacion;
} logger_inicio_t;

typedef struct {
    bool     tarjeta;           /* montada en este momento                                   */
    uint16_t sesion;
    uint32_t escritos;          /* bloques guardados                                         */
    uint32_t descartados;       /* sin buffer del pool, cola llena o tarjeta ausente         */
    uint32_t rechazados;        /* almacen los rechazó (seq atrasado, otra sesión, CRC)      */
    uint32_t fallas;            /* errores de E/S (tarjeta retirada o dañada)                */
    uint32_t montajes;          /* montajes exitosos después de una falla                    */
    uint32_t sincronizaciones;
    uint32_t casillas_relleno;
    uint32_t max_escritura_us;  /* peor llamada sin f_sync                                   */
    uint32_t max_sinc_us;       /* peor llamada que incluyó f_sync                           */
    uint32_t pool_libres;
    uint32_t pool_min_libres;   /* menor cantidad de buffers libres observada                */
} logger_estado_t;

/* `sesion`: ALMACEN_SESION_ULTIMA (continuar), ALMACEN_SESION_NUEVA o un número. */
logger_inicio_t logger_preparar(int sesion);
void            logger_iniciar(BaseType_t nucleo, UBaseType_t prioridad);

/* Copia el bloque a un buffer del pool y lo encola. Nunca bloquea: si no hay buffer, la cola
 * está llena o no hay tarjeta, lo cuenta como descartado y devuelve false. */
bool            logger_guardar(const bloque_t *b);

logger_estado_t logger_estado(void);

/* Sincroniza y cierra los archivos (antes de un reinicio pedido). Espera hasta timeout_ms. */
bool            logger_cerrar(uint32_t timeout_ms);

const char     *logger_tipo_tarjeta(uint8_t tipo);

/* ------------------------------------------------------------ V10: histórico (fase 2) */
enum { HIST_EV_PEDIDO = 1, HIST_EV_ACK = 2, HIST_EV_VIVO = 3, HIST_EV_DESCONEXION = 4 };
typedef struct {
    uint8_t    tipo;
    ctrl_msg_t pedido;          /* HIST_EV_PEDIDO                              */
    ack_msg_t  ack;             /* HIST_EV_ACK                                 */
    uint8_t    flujo;           /* HIST_EV_VIVO                                */
    uint32_t   seq;
} hist_ev_t;

/* Desde cualquier tarea; nunca bloquea (false si la cola está llena). */
bool logger_hist_evento(const hist_ev_t *e);

/* t_comms: siguiente bloque del histórico (o marca de hueco), esperando hasta `espera`. */
bool logger_hist_tomar(bloque_t *out, TickType_t espera);

hist_estad_t logger_hist_estadisticas(void);
bool         logger_hist_activo(void);
