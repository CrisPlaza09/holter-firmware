#pragma once
/* ecg_sintetico.h — Generador de ECG sintético (suma de gaussianas P-Q-R-S-T).
 * Módulo puro. Sirve para: (1) probar el QRS en el PC con verdad conocida,
 * (2) la fuente FUENTE_ECG_SINTETICA del portátil (demo sin electrodos).
 * La onda T por defecto reproduce lo observado en D3: bifásica con lóbulo
 * negativo dominante (~44 % de R) en ~208 ms. */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    float    fs_hz;          /* 250                                   */
    float    fc_lpm;         /* frecuencia cardíaca media             */
    float    variabilidad;   /* 0.05 = ±5 % de RR, uniforme           */
    float    amp_r_mv;       /* amplitud de R                         */
    float    amp_t_rel;      /* amplitud de T relativa a R (signo incl.) */
    float    t_onda_t_s;     /* posición de T tras R                  */
    float    offset_mv;      /* continua (salida del AD8232 ≈ 1650 mV) */
    float    ruido_mv;       /* ruido blanco uniforme ± ruido_mv      */
    float    deriva_mv;      /* deriva sinusoidal a 0,25 Hz           */
    float    red_mv;         /* interferencia de 50 Hz                */
    uint32_t semilla;
} ecg_sint_config_t;

typedef struct {
    ecg_sint_config_t cfg;
    uint32_t n;
    double   r_prev, r_next;  /* instantes (s) de los R vecinos */
    uint32_t rng;
} ecg_sint_t;

/* Configuración por defecto: 72 lpm, R = 500 mV, T = −0,44·R a 208 ms, offset 1650 mV. */
ecg_sint_config_t ecg_sint_config_defecto(void);

void ecg_sint_iniciar(ecg_sint_t *g, const ecg_sint_config_t *cfg);

/* Devuelve la siguiente muestra (mV). *es_r = true en la muestra más cercana a un R. */
float ecg_sint_muestra(ecg_sint_t *g, bool *es_r);
