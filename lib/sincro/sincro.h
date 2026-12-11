#pragma once
/* sincro.h — Lado del nodo cuidador del histórico (V10, fase 2). Módulo puro.
 *
 * Decide qué pedirle a la portátil (OP_PEDIR_DESDE) y qué confirmarle (ACK), mirando lo que ya
 * hay en la microSD (lib/deposito). Se llama desde la misma tarea que escribe el depósito, justo
 * después de deposito_sincronizar(): así cada ACK dice algo que ya está en la tarjeta.
 *
 * Por conexión y por flujo:
 *   1. Al ver el primer bloque EN VIVO se conoce la sesión de la portátil. Entonces se pide,
 *      ABIERTO, desde la marca de agua + 1 (desde 0 si no hay nada): "todo lo que tengas desde
 *      ahí hasta donde empezó el vivo".
 *   2. Mientras el pedido está en curso se confirma cada SINCRO_ACK_MS la marca desde el inicio
 *      del pedido (si subió, o cada SINCRO_ACK_REPETIR_MS aunque no suba, para que la portátil
 *      no lo abandone mientras espera su propia sincronización).
 *   3. El pedido abierto termina cuando la marca llega al primer bloque en vivo de esta conexión
 *      (V11.6; antes, los bloques en vivo hacían subir la marca y el pedido no terminaba nunca).
 *      Sin bloques del histórico ni avance durante SINCRO_INACTIVO_MS, también se da por terminado.
 *   4. Cada SINCRO_REVISAR_MS se buscan huecos bajo el mayor seq conocido (bloques del vivo que
 *      no llegaron, o lo que el pedido abierto no alcanzó) y se pide, cerrado, del primero al
 *      último: el ACK sube la marca sobre lo que ya se tiene y la portátil se lo salta.
 *   5. Tras SINCRO_SIN_RESPUESTA_MAX pedidos seguidos sin ninguna respuesta (portátil sin
 *      microSD, otra sesión) no se pide más ese flujo en esta conexión.
 *   6. V11.4, freno: con ack_paso_max = K > 0, cada ACK sube a lo más K seq (el ACK sigue siendo
 *      cierto: confirma menos de lo que hay). La portátil solo envía hasta confirmado + ventana,
 *      así que el histórico queda en ~K seq por flujo y por paso (K = 5 cada 0,5 s ≈ 10/s).
 *   7. V11.7, PAUSA (sincro_pausar): mientras alguien carga la página, el histórico se detiene del
 *      todo y el vivo sigue. No basta con dejar de confirmar: sin ACK la portátil repite su ventana
 *      (hasta 64 bloques ≈ 34 kB) cada 2 s durante 15 s. Por eso cada pedido en curso se REEMPLAZA
 *      (la portátil atiende uno por flujo; uno nuevo reemplaza al anterior) por un pedido cerrado de
 *      UN seq, x:
 *        - x = la marca del pedido, si existe: ya está en la microSD, se confirma en el mismo paso
 *          y la portátil da el pedido por terminado sin enviar nada;
 *        - x = el inicio del pedido, si aún no llegó nada: la portátil envía a lo más ese bloque.
 *      Es el protocolo de siempre (OP_PEDIR_DESDE + ACK): la portátil no cambia. En pausa no se
 *      pide nada (ni el abierto ni los huecos). Al reanudar: el pedido abierto interrumpido se
 *      repite desde la marca + 1 y los huecos se revisan de inmediato. Lo que llega mientras tanto
 *      (vivo o histórico en vuelo) se guarda igual. */
#include <stdint.h>
#include <stdbool.h>
#include "contratos.h"
#include "deposito.h"

#define SINCRO_ACK_MS            500
#define SINCRO_ACK_REPETIR_MS    2000
#define SINCRO_INACTIVO_MS       12000   /* > sincronización de la portátil (10 s de ECG) */
#define SINCRO_REVISAR_MS        10000
#define SINCRO_SIN_RESPUESTA_MAX 3

enum { SINCRO_LIBRE = 0, SINCRO_PIDIENDO = 1 };

typedef struct {
    uint8_t  estado;
    bool     abierto_hecho;          /* ya se pidió el abierto en esta conexión              */
    uint32_t desde, hasta;
    uint32_t t_actividad, t_ack;
    bool     hay_ack;
    uint32_t ult_ack;
    bool     respondio;              /* llegó algo del histórico para este pedido            */
    uint8_t  sin_respuesta;
    bool     hay_vivo;               /* V11.6: llegó un bloque en vivo en esta conexión  */
    uint32_t primer_vivo;            /*        y su seq (fin del pedido abierto)          */
    bool     cancelando;             /* V11.7: el pedido en curso es el de 1 seq de la pausa */
} sincro_flujo_t;

typedef struct {
    uint32_t pedidos, acks, bloques_hist, marcas, terminados, desistidos;
    uint32_t pausas, cancelados;     /* V11.7: veces que se pausó y pedidos reemplazados     */
} sincro_estad_t;

typedef struct {
    bool            conectado, hay_sesion;
    uint16_t        sesion;
    uint32_t        ack_paso_max;    /* V11.4: cuánto puede subir el ACK de un flujo en cada paso
                                        (0 = sin límite). Frena el histórico para dejarle radio al
                                        WiFi mientras alguien usa la página (lo fija el main). */
    bool            pausa_pedida;    /* V11.7: lo que pidió sincro_pausar()                  */
    bool            pausado;         /*        lo que ya aplicó sincro_paso()                */
    sincro_flujo_t  f[FLUJO_N];
    uint32_t        t_revisar;
    sincro_estad_t  est;
} sincro_t;

typedef struct {
    uint8_t    n_pedidos, n_acks;
    ctrl_msg_t pedidos[FLUJO_N];
    ack_msg_t  acks[FLUJO_N];
} sincro_salida_t;

void sincro_iniciar(sincro_t *s);
void sincro_conectado(sincro_t *s, uint32_t ahora_ms);
void sincro_desconectado(sincro_t *s);

/* Un bloque llegó en vivo (DATOS). */
void sincro_vivo(sincro_t *s, uint16_t sesion, uint8_t flujo, uint32_t seq, uint32_t ahora_ms);

/* Llegó un bloque o una marca por HIST. */
void sincro_hist(sincro_t *s, uint8_t flujo, bool marca, uint32_t ahora_ms);

/* Qué enviar ahora. Abre en el depósito la sesión de la portátil si hace falta. */
void sincro_paso(sincro_t *s, deposito_t *d, uint32_t ahora_ms, sincro_salida_t *out);

bool sincro_activo(const sincro_t *s);

/* V11.7: pausa o reanuda el histórico (punto 7). Solo anota el pedido: se aplica en el próximo
 * sincro_paso(), que es quien puede emitir los pedidos de reemplazo. Se conserva al reconectar. */
void sincro_pausar(sincro_t *s, bool pausar);
bool sincro_pausado(const sincro_t *s);      /* true si la pausa está pedida o aplicada */

/* V11.3: el depósito no pudo anotar un bloque de `flujo` (rangos llenos): no se pide más
 * histórico de ese flujo en esta conexión (si no, lo volvería a pedir sin fin). */
void sincro_lleno(sincro_t *s, uint8_t flujo);

/* Arma el ctrl_msg_t de un pedido (lo usa también el simulador). */
void sincro_armar_pedido(ctrl_msg_t *m, uint8_t flujo, uint16_t sesion, uint32_t desde, uint32_t hasta);
