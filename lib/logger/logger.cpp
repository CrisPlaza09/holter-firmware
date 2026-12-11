/* logger.cpp — ver logger.h. */
#include "logger.h"
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <esp_system.h>
#include "config_portatil.h"
#include "pool_bloques.h"

static almacen_t         alm;                 /* ~10 KB: buffers de los cuatro flujos */
static sesion_meta_t     meta;                /* plantilla de SESION.BIN (almacen guarda el puntero) */
static QueueHandle_t     cola = nullptr;      /* bloque_t*; nullptr = pedido de cierre */
static SemaphoreHandle_t cerrado = nullptr;
static bool              habilitado = false;  /* hubo tarjeta al arrancar */
static volatile bool     montada = false;
static uint16_t          sesion_actual = 0;
static uint32_t          t_falla_ms = 0;

/* V10: histórico */
static hist_emisor_t     hist;
static QueueHandle_t     cola_hist_ev = nullptr;    /* hist_ev_t: t_comms → t_logger           */
static QueueHandle_t     cola_hist_tx = nullptr;    /* bloque_t: t_logger → t_comms (4 ≈ 2 kB) */
static volatile bool     hist_ocupado = false;

/* Contadores: cada uno lo escribe una sola tarea (los lee cualquiera) */
static volatile uint32_t desc_entrada = 0;    /* logger_guardar (núcleo de quien guarda) */
static volatile uint32_t desc_sin_tarjeta = 0, escritos = 0, rechazados = 0, fallas = 0,
                         montajes = 0, max_esc_us = 0, max_sinc_us = 0, min_libres = N_POOL_BLOQUES;

/* ------------------------------------------------------------ tarjeta */

static bool montar(void)
{
    SPI.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);   /* VSPI; SD.begin no lo repite */
    return SD.begin(PIN_SD_CS, SPI, SD_FRECUENCIA_HZ, SD_PUNTO_MONTAJE, SD_MAX_ARCHIVOS, false);
}

static almacen_config_t configuracion(bool con_salto)
{
    almacen_config_t c = almacen_config_defecto(SD_PUNTO_MONTAJE);
    c.meta = &meta;
    if (!con_salto) c.salto_reinicio = c.salto_evt = c.salto_id = 0;
    return c;
}

const char *logger_tipo_tarjeta(uint8_t tipo)
{
    switch (tipo) {
    case CARD_MMC:  return "MMC";
    case CARD_SD:   return "SDSC";
    case CARD_SDHC: return "SDHC/SDXC";
    case CARD_NONE: return "ninguna";
    default:        return "desconocida";
    }
}

/* ------------------------------------------------------------ V10: lectura para el histórico */

static int hist_leer(void *, uint8_t flujo, uint32_t seq, bloque_t *out)
{
    if (!montada) return HIST_NO_AUN;
    if (almacen_leer(&alm, flujo, seq, out) == ALM_OK) return HIST_LEIDO;
    return seq < alm.fl[flujo].seq_sinc ? HIST_HUECO : HIST_NO_AUN;   /* casilla en cero: no existe */
}

static uint32_t hist_disponible(void *, uint8_t flujo) { return montada ? alm.fl[flujo].seq_sinc : 0; }

/* ------------------------------------------------------------ arranque */

logger_inicio_t logger_preparar(int sesion)
{
    logger_inicio_t r;
    memset(&r, 0, sizeof(r));
    pool_iniciar();
    if (cola == nullptr) {
        cola = xQueueCreate(N_POOL_BLOQUES + 1, sizeof(bloque_t *));   /* +1: pedido de cierre */
        cerrado = xSemaphoreCreateBinary();
        cola_hist_ev = xQueueCreate(16, sizeof(hist_ev_t));
        cola_hist_tx = xQueueCreate(4, sizeof(bloque_t));
    }
    hist_iniciar(&hist, 0, hist_leer, hist_disponible, nullptr);   /* sesión 0: rechaza todo pedido */
    r.sesion = (uint16_t)(10000 + esp_random() % 55000);   /* sin tarjeta: fuera de S0001–S9999 */

    if (!montar()) return r;
    r.tipo_tarjeta = SD.cardType();
    r.tamano_mb = (uint32_t)(SD.cardSize() / (1024ull * 1024ull));

    memset(&meta, 0, sizeof(meta));
    meta.fw_mayor = 5;
    meta.intervalo_presion_s = PRESION_INTERVALO_S;
    const almacen_config_t c = configuracion(true);
    r.error = almacen_abrir(&alm, &c, sesion);
    if (r.error != ALM_OK) {
        SD.end();
        return r;
    }
    habilitado = montada = true;
    sesion_actual = almacen_sesion(&alm);
    hist_iniciar(&hist, sesion_actual, hist_leer, hist_disponible, nullptr);
    r.tarjeta = true;
    r.sesion_creada = alm.sesion_creada;
    r.continua = alm.continua;
    r.sesion = sesion_actual;
    r.seq_inicial = almacen_seq_siguiente(&alm, FLUJO_ECG);
    r.seq_evt_inicial = almacen_seq_siguiente(&alm, FLUJO_EVENTOS);
    r.seq_pre_inicial = almacen_seq_siguiente(&alm, FLUJO_PRESION);
    r.id_evento_base = almacen_id_evento_base(&alm);
    r.descartados_recuperacion = almacen_estadisticas(&alm)->descartados_recuperacion;
    return r;
}

/* ------------------------------------------------------------ t_logger */

static void escribir(const bloque_t *b)
{
    const uint32_t sinc_antes = almacen_estadisticas(&alm)->sincronizaciones;
    const uint32_t t0 = micros();
    const int r = almacen_escribir(&alm, b);
    const uint32_t dt = micros() - t0;
    if (r == ALM_OK) {
        escritos++;
        if (almacen_estadisticas(&alm)->sincronizaciones != sinc_antes) { if (dt > max_sinc_us) max_sinc_us = dt; }
        else if (dt > max_esc_us) max_esc_us = dt;
    } else if (r == ALM_ERR_ES) {
        fallas++;
        desc_sin_tarjeta++;
        almacen_cerrar(&alm);                         /* ignora los errores: la tarjeta no está */
        SD.end();
        montada = false;
        t_falla_ms = millis();
    } else {
        rechazados++;
    }
}

static void volver_a_montar(void)
{
    t_falla_ms = millis();
    if (!montar()) return;
    const almacen_config_t c = configuracion(false);     /* sin salto: la cadena siguió numerando */
    if (almacen_abrir(&alm, &c, sesion_actual) == ALM_OK) {
        montada = true;
        montajes++;
    } else {
        SD.end();
    }
}

/* V10: atiende los avisos de t_comms y llena la cola de salida del histórico */
static void hist_atender(void)
{
    hist_ev_t ev;
    const uint32_t ahora = millis();
    while (xQueueReceive(cola_hist_ev, &ev, 0) == pdTRUE) {
        switch (ev.tipo) {
        case HIST_EV_PEDIDO:
            if (hist_pedir_ctrl(&hist, &ev.pedido, ahora))
                Serial.printf("#hist pedido flujo %u desde %u hasta %s\n", ev.pedido.flujo, (unsigned)ev.pedido.desde_seq,
                              (uint32_t)ev.pedido.t_ms == PEDIDO_ABIERTO ? "el vivo" : String((uint32_t)ev.pedido.t_ms).c_str());
            else
                Serial.printf("#hist pedido rechazado (sesión %u, la mía %u, o sin microSD)\n",
                              (unsigned)((ev.pedido.t_ms >> 32) & 0xFFFF), sesion_actual);
            break;
        case HIST_EV_ACK:         hist_ack(&hist, ev.ack.flujo, ev.ack.hasta_seq, ahora); break;
        case HIST_EV_VIVO:        hist_vivo(&hist, ev.flujo, ev.seq); break;
        case HIST_EV_DESCONEXION: hist_desconectar(&hist); break;
        }
    }
    static bloque_t out;
    int n = 0;
    while (n < 4 && uxQueueSpacesAvailable(cola_hist_tx) > 0 && hist_paso(&hist, millis(), &out) != HIST_NADA) {
        xQueueSend(cola_hist_tx, &out, 0);
        n++;
    }
    hist_ocupado = hist_activo(&hist);
}

static void t_logger(void *)
{
    for (;;) {
        bloque_t *b = nullptr;
        if (xQueueReceive(cola, &b, pdMS_TO_TICKS(hist_ocupado ? 5 : 200)) == pdTRUE) {
            if (b == nullptr) {                           /* pedido de cierre */
                if (montada) almacen_cerrar(&alm);
                montada = habilitado = false;
                xSemaphoreGive(cerrado);
                continue;
            }
            if (montada) escribir(b);
            else desc_sin_tarjeta++;
            pool_devolver(b);
        }
        hist_atender();                                   /* sin tarjeta: rechaza o no avanza */
        const uint32_t libres = pool_libres();
        if (libres < min_libres) min_libres = libres;
        if (habilitado && !montada && millis() - t_falla_ms >= SD_REINTENTO_MS) volver_a_montar();
    }
}

void logger_iniciar(BaseType_t nucleo, UBaseType_t prioridad)
{
    if (cola == nullptr) return;                          /* falta logger_preparar */
    xTaskCreatePinnedToCore(t_logger, "t_logger", STACK_LOGGER, nullptr, prioridad, nullptr, nucleo);
}

/* ------------------------------------------------------------ uso desde otras tareas */

bool logger_guardar(const bloque_t *b)
{
    if (!habilitado || cola == nullptr) return false;     /* sin tarjeta desde el arranque */
    bloque_t *p = pool_tomar();
    if (p == nullptr) { desc_entrada++; return false; }
    memcpy(p->datos, b->datos, sizeof(p->datos));
    if (xQueueSend(cola, &p, 0) != pdTRUE) {
        pool_devolver(p);
        desc_entrada++;
        return false;
    }
    return true;
}

logger_estado_t logger_estado(void)
{
    logger_estado_t e;
    memset(&e, 0, sizeof(e));
    e.tarjeta = montada;
    e.sesion = sesion_actual;
    e.escritos = escritos;
    e.descartados = desc_entrada + desc_sin_tarjeta;
    e.rechazados = rechazados;
    e.fallas = fallas;
    e.montajes = montajes;
    if (montada) {                                        /* lectura sin bloqueo: valores aproximados */
        e.sincronizaciones = almacen_estadisticas(&alm)->sincronizaciones;
        e.casillas_relleno = almacen_estadisticas(&alm)->casillas_relleno;
    }
    e.max_escritura_us = max_esc_us;
    e.max_sinc_us = max_sinc_us;
    e.pool_libres = pool_libres();
    e.pool_min_libres = min_libres;
    return e;
}

bool logger_cerrar(uint32_t timeout_ms)
{
    if (!habilitado || cola == nullptr) return true;
    bloque_t *nulo = nullptr;
    if (xQueueSend(cola, &nulo, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return false;
    return xSemaphoreTake(cerrado, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

/* ------------------------------------------------------------ V10: histórico */

bool logger_hist_evento(const hist_ev_t *e)
{
    if (cola_hist_ev == nullptr) return false;
    return xQueueSend(cola_hist_ev, e, 0) == pdTRUE;
}

bool logger_hist_tomar(bloque_t *out, TickType_t espera)
{
    if (cola_hist_tx == nullptr) return false;
    return xQueueReceive(cola_hist_tx, out, espera) == pdTRUE;
}

hist_estad_t logger_hist_estadisticas(void) { return hist.est; }
bool         logger_hist_activo(void) { return hist_ocupado; }
