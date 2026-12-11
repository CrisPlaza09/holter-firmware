/* src/prueba_portatil/main.cpp — Portátil de prueba: ECG → cadena → BLE (flujo completo del 25 %).
 *
 * No es el firmware final (ese será sistema + t_acq + t_dsp + t_comms), sino la prueba del
 * flujo de datos con el hardware disponible:
 *
 *   núcleo 1, loop():  muestreo a 250 Hz (mismo lazo que el banco de prueba) → cadena
 *                      (qrs, fc, calidad, alarmas, bloques, eventos). Cada segundo deja en
 *                      una cola: bloque ECG, bloque de eventos, vivo_t y eventos urgentes.
 *                      Nunca espera al BLE: si la cola está llena, descarta y lo cuenta.
 *   núcleo 0, t_comms: saca de la cola y envía por BLE.
 *
 * Servicio BLE (contratos.h), la portátil es el periférico:
 *   CTRL   (write)    OP_SET_HORA, OP_CONFIRMAR_ALARMA, OP_MODO_VIVO_ON/OFF (OP_PEDIR_DESDE: 60 %)
 *   DATOS  (notify)   bloques ECG y de eventos, fragmentados (lib/fragmentos)
 *   ACK    (write)    se acepta y se ignora (marca de agua: 60 %)
 *   VIVO   (notify)   vivo_t cada segundo
 *   ALARMA (indicate) cada alarma y cada confirmación, además de ir en el bloque de eventos
 *
 * FSM de demostración (lib/fsm_demo, dentro de la cadena): REPOSO → ADQ_ECG ⇄ ALARMA.
 * LED de alarma en GPIO27 (salida de alarma del mapa de pines; LED + 330 Ω a GND) y, solo en
 * esta prueba, también en el LED azul de la DevKit (GPIO2; -D SIN_LED_PLACA para no usarlo:
 * GPIO2 es pin de arranque y en la PCB no se usa):
 *   apagado     = adquisición normal
 *   parpadeando = hay una alarma sin confirmar (2 Hz)
 *   fijo        = todas las alarmas activas están confirmadas
 * Serie a 115200: una línea por segundo con FC, calidad, enlace y descartes, y cada 10 s una
 * línea "#sd" con el estado de la microSD.
 *
 * microSD (lib/logger + lib/almacen; -D SIN_SD para no usarla): cada bloque cerrado se copia a
 * un buffer del pool y t_logger lo escribe en /sd/Snnnn/. Al arrancar se continúa la última
 * sesión de la tarjeta (los seq siguen desde lo recuperado + un salto); sin tarjeta, solo en
 * vivo. t_logger va en el núcleo 0 con prioridad 4 (debajo de t_comms): el driver de la SD
 * espera a la tarjeta sin ceder la CPU, y en el núcleo 1 le quitaría tiempo al muestreo.
 * Comandos por el monitor serie (una letra y Enter):
 *   n   cerrar la sesión y reiniciar con una sesión NUEVA
 *   s   imprimir el estado de la SD ahora
 *
 *   pio run -e prueba_portatil -t upload            (con -D PRUEBA_SINTETICA: sin electrodos) */
#include <Arduino.h>
#include <NimBLEDevice.h>
#include "cadena.h"
#include "fragmentos.h"
#include "ecg_sintetico.h"
#ifndef SIN_SD
#include "logger.h"
#endif

#define FS_HZ        250
#define PERIODO_US   (1000000UL / FS_HZ)
#define PIN_ECG      34
#define PIN_LO_P     4
#define PIN_LO_N     16
#define PIN_ALARMA   27
#define PIN_LED_PLACA 2

/* ------------------------------------------------------------ colas entre núcleos */

enum { CAR_DATOS = 0, CAR_VIVO = 1, CAR_ALARMA = 2 };

typedef struct {
    uint8_t  car;                   /* a qué característica va          */
    uint16_t largo;
    uint8_t  datos[TAM_BLOQUE_MAX];
} msg_ble_t;

static QueueHandle_t cola_tx;       /* msg_ble_t: loop → t_comms           */
static QueueHandle_t cola_conf;     /* uint32_t id de alarma: BLE → loop   */
static QueueHandle_t cola_hora;     /* uint64_t hora Unix ms: BLE → loop   */

/* ------------------------------------------------------------ estado BLE */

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
        switch (m.op) {
        case OP_SET_HORA:         xQueueSend(cola_hora, &m.t_ms, 0); break;
        case OP_CONFIRMAR_ALARMA: xQueueSend(cola_conf, &m.desde_seq, 0);
                                  Serial.printf("#ctrl confirmar alarma %u\n", (unsigned)m.desde_seq); break;
        case OP_MODO_VIVO_ON:     modo_vivo = true;  break;
        case OP_MODO_VIVO_OFF:    modo_vivo = false; break;
        case OP_PEDIR_DESDE:      Serial.printf("#ctrl histórico desde %u: no implementado (60 %%)\n", (unsigned)m.desde_seq); break;
        default:                  Serial.printf("#ctrl op desconocida %u\n", m.op);
        }
    }
};

class AckCb : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &info) override { /* marca de agua: 60 % */ }
};

/* ------------------------------------------------------------ t_comms (núcleo 0) */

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

/* ------------------------------------------------------------ microSD */

#ifndef SIN_SD
#define PEDIDO_SESION_NUEVA 0x5E5104A1u
RTC_NOINIT_ATTR static uint32_t pedido_sesion;   /* sobrevive a ESP.restart(), no a un corte */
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

static void atender_comandos(void)
{
    while (Serial.available()) {
        const int c = Serial.read();
        if (c == 's') imprimir_sd();
        if (c == 'n') {
            Serial.printf("#sd cerrando la sesión S%04u y reiniciando con una nueva…\n", sd.sesion);
            logger_cerrar(3000);
            pedido_sesion = PEDIDO_SESION_NUEVA;
            Serial.flush();
            ESP.restart();
        }
    }
}
#else
static void guardar(const bloque_t *) {}
static void imprimir_sd(void) {}
static void atender_comandos(void) {}
#endif

/* ------------------------------------------------------------ setup */

static cadena_t cad;
static uint8_t  led_modo = LED_APAGADO;

/* Se llama en cada muestra: el parpadeo se deriva del contador de muestras (125 = 0,5 s) */
static void aplicar_led(uint32_t n)
{
    static int ultimo = -1;
    int on = led_modo == LED_FIJO || (led_modo == LED_PARPADEO && (n % 125) < 63);
    if (on == ultimo) return;
    ultimo = on;
    digitalWrite(PIN_ALARMA, on);
#ifndef SIN_LED_PLACA
    digitalWrite(PIN_LED_PLACA, on);
#endif
}

static const char *nombre_estado(uint8_t e)
{
    static const char *n[] = {"reposo", "adquisición de ECG", "medición de presión",
                              "descarga del brazalete", "falla", "apagado seguro", "ALARMA"};
    return e < sizeof(n) / sizeof(n[0]) ? n[e] : "?";
}
#ifdef PRUEBA_SINTETICA
static ecg_sint_t sint;
#endif
static uint32_t proximo_us;

void setup()
{
    Serial.setTxBufferSize(1024);    /* sin buffer, cada línea bloquearía el lazo de 4 ms ~13 ms */
    Serial.begin(115200);
    delay(200);
    pinMode(PIN_ALARMA, OUTPUT);
    digitalWrite(PIN_ALARMA, LOW);
#ifndef SIN_LED_PLACA
    pinMode(PIN_LED_PLACA, OUTPUT);
    digitalWrite(PIN_LED_PLACA, LOW);
#endif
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
#ifndef SIN_SD
    /* La SD va antes que la cadena: define la sesión y desde qué seq e id seguir */
    const bool nueva = pedido_sesion == PEDIDO_SESION_NUEVA;
    pedido_sesion = 0;
    sd = logger_preparar(nueva ? ALMACEN_SESION_NUEVA : ALMACEN_SESION_ULTIMA);
    if (sd.tarjeta) {
        Serial.printf("#sd tarjeta %s de %u MB · sesión S%04u %s · seq %u, eventos %u, id > %u\n",
                      logger_tipo_tarjeta(sd.tipo_tarjeta), (unsigned)sd.tamano_mb, sd.sesion,
                      sd.sesion_creada ? "nueva" : (sd.continua ? "continuada" : "vacía"),
                      (unsigned)sd.seq_inicial, (unsigned)sd.seq_evt_inicial, (unsigned)sd.id_evento_base);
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

    cola_tx = xQueueCreate(12, sizeof(msg_ble_t));          /* ~6,5 kB: hasta 6 mensajes por segundo */
    cola_conf = xQueueCreate(4, sizeof(uint32_t));
    cola_hora = xQueueCreate(2, sizeof(uint64_t));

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
    logger_iniciar(0, 4);                                   /* núcleo 0, debajo de t_comms */
#endif
    Serial.printf("#portatil lista: sizeof(cadena_t)=%u, heap libre %u\n", (unsigned)sizeof(cadena_t), ESP.getFreeHeap());
    proximo_us = micros() + PERIODO_US;
}

/* ------------------------------------------------------------ loop (núcleo 1) */

void loop()
{
    while ((int32_t)(micros() - proximo_us) < 0) { }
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

    /* Pedidos del BLE (hora, confirmaciones): se aplican entre muestras */
    uint64_t hora;
    if (xQueueReceive(cola_hora, &hora, 0) == pdTRUE) cadena_fijar_hora(&cad, hora);
    uint32_t id;
    while (xQueueReceive(cola_conf, &id, 0) == pdTRUE) cadena_confirmar(&cad, id, 1);

    aplicar_led(cad.n);
    const cadena_salida_t *s;
    if (!cadena_muestra(&cad, x, fuera, &s)) return;
    led_modo = s->led;

    /* Cierre de segundo: todo a la cola de t_comms, sin esperar. EVENTOS primero (contratos.h):
     * un cambio de hora debe llegar antes que los bloques que ya usan el reloj nuevo */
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

    Serial.printf("[%lu s] %s | FC %s%.1f | calidad %s | alarmas activas %d | ble %s mtu %u | enviados %u, "
                  "descartes cola %u / ble %u, reintentos %u\n",
                  (unsigned long)(cad.n / FS_HZ), nombre_estado(s->estado_fsm), s->fc.valida ? "" : "(inválida) ",
                  s->fc.fc_lpm, calidad_nombre(s->clase_calidad), __builtin_popcount(s->vivo.fallas),
                  conexion != BLE_HS_CONN_HANDLE_NONE ? "conectado" : "anunciando", (unsigned)mtu,
                  (unsigned)enviados, (unsigned)descartes_cola, (unsigned)descartes_ble, (unsigned)reintentos);
    for (uint8_t i = 0; i < s->n_urgentes; i++) {
        const evento_t &e = s->urgentes[i];
        if (e.tipo == EV_ALARMA)
            Serial.printf("  alarma id %u código %u %s\n", (unsigned)e.id, e.p.alarma.codigo,
                          e.p.alarma.activa ? "ACTIVA" : "termina");
        else if (e.tipo == EV_TRANSICION_FSM)
            Serial.printf("  FSM: %s -> %s (causa %u)\n", nombre_estado(e.p.transicion.desde),
                          nombre_estado(e.p.transicion.hacia), e.p.transicion.causa);
        else if (e.tipo == EV_ACK_ALARMA)
            Serial.printf("  confirmada la alarma %u (evento %u)\n", (unsigned)e.p.ack.id_alarma, (unsigned)e.id);
    }
    if ((cad.n / FS_HZ) % 10 == 0) imprimir_sd();
    atender_comandos();
}
