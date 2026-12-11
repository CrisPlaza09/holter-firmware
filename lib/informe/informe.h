#pragma once
/* informe.h — Desglose de lo acumulado en la microSD del nodo cuidador (V10, fase 3). Módulo puro.
 *
 * informe_cobertura() arma el JSON de /api/cobertura para la sesión abierta en el depósito:
 *
 *   {"sesion":7,"sesiones":[6,7],
 *    "flujos":{"ecg":{"n":86,"max":85,"recibidos":[[0,85]],"ausentes":[]}, "pre":{…}, "evt":{…}, "det":{…}},
 *    "tramos":[{"a":0,"b":85,"t_ini":…,"t_fin":…,"hora":1}],   hora: 0 real, 1 corregida, 2 estimada, 3 sin hora
 *    "presion":{"bloques":9,"s":97.8,"mediciones":1,"correctas":1},
 *    "eventos":{"n":6,"alarmas":0}}
 *
 *   - Tiempo de ECG = bloques ECG recibidos × 1 s (250 muestras a 250 Hz).
 *   - Tiempo de presión = Σ n_items / (fs_hz / 10) de los bloques de presión recibidos.
 *   - Hora de los tramos: cabeceras del primer y último bloque de cada tramo recibido y, si el
 *     tramo cruza el momento en que la portátil recibió la hora (t0 pasa de "ms desde el
 *     encendido" a hora Unix), el punto de cambio por bisección. lib/cronologia decide.
 *     Un tramo recibido nunca cruza un reinicio (el reinicio salta 61 seq, marcados ausentes).
 *
 * informe_ecg() entrega los bloques ECG recibidos de [desde, desde + n) concatenados (cada uno
 * con su largo real, 532 B), para el gráfico continuo del reporte. */
#include <stddef.h>
#include <stdint.h>
#include "deposito.h"
#include "cronologia.h"

#define INFORME_ECG_MAX 16           /* bloques por pedido de /api/ecg (~8,5 kB; V11.2: era 32) */

size_t informe_cobertura(deposito_t *d, char *out, size_t max);
/* V11.8: cobertura LIVIANA para /api/cobertura del cuidador. Solo usa los rangos que el depósito ya
 * tiene en RAM: no lee la microSD, así que tarda microsegundos y no puede disparar el watchdog de la
 * tarea de red (V11.7: el reporte reiniciaba el cuidador; la sospecha es la lectura de todos los
 * bloques de presión y eventos dentro de esa tarea).
 *
 *   {"sesion":7,"flujos":{"ecg":{"n":86,"max":85,"aus":0,"faltan":0,"recibidos":[[0,85]],"ausentes":[]},
 *                         "pre":{"n":9,"max":8,"aus":0,"faltan":0}, "evt":{…}, "det":{…}}}
 *
 *   n = bloques recibidos; max = mayor seq recibido (−1 sin datos); aus = seq ≤ max que la portátil
 *   avisó que no tiene; faltan = max + 1 − n − aus (lo que la portátil tiene y aún no llega).
 *   Las listas de intervalos van solo para el ECG (la barra de cobertura); si no caben en `max`
 *   bytes se omiten ("listas":false) y quedan los números. */
size_t informe_cobertura_liviana(const deposito_t *d, char *out, size_t max);

/* V11.7: veces que informe_cobertura() reutilizó los totales de presión y eventos sin leer la
 * microSD (para las pruebas y para verlo en la placa). */
uint32_t informe_memo_aciertos(void);

size_t informe_ecg(deposito_t *d, uint32_t desde, uint16_t n, uint8_t *out, size_t max);
