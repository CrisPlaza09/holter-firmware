/* src/cuidador_v7/main.cpp — Holter V7: nodo cuidador (BLE → WebSocket → dashboard).
 *
 * V11.8 (17-11-2026), tras la primera prueba de V11.7 (la página en vivo funciona; al abrir el reporte
 *   el cuidador se reinicia):
 *   - Política del grupo: con alguien conectado a la red del cuidador, el histórico queda EN PAUSA
 *     (solo vivo y página); al desconectarse se reanuda desde donde quedó. Tope de 30 min de pausa
 *     continua (después, frenado). lib/modo_cuidador.
 *   - /api/cobertura LIVIANO (informe_cobertura_liviana): solo los rangos en RAM, sin leer la
 *     microSD dentro de la tarea de red. El desglose con hora, presión y eventos, y el ECG desde la
 *     microSD, pasan al PC (tools/comparar_tarjetas.py). /api/ecg queda solo para pruebas a mano.
 *   - Al arrancar abre la última sesión de la microSD: el reporte muestra lo guardado aunque la
 *     portátil no esté conectada.
 * V11.7 (16-11-2026): cuidador por modos (docs/CONTINUAR_V7_2.md §10).
 *   - lib/modo_cuidador decide RECOLECCIÓN / VISUALIZACIÓN y qué hace el histórico (libre, frenado o
 *     en pausa). Por defecto es AUTOMÁTICO y el WiFi no se apaga: el histórico se pausa mientras un
 *     navegador carga la página o el ECG guardado, va frenado con la página abierta y libre si no
 *     hay nadie. Con -D MODO_CON_BOTON: WiFi apagado hasta apretar BOOT (GPIO0), LED en GPIO2.
 *   - Pausa real del histórico (lib/sincro, sincro_pausar): reemplaza los pedidos en curso.
 *   - RAM: microSD montada con SD_MAX_ARCHIVOS = 3 archivos (antes 5), sin temporales estáticos en
 *     lib/deposito ni en lib/informe. Líneas "#mem" en cada etapa del arranque.
 *   - Corrige las respuestas de /api/cobertura y /api/ecg: el servidor seguía leyendo el buffer
 *     después de que el main lo liberaba (cola de la respuesta con basura si pasaba de ~5,6 kB).
 *   - Comandos por serie para medir: ? (ayuda), m, w, h, v.
 * V11.6 (16-11-2026): el pedido abierto del histórico termina al llegar al primer bloque en vivo
 *   (antes quedaba "PIDIENDO" para siempre: el vivo hacía subir la marca); la página se sirve
 *   comprimida (data/*.gz, tools/comprimir_pagina.py) y con caché; una línea "#web" por pedido.
 * V11.4 (16-11-2026), tras las pruebas en placa:
 *   - Se QUITA el WiFi cliente + NTP de V10 (RAM y radio compartida con el BLE). La hora vuelve a
 *     venir del navegador del computador; a futuro, de un módulo de reloj en el cuidador.
 *     Se quitan /api/red, Preferences y /config.html.
 *   - Red del punto de acceso: "Holter-Cuidador-G11" (clave "holter-g11").
 *   - Freno del histórico mientras alguien usa la página (WebSocket abierto o pedido HTTP en los
 *     últimos 15 s): el ACK sube a lo más 5 seq por flujo cada 0,5 s (lib/sincro, ack_paso_max).
 *   - V11.1–V11.3: NimBLE se inicia primero; colas más chicas; archivos del depósito sin buffer de
 *     stdio; resumen en vivo de 4 h; 128 tramos por flujo; sin bucle al llenarse los rangos.
 *
 * V10 (15-11-2026), fase 1 de la comunicación (docs/CONTINUAR_V7_2.md §7):
 *   - microSD (módulo SPI con regulador: VCC a 5 V; SCK 18, MISO 19, MOSI 23, CS 5): cada bloque
 *     verificado se guarda en /sd/cuidador con lib/deposito (mismo formato que la portátil,
 *     escritura por seq en cualquier orden, rangos recibidos persistentes). Tarea t_deposito;
 *     sincroniza cada 2 s. Sin tarjeta, sigue igual que antes (solo en vivo).
 *   - WiFi cliente (WIFI_AP_STA) con la red guardada en NVS desde /config.html, y hora por NTP
 *     (UTC). La hora se envía a la portátil al conectarse y cada hora. Sin internet, la del
 *     navegador como antes. Al unirse a la red, el punto de acceso pasa al canal de esa red
 *     (los navegadores conectados se desconectan unos segundos).
 *   - /api/red (GET/POST) y /api/deposito (GET); el JSON de enlace incluye microSD y NTP.
 *   - Al arrancar mide el costo del CRC32 de un bloque de 532 B (línea #crc32).
 * V10 fase 2: pide el histórico a la portátil (lib/sincro en t_deposito): al conectarse, desde la
 *   marca de agua de cada flujo; cada 0,5 s confirma (ACK) lo ya sincronizado en la microSD; cada
 *   10 s pide los huecos. El histórico llega por la característica HIST y no va a la página en vivo.
 *
 * V8.2 (15-11-2026): la presión objetivo es fija (160 mmHg, en la portátil): se quita lo de V7.1
 *   ({"op":"objetivo"} del navegador, el valor guardado y su reenvío por CTRL y por WebSocket).
 * V7 = V6 sin cambios de lógica (el motivo del aborto viaja dentro de EV_PRESION).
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
 *                   "Holter-Cuidador-G11" (clave holter-g11; V11.4), en http://192.168.4.1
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
 *   pio run -e cuidador_v7 -t uploadfs      (una vez: sube data/ a LittleFS)
 *   pio run -e cuidador_v7 -t upload */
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
#include <SPI.h>
#include <SD.h>
#include "deposito.h"
#include "sincro.h"
#include "hist_emisor.h"
#include "informe.h"
#include "crc32.h"
#include "modo_cuidador.h"
#include <memory>

#define SSID    "Holter-Cuidador-G11"     /* V11.4: con el número de grupo */
#define CLAVE   "holter-g11"
#define PIN_SD_SCK  18
#define PIN_SD_MISO 19
#define PIN_SD_MOSI 23
#define PIN_SD_CS   5
#define RAIZ_SD     "/sd/cuidador"
/* V11.7: archivos que FatFs puede tener abiertos a la vez. Al montar reserva ~4,1 kB de RAM por
 * cada uno (ESTIMACIÓN: sector máximo de 4096 B en el core precompilado; lo confirma la línea
 * "#mem tras SD.begin"). 3 = 2 de datos (lib/deposito cierra el más viejo) + RANGOS. Con
 * -D SD_MAX_ARCHIVOS=5 queda como V11.6 (los 4 flujos abiertos). */
#ifndef SD_MAX_ARCHIVOS
#define SD_MAX_ARCHIVOS 3
#endif
/* V11.7, solo con -D MODO_CON_BOTON (tocan el mapa de pines del cuidador: confirmarlo antes) */
#define PIN_BOTON   0                      /* botón BOOT de la DevKit: a GND al apretar          */
#define PIN_LED     2                      /* LED de la DevKit: encendido en VISUALIZACIÓN       */
#define VERSION     "V11.8"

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
static NimBLERemoteCharacteristic *car_ctrl = nullptr, *car_ack = nullptr;
static reensamblador_t   reens_hist;          /* V10: HIST (solo la tarea BLE) */
static volatile uint32_t n_hist = 0, n_marcas = 0;

static reensamblador_t   reens;               /* solo lo usa la tarea BLE */
static bool              primer_ecg = true;
static uint32_t          seq_ecg_esperado = 0;
static volatile uint32_t n_bloques = 0, n_crc = 0, n_perdidos = 0, n_bytes = 0, n_descartes_web = 0;

/* ------------------------------------------------------------ hora del navegador */

static volatile bool hay_hora = false;          /* hora del navegador (respaldo)            */
static uint64_t      hora_base_ms = 0;
static uint32_t      hora_base_millis = 0;

/* V11.4: la hora es la del navegador (el NTP de V10 se quitó). A futuro: módulo de reloj. */
static uint64_t hora_actual(void) { return hora_base_ms + (uint64_t)(millis() - hora_base_millis); }

/* V11.7: actividad de la página, contada donde ocurre (tarea de red) y leída en loop() */
static volatile uint32_t n_cargas = 0;            /* pedidos pesados: archivos de la página y ECG guardado */
static volatile uint32_t n_livianos = 0;          /* el resto: /api/cobertura, mensajes del WebSocket      */
static volatile uint8_t  nivel_hist = MODO_HIST_LIBRE;   /* loop() → t_deposito                            */

static void mem(const char *etapa)
{
    Serial.printf("#mem %s: heap libre %u, bloque mayor %u, mínimo %u\n", etapa,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), (unsigned)ESP.getMinFreeHeap());
}

/* ------------------------------------------------------------ V10: microSD (lib/deposito) */

static deposito_t        deposito;
static sincro_t          sincro;                  /* V10: solo t_deposito */
static SemaphoreHandle_t mutex_dep;              /* V10: depósito entre t_deposito y el servidor web */
static volatile bool     sd_ok = false, pidiendo = false;
enum { DEP_VIVO = 0, DEP_HIST = 1, DEP_CONECTADO = 2, DEP_DESCONECTADO = 3 };
typedef struct { uint8_t tipo; bloque_t b; } item_dep_t;
static QueueHandle_t     cola_dep;                /* item_dep_t: BLE → t_deposito (en orden) */
typedef struct { uint8_t es_ack; ctrl_msg_t c; ack_msg_t a; } salida_ble_t;
static QueueHandle_t     cola_salida;             /* salida_ble_t: t_deposito → loop (escritura BLE) */
static volatile uint32_t n_guardados = 0, n_errores_sd = 0, n_descartes_dep = 0;
static SPIClass          spi_sd(VSPI);

static void dep_item(const item_dep_t *it, uint32_t ahora)
{
    const cabecera_bloque_t *c = bloque_cabecera_c(&it->b);
    int r = DEP_OK;
    uint32_t a, b;
    switch (it->tipo) {
    case DEP_CONECTADO:    sincro_conectado(&sincro, ahora); return;
    case DEP_DESCONECTADO: sincro_desconectado(&sincro); return;
    case DEP_VIVO:
        r = deposito_escribir(&deposito, &it->b);
        sincro_vivo(&sincro, c->sesion, c->flujo, c->seq, ahora);
        break;
    case DEP_HIST:
        if (hist_es_marca(&it->b, &a, &b)) {
            r = deposito_marcar_ausentes(&deposito, c->sesion, c->flujo, a, b);
            sincro_hist(&sincro, c->flujo, true, ahora);
            Serial.printf("#hist la portátil no tiene %s %u–%u (hueco)\n",
                          c->flujo == FLUJO_ECG ? "ECG" : c->flujo == FLUJO_PRESION ? "PRE" : c->flujo == FLUJO_EVENTOS ? "EVT" : "DET",
                          (unsigned)a, (unsigned)b);
            return;
        }
        r = deposito_escribir(&deposito, &it->b);
        sincro_hist(&sincro, c->flujo, false, ahora);
        break;
    }
    if (r == DEP_OK) n_guardados++;
    else if (r == DEP_ERR_LLENO) {                          /* V11.3: escrito, pero sin anotar */
        n_errores_sd++;
        if (sincro.f[c->flujo].sin_respuesta < SINCRO_SIN_RESPUESTA_MAX)
            Serial.printf("#sd rangos llenos en el flujo %u: deja de pedir su histórico (demasiados huecos en la "
                          "sesión; en la portátil, 'n' empieza una sesión nueva)\n", c->flujo);
        sincro_lleno(&sincro, c->flujo);
    }
    else if (r < 0) { n_errores_sd++; Serial.printf("#sd no se guardó el bloque: %s\n", deposito_error_texto(r)); }
}

static void t_deposito(void *)
{
    static item_dep_t it;
    static sincro_salida_t out;
    uint32_t t_sinc = millis(), t_paso = millis();
    sincro_iniciar(&sincro);
    for (;;) {
        if (xQueueReceive(cola_dep, &it, pdMS_TO_TICKS(100)) == pdTRUE) {
            xSemaphoreTake(mutex_dep, portMAX_DELAY);
            dep_item(&it, millis());
            while (xQueueReceive(cola_dep, &it, 0) == pdTRUE) dep_item(&it, millis());   /* en lote */
            xSemaphoreGive(mutex_dep);
        }
        const uint32_t ahora = millis();
        if (ahora - t_paso < SINCRO_ACK_MS) continue;
        t_paso = ahora;
        /* fsync cada 0,5 s mientras se pide histórico (el ACK debe decir lo que ya está en la tarjeta) */
        xSemaphoreTake(mutex_dep, portMAX_DELAY);
        bool sinc_ok = true;
        if (sincro_activo(&sincro) || ahora - t_sinc >= 2000) {
            t_sinc = ahora;
            sinc_ok = deposito_sincronizar(&deposito) == DEP_OK;
        }
        const uint8_t nivel = nivel_hist;                     /* V11.7: lo decide lib/modo_cuidador */
        sincro.ack_paso_max = nivel == MODO_HIST_FRENADO ? 5 : 0;
        sincro_pausar(&sincro, nivel == MODO_HIST_PAUSADO);
        if (sinc_ok) sincro_paso(&sincro, &deposito, ahora, &out);
        else { n_errores_sd++; out.n_pedidos = out.n_acks = 0; }
        const bool en_pausa = sincro.pausado;
        xSemaphoreGive(mutex_dep);
        pidiendo = sincro_activo(&sincro);
        salida_ble_t sb;
        for (int i = 0; i < out.n_pedidos; i++) {
            memset(&sb, 0, sizeof sb);
            sb.c = out.pedidos[i];
            xQueueSend(cola_salida, &sb, 0);
            if (en_pausa) {                                   /* V11.7: el pedido de 1 seq que detiene a la portátil */
                Serial.printf("#hist pausa: flujo %u detenido en %u\n", sb.c.flujo, (unsigned)sb.c.desde_seq);
                continue;
            }
            Serial.printf("#hist pido flujo %u desde %u hasta %s (sesión %u)\n", sb.c.flujo, (unsigned)sb.c.desde_seq,
                          (uint32_t)sb.c.t_ms == PEDIDO_ABIERTO ? "el vivo" : String((uint32_t)sb.c.t_ms).c_str(),
                          (unsigned)sincro.sesion);
        }
        for (int i = 0; i < out.n_acks; i++) {
            memset(&sb, 0, sizeof sb);
            sb.es_ack = 1;
            sb.a = out.acks[i];
            xQueueSend(cola_salida, &sb, 0);
        }
    }
}

static void a_deposito(uint8_t tipo, const uint8_t *d, size_t n)
{
    if (!sd_ok || !cola_dep) return;
    static item_dep_t it;                         /* solo desde la tarea BLE */
    it.tipo = tipo;
    if (n) memcpy(it.b.datos, d, n);
    if (xQueueSend(cola_dep, &it, tipo >= DEP_CONECTADO ? pdMS_TO_TICKS(50) : 0) != pdTRUE) n_descartes_dep++;
}

/* V10: costo del CRC32 de un bloque de 532 B (para decidir con datos si se mantiene) */
static void medir_crc32(void)
{
    static uint8_t buf[TAM_BLOQUE_ECG];
    for (size_t i = 0; i < sizeof buf; i++) buf[i] = (uint8_t)(i * 7);
    volatile uint32_t c = 0;
    const uint32_t t0 = micros();
    for (int k = 0; k < 200; k++) c ^= crc32_calcular(buf, sizeof buf);
    const float us = (micros() - t0) / 200.0f;
    Serial.printf("#crc32: %.1f us por bloque de %u B (%u MHz); ~3 bloques/s en vivo = %.4f %% de un núcleo\n",
                  us, (unsigned)sizeof buf, (unsigned)(getCpuFrequencyMhz()), 3.0f * us / 1e4f);
    (void)c;
}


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
    a_deposito(DEP_VIVO, reens.buf, reens.largo);           /* V10: a la microSD (t_deposito) */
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

/* V10: histórico (va a la microSD, no a la página en vivo) */
static void al_recibir_hist(NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool)
{
    if (reens_agregar(&reens_hist, d, n) != REENS_COMPLETO) return;
    if (!bloque_verificar(reens_hist.buf, reens_hist.largo)) { n_crc++; return; }
    n_hist++;
    n_bytes += reens_hist.largo;
    a_deposito(DEP_HIST, reens_hist.buf, reens_hist.largo);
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
        car_ctrl = car_ack = nullptr;
        a_deposito(DEP_DESCONECTADO, nullptr, 0);
        Serial.printf("#portátil desconectada (razón %d)\n", razon);
    }
};

static void escribir_ctrl(const ctrl_msg_t *m)
{
    if (conectado && car_ctrl) car_ctrl->writeValue((const uint8_t *)m, sizeof(*m), true);
}

static void escribir_ack(const ack_msg_t *a)
{
    if (conectado && car_ack) car_ack->writeValue((const uint8_t *)a, sizeof(*a), true);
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
    NimBLERemoteCharacteristic *hist = svc ? svc->getCharacteristic(UUID_CAR_HIST) : nullptr;   /* V10 */
    NimBLERemoteCharacteristic *ack = svc ? svc->getCharacteristic(UUID_CAR_ACK) : nullptr;
    reens_iniciar(&reens);
    reens_iniciar(&reens_hist);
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
    car_ack = ack;
    conectado = true;
    /* V10: histórico solo si la portátil lo ofrece (V10+) y hay microSD donde guardarlo */
    if (hist && ack && sd_ok && hist->subscribe(true, al_recibir_hist)) a_deposito(DEP_CONECTADO, nullptr, 0);
    else Serial.printf("#hist no se pedirá histórico (%s)\n", !sd_ok ? "cuidador sin microSD" : "la portátil no tiene HIST: firmware anterior a V10");
    ctrl_msg_t m;
    memset(&m, 0, sizeof(m));
    m.op = OP_MODO_VIVO_ON;
    escribir_ctrl(&m);
    if (hay_hora) {                                          /* hora del navegador */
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
    n_livianos++;                                            /* V11.7: actividad de la página */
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

/* ------------------------------------------------------------ V11.7: servidor web y red */

/* Respuesta con un buffer pedido con malloc que queda a cargo de la respuesta y se libera cuando
 * termina de enviarse. V11.6 hacía r->send(200, tipo, buf, n); free(buf): la librería no copia el
 * contenido y lo sigue leyendo después (envía lo que cabe en el buffer TCP, ~5,6 kB, y el resto
 * cuando el navegador confirma), así que el final de una respuesta más larga salía de memoria ya
 * liberada (16 bloques de /api/ecg son 8,5 kB). */
static void enviar_propio(AsyncWebServerRequest *r, const char *tipo, uint8_t *buf, size_t n)
{
    if (n == 0) { free(buf); r->send(200, tipo, ""); return; }
    std::shared_ptr<uint8_t> propio(buf, free);
    r->send(tipo, n, [propio, n](uint8_t *dst, size_t max, size_t pos) -> size_t {
        const size_t k = pos >= n ? 0 : (n - pos < max ? n - pos : max);
        memcpy(dst, propio.get() + pos, k);
        return k;
    });
}

static void registrar_rutas(void)
{
    ws.onEvent(al_evento_ws);
    servidor.addHandler(&ws);
    /* V10 fase 3: desglose de lo guardado (lib/informe) y ECG desde la microSD para el reporte */
    servidor.on("/api/cobertura", HTTP_GET, [](AsyncWebServerRequest *r) {
        n_livianos++;
        /* V11.8: liviano, solo con lo que el depósito tiene en RAM (no lee la microSD). Las listas de
         * intervalos del ECG ocupan ~20 B cada una; si no caben, salen solo los números. */
        const size_t MAX = 3072;
        char *j = (char *)malloc(MAX);
        if (!j) { r->send(503, "application/json", "{\"error\":\"sin memoria\"}"); return; }
        const uint8_t nivel = nivel_hist;
        int k = snprintf(j, MAX, "{\"sd\":%s,\"ble\":%s,\"pidiendo\":%s,\"pausa\":%s,\"freno\":%s,\"hist\":%u,"
                         "\"guardados\":%u,\"errores\":%u,\"d\":",
                         sd_ok ? "true" : "false", conectado ? "true" : "false", pidiendo ? "true" : "false",
                         nivel == MODO_HIST_PAUSADO ? "true" : "false", nivel == MODO_HIST_FRENADO ? "true" : "false",
                         (unsigned)n_hist, (unsigned)n_guardados, (unsigned)(n_errores_sd + n_descartes_dep));
        size_t n = 0;
        if (sd_ok && xSemaphoreTake(mutex_dep, pdMS_TO_TICKS(300)) == pdTRUE) {
            n = informe_cobertura_liviana(&deposito, j + k, MAX - k - 2);
            xSemaphoreGive(mutex_dep);
        }
        if (!n) n = (size_t)snprintf(j + k, MAX - k, "{\"sesion\":null}");
        j[k + n] = '}';
        enviar_propio(r, "application/json", (uint8_t *)j, k + n + 1);
    });
    /* Solo para pruebas a mano (V11.8: la página ya no lo usa): http://192.168.4.1/api/ecg?desde=0&n=1 */
    servidor.on("/api/ecg", HTTP_GET, [](AsyncWebServerRequest *r) {
        n_cargas++;                                            /* V11.7: pesado → pausa el histórico */
        if (!sd_ok || !r->hasParam("desde")) { r->send(400, "text/plain", "falta desde (o no hay microSD)"); return; }
        const uint32_t desde = strtoul(r->getParam("desde")->value().c_str(), nullptr, 10);
        uint16_t n = r->hasParam("n") ? (uint16_t)strtoul(r->getParam("n")->value().c_str(), nullptr, 10) : INFORME_ECG_MAX;
        if (n > INFORME_ECG_MAX) n = INFORME_ECG_MAX;
        const size_t MAX = (size_t)(n ? n : 1) * TAM_BLOQUE_ECG;   /* V11.7: lo pedido, no siempre el máximo */
        uint8_t *b = (uint8_t *)malloc(MAX);
        if (!b) {
            Serial.printf("#web /api/ecg SIN MEMORIA para %u B (heap %u, bloque mayor %u)\n", (unsigned)MAX,
                          (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
            r->send(503, "text/plain", "sin memoria");
            return;
        }
        size_t k = 0;
        if (xSemaphoreTake(mutex_dep, pdMS_TO_TICKS(300)) == pdTRUE) {
            k = informe_ecg(&deposito, desde, n, b, MAX);
            xSemaphoreGive(mutex_dep);
        }
        enviar_propio(r, "application/octet-stream", b, k);
    });
    servidor.on("/api/deposito", HTTP_GET, [](AsyncWebServerRequest *r) {
        n_livianos++;
        char j[240];
        snprintf(j, sizeof j, "{\"sd\":%s,\"sesion\":%u,\"guardados\":%u,\"errores\":%u,\"descartes\":%u,\"reaperturas\":%u}",
                 sd_ok ? "true" : "false", (unsigned)deposito.sesion, (unsigned)n_guardados,
                 (unsigned)n_errores_sd, (unsigned)n_descartes_dep, (unsigned)deposito.est.cierres_lru);
        r->send(200, "application/json", j);
    });
    servidor.serveStatic("/", LittleFS, "/").setDefaultFile("index.html")
        .setCacheControl("max-age=600")                         /* V11.6: el navegador no los vuelve a pedir */
        .setFilter([](AsyncWebServerRequest *r) {
            n_cargas++;                                         /* V11.7: cargando la página → pausa */
            Serial.printf("#web %s (heap %u, bloque mayor %u)\n", r->url().c_str(), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
            return true;
        });
    servidor.onNotFound([](AsyncWebServerRequest *r) {
        r->send(404, "text/plain", "No encontrado. ¿Se subió data/ con 'pio run -e cuidador_v7 -t uploadfs'?");
    });
}

static bool red_encendida = false;

/* Punto de acceso + servidor. Se puede llamar de nuevo después de red_apagar(). */
static bool red_encender(void)
{
    mem("antes de WiFi.softAP");
    WiFi.mode(WIFI_AP);                                       /* V11.4: solo punto de acceso */
    if (!WiFi.softAP(SSID, CLAVE)) {
        Serial.println("#red NO se pudo encender el punto de acceso (¿sin memoria?)");
        mem("tras fallar WiFi.softAP");
        WiFi.mode(WIFI_OFF);
        return false;
    }
    mem("tras WiFi.softAP");
    servidor.begin();
    red_encendida = true;
    Serial.printf("#red %s (clave %s), página en http://%s\n", SSID, CLAVE, WiFi.softAPIP().toString().c_str());
    mem("tras servidor.begin");
    return true;
}

/* Cierra los navegadores, el servidor y la radio WiFi (WIFI_OFF hace esp_wifi_stop + esp_wifi_deinit). */
static void red_apagar(void)
{
    mem("antes de apagar el WiFi");
    ws.closeAll();
    servidor.end();
    delay(200);                                              /* que la tarea de red cierre las conexiones */
    ws.cleanupClients(0);
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
    red_encendida = false;
    delay(200);
    mem("con el WiFi apagado");
}

/* ------------------------------------------------------------ V11.7: modos y comandos por serie */

static modo_cuidador_t modo;
static modo_salida_t   modo_out;
static int8_t wifi_forzado = -1;            /* comando w: -1 lo decide el modo, 0 apagado, 1 encendido   */
static int8_t hist_forzado = -1;            /* comando h: -1 lo decide el modo, o un MODO_HIST_* fijo    */

static void pila(const char *tarea)
{
    TaskHandle_t h = xTaskGetHandle(tarea);
    if (h) Serial.printf("#pila %-12s mínimo libre %u B\n", tarea, (unsigned)uxTaskGetStackHighWaterMark(h));
}

static void informe_memoria(void)
{
    mem("ahora");
    /* Lo que le sobró a cada tarea en su peor momento desde que arrancó (en bytes). Sirve para decidir
     * con datos si se puede achicar una pila: async_tcp nace con 16 384 B y t_deposito con 5 120 B. */
    pila("loopTask"); pila("t_deposito"); pila("async_tcp"); pila("nimble_host"); pila("btController");
    pila("wifi"); pila("tiT"); pila("sys_evt");
    Serial.printf("#modo %s | histórico %s%s | WiFi %s%s | equipos en la red %u, navegadores %u | entradas %u, pausas %u\n",
                  modo_nombre(modo_out.modo), modo_hist_nombre(nivel_hist), hist_forzado >= 0 ? " (FORZADO con h)" : "",
                  red_encendida ? "encendido" : "APAGADO", wifi_forzado >= 0 ? " (FORZADO con w)" : "",
                  red_encendida ? (unsigned)WiFi.softAPgetStationNum() : 0u, (unsigned)ws.count(),
                  (unsigned)modo.n_entradas, (unsigned)modo.n_pausas);
    Serial.printf("#sincro pedidos %u, ACK %u, histórico %u bloques + %u marcas, terminados %u, desistidos %u, pausas %u, "
                  "reemplazados %u | microSD: %u archivos a la vez, %u reaperturas | cobertura sin leer la tarjeta: %u veces\n",
                  (unsigned)sincro.est.pedidos, (unsigned)sincro.est.acks, (unsigned)sincro.est.bloques_hist,
                  (unsigned)sincro.est.marcas, (unsigned)sincro.est.terminados, (unsigned)sincro.est.desistidos,
                  (unsigned)sincro.est.pausas, (unsigned)sincro.est.cancelados,
                  (unsigned)(deposito.max_abiertos ? deposito.max_abiertos : (uint8_t)FLUJO_N), (unsigned)deposito.est.cierres_lru,
                  (unsigned)informe_memo_aciertos());
}

static void comando(char c)
{
    switch (c) {
    case 'm': informe_memoria(); break;
    case 'w':                                   /* etapa 0: cuánta RAM devuelve apagar el WiFi */
        wifi_forzado = wifi_forzado < 0 ? 0 : wifi_forzado == 0 ? 1 : -1;
        Serial.printf("#w: WiFi %s\n", wifi_forzado == 0 ? "APAGADO forzado (otra 'w' lo enciende)"
                      : wifi_forzado == 1 ? "ENCENDIDO forzado (otra 'w' vuelve a lo normal)" : "según el modo (normal)");
        break;                                  /* lo aplica paso_modo(), con sus líneas #mem */
    case 'h':                                   /* comparar la carga de la página con y sin pausa */
        hist_forzado = hist_forzado >= MODO_HIST_PAUSADO ? -1 : (int8_t)(hist_forzado + 1);
        Serial.printf("#h: histórico %s\n", hist_forzado < 0 ? "según el modo (normal)"
                      : hist_forzado == MODO_HIST_LIBRE ? "LIBRE forzado (como si nadie mirara)"
                      : hist_forzado == MODO_HIST_FRENADO ? "FRENADO forzado (como V11.6 con la página abierta)"
                      : "EN PAUSA forzado");
        break;
    case 'v':
        modo_pulsar(&modo);
        Serial.println(modo.cfg.politica == MODO_BOTON ? "#v: como apretar el botón" : "#v: sin efecto (modo automático; es para -D MODO_CON_BOTON)");
        break;
    case '?':
        Serial.println("#comandos: m memoria, pilas y modo | w apagar/encender el WiFi (mide la RAM) | "
                       "h histórico normal → libre → frenado → en pausa | v botón de modo | ? ayuda");
        break;
    default: break;
    }
}

static void paso_modo(void)
{
    static uint32_t t_ult = 0, cargas_vistas = 0, livianos_vistos = 0, t_reintento = 0;
    static uint8_t estaciones = 0;
    const uint32_t ahora = millis();
    if (ahora - t_ult < 20) return;
    t_ult = ahora;
    const uint32_t c = n_cargas, l = n_livianos;
    if (c != cargas_vistas) { cargas_vistas = c; modo_carga(&modo, ahora); }
    if (l != livianos_vistos) { livianos_vistos = l; modo_actividad(&modo, ahora); }
    static uint32_t t_est = 0;
    if (ahora - t_est >= 250) { t_est = ahora; estaciones = red_encendida ? WiFi.softAPgetStationNum() : 0; }

    modo_entradas_t e;
#ifdef MODO_CON_BOTON
    e.boton = digitalRead(PIN_BOTON) == LOW;
#else
    e.boton = false;
#endif
    e.estaciones = estaciones;
    e.navegadores = (uint8_t)ws.count();
    modo_paso(&modo, &e, ahora, &modo_out);
#ifdef MODO_CON_BOTON
    digitalWrite(PIN_LED, modo_out.led ? HIGH : LOW);
#endif
    const uint8_t nivel = hist_forzado >= 0 ? (uint8_t)hist_forzado : modo_out.historico;
    if (modo_out.cambio || nivel != nivel_hist)
        Serial.printf("#modo %s: histórico %s, WiFi %s (equipos en la red %u, navegadores %u, heap %u)\n",
                      modo_nombre(modo_out.modo), modo_hist_nombre(nivel), modo_out.wifi ? "encendido" : "apagado",
                      (unsigned)e.estaciones, (unsigned)e.navegadores, (unsigned)ESP.getFreeHeap());
    nivel_hist = nivel;

    const bool quiere = wifi_forzado >= 0 ? wifi_forzado == 1 : modo_out.wifi;
    if (quiere && !red_encendida && (t_reintento == 0 || ahora - t_reintento >= 5000)) { t_reintento = ahora | 1; red_encender(); }
    else if (!quiere && red_encendida) { red_apagar(); t_reintento = 0; }
}

/* ------------------------------------------------------------ setup y loop */

void setup()
{
    Serial.begin(115200);
    delay(200);
    cola_web = xQueueCreate(8, sizeof(msg_web_t));           /* ~4,3 kB (V11.2: era 16) */
    cola_ctrl = xQueueCreate(8, sizeof(ctrl_msg_t));
    cola_reporte = xQueueCreate(4, sizeof(uint32_t));
    mutex_resumen = xSemaphoreCreateMutex();
    resumen_iniciar(&resumen);
    mem("al arrancar");

    /* V11.1: NimBLE PRIMERO. Si se inicia al final y falta RAM, sus mutex quedan sin crear y
     * revienta después con "assert failed: npl_freertos_mutex_pend … (mu->handle)" (16-11-2026). */
    NimBLEDevice::init("Holter-Cuidador");
    NimBLEDevice::setMTU(247);
    NimBLEScan *scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(new EscaneoCb(), false);
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(60);                                     /* deja tiempo de radio al WiFi */
    mem("tras BLE");

    medir_crc32();

    /* V10: microSD */
    spi_sd.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    mem("antes de SD.begin");
    const bool montada = SD.begin(PIN_SD_CS, spi_sd, 10000000, "/sd", SD_MAX_ARCHIVOS);
    mem("tras SD.begin");
    if (montada) {
        const int r = deposito_iniciar(&deposito, RAIZ_SD);
        sd_ok = r == DEP_OK;
        if (SD_MAX_ARCHIVOS - 1 < FLUJO_N) deposito_limitar_abiertos(&deposito, SD_MAX_ARCHIVOS - 1);   /* V11.7 */
        Serial.printf("#sd tarjeta de %u MB: %s (hasta %d archivos abiertos)\n", (unsigned)(SD.cardSize() / (1024 * 1024)),
                      sd_ok ? "depósito listo en " RAIZ_SD : deposito_error_texto(r), SD_MAX_ARCHIVOS);
        uint16_t ses[64];                                     /* V11.8: la lista se corta ANTES de ordenar */
        const int n = sd_ok ? deposito_sesiones(&deposito, ses, 64) : 0;
        if (n) {
            /* V11.8: se abre la última (si la portátil trae otra, el depósito cambia solo) */
            const bool ab = deposito_abrir_sesion(&deposito, ses[n - 1]) == DEP_OK;
            uint32_t m = 0;
            const bool hay = ab && deposito_marca(&deposito, FLUJO_ECG, 0, &m);
            Serial.printf("#sd %d sesiones guardadas (última S%04u%s)\n", n, ses[n - 1],
                          !ab ? ", no se pudo abrir" : hay ? (String(": ECG seguido hasta el seq ") + m).c_str() : "");
        }
    } else {
        Serial.println("#sd sin tarjeta (¿VCC a 5 V, cableado, FAT32?): solo en vivo");
    }
    cola_salida = xQueueCreate(16, sizeof(salida_ble_t));
    mutex_dep = xSemaphoreCreateMutex();
    if (sd_ok) {                                              /* V11.1: solo con microSD, y de 20 (no 40) */
        cola_dep = xQueueCreate(12, sizeof(item_dep_t));      /* ~6,4 kB (V11.2): ~0,2 s de histórico a 60 bloques/s */
        if (!cola_dep || xTaskCreatePinnedToCore(t_deposito, "t_deposito", 5120, NULL, 2, NULL, 1) != pdPASS) {
            sd_ok = false;
            Serial.println("#sd SIN MEMORIA para la cola o la tarea del depósito: solo en vivo");
        }
    }
    mem("tras la cola y la tarea de la microSD");

    if (!LittleFS.begin(false)) Serial.println("#LittleFS vacío: correr 'pio run -e cuidador_v7 -t uploadfs'");
    mem("tras LittleFS");
    registrar_rutas();

    /* V11.7: modos. Automático: WiFi siempre encendido. Con botón: apagado hasta apretarlo. */
#ifdef MODO_CON_BOTON
    pinMode(PIN_BOTON, INPUT_PULLUP);
    pinMode(PIN_LED, OUTPUT);
    const modo_config_t cfg = modo_config_defecto(MODO_BOTON);
#else
    const modo_config_t cfg = modo_config_defecto(MODO_AUTO);
#endif
    modo_iniciar(&modo, &cfg, millis());
    modo_entradas_t e0;
    memset(&e0, 0, sizeof e0);
    modo_paso(&modo, &e0, millis(), &modo_out);
    nivel_hist = modo_out.historico;
    if (modo_out.wifi) red_encender();
    else Serial.println("#red WiFi APAGADO (modo con botón): apretar BOOT, o 'v' por serie, para ver la página");

    Serial.printf("#cuidador " VERSION " listo (%s), heap libre %u (mín %u), bloque mayor %u. '?' = comandos\n",
                  cfg.politica == MODO_BOTON ? "modo con botón" : "modo automático",
                  ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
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

    while (Serial.available()) comando((char)Serial.read());  /* V11.7 */
    paso_modo();

    while (xQueueReceive(cola_web, &m, 0) == pdTRUE)
        if (ws.count()) ws.binaryAll(m.datos, m.largo);

    ctrl_msg_t c;
    while (xQueueReceive(cola_ctrl, &c, 0) == pdTRUE) escribir_ctrl(&c);
    salida_ble_t sb;                                         /* V10: pedidos y ACK del histórico */
    while (cola_salida && xQueueReceive(cola_salida, &sb, 0) == pdTRUE) { if (sb.es_ack) escribir_ack(&sb.a); else escribir_ctrl(&sb.c); }

    uint32_t cliente_rep;
    while (xQueueReceive(cola_reporte, &cliente_rep, 0) == pdTRUE) enviar_reporte(cliente_rep);

    /* Hora del navegador a la portátil cada hora (al conectarse ya se envía en conectar()) */
    static uint32_t t_hora = 0;
    if (conectado && hay_hora && (t_hora == 0 || millis() - t_hora >= 3600000UL)) {
        t_hora = millis();
        ctrl_msg_t h;
        memset(&h, 0, sizeof(h));
        h.op = OP_SET_HORA;
        h.t_ms = hora_actual();
        escribir_ctrl(&h);
    }
    if (!conectado) t_hora = 0;                              /* al reconectar se envía de nuevo */

    /* V12 (ALM-3): pérdida prolongada de comunicación. La portátil trabaja desconectada a propósito,
     * así que solo se informa (la página decide cuándo es "prolongada"); se cuenta desde la última
     * vez que estuvo conectada, o desde el arranque del cuidador si nunca se conectó. */
    static uint32_t t_ult_ble = 0;
    static bool visto_ble = false;
    if (conectado) { t_ult_ble = millis(); visto_ble = true; }

    if (millis() - t_ult >= 1000) {
        t_ult = millis();
        uint32_t by = n_bytes;
        float kbps = (by - bytes_ant) / 1024.0f;
        bytes_ant = by;
        const uint8_t nivel = nivel_hist;
        char j[448];
        snprintf(j, sizeof j, "{\"tipo\":\"enlace\",\"ble\":%s,\"bloques\":%u,\"perdidos\":%u,\"crc\":%u,\"kBps\":%.2f,"
                 "\"sd\":%s,\"guardados\":%u,\"errores_sd\":%u,\"hora\":%s,\"hist\":%u,\"pidiendo\":%s,\"freno\":%s,"
                 "\"pausa\":%s,\"modo\":%u,\"restante\":%lu,\"heap\":%u,\"sin_ble_s\":%lu,\"visto\":%s}",
                 conectado ? "true" : "false", (unsigned)n_bloques, (unsigned)n_perdidos, (unsigned)n_crc, kbps,
                 sd_ok ? "true" : "false", (unsigned)n_guardados, (unsigned)(n_errores_sd + n_descartes_dep),
                 hay_hora ? "true" : "false", (unsigned)n_hist, pidiendo ? "true" : "false",
                 nivel == MODO_HIST_FRENADO ? "true" : "false", nivel == MODO_HIST_PAUSADO ? "true" : "false",
                 (unsigned)modo_out.modo,
                 (unsigned long)(modo.cfg.politica == MODO_BOTON && modo_out.restante_ms != MODO_SIN_LIMITE ? modo_out.restante_ms / 1000 : 0),
                 (unsigned)ESP.getFreeHeap(), (unsigned long)(conectado ? 0 : (millis() - t_ult_ble) / 1000),
                 visto_ble ? "true" : "false");
        ws.cleanupClients();
        if (ws.count()) ws.textAll(j);
        Serial.printf("ble %s | bloques %u, perdidos %u, crc malos %u, %.2f kB/s | navegadores %u | descartes web %u"
                      " | sd %s: guardados %u, errores %u, descartes %u | hora %s | histórico %s (%s), %u recibidos"
                      " | %s | heap %u (mín %u, bloque %u)\n",
                      conectado ? "conectado" : "buscando", (unsigned)n_bloques, (unsigned)n_perdidos,
                      (unsigned)n_crc, kbps, (unsigned)ws.count(), (unsigned)n_descartes_web,
                      sd_ok ? "ok" : "no", (unsigned)n_guardados, (unsigned)n_errores_sd, (unsigned)n_descartes_dep,
                      hay_hora ? "del navegador" : "sin hora (abrir la página)",
                      pidiendo ? "PIDIENDO" : nivel == MODO_HIST_PAUSADO ? "EN PAUSA" : "al día", modo_hist_nombre(nivel),
                      (unsigned)n_hist, modo_nombre(modo_out.modo),
                      ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
    }
    delay(5);
}
