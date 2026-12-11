#pragma once
/* brazalete_sim.h — Modelo simple del brazalete con bomba, purga mecánica y válvula de purga
 * rápida (V6). Herramienta de prueba, como lib/ecg_sintetico: no va en el firmware. La usan
 * test_neumatica y tools/probar_pagina/simular_cuidador.
 *
 *   motor:  w' = (w* − w)/τm,  w* = (d − u0)/(1 − u0) si d > u0, si no 0   (d = duty/255)
 *   aire:   p' = K(p)·w − (a_fuga + a·[pitutito conectado] + a_purga·[purga abierta])·p
 *           K(p) = K0·(0,25 + 0,75·(1 − e^(−p/15)))   el brazalete flojo se llena lento
 *   sensor: p + A·e^(−((p − 90)/35)²)·sen(2π·f·t)      oscilaciones cardíacas (A = 0,8 mmHg,
 *                                                       el máximo del informe), máximas cerca
 *                                                       de la PAM (~90 mmHg)
 * a = 1/28 s es el pitutito (purga mecánica), MEDIDO en brazo1 y brazo2 (tasa de desinflado ∝ p,
 * τ ≈ 28 s entre 160 y 40 mmHg); solo fuga cuando la solenoide de bloqueo está abierta.
 * K0 = 4,3 mmHg/s sale de que la bomba a fondo con el pitutito conectado se estanca cerca de
 * 120 mmHg (K = a·120): ESTIMADO, igual que u0 = 0,25, τm = 0,15 s, a_purga = 1/1,5 s y
 * a_fuga = 0 (brazalete y mangueras sin fuga). Se reemplazan con la identificación. */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    double K0, a, a_purga, a_fuga, u0, tau_m, amp_pulso, f_pulso_hz;
} brazalete_sim_config_t;

typedef struct {
    brazalete_sim_config_t c;
    double p, w, t_s;
} brazalete_sim_t;

brazalete_sim_config_t brazalete_sim_config_defecto(void);
void   brazalete_sim_iniciar(brazalete_sim_t *b, const brazalete_sim_config_t *c);
/* Avanza dt_s segundos (usar pasos de 1 ms) con la bomba a `duty` (0–255). Los pines son los
 * de lib/neumatica: true = solenoide NA energizada = cerrada. */
void   brazalete_sim_paso(brazalete_sim_t *b, uint8_t duty, bool pin_purga, bool pin_bloqueo, double dt_s);
/* Lo que mide el sensor ahora (mmHg): presión + oscilación cardíaca. */
double brazalete_sim_medida(const brazalete_sim_t *b);
