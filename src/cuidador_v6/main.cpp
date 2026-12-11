/* src/cuidador_v6/main.cpp — Holter V6: nodo cuidador (BLE → WebSocket → dashboard).
 *
 * V6 = cuidador_v5 + {"op":"medir"} (botón "Medir presión" del dashboard) → OP_INICIAR_PRESION
 * por CTRL: la portátil infla con la bomba y mide sola. Lo demás, igual que V5:
 *
 * Es src/prueba_cuidador (probado en v3) más la presión arterial (INTEGRACION_ESP32.md §5.5):
 *   - guarda las últimas mediciones de presión (EV_PRESION) y se las reenvía a cada navegador
 *     que se conecta, igual que las alarmas: si la página se abre después de medir, la ve;
 *   - {"op":"tara"} → OP_TARA_PRESION y {"op":"abortar"} → OP_ABORTAR_PRESION por CTRL;
 *   - los bloques FLUJO_PRESION (mmHg × 1000) se reenvían como cualquier bloque: la página
 *     dibuja la curva de la medición;
 *   - el reporte (lib/resumen, versión 2) incluye la tabla de mediciones.
 * Lo que sigue es la descripción original de prueba_cuidador.
 *
 *
 * No es el firmware final (ese será ble_cuidador + web_cuidador + historial), sino la
 * prueba del flujo completo con la página que ya existe en data/:
 *
 *   BLE (central)   busca el servicio Holter, se conecta (MTU 247), se suscribe a DATOS,
 *                   VIVO y ALARMA; reensambla y verifica cada bloque (lib/fragmentos,
 *                   bloque_verificar) y lo deja en una cola.
 *   loop()          vacía la cola hacia el WebSocket /ws, envía el estado del enlace cada
 *                   segundo y escribe en CTRL los pedidos que llegan de la página.
 *   Página          data/index.html + app.js, servida desde LittleFS en el punto de acceso
 *                   "Holter-Cuidador" (clave holter-g11), en http://192.168.4.1
 *
 * Mensajes al navegador (los que decodifica app.js):
 *   binario [1][bloque verificado]  [2][vivo_t]  [3][evento_t]
 *   texto   {"tipo":"enlace","ble":…,"bloques":…,"perdidos":…,"crc":…,"kBps":…}
 * Del navegador:  {"op":"hora","t":ms} → OP_SET_HORA    {"op":"ack","id":n} → OP_CONFIRMAR_ALARMA
 *
 * Además guarda las últimas alarmas y confirmaciones, y se las reenvía a cada navegador
 * que se conecta (si se recarga la página, las alarmas siguen ahí).
 *
 * Reporte (data/reporte.html): el cuidador acumula un resumen por minuto de los bloques
 * DETECTOR (FC y calidad de cada segundo) y de EVENTOS (alarmas) que recibe (lib/resumen,
 * ~22 kB para 24 h). La página lo pide con {"op":"reporte"} y recibe
 * [4][reporte binario]. Solo incluye lo recibido: la página muestra la cobertura.
 *
 *   pio run -e cuidador_v6 -t uploadfs      (una vez: sube data/ a LittleFS)
 *   pio run -e cuidador_v6 -t upload */
#include <Arduino.h>
#include <WiFi.h>
#include <LittleFS.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <NimBLEDevice.h>
#include "contratos.h"
#include "bloques.h"
#include "fragmentos.h"
#include "resumen.h"

#define SSID    "Holter-Cuidador"
#define CLAVE   "holter-g11"

/* Mismos valores que lib/cuidador/mensajes_cuidador.h (tipo del primer byte) */
enum { MSG_BLOQUE = 1, MSG_VIVO = 2, MSG_EVENTO = 3, MSG_REPORTE = 4 };

typedef struct {
    uint16_t largo;
    uint8_t  datos[1 + TAM_BLOQUE_MAX];      /* datos[0] = tipo */
} msg_web_t;

static QueueHandle_t cola_web;               /* msg_web_t:  BLE → loop    */
static QueueHandle_t cola_ctrl;              /* ctrl_msg_t: web → loop    */
static QueueHandle_t cola_reporte;           /* uint32_t id de cliente WebSocket que pidió el reporte */

static resumen_t         resumen;            /* lo escribe la tarea BLE, lo lee loop() */
static SemaphoreHandle_t mutex_resumen;

static AsyncWebServer servidor(80);
static AsyncWebSocket ws("/ws");

/* ------------------------------------------------------------ BLE: estado y estadística */

static const NimBLEUUID SERVICIO(UUID_SERVICIO_HOLTER);
static NimBLEAddress    objetivo;
static volatile bool    hay_objetivo = false, conectado = false;
static NimBLEClient    *cliente = nullptr;
static NimBLERemoteCharacteristic *car_ctrl = nullptr;

static reensamblador_t   reens;               /* solo lo usa la tarea BLE */
static bool              primer_ecg = true;
static uint32_t          seq_ecg_esperado = 0;
static volatile uint32_t n_bloques = 0, n_crc = 0, n_perdidos = 0, n_bytes = 0, n_descartes_web = 0;

/* ------------------------------------------------------------ hora del navegador */

static volatile bool hay_hora = false;
static uint64_t      hora_base_ms = 0;
static uint32_t      hora_base_millis = 0;
static uint64_t hora_actual(void) { return hora_base_ms + (uint64_t)(millis() - hora_base_millis); }

/* ------------------------------------------------------------ historial de alarmas */

#define HIST_MAX 24
static evento_t      historial[HIST_MAX];
static uint8_t       hist_n = 0, hist_pos = 0;
static portMUX_TYPE  hist_mux = portMUX_INITIALIZER_UNLOCKED;

#define HIST_PA_MAX 8
static evento_t      hist_pa[HIST_PA_MAX];          /* V5: últimas mediciones de presión */
static uint8_t       pa_n = 0, pa_pos = 0;

static void anillo_agregar(evento_t *h, uint8_t max, uint8_t *n, uint8_t *pos, const evento_t *e)
{
    for (uint8_t i = 0; i < *n; i++) if (h[i].id == e->id) return;   /* repetido */
    h[*pos] = *e;
    *pos = (uint8_t)((*pos + 1) % max);
    if (*n < max) (*n)++;
}

/* Cada evento llega dos veces (bloque de eventos e indicación ALARMA): se guarda una */
static void historial_agregar(const evento_t *e)
{
    portENTER_CRITICAL(&hist_mux);
    if (e->tipo == EV_ALARMA || e->tipo == EV_ACK_ALARMA) anillo_agregar(historial, HIST_MAX, &hist_n, &hist_pos, e);
    else if (e->tipo == EV_PRESION) anillo_agregar(hist_pa, HIST_PA_MAX, &pa_n, &pa_pos, e);
    portEXIT_CRITICAL(&hist_mux);
}

/* ------------------------------------------------------------ BLE → cola web */

static void a_web(uint8_t tipo, const uint8_t *d, size_t n)
{
    static msg_web_t m;                       /* solo desde la tarea BLE */
    m.datos[0] = tipo;
    memcpy(m.datos + 1, d, n);
    m.largo = (uint16_t)(n + 1);
    if (xQueueSend(cola_web, &m, 0) != pdTRUE) n_descartes_web++;
}

static void al_recibir_datos(NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool)
{
    if (reens_agregar(&reens, d, n) != REENS_COMPLETO) return;
    if (!bloque_verificar(reens.buf, reens.largo)) { n_crc++; return; }
    cabecera_bloque_t c;
    memcpy(&c, reens.buf, sizeof(c));
    if (c.flujo == FLUJO_ECG) {
        if (!primer_ecg && c.seq > seq_ecg_esperado) n_perdidos += c.seq - seq_ecg_esperado;
        primer_ecg = false;
        seq_ecg_esperado = c.seq + 1;
    }
    if (c.flujo == FLUJO_EVENTOS || c.flujo == FLUJO_DETECTOR) {
        xSemaphoreTake(mutex_resumen, portMAX_DELAY);
        resumen_agregar_bloque(&resumen, reens.buf, reens.largo);
        xSemaphoreGive(mutex_resumen);
    }
    if (c.flujo == FLUJO_EVENTOS) {
        for (uint16_t i = 0; i < c.n_items; i++) {
            evento_t e;
            memcpy(&e, reens.buf + TAM_CABECERA + (size_t)i * sizeof(evento_t), sizeof(e));
            historial_agregar(&e);
        }
    }
    n_bloques++;
    n_bytes += reens.largo;
    a_web(MSG_BLOQUE, reens.buf, reens.largo);
}

static void al_recibir_vivo(NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool)
{
    if (n == sizeof(vivo_t)) a_web(MSG_VIVO, d, n);
}

static void al_recibir_alarma(NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool)
{
    if (n != sizeof(evento_t)) return;
    evento_t e;
    memcpy(&e, d, sizeof(e));
    historial_agregar(&e);
    a_web(MSG_EVENTO, d, n);
}

class EscaneoCb : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice *d) override {
        if (!hay_objetivo && d->isAdvertisingService(SERVICIO)) {
            objetivo = d->getAddress();
            hay_objetivo = true;
            NimBLEDevice::getScan()->stop();
            Serial.printf("#portátil encontrada: %s (%d dBm)\n", objetivo.toString().c_str(), d->getRSSI());
        }
    }
};

class ClienteCb : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient *, int razon) override {
        conectado = false;
        hay_objetivo = false;
        car_ctrl = nullptr;
        Serial.printf("#portátil desconectada (razón %d)\n", razon);
    }
};

static void escribir_ctrl(const ctrl_msg_t *m)
{
    if (conectado && car_ctrl) car_ctrl->writeValue((const uint8_t *)m, sizeof(*m), true);
}

static bool conectar(void)
{
    if (!cliente) {
        cliente = NimBLEDevice::createClient();
        cliente->setClientCallbacks(new ClienteCb(), true);
        cliente->setConnectionParams(12, 24, 0, 400);      /* 15–30 ms: sobra para ~1 kB/s en vivo */
        cliente->setConnectTimeout(5000);
    }
    if (!cliente->connect(objetivo)) { Serial.println("#no se pudo conectar"); return false; }
    cliente->setDataLen(251);
    NimBLERemoteService *svc = cliente->getService(SERVICIO);
    NimBLERemoteCharacteristic *datos = svc ? svc->getCharacteristic(UUID_CAR_DATOS) : nullptr;
    NimBLERemoteCharacteristic *vivo = svc ? svc->getCharacteristic(UUID_CAR_VIVO) : nullptr;
    NimBLERemoteCharacteristic *alarma = svc ? svc->getCharacteristic(UUID_CAR_ALARMA) : nullptr;
    NimBLERemoteCharacteristic *ctrl = svc ? svc->getCharacteristic(UUID_CAR_CTRL) : nullptr;
    reens_iniciar(&reens);
    primer_ecg = true;
    if (!datos || !vivo || !alarma || !ctrl ||
        !datos->subscribe(true, al_recibir_datos) ||
        !vivo->subscribe(true, al_recibir_vivo) ||
        !alarma->subscribe(false, al_recibir_alarma)) {     /* false = indicaciones */
        Serial.println("#faltan características o no se pudo suscribir");
        cliente->disconnect();
        return false;
    }
    car_ctrl = ctrl;
    conectado = true;
    ctrl_msg_t m;
    memset(&m, 0, sizeof(m));
    m.op = OP_MODO_VIVO_ON;
    escribir_ctrl(&m);
    if (hay_hora) {
        m.op = OP_SET_HORA;
        m.t_ms = hora_actual();
        escribir_ctrl(&m);
    }
    Serial.printf("#portátil conectada (MTU %u)\n", cliente->getMTU());
    return true;
}

/* ------------------------------------------------------------ WebSocket */

static void al_evento_ws(AsyncWebSocket *, AsyncWebSocketClient *cli, AwsEventType tipo, void *arg,
                         uint8_t *data, size_t len)
{
    if (tipo == WS_EVT_CONNECT) {
        Serial.printf("#navegador conectado (%u en total)\n", (unsigned)ws.count());
        uint8_t buf[1 + sizeof(evento_t)];
        buf[0] = MSG_EVENTO;
        portENTER_CRITICAL(&hist_mux);
        evento_t copia[HIST_MAX + HIST_PA_MAX];
        uint8_t n = hist_n, ini = (uint8_t)((hist_pos + HIST_MAX - hist_n) % HIST_MAX);
        for (uint8_t i = 0; i < n; i++) copia[i] = historial[(ini + i) % HIST_MAX];
        const uint8_t ini_pa = (uint8_t)((pa_pos + HIST_PA_MAX - pa_n) % HIST_PA_MAX);
        for (uint8_t i = 0; i < pa_n; i++) copia[n + i] = hist_pa[(ini_pa + i) % HIST_PA_MAX];
        n = (uint8_t)(n + pa_n);
        portEXIT_CRITICAL(&hist_mux);
        for (uint8_t i = 0; i < n; i++) {                 /* en orden: activación antes que confirmación */
            memcpy(buf + 1, &copia[i], sizeof(evento_t));
            cli->binary(buf, sizeof(buf));
        }
        return;
    }
    if (tipo != WS_EVT_DATA) return;
    AwsFrameInfo *info = (AwsFrameInfo *)arg;
    if (!info->final || info->index != 0 || info->len != len || info->opcode != WS_TEXT || len > 120) return;
    char txt[128];
    memcpy(txt, data, len);
    txt[len] = '\0';
    ctrl_msg_t m;
    memset(&m, 0, sizeof(m));
    const char *p;
    if (strstr(txt, "\"op\":\"hora\"") && (p = strstr(txt, "\"t\":"))) {
        hora_base_ms = strtoull(p + 4, nullptr, 10);
        hora_base_millis = millis();
        hay_hora = true;
        m.op = OP_SET_HORA;
        m.t_ms = hora_base_ms;
        xQueueSend(cola_ctrl, &m, 0);
    } else if (strstr(txt, "\"op\":\"reporte\"")) {
        uint32_t id = cli->id();
        xQueueSend(cola_reporte, &id, 0);           /* se arma en loop(), no en la tarea de red */
    } else if (strstr(txt, "\"op\":\"tara\"")) {
        m.op = OP_TARA_PRESION;
        xQueueSend(cola_ctrl, &m, 0);
        Serial.println("#navegador pide la tara del sensor de presión");
    } else if (strstr(txt, "\"op\":\"medir\"")) {
        m.op = OP_INICIAR_PRESION;
        xQueueSend(cola_ctrl, &m, 0);
        Serial.println("#navegador pide medir la presión");
    } else if (strstr(txt, "\"op\":\"abortar\"")) {
        m.op = OP_ABORTAR_PRESION;
        xQueueSend(cola_ctrl, &m, 0);
        Serial.println("#navegador aborta la medición de presión");
    } else if (strstr(txt, "\"op\":\"ack\"") && (p = strstr(txt, "\"id\":"))) {
        m.op = OP_CONFIRMAR_ALARMA;
        m.desde_seq = (uint32_t)strtoul(p + 5, nullptr, 10);
        xQueueSend(cola_ctrl, &m, 0);
        Serial.printf("#navegador confirma la alarma %u\n", (unsigned)m.desde_seq);
    }
}

/* ------------------------------------------------------------ reporte */

static void enviar_reporte(uint32_t cliente_ws)
{
    xSemaphoreTake(mutex_resumen, portMAX_DELAY);
    resumen_enlace(&resumen, n_bloques, n_perdidos, n_crc);
    size_t n = resumen_tamano(&resumen);
    uint8_t *buf = (uint8_t *)malloc(1 + n);                  /* hasta ~23 kB con 24 h */
    size_t escrito = buf ? resumen_serializar(&resumen, buf + 1, n) : 0;
    xSemaphoreGive(mutex_resumen);
    if (!escrito) { Serial.printf("#reporte: sin memoria (%u B)\n", (unsigned)(1 + n)); free(buf); return; }
    buf[0] = MSG_REPORTE;
    ws.binary(cliente_ws, buf, 1 + escrito);                  /* la librería copia el mensaje */
    free(buf);
    Serial.printf("#reporte enviado: %u B, %u minutos\n", (unsigned)(1 + escrito),
                  (unsigned)(resumen.minuto_total < RESUMEN_MAX_MIN ? resumen.minuto_total : RESUMEN_MAX_MIN));
}

/* ------------------------------------------------------------ setup y loop */

void setup()
{
    Serial.begin(115200);
    delay(200);
    cola_web = xQueueCreate(16, sizeof(msg_web_t));          /* ~8,5 kB */
    cola_ctrl = xQueueCreate(8, sizeof(ctrl_msg_t));
    cola_reporte = xQueueCreate(4, sizeof(uint32_t));
    mutex_resumen = xSemaphoreCreateMutex();
    resumen_iniciar(&resumen);

    WiFi.softAP(SSID, CLAVE);
    Serial.printf("#red %s, página en http://%s\n", SSID, WiFi.softAPIP().toString().c_str());
    if (!LittleFS.begin(false)) Serial.println("#LittleFS vacío: correr 'pio run -e cuidador_v6 -t uploadfs'");
    ws.onEvent(al_evento_ws);
    servidor.addHandler(&ws);
    servidor.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");
    servidor.onNotFound([](AsyncWebServerRequest *r) {
        r->send(404, "text/plain", "No encontrado. ¿Se subió data/ con 'pio run -e cuidador_v6 -t uploadfs'?");
    });
    servidor.begin();

    NimBLEDevice::init("Holter-Cuidador");
    NimBLEDevice::setMTU(247);
    NimBLEScan *scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(new EscaneoCb(), false);
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(60);                                     /* deja tiempo de radio al WiFi */
    Serial.printf("#cuidador V6 listo, heap libre %u\n", ESP.getFreeHeap());
}

void loop()
{
    static uint32_t t_ult = 0, bytes_ant = 0;
    static msg_web_t m;
    NimBLEScan *scan = NimBLEDevice::getScan();
    if (!conectado) {
        if (hay_objetivo) { if (!conectar()) { hay_objetivo = false; delay(500); } }
        else if (!scan->isScanning()) scan->start(0, false, true);
    }

    while (xQueueReceive(cola_web, &m, 0) == pdTRUE)
        if (ws.count()) ws.binaryAll(m.datos, m.largo);

    ctrl_msg_t c;
    while (xQueueReceive(cola_ctrl, &c, 0) == pdTRUE) escribir_ctrl(&c);

    uint32_t cliente_rep;
    while (xQueueReceive(cola_reporte, &cliente_rep, 0) == pdTRUE) enviar_reporte(cliente_rep);

    if (millis() - t_ult >= 1000) {
        t_ult = millis();
        uint32_t by = n_bytes;
        float kbps = (by - bytes_ant) / 1024.0f;
        bytes_ant = by;
        char j[160];
        snprintf(j, sizeof j, "{\"tipo\":\"enlace\",\"ble\":%s,\"bloques\":%u,\"perdidos\":%u,\"crc\":%u,\"kBps\":%.2f}",
                 conectado ? "true" : "false", (unsigned)n_bloques, (unsigned)n_perdidos, (unsigned)n_crc, kbps);
        ws.cleanupClients();
        if (ws.count()) ws.textAll(j);
        Serial.printf("ble %s | bloques %u, perdidos %u, crc malos %u, %.2f kB/s | navegadores %u | descartes web %u\n",
                      conectado ? "conectado" : "buscando", (unsigned)n_bloques, (unsigned)n_perdidos,
                      (unsigned)n_crc, kbps, (unsigned)ws.count(), (unsigned)n_descartes_web);
    }
    delay(5);
}
