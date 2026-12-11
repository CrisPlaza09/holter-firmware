#pragma once
/* pines_portatil.h — Mapa de pines de la unidad móvil (portátil), único lugar donde se definen.
 *
 * Dos mapas, elegidos al compilar:
 *   - por defecto: el del protoboard (V5–V7, INTEGRACION_ESP32.md §4);
 *   - -D MAPA_PCB: el de la PCB de una cara (23-11-2026, docs/PINES_PCB.md), pensado para que
 *     cada lado de la DevKit atienda solo a los módulos que tiene al frente y sin cruces.
 *
 * Al final hay comprobaciones en tiempo de compilación (static_assert): pines repetidos, señales
 * analógicas fuera del ADC1 (el ADC2 no funciona con BLE), salidas en pines solo de entrada
 * (34–39) y pines prohibidos (flash 6–11, strapping 0/2/12/15 salvo el LED de la placa, UART0 1/3).
 * Si un mapa viola algo, el firmware NO compila. */

#ifdef MAPA_PCB
/* ------------------------------------------------------------------ PCB (23-11-2026) */
#define MAPA_PINES_NOMBRE   "PCB"
/* lado izquierdo de la DevKit (J2) */
#define PIN_BATERIA    36   /* J2_3  divisor de batería (ADC1_CH0, solo entrada)        */
#define PIN_LO_P       34   /* J2_5  AD8232 LO+ (solo entrada, sin pull interna)        */
#define PIN_LO_N       35   /* J2_6  AD8232 LO− (solo entrada, sin pull interna)        */
#define PIN_ECG        32   /* J2_7  AD8232 OUTPUT (ADC1_CH4)                           */
#define PIN_PURGA      26   /* J2_10 solenoide NA de purga rápida                      */
#define PIN_BLOQUEO    27   /* J2_11 solenoide NA de bloqueo (antes del pitutito)       */
#define PIN_BOMBA      14   /* J2_12 bomba                                              */
#define PIN_VIBRADOR   13   /* J2_15 motor vibrador (PWM 20 kHz)                        */
/* lado derecho de la DevKit (J3) */
#define PIN_SCL        23   /* J3_2  OLED SCL                                           */
#define PIN_SDA        22   /* J3_3  OLED SDA                                           */
#define PIN_SD_CS      21   /* J3_6  microSD CS (pull-up de 10 kΩ en la placa)          */
#define PIN_SD_MOSI    19   /* J3_8  microSD MOSI                                       */
#define PIN_SD_SCK     18   /* J3_9  microSD CLK                                        */
#define PIN_SD_MISO     5   /* J3_10 microSD MISO (strapping: en alto al arrancar)      */
#define PIN_HX_SCK     16   /* J3_12 HX711 SCK (en reposo en bajo)                      */
#define PIN_HX_DT       4   /* J3_13 HX711 DT                                           */
#else
/* ------------------------------------------------------------------ protoboard (V5–V7) */
#define MAPA_PINES_NOMBRE   "protoboard"
#define PIN_ECG        34
#define PIN_LO_P        4
#define PIN_LO_N       16
#define PIN_HX_DT      33
#define PIN_HX_SCK     25
#define PIN_BATERIA    32
#define PIN_SDA        21
#define PIN_SCL        22
#define PIN_VIBRADOR   27
#define PIN_BOMBA      14
#define PIN_PURGA      13   /* solenoide NA de purga rápida               */
#define PIN_BLOQUEO    26   /* V6: solenoide NA antes del pitutito        */
#define PIN_SD_CS       5
#define PIN_SD_SCK     18
#define PIN_SD_MISO    19
#define PIN_SD_MOSI    23
#endif

#define PIN_LED_PLACA   2   /* LED azul de la DevKit (no sale a la placa)  */

/* ------------------------------------------------------------------ comprobaciones */
#ifdef __cplusplus
namespace pines_portatil {

enum Uso { ENTRADA_DIG, ENTRADA_ADC, SALIDA, BIDIR };

struct Pin { int gpio; Uso uso; const char *nombre; };

static constexpr Pin MAPA[] = {
    {PIN_ECG, ENTRADA_ADC, "ECG"},        {PIN_BATERIA, ENTRADA_ADC, "BATERIA"},
    {PIN_LO_P, ENTRADA_DIG, "LO+"},       {PIN_LO_N, ENTRADA_DIG, "LO-"},
    {PIN_HX_DT, ENTRADA_DIG, "HX_DT"},    {PIN_HX_SCK, SALIDA, "HX_SCK"},
    {PIN_SDA, BIDIR, "SDA"},              {PIN_SCL, SALIDA, "SCL"},
    {PIN_SD_CS, SALIDA, "SD_CS"},         {PIN_SD_SCK, SALIDA, "SD_SCK"},
    {PIN_SD_MOSI, SALIDA, "SD_MOSI"},     {PIN_SD_MISO, ENTRADA_DIG, "SD_MISO"},
    {PIN_VIBRADOR, SALIDA, "VIBRADOR"},   {PIN_BOMBA, SALIDA, "BOMBA"},
    {PIN_PURGA, SALIDA, "PURGA"},         {PIN_BLOQUEO, SALIDA, "BLOQUEO"},
    {PIN_LED_PLACA, SALIDA, "LED_PLACA"},
};
static constexpr int N = sizeof(MAPA) / sizeof(MAPA[0]);

/* C++11: constexpr de una sola expresión (el core Arduino-ESP32 2.0.17 compila con gnu++11) */
constexpr bool existe(int g) { return (g >= 0 && g <= 5) || (g >= 12 && g <= 19) || (g >= 21 && g <= 23) ||
                                      (g >= 25 && g <= 27) || (g >= 32 && g <= 36) || g == 39; }
constexpr bool es_adc1(int g) { return g >= 32 && g <= 39; }
constexpr bool solo_entrada(int g) { return g >= 34 && g <= 39; }
constexpr bool prohibido(int g) { return (g >= 6 && g <= 11) || g == 0 || g == 1 || g == 3 || g == 12 || g == 15; }

constexpr bool pin_ok(const Pin &p) {
    return existe(p.gpio) && !prohibido(p.gpio) &&
           (p.uso != ENTRADA_ADC || es_adc1(p.gpio)) &&
           (p.uso == ENTRADA_DIG || p.uso == ENTRADA_ADC || !solo_entrada(p.gpio));
}
constexpr bool todos_ok(int i) { return i >= N || (pin_ok(MAPA[i]) && todos_ok(i + 1)); }
constexpr bool distinto_desde(int i, int j) { return j >= N || (MAPA[i].gpio != MAPA[j].gpio && distinto_desde(i, j + 1)); }
constexpr bool sin_repetidos(int i) { return i >= N || (distinto_desde(i, i + 1) && sin_repetidos(i + 1)); }

static_assert(todos_ok(0), "mapa de pines: pin inexistente, prohibido, analógico fuera del ADC1 o salida en pin solo de entrada");
static_assert(sin_repetidos(0), "mapa de pines: hay un GPIO asignado a dos señales");
/* el HX711 se apaga si SCK queda en alto > 60 µs: SCK no puede ser un pin que arranque en alto */
static_assert(PIN_HX_SCK != 5, "HX711 SCK no puede ir en GPIO5 (arranca en alto)");

}  // namespace pines_portatil
#endif
