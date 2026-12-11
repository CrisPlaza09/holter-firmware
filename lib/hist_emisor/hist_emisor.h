#pragma once
/* hist_emisor.h — Envío del histórico de la portátil al nodo cuidador (V10, fase 2). Módulo puro.
 *
 * Atiende los OP_PEDIR_DESDE del cuidador (uno por flujo a la vez; uno nuevo reemplaza al
 * anterior) y decide qué seq leer y enviar. No lee la tarjeta ni usa BLE: recibe una función de
 * lectura y una que dice hasta dónde se puede leer (en la ESP32, almacen_leer y seq_sinc dentro de
 * t_logger), y devuelve el bloque listo para enviar por HIST.
 *
 * Control de flujo (ventana deslizante, "go-back-N"):
 *
 *     confirmado            sig                    limite
 *         │  enviados sin ACK  │   por enviar           │
 *   ──────┼────────────────────┼────────────────────────┼──────►  seq
 *         └──── ≤ HIST_VENTANA ┘
 *
 *   - Se envía mientras sig − confirmado < HIST_VENTANA y sig < limite.
 *   - El ACK sube `confirmado` (y `sig`, si el cuidador ya tenía más: lo recibió en vivo).
 *   - Si no hay avance del ACK en HIST_REINTENTO_MS, se vuelve a enviar desde `confirmado`.
 *   - Sin ningún ACK en HIST_ABANDONO_MS, el pedido se abandona (el cuidador volverá a pedir).
 *
 * limite = min(hasta del pedido, disponible(flujo)); en un pedido ABIERTO, además, el primer seq
 * enviado EN VIVO en esta conexión, para no mandar dos veces lo que ya va por DATOS (un pedido
 * cerrado sí puede caer dentro del vivo: son bloques del vivo que no llegaron). Un pedido abierto (PEDIDO_ABIERTO)
 * de un flujo que todavía no tuvo bloques en vivo (eventos, presión) sigue a disponible() hasta
 * la desconexión: un bloque nuevo de esos flujos puede ir por los dos caminos (el cuidador
 * descarta el repetido).
 *
 * Huecos: si la lectura dice HIST_HUECO (casilla en cero), se juntan hasta HIST_ESCANEO_MAX seq
 * seguidos en una MARCA DE HUECO (contratos.h) en vez de enviar uno por uno. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"
#include "bloques.h"

#define HIST_VENTANA        64       /* seq sin confirmar (~34 kB de ECG)                       */
#define HIST_REINTENTO_MS   2000
#define HIST_ABANDONO_MS    15000
#define HIST_ESCANEO_MAX    256      /* seq revisados por marca de hueco                        */

enum { HIST_LEIDO = 0, HIST_HUECO = 1, HIST_NO_AUN = 2 };     /* resultado de la lectura */
enum { HIST_NADA = 0, HIST_BLOQUE = 1, HIST_MARCA = 2 };      /* resultado de hist_paso  */

typedef int      (*hist_leer_fn)(void *ctx, uint8_t flujo, uint32_t seq, bloque_t *out);
typedef uint32_t (*hist_disponible_fn)(void *ctx, uint8_t flujo);  /* todo seq < esto se puede leer */

typedef struct {
    bool     activo;
    uint32_t desde, hasta;           /* hasta exclusivo o PEDIDO_ABIERTO                        */
    uint32_t sig, confirmado;
    uint32_t t_progreso, t_ack;
    bool     hay_vivo;
    uint32_t primer_vivo;
} hist_flujo_t;

typedef struct {
    uint32_t pedidos, rechazados, bloques, marcas, retransmisiones, abandonados, terminados, acks;
} hist_estad_t;

typedef struct {
    hist_flujo_t       f[FLUJO_N];
    uint16_t           sesion;
    hist_leer_fn       leer;
    hist_disponible_fn disponible;
    void              *ctx;
    uint8_t            turno;
    hist_estad_t       est;
} hist_emisor_t;

void hist_iniciar(hist_emisor_t *e, uint16_t sesion, hist_leer_fn leer, hist_disponible_fn disponible, void *ctx);

/* Pedido del cuidador. false (y no hace nada) si es de otra sesión o el flujo no existe. */
bool hist_pedir(hist_emisor_t *e, uint8_t flujo, uint16_t sesion, uint32_t desde, uint32_t hasta, uint32_t ahora_ms);

/* Lo mismo desde un ctrl_msg_t (OP_PEDIR_DESDE) */
bool hist_pedir_ctrl(hist_emisor_t *e, const ctrl_msg_t *m, uint32_t ahora_ms);

void hist_ack(hist_emisor_t *e, uint8_t flujo, uint32_t hasta_seq, uint32_t ahora_ms);

/* Un bloque de `flujo` salió por DATOS (vivo) en esta conexión. */
void hist_vivo(hist_emisor_t *e, uint8_t flujo, uint32_t seq);

/* Se cortó el enlace: se olvidan los pedidos y el primer vivo. */
void hist_desconectar(hist_emisor_t *e);

/* Siguiente envío: HIST_BLOQUE o HIST_MARCA con el bloque en `out` (bloque_largo bytes), o
 * HIST_NADA si no hay nada que enviar ahora. */
int  hist_paso(hist_emisor_t *e, uint32_t ahora_ms, bloque_t *out);

bool hist_activo(const hist_emisor_t *e);

/* Arma una marca de hueco [a, b] (la usa también el simulador). */
void hist_armar_marca(bloque_t *out, uint8_t flujo, uint16_t sesion, uint32_t a, uint32_t b);

/* ¿Es una marca de hueco? Entrega el rango. */
bool hist_es_marca(const bloque_t *b, uint32_t *a, uint32_t *hasta_incl);
