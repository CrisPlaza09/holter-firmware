#pragma once
/* inflado_pi.h — Controlador PI del inflado del brazalete (PRE, V6). Módulo puro.
 *
 * Qué controla. La bomba (PWM en GPIO14) es la única entrada que el firmware maneja durante el
 * inflado; la purga lenta es una válvula mecánica de tasa fija (decisión de oct 2026), así que
 * el desinflado NO se controla: es la planta haciendo lo suyo con la bomba apagada. El PI hace
 * que la presión siga una RAMPA de referencia (v_rampa mmHg/s) hasta el objetivo, en vez de
 * encender la bomba a fondo:
 *   - la llegada a 180 mmHg es a velocidad conocida, sin sobrepaso que dependa del brazo o del
 *     brazalete (la bomba se corta en el objetivo; con la rampa, el sobrepaso es ≤ v·Ts);
 *   - el tiempo de inflado y la incomodidad son los mismos en todas las mediciones;
 *   - el duty que necesita el PI para seguir la rampa es un diagnóstico de la bomba y de fugas.
 *
 * Modelo de la planta (para elegir las ganancias). Mientras infla:
 *       dp/dt = K·u − a·p          u ∈ [0, 1] (duty normalizado, después de la zona muerta)
 * Con la solenoide de bloqueo cerrada el pitutito no fuga mientras se infla (lib/neumatica), así
 * que a es solo la fuga residual del brazalete y las mangueras: a ≈ 0 y la planta es casi un
 * integrador puro. (Sin el bloqueo, a sería el pitutito, 1/28 s MEDIDO en brazo1 y brazo2.)
 * K (mmHg/s con la bomba a fondo) NO está medido. Valor provisional K ≈ 4,3 mmHg/s (ESTIMADO): con
 * el pitutito conectado la bomba a fondo se estanca cerca de 120 mmHg, donde K = a·120 = 120/28.
 * Se identifica con prueba_inflado_v6 (comando 'i') y tools/sintonizar_pi.py.
 *
 * Por qué PI y no PID: la presión medida trae las oscilaciones cardíacas (~1–3 mmHg a ~1,2 Hz);
 * la derivada las amplificaría y movería la bomba al ritmo del pulso. Por qué no solo P: la
 * integral entrega el duty de régimen u = (v + a·p)/K sin conocer K ni a con exactitud, y con
 * la planta integradora hace el lazo de tipo 2 (abajo).
 *
 * Ganancias por asignación de polos. Con C(s) = Kp + Ki/s y P(s) = K/(s + a):
 *       1 + C·P = 0  ⇒  s(s + a) + K(Kp·s + Ki) = 0  ⇒  s² + (a + K·Kp)·s + K·Ki = 0
 * Igualando a (s + ω)², es decir s² + 2ζω·s + ω² con ζ = 1:
 *       Kp = (2ζω − a)/K,      Ki = ω²/K
 * Con a = 0, ω = 0,5 rad/s y K = 4,3: Kp ≈ 0,233 1/mmHg y Ki ≈ 0,058 1/(mmHg·s).
 * Error ante la rampa r = v·t (R = v/s²), con a = 0:
 *       E/R = 1/(1 + C·P) = s²/(s² + K·Kp·s + K·Ki)   ⇒   e_ss = lim_{s→0} s·E(s) = 0
 * (con a > 0 quedaría e_ss = a·v/(K·Ki)).
 * Por qué ω = 0,5 rad/s. Las oscilaciones cardíacas (0,1–0,8 mmHg según el informe del 60 %, a
 * ~7,5 rad/s) pasan al duty como Kp·A, porque a esa frecuencia la sensibilidad es ≈ 1. Como
 * Kp = 2ω/K y la bomba es débil (K chico), un ω alto hace pulsar la bomba al ritmo del corazón:
 * con ω = 1, Kp·A ≈ 0,37; con ω = 0,5, ≈ 0,19. La rampa es lenta (~60 s), así que ω = 0,5 sobra.
 * ω·Ts ≈ 0,04 con Ts ≈ 87 ms (HX711): la discretización por Euler no cambia el diseño.
 * Margen de fase con 130 ms de retardo (lectura + retención): con K·Kp = 2ω y K·Ki = ω², el cruce
 * |L(jw)| = 1 da w⁴ − 4ω²·w² − ω⁴ = 0 ⇒ w_c = ω·√(2 + √5) ≈ 1,03 rad/s, y la fase
 * −180° + atan(2w_c/ω) − w_c·0,13 rad da MF ≈ 69° (sin contar el retardo del motor).
 *
 * Implementación (en cada lectura del HX711, ~11,5 Hz):
 *   r  ← min(r + v·Δt,  p + e_max,  p_tope)     referencia: rampa con "gobernador"
 *   e  = r − p,   u = sat[0,1](Kp·e + I)
 *   I  ← I + Ki·e·Δt   solo si la rampa avanza libre y u no está saturada en la dirección de e
 *   duty = 0 si u = 0;  si no, u_min + (1 − u_min)·u        (compensa la zona muerta del motor)
 * El gobernador (r ≤ p + e_max) evita que, mientras el brazalete flojo se llena y la presión
 * casi no sube, la referencia se escape y la integral se cargue (windup): en esa etapa la
 * bomba va a Kp·e_max ≈ 100 % y la integral queda quieta. La integración condicional es el
 * anti-windup estándar para un actuador que satura (bomba a fondo o apagada).
 *
 * Δt se mide (no se asume 87 ms): los datos del HX711 llegan en ticks de 4 ms del lazo. Si
 * Δt > dt_max_s (dato perdido), no se integra ni avanza la rampa en ese paso. */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    float kp;         /* 1/mmHg                                                   */
    float ki;         /* 1/(mmHg·s)                                               */
    float v_rampa;    /* mmHg/s: pendiente de la referencia                       */
    float e_max;      /* mmHg: la referencia no se adelanta más que esto a p      */
    float p_tope;     /* mmHg: techo de la referencia (objetivo + margen)         */
    float u_min;      /* 0–1: duty bajo el cual el motor no gira (zona muerta)    */
    float dt_max_s;   /* s: intervalo máximo que se integra                       */
} inflado_pi_config_t;

typedef struct {
    inflado_pi_config_t c;
    bool     activo;
    bool     primera;      /* aún no hay Δt                                      */
    bool     gobernado;    /* en este paso la referencia la limitó p + e_max     */
    bool     saturado;     /* u en 0 o 1 en este paso                            */
    float    r;            /* referencia (mmHg)                                   */
    float    e;            /* último error (mmHg)                                 */
    float    integ;        /* término integral (en unidades de u)                 */
    float    u;            /* salida 0–1                                           */
    uint32_t t_ant_ms;
} inflado_pi_t;

/* Ganancias para la planta K, a con polos en ω (rad/s) y amortiguamiento ζ (ver arriba). */
void inflado_pi_ganancias(float K, float a, float omega, float zeta, float *kp, float *ki);

inflado_pi_config_t inflado_pi_config_defecto(void);
void inflado_pi_iniciar(inflado_pi_t *pi, const inflado_pi_config_t *c);

/* Empieza a inflar: la rampa parte de la presión actual, integral en cero. */
void inflado_pi_arrancar(inflado_pi_t *pi, float p_mmhg, uint32_t t_ms);

/* Un paso por lectura de presión. Devuelve u (0–1). Si no está activo, 0. */
float inflado_pi_paso(inflado_pi_t *pi, float p_mmhg, uint32_t t_ms);

void inflado_pi_detener(inflado_pi_t *pi);

/* u (0–1) → duty de 8 bits con la zona muerta compensada. */
uint8_t inflado_pi_duty(const inflado_pi_config_t *c, float u);
