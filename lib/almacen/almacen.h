#pragma once
/* almacen.h — Registro de bloques en archivos (ARQUITECTURA §4, organización de la SD).
 *
 * No usa Arduino: trabaja con el sistema de archivos estándar de C (fopen, fwrite, fsync).
 * En la ESP32 la librería SD monta la tarjeta en "/sd" y esas mismas funciones escriben en
 * ella; en el PC, `raiz` es una carpeta cualquiera. Por eso se prueba en el PC
 * (pio test -e native -f test_almacen), incluidos los cortes de energía simulados, y sirve
 * igual para una SD en el nodo cuidador.
 *
 * Organización (una carpeta por sesión, un archivo por flujo y por hora):
 *
 *   <raiz>/S0007/SESION.BIN      sesion_meta_t (48 B)
 *               /ECG00000.BIN    bloques ECG seq 0–3599, casillas de 532 B   (~1,9 MB)
 *               /DET00000.BIN    bloques DETECTOR seq 0–3599, casillas de 128 B
 *               /EVT00000.BIN    bloques EVENTOS, casillas de 512 B
 *               /PRE00000.BIN    bloques PRESION, casillas de 532 B
 *
 *   archivo = seq / BLOQUES_POR_ARCHIVO,  posición = (seq % BLOQUES_POR_ARCHIVO) · casilla
 *
 * Reglas:
 *  - Solo se agrega: un seq menor que el siguiente esperado se rechaza (nunca se sobrescribe).
 *  - Un seq mayor que el esperado deja un hueco: sus casillas se escriben en cero, para que
 *    el lector las vea como faltantes (y no lea basura de la tarjeta).
 *  - Cada flujo escribe a través de un buffer propio (ECG 4 KB): la tarjeta recibe trozos
 *    grandes y no un bloque de 532 B por vez.
 *  - Sincronización (fflush + fsync = f_sync de FatFs): cada `sinc_cada_ecg` bloques ECG
 *    (≈ 10 s) y de inmediato después de cada bloque de EVENTOS (que la cadena cierra antes
 *    de llenarse solo cuando hay algo urgente). Un corte pierde a lo más lo no sincronizado.
 *  - Solo se pueden leer bloques ya sincronizados (lo que leería el histórico por BLE).
 *
 * Recuperación al abrir una sesión existente: en el último archivo de cada flujo se busca,
 * de atrás hacia adelante, la última casilla con magic, CRC, flujo, seq y sesión correctos.
 * Se continúa desde ese seq + 1 + `salto_reinicio`. El salto existe porque los bloques que
 * alcanzaron a salir por BLE pero no a sincronizarse se perdieron de la tarjeta: sin el
 * salto, el equipo reusaría esos seq con datos distintos y el cuidador tendría dos bloques
 * diferentes con el mismo número. Lo mismo para los id de evento.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include "contratos.h"
#include "bloques.h"

/* ---------- Parámetros ---------- */
#define ALMACEN_SINC_CADA_ECG      10      /* f_sync cada 10 bloques ECG ≈ 10 s           */
#define ALMACEN_SALTO_REINICIO     60      /* seq ECG/DET/PRE saltados al continuar       */
#define ALMACEN_SALTO_EVT          8       /* seq de EVENTOS saltados al continuar         */
#define ALMACEN_SALTO_ID           128     /* id de evento saltados al continuar           */
#define ALMACEN_SESION_MAX         9999    /* carpetas S0001 … S9999                       */
#define ALMACEN_ADELANTO_MAX       (7u * 86400u)  /* un seq más adelantado que esto es un error */

#define ALMACEN_BUF_ECG            4096
#define ALMACEN_BUF_DET            1024
#define ALMACEN_BUF_EVT            512
#define ALMACEN_BUF_PRE            2048

#define ALMACEN_RUTA_MAX           128     /* carpeta de la sesión, con la raíz */

/* Valores especiales de `sesion` para almacen_abrir */
#define ALMACEN_SESION_ULTIMA      0       /* continuar la de número mayor (o crear S0001)  */
#define ALMACEN_SESION_NUEVA       (-1)    /* crear la siguiente                            */

enum almacen_resultado {
    ALM_OK              = 0,
    ALM_ERR_ES          = -1,   /* error de entrada/salida (tarjeta retirada o dañada)       */
    ALM_ERR_BLOQUE      = -2,   /* el bloque no pasa bloque_verificar                         */
    ALM_ERR_SESION      = -3,   /* el bloque es de otra sesión                                */
    ALM_ERR_SEQ         = -4,   /* seq ya escrito (atrasado) o absurdamente adelantado        */
    ALM_ERR_CERRADO     = -5,   /* no hay sesión abierta                                      */
    ALM_ERR_NO_DISPONIBLE = -6, /* lectura: hueco, no sincronizado aún o fuera del registro   */
    ALM_ERR_SESIONES    = -7,   /* no quedan números de sesión                                */
    ALM_ERR_RUTA        = -8    /* la raíz es demasiado larga para ALMACEN_RUTA_MAX           */
};

typedef struct {
    const char *raiz;               /* "/sd" en la ESP32; una carpeta en el PC (se guarda el
                                       puntero: el texto debe seguir existiendo)             */
    uint16_t    sinc_cada_ecg;      /* 0 = solo al cerrar y tras EVENTOS                     */
    uint32_t    salto_reinicio;     /* 0 al volver a montar sin reiniciar (ver logger)       */
    uint32_t    salto_evt;
    uint32_t    salto_id;
    const sesion_meta_t *meta;      /* plantilla de SESION.BIN para una sesión nueva (o NULL) */
} almacen_config_t;

typedef struct {
    uint32_t escritos[FLUJO_N];     /* bloques escritos en esta apertura                     */
    uint32_t casillas_relleno;      /* casillas escritas en cero por huecos                  */
    uint32_t sincronizaciones;
    uint32_t rechazados;            /* ALM_ERR_BLOQUE / SESION / SEQ                          */
    uint32_t errores_es;
    uint32_t descartados_recuperacion; /* casillas inválidas al final al recuperar           */
} almacen_estad_t;

typedef struct {
    FILE    *f;
    uint32_t indice;                /* número del archivo abierto para escribir              */
    uint32_t pos;                   /* bytes válidos (escritos o recuperados) del archivo    */
    uint32_t seq_sig;               /* próximo seq esperado                                  */
    uint32_t seq_sinc;              /* todo seq < seq_sinc ya está sincronizado              */
    int32_t  indice_recuperado;     /* archivo con datos válidos al abrir (−1 si ninguno)    */
    uint32_t pos_recuperada;        /* bytes válidos de ese archivo                          */
    char    *buf;
    size_t   tam_buf;
} almacen_flujo_t;

typedef struct {
    almacen_config_t cfg;
    bool     abierto;
    bool     sesion_creada;         /* true si almacen_abrir creó la sesión                 */
    bool     continua;              /* true si se recuperaron datos de una apertura anterior */
    uint16_t sesion;
    char     dir[ALMACEN_RUTA_MAX];
    almacen_flujo_t fl[FLUJO_N];
    uint32_t id_evento_base;        /* los id nuevos deben empezar en id_evento_base + 1     */
    uint16_t ecg_desde_sinc;
    almacen_estad_t est;
    FILE    *lect;                  /* archivo abierto para leer (caché de almacen_leer)     */
    uint8_t  lect_flujo;
    uint32_t lect_indice;
    bloque_t tmp;
    char     buf_ecg[ALMACEN_BUF_ECG], buf_det[ALMACEN_BUF_DET],
             buf_evt[ALMACEN_BUF_EVT], buf_pre[ALMACEN_BUF_PRE];
} almacen_t;

almacen_config_t almacen_config_defecto(const char *raiz);

/* Abre (o crea) una sesión y recupera dónde continuar. `sesion`: ALMACEN_SESION_ULTIMA,
 * ALMACEN_SESION_NUEVA o un número 1…9999 (se continúa si existe, si no se crea).
 * `a` debe ser una variable estática (empieza en cero) o un almacén ya usado: si está
 * abierto, se cierra primero. Un almacen_t no es seguro entre tareas: lo usa solo t_logger. */
int  almacen_abrir(almacen_t *a, const almacen_config_t *cfg, int sesion);

/* Escribe un bloque cerrado (cabecera + payload; el relleno hasta la casilla lo pone el
 * módulo). Puede sincronizar según la política. ALM_ERR_ES deja el almacén inutilizable:
 * cerrar y volver a abrir (logger lo hace al volver a montar la tarjeta). */
int  almacen_escribir(almacen_t *a, const bloque_t *b);

int  almacen_sincronizar(almacen_t *a);

/* Lee el bloque `seq` del flujo si ya está sincronizado y es válido. */
int  almacen_leer(almacen_t *a, uint8_t flujo, uint32_t seq, bloque_t *out);

/* Sincroniza y cierra todo. Se puede llamar aunque la tarjeta ya no esté. */
void almacen_cerrar(almacen_t *a);

uint16_t almacen_sesion(const almacen_t *a);
uint32_t almacen_seq_siguiente(const almacen_t *a, uint8_t flujo);
uint32_t almacen_id_evento_base(const almacen_t *a);
const almacen_estad_t *almacen_estadisticas(const almacen_t *a);
const char *almacen_error_texto(int r);

/* Tamaño de la casilla de un flujo en el archivo (532, 532, 512, 128). */
uint16_t almacen_casilla(uint8_t flujo);
/* Ruta del archivo de un flujo: <dir>/ECG00003.BIN. Devuelve false si no cabe. */
bool almacen_ruta(const almacen_t *a, uint8_t flujo, uint32_t indice, char *ruta, size_t n);
