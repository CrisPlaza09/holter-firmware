#pragma once
/* bateria.h — Estimación del estado de la batería Li-ion 2S (PWR, V5). Módulo puro.
 *
 * Entrada: una lectura por segundo de analogReadMilliVolts(32), la tensión en el pin del ADC
 * después del módulo divisor 30 k / 7,5 k. Calibración lineal:
 *     V_bat [mV] = ganancia · mV_pin + offset_mv
 * Por defecto ganancia = (30 + 7,5) / 7,5 = 5,0 y offset 0 (divisor ideal). El factor 1,097 de
 * Estimador_SoC.ino corregía la lectura cruda (raw·3,3/4095), que no es lineal; con
 * analogReadMilliVolts esa corrección ya no aplica y la calibración se rehace con multímetro
 * (bateria_calibrar_2p, con dos tensiones medidas; fase 3 de INTEGRACION_ESP32.md).
 *
 * Promedio móvil de `n_promedio` lecturas (20 s por defecto): el ruido del ADC es de algunos
 * mV y la batería cambia en minutos. Con `congelar` (bomba o válvula activas) la lectura se
 * descarta: bajo carga la tensión cae y no representa la carga restante.
 *
 * Estado de carga: tabla de Estimador_SoC.ino (celda 18650 ×2), escalonada como en el
 * original, y la interpolación lineal de 6,0 a 6,6 V (0 a 5 %).
 *
 * Batería baja (alarma ALM_BATERIA): se declara bajo v_baja_mv y se levanta sobre
 * v_recupera_mv (histéresis de 200 mV para que el ruido no la haga oscilar). Umbral
 * PROVISIONAL de 7,0 V (15 %): el riel de 6 V de bomba y válvula necesita ≥ 6,4–6,5 V, así
 * que la presión deja de ser posible antes de que la batería se agote (§7.4).
 *
 * V12 (PWR-6): batería CRÍTICA bajo v_critica_mv (6,4 V = 3,2 V/celda, ESTIMACIÓN a verificar con
 * la curva de descarga): dispara el apagado seguro (ALM_BATERIA_CRITICA, 30 s). Para no apagar el
 * equipo por una lectura mala (divisor suelto, sin calibrar), un promedio bajo v_plausible_mv (5,0 V:
 * en 2S el BMS ya habría cortado) se toma como lectura DESCONOCIDA, no como crítica.
 *
 * Sin batería: si el promedio queda bajo v_presente_mv (3 V; el pin flotando o sin divisor),
 * el estado es DESCONOCIDO y el % es BATERIA_SOC_SIN_MEDICION. */
#include <stdint.h>
#include <stdbool.h>

#define BATERIA_N_MAX              32
#define BATERIA_SOC_SIN_MEDICION   255

typedef enum { BAT_DESCONOCIDA = 0, BAT_NORMAL = 1, BAT_BAJA = 2 } bateria_estado_t;   /* = ALM_EXT_* */

typedef struct {
    float    ganancia;          /* mV de batería por mV en el pin                 */
    float    offset_mv;
    uint8_t  n_promedio;        /* ≤ BATERIA_N_MAX                                */
    uint16_t v_baja_mv, v_recupera_mv, v_presente_mv;
    uint16_t v_critica_mv;      /* V12: 6400                                      */
    uint16_t v_plausible_mv;    /* V12: 5000; bajo esto la lectura no es creíble  */
} bateria_config_t;

typedef struct {
    bateria_config_t c;
    uint16_t muestras[BATERIA_N_MAX];   /* mV de batería */
    uint8_t  n, pos;
    uint32_t suma;
    bool     baja;
    uint32_t congeladas;                /* lecturas descartadas por carga */
    uint16_t ultimo_pin;                /* mV en el pin de la última lectura (para calibrar) */
} bateria_t;

bateria_config_t bateria_config_defecto(void);
void bateria_iniciar(bateria_t *b, const bateria_config_t *c);

/* Una lectura (mV en el pin). Con congelar = true se descarta. */
void bateria_agregar(bateria_t *b, uint16_t mv_pin, bool congelar);

/* Promedio de la tensión de batería (mV); 0 sin lecturas. */
uint16_t bateria_tension_mv(const bateria_t *b);
/* % de carga (0–100) o BATERIA_SOC_SIN_MEDICION. */
uint8_t  bateria_soc(const bateria_t *b);
bateria_estado_t bateria_estado(const bateria_t *b);

/* V12: condición de batería crítica (valores ALM_EXT_*: 0 desconocida, 1 normal, 2 crítica) */
uint8_t bateria_critica(const bateria_t *b);

/* Tabla de Estimador_SoC.ino (V → %), expuesta para el test. */
float bateria_porcentaje_li2s(float v);

/* Calibración con dos puntos: lecturas del pin (mV) y tensiones de batería medidas con el
 * multímetro (mV). Ajusta ganancia y offset; devuelve false si los puntos no sirven. */
bool bateria_calibrar_2p(bateria_config_t *c, float pin1, float vbat1, float pin2, float vbat2);
