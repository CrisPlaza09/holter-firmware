/* src/portatil_v6/main.cpp — Holter V6: firmware integrado de la portátil (una ESP32).
 *
 * V6 (09-11-2026) = portatil_v5 + medición de presión AUTOMÁTICA:
 *   - el nodo cuidador pide la medición (OP_INICIAR_PRESION, botón "Medir presión" del
 *     dashboard) o se pide con 'p' por serie;
 *   - la bomba (GPIO14) infla A FONDO hasta 180 mmHg y se apaga (decisión del 10-11-2026; con
 *     -D INFLADO_PI, PWM por LEDC y la rampa del PI de lib/inflado_pi), con la solenoide de bloqueo (GPIO26) cerrada
 *     para que el pitutito (válvula mecánica) no fugue mientras se infla;
 *   - al llegar a 180 se abre el bloqueo y el pitutito desinfla; al bajar de 30 mmHg se analiza
 *     (lib/osc, igual que V5) y se abre la purga rápida (GPIO13) hasta bajar de 5 mmHg;
 *   - lib/neumatica decide bomba y válvula en cada tick y apaga la bomba ante cualquier falla.
 *   vivo_t lleva la fase (incluida FASE_PRES_PURGANDO) y el duty de la bomba.
 * Lo que sigue es la descripción de V5.
 *
 * Parte de src/prueba_portatil (ECG + BLE + microSD, probado en v3) y agrega, sin tocar el
 * lazo de 250 Hz más que en lo indispensable (INTEGRACION_ESP32.md):
 *
 *   núcleo 1, loop()   muestreo a 250 Hz → cadena (qrs, fc, calidad, alarmas, fsm_demo,
 *                      bloques, eventos). En el mismo lazo:
 *                        - HX711: se lee solo si DT ya está en bajo (dato listo, ~11,5 Hz):
 *                          26 pulsos en una sección crítica (~60 µs ESTIMADO, se mide en la
 *                          fase 0). Filtro de lecturas corruptas, tara, lib/fsm_presion,
 *                          buffer de la medición y bloques FLUJO_PRESION;
 *                        - batería: una lectura por segundo (lib/bateria) → cadena;
 *                        - vibrador: duty de lib/vibrador por LEDC en GPIO27.
 *   núcleo 0, t_comms  BLE (prioridad 5)
 *             t_logger microSD (prioridad 4)
 *             t_bp     análisis oscilométrico lib/osc al terminar el desinflado (prioridad 3;
 *                      7,8 ms MEDIDO en v4: en el lazo se perderían ~2 muestras de ECG)
 *             t_ui     OLED solo con alarma (prioridad 1; display() ~25 ms ESTIMADO)
 *
 * Pines V5 (INTEGRACION_ESP32.md §4): ECG 34, LO+ 4, LO− 16, HX711 DT 33 / SCK 25,
 * batería 32, OLED SDA 21 / SCL 22, vibrador 27, bomba 14, purga rápida 13 y (V6) bloqueo 26 (en V5: el inflado es
 * manual y la válvula normalmente abierta queda sin energizar; ver prueba_presion_v5 para
 * usarla), microSD 18/19/23/5.
 *
 * Presión (inflado manual): con la pera hasta ≥ 160 mmHg, soltar; al bajar de 30 mmHg se
 * analiza y se publica EV_PRESION (SD + BLE). La tara se hace al arrancar (manguera
 * DESCONECTADA) y se repite con 't' por serie o con OP_TARA_PRESION desde el dashboard.
 *
 * Opciones de compilación: PRUEBA_SINTETICA (ECG sin electrodos), SIN_SD, SIN_OLED,
 * SIN_PRESION (sin HX711), SIN_BATERIA (sin divisor en GPIO32), SIN_LED_PLACA.
 *
 * Comandos por serie (letra + Enter):
 *   s  estado de la SD          n  nueva sesión en la SD (reinicia)
 *   p  medir la presión (V6)    t  tara del HX711           a  abortar la medición de presión
 *   c  líneas CSV de la presión (formato de holter v4: "# CAPTURA INICIO …", "C,t,crudo,mmHg")
 *   m  métricas: tiempos del lazo, HX711, t_bp, t_ui y memoria
 *
 *   pio run -e portatil_v5 -t upload && pio device monitor -e portatil_v5 */
#include <Arduino.h>
#include <NimBLEDevice.h>
#include "cadena.h"
#include "fragmentos.h"
#include "ecg_sintetico.h"
#include "medicion_pa.h"
#include "bateria.h"
#include "vibrador.h"
#include "ui_alarma.h"
#include "neumatica.h"
#ifndef SIN_SD
#include "logger.h"
#endif
#ifndef SIN_OLED
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#endif

#define FS_HZ          250
#define PERIODO_US     (1000000UL / FS_HZ)
#define PIN_ECG        34
#define PIN_LO_P       4
#define PIN_LO_N       16
#define PIN_HX_DT      33
#define PIN_HX_SCK     25
#define PIN_BATERIA    32
#define PIN_SDA        21
#define PIN_SCL        22
#define PIN_VIBRADOR   27
#define PIN_BOMBA      14
#define PIN_PURGA      13                 /* solenoide NA de purga rápida               */
#define PIN_BLOQUEO    26                 /* V6: solenoide NA antes del pitutito        */
#define PIN_LED_PLACA  2

/* ------------------------------------------------------------ colas entre núcleos */

enum { CAR_DATOS = 0, CAR_VIVO = 1, CAR_ALARMA = 2 };
enum { CMD_TARA = 1, CMD_ABORTAR = 2, CMD_INICIAR = 3 };

typedef struct {
    uint8_t  car;
    uint16_t largo;
    uint8_t  datos[TAM_BLOQUE_MAX];
} msg_ble_t;

static QueueHandle_t cola_tx;        /* msg_ble_t: loop → t_comms                 */
static QueueHandle_t cola_conf;      /* uint32_t id de alarma: BLE → loop         */
static QueueHandle_t cola_hora;      /* uint64_t hora Unix ms: BLE → loop         */
static QueueHandle_t cola_cmd;       /* uint8_t CMD_*: BLE → loop                 */
static QueueHandle_t cola_resultado; /* resultado_presion_t: t_bp → loop          */

/* ------------------------------------------------------------ BLE (igual que prueba_portatil) */

static NimBLECharacteristic *car_datos, *car_vivo, *car_alarma;
static volatile uint16_t conexion = BLE_HS_CONN_HANDLE_NONE;
static volatile uint16_t mtu = 23;
static volatile uint8_t  suscripciones = 0;     /* bit 0 DATOS, 1 VIVO, 2 ALARMA */
static volatile bool     modo_vivo = true;
static volatile uint32_t descartes_cola = 0, descartes_ble = 0, reintentos = 0, enviados = 0;

class ServidorCb : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer *srv, NimBLEConnInfo &info) override {
        conexion = info.getConnHandle();
        mtu = info.getMTU();
        srv->setDataLen(conexion, 251);
        Serial.printf("#ble conectado (intervalo %.2f ms)\n", info.getConnInterval() * 1.25f);
    }
    void onDisconnect(NimBLEServer *srv, NimBLEConnInfo &info, int razon) override {
        conexion = BLE_HS_CONN_HANDLE_NONE;
        suscripciones = 0;
        Serial.printf("#ble desconectado (razón %d)\n", razon);
        NimBLEDevice::startAdvertising();
    }
    void onMTUChange(uint16_t m, NimBLEConnInfo &info) override { mtu = m; Serial.printf("#ble mtu %u\n", m); }
};

class SuscripcionCb : public NimBLECharacteristicCallbacks {
  public:
    explicit SuscripcionCb(uint8_t bit) : bit_(bit) {}
    void onSubscribe(NimBLECharacteristic *c, NimBLEConnInfo &info, uint16_t valor) override {
        if (valor) suscripciones |= bit_; else suscripciones &= (uint8_t)~bit_;
    }
  private:
    uint8_t bit_;
};

class CtrlCb : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override {
        NimBLEAttValue v = c->getValue();
        if (v.size() < sizeof(ctrl_msg_t)) { Serial.printf("#ctrl corto (%u B)\n", (unsigned)v.size()); return; }
        ctrl_msg_t m;
        memcpy(&m, v.data(), sizeof(m));
        uint8_t cmd;
        switch (m.op) {
        case OP_SET_HORA:         xQueueSend(cola_hora, &m.t_ms, 0); break;
        case OP_CONFIRMAR_ALARMA: xQueueSend(cola_conf, &m.desde_seq, 0);
                                  Serial.printf("#ctrl confirmar alarma %u\n", (unsigned)m.desde_seq); break;
        case OP_MODO_VIVO_ON:     modo_vivo = true;  break;
        case OP_MODO_VIVO_OFF:    modo_vivo = false; break;
        case OP_TARA_PRESION:     cmd = CMD_TARA;    xQueueSend(cola_cmd, &cmd, 0); break;
        case OP_ABORTAR_PRESION:  cmd = CMD_ABORTAR; xQueueSend(cola_cmd, &cmd, 0); break;
        case OP_INICIAR_PRESION:  cmd = CMD_INICIAR; xQueueSend(cola_cmd, &cmd, 0);
                                  Serial.println("#ctrl el cuidador pide medir la presión"); break;
        case OP_PEDIR_DESDE:      Serial.printf("#ctrl histórico desde %u: no implementado (60 %%)\n", (unsigned)m.desde_seq); break;
        default:                  Serial.printf("#ctrl op desconocida %u\n", m.op);
        }
    }
};

class AckCb : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override { /* marca de agua: 60 % */ }
};

static bool enviar_con_reintento(NimBLECharacteristic *car, const uint8_t *d, size_t n, bool indicar)
{
    for (int intento = 0; intento < 100; intento++) {      /* hasta ~200 ms */
        if (conexion == BLE_HS_CONN_HANDLE_NONE) return false;
        bool ok = indicar ? car->indicate(d, n, conexion) : car->notify(d, n, conexion);
        if (ok) return true;
        reintentos++;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return false;
}

static void t_comms(void *)
{
    static msg_ble_t m;
    static uint8_t frag[sizeof(frag_hdr_t) + BLE_FRAG_DATOS_MAX];
    for (;;) {
        if (xQueueReceive(cola_tx, &m, portMAX_DELAY) != pdTRUE) continue;
        const bool listo = conexion != BLE_HS_CONN_HANDLE_NONE && modo_vivo;
        bool ok = false;
        if (listo && m.car == CAR_DATOS && (suscripciones & 1)) {
            size_t util = frag_util(mtu);
            uint16_t k = frag_cantidad(m.largo, util);
            ok = util > 0;
            for (uint16_t i = 0; i < k && ok; i++) {
                size_t n = frag_armar(m.datos, m.largo, util, i, frag);
                ok = enviar_con_reintento(car_datos, frag, n, false);
            }
        } else if (listo && m.car == CAR_VIVO && (suscripciones & 2)) {
            ok = enviar_con_reintento(car_vivo, m.datos, m.largo, false);
        } else if (listo && m.car == CAR_ALARMA && (suscripciones & 4)) {
            ok = enviar_con_reintento(car_alarma, m.datos, m.largo, true);
        }
        if (ok) enviados++; else if (listo) descartes_ble++;
    }
}

static void encolar(uint8_t car, const void *d, size_t n)
{
    static msg_ble_t m;                                     /* solo lo usa loop() */
    m.car = car;
    m.largo = (uint16_t)n;
    memcpy(m.datos, d, n);
    if (xQueueSend(cola_tx, &m, 0) != pdTRUE) descartes_cola++;
}

/* ------------------------------------------------------------ microSD (igual que prueba_portatil) */

#ifndef SIN_SD
#define PEDIDO_SESION_NUEVA 0x5E5104A1u
RTC_NOINIT_ATTR static uint32_t pedido_sesion;
static logger_inicio_t sd;
static void guardar(const bloque_t *b) { logger_guardar(b); }
static void imprimir_sd(void)
{
    const logger_estado_t e = logger_estado();
    if (!sd.tarjeta) { Serial.printf("#sd sin tarjeta (solo en vivo)\n"); return; }
    Serial.printf("#sd S%04u %s | escritos %u, descartados %u, rechazados %u, rellenos %u | fallas %u, "
                  "montajes %u | sinc %u | máx escritura %.1f ms, máx con f_sync %.1f ms | pool libre %u (mín %u)\n",
                  e.sesion, e.tarjeta ? "montada" : "SIN MONTAR", (unsigned)e.escritos, (unsigned)e.descartados,
                  (unsigned)e.rechazados, (unsigned)e.casillas_relleno, (unsigned)e.fallas, (unsigned)e.montajes,
                  (unsigned)e.sincronizaciones, e.max_escritura_us / 1000.0f, e.max_sinc_us / 1000.0f,
                  (unsigned)e.pool_libres, (unsigned)e.pool_min_libres);
}
#else
static void guardar(const bloque_t *) {}
static void imprimir_sd(void) { Serial.println("#sd deshabilitada (SIN_SD)"); }
#endif

/* ------------------------------------------------------------ estado general */

static cadena_t cad;
static uint32_t proximo_us;
#ifdef PRUEBA_SINTETICA
static ecg_sint_t sint;
#endif

/* Métricas (tecla 'm') */
static volatile uint32_t lazo_max_us = 0, atraso_max_us = 0, hx_max_us = 0, bp_max_us = 0, ui_max_us = 0;
static volatile uint32_t ui_refrescos = 0;

/* ------------------------------------------------------------ presión */

#ifndef SIN_PRESION
#define HX_PULSOS      26                 /* canal B, ganancia 32 (holter v4)             */
static portMUX_TYPE mux_hx = portMUX_INITIALIZER_UNLOCKED;
static const uint16_t BUF_MAX = 4000;            /* 348 s a 11,5 Hz                           */
static float buf_p[BUF_MAX], buf_o[BUF_MAX];     /* 2 × 16 kB, estáticos                      */
static osc_trabajo_t trabajo;                    /* 11,5 kB                                   */
static medicion_pa_t med;                        /* lo usa loop(); t_bp solo dentro de analizar */
static TaskHandle_t  tarea_bp = nullptr;
static volatile bool bp_ocupado = false;
static volatile float fc_reciente = 0;           /* FC válida del último segundo (para EV_PRESION) */
static uint32_t hx_en_segundo = 0, hx_ultimo_segundo = 0;
static bool     hx_deshabilitado = false;
static bool     csv = false;

/* V6: bomba y válvula */
#ifndef BOMBA_PWM_HZ
#define BOMBA_PWM_HZ   5000               /* TIP122 (Darlington): conmuta en µs, no a 20 kHz.
                                             ESTIMADO: revisar la hoja de datos y la placa   */
#endif
#define CANAL_BOMBA    2                  /* LEDC: el canal 0 (timer 0) es del vibrador     */
static neumatica_t neu;
static uint8_t  duty_bomba = 0;
static bool     purga_energizada = false, bloqueo_energizado = false;
static uint16_t presion_vivo_x10 = 0;
static uint8_t  fase_vivo = FASE_PRES_NINGUNA;

static void bomba_iniciar(void)
{
#ifndef INFLADO_PI
    pinMode(PIN_BOMBA, OUTPUT);           /* encendida o apagada: sin PWM */
    digitalWrite(PIN_BOMBA, LOW);
#elif ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_BOMBA, BOMBA_PWM_HZ, 8);
    ledcWrite(PIN_BOMBA, 0);
#else
    ledcSetup(CANAL_BOMBA, BOMBA_PWM_HZ, 8);
    ledcAttachPin(PIN_BOMBA, CANAL_BOMBA);
    ledcWrite(CANAL_BOMBA, 0);
#endif
}

static void aplicar_neumatica(const neu_salida_t *ns)
{
    if (ns->duty != duty_bomba) {
        duty_bomba = ns->duty;
#ifndef INFLADO_PI
        digitalWrite(PIN_BOMBA, duty_bomba ? HIGH : LOW);
#elif ESP_ARDUINO_VERSION_MAJOR >= 3
        ledcWrite(PIN_BOMBA, duty_bomba);
#else
        ledcWrite(CANAL_BOMBA, duty_bomba);
#endif
    }
    if (ns->purga != purga_energizada) {
        purga_energizada = ns->purga;
        digitalWrite(PIN_PURGA, purga_energizada ? HIGH : LOW);
    }
    if (ns->bloqueo != bloqueo_energizado) {
        bloqueo_energizado = ns->bloqueo;
        digitalWrite(PIN_BLOQUEO, bloqueo_energizado ? HIGH : LOW);
    }
    if (ns->cambio_fase)
        Serial.printf("#presión: %s (bomba %u/255, purga %s, pitutito %s)\n", neumatica_fase_nombre(ns->fase), ns->duty,
                      ns->purga ? "cerrada" : "ABIERTA", ns->bloqueo ? "bloqueado" : "conectado");
}

static int32_t hx_leer_listo()
{
    uint32_t v = 0;
    portENTER_CRITICAL(&mux_hx);                 /* SCK en alto > 60 µs apagaría el HX711     */
    for (int i = 0; i < 24; i++) {
        digitalWrite(PIN_HX_SCK, HIGH);
        delayMicroseconds(1);
        v = (v << 1) | (uint32_t)digitalRead(PIN_HX_DT);
        digitalWrite(PIN_HX_SCK, LOW);
        delayMicroseconds(1);
    }
    for (int i = 24; i < HX_PULSOS; i++) {       /* fijan canal y ganancia de la próxima      */
        digitalWrite(PIN_HX_SCK, HIGH);
        delayMicroseconds(1);
        digitalWrite(PIN_HX_SCK, LOW);
        delayMicroseconds(1);
    }
    portEXIT_CRITICAL(&mux_hx);
    if (v & 0x800000) v |= 0xFF000000;
    return (int32_t)v;
}

static void publicar_resultado(const resultado_presion_t *r)
{
    cadena_publicar_presion(&cad, r);
    if (r->codigo == PRES_OK)
        Serial.printf("#presión %u: %.0f/%.0f mmHg (PAM %.0f), FC %.0f, %u oscilaciones\n", med.n_medicion,
                      r->sis_x10 / 10.0f, r->dia_x10 / 10.0f, r->med_x10 / 10.0f, r->fc_x10 / 10.0f, r->n_oscilaciones);
    else
        Serial.printf("#presión %u: sin resultado (código %u)\n", med.n_medicion, r->codigo);
}

/* Lo que sale de medicion_pa en cada lectura: bloques, avisos, análisis y resultados */
static void atender_salida(const medicion_pa_salida_t *s, int32_t crudo, uint32_t ahora)
{
    if (s->tara_lista)
        Serial.printf("#presión: tara %.0f cuentas · saturación ~%.0f mmHg\n", med.offset,
                      (-8388608.0 - med.offset) / med.c.k_cuentas);
    switch (s->evento) {
    case FP_EV_INICIO:
        if (neu.c.usar_pi)
            Serial.printf("#presión %u: inflando con la bomba (PI, rampa %.0f mmHg/s) hasta %.0f mmHg\n", med.n_medicion,
                          neu.c.pi.v_rampa, med.fsm.c.p_objetivo);
        else
            Serial.printf("#presión %u: inflando con la bomba a fondo hasta %.0f mmHg\n", med.n_medicion, med.fsm.c.p_objetivo);
        if (csv) {
            Serial.printf("# CAPTURA INICIO nombre=v5_%03u k=%.1f offset=%.0f\n", med.n_medicion, med.c.k_cuentas, med.offset);
            Serial.println("# t_ms,crudo,mmHg");
        }
        break;
    case FP_EV_OBJETIVO:    Serial.printf("#presión: %.0f mmHg alcanzados en %.1f s, bomba apagada\n", med.fsm.c.p_objetivo,
                                          (ahora - med.t0_ms) / 1000.0f); break;
    case FP_EV_DESINFLADO:  Serial.printf("#presión: desinflando desde %.1f mmHg, no mover el brazo\n", med.fsm.p_max); break;
    case FP_EV_ABORTO:      Serial.printf("#presión: ABORTADA (%s)\n", fsm_presion_motivo_nombre(med.fsm.motivo)); break;
    case FP_EV_REARME:      Serial.println("#presión: lista para otra medición"); break;
    default: break;
    }
    if (csv && s->muestra_valida && (medicion_pa_midiendo(&med) || s->evento == FP_EV_FIN)) {
        Serial.printf("C,%lu,%ld,%.3f\n", (unsigned long)(ahora - med.t0_ms), (long)crudo, med.p_actual);
        Serial.printf("N,%lu,%.2f,%.2f,%.3f,%u,%u,%u\n", (unsigned long)(ahora - med.t0_ms), med.p_actual,
                      neu.c.usar_pi && neu.pi.activo ? neu.pi.r : 0.0f, neu.u, duty_bomba, (unsigned)neu.fase, bloqueo_energizado ? 1u : 0u);
    }
    if (s->bloque) { guardar(s->bloque); encolar(CAR_DATOS, s->bloque->datos, bloque_largo(s->bloque)); }
    if (s->analizar) {
        if (csv) Serial.printf("# CAPTURA FIN: %u muestras, %lu descartadas\n", med.n_buf, (unsigned long)med.descartadas);
        bp_ocupado = true;
        if (tarea_bp) xTaskNotifyGive(tarea_bp);
    }
    if (s->hay_resultado) publicar_resultado(&s->resultado);
    if (s->muestra_valida || s->evento != FP_EV_NINGUNO) presion_vivo_x10 = s->presion_x10;
}

/* Fase para vivo_t: analizando > purgando > la de la FSM. Se informa a la cadena al cambiar
 * (y con cada lectura, por la presión). */
static void actualizar_vivo(bool lectura)
{
    uint8_t f = fsm_presion_fase(&med.fsm);
    if (neu.fase == NEU_PURGANDO) f = FASE_PRES_PURGANDO;
    if (bp_ocupado) f = FASE_PRES_ANALIZANDO;
    if (f != fase_vivo || lectura) {
        fase_vivo = f;
        cadena_fijar_presion_vivo(&cad, presion_vivo_x10, f);
    }
    cadena_fijar_bomba_vivo(&cad, duty_bomba);
}

static void presion_iniciar(uint32_t ahora)
{
    if (hx_deshabilitado) { Serial.println("#presión: no se inicia (HX711 deshabilitado)"); return; }
    medicion_pa_salida_t ms;
    const mpa_inicio_t r = medicion_pa_comenzar(&med, ahora, &ms);
    if (r != MPA_INICIO_OK) { Serial.printf("#presión: no se inicia la medición (%s)\n", medicion_pa_inicio_nombre(r)); return; }
    atender_salida(&ms, 0, ahora);
}

static void presion_tara(void)
{
    if (medicion_pa_tara(&med)) Serial.println("#presión: tara en curso — la manguera debe estar DESCONECTADA");
    else Serial.println("#presión: no se tara durante una medición");
}

/* ------------------------------------------------------------ t_bp (núcleo 0) */

static void t_bp(void *)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const uint32_t t_ini = micros();
        resultado_presion_t out;
        osc_resultado_t r;
        float fs;
        uint32_t i0, i1;
        medicion_pa_analizar(&med, &trabajo, fc_reciente, &out, &r, &fs, &i0, &i1);
        const uint32_t dt = micros() - t_ini;
        if (dt > bp_max_us) bp_max_us = dt;
        Serial.printf("# OSC codigo=%s PAS=%.1f PAD=%.1f PAM=%.1f pulso=%.1f latidos=%u rechazados=%u "
                      "irregularidad=%.3f tasa=%.2f fs=%.3f segmento=%lu-%lu t_calculo_ms=%.1f\n",
                      osc_codigo_nombre(r.codigo), r.pas, r.pad, r.pam, r.pulso_lpm, r.n_latidos, r.n_rechazados,
                      r.irregularidad, r.tasa_mmhg_s, fs, (unsigned long)i0, (unsigned long)i1, dt / 1000.0f);
        xQueueSend(cola_resultado, &out, pdMS_TO_TICKS(100));
        bp_ocupado = false;
    }
}
#endif  /* SIN_PRESION */

/* ------------------------------------------------------------ batería */

#ifndef SIN_BATERIA
static bateria_t bat;
#endif

/* ------------------------------------------------------------ vibrador */

static vibrador_config_t vib_cfg;
static uint8_t led_modo = LED_APAGADO, prio_principal = 0;

static void vib_iniciar(void)
{
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_VIBRADOR, 20000, 8);
#else
    ledcSetup(0, 20000, 8);                     /* 20 kHz: sobre el rango audible */
    ledcAttachPin(PIN_VIBRADOR, 0);
#endif
}

static void vib_aplicar(uint32_t t_ms)
{
    static int ultimo = -1;
    bool midiendo = false;
#ifndef SIN_PRESION
    midiendo = medicion_pa_midiendo(&med);
#endif
    const uint8_t d = vibrador_duty(&vib_cfg, led_modo, prio_principal, midiendo, t_ms);
    if (d == ultimo) return;
    ultimo = d;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(PIN_VIBRADOR, d);
#else
    ledcWrite(0, d);
#endif
#ifndef SIN_LED_PLACA
    digitalWrite(PIN_LED_PLACA, d ? HIGH : LOW);   /* espejo para probar sin el motor */
#endif
}

/* ------------------------------------------------------------ OLED: t_ui (núcleo 0) */

static portMUX_TYPE mux_ui = portMUX_INITIALIZER_UNLOCKED;
static ui_alarma_entrada_t ui_compartido;

/* Lo llama loop() al cerrar cada segundo */
static void ui_publicar(const cadena_salida_t *s)
{
    ui_alarma_entrada_t e;
    memset(&e, 0, sizeof(e));
    e.estado_fsm = s->estado_fsm;
    e.codigo = UI_SIN_ALARMA;
    if (s->alarma_principal != FSM_SIN_PRINCIPAL) {
        const alarma_estado_t *a = &cad.alm.a[s->alarma_principal];
        e.codigo = a->codigo; e.prioridad = a->prioridad; e.confirmada = a->confirmada; e.valor = a->valor;
    }
    e.n_activas = (uint8_t)__builtin_popcount(s->vivo.fallas);
    portENTER_CRITICAL(&mux_ui);
    ui_compartido = e;
    portEXIT_CRITICAL(&mux_ui);
}

#ifndef SIN_OLED
static Adafruit_SSD1306 oled(128, 64, &Wire, -1);
static bool oled_ok = false;

static void t_ui(void *)
{
    ui_alarma_pantalla_t antes, ahora;
    memset(&antes, 0, sizeof(antes));
    bool primera = true;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        ui_alarma_entrada_t e;
        portENTER_CRITICAL(&mux_ui);
        e = ui_compartido;
        portEXIT_CRITICAL(&mux_ui);
        ui_alarma_armar(&e, &ahora);
        if (!primera && ui_alarma_igual(&antes, &ahora)) continue;
        primera = false;
        antes = ahora;
        const uint32_t t0 = micros();
        if (!ahora.encendida) {
            oled.clearDisplay();
            oled.display();
            oled.ssd1306_command(SSD1306_DISPLAYOFF);   /* el panel deja de emitir */
        } else {
            oled.clearDisplay();
            oled.setTextColor(SSD1306_WHITE);
            oled.setTextSize(1); oled.setCursor(0, 0);  oled.print(ahora.l1);
            oled.setTextSize(2); oled.setCursor(0, 22); oled.print(ahora.l2);
            oled.setTextSize(1); oled.setCursor(0, 54); oled.print(ahora.l3);
            oled.ssd1306_command(SSD1306_DISPLAYON);
            oled.display();
        }
        const uint32_t dt = micros() - t0;
        if (dt > ui_max_us) ui_max_us = dt;
        ui_refrescos++;
    }
}
#endif

/* ------------------------------------------------------------ serie */

static const char *nombre_estado(uint8_t e)
{
    static const char *n[] = {"reposo", "adquisición de ECG", "medición de presión",
                              "descarga del brazalete", "falla", "apagado seguro", "ALARMA"};
    return e < sizeof(n) / sizeof(n[0]) ? n[e] : "?";
}

/* Batería (tecla 'b'): detalle para calibrar contra el multímetro (GUIA_PRUEBAS_V5, prueba 4) */
static void imprimir_bateria(void)
{
#ifndef SIN_BATERIA
    const float inst = bat.c.ganancia * bat.ultimo_pin + bat.c.offset_mv;
    const uint8_t soc = bateria_soc(&bat);
    const bateria_estado_t e = bateria_estado(&bat);
    Serial.printf("#batería | pin %u mV (última lectura) -> %.3f V instantánea | promedio %.3f V (%u lecturas) "
                  "-> %.2f V por celda | carga ",
                  (unsigned)bat.ultimo_pin, inst / 1000.0f, bateria_tension_mv(&bat) / 1000.0f, (unsigned)bat.n,
                  bateria_tension_mv(&bat) / 2000.0f);
    if (soc == BATERIA_SOC_SIN_MEDICION) Serial.print("sin medición");
    else Serial.printf("%u %%", soc);
    Serial.printf(" | estado %s | calibración: ganancia %.4f, offset %.1f mV | baja < %.2f V, recupera > %.2f V\n",
                  e == BAT_BAJA ? "BAJA" : (e == BAT_NORMAL ? "normal" : "desconocida (¿divisor conectado?)"),
                  bat.c.ganancia, bat.c.offset_mv, bat.c.v_baja_mv / 1000.0f, bat.c.v_recupera_mv / 1000.0f);
#else
    Serial.println("#batería deshabilitada (SIN_BATERIA)");
#endif
}

static void imprimir_metricas(void)
{
    Serial.printf("#métricas | lazo: máx %lu us de cómputo, atraso máx %lu us | HX711 lectura máx %lu us | "
                  "t_bp máx %.1f ms | OLED %lu refrescos, máx %.1f ms | heap libre %u (mín %u)\n",
                  (unsigned long)lazo_max_us, (unsigned long)atraso_max_us, (unsigned long)hx_max_us,
                  bp_max_us / 1000.0f, (unsigned long)ui_refrescos, ui_max_us / 1000.0f,
                  ESP.getFreeHeap(), ESP.getMinFreeHeap());
    lazo_max_us = atraso_max_us = hx_max_us = 0;
}

static void atender_comandos(void)
{
    while (Serial.available()) {
        const int c = Serial.read();
        if (c == 's') imprimir_sd();
        else if (c == 'm') imprimir_metricas();
        else if (c == 'b') imprimir_bateria();
#ifndef SIN_SD
        else if (c == 'n') {
            Serial.printf("#sd cerrando la sesión S%04u y reiniciando con una nueva…\n", sd.sesion);
            logger_cerrar(3000);
            pedido_sesion = PEDIDO_SESION_NUEVA;
            Serial.flush();
            ESP.restart();
        }
#endif
#ifndef SIN_PRESION
        else if (c == 't') presion_tara();
        else if (c == 'p') { uint8_t k = CMD_INICIAR; xQueueSend(cola_cmd, &k, 0); }
        else if (c == 'a') { uint8_t k = CMD_ABORTAR; xQueueSend(cola_cmd, &k, 0); }
        else if (c == 'c') { csv = !csv; Serial.printf("#presión: CSV %s\n", csv ? "activado" : "desactivado"); }
#endif
    }
}

/* ------------------------------------------------------------ setup */

void setup()
{
    /* Actuadores en su estado seguro antes que nada */
    pinMode(PIN_VIBRADOR, OUTPUT); digitalWrite(PIN_VIBRADOR, LOW);
    pinMode(PIN_BOMBA, OUTPUT);    digitalWrite(PIN_BOMBA, LOW);
    pinMode(PIN_PURGA, OUTPUT);    digitalWrite(PIN_PURGA, LOW);      /* NA sin energía: abierta */
    pinMode(PIN_BLOQUEO, OUTPUT);  digitalWrite(PIN_BLOQUEO, LOW);    /* NA sin energía: abierta */
#ifndef SIN_LED_PLACA
    pinMode(PIN_LED_PLACA, OUTPUT); digitalWrite(PIN_LED_PLACA, LOW);
#endif
    Serial.setTxBufferSize(2048);    /* sin buffer, cada línea bloquearía el lazo de 4 ms */
    Serial.begin(115200);
    delay(200);
    Serial.println("\n#Holter V6 · portátil integrada (presión automática)");
    Serial.println("#comandos: m métricas · s microSD · b batería · p medir presión · t tara · a abortar presión · c CSV de presión · n sesión nueva");

    vib_cfg = vibrador_config_defecto();
    vib_iniciar();

#ifdef PRUEBA_SINTETICA
    ecg_sint_config_t sc = ecg_sint_config_defecto();
    ecg_sint_iniciar(&sint, &sc);
    cadena_config_t cc = cadena_config_defecto();
    cc.detectar_saturacion = false;
#else
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_ECG, ADC_11db);
    pinMode(PIN_LO_P, INPUT);
    pinMode(PIN_LO_N, INPUT);
    cadena_config_t cc = cadena_config_defecto();
#endif
#ifndef SIN_BATERIA
    analogSetPinAttenuation(PIN_BATERIA, ADC_11db);
    bateria_config_t bc = bateria_config_defecto();
#ifdef BAT_GANANCIA            /* calibración con multímetro (docs/GUIA_PRUEBAS_V5.md, prueba 4) */
    bc.ganancia = BAT_GANANCIA;
#endif
#ifdef BAT_OFFSET_MV
    bc.offset_mv = BAT_OFFSET_MV;
#endif
    bateria_iniciar(&bat, &bc);
#endif
#ifndef SIN_SD
    const bool nueva = pedido_sesion == PEDIDO_SESION_NUEVA;
    pedido_sesion = 0;
    sd = logger_preparar(nueva ? ALMACEN_SESION_NUEVA : ALMACEN_SESION_ULTIMA);
    if (sd.tarjeta) {
        Serial.printf("#sd tarjeta %s de %u MB · sesión S%04u %s · seq %u, eventos %u, presión %u, id > %u\n",
                      logger_tipo_tarjeta(sd.tipo_tarjeta), (unsigned)sd.tamano_mb, sd.sesion,
                      sd.sesion_creada ? "nueva" : (sd.continua ? "continuada" : "vacía"),
                      (unsigned)sd.seq_inicial, (unsigned)sd.seq_evt_inicial, (unsigned)sd.seq_pre_inicial,
                      (unsigned)sd.id_evento_base);
        if (sd.descartados_recuperacion)
            Serial.printf("#sd recuperación: %u casillas inválidas al final (corte de energía)\n",
                          (unsigned)sd.descartados_recuperacion);
    } else if (sd.error) {
        Serial.printf("#sd la tarjeta montó pero no se pudo abrir la sesión: %s — solo en vivo\n",
                      almacen_error_texto(sd.error));
    } else {
        Serial.printf("#sd sin tarjeta (¿cableado, formato FAT32?) — solo en vivo, sesión %u\n", sd.sesion);
    }
    cc.sesion = sd.sesion;
    cc.seq_inicial = sd.seq_inicial;
    cc.seq_evt_inicial = sd.seq_evt_inicial;
    cc.id_evento_base = sd.id_evento_base;
#endif
    cadena_iniciar(&cad, &cc);

    cola_tx = xQueueCreate(12, sizeof(msg_ble_t));
    cola_conf = xQueueCreate(4, sizeof(uint32_t));
    cola_hora = xQueueCreate(2, sizeof(uint64_t));
    cola_cmd = xQueueCreate(4, sizeof(uint8_t));
    cola_resultado = xQueueCreate(2, sizeof(resultado_presion_t));

#ifndef SIN_PRESION
    pinMode(PIN_HX_SCK, OUTPUT); digitalWrite(PIN_HX_SCK, LOW);
    pinMode(PIN_HX_DT, INPUT);
    {
        medicion_pa_config_t mc = medicion_pa_config_auto();          /* V6: inicio por comando, objetivo 180 */
        uint32_t seq_pre = 0;
#ifndef SIN_SD
        seq_pre = sd.seq_pre_inicial;
#endif
        medicion_pa_iniciar(&med, &mc, buf_p, buf_o, BUF_MAX, seq_pre, cad.cfg.sesion);
    }
    {
        neumatica_config_t nc = neumatica_config_defecto();
        neumatica_iniciar(&neu, &nc);
        bomba_iniciar();
        if (nc.usar_pi)
            Serial.printf("#presión automática: PI kp %.4f ki %.4f, rampa %.0f mmHg/s, PWM %u Hz", nc.pi.kp, nc.pi.ki,
                          nc.pi.v_rampa, (unsigned)BOMBA_PWM_HZ);
        else
            Serial.print("#presión automática: bomba a fondo");
        Serial.printf(" hasta %.0f mmHg · bloqueo del pitutito %s\n", med.fsm.c.p_objetivo,
                      nc.usar_bloqueo ? "en GPIO26" : "NO (SIN_BLOQUEO)");
    }
    Serial.println("#presión: tara inicial — la manguera debe estar DESCONECTADA");
    xTaskCreatePinnedToCore(t_bp, "t_bp", 6144, NULL, 3, &tarea_bp, 0);   /* printf con flotantes */
#endif

#ifndef SIN_OLED
    Wire.begin(PIN_SDA, PIN_SCL, 400000);
    oled_ok = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
    if (oled_ok) {
        oled.clearDisplay(); oled.display();
        oled.ssd1306_command(SSD1306_DISPLAYOFF);        /* solo se enciende con alarma */
        xTaskCreatePinnedToCore(t_ui, "t_ui", 4096, NULL, 1, NULL, 0);
    }
    Serial.printf("#oled %s\n", oled_ok ? "lista (apagada hasta que haya una alarma)" : "NO RESPONDE en 0x3C (sigue sin pantalla)");
#endif

    NimBLEDevice::init("Holter-G11");
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setPower(9);
    NimBLEServer *srv = NimBLEDevice::createServer();
    srv->setCallbacks(new ServidorCb());
    NimBLEService *svc = srv->createService(UUID_SERVICIO_HOLTER);
    svc->createCharacteristic(UUID_CAR_CTRL, NIMBLE_PROPERTY::WRITE)->setCallbacks(new CtrlCb());
    svc->createCharacteristic(UUID_CAR_ACK, NIMBLE_PROPERTY::WRITE)->setCallbacks(new AckCb());
    car_datos = svc->createCharacteristic(UUID_CAR_DATOS, NIMBLE_PROPERTY::NOTIFY);
    car_vivo = svc->createCharacteristic(UUID_CAR_VIVO, NIMBLE_PROPERTY::NOTIFY);
    car_alarma = svc->createCharacteristic(UUID_CAR_ALARMA, NIMBLE_PROPERTY::INDICATE);
    car_datos->setCallbacks(new SuscripcionCb(1));
    car_vivo->setCallbacks(new SuscripcionCb(2));
    car_alarma->setCallbacks(new SuscripcionCb(4));
    srv->start();
    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(UUID_SERVICIO_HOLTER);
    adv->setName("Holter-G11");
    adv->start();

    xTaskCreatePinnedToCore(t_comms, "t_comms", 4096, NULL, 5, NULL, 0);
#ifndef SIN_SD
    logger_iniciar(0, 4);
#endif
    Serial.printf("#portátil V5 lista: sizeof(cadena_t)=%u, heap libre %u\n", (unsigned)sizeof(cadena_t), ESP.getFreeHeap());
    proximo_us = micros() + PERIODO_US;
}

/* ------------------------------------------------------------ loop (núcleo 1) */

void loop()
{
    while ((int32_t)(micros() - proximo_us) < 0) { }
    const uint32_t t_tick = micros();
    const uint32_t atraso = t_tick - proximo_us;
    if (atraso > atraso_max_us && atraso < 1000000) atraso_max_us = atraso;
    proximo_us += PERIODO_US;
    if ((int32_t)(micros() - proximo_us) > (int32_t)PERIODO_US) proximo_us = micros() + PERIODO_US;

    bool fuera;
    float x;
#ifdef PRUEBA_SINTETICA
    bool es_r;
    fuera = false;
    x = ecg_sint_muestra(&sint, &es_r);
#else
    fuera = digitalRead(PIN_LO_P) || digitalRead(PIN_LO_N);
    x = (float)analogReadMilliVolts(PIN_ECG);
#endif
    const uint32_t ahora_ms = millis();

#ifndef SIN_PRESION
    bool lectura = false;
    /* HX711: solo si ya hay dato (DT en bajo); el dato dura ~87 ms, así que no se pierde */
    if (!hx_deshabilitado && digitalRead(PIN_HX_DT) == LOW) {
        const uint32_t t0 = micros();
        const int32_t raw = hx_leer_listo();
        const uint32_t dt = micros() - t0;
        if (dt > hx_max_us) hx_max_us = dt;
        hx_en_segundo++;
        medicion_pa_salida_t ms;
        medicion_pa_muestra(&med, raw, ahora_ms, cadena_tiempo_ms(&cad, cad.n), fc_reciente, &ms);
        if (ms.muestra_valida) neumatica_muestra(&neu, &med.fsm, med.p_actual, ahora_ms);   /* PI */
        atender_salida(&ms, raw, ahora_ms);
        lectura = true;
    }
    uint8_t cmd;
    while (xQueueReceive(cola_cmd, &cmd, 0) == pdTRUE) {
        medicion_pa_salida_t ms;
        if (cmd == CMD_TARA) presion_tara();
        else if (cmd == CMD_INICIAR) presion_iniciar(ahora_ms);
        else if (cmd == CMD_ABORTAR && medicion_pa_abortar(&med, fc_reciente, &ms)) atender_salida(&ms, 0, ahora_ms);
    }
    resultado_presion_t res;
    if (xQueueReceive(cola_resultado, &res, 0) == pdTRUE) publicar_resultado(&res);

    /* V6: bomba y válvula, en cada tick (corta la bomba en ≤ 4 ms ante cualquier condición) */
    neu_salida_t ns;
    neumatica_tick(&neu, &med.fsm, ahora_ms, &ns);
    if (ns.pedir_aborto) {
        medicion_pa_salida_t ms;
        Serial.println("#presión: sin lecturas del HX711 durante la medición: bomba apagada, se aborta");
        if (medicion_pa_abortar(&med, fc_reciente, &ms)) atender_salida(&ms, 0, ahora_ms);
        neumatica_tick(&neu, &med.fsm, ahora_ms, &ns);
    }
    aplicar_neumatica(&ns);
    actualizar_vivo(lectura);
#endif

    uint64_t hora;
    if (xQueueReceive(cola_hora, &hora, 0) == pdTRUE) cadena_fijar_hora(&cad, hora);
    uint32_t id;
    while (xQueueReceive(cola_conf, &id, 0) == pdTRUE) cadena_confirmar(&cad, id, 1);

    vib_aplicar(ahora_ms);
    const cadena_salida_t *s;
    const bool segundo = cadena_muestra(&cad, x, fuera, &s);
    const uint32_t computo = micros() - t_tick;
    if (computo > lazo_max_us) lazo_max_us = computo;
    if (!segundo) return;

    led_modo = s->led;
    prio_principal = s->alarma_principal != FSM_SIN_PRINCIPAL ? cad.alm.a[s->alarma_principal].prioridad : 0;
#ifndef SIN_PRESION
    fc_reciente = s->fc.valida ? s->fc.fc_lpm : 0.0f;
    hx_ultimo_segundo = hx_en_segundo;
    hx_en_segundo = 0;
    if (hx_ultimo_segundo > 100 && !hx_deshabilitado) {    /* 10 u 80 Hz son válidos; más es DT flotando */
        hx_deshabilitado = true;
        Serial.printf("#presión: %u lecturas/s del HX711: DT flotando o en bajo; presión deshabilitada\n",
                      (unsigned)hx_ultimo_segundo);
    }
#endif
#ifndef SIN_BATERIA
    /* Una lectura por segundo, en el mismo núcleo que el ECG (no se comparte el ADC1 entre tareas).
     * V6: con la bomba o la válvula energizadas la tensión cae por la carga: no se promedia. */
    bool carga = false;
#ifndef SIN_PRESION
    carga = duty_bomba > 0 || purga_energizada || bloqueo_energizado;
#endif
    bateria_agregar(&bat, (uint16_t)analogReadMilliVolts(PIN_BATERIA), carga);
    cadena_fijar_bateria(&cad, bateria_tension_mv(&bat), bateria_soc(&bat), (uint8_t)bateria_estado(&bat));
#endif
    ui_publicar(s);

    /* Cierre de segundo: todo a la cola de t_comms, sin esperar. EVENTOS primero (contratos.h) */
    for (uint8_t i = 0; i < s->n_eventos; i++) {
        guardar(s->eventos[i]);
        encolar(CAR_DATOS, s->eventos[i]->datos, bloque_largo(s->eventos[i]));
    }
    guardar(s->ecg);
    encolar(CAR_DATOS, s->ecg->datos, bloque_largo(s->ecg));
    guardar(s->detector);
    encolar(CAR_DATOS, s->detector->datos, bloque_largo(s->detector));
    encolar(CAR_VIVO, &s->vivo, sizeof(s->vivo));
    for (uint8_t i = 0; i < s->n_urgentes; i++) encolar(CAR_ALARMA, &s->urgentes[i], sizeof(evento_t));

    char pa[64] = "";
#ifndef SIN_PRESION
    if (hx_deshabilitado) snprintf(pa, sizeof pa, " | PA sin HX711");
    else if (!med.tarado) snprintf(pa, sizeof pa, " | PA tarando (%u/s)", (unsigned)hx_ultimo_segundo);
    else snprintf(pa, sizeof pa, " | PA %s %.1f mmHg bomba %u (%u/s)", neumatica_fase_nombre(neu.fase), med.p_actual,
                  (unsigned)duty_bomba, (unsigned)hx_ultimo_segundo);
#endif
    char ba[56] = "";
#ifndef SIN_BATERIA
    if (bateria_soc(&bat) == BATERIA_SOC_SIN_MEDICION) snprintf(ba, sizeof ba, " | bat sin medición");
    else snprintf(ba, sizeof ba, " | bat %.2f V %u %%%s (pin %u mV)", bateria_tension_mv(&bat) / 1000.0f, bateria_soc(&bat),
                  bateria_estado(&bat) == BAT_BAJA ? " BAJA" : "", (unsigned)bat.ultimo_pin);
#endif
    Serial.printf("[%lu s] %s | FC %s%.1f | calidad %s | alarmas %d%s%s | ble %s | enviados %u, descartes %u/%u\n",
                  (unsigned long)(cad.n / FS_HZ), nombre_estado(s->estado_fsm), s->fc.valida ? "" : "(inválida) ",
                  s->fc.fc_lpm, calidad_nombre(s->clase_calidad), __builtin_popcount(s->vivo.fallas), pa, ba,
                  conexion != BLE_HS_CONN_HANDLE_NONE ? "conectado" : "anunciando",
                  (unsigned)enviados, (unsigned)descartes_cola, (unsigned)descartes_ble);
    for (uint8_t i = 0; i < s->n_urgentes; i++) {
        const evento_t &e = s->urgentes[i];
        if (e.tipo == EV_ALARMA)
            Serial.printf("  alarma id %u %s %s (prioridad %u, valor %ld)\n", (unsigned)e.id,
                          ui_alarma_nombre_corto(e.p.alarma.codigo), e.p.alarma.activa ? "ACTIVA" : "termina",
                          e.p.alarma.prioridad, (long)e.p.alarma.valor);
        else if (e.tipo == EV_PRESION)
            Serial.printf("  EV_PRESION id %u código %u\n", (unsigned)e.id, e.p.presion.codigo);
        else if (e.tipo == EV_TRANSICION_FSM)
            Serial.printf("  FSM: %s -> %s (causa %u)\n", nombre_estado(e.p.transicion.desde),
                          nombre_estado(e.p.transicion.hacia), e.p.transicion.causa);
        else if (e.tipo == EV_ACK_ALARMA)
            Serial.printf("  confirmada la alarma %u (evento %u)\n", (unsigned)e.p.ack.id_alarma, (unsigned)e.id);
    }
    if ((cad.n / FS_HZ) % 10 == 0) { imprimir_sd(); imprimir_bateria(); }
    atender_comandos();
}
