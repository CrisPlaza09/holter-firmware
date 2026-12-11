/*
 * Holter V5 · prueba de presión con inflado manual, sin ECG ni BLE
 * Proyecto II IEE2913 · Grupo 11 · 25-10-2026
 *
 * Maniobra: con la pera se infla hasta ≥ 160 mmHg, se suelta y se deja desinflar por la purga.
 * Al bajar de 30 mmHg la ESP32 analiza lo guardado y muestra PAS/PAD/PAM y el pulso en la OLED
 * y por serie. Todo el camino (tara, filtro de lecturas corruptas, lib/fsm_presion, buffer y
 * lib/osc) es lib/medicion_pa: el MISMO código que corre en portatil_v5, así que lo que se
 * valide aquí vale para el firmware integrado (test nativo: test_medicion_pa, con las capturas
 * brazo1 y brazo2).
 *
 *   pio run -e prueba_presion_v5 -t upload && pio device monitor -e prueba_presion_v5
 *
 * Pines V5: HX711 DT 33 / SCK 25 (canal B, ganancia 32) · OLED 21/22 · bomba 14 y válvula 13 en
 * bajo. Con -D USAR_VALVULA (solo si la válvula NA está en el circuito neumático): la válvula se
 * cierra con la tara lista, en reposo e inflando/desinflando, y se abre al terminar, al abortar
 * y hasta el rearme (< 10 mmHg). Ojo: en reposo queda energizada todo el tiempo.
 *
 * El lazo imita al de portatil_v5: un tick cada 4 ms (250 Hz) y el HX711 se lee solo si DT ya
 * está en bajo. La OLED muestra la maniobra y el resultado (solo en esta prueba: en el firmware
 * V5 la OLED se enciende únicamente con alarmas, INTEGRACION_ESP32.md §5.4).
 *
 * Salida por serie: mismo formato que v4 ("# CAPTURA INICIO …", "C,t_ms,crudo,mmHg",
 * "# CAPTURA FIN …", "# OSC …"), para comparar con tools/oscilometria.py sobre la misma captura.
 *
 * Comandos (letra + Enter):
 *   t   tara (MANGUERA DESCONECTADA)        c   activa / desactiva las líneas C (CSV)
 *   a   aborta la medición en curso         p   activa / desactiva el monitoreo (1 por s)
 */
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "medicion_pa.h"

/* ------------------------------------------------------------------ pines V5 */
#define PIN_HX_DT    33
#define PIN_HX_SCK   25
#define PIN_SDA      21
#define PIN_SCL      22
#define PIN_BOMBA    14
#define PIN_VALVULA  13
#define PIN_VIBRADOR 27
#define HX_PULSOS    26                      /* canal B, ganancia 32                       */
#define PERIODO_US   4000                    /* 250 Hz, como portatil_v5                   */

static const uint16_t BUF_MAX = 4000;        /* 348 s a 11,5 Hz                             */
static float buf_p[BUF_MAX], buf_o[BUF_MAX];
static osc_trabajo_t trabajo;
static medicion_pa_t med;
static portMUX_TYPE mux_hx = portMUX_INITIALIZER_UNLOCKED;

static bool csv = true, monitoreo = true;
static bool hay_resultado = false;           /* para la OLED */
static osc_resultado_t ultimo;
static resultado_presion_t ultimo_contrato;
static uint32_t hx_max_us = 0, hx_por_s = 0, hx_cuenta = 0;

Adafruit_SSD1306 oled(128, 64, &Wire, -1);
static bool oled_ok = false;

/* ------------------------------------------------------------------ HX711 */
static int32_t hx_leer_listo()
{
    uint32_t v = 0;
    portENTER_CRITICAL(&mux_hx);             /* SCK en alto > 60 µs apagaría el HX711       */
    for (int i = 0; i < 24; i++) {
        digitalWrite(PIN_HX_SCK, HIGH);
        delayMicroseconds(1);
        v = (v << 1) | (uint32_t)digitalRead(PIN_HX_DT);
        digitalWrite(PIN_HX_SCK, LOW);
        delayMicroseconds(1);
    }
    for (int i = 24; i < HX_PULSOS; i++) {
        digitalWrite(PIN_HX_SCK, HIGH);
        delayMicroseconds(1);
        digitalWrite(PIN_HX_SCK, LOW);
        delayMicroseconds(1);
    }
    portEXIT_CRITICAL(&mux_hx);
    if (v & 0x800000) v |= 0xFF000000;
    return (int32_t)v;
}

static void valvula_cerrada(bool cerrada)
{
#ifdef USAR_VALVULA
    digitalWrite(PIN_VALVULA, cerrada ? HIGH : LOW);   /* NA: energizada = cerrada */
#else
    (void)cerrada;
#endif
}

/* ------------------------------------------------------------------ OLED */
static const char *nombre_resultado(uint8_t c)
{
    static const char *n[] = {"correcta", "movimiento", "sobrepresion", "tiempo maximo",
                              "sin oscilaciones", "abortada", "inflar mas"};
    return c < sizeof(n) / sizeof(n[0]) ? n[c] : "?";
}

static void oled_pantalla()
{
    if (!oled_ok) return;
    char grande[16], l1[24], l3[24];
    const fp_estado_t e = med.fsm.estado;
    snprintf(grande, sizeof grande, "%d", (int)lroundf(med.p_actual));
    if (med.analizando) {
        snprintf(l1, sizeof l1, "CALCULANDO...");
        snprintf(l3, sizeof l3, "no mover el brazo");
    } else if (e == FP_INFLANDO) {
        snprintf(l1, sizeof l1, "INFLANDO  mmHg");
        snprintf(l3, sizeof l3, med.fsm.objetivo ? "OK: soltar la pera" : "inflar hasta %d", (int)med.fsm.c.p_objetivo);
    } else if (e == FP_DESINFLANDO) {
        snprintf(l1, sizeof l1, "DESINFLANDO  mmHg");
        snprintf(l3, sizeof l3, "NO MOVER EL BRAZO");
    } else if (hay_resultado && ultimo_contrato.codigo == PRES_OK) {
        snprintf(l1, sizeof l1, "PRESION #%u  mmHg", med.n_medicion);
        snprintf(grande, sizeof grande, "%d/%d", (int)lroundf(ultimo.pas), (int)lroundf(ultimo.pad));
        snprintf(l3, sizeof l3, "PAM %d  pulso %d", (int)lroundf(ultimo.pam), (int)lroundf(ultimo.pulso_lpm));
    } else if (hay_resultado) {
        snprintf(l1, sizeof l1, "MEDICION #%u FALLIDA", med.n_medicion);
        snprintf(grande, sizeof grande, "ERROR");
        snprintf(l3, sizeof l3, "%s", nombre_resultado(ultimo_contrato.codigo));
    } else {
        snprintf(l1, sizeof l1, med.tarado ? "LISTO  mmHg" : "TARANDO...");
        snprintf(l3, sizeof l3, "inflar hasta %d", (int)med.fsm.c.p_objetivo);
    }
    if ((e == FP_LISTA || e == FP_ABORTADA) && med.p_actual >= med.fsm.c.p_rearme && !med.analizando)
        snprintf(l3 + strlen(l3), sizeof l3 - strlen(l3), " >%d", (int)med.fsm.c.p_rearme);

    oled.clearDisplay();
    oled.setTextColor(SSD1306_WHITE);
    oled.setTextSize(1); oled.setCursor(0, 0);  oled.print(l1);
    oled.setTextSize(3); oled.setCursor(0, 18); oled.print(grande);
    oled.setTextSize(1); oled.setCursor(0, 54); oled.print(l3);
    oled.display();   /* ~25 ms (ESTIMADO): el dato del HX711 dura ~87 ms, no se pierde */
}

/* ------------------------------------------------------------------ salida de medicion_pa */
static void atender(const medicion_pa_salida_t *s, int32_t crudo, uint32_t ahora)
{
    if (s->tara_lista) {
        Serial.printf("# tara: offset %.0f cuentas · saturacion ~%.0f mmHg\n", med.offset,
                      (-8388608.0 - med.offset) / med.c.k_cuentas);
        valvula_cerrada(true);
    }
    if (s->descartada) Serial.printf("# descartada: crudo %ld\n", (long)crudo);
    switch (s->evento) {
    case FP_EV_INICIO:
        hay_resultado = false;
        Serial.printf("# CAPTURA INICIO nombre=v5_auto_%03u k=%.1f offset=%.0f\n", med.n_medicion, med.c.k_cuentas, med.offset);
        Serial.println("# t_ms,crudo,mmHg");
        break;
    case FP_EV_OBJETIVO:   Serial.printf("# objetivo de %.0f mmHg alcanzado: soltar la pera\n", med.fsm.c.p_objetivo); break;
    case FP_EV_DESINFLADO: Serial.printf("# desinflando desde %.1f mmHg: no mover el brazo\n", med.fsm.p_max); break;
    case FP_EV_ABORTO:
        valvula_cerrada(false);
        Serial.printf("# ABORTADA (%s) en %.1f mmHg: se descartan %u muestras\n",
                      fsm_presion_motivo_nombre(med.fsm.motivo), med.p_actual, med.n_buf);
        break;
    case FP_EV_REARME:     valvula_cerrada(true); Serial.println("# listo para otra medición"); break;
    default: break;
    }
    if (csv && s->muestra_valida && (medicion_pa_midiendo(&med) || s->evento == FP_EV_FIN))
        Serial.printf("C,%lu,%ld,%.3f\n", (unsigned long)(ahora - med.t0_ms), (long)crudo, med.p_actual);
    if (s->hay_resultado) { hay_resultado = true; ultimo_contrato = s->resultado; memset(&ultimo, 0, sizeof ultimo); }
    if (s->analizar) {
        valvula_cerrada(false);
        const float dur = (ahora - med.t0_ms) / 1000.0f;
        Serial.printf("# CAPTURA FIN: %u muestras en %.1f s (%.1f muestras/s), %lu descartadas\n",
                      med.n_buf, dur, med.n_buf / fmaxf(dur, 0.001f), (unsigned long)med.descartadas);
        float fs; uint32_t i0, i1;
        const uint32_t t0 = micros();
        medicion_pa_analizar(&med, &trabajo, 0.0f, &ultimo_contrato, &ultimo, &fs, &i0, &i1);
        const float t_ms = (micros() - t0) / 1000.0f;
        hay_resultado = true;
        Serial.printf("# OSC codigo=%s PAS=%.1f PAD=%.1f PAM=%.1f pulso=%.1f latidos=%u rechazados=%u "
                      "irregularidad=%.3f tasa=%.2f fs=%.3f segmento=%lu-%lu t_calculo_ms=%.1f\n",
                      osc_codigo_nombre(ultimo.codigo), ultimo.pas, ultimo.pad, ultimo.pam, ultimo.pulso_lpm,
                      ultimo.n_latidos, ultimo.n_rechazados, ultimo.irregularidad, ultimo.tasa_mmhg_s, fs,
                      (unsigned long)i0, (unsigned long)i1, t_ms);
        if (ultimo.codigo == OSC_OK)
            Serial.printf("# RESULTADO #%u: %.0f/%.0f mmHg (PAM %.0f), pulso %.0f lpm\n", med.n_medicion,
                          ultimo.pas, ultimo.pad, ultimo.pam, ultimo.pulso_lpm);
        else
            Serial.printf("# RESULTADO #%u: sin resultado (%s)\n", med.n_medicion, nombre_resultado(ultimo_contrato.codigo));
    }
}

/* ------------------------------------------------------------------ comandos */
static void atender_serie()
{
    while (Serial.available()) {
        medicion_pa_salida_t s;
        switch ((char)Serial.read()) {
        case 't':
            if (medicion_pa_tara(&med)) Serial.println("# tara: la manguera debe estar DESCONECTADA");
            else Serial.println("# no se tara durante una medición");
            break;
        case 'a': if (medicion_pa_abortar(&med, 0, &s)) atender(&s, 0, millis()); break;
        case 'c': csv = !csv; Serial.printf("# CSV %s\n", csv ? "on" : "off"); break;
        case 'p': monitoreo = !monitoreo; break;
        default: break;
        }
    }
}

/* ------------------------------------------------------------------ setup / loop */
void setup()
{
    pinMode(PIN_VIBRADOR, OUTPUT); digitalWrite(PIN_VIBRADOR, LOW);
    pinMode(PIN_BOMBA, OUTPUT);    digitalWrite(PIN_BOMBA, LOW);
    pinMode(PIN_VALVULA, OUTPUT);  digitalWrite(PIN_VALVULA, LOW);   /* abierta hasta tener tara */
    pinMode(PIN_HX_SCK, OUTPUT);   digitalWrite(PIN_HX_SCK, LOW);
    pinMode(PIN_HX_DT, INPUT);

    Serial.setTxBufferSize(2048);
    Serial.begin(115200);
    delay(300);
    Serial.println("\n# Holter V5 · prueba de presión con inflado manual (lib/medicion_pa)");

    Wire.begin(PIN_SDA, PIN_SCL, 400000);
    oled_ok = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
    Serial.printf("# OLED %s\n", oled_ok ? "ok" : "NO RESPONDE (sigue solo por serie)");

    medicion_pa_config_t c = medicion_pa_config_defecto();
    medicion_pa_iniciar(&med, &c, buf_p, buf_o, BUF_MAX, 0, 1);
    Serial.printf("# maniobra: inflar hasta >= %.0f mmHg, soltar; se analiza al bajar de %.0f\n",
                  c.fsm.p_objetivo, c.fsm.p_fin);
    Serial.println("# tara inicial: la manguera debe estar DESCONECTADA");
}

void loop()
{
    static uint32_t proximo = micros() + PERIODO_US;
    static uint32_t t_oled = 0, t_mon = 0;
    while ((int32_t)(micros() - proximo) < 0) { }
    proximo += PERIODO_US;

    const uint32_t ahora = millis();
    if (digitalRead(PIN_HX_DT) == LOW) {
        const uint32_t t0 = micros();
        const int32_t crudo = hx_leer_listo();
        const uint32_t dt = micros() - t0;
        if (dt > hx_max_us) hx_max_us = dt;
        hx_cuenta++;
        medicion_pa_salida_t s;
        medicion_pa_muestra(&med, crudo, ahora, ahora, 0.0f, &s);
        atender(&s, crudo, ahora);
    }
    atender_serie();
    if (ahora - t_oled >= 500) { t_oled = ahora; oled_pantalla(); proximo = micros() + PERIODO_US; }
    if (ahora - t_mon >= 1000) {
        t_mon = ahora;
        hx_por_s = hx_cuenta; hx_cuenta = 0;
        if (monitoreo && !medicion_pa_midiendo(&med) && med.tarado)
            Serial.printf("# %s %.1f mmHg · %u lecturas/s · lectura máx %u us\n", fsm_presion_estado_nombre(med.fsm.estado),
                          med.p_actual, (unsigned)hx_por_s, (unsigned)hx_max_us);
    }
}
