#pragma once
/* modo_cuidador.h — Modos del nodo cuidador (V11.7). Módulo puro: no toca el WiFi, el BLE ni los
 * pines; decide, y el main obedece.
 *
 * Problema (docs/CONTINUAR_V7_2.md §10): en una ESP32-WROOM la radio es una sola. El histórico por
 * BLE (20–50 kB/s) le quita el aire al WiFi y la página no carga. Se separan en el tiempo:
 *
 *   RECOLECCIÓN     nadie mira la página: histórico a toda velocidad.
 *   VISUALIZACIÓN   alguien mira: el histórico cede. El vivo y la microSD siguen siempre.
 *
 * Qué hace el histórico (para lib/sincro):
 *   MODO_HIST_LIBRE     sin límite
 *   MODO_HIST_FRENADO   ack_paso_max = 5 (V11.4: ~10 bloques/s por flujo)
 *   MODO_HIST_PAUSADO   sincro_pausar(true) (V11.7: nada)
 *
 * Dos políticas (modo_config_t.politica):
 *
 *   MODO_AUTO (por defecto; V11.8, propuesta del grupo del 17-11). El WiFi queda SIEMPRE encendido y
 *     nadie aprieta nada. Recolección y visualización se separan en el tiempo:
 *     - "presencia" = un equipo asociado a la red del cuidador, un navegador con la página abierta
 *       (WebSocket) o un pedido HTTP en los últimos t_inactivo_ms → VISUALIZACIÓN, histórico EN PAUSA:
 *       solo el vivo y la página. La microSD tiene lo anterior a la conexión más el vivo que sigue llegando;
 *     - sin presencia → RECOLECCIÓN, histórico LIBRE: se pone al día desde donde quedó;
 *     - tope: con presencia continua por más de t_visual_max_ms (un celular olvidado en la red), el
 *       histórico pasa a FRENADO hasta que la presencia se corte, para que no quede atrasado para siempre.
 *     (V11.7 pausaba solo durante la carga y luego frenaba: el freno no está probado en la placa.)
 *   MODO_BOTON (el "nivel 2" del 16-11). En RECOLECCIÓN el WiFi está APAGADO; un botón entra a
 *     VISUALIZACIÓN (WiFi encendido, histórico PAUSADO) y el mismo botón, o el tiempo, salen:
 *     - t_visual_ms sin presencia (nadie asociado ni con la página abierta) → RECOLECCIÓN;
 *     - con presencia el plazo se renueva, hasta t_visual_max_ms en total (0 = sin tope): una
 *       pestaña olvidada no deja al cuidador sin histórico para siempre.
 *
 * Todos los tiempos son diferencias de un contador de 32 bits en ms (soporta el desborde de millis). */
#include <stdint.h>
#include <stdbool.h>

enum { MODO_RECOLECCION = 0, MODO_VISUALIZACION = 1 };
enum { MODO_HIST_LIBRE = 0, MODO_HIST_FRENADO = 1, MODO_HIST_PAUSADO = 2 };
enum { MODO_AUTO = 0, MODO_BOTON = 1 };

#define MODO_SIN_LIMITE 0xFFFFFFFFu

typedef struct {
    uint8_t  politica;          /* MODO_AUTO o MODO_BOTON                                          */
    uint32_t t_carga_ms;        /* (V11.7; sin uso en V11.8: un pedido pesado cuenta como actividad) */
    uint32_t t_inactivo_ms;     /* AUTO: presencia después del último pedido HTTP (= V11.4: 15 s)  */
    uint32_t t_visual_ms;       /* BOTÓN: VISUALIZACIÓN sin presencia                              */
    uint32_t t_visual_max_ms;   /* BOTÓN: VISUALIZACIÓN en total; AUTO: pausa continua máxima
                                   antes de frenar (0 = sin tope)                                 */
    uint32_t t_rebote_ms;       /* antirrebote del botón                                           */
} modo_config_t;

typedef struct {
    bool    boton;              /* nivel del botón ahora: true = apretado                          */
    uint8_t estaciones;         /* equipos asociados al punto de acceso                            */
    uint8_t navegadores;        /* WebSockets abiertos                                             */
} modo_entradas_t;

typedef struct {
    uint8_t  modo;              /* MODO_RECOLECCION o MODO_VISUALIZACION                           */
    uint8_t  historico;         /* MODO_HIST_*                                                     */
    bool     wifi;              /* el punto de acceso y el servidor deben estar encendidos         */
    bool     led;               /* indicador: encendido en VISUALIZACIÓN                           */
    uint32_t restante_ms;       /* para volver a RECOLECCIÓN si no pasa nada más (MODO_SIN_LIMITE
                                   mientras haya presencia sin tope; 0 en RECOLECCIÓN)             */
    uint32_t pausa_ms;          /* AUTO: lo que le queda a la pausa antes del tope (MODO_SIN_LIMITE
                                   sin tope; 0 si no hay pausa)                                    */
    bool     cambio;            /* modo, historico o wifi distintos a los del paso anterior        */
} modo_salida_t;

typedef struct {
    modo_config_t cfg;
    uint8_t  modo;
    /* botón */
    bool     boton_visto, boton_estable, boton_crudo, pulso;
    uint32_t t_boton;
    /* actividad */
    bool     hay_carga, hay_actividad;
    uint32_t t_carga, t_actividad;
    uint8_t  estaciones_ant;
    /* política BOTÓN */
    uint32_t t_entrada, t_presencia;
    /* última salida, para detectar cambios */
    bool     hay_salida;
    uint8_t  ult_modo, ult_hist;
    bool     ult_wifi;
    uint32_t n_entradas, n_pausas;   /* estadística: veces en VISUALIZACIÓN y pausas del histórico */
} modo_cuidador_t;

modo_config_t modo_config_defecto(uint8_t politica);

void modo_iniciar(modo_cuidador_t *m, const modo_config_t *cfg, uint32_t ahora_ms);

/* El navegador pidió algo pesado: un archivo de la página o ECG guardado (/api/ecg). */
void modo_carga(modo_cuidador_t *m, uint32_t ahora_ms);

/* Cualquier otro pedido HTTP o mensaje del navegador (p. ej. /api/cobertura). */
void modo_actividad(modo_cuidador_t *m, uint32_t ahora_ms);

/* Lo mismo que apretar el botón (comando por serie). Solo tiene efecto con MODO_BOTON. */
void modo_pulsar(modo_cuidador_t *m);

/* Llamar seguido (≤ t_rebote_ms / 2; el main lo hace cada ~20 ms). */
void modo_paso(modo_cuidador_t *m, const modo_entradas_t *e, uint32_t ahora_ms, modo_salida_t *out);

const char *modo_nombre(uint8_t modo);
const char *modo_hist_nombre(uint8_t historico);
