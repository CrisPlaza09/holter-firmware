/* src/ble_rx/main.cpp — Prueba de throughput BLE: RECEPTOR (va en el nodo cuidador).
 *
 * Central NimBLE: busca el servicio Holter, se conecta pidiendo MTU 247, un
 * intervalo de conexión corto (7,5–15 ms) y extensión de largo de datos, se
 * suscribe a DATOS, reensambla los fragmentos y verifica cada bloque con
 * bloque_verificar() (magic, tamaños y CRC). Si se pierde la conexión, vuelve a buscar.
 *
 * Por serie (115200), una línea por segundo (la lee tools/medir.py):
 *   T,s,bloques_ok,crc_mal,perdidos,kB_s,rssi,mtu,intervalo_ms,fragmentos
 *   perdidos = saltos en seq (bloques que nunca llegaron completos)
 *   kB_s     = bytes de bloques VERIFICADOS por segundo (lo útil)
 *
 * Con -D CON_WIFI levanta además el punto de acceso "Holter-Cuidador", para medir
 * la coexistencia BLE + WiFi en la misma radio (conectar un celular a la red).
 *
 *   pio run -e ble_rx -t upload
 *   python tools/medir.py --puerto COM5 --baudios 115200 --carpeta mediciones/ble_1m --segundos 60 */
#include <Arduino.h>
#include <NimBLEDevice.h>
#ifdef CON_WIFI
#include <WiFi.h>
#endif
#include "contratos.h"
#include "bloques.h"
#include "fragmentos.h"

static const NimBLEUUID SERVICIO(UUID_SERVICIO_HOLTER);
static NimBLEAddress    objetivo;
static volatile bool    hay_objetivo = false, conectado = false;
static NimBLEClient    *cliente = nullptr;

/* Reensamblado (lib/fragmentos, probado en el PC): lo usa el callback, que corre en la
 * tarea de la pila BLE; loop() solo lee los contadores (lecturas de 32 bits, atómicas). */
static reensamblador_t   reens;
static uint32_t          seq_esperado = 0;
static bool              primer_bloque = true;
static volatile uint32_t c_ok = 0, c_mal = 0, c_perdidos = 0, c_bytes = 0, c_frag = 0;

class EscaneoCb : public NimBLEScanCallbacks {
    void onResult(const NimBLEAdvertisedDevice *d) override {
        if (!hay_objetivo && d->isAdvertisingService(SERVICIO)) {
            objetivo = d->getAddress();
            hay_objetivo = true;
            NimBLEDevice::getScan()->stop();
            Serial.printf("#encontrado %s rssi=%d\n", objetivo.toString().c_str(), d->getRSSI());
        }
    }
};

class ClienteCb : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient *c, int razon) override {
        conectado = false;
        hay_objetivo = false;
        Serial.printf("#desconectado razon=%d\n", razon);
    }
};

static void al_notificar(NimBLERemoteCharacteristic *car, uint8_t *datos, size_t largo, bool es_notif)
{
    c_frag++;
    if (reens_agregar(&reens, datos, largo) != REENS_COMPLETO) return;
    if (bloque_verificar(reens.buf, reens.largo)) {
        cabecera_bloque_t cab;
        memcpy(&cab, reens.buf, sizeof(cab));
        if (!primer_bloque && cab.seq > seq_esperado) c_perdidos += cab.seq - seq_esperado;
        primer_bloque = false;
        seq_esperado = cab.seq + 1;
        c_ok++;
        c_bytes += reens.largo;
    } else {
        c_mal++;
    }
}

static bool conectar(void)
{
    if (!cliente) {
        cliente = NimBLEDevice::createClient();
        cliente->setClientCallbacks(new ClienteCb(), true);
        cliente->setConnectionParams(6, 12, 0, 400);      /* 7,5–15 ms, sin latencia, 4 s de timeout */
        cliente->setConnectTimeout(5000);
    }
    if (!cliente->connect(objetivo)) { Serial.println("#no se pudo conectar"); return false; }
    cliente->setDataLen(251);
    NimBLERemoteService *svc = cliente->getService(SERVICIO);
    NimBLERemoteCharacteristic *car = svc ? svc->getCharacteristic(UUID_CAR_DATOS) : nullptr;
    if (!car || !car->canNotify() || !car->subscribe(true, al_notificar)) {
        Serial.println("#servicio o característica no encontrados");
        cliente->disconnect();
        return false;
    }
    reens_iniciar(&reens);
    primer_bloque = true;
    conectado = true;
    Serial.printf("#conectado mtu=%u\n", cliente->getMTU());
    return true;
}

void setup()
{
    Serial.begin(115200);
    delay(200);
#ifdef CON_WIFI
    WiFi.softAP("Holter-Cuidador", "holter1234");
    Serial.printf("#wifi AP Holter-Cuidador en %s\n", WiFi.softAPIP().toString().c_str());
#endif
    NimBLEDevice::init("Holter-RX");
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setPower(9);
    NimBLEScan *scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(new EscaneoCb(), false);
    scan->setActiveScan(true);
    scan->setInterval(100);
    scan->setWindow(100);
    Serial.println("#cols T,s,bloques_ok,crc_mal,perdidos,kB_s,rssi,mtu,intervalo_ms,fragmentos");
}

void loop()
{
    static uint32_t t_ult = 0, s = 0;
    NimBLEScan *scan = NimBLEDevice::getScan();
    if (!conectado) {
        if (hay_objetivo) {
            if (!conectar()) { hay_objetivo = false; delay(500); }
        } else if (!scan->isScanning()) {
            scan->start(0, false, true);                  /* 0 = sin límite de tiempo */
        }
    }
    if (millis() - t_ult >= 1000) {
        t_ult = millis();
        uint32_t ok = c_ok, mal = c_mal, per = c_perdidos, by = c_bytes, fr = c_frag;
        c_ok = c_mal = c_perdidos = c_bytes = c_frag = 0;
        int rssi = conectado ? cliente->getRssi() : 0;
        float itv = conectado ? cliente->getConnInfo().getConnInterval() * 1.25f : 0.0f;
        Serial.printf("T,%u,%u,%u,%u,%.2f,%d,%u,%.2f,%u\n", ++s, ok, mal, per, by / 1024.0f, rssi,
                      conectado ? cliente->getMTU() : 0, itv, fr);
    }
    delay(5);
}
