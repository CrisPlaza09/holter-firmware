#pragma once
/* bomba.h — Bomba de inflado manejada con el botón (PRE, V5). Módulo puro.
 *
 * Circuito (diseño anterior del grupo, confirmado el 26-10-2026): el botón une 3,3 V con GPIO15
 * (entrada con pull-down interno: suelto = 0, apretado = 1) y la bomba se enciende con el
 * MOSFET AO3400A en GPIO14. Así la ESP32 decide, no el botón: la bomba funciona mientras el
 * botón esté apretado y se corta sola:
 *
 *   - al llegar a p_corte (165 mmHg = objetivo 160 de fsm_presion + 5 de margen para que la
 *     FSM vea el objetivo aunque la presión baje un poco al soltar);
 *   - sobre p_sobre (250, igual que fsm_presion);
 *   - después de t_max_ms (60 s) encendida sin parar;
 *   - si no llegan lecturas del sensor por t_dato_max_ms (500 ms; el HX711 da una cada ~87 ms).
 *     Sin presión conocida no se infla.
 *   - si el llamador no la permite (sin tara, analizando, o la maniobra ya está desinflando:
 *     inflar ahí arruinaría la medición).
 *
 * Los tres primeros cortes quedan BLOQUEADOS hasta soltar el botón: mantenerlo apretado no
 * vuelve a encender la bomba (si no, oscilaría alrededor del corte). Los dos últimos solo
 * apagan mientras dure la condición.
 *
 * Antirrebote: el botón cambia de estado tras n_rebote ticks seguidos iguales (5 a 250 Hz = 20 ms). */
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    BOMBA_CORTE_NINGUNO = 0,
    BOMBA_CORTE_OBJETIVO,
    BOMBA_CORTE_SOBREPRESION,
    BOMBA_CORTE_TIEMPO,
    BOMBA_CORTE_SIN_DATO,
    BOMBA_CORTE_NO_PERMITIDA
} bomba_corte_t;

typedef struct {
    float    p_corte, p_sobre;
    uint32_t t_max_ms, t_dato_max_ms;
    uint8_t  n_rebote;
} bomba_config_t;

typedef struct {
    bomba_config_t c;
    bool     boton;              /* estado sin rebote                                   */
    uint8_t  n_igual;
    bool     encendida;
    bool     bloqueada;          /* hasta soltar el botón                               */
    bomba_corte_t ultimo_corte;  /* por qué se apagó la última vez                      */
    bool     hay_dato;
    float    p;
    uint32_t t_dato_ms, t_on_ms;
} bomba_t;

bomba_config_t bomba_config_defecto(void);
void bomba_iniciar(bomba_t *b, const bomba_config_t *c);

/* Cada lectura válida del sensor (mmHg, ya tarada). */
void bomba_presion(bomba_t *b, float p_mmhg, uint32_t t_ms);

/* Cada tick del lazo. boton_crudo: digitalRead(GPIO15). permitida: el llamador acepta inflar.
 * Devuelve si la bomba debe quedar encendida; si se apagó en este tick, *corte (si no es NULL)
 * dice por qué (BOMBA_CORTE_NINGUNO si se soltó el botón o no cambió). */
bool bomba_tick(bomba_t *b, bool boton_crudo, bool permitida, uint32_t t_ms, bomba_corte_t *corte);

const char *bomba_corte_nombre(bomba_corte_t c);
