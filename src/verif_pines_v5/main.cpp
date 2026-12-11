/*
 * Holter G11 · V5 · Fase 0 — verificación del mapa de pines (INTEGRACION_ESP32.md §4)
 * Proyecto II IEE2913 · Grupo 11 · 25-10-2026
 *
 * Programa de banco, no es el firmware: cada periférico se prueba en su pin nuevo y se mide
 * lo que la integración necesita saber antes de empezar (duración real de la lectura del HX711
 * y del refresco de la OLED, que en el documento son estimaciones).
 *
 *   pio run -e verif_pines_v5 -t upload && pio device monitor -e verif_pines_v5
 *
 * Mapa: el de lib/config/pines_portatil.h (se imprime al arrancar). Valores del protoboard:
 *   ECG AD8232 OUT → 34 · LO+ → 4 · LO− → 16
 *   HX711 DT → 33 · SCK → 25 (canal B, ganancia 32: 26 pulsos)
 *   Batería (divisor 30 k / 7,5 k) → 32
 *   OLED SSD1306 0x3C → SDA 21 · SCL 22
 *   Vibrador (gate del AO3400A, 10 k a GND) → 27
 *   Bomba → 14 y válvula NA → 13: se fijan en bajo (apagadas / válvula abierta) y no se tocan
 *
 * Una línea por segundo:
 *   ECG Hz, min/med/max mV | LO+ LO- | HX crudo, mmHg, Hz, t_lectura máx µs | Bat mV pin, V, % | OLED
 *
 * Comandos (una letra + Enter):
 *   v  vibra 1 s al 100 %          w  barrido 25/50/75/100 % (1 s cada uno)
 *   t  tara del HX711 (MANGUERA DESCONECTADA)
 *   a  dibuja una pantalla de alarma de ejemplo y mide display()
 *   o  apaga / enciende la OLED (modo "solo con alarma")
 *   p  pausa / reanuda la impresión
 */
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

/* ------------------------------------------------------------------ pines */
#include "pines_portatil.h"        /* protoboard o -D MAPA_PCB (env verif_pines_pcb) */
#define PIN_LO_MAS     PIN_LO_P
#define PIN_LO_MENOS   PIN_LO_N
#define PIN_VALVULA    PIN_PURGA

/* ------------------------------------------------------------------ constantes */
#define FS_ECG_HZ        250
#define PERIODO_US       (1000000UL / FS_ECG_HZ)
#define HX_PULSOS        26                 /* canal B, ganancia 32 (igual que v4)       */
#define HX_K_CUENTAS     (-29590.0f)        /* cuentas/mmHg, calibración del 21-10-2026  */
#define DIVISOR_BAT      ((30000.0f + 7500.0f) / 7500.0f)   /* = 5,0; SIN el factor 1,097 */
#define OLED_ADDR        0x3C
#define VIB_CANAL        0
#define VIB_FREC_HZ      20000              /* sobre el rango audible                    */
#define VIB_BITS         8

Adafruit_SSD1306 oled(128, 64, &Wire, -1);
static bool oled_ok = false, oled_encendida = true;
static uint32_t oled_ultimo_us = 0;          /* duración del último display()             */

static portMUX_TYPE mux_hx = portMUX_INITIALIZER_UNLOCKED;

/* ------------------------------------------------------------------ vibrador (LEDC) */
static void vib_iniciar()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_VIBRADOR, VIB_FREC_HZ, VIB_BITS);
#else
    ledcSetup(VIB_CANAL, VIB_FREC_HZ, VIB_BITS);
    ledcAttachPin(PIN_VIBRADOR, VIB_CANAL);
#endif
}

static void vib_duty(uint8_t d)
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(PIN_VIBRADOR, d);
#else
    ledcWrite(VIB_CANAL, d);
#endif
}

/* ------------------------------------------------------------------ HX711 sin espera */
/* Solo se llama cuando DT ya está en bajo (dato listo): no hay espera activa. */
static int32_t hx_leer_listo()
{
    uint32_t v = 0;
    portENTER_CRITICAL(&mux_hx);            /* SCK en alto > 60 µs apagaría el HX711      */
    for (int i = 0; i < 24; i++) {
        digitalWrite(PIN_HX_SCK, HIGH);
        delayMicroseconds(1);
        v = (v << 1) | (uint32_t)digitalRead(PIN_HX_DT);
        digitalWrite(PIN_HX_SCK, LOW);
        delayMicroseconds(1);
    }
    for (int i = 24; i < HX_PULSOS; i++) {  /* fijan canal y ganancia de la próxima      */
        digitalWrite(PIN_HX_SCK, HIGH);
        delayMicroseconds(1);
        digitalWrite(PIN_HX_SCK, LOW);
        delayMicroseconds(1);
    }
    portEXIT_CRITICAL(&mux_hx);
    if (v & 0x800000) v |= 0xFF000000;      /* extensión de signo                         */
    return (int32_t)v;
}

/* ------------------------------------------------------------------ estado */
static int32_t  hx_ultimo = 0;
static double   hx_offset = 0;
static bool     hx_tarado = false;
static uint32_t hx_n_seg = 0, hx_t_max_us = 0, hx_t_max_total_us = 0;
static double   hx_suma_tara = 0;
static uint16_t hx_n_tara = 0;               /* > 0: tara en curso (20 lecturas)          */
static uint8_t  hx_n_descartar = 2;          /* primeras lecturas tras encender            */

static int32_t  ecg_min = INT32_MAX, ecg_max = INT32_MIN;
static int64_t  ecg_suma = 0;
static uint32_t ecg_n = 0, lazo_atraso_max_us = 0;

static uint32_t bat_mv_pin = 0;

static bool     imprimir = true;
static uint32_t vib_fin_ms = 0;              /* 0 = sin pulso en curso                   */
static int8_t   barrido_paso = -1;           /* -1 = sin barrido                         */
static uint32_t barrido_t_ms = 0;

/* ------------------------------------------------------------------ batería (temporal) */
/* Tabla del compañero (Li-ion 2S). En la fase 3 pasa al módulo puro lib/bateria con test. */
static float bat_porcentaje(float v)
{
    if (v >= 8.40f) return 100;
    if (v >= 8.20f) return 95;
    if (v >= 8.00f) return 90;
    if (v >= 7.80f) return 80;
    if (v >= 7.60f) return 70;
    if (v >= 7.40f) return 45;
    if (v >= 7.20f) return 25;
    if (v >= 7.00f) return 15;
    if (v >= 6.60f) return 5;
    if (v <  6.00f) return 0;
    return (v - 6.0f) / (6.6f - 6.0f) * 5.0f;
}

/* ------------------------------------------------------------------ OLED */
static void oled_mostrar(const char *l1, const char *l2, const char *l3)
{
    if (!oled_ok) return;
    oled.clearDisplay();
    oled.setTextColor(SSD1306_WHITE);
    oled.setTextSize(1); oled.setCursor(0, 0);  oled.print(l1);
    oled.setTextSize(2); oled.setCursor(0, 20); oled.print(l2);
    oled.setTextSize(1); oled.setCursor(0, 52); oled.print(l3);
    uint32_t t0 = micros();
    oled.display();
    oled_ultimo_us = micros() - t0;
}

static void oled_on_off(bool on)
{
    if (!oled_ok) return;
    oled.ssd1306_command(on ? SSD1306_DISPLAYON : SSD1306_DISPLAYOFF);
    oled_encendida = on;
}

static void i2c_escanear()
{
    Serial.print("# I2C (21/22):");
    int n = 0;
    for (uint8_t a = 1; a < 127; a++) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) { Serial.printf(" 0x%02X", a); n++; }
    }
    Serial.println(n ? "" : " ningún dispositivo (revisar cableado y pull-ups)");
}

/* ------------------------------------------------------------------ comandos */
static void atender_serie()
{
    while (Serial.available()) {
        char c = (char)Serial.read();
        switch (c) {
        case 'v': vib_duty(255); vib_fin_ms = millis() + 1000; barrido_paso = -1;
                  Serial.println("# vibrador 100 % durante 1 s"); break;
        case 'w': barrido_paso = 0; barrido_t_ms = millis(); vib_fin_ms = 0;
                  Serial.println("# barrido 25/50/75/100 %"); break;
        case 't': hx_suma_tara = 0; hx_n_tara = 20;
                  Serial.println("# tara: la manguera debe estar DESCONECTADA"); break;
        case 'a': if (!oled_encendida) oled_on_off(true);
                  oled_mostrar("ALARMA  prio ALTA", "FC ALTA", "sin confirmar   +1");
                  Serial.printf("# OLED: display() tardo %lu us\n", (unsigned long)oled_ultimo_us); break;
        case 'o': oled_on_off(!oled_encendida);
                  Serial.printf("# OLED %s\n", oled_encendida ? "encendida" : "apagada"); break;
        case 'p': imprimir = !imprimir; break;
        default: break;
        }
    }
}

static void atender_vibrador(uint32_t ahora_ms)
{
    if (vib_fin_ms && (int32_t)(ahora_ms - vib_fin_ms) >= 0) { vib_duty(0); vib_fin_ms = 0; }
    if (barrido_paso >= 0 && ahora_ms - barrido_t_ms >= 1000UL * barrido_paso) {
        static const uint8_t duty[4] = {64, 128, 191, 255};
        if (barrido_paso < 4) {
            vib_duty(duty[barrido_paso]);
            Serial.printf("# vibrador %d %%\n", 25 * (barrido_paso + 1));
            barrido_paso++;
        } else {
            vib_duty(0); barrido_paso = -1;
        }
    }
}

/* ------------------------------------------------------------------ setup / loop */
void setup()
{
    /* Primero los actuadores, en su estado seguro */
    pinMode(PIN_VIBRADOR, OUTPUT); digitalWrite(PIN_VIBRADOR, LOW);
    pinMode(PIN_BOMBA, OUTPUT);    digitalWrite(PIN_BOMBA, LOW);
    pinMode(PIN_VALVULA, OUTPUT);  digitalWrite(PIN_VALVULA, LOW);   /* NA: sin energía = abierta */
    pinMode(PIN_BLOQUEO, OUTPUT);  digitalWrite(PIN_BLOQUEO, LOW);   /* NA: sin energía = abierta */
    pinMode(PIN_HX_SCK, OUTPUT);   digitalWrite(PIN_HX_SCK, LOW);    /* idle en bajo             */
    pinMode(PIN_HX_DT, INPUT);
    pinMode(PIN_LO_MAS, INPUT);
    pinMode(PIN_LO_MENOS, INPUT);
    analogSetPinAttenuation(PIN_ECG, ADC_11db);
    analogSetPinAttenuation(PIN_BATERIA, ADC_11db);

    Serial.setTxBufferSize(1024);           /* que imprimir no bloquee el lazo            */
    Serial.begin(115200);
    delay(300);
    Serial.println("\n# Holter V5 · fase 0 · verificación de pines");
    Serial.printf("# mapa %s | ECG %d LO+ %d LO- %d bat %d | HX711 DT %d SCK %d | OLED SDA %d SCL %d | "
                  "vibrador %d | bomba %d purga %d bloqueo %d (fijos en bajo)\n",
                  MAPA_PINES_NOMBRE, PIN_ECG, PIN_LO_P, PIN_LO_N, PIN_BATERIA, PIN_HX_DT, PIN_HX_SCK, PIN_SDA, PIN_SCL,
                  PIN_VIBRADOR, PIN_BOMBA, PIN_PURGA, PIN_BLOQUEO);

    Wire.begin(PIN_SDA, PIN_SCL, 400000);
    i2c_escanear();
    oled_ok = oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
    Serial.printf("# OLED 0x%02X: %s\n", OLED_ADDR, oled_ok ? "ok" : "NO RESPONDE");
    oled_mostrar("Holter V5 - fase 0", "PINES", "vibrando 1 s...");
    if (oled_ok) Serial.printf("# OLED: display() tardo %lu us\n", (unsigned long)oled_ultimo_us);

    vib_iniciar();
    vib_duty(255); vib_fin_ms = millis() + 1000;   /* aceptación: vibra 1 s al arrancar */

    hx_suma_tara = 0; hx_n_tara = 20;              /* tara inicial (~1,7 s a 11,5 Hz)   */
    Serial.println("# tara inicial del HX711: la manguera debe estar DESCONECTADA");
}

void loop()
{
    static uint32_t t_sig_us = micros();
    static uint32_t t_seg_ms = millis();

    /* Lazo de 250 Hz, como el firmware: ECG en cada tick, HX711 solo si hay dato listo */
    uint32_t ahora_us = micros();
    if ((int32_t)(ahora_us - t_sig_us) < 0) return;
    uint32_t atraso = ahora_us - t_sig_us;
    if (atraso > lazo_atraso_max_us) lazo_atraso_max_us = atraso;
    t_sig_us += PERIODO_US;

    int32_t mv = (int32_t)analogReadMilliVolts(PIN_ECG);
    if (mv < ecg_min) ecg_min = mv;
    if (mv > ecg_max) ecg_max = mv;
    ecg_suma += mv; ecg_n++;

    if (digitalRead(PIN_HX_DT) == LOW) {
        uint32_t t0 = micros();
        hx_ultimo = hx_leer_listo();
        uint32_t dt = micros() - t0;
        if (dt > hx_t_max_us) hx_t_max_us = dt;
        if (dt > hx_t_max_total_us) hx_t_max_total_us = dt;
        hx_n_seg++;
        if (hx_n_descartar) {
            hx_n_descartar--;                /* al encender está en el canal A: estas lecturas
                                                solo lo pasan al canal B (como en v4)        */
        } else if (hx_n_tara) {
            hx_suma_tara += hx_ultimo;
            if (--hx_n_tara == 0) {
                hx_offset = hx_suma_tara / 20.0; hx_tarado = true;
                Serial.printf("# tara: offset %.0f cuentas · saturacion ~%.0f mmHg\n",
                              hx_offset, (-8388608.0 - hx_offset) / HX_K_CUENTAS);
            }
        }
    }

    uint32_t ahora_ms = millis();
    atender_vibrador(ahora_ms);
    atender_serie();

    if (ahora_ms - t_seg_ms < 1000) return;
    t_seg_ms += 1000;

    /* Una lectura de batería por segundo, dentro del lazo (como en la fase 3) */
    bat_mv_pin = analogReadMilliVolts(PIN_BATERIA);
    float v_bat = bat_mv_pin / 1000.0f * DIVISOR_BAT;
    float mmhg  = hx_tarado ? (float)((hx_ultimo - hx_offset) / HX_K_CUENTAS) : NAN;

    if (imprimir) {
        Serial.printf("ECG %3lu Hz %4ld/%4ld/%4ld mV  LO %d%d | HX %8ld %6.1f mmHg %2lu Hz %3lu us(max %3lu) "
                      "| BAT %4lu mV pin %5.2f V %3.0f %% | lazo atraso max %lu us | OLED %s\n",
                      (unsigned long)ecg_n, (long)ecg_min, (long)(ecg_n ? ecg_suma / (int64_t)ecg_n : 0), (long)ecg_max,
                      digitalRead(PIN_LO_MAS), digitalRead(PIN_LO_MENOS),
                      (long)hx_ultimo, mmhg, (unsigned long)hx_n_seg,
                      (unsigned long)hx_t_max_us, (unsigned long)hx_t_max_total_us,
                      (unsigned long)bat_mv_pin, v_bat, bat_porcentaje(v_bat),
                      (unsigned long)lazo_atraso_max_us,
                      !oled_ok ? "falla" : (oled_encendida ? "on" : "off"));
    }
    ecg_min = INT32_MAX; ecg_max = INT32_MIN; ecg_suma = 0; ecg_n = 0;
    hx_n_seg = 0; hx_t_max_us = 0; lazo_atraso_max_us = 0;
    /* El formateo y la impresión no son parte del lazo real: no cuentan como atraso */
    t_sig_us = micros() + PERIODO_US;
}
