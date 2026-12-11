#pragma once
/* cronologia.h — Hora real de los bloques de una sesión (V10, fase 1). Módulo puro; lo usará el
 * nodo cuidador para el reporte (fase 3).
 *
 * Problema: si la portátil se reinicia sin conexión, hasta la próxima sincronización fecha cada
 * bloque en ms desde el encendido (cadena: t = offset + 4·n con offset = 0). Al reconectarse, el
 * cuidador (con hora NTP) le envía la hora; desde ahí los bloques llevan hora Unix y la cadena
 * publica EV_SYNC_RTC con delta_ms = t_unix − t_antes.
 *
 * Como todos los bloques de un mismo encendido se fecharon con el mismo reloj (el contador de
 * muestras), su hora real es  T = t0 + delta. El delta se obtiene, en este orden:
 *   1. del bloque con hora real que sigue al tramo sin hora EN EL MISMO ENCENDIDO: si sus seq
 *      están a ≤ CRONO_SALTO de distancia, no hubo reinicio (un reinicio salta al menos
 *      ALMACEN_SALTO_REINICIO + 1 = 61) y  delta = t0(j) − (t0(i) + 1000·(seq(j) − seq(i)));
 *   2. de un EV_SYNC_RTC cuyo instante local (t_ms − delta_ms) cae dentro del tramo;
 *   3. si no, se ESTIMA desde el bloque con hora real más cercano, como si no hubiera pasado
 *      tiempo durante el reinicio (marcado CRONO_ESTIMADA: el reporte lo muestra como tal);
 *   4. sin ninguna hora real en la sesión: CRONO_SIN_HORA (se muestra por seq).
 * Error de 1 y 2: la deriva del cristal × el tiempo sin conexión (ESTIMACIÓN: 10–20 ppm, ≈ 0,3–0,6 s
 * en 8 h). Un tramo sin hora termina donde el t0 deja de avanzar 1000 ms por seq (otro encendido). */
#include <stdint.h>
#include <stdbool.h>

#define CRONO_HORA_REAL_MIN 1000000000000ull   /* 1e12 ms (09-2001): menos = ms desde el encendido */
#define CRONO_SALTO         60                  /* = ALMACEN_SALTO_REINICIO                         */
#define CRONO_MAX_EPOCAS    32
#define CRONO_TOL_MS        100                 /* tolerancia al verificar 1000 ms por seq          */

typedef enum { CRONO_REAL = 0, CRONO_CORREGIDA = 1, CRONO_ESTIMADA = 2, CRONO_SIN_HORA = 3 } crono_tipo_t;

typedef struct { uint32_t seq; uint64_t t0; } crono_bloque_t;        /* cabecera de un bloque ECG   */
typedef struct { uint64_t t_ms; int64_t delta_ms; } crono_sync_t;   /* EV_SYNC_RTC                 */

typedef struct {
    uint32_t seq_ini, seq_fin;        /* tramo de bloques ECG                       */
    uint64_t t_ini, t_fin;            /* t0 (como venía) del primer y último bloque */
    int64_t  delta_ms;                /* hora real = t0 + delta_ms                  */
    uint8_t  tipo;                    /* crono_tipo_t                               */
} crono_epoca_t;

typedef struct {
    crono_epoca_t e[CRONO_MAX_EPOCAS];
    uint8_t n;
    bool    desborde;                 /* más tramos que CRONO_MAX_EPOCAS            */
} cronologia_t;

/* bloques: cabeceras ECG de la sesión en orden de seq (con huecos si faltan). */
void cronologia_armar(cronologia_t *c, const crono_bloque_t *bloques, uint32_t n,
                      const crono_sync_t *syncs, uint16_t n_sync);

/* Hora real de un bloque (seq y t0 de su cabecera) y cómo se obtuvo (tipo, si no es NULL). */
uint64_t cronologia_hora(const cronologia_t *c, uint32_t seq, uint64_t t0, uint8_t *tipo);

const char *cronologia_tipo_nombre(uint8_t tipo);
