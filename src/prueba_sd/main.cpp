/* src/prueba_sd/main.cpp — Banco de prueba de la microSD: cableado, latencia e integridad.
 *
 *   pio run -e prueba_sd -t upload && pio device monitor -e prueba_sd
 *
 * Usa el mismo módulo que el firmware (lib/almacen) y escribe en /sd/BANCO/, sin tocar las
 * sesiones reales (/sd/Snnnn). Pasos:
 *   1. Montaje: tipo y tamaño de la tarjeta, tiempo de montaje.
 *   2. Ráfaga: ~1 h de registro (3700 bloques ECG + 3700 DETECTOR + un EVENTOS cada 300 s) lo
 *      más rápido posible, midiendo cada escritura. Cruza el cambio de archivo de la hora.
 *   3. Ritmo real: 120 s a un ECG + un DETECTOR por segundo, como en operación (la tarjeta se
 *      comporta distinto con pausas: ahí aparecen sus tareas internas).
 *   4. Recuperación y lectura: cierra, vuelve a abrir la misma sesión (debe continuar con el
 *      salto), relee cada bloque y lo compara con lo escrito.
 *   5. Resumen: peor latencia contra lo que cubre el pool de bloques.
 * Las latencias se separan en escrituras normales (copian al buffer o vacían 4 KB) y
 * escrituras que incluyeron f_sync (cada 10 ECG o tras un EVENTOS).
 *
 * Opciones (platformio.ini, build_flags): -D BANCO_FRECUENCIA_HZ=20000000 prueba otro reloj SPI. */
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include "config_portatil.h"
#include "almacen.h"

#ifndef BANCO_FRECUENCIA_HZ
#define BANCO_FRECUENCIA_HZ SD_FRECUENCIA_HZ
#endif
#define BANCO_RAIZ          "/sd/BANCO"
#define SEG_RAFAGA          3700
#define SEG_RITMO_REAL      120
#define EVT_CADA            300

static almacen_t A;                    /* ~10 KB: estático, no en el stack de loop */

/* ------------------------------------------------------------ bloques de prueba */

static bloque_t B;

static const bloque_t *ecg(uint32_t seq, uint16_t ses)
{
    bloque_iniciar(&B, FLUJO_ECG, ECG_FS_HZ, seq, 1000ull * seq, 2, FE_INYECTOR, ses);
    for (int i = 0; i < ECG_MUESTRAS_POR_BLOQUE; i++) bloque_agregar_i16(&B, (int16_t)(seq * 7 + i));
    bloque_cerrar(&B);
    return &B;
}

static const bloque_t *det(uint32_t seq, uint16_t ses)
{
    bloque_iniciar(&B, FLUJO_DETECTOR, ECG_FS_HZ, seq, 1000ull * seq, sizeof(det_item_t), FE_INYECTOR, ses);
    det_item_t d;
    memset(&d, 0, sizeof d);
    d.resumen.tipo = DET_RESUMEN;
    d.resumen.fc_x10 = (uint16_t)(600 + seq % 300);
    bloque_agregar_det(&B, &d);
    for (uint32_t k = 0; k < seq % 3; k++) {
        memset(&d, 0, sizeof d);
        d.candidato.tipo = DET_CANDIDATO;
        d.candidato.decision = 6;
        d.candidato.pos = (int16_t)(80 * k);
        bloque_agregar_det(&B, &d);
    }
    bloque_cerrar(&B);
    return &B;
}

static const bloque_t *evt(uint32_t seq, uint16_t ses)
{
    bloque_iniciar(&B, FLUJO_EVENTOS, 0, seq, 0, sizeof(evento_t), FE_NINGUNO, ses);
    evento_t e;
    memset(&e, 0, sizeof e);
    e.id = seq + 1;
    e.tipo = EV_ALARMA;
    bloque_agregar_evento(&B, &e);
    bloque_cerrar(&B);
    return &B;
}

/* ------------------------------------------------------------ histogramas */

static const uint32_t LIMITES_US[] = {100, 1000, 5000, 10000, 25000, 50000, 100000, 250000, 500000};
#define N_LIM (sizeof(LIMITES_US) / sizeof(LIMITES_US[0]))

typedef struct {
    const char *nombre;
    uint32_t n, max_us;
    uint64_t suma_us;
    uint32_t cubeta[N_LIM + 1];
} hist_t;

static void hist_agregar(hist_t *h, uint32_t us)
{
    h->n++;
    h->suma_us += us;
    if (us > h->max_us) h->max_us = us;
    size_t i = 0;
    while (i < N_LIM && us >= LIMITES_US[i]) i++;
    h->cubeta[i]++;
}

static void hist_imprimir(const hist_t *h)
{
    if (h->n == 0) { Serial.printf("  %s: sin datos\n", h->nombre); return; }
    Serial.printf("  %s: %u llamadas, media %.2f ms, máx %.1f ms\n", h->nombre, (unsigned)h->n,
                  h->suma_us / 1000.0 / h->n, h->max_us / 1000.0);
    for (size_t i = 0; i <= N_LIM; i++) {
        if (h->cubeta[i] == 0) continue;
        if (i < N_LIM) Serial.printf("      < %6.1f ms : %u\n", LIMITES_US[i] / 1000.0, (unsigned)h->cubeta[i]);
        else           Serial.printf("      ≥ %6.1f ms : %u\n", LIMITES_US[N_LIM - 1] / 1000.0, (unsigned)h->cubeta[i]);
    }
}

static hist_t h_esc[2] = {{"ráfaga, sin f_sync", 0, 0, 0, {0}}, {"ráfaga, con f_sync", 0, 0, 0, {0}}};
static hist_t h_real[2] = {{"ritmo real, sin f_sync", 0, 0, 0, {0}}, {"ritmo real, con f_sync", 0, 0, 0, {0}}};
static uint32_t errores = 0;

/* Escribe un bloque y anota su duración en h[0] o h[1] según si hubo f_sync */
static void escribir(const bloque_t *b, hist_t *h)
{
    const uint32_t s0 = almacen_estadisticas(&A)->sincronizaciones;
    const uint32_t t0 = micros();
    const int r = almacen_escribir(&A, b);
    const uint32_t dt = micros() - t0;
    if (r != ALM_OK) {
        if (errores++ < 5) Serial.printf("  ERROR al escribir seq %u: %s\n", (unsigned)bloque_cabecera_c(b)->seq,
                                         almacen_error_texto(r));
        return;
    }
    hist_agregar(&h[almacen_estadisticas(&A)->sincronizaciones != s0 ? 1 : 0], dt);
}

/* ------------------------------------------------------------ pasos */

static bool montar(void)
{
    Serial.printf("\n1. Montaje (CS %d, SCK %d, MISO %d, MOSI %d, %.1f MHz)\n", PIN_SD_CS, PIN_SD_SCK,
                  PIN_SD_MISO, PIN_SD_MOSI, BANCO_FRECUENCIA_HZ / 1e6);
    SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
    const uint32_t t0 = millis();
    if (!SD.begin(PIN_SD_CS, SPI, BANCO_FRECUENCIA_HZ, SD_PUNTO_MONTAJE, SD_MAX_ARCHIVOS, false)) {
        Serial.printf("  NO MONTA (%u ms). Revisar: alimentación a 3,3 V, MISO/MOSI cruzados, CS en GPIO%d,\n"
                      "  tarjeta insertada y formateada en FAT32 (exFAT, típico de tarjetas de 64 GB o más,\n"
                      "  no es compatible).\n", (unsigned)(millis() - t0), PIN_SD_CS);
        return false;
    }
    Serial.printf("  montada en %u ms · tipo %s · %llu MB · usado %llu MB de %llu MB\n", (unsigned)(millis() - t0),
                  SD.cardType() == CARD_SDHC ? "SDHC/SDXC" : SD.cardType() == CARD_SD ? "SDSC" : "otro",
                  SD.cardSize() >> 20, SD.usedBytes() >> 20, SD.totalBytes() >> 20);
    if (!SD.exists("/BANCO")) SD.mkdir("/BANCO");
    return true;
}

static uint16_t abrir_nueva(void)
{
    const almacen_config_t c = almacen_config_defecto(BANCO_RAIZ);
    const int r = almacen_abrir(&A, &c, ALMACEN_SESION_NUEVA);
    if (r != ALM_OK) { Serial.printf("  no se pudo crear la sesión: %s\n", almacen_error_texto(r)); return 0; }
    return almacen_sesion(&A);
}

static uint32_t rafaga(uint16_t ses)
{
    Serial.printf("\n2. Ráfaga: %u s de registro sin pausas (sesión %s/S%04u)\n", SEG_RAFAGA, BANCO_RAIZ, ses);
    uint32_t seq_evt = 0;
    const uint32_t t0 = millis();
    for (uint32_t s = 0; s < SEG_RAFAGA; s++) {
        if (s % EVT_CADA == EVT_CADA - 1) escribir(evt(seq_evt++, ses), h_esc);
        escribir(ecg(s, ses), h_esc);
        escribir(det(s, ses), h_esc);
        if (s % 500 == 499) Serial.printf("  … %u s\n", (unsigned)(s + 1));
    }
    almacen_sincronizar(&A);
    const uint32_t ms = millis() - t0;
    const double kb = SEG_RAFAGA * (TAM_BLOQUE_ECG + TAM_BLOQUE_DET) / 1024.0;
    Serial.printf("  %.0f kB en %.1f s = %.1f kB/s (el registro necesita ~0,66 kB/s)\n", kb, ms / 1000.0, kb / (ms / 1000.0));
    hist_imprimir(&h_esc[0]);
    hist_imprimir(&h_esc[1]);
    return seq_evt;
}

static uint32_t ritmo_real(uint16_t ses, uint32_t seq_evt)
{
    Serial.printf("\n3. Ritmo real: %u s, un ECG y un DETECTOR por segundo\n", SEG_RITMO_REAL);
    TickType_t t = xTaskGetTickCount();
    for (uint32_t k = 0; k < SEG_RITMO_REAL; k++) {
        const uint32_t s = SEG_RAFAGA + k;
        if (k % 30 == 29) escribir(evt(seq_evt++, ses), h_real);
        escribir(ecg(s, ses), h_real);
        escribir(det(s, ses), h_real);
        if (k % 20 == 19) Serial.printf("  … %u s (máx hasta ahora: %.1f ms sin f_sync, %.1f ms con f_sync)\n",
                                        (unsigned)(k + 1), h_real[0].max_us / 1000.0, h_real[1].max_us / 1000.0);
        vTaskDelayUntil(&t, pdMS_TO_TICKS(1000));
    }
    hist_imprimir(&h_real[0]);
    hist_imprimir(&h_real[1]);
    return seq_evt;
}

static void verificar(uint16_t ses, uint32_t n_evt)
{
    const uint32_t ultimo = SEG_RAFAGA + SEG_RITMO_REAL - 1;
    Serial.printf("\n4. Recuperación y lectura\n");
    almacen_cerrar(&A);
    const almacen_config_t c = almacen_config_defecto(BANCO_RAIZ);
    int r = almacen_abrir(&A, &c, ses);
    const uint32_t esperado = ultimo + 1 + ALMACEN_SALTO_REINICIO;
    Serial.printf("  reabierta S%04u: %s · continúa en seq %u (esperado %u) · id de evento > %u\n", ses,
                  almacen_error_texto(r), (unsigned)almacen_seq_siguiente(&A, FLUJO_ECG), (unsigned)esperado,
                  (unsigned)almacen_id_evento_base(&A));
    if (almacen_seq_siguiente(&A, FLUJO_ECG) != esperado) errores++;

    uint32_t ok = 0, mal = 0;
    static bloque_t leido;
    const uint32_t t0 = millis();
    for (uint32_t s = 0; s <= ultimo; s++) {
        for (int k = 0; k < 2; k++) {
            const uint8_t f = k == 0 ? FLUJO_ECG : FLUJO_DETECTOR;
            const bloque_t *esp = k == 0 ? ecg(s, ses) : det(s, ses);
            if (almacen_leer(&A, f, s, &leido) == ALM_OK && memcmp(leido.datos, esp->datos, bloque_largo(esp)) == 0) ok++;
            else if (mal++ < 5) Serial.printf("  DISTINTO: flujo %u seq %u\n", f, (unsigned)s);
        }
    }
    const uint32_t ms = millis() - t0;
    for (uint32_t s = 0; s < n_evt; s++) {
        const bloque_t *esp = evt(s, ses);
        if (almacen_leer(&A, FLUJO_EVENTOS, s, &leido) == ALM_OK && memcmp(leido.datos, esp->datos, bloque_largo(esp)) == 0) ok++;
        else mal++;
    }
    Serial.printf("  %u bloques iguales, %u distintos o ilegibles · lectura %.0f bloques/s\n", (unsigned)ok, (unsigned)mal,
                  2.0 * (ultimo + 1) / (ms / 1000.0));
    errores += mal;
    almacen_cerrar(&A);
}

static void resumen(void)
{
    const uint32_t peor = max(max(h_esc[0].max_us, h_esc[1].max_us), max(h_real[0].max_us, h_real[1].max_us));
    Serial.printf("\n5. Resumen\n");
    Serial.printf("  Peor escritura medida: %.1f ms. El pool de %d bloques cubre %d s con 2 bloques/s,\n",
                  peor / 1000.0, 16, 8);
    Serial.printf("  es decir %.0f veces la peor espera de la tarjeta.\n", peor ? 8e6 / peor : 0.0);
    Serial.printf("  %s\n", errores == 0 ? "RESULTADO: OK" : "RESULTADO: CON ERRORES (ver arriba)");
    Serial.printf("  (Las sesiones de prueba quedan en %s; se pueden borrar desde el PC.)\n", BANCO_RAIZ);
}

void setup()
{
    Serial.begin(115200);
    delay(1500);
    Serial.printf("\n=== Banco de prueba de la microSD (lib/almacen) ===\n");
    if (!montar()) return;
    const uint16_t ses = abrir_nueva();
    if (ses == 0) return;
    uint32_t n_evt = rafaga(ses);
    n_evt = ritmo_real(ses, n_evt);
    verificar(ses, n_evt);
    resumen();
    SD.end();
}

void loop() { vTaskDelay(pdMS_TO_TICKS(1000)); }
