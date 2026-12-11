/* almacen.cpp — ver almacen.h.
 *
 * Notas de implementación para la ESP32 (FatFs detrás de la capa de archivos de ESP-IDF):
 *  - fsync(fileno(f)) llega a f_sync: escribe la tabla FAT y el tamaño del archivo. Hasta
 *    entonces, un corte deja el archivo con el tamaño de la sincronización anterior.
 *  - fseek más allá del final de un archivo lo agranda con contenido INDEFINIDO (lo que
 *    hubiera en esos sectores). Por eso los huecos se escriben explícitamente en cero.
 *  - Un archivo abierto dos veces (uno para escribir, otro para leer) puede entregar datos
 *    viejos desde el buffer de sector del segundo. Por eso el archivo que se está escribiendo
 *    se lee con el mismo FILE con que se escribe; los anteriores, que ya no cambian, con un
 *    FILE de lectura que se mantiene abierto. */
#include "almacen.h"
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "crc32.h"

#ifdef _WIN32                       /* pio test -e native en Windows (MinGW) */
#include <direct.h>
#include <io.h>
#define MKDIR(p)  _mkdir(p)
#define FSYNC(f)  _commit(_fileno(f))
#else
#include <unistd.h>
#define MKDIR(p)  mkdir((p), 0777)
#define FSYNC(f)  fsync(fileno(f))
#endif

static const char *const PREFIJO[FLUJO_N] = {"ECG", "PRE", "EVT", "DET"};   /* orden de enum flujo */

/* ------------------------------------------------------------------ utilidades */

uint16_t almacen_casilla(uint8_t flujo)
{
    switch (flujo) {
    case FLUJO_ECG:      return TAM_BLOQUE_ECG;
    case FLUJO_PRESION:  return TAM_BLOQUE_PRES;
    case FLUJO_EVENTOS:  return TAM_BLOQUE_EVT;
    case FLUJO_DETECTOR: return TAM_BLOQUE_DET;
    default:             return 0;
    }
}

static char mayuscula(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c; }

/* ¿nombre = prefijo + `digitos` dígitos + sufijo? (sin distinguir mayúsculas). Deja el número en *num */
static bool nombre_coincide(const char *nombre, const char *prefijo, int digitos, const char *sufijo, uint32_t *num)
{
    const size_t lp = strlen(prefijo), ls = strlen(sufijo);
    if (strlen(nombre) != lp + (size_t)digitos + ls) return false;
    for (size_t i = 0; i < lp; i++) if (mayuscula(nombre[i]) != prefijo[i]) return false;
    uint32_t n = 0;
    for (int i = 0; i < digitos; i++) {
        const char c = nombre[lp + (size_t)i];
        if (c < '0' || c > '9') return false;
        n = n * 10 + (uint32_t)(c - '0');
    }
    for (size_t i = 0; i < ls; i++) if (mayuscula(nombre[lp + (size_t)digitos + i]) != sufijo[i]) return false;
    *num = n;
    return true;
}

bool almacen_ruta(const almacen_t *a, uint8_t flujo, uint32_t indice, char *ruta, size_t n)
{
    if (flujo >= FLUJO_N || indice > 99999) return false;
    const int r = snprintf(ruta, n, "%s/%s%05u.BIN", a->dir, PREFIJO[flujo], (unsigned)indice);
    return r > 0 && (size_t)r < n;
}

static uint32_t salto_de(const almacen_t *a, uint8_t flujo)
{
    return flujo == FLUJO_EVENTOS ? a->cfg.salto_evt : a->cfg.salto_reinicio;
}

static bool escribir_ceros(FILE *f, uint32_t n)
{
    static const uint8_t ceros[256] = {0};
    while (n > 0) {
        const size_t k = n < sizeof(ceros) ? n : sizeof(ceros);
        if (fwrite(ceros, 1, k, f) != k) return false;
        n -= (uint32_t)k;
    }
    return true;
}

static int error_es(almacen_t *a)
{
    a->est.errores_es++;
    return ALM_ERR_ES;
}

/* ------------------------------------------------------------------ configuración */

almacen_config_t almacen_config_defecto(const char *raiz)
{
    almacen_config_t c;
    c.raiz = raiz;
    c.sinc_cada_ecg = ALMACEN_SINC_CADA_ECG;
    c.salto_reinicio = ALMACEN_SALTO_REINICIO;
    c.salto_evt = ALMACEN_SALTO_EVT;
    c.salto_id = ALMACEN_SALTO_ID;
    c.meta = NULL;
    return c;
}

/* ------------------------------------------------------------------ sesiones */

/* Número de sesión más alto en la raíz (0 si no hay ninguna; −1 si no se puede leer la raíz) */
static int mayor_sesion(const char *raiz)
{
    DIR *d = opendir(raiz);          /* sin "/" final: FatFs R0.13c no siempre la acepta */
    if (d == NULL) return -1;
    int mayor = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        uint32_t n;
        if (nombre_coincide(e->d_name, "S", 4, "", &n) && (int)n > mayor) mayor = (int)n;
    }
    closedir(d);
    return mayor;
}

static bool carpeta_existe(const char *ruta)
{
    DIR *d = opendir(ruta);
    if (d == NULL) return false;
    closedir(d);
    return true;
}

static bool escribir_meta(almacen_t *a)
{
    sesion_meta_t m;
    if (a->cfg.meta) memcpy(&m, a->cfg.meta, sizeof(m));
    else memset(&m, 0, sizeof(m));
    m.magic = MAGIC_BLOQUE;
    m.version = FORMATO_VERSION;
    m.sesion = a->sesion;
    m.crc32 = 0;
    m.crc32 = crc32_calcular(&m, sizeof(m));

    char ruta[ALMACEN_RUTA_MAX + 16];
    snprintf(ruta, sizeof(ruta), "%s/SESION.BIN", a->dir);
    FILE *f = fopen(ruta, "wb");
    if (f == NULL) return false;
    bool ok = fwrite(&m, 1, sizeof(m), f) == sizeof(m);
    ok = fflush(f) == 0 && ok;
    ok = FSYNC(f) == 0 && ok;
    return fclose(f) == 0 && ok;
}

/* ------------------------------------------------------------------ recuperación */

/* Busca en el archivo `indice` del flujo la última casilla válida. Devuelve su posición
 * (0…3599) o −1. Cuenta las casillas inválidas que quedan detrás. */
static int ultima_valida(almacen_t *a, uint8_t flujo, uint32_t indice)
{
    char ruta[ALMACEN_RUTA_MAX + 16];
    if (!almacen_ruta(a, flujo, indice, ruta, sizeof(ruta))) return -1;
    FILE *f = fopen(ruta, "rb");
    if (f == NULL) return -1;
    const uint16_t casilla = almacen_casilla(flujo);
    long largo = 0;
    if (fseek(f, 0, SEEK_END) == 0) largo = ftell(f);
    long n = largo > 0 ? largo / casilla : 0;
    if (n > BLOQUES_POR_ARCHIVO) n = BLOQUES_POR_ARCHIVO;
    int encontrada = -1;
    for (long j = n - 1; j >= 0; j--) {
        memset(a->tmp.datos, 0, sizeof(a->tmp.datos));
        if (fseek(f, j * casilla, SEEK_SET) != 0) break;
        if (fread(a->tmp.datos, 1, casilla, f) != casilla) continue;
        if (!bloque_verificar(a->tmp.datos, casilla)) continue;
        const cabecera_bloque_t *c = bloque_cabecera_c(&a->tmp);
        if (c->flujo != flujo || c->sesion != a->sesion ||
            c->seq != indice * BLOQUES_POR_ARCHIVO + (uint32_t)j) continue;
        encontrada = (int)j;
        break;
    }
    a->est.descartados_recuperacion += (uint32_t)(n - 1 - encontrada);
    fclose(f);
    return encontrada;
}

static void recuperar(almacen_t *a)
{
    int32_t mayor[FLUJO_N];
    for (int f = 0; f < FLUJO_N; f++) mayor[f] = -1;

    DIR *d = opendir(a->dir);
    if (d != NULL) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            for (int f = 0; f < FLUJO_N; f++) {
                uint32_t n;
                if (nombre_coincide(e->d_name, PREFIJO[f], 5, ".BIN", &n) && (int32_t)n > mayor[f]) mayor[f] = (int32_t)n;
            }
        }
        closedir(d);
    }

    bool hay_datos = false;
    uint32_t ultimo_id = 0;
    for (uint8_t f = 0; f < FLUJO_N; f++) {
        almacen_flujo_t *fl = &a->fl[f];
        if (mayor[f] < 0) continue;
        hay_datos = true;
        bool encontrada = false;
        for (int32_t k = mayor[f]; k >= 0 && !encontrada; k--) {
            const int j = ultima_valida(a, f, (uint32_t)k);
            if (j < 0) continue;
            encontrada = true;
            const uint32_t ultimo = (uint32_t)k * BLOQUES_POR_ARCHIVO + (uint32_t)j;
            fl->indice_recuperado = k;
            fl->pos_recuperada = (uint32_t)(j + 1) * almacen_casilla(f);
            fl->seq_sig = ultimo + 1 + salto_de(a, f);
            if (f == FLUJO_EVENTOS) {                       /* a->tmp quedó con ese bloque */
                const uint16_t n = bloque_cabecera_c(&a->tmp)->n_items;
                for (uint16_t i = 0; i < n; i++) {
                    const evento_t e = bloque_leer_evento(&a->tmp, i);
                    if (e.id > ultimo_id) ultimo_id = e.id;
                }
            }
        }
        /* Hay archivos pero ninguna casilla válida: seguir en el archivo siguiente, sin
         * reusar ningún seq que pudiera haber estado en ellos */
        if (!encontrada) fl->seq_sig = (uint32_t)(mayor[f] + 1) * BLOQUES_POR_ARCHIVO;
    }

    /* ECG y DETECTOR comparten seq (un bloque de cada uno por segundo) */
    uint32_t s = a->fl[FLUJO_ECG].seq_sig;
    if (a->fl[FLUJO_DETECTOR].seq_sig > s) s = a->fl[FLUJO_DETECTOR].seq_sig;
    a->fl[FLUJO_ECG].seq_sig = a->fl[FLUJO_DETECTOR].seq_sig = s;

    a->continua = hay_datos;
    a->id_evento_base = hay_datos ? ultimo_id + a->cfg.salto_id : 0;
}

/* ------------------------------------------------------------------ abrir y cerrar */

int almacen_abrir(almacen_t *a, const almacen_config_t *cfg, int sesion)
{
    if (a->abierto) almacen_cerrar(a);            /* no dejar archivos abiertos sin dueño */
    memset(a, 0, sizeof(*a));
    a->cfg = *cfg;
    char *bufs[FLUJO_N] = {a->buf_ecg, a->buf_pre, a->buf_evt, a->buf_det};
    const size_t tams[FLUJO_N] = {ALMACEN_BUF_ECG, ALMACEN_BUF_PRE, ALMACEN_BUF_EVT, ALMACEN_BUF_DET};
    for (int f = 0; f < FLUJO_N; f++) {
        a->fl[f].buf = bufs[f];
        a->fl[f].tam_buf = tams[f];
        a->fl[f].indice_recuperado = -1;
    }

    const int mayor = mayor_sesion(cfg->raiz);
    if (mayor < 0) return error_es(a);
    int n;
    if (sesion == ALMACEN_SESION_NUEVA)       n = mayor + 1;
    else if (sesion == ALMACEN_SESION_ULTIMA) n = mayor > 0 ? mayor : 1;
    else                                      n = sesion;
    if (n < 1 || n > ALMACEN_SESION_MAX) return ALM_ERR_SESIONES;
    a->sesion = (uint16_t)n;
    const int largo = snprintf(a->dir, sizeof(a->dir), "%s/S%04d", cfg->raiz, n);
    if (largo < 0 || (size_t)largo >= sizeof(a->dir)) return ALM_ERR_RUTA;   /* nunca truncar en silencio */

    if (carpeta_existe(a->dir)) {
        recuperar(a);
    } else {
        if (MKDIR(a->dir) != 0 || !escribir_meta(a)) return error_es(a);
        a->sesion_creada = true;
    }
    for (int f = 0; f < FLUJO_N; f++) a->fl[f].seq_sinc = a->fl[f].seq_sig;
    a->abierto = true;
    return ALM_OK;
}

void almacen_cerrar(almacen_t *a)
{
    if (!a->abierto) return;
    almacen_sincronizar(a);
    for (int f = 0; f < FLUJO_N; f++) {
        if (a->fl[f].f) fclose(a->fl[f].f);
        a->fl[f].f = NULL;
    }
    if (a->lect) fclose(a->lect);
    a->lect = NULL;
    a->abierto = false;
}

/* ------------------------------------------------------------------ escritura */

/* Deja abierto para escribir el archivo `indice` del flujo, posicionado en fl->pos */
static int preparar_archivo(almacen_t *a, uint8_t flujo, uint32_t indice)
{
    almacen_flujo_t *fl = &a->fl[flujo];
    if (fl->f && fl->indice == indice) return ALM_OK;
    if (fl->f) {                                  /* el archivo anterior queda completo */
        const bool ok = fflush(fl->f) == 0 && FSYNC(fl->f) == 0;
        fclose(fl->f);
        fl->f = NULL;
        if (!ok) return error_es(a);
        fl->seq_sinc = fl->seq_sig;
    }
    if (a->lect && a->lect_flujo == flujo && a->lect_indice == indice) {   /* quedaría desactualizado */
        fclose(a->lect);
        a->lect = NULL;
    }
    char ruta[ALMACEN_RUTA_MAX + 16];
    if (!almacen_ruta(a, flujo, indice, ruta, sizeof(ruta))) return ALM_ERR_SEQ;
    bool nuevo = false;
    FILE *g = fopen(ruta, "r+b");
    if (g == NULL) { g = fopen(ruta, "w+b"); nuevo = true; }
    if (g == NULL) return error_es(a);
    setvbuf(g, fl->buf, _IOFBF, fl->tam_buf);      /* antes de cualquier lectura o escritura */
    fl->pos = (!nuevo && (int32_t)indice == fl->indice_recuperado) ? fl->pos_recuperada : 0;
    if (fl->pos > 0 && fseek(g, (long)fl->pos, SEEK_SET) != 0) { fclose(g); return error_es(a); }
    fl->f = g;
    fl->indice = indice;
    return ALM_OK;
}

int almacen_escribir(almacen_t *a, const bloque_t *b)
{
    if (!a->abierto) return ALM_ERR_CERRADO;
    if (!bloque_verificar(b->datos, sizeof(b->datos))) { a->est.rechazados++; return ALM_ERR_BLOQUE; }
    const cabecera_bloque_t *c = bloque_cabecera_c(b);
    if (c->sesion != a->sesion) { a->est.rechazados++; return ALM_ERR_SESION; }
    const uint8_t flujo = c->flujo;
    const uint32_t seq = c->seq;
    almacen_flujo_t *fl = &a->fl[flujo];
    if (seq < fl->seq_sig || seq - fl->seq_sig > ALMACEN_ADELANTO_MAX) { a->est.rechazados++; return ALM_ERR_SEQ; }

    const uint16_t casilla = almacen_casilla(flujo);
    const size_t largo = bloque_largo(b);             /* ≤ casilla: verificado arriba */
    const uint32_t indice = seq / BLOQUES_POR_ARCHIVO;
    const uint32_t off = (seq % BLOQUES_POR_ARCHIVO) * (uint32_t)casilla;

    int r = preparar_archivo(a, flujo, indice);
    if (r != ALM_OK) return r;
    if (off > fl->pos) {                              /* hueco: casillas en cero */
        if (!escribir_ceros(fl->f, off - fl->pos)) return error_es(a);
        a->est.casillas_relleno += (off - fl->pos) / casilla;
    } else if (off < fl->pos) {                       /* no debería ocurrir: seq ≥ seq_sig */
        if (fseek(fl->f, (long)off, SEEK_SET) != 0) return error_es(a);
    }
    if (fwrite(b->datos, 1, largo, fl->f) != largo || !escribir_ceros(fl->f, (uint32_t)(casilla - largo)))
        return error_es(a);
    fl->pos = off + casilla;
    fl->seq_sig = seq + 1;
    a->est.escritos[flujo]++;

    /* Política de sincronización */
    if (flujo == FLUJO_EVENTOS) return almacen_sincronizar(a);
    if (flujo == FLUJO_ECG && a->cfg.sinc_cada_ecg > 0 && ++a->ecg_desde_sinc >= a->cfg.sinc_cada_ecg)
        return almacen_sincronizar(a);
    return ALM_OK;
}

int almacen_sincronizar(almacen_t *a)
{
    if (!a->abierto) return ALM_ERR_CERRADO;
    bool ok = true;
    for (int f = 0; f < FLUJO_N; f++) {
        almacen_flujo_t *fl = &a->fl[f];
        if (fl->f && (fflush(fl->f) != 0 || FSYNC(fl->f) != 0)) { ok = false; continue; }
        fl->seq_sinc = fl->seq_sig;
    }
    a->ecg_desde_sinc = 0;
    a->est.sincronizaciones++;
    return ok ? ALM_OK : error_es(a);
}

/* ------------------------------------------------------------------ lectura */

static bool leer_casilla(FILE *f, uint32_t off, uint16_t casilla, bloque_t *out)
{
    memset(out->datos, 0, sizeof(out->datos));
    return fseek(f, (long)off, SEEK_SET) == 0 && fread(out->datos, 1, casilla, f) == casilla;
}

int almacen_leer(almacen_t *a, uint8_t flujo, uint32_t seq, bloque_t *out)
{
    if (!a->abierto) return ALM_ERR_CERRADO;
    if (flujo >= FLUJO_N) return ALM_ERR_NO_DISPONIBLE;
    almacen_flujo_t *fl = &a->fl[flujo];
    if (seq >= fl->seq_sinc) return ALM_ERR_NO_DISPONIBLE;
    const uint16_t casilla = almacen_casilla(flujo);
    const uint32_t indice = seq / BLOQUES_POR_ARCHIVO;
    const uint32_t off = (seq % BLOQUES_POR_ARCHIVO) * (uint32_t)casilla;

    bool leido;
    if (fl->f && fl->indice == indice) {
        /* Archivo en escritura: con su mismo FILE (ver nota al inicio) y volver al final */
        if (off + casilla > fl->pos) return ALM_ERR_NO_DISPONIBLE;
        leido = leer_casilla(fl->f, off, casilla, out);
        if (fseek(fl->f, (long)fl->pos, SEEK_SET) != 0) return error_es(a);
    } else {
        if (!(a->lect && a->lect_flujo == flujo && a->lect_indice == indice)) {
            if (a->lect) fclose(a->lect);
            char ruta[ALMACEN_RUTA_MAX + 16];
            a->lect = almacen_ruta(a, flujo, indice, ruta, sizeof(ruta)) ? fopen(ruta, "rb") : NULL;
            if (a->lect == NULL) return ALM_ERR_NO_DISPONIBLE;
            a->lect_flujo = flujo;
            a->lect_indice = indice;
        }
        leido = leer_casilla(a->lect, off, casilla, out);
    }
    if (!leido || !bloque_verificar(out->datos, casilla)) return ALM_ERR_NO_DISPONIBLE;
    const cabecera_bloque_t *c = bloque_cabecera_c(out);
    if (c->flujo != flujo || c->seq != seq || c->sesion != a->sesion) return ALM_ERR_NO_DISPONIBLE;
    return ALM_OK;
}

/* ------------------------------------------------------------------ consultas */

uint16_t almacen_sesion(const almacen_t *a) { return a->sesion; }
uint32_t almacen_seq_siguiente(const almacen_t *a, uint8_t flujo) { return flujo < FLUJO_N ? a->fl[flujo].seq_sig : 0; }
uint32_t almacen_id_evento_base(const almacen_t *a) { return a->id_evento_base; }
const almacen_estad_t *almacen_estadisticas(const almacen_t *a) { return &a->est; }

const char *almacen_error_texto(int r)
{
    switch (r) {
    case ALM_OK:                return "ok";
    case ALM_ERR_ES:            return "error de lectura/escritura (¿tarjeta retirada?)";
    case ALM_ERR_BLOQUE:        return "bloque inválido";
    case ALM_ERR_SESION:        return "bloque de otra sesión";
    case ALM_ERR_SEQ:           return "seq atrasado o fuera de rango";
    case ALM_ERR_CERRADO:       return "almacén cerrado";
    case ALM_ERR_NO_DISPONIBLE: return "no disponible (hueco o sin sincronizar)";
    case ALM_ERR_SESIONES:      return "no quedan números de sesión";
    case ALM_ERR_RUTA:          return "ruta demasiado larga";
    default:                    return "?";
    }
}
