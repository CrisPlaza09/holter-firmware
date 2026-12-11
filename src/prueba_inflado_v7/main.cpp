/*
 * Holter V7 · prueba del inflado automático (bomba con PI + válvula de purga), sin ECG ni BLE
 * Proyecto II IEE2913 · Grupo 11 · 09-11-2026
 *
 * Es prueba_presion_v5 con la bomba y la válvula manejadas por la ESP32 (lib/neumatica +
 * lib/inflado_pi), con el MISMO código que portatil_v6. Sirve para dos cosas, en este orden:
 *
 *   1. Identificar la planta (comando 'i'): la bomba a un duty FIJO, con el pitutito bloqueado,
 *      hasta 150 mmHg (o 90 s); luego apagada mientras el pitutito desinfla hasta 30 mmHg, y purga
 *      rápida. Las líneas "N,…"
 *      se guardan (monitor con log2file) y tools/sintonizar_pi.py estima K, a y la zona muerta y
 *      entrega las ganancias del PI (-D PI_KP=… -D PI_KI=… -D BOMBA_U_MIN=…).
 *   2. Medir (comando 'p'): bomba a fondo hasta 180 (con -D INFLADO_PI, rampa del PI), bomba
 *      apagada, desinflado por el pitutito, análisis con lib/osc al bajar de 30 mmHg y purga rápida.
 *      La bomba usa LEDC igual, porque la identificación ('i') necesita duty fijo; 255 = a fondo.
 *   0. Calibrar el sensor contra el manómetro (comando 'k'): 'k120' infla con el PI hasta 120 mmHg
 *      y MANTIENE (bomba apagada, las dos solenoides cerradas). Cada segundo imprime
 *      "K,crudo_medio,mmHg" con el promedio del crudo del HX711 en ese segundo: se anota junto a lo
 *      que marca el manómetro. 'a' termina y purga. Repetir en varios puntos (p. ej. 40…200).
 *
 *   pio run -e prueba_inflado_v6 -t upload && pio device monitor -e prueba_inflado_v6
 *
 * Pines V6: HX711 DT 33 / SCK 25 · OLED 21/22 · bomba 14 (PWM) · purga rápida 13 · bloqueo del
 * pitutito 26. Las dos solenoides son NA (energizada = cerrada): ver lib/neumatica/neumatica.h.
 * Sin la solenoide de bloqueo: -D SIN_BLOQUEO (el pitutito fuga también al inflar).
 *
 * Comandos (letra + Enter):
 *   p        medir (PI)                      a        abortar (bomba apagada + purga)
 *   i        identificar con duty 70 %       i40      identificar con duty 40 % (cualquier 1–100)
 *   k120     calibrar: inflar a 120 y mantener (cualquier 20–240; 'a' termina)
 *   t        tara (MANGUERA DESCONECTADA)    c        líneas C y N on/off
 *   m        monitoreo 1 por s on/off
 *
 * Salida: "C,t_ms,crudo,mmHg" (igual que v4/v5, para tools/oscilometria.py) y además, en cada
 * lectura durante la medición, "N,t_ms,mmHg,ref,u,duty,fase,bloqueo" (referencia y salida del PI,
 * duty aplicado, fase de lib/neumatica y 1 si el pitutito está bloqueado) para
 * tools/sintonizar_pi.py. Sin el PI (por defecto) y en la identificación, ref = 0: una medición
 * con 'p' sirve también como identificación con la bomba al 100 %.
 */
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "medicion_pa.h"
#include "neumatica.h"

/* ------------------------------------------------------------------ pines */
#define PIN_HX_DT    33
#define PIN_HX_SCK   25
#define PIN_SDA      21
#define PIN_SCL      22
#define PIN_BOMBA    14
#define PIN_PURGA    13                      /* solenoide NA de purga rápida               */
#define PIN_BLOQUEO  26                      /* solenoide NA antes del pitutito            */
#define PIN_VIBRADOR 27
#define HX_PULSOS    26                      /* canal B, ganancia 32                       */
#define PERIODO_US   4000                    /* 250 Hz, como portatil_v6                   */
#ifndef BOMBA_PWM_HZ
#define BOMBA_PWM_HZ 5000                    /* TIP122 (Darlington): conmuta en µs. ESTIMADO */
#endif
#define CANAL_BOMBA  2                       /* LEDC (el 0 es del vibrador en portatil_v6)  */

static const uint16_t BUF_MAX = 4000;
static float buf_p[BUF_MAX], buf_o[BUF_MAX];
static osc_trabajo_t trabajo;
static medicion_pa_t med;
static neumatica_t neu;
static neumatica_config_t neu_cfg;
static portMUX_TYPE mux_hx = portMUX_INITIALIZER_UNLOCKED;

static bool csv = true, monitoreo = true;
static bool hay_resultado = false;
static bool identificando = false;           /* la medición en curso es en lazo abierto      */
static bool calibrando = false;              /* 'k': mantener en el objetivo                 */
static int64_t cal_suma = 0;
static uint32_t cal_n = 0;
static uint8_t duty_aplicado = 0;
static bool bloqueo_energizado = false;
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

/* ------------------------------------------------------------------ actuadores */
static void bomba_iniciar()
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_BOMBA, BOMBA_PWM_HZ, 8);
    ledcWrite(PIN_BOMBA, 0);
#else
    ledcSetup(CANAL_BOMBA, BOMBA_PWM_HZ, 8);
    ledcAttachPin(PIN_BOMBA, CANAL_BOMBA);
    ledcWrite(CANAL_BOMBA, 0);
#endif
}

static void bomba_duty(uint8_t d)
{
    if (d == duty_aplicado) return;
    duty_aplicado = d;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(PIN_BOMBA, d);
#else
    ledcWrite(CANAL_BOMBA, d);
#endif
}

/* ------------------------------------------------------------------ OLED */
static const char *nombre_resultado(uint8_t c)
{
    static const char *n[] = {"correcta", "movimiento", "sobrepresion", "tiempo maximo",
                              "sin oscilaciones", "abortada", "inflado insuf."};
    return c < sizeof(n) / sizeof(n[0]) ? n[c] : "?";
}

static void oled_pantalla()
{
    if (!oled_ok) return;
    char grande[16], l1[24], l3[24];
    snprintf(grande, sizeof grande, "%d", (int)lroundf(med.p_actual));
    if (med.analizando) {
        snprintf(l1, sizeof l1, "CALCULANDO...");
        snprintf(l3, sizeof l3, "purga rapida");
    } else if (neu.fase == NEU_INFLANDO) {
        snprintf(l1, sizeof l1, "%s  mmHg", identificando ? "IDENTIFICANDO" : (neu_cfg.usar_pi ? "INFLANDO (PI)" : "INFLANDO"));
        if (neu_cfg.usar_pi) snprintf(l3, sizeof l3, "bomba %d %%  ref %d", (int)lroundf(duty_aplicado / 2.55f), (int)lroundf(neu.pi.r));
        else snprintf(l3, sizeof l3, "bomba %d %%  hasta %d", (int)lroundf(duty_aplicado / 2.55f), (int)med.fsm.c.p_objetivo);
    } else if (neu.fase == NEU_DESINFLANDO) {
        snprintf(l1, sizeof l1, calibrando ? "MANTENIENDO  mmHg" : "PITUTITO  mmHg");
        snprintf(l3, sizeof l3, calibrando ? "leer manometro" : "NO MOVER EL BRAZO");
    } else if (neu.fase == NEU_PURGANDO) {
        snprintf(l1, sizeof l1, "PURGA RAPIDA  mmHg");
        snprintf(l3, sizeof l3, "purga abierta");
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
        snprintf(l3, sizeof l3, "p: medir  i: identif.");
    }
    oled.clearDisplay();
    oled.setTextColor(SSD1306_WHITE);
    oled.setTextSize(1); oled.setCursor(0, 0);  oled.print(l1);
    oled.setTextSize(3); oled.setCursor(0, 18); oled.print(grande);
    oled.setTextSize(1); oled.setCursor(0, 54); oled.print(l3);
    oled.display();
}

/* ------------------------------------------------------------------ salida de medicion_pa */
static void atender(const medicion_pa_salida_t *s, int32_t crudo, uint32_t ahora)
{
    if (s->tara_lista)
        Serial.printf("# tara: offset %.0f cuentas · saturacion ~%.0f mmHg\n", med.offset,
                      (-8388608.0 - med.offset) / med.c.k_cuentas);
    if (s->descartada)
        Serial.printf("# aviso: lectura descartada (crudo %ld = %.1f mmHg, la anterior %.1f; van %lu)\n", (long)crudo,
                      (float)((crudo - med.offset) / med.c.k_cuentas), med.p_actual, (unsigned long)med.descartadas);
    switch (s->evento) {
    case FP_EV_INICIO:
        hay_resultado = false;
        Serial.printf("# CAPTURA INICIO nombre=v6_%s_%03u k=%.1f offset=%.0f\n", identificando ? "ident" : "pi",
                      med.n_medicion, med.c.k_cuentas, med.offset);
        if (identificando)
            Serial.printf("# IDENTIFICACION duty=%.3f (lazo abierto) hasta %.0f mmHg o 90 s\n", neu_cfg.u_lazo_abierto,
                          med.fsm.c.p_objetivo);
        else if (neu_cfg.usar_pi)
            Serial.printf("# PI kp=%.4f ki=%.4f v=%.1f e_max=%.1f u_min=%.2f objetivo=%.0f\n", neu_cfg.pi.kp, neu_cfg.pi.ki,
                          neu_cfg.pi.v_rampa, neu_cfg.pi.e_max, neu_cfg.pi.u_min, med.fsm.c.p_objetivo);
        else
            Serial.printf("# bomba a fondo hasta %.0f mmHg\n", med.fsm.c.p_objetivo);
        Serial.println("# t_ms,crudo,mmHg  |  N,t_ms,mmHg,ref,u,duty,fase");
        break;
    case FP_EV_OBJETIVO:
        Serial.printf("# objetivo de %.0f mmHg en %.1f s: bomba apagada\n", med.fsm.c.p_objetivo, (ahora - med.t0_ms) / 1000.0f);
        break;
    case FP_EV_DESINFLADO: Serial.printf("# desinflando desde %.1f mmHg: no mover el brazo\n", med.fsm.p_max); break;
    case FP_EV_ABORTO: {
        char d[320];
        medicion_pa_describir_aborto(&med, ahora, d, sizeof d);
        Serial.printf("# ABORTO medicion %u | %s | HX711 %u lecturas/s | bomba %u/255, pitutito %s\n", med.n_medicion, d,
                      (unsigned)hx_por_s, duty_aplicado, bloqueo_energizado ? "bloqueado" : "conectado");
        break;
    }
    case FP_EV_REARME: Serial.println("# listo para otra medicion"); break;
    default: break;
    }
    if (csv && s->muestra_valida && (medicion_pa_midiendo(&med) || s->evento == FP_EV_FIN)) {
        Serial.printf("C,%lu,%ld,%.3f\n", (unsigned long)(ahora - med.t0_ms), (long)crudo, med.p_actual);
        Serial.printf("N,%lu,%.2f,%.2f,%.3f,%u,%u,%u\n", (unsigned long)(ahora - med.t0_ms), med.p_actual,
                      neu.c.usar_pi && neu.pi.activo && !identificando ? neu.pi.r : 0.0f, neu.u, duty_aplicado, (unsigned)neu.fase,
                      bloqueo_energizado ? 1u : 0u);
    }
    if (s->hay_resultado) { hay_resultado = true; ultimo_contrato = s->resultado; memset(&ultimo, 0, sizeof ultimo); }
    if (s->analizar) {
        const float dur = (ahora - med.t0_ms) / 1000.0f;
        Serial.printf("# CAPTURA FIN: %u muestras en %.1f s, %lu descartadas\n", med.n_buf, dur, (unsigned long)med.descartadas);
        float fs; uint32_t i0, i1;
        const uint32_t t0 = micros();
        medicion_pa_analizar(&med, &trabajo, 0.0f, &ultimo_contrato, &ultimo, &fs, &i0, &i1);
        const float t_ms = (micros() - t0) / 1000.0f;   /* 7,8 ms en v4: aquí no hay ECG que perder */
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

/* Configura PI o lazo abierto y empieza. En la identificación el objetivo baja a 150 mmHg y el
 * inflado tiene 90 s (la bomba a duty fijo no sigue una rampa: no se quiere llegar a 180). */
static void empezar(float u_fijo, float objetivo_cal = 0.0f)
{
    medicion_pa_config_t mc = med.c;
    if (medicion_pa_midiendo(&med) || med.analizando) { Serial.println("# ya hay una medicion en curso"); return; }
    identificando = u_fijo >= 0.0f;
    calibrando = objetivo_cal > 0.0f;
    neu_cfg.u_lazo_abierto = u_fijo;
    neu.c.u_lazo_abierto = u_fijo;
    neu.c.mantener = calibrando;
    med.fsm.c.p_objetivo = calibrando ? objetivo_cal : (identificando ? 150.0f : mc.fsm.p_objetivo);
    med.fsm.c.t_max_inflado_ms = identificando ? 90000u : mc.fsm.t_max_inflado_ms;
    medicion_pa_salida_t s;
    const mpa_inicio_t r = medicion_pa_comenzar(&med, millis(), &s);
    if (r != MPA_INICIO_OK) { Serial.printf("# no se inicia: %s\n", medicion_pa_inicio_nombre(r)); return; }
    atender(&s, 0, millis());
}

static void ejecutar(const char *l)
{
    medicion_pa_salida_t s;
    switch (l[0]) {
    case 'p': empezar(-1.0f); break;
    case 'k': {
        const int p = l[1] ? atoi(l + 1) : 120;
        if (p < 20 || p > 240) { Serial.println("# presion de calibracion fuera de rango (20-240)"); break; }
        empezar(-1.0f, (float)p);
        Serial.printf("# CALIBRACION: inflar a %d mmHg y mantener; anotar el manometro junto a las lineas K; 'a' termina\n", p);
        Serial.println("# K,crudo_medio,mmHg");
        break;
    }
    case 'i': {
        int pct = l[1] ? atoi(l + 1) : 70;
        if (pct < 1 || pct > 100) { Serial.println("# duty fuera de rango (1-100)"); break; }
        empezar(pct / 100.0f);
        break;
    }
    case 'a':
        if (medicion_pa_abortar_por(&med, FP_MOTIVO_COMANDO, 0, &s)) atender(&s, 0, millis());
        else Serial.println("# no hay medicion en curso");
        break;
    case 't':
        if (medicion_pa_tara(&med)) Serial.println("# tara: la manguera debe estar DESCONECTADA");
        else Serial.println("# no se tara durante una medicion");
        break;
    case 'c': csv = !csv; Serial.printf("# CSV %s\n", csv ? "on" : "off"); break;
    case 'm': monitoreo = !monitoreo; break;
    default: break;
    }
}

static void atender_serie()
{
    static char linea[16];
    static uint8_t n = 0;
    while (Serial.available()) {
        const char c = (char)Serial.read();
        if (c == '\r' || c == '\n') { if (n) { linea[n] = 0; ejecutar(linea); n = 0; } }
        else if (n < sizeof(linea) - 1) linea[n++] = c;
    }
}

/* ------------------------------------------------------------------ setup / loop */
void setup()
{
    pinMode(PIN_VIBRADOR, OUTPUT); digitalWrite(PIN_VIBRADOR, LOW);
    pinMode(PIN_BOMBA, OUTPUT);    digitalWrite(PIN_BOMBA, LOW);
    pinMode(PIN_PURGA, OUTPUT);    digitalWrite(PIN_PURGA, LOW);     /* NA sin energía: abierta */
    pinMode(PIN_BLOQUEO, OUTPUT);  digitalWrite(PIN_BLOQUEO, LOW);   /* NA sin energía: abierta */
    neu_cfg = neumatica_config_defecto();
    pinMode(PIN_HX_SCK, OUTPUT);   digitalWrite(PIN_HX_SCK, LOW);
    pinMode(PIN_HX_DT, INPUT);
    bomba_iniciar();

    Serial.setTxBufferSize(4096);
    Serial.begin(115200);
    delay(300);
    Serial.println("\n# Holter V7 · prueba del inflado automatico (lib/neumatica + lib/inflado_pi)");
    Serial.printf("# purga rapida GPIO%d · bloqueo del pitutito %s · bomba PWM %u Hz\n", PIN_PURGA,
                  neu_cfg.usar_bloqueo ? "GPIO26" : "NO (SIN_BLOQUEO)", (unsigned)BOMBA_PWM_HZ);

    Wire.begin(PIN_SDA, PIN_SCL, 400000);
    oled_ok = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
    Serial.printf("# OLED %s\n", oled_ok ? "ok" : "NO RESPONDE (sigue solo por serie)");

    medicion_pa_config_t c = medicion_pa_config_auto();
    medicion_pa_iniciar(&med, &c, buf_p, buf_o, BUF_MAX, 0, 1);
    neumatica_iniciar(&neu, &neu_cfg);
    Serial.println("# comandos: p medir · i[NN] identificar con duty NN % · a abortar · t tara · c CSV · m monitoreo");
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
        cal_suma += crudo; cal_n++;
        if (s.muestra_valida) neumatica_muestra(&neu, &med.fsm, med.p_actual, ahora);
        atender(&s, crudo, ahora);
    }
    atender_serie();

    neu_salida_t ns;
    neumatica_tick(&neu, &med.fsm, ahora, &ns);
    if (ns.pausa_empieza) Serial.printf("# aviso: sin lecturas del HX711 hace %lu ms: bomba en PAUSA (%.1f mmHg)\n",
                                        (unsigned long)(ahora - neu.t_dato_ms), med.p_actual);
    if (ns.pausa_termina) Serial.printf("# aviso: volvieron las lecturas tras %lu ms sin datos (%.1f mmHg)\n",
                                        (unsigned long)ns.pausa_ms, med.p_actual);
    if (ns.pedir_aborto) {
        medicion_pa_salida_t s;
        if (medicion_pa_abortar_por(&med, FP_MOTIVO_SIN_LECTURAS, 0, &s)) atender(&s, 0, ahora);
        neumatica_tick(&neu, &med.fsm, ahora, &ns);
    }
    bomba_duty(ns.duty);
    digitalWrite(PIN_PURGA, ns.purga ? HIGH : LOW);
    digitalWrite(PIN_BLOQUEO, ns.bloqueo ? HIGH : LOW);
    bloqueo_energizado = ns.bloqueo;
    if (ns.cambio_fase) Serial.printf("# neumatica: %s (bomba %u/255, purga %s, pitutito %s)\n", neumatica_fase_nombre(ns.fase),
                                      ns.duty, ns.purga ? "cerrada" : "ABIERTA", ns.bloqueo ? "bloqueado" : "conectado");

    if (ahora - t_oled >= 500) { t_oled = ahora; oled_pantalla(); proximo = micros() + PERIODO_US; }
    if (ahora - t_mon >= 1000) {
        t_mon = ahora;
        hx_por_s = hx_cuenta; hx_cuenta = 0;
        if (medicion_pa_midiendo(&med) && hx_por_s < 8)
            Serial.printf("# aviso: solo %u lecturas/s del HX711 durante la medicion (normal ~11)\n", (unsigned)hx_por_s);
        if (calibrando && med.fsm.objetivo && medicion_pa_midiendo(&med) && cal_n)
            Serial.printf("K,%.1f,%.2f\n", (double)cal_suma / cal_n, med.p_actual);
        cal_suma = 0; cal_n = 0;
        if (monitoreo && !medicion_pa_midiendo(&med) && med.tarado)
            Serial.printf("# %s / %s %.1f mmHg · %u lecturas/s · lectura max %u us\n", fsm_presion_estado_nombre(med.fsm.estado),
                          neumatica_fase_nombre(neu.fase), med.p_actual, (unsigned)hx_por_s, (unsigned)hx_max_us);
    }
}
