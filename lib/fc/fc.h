#pragma once
/* fc.h — Estimador de frecuencia cardíaca a partir de los instantes R (ARQUITECTURA §6).
 * Módulo puro.
 *
 * Procedimiento (cada llamada a fc_calcular):
 *   1. Se toman los R de los últimos FC_VENTANA_S segundos. Si son menos de
 *      FC_MIN_R_VENTANA (bradicardia marcada), la ventana se extiende hacia atrás
 *      hasta reunirlos, sin pasar de FC_VENTANA_MAX_S.
 *   2. Cada RR se valida: dentro de 20–240 lpm y a ≤ 20 % de la mediana.
 *   3. FC = 60·fs / (promedio de los RR válidos).
 *   Justificación: dentro de una racha de latidos consecutivos válidos la suma
 *   de RR se telescopa (t_Rfin − t_Rini), de modo que el error de cuantización
 *   (±4 ms por R) no crece con el número de intervalos: error del promedio
 *   ≤ 8 ms · (n.º de rachas) / (n.º de RR válidos).
 *   4. Menos de FC_MIN_RR_VALIDOS válidos, o último R hace más de 3 s → inválida. */
#include <stdint.h>
#include <stdbool.h>

#define FC_FS_HZ           250
#define FC_MAX_R           24
#define FC_VENTANA_S       10
#define FC_VENTANA_MAX_S   15     /* tope al extender la ventana (4 RR de 3 s = 12 s) */
#define FC_MIN_R_VENTANA   (FC_MIN_RR_VALIDOS + 1)
#define FC_MIN_RR_VALIDOS  4
#define FC_RR_MIN          63     /* 240 lpm: 0,25 s × 250 = 62,5 */
#define FC_RR_MAX          750    /* 20 lpm:  3 s   × 250. Coincide con FC_SIN_LATIDO_MAX:
                                     un intervalo ≤ 3 s es un RR medible y uno > 3 s es una
                                     pausa, sin hueco entre ambos (antes 500: 20–30 lpm no
                                     producía ni FC válida ni pausa) */
#define FC_TOLERANCIA      0.20f
#define FC_SIN_LATIDO_MAX  750    /* 3 s */

typedef struct {
    uint32_t r[FC_MAX_R];        /* instantes R (índice de muestra), circular */
    uint8_t  cabeza;             /* próxima posición a escribir */
    uint8_t  cuenta;
} fc_estado_t;

typedef struct {
    bool     valida;
    float    fc_lpm;
    uint8_t  n_rr_validos;
    uint8_t  n_rr_rechazados;
} fc_resultado_t;

void fc_iniciar(fc_estado_t *st);
void fc_agregar_latido(fc_estado_t *st, uint32_t n_r);
fc_resultado_t fc_calcular(const fc_estado_t *st, uint32_t n_ahora);
