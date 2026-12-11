/* src/medicion/main.cpp — Instrumentación para las mediciones del informe (TRASPASO_3 §5).
 *
 * Corre la cadena completa del 25 % sobre el AD8232, a 250 Hz y con el mismo lazo
 * del banco de prueba: adquisición → qrs → fc → calidad → alarmas → bloque ECG
 * (con CRC). No manda la señal por serie, solo estadísticas, para no perturbar
 * lo que se mide. Una línea por segundo:
 *
 *   S,s,n,cpu_mhz,dt_min_us,dt_max_us,dt_desv_us,atrasos,adc_us,adc_max_us,
 *     qrs_us,qrs_max_us,fc_us,cal_alm_us,bloque_us,carga_pct,fc_lpm,clase,alarmas
 *
 *   dt_*       intervalo real entre muestras (micros) → jitter del muestreo
 *   atrasos    veces que el lazo llegó tarde más de un período (muestra perdida)
 *   adc_us     costo de leer el AD8232 (analogReadMilliVolts + 2 digitalRead)
 *   qrs_us     qrs_step() por muestra: promedio y máximo del segundo
 *   fc_us, cal_alm_us, bloque_us   una vez por segundo (bloque = agregar×250 + cerrar con CRC)
 *   carga_pct  tiempo de cómputo del segundo / 1 s (sin contar la escritura por serie)
 *
 * Además imprime, con '#' al inicio: tamaños y memoria al arrancar, memoria cada
 * 10 s, y el costo de cebar() cada vez que se reinicia el detector.
 *
 * Comandos por el monitor serie (una letra):
 *   r  reiniciar el QRS (mide cebar)   p  percentiles de qrs_step()   z  borrar el histograma
 *
 * Frecuencia de CPU: se fija al compilar (entornos medicion = 240 MHz y medicion_80),
 * no en marcha. En el emulador QEMU, setCpuFrequencyMhz() con el programa corriendo
 * provocó un reinicio por watchdog; fijarla al arrancar (board_build.f_cpu, que el
 * core aplica en initArduino) funcionó sin problemas.
 *
 * Con -D PRUEBA_SINTETICA usa ECG sintético (sin electrodos).
 * Captura: python tools/medir.py --puerto COM4 --carpeta mediciones/cpu_240 --segundos 120 */
#include <Arduino.h>
#include "qrs.h"
#include "fc.h"
#include "calidad.h"
#include "alarmas.h"
#include "bloques.h"
#include "ecg_sintetico.h"

#define FS_HZ         250
#define PERIODO_US    (1000000UL / FS_HZ)
#define PIN_ECG       34
#define PIN_LO_P      4
#define PIN_LO_N      16
#define X_SAT_MIN_MV  200.0f
#define X_SAT_MAX_MV  3050.0f
#define HIST_US       200            /* histograma de qrs_step: 0..199 µs + desborde */

/* ------------------------------------------------------------ estadística */

typedef struct { uint32_t n, min, max; uint64_t suma; } est_t;

static void est_borrar(est_t *e) { e->n = 0; e->min = UINT32_MAX; e->max = 0; e->suma = 0; }
static void est_sumar(est_t *e, uint32_t v)
{
    e->n++; e->suma += v;
    if (v < e->min) e->min = v;
    if (v > e->max) e->max = v;
}
static float ciclos_a_us(uint64_t c) { return (float)c / (float)getCpuFrequencyMhz(); }
static float prom_us(const est_t *e) { return e->n ? ciclos_a_us(e->suma) / e->n : 0.0f; }

/* ------------------------------------------------------------ estado */

static qrs_estado_t     qrs;
static fc_estado_t      fcs;
static calidad_estado_t cal;
static alarmas_t        alm;
static bloque_t         blq;
#ifdef PRUEBA_SINTETICA
static ecg_sint_t       sint;
#endif

static uint32_t n = 0, seq_ecg = 0, n_ultimo_r = 0;
static bool     hay_r = false, estaba_fuera = false, medir_cebado = true;
static uint32_t proximo_us, t_prev_us = 0, atrasos = 0;
static uint32_t hist[HIST_US + 1];

/* del segundo en curso */
static est_t    e_dt, e_adc, e_qrs;
static int64_t  dt_suma_desv2 = 0;          /* Σ (dt − 4000)² para la desviación */
static uint64_t ciclos_bloque = 0, ciclos_seg = 0;
static uint16_t s_fuera = 0, s_sat = 0, s_art_forma = 0;

static void iniciar_bloque(void)
{
    bloque_iniciar(&blq, FLUJO_ECG, FS_HZ, seq_ecg++, 0, 2, FE_ECG_ADC_INTERNO, 1);
}

static void memoria(const char *cuando)
{
    Serial.printf("#mem %s heap_libre=%u heap_min=%u bloque_max=%u stack_loop_libre=%u\n", cuando,
                  ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap(),
                  (unsigned)uxTaskGetStackHighWaterMark(NULL));   /* ESP-IDF: en bytes */
}

static void percentiles(void)
{
    uint32_t total = 0;
    for (int i = 0; i <= HIST_US; i++) total += hist[i];
    if (!total) return;
    const float ps[] = {0.50f, 0.90f, 0.99f, 0.999f, 1.0f};
    Serial.printf("#qrs_percentiles n=%u", total);
    for (float p : ps) {
        uint32_t objetivo = (uint32_t)(p * total), acum = 0; int i = 0;
        for (; i <= HIST_US; i++) { acum += hist[i]; if (acum >= objetivo) break; }
        Serial.printf(" p%g=%s%d", p * 100, i >= HIST_US ? ">=" : "", i);
    }
    Serial.println(" (us, a la frecuencia de CPU vigente al medir)");
}

static void borrar_segundo(void)
{
    est_borrar(&e_dt); est_borrar(&e_adc); est_borrar(&e_qrs);
    dt_suma_desv2 = 0; ciclos_bloque = 0; ciclos_seg = 0;
    s_fuera = s_sat = s_art_forma = 0; atrasos = 0;
}

/* ------------------------------------------------------------ setup */

void setup()
{
    Serial.setTxBufferSize(1024);          /* printf no bloquea el lazo de 4 ms */
    Serial.begin(921600);
    delay(200);
#ifdef PRUEBA_SINTETICA
    ecg_sint_config_t c = ecg_sint_config_defecto();
    ecg_sint_iniciar(&sint, &c);
#else
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_ECG, ADC_11db);
    pinMode(PIN_LO_P, INPUT);
    pinMode(PIN_LO_N, INPUT);
#endif
    qrs_iniciar(&qrs);
#ifndef PRUEBA_SINTETICA
    qrs_configurar_saturacion(&qrs, X_SAT_MIN_MV, X_SAT_MAX_MV);
#endif
    fc_iniciar(&fcs);
    calidad_iniciar(&cal);
    alarmas_config_t ac = alarmas_config_defecto();
    alarmas_iniciar(&alm, &ac);
    iniciar_bloque();
    borrar_segundo();

    Serial.printf("#inicio chip=%s rev=%d cpu_mhz=%u sdk=%s sketch=%u libre_flash=%u\n",
                  ESP.getChipModel(), ESP.getChipRevision(), getCpuFrequencyMhz(),
                  ESP.getSdkVersion(), ESP.getSketchSize(), ESP.getFreeSketchSpace());
    Serial.printf("#tamanos qrs_estado_t=%u fc_estado_t=%u calidad_estado_t=%u alarmas_t=%u bloque_t=%u\n",
                  (unsigned)sizeof(qrs_estado_t), (unsigned)sizeof(fc_estado_t),
                  (unsigned)sizeof(calidad_estado_t), (unsigned)sizeof(alarmas_t), (unsigned)sizeof(bloque_t));
    Serial.printf("#heap total=%u\n", ESP.getHeapSize());
    memoria("inicio");
    Serial.println("#cols S,s,n,cpu_mhz,dt_min_us,dt_max_us,dt_desv_us,atrasos,adc_us,adc_max_us,"
                   "qrs_us,qrs_max_us,fc_us,cal_alm_us,bloque_us,carga_pct,fc_lpm,clase,alarmas");
    proximo_us = micros() + PERIODO_US;
}

/* ------------------------------------------------------------ comandos */

static void atender_comandos(void)
{
    if (!Serial.available()) return;
    int c = Serial.read();
    if (c == 'r') {
        qrs_reiniciar(&qrs);
        medir_cebado = true;
    } else if (c == 'p') {
        percentiles();
    } else if (c == 'z') {
        memset(hist, 0, sizeof(hist));
        Serial.println("#histograma borrado");
    }
}

/* ------------------------------------------------------------ lazo */

void loop()
{
    /* 1. Esperar el instante de la muestra (igual que el banco de prueba) */
    while ((int32_t)(micros() - proximo_us) < 0) { }
    const uint32_t t_us = micros();
    proximo_us += PERIODO_US;
    if ((int32_t)(micros() - proximo_us) > (int32_t)PERIODO_US) {
        proximo_us = micros() + PERIODO_US;
        atrasos++;
    }
    if (t_prev_us) {
        uint32_t dt = t_us - t_prev_us;
        est_sumar(&e_dt, dt);
        int32_t d = (int32_t)dt - (int32_t)PERIODO_US;
        dt_suma_desv2 += (int64_t)d * d;
    }
    t_prev_us = t_us;

    /* 2. Adquisición */
    uint32_t c0 = ESP.getCycleCount();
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
    uint32_t c1 = ESP.getCycleCount();
    est_sumar(&e_adc, c1 - c0);
    ciclos_seg += c1 - c0;

    /* 3. Detector (misma lógica que el banco y el arnés) */
    if (!fuera && estaba_fuera) { qrs_reiniciar(&qrs); medir_cebado = true; }
    estaba_fuera = fuera;
    if (fuera) s_fuera++;
    /* s_sat: solo saturación sostenida, con el criterio del detector (v2.2) */
    if (!fuera) {
        bool cebando = medir_cebado;
        uint32_t nr;
        c0 = ESP.getCycleCount();
        bool latido = qrs_step(&qrs, x, n, &nr);
        c1 = ESP.getCycleCount();
        uint32_t cq = c1 - c0;
        ciclos_seg += cq;
        if (cebando) {
            /* la primera muestra tras iniciar/reiniciar incluye cebar() */
            Serial.printf("#cebar %.0f us (primera muestra tras reiniciar, a %u MHz)\n",
                          ciclos_a_us(cq), getCpuFrequencyMhz());
            medir_cebado = false;
        } else {
            est_sumar(&e_qrs, cq);
            uint32_t us = (uint32_t)ciclos_a_us(cq);
            hist[us < HIST_US ? us : HIST_US]++;
        }
        if (latido) { fc_agregar_latido(&fcs, nr); hay_r = true; n_ultimo_r = nr; }
        if (qrs_saturacion_sostenida(&qrs)) s_sat++;
        const qrs_etapas_t *e = qrs_etapas(&qrs);
        if (e->decision == QRS_DEC_ARTEFACTO &&
            (e->motivo == QRS_ART_AMPLITUD || e->motivo == QRS_ART_FORMA)) s_art_forma++;
    }

    /* 4. Bloque ECG (lo que irá a la SD y al BLE) */
    c0 = ESP.getCycleCount();
    bloque_agregar_i16(&blq, (int16_t)x);
    c1 = ESP.getCycleCount();
    ciclos_bloque += c1 - c0;

    /* 5. Cierre del segundo */
    if (n % FS_HZ == FS_HZ - 1) {
        c0 = ESP.getCycleCount();
        fc_resultado_t fr = fc_calcular(&fcs, n);
        uint32_t c_fc = ESP.getCycleCount() - c0;

        c0 = ESP.getCycleCount();
        calidad_entrada_t ce;
        ce.muestras_fuera = s_fuera; ce.muestras_saturadas = s_sat;
        ce.artefactos_forma = s_art_forma;
        ce.relacion_ruido = qrs_relacion_ruido(&qrs); ce.qrs_aprendiendo = qrs_aprendiendo(&qrs);
        calidad_salida_t cs = calidad_evaluar_1s(&cal, &ce);
        qrs_bloquear_reaprendizaje(&qrs, cs.bloquear_reaprendizaje);
        if (cs.reaprender) qrs_reaprender(&qrs, n);
        alarmas_entrada_t ae;
        ae.fc_valida = fr.valida; ae.fc_x10 = (uint16_t)(fr.fc_lpm * 10.0f + 0.5f);
        ae.clase_calidad = cs.clase; ae.n_ahora = n; ae.hay_r = hay_r; ae.n_ultimo_r = n_ultimo_r;
        alarma_transicion_t tr[ALM_N];
        alarmas_evaluar_1s(&alm, &ae, tr);
        uint32_t c_cal = ESP.getCycleCount() - c0;

        c0 = ESP.getCycleCount();
        bloque_cerrar(&blq);
        ciclos_bloque += ESP.getCycleCount() - c0;
        iniciar_bloque();

        ciclos_seg += c_fc + c_cal + ciclos_bloque;
        int activas = 0;
        for (int i = 0; i < ALM_N; i++) activas += alm.a[i].activa;
        float desv = e_dt.n ? sqrtf((float)dt_suma_desv2 / e_dt.n) : 0.0f;
        const uint32_t s = n / FS_HZ + 1;

        Serial.printf("S,%u,%u,%u,%u,%u,%.1f,%u,%.1f,%.1f,%.2f,%.1f,%.1f,%.1f,%.1f,%.3f,%.1f,%u,%d\n",
                      s, n + 1, getCpuFrequencyMhz(), e_dt.min, e_dt.max, desv, atrasos,
                      prom_us(&e_adc), ciclos_a_us(e_adc.max), prom_us(&e_qrs), ciclos_a_us(e_qrs.max),
                      ciclos_a_us(c_fc), ciclos_a_us(c_cal), ciclos_a_us(ciclos_bloque),
                      100.0f * ciclos_a_us(ciclos_seg) / 1e6f,
                      fr.valida ? fr.fc_lpm : 0.0f, cs.clase, activas);
        if (s % 10 == 0) memoria("");
        borrar_segundo();
    }

    atender_comandos();
    n++;
}
