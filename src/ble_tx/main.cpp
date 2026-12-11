/* src/ble_tx/main.cpp — Prueba de throughput BLE: EMISOR (va en la portátil).
 *
 * Periférico NimBLE con el servicio y la característica DATOS de contratos.h.
 * Cuando el receptor se suscribe, envía bloques ECG reales (bloques.h, con CRC)
 * a la máxima velocidad posible, fragmentados como en el diseño:
 * frag_hdr_t (4 B) + hasta 240 B por notificación → 3 notificaciones por bloque.
 * Si la pila BLE no tiene buffers libres, notify() devuelve false y se reintenta.
 *
 * Por serie (115200), una línea por segundo:
 *   #tx s=.. bloques=.. kB_s=.. reintentos=.. mtu=..
 * El número que importa lo mide el RECEPTOR (src/ble_rx): lo que llega y verifica.
 *
 *   pio run -e ble_tx -t upload */
#include <Arduino.h>
#include <NimBLEDevice.h>
#include "contratos.h"
#include "bloques.h"
#include "fragmentos.h"

static NimBLECharacteristic *car_datos = nullptr;
static volatile bool     suscrito = false;
static volatile uint16_t conexion = BLE_HS_CONN_HANDLE_NONE;
static volatile uint16_t mtu = 23;

class ServidorCb : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer *srv, NimBLEConnInfo &info) override {
        conexion = info.getConnHandle();
        mtu = info.getMTU();
        srv->setDataLen(conexion, 251);                   /* extensión de largo de datos (BLE 4.2) */
        Serial.printf("#conectado intervalo=%.2f ms\n", info.getConnInterval() * 1.25f);
    }
    void onDisconnect(NimBLEServer *srv, NimBLEConnInfo &info, int razon) override {
        suscrito = false;
        conexion = BLE_HS_CONN_HANDLE_NONE;
        Serial.printf("#desconectado razon=%d\n", razon);
        NimBLEDevice::startAdvertising();
    }
    void onMTUChange(uint16_t m, NimBLEConnInfo &info) override {
        mtu = m;
        Serial.printf("#mtu %u\n", m);
    }
};

class DatosCb : public NimBLECharacteristicCallbacks {
    void onSubscribe(NimBLECharacteristic *c, NimBLEConnInfo &info, uint16_t valor) override {
        suscrito = (valor & 0x0001) != 0;                 /* bit 0 = notificaciones */
        Serial.printf("#suscrito=%d\n", (int)suscrito);
    }
};

void setup()
{
    Serial.begin(115200);
    delay(200);
    NimBLEDevice::init("Holter-TX");
    NimBLEDevice::setMTU(247);
    NimBLEDevice::setPower(9);                            /* dBm, el máximo del ESP32 */
    NimBLEServer *srv = NimBLEDevice::createServer();
    srv->setCallbacks(new ServidorCb());
    NimBLEService *svc = srv->createService(UUID_SERVICIO_HOLTER);
    car_datos = svc->createCharacteristic(UUID_CAR_DATOS, NIMBLE_PROPERTY::NOTIFY);
    car_datos->setCallbacks(new DatosCb());
    srv->start();                                         /* NimBLE 2.x: los servicios parten con el servidor */
    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(UUID_SERVICIO_HOLTER);
    adv->setName("Holter-TX");
    adv->start();
    Serial.println("#anunciando servicio Holter");
}

void loop()
{
    static bloque_t b;
    static uint32_t seq = 0, t_ult = 0, enviados = 0, bytes = 0, reintentos = 0, s = 0;
    static uint8_t frag[4 + BLE_FRAG_DATOS_MAX];

    if (suscrito && conexion != BLE_HS_CONN_HANDLE_NONE) {
        /* Un bloque ECG real: 250 muestras (una rampa), cabecera y CRC */
        bloque_iniciar(&b, FLUJO_ECG, ECG_FS_HZ, seq, 1758300000000ull + seq * 1000ull, 2,
                       FE_ECG_ADC_INTERNO, 1);
        for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(&b, (int16_t)(1650 + (int)((seq + i) % 500)));
        bloque_cerrar(&b);
        const size_t largo = bloque_largo(&b);
        const size_t util = frag_util(mtu);                     /* 247 → 240 B */
        const uint16_t k = frag_cantidad(largo, util);
        for (uint16_t i = 0; i < k; i++) {
            size_t n = frag_armar(b.datos, largo, util, i, frag);
            while (!car_datos->notify(frag, n, conexion)) {
                if (!suscrito) return;
                reintentos++;
                delay(1);                                 /* sin buffers: dejar trabajar a la pila */
            }
            bytes += n;
        }
        seq++;
        enviados++;
    } else {
        delay(10);
    }

    if (millis() - t_ult >= 1000) {
        t_ult = millis();
        Serial.printf("#tx s=%u bloques=%u kB_s=%.2f reintentos=%u mtu=%u\n",
                      ++s, enviados, bytes / 1024.0f, reintentos, (unsigned)mtu);
        enviados = bytes = reintentos = 0;
    }
}
