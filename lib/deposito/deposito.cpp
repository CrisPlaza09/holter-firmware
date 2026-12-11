/* deposito.cpp — ver deposito.h. */
#include "deposito.h"
#include "crc32.h"
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

static const char *const PREFIJO[FLUJO_N] = {"ECG", "PRE", "EVT", "DET"};   /* igual que lib/almacen */
#define MAGIC_RANGOS 0x4F474E52u           /* "RNGO" */

static uint16_t casilla(uint8_t flujo)
{
    switch (flujo) {
    case FLUJO_ECG:      return TAM_BLOQUE_ECG;
    case FLUJO_PRESION:  return TAM_BLOQUE_PRES;
    case FLUJO_EVENTOS:  return TAM_BLOQUE_EVT;
    case FLUJO_DETECTOR: return TAM_BLOQUE_DET;
    default:             return 0;
    }
}

static bool crear_carpeta(const char *ruta)
{
    struct stat st;
    if (stat(ruta, &st) == 0) return S_ISDIR(st.st_mode);
    return mkdir(ruta, 0777) == 0;
}

static void cerrar_archivos(deposito_t *d)
{
    for (int f = 0; f < FLUJO_N; f++) if (d->f[f]) { fclose(d->f[f]); d->f[f] = NULL; }
}

int deposito_iniciar(deposito_t *d, const char *raiz)
{
    memset(d, 0, sizeof(*d));
    if (strlen(raiz) >= sizeof(d->raiz)) return DEP_ERR_RUTA;
    strcpy(d->raiz, raiz);
    if (!crear_carpeta(d->raiz)) return DEP_ERR_ES;
    return DEP_OK;
}

/* V11.7: cierra los archivos de datos que llevan más tiempo sin usarse hasta que queden `dejar`.
 * fclose sincroniza (no hay buffer de stdio y FatFs escribe lo pendiente en f_close). */
static void cerrar_mas_viejos(deposito_t *d, int dejar)
{
    for (;;) {
        int abiertos = 0, viejo = -1;
        for (int i = 0; i < FLUJO_N; i++) {
            if (!d->f[i]) continue;
            abiertos++;
            if (viejo < 0 || (int32_t)(d->uso[i] - d->uso[viejo]) < 0) viejo = i;
        }
        if (abiertos <= dejar) return;
        if (fclose(d->f[viejo]) != 0) d->est.errores_es++;
        d->f[viejo] = NULL;
        d->est.cierres_lru++;
    }
}

void deposito_limitar_abiertos(deposito_t *d, uint8_t max)
{
    d->max_abiertos = max < 1 ? 1 : max > FLUJO_N ? (uint8_t)FLUJO_N : max;
    cerrar_mas_viejos(d, d->max_abiertos);
}

/* ------------------------------------------------------------ rangos (A/B) */

/* Formato: magic, version, sesion, y por flujo: n_rec, n_aus (uint16) e intervalos; CRC32 al final */
static bool guardar_rangos(deposito_t *d)
{
    char ruta[DEPOSITO_RUTA_MAX + 24];
    const uint32_t v = d->version_rangos + 1;
    snprintf(ruta, sizeof ruta, "%s/RANGOS_%c.BIN", d->dir, (v & 1) ? 'A' : 'B');
    FILE *f = fopen(ruta, "wb");
    if (!f) return false;
    uint32_t crc = CRC32_INICIAL;
    bool ok = true;
    auto w = [&](const void *p, size_t n) { if (ok && fwrite(p, 1, n, f) != n) ok = false; crc = crc32_actualizar(crc, p, n); };
    const uint32_t magic = MAGIC_RANGOS;
    const uint16_t ses = d->sesion;
    w(&magic, 4); w(&v, 4); w(&ses, 2);
    for (int fl = 0; fl < FLUJO_N; fl++) {
        w(&d->recibidos[fl].n, 2); w(&d->ausentes[fl].n, 2);
        w(d->recibidos[fl].v, d->recibidos[fl].n * sizeof(intervalo_t));
        w(d->ausentes[fl].v, d->ausentes[fl].n * sizeof(intervalo_t));
    }
    const uint32_t fin = crc32_final(crc);
    if (ok && fwrite(&fin, 1, 4, f) != 4) ok = false;
    if (ok && fflush(f) != 0) ok = false;
    if (ok) fsync(fileno(f));
    fclose(f);
    if (ok) { d->version_rangos = v; d->sucio = false; }
    return ok;
}

/* Lee una copia y devuelve su versión (0 si no es válida). Con `rec` y `aus` en NULL solo la
 * verifica (magic, sesión, tamaños y CRC32) sin guardar nada: los intervalos pasan por un buffer
 * chico de la pila. */
static uint32_t leer_copia(deposito_t *d, char letra, intervalos_t *rec, intervalos_t *aus)
{
    char ruta[DEPOSITO_RUTA_MAX + 24];
    snprintf(ruta, sizeof ruta, "%s/RANGOS_%c.BIN", d->dir, letra);
    FILE *f = fopen(ruta, "rb");
    if (!f) return 0;
    uint32_t crc = CRC32_INICIAL, magic = 0, v = 0;
    uint16_t ses = 0;
    bool ok = true;
    auto r = [&](void *p, size_t n) { if (ok && fread(p, 1, n, f) != n) ok = false; if (ok) crc = crc32_actualizar(crc, p, n); };
    auto saltar = [&](size_t n) {                     /* lee n bytes solo para el CRC */
        uint8_t tmp[64];
        while (ok && n) { const size_t k = n < sizeof tmp ? n : sizeof tmp; r(tmp, k); n -= k; }
    };
    r(&magic, 4); r(&v, 4); r(&ses, 2);
    ok = ok && magic == MAGIC_RANGOS && ses == d->sesion;
    for (int fl = 0; fl < FLUJO_N && ok; fl++) {
        uint16_t nr = 0, na = 0;
        r(&nr, 2); r(&na, 2);
        if (!ok || nr > INTERVALOS_MAX || na > INTERVALOS_MAX) { ok = false; break; }
        if (rec && aus) {
            intervalos_iniciar(&rec[fl]); intervalos_iniciar(&aus[fl]);
            rec[fl].n = nr; aus[fl].n = na;
            r(rec[fl].v, nr * sizeof(intervalo_t));
            r(aus[fl].v, na * sizeof(intervalo_t));
        } else {
            saltar((size_t)(nr + na) * sizeof(intervalo_t));
        }
    }
    uint32_t fin = 0;
    if (ok && fread(&fin, 1, 4, f) != 4) ok = false;
    fclose(f);
    return (ok && fin == crc32_final(crc)) ? v : 0;
}

static void cargar_rangos(deposito_t *d)
{
    /* V11.7: primero se VERIFICAN las dos copias sin cargarlas y después se carga solo la válida más
     * nueva, directo en el depósito. Antes (V11.3) la copia B se cargaba en un temporal estático de
     * 8,3 kB que ocupaba RAM del cuidador todo el tiempo para usarse una vez por sesión. */
    const uint32_t va = leer_copia(d, 'A', NULL, NULL), vb = leer_copia(d, 'B', NULL, NULL);
    const char orden[2] = { vb > va ? 'B' : 'A', vb > va ? 'A' : 'B' };
    d->version_rangos = 0;
    for (int k = 0; k < 2 && d->version_rangos == 0; k++) {
        if ((orden[k] == 'A' ? va : vb) == 0) continue;
        d->version_rangos = leer_copia(d, orden[k], d->recibidos, d->ausentes);   /* 0 si falló al releer */
    }
    if (d->version_rangos == 0)
        for (int fl = 0; fl < FLUJO_N; fl++) { intervalos_iniciar(&d->recibidos[fl]); intervalos_iniciar(&d->ausentes[fl]); }
}

/* ------------------------------------------------------------ sesiones */

int deposito_abrir_sesion(deposito_t *d, uint16_t sesion)
{
    if (d->abierta && d->sesion == sesion) return DEP_OK;
    if (d->abierta) { deposito_sincronizar(d); cerrar_archivos(d); d->est.cambios_sesion++; }
    d->abierta = false;
    const int n = snprintf(d->dir, sizeof d->dir, "%s/S%04u", d->raiz, (unsigned)sesion);
    if (n < 0 || n >= (int)sizeof d->dir) return DEP_ERR_RUTA;
    if (!crear_carpeta(d->dir)) { d->est.errores_es++; return DEP_ERR_ES; }
    d->sesion = sesion;
    cargar_rangos(d);
    d->sucio = false;
    d->abierta = true;
    return DEP_OK;
}

/* Archivo del flujo para el índice (abre o crea; queda en modo lectura/escritura) */
static FILE *archivo(deposito_t *d, uint8_t flujo, uint32_t indice, bool crear)
{
    d->uso[flujo] = ++d->reloj;
    if (d->f[flujo] && d->indice[flujo] == indice) return d->f[flujo];
    if (d->f[flujo]) { fclose(d->f[flujo]); d->f[flujo] = NULL; }
    /* V11.7: si ya hay max_abiertos, se hace lugar cerrando el que lleva más tiempo sin usarse */
    cerrar_mas_viejos(d, (d->max_abiertos ? (int)d->max_abiertos : (int)FLUJO_N) - 1);
    char ruta[DEPOSITO_RUTA_MAX + 24];
    snprintf(ruta, sizeof ruta, "%s/%s%05u.BIN", d->dir, PREFIJO[flujo], (unsigned)indice);
    FILE *f = fopen(ruta, "r+b");
    if (!f && crear) f = fopen(ruta, "w+b");
    if (f) {
        /* V11.2: sin buffer de stdio. Cada fopen pide uno al heap (en la ESP32, del tamaño de bloque
         * del sistema de archivos), y con los 4 flujos abiertos el cuidador se quedaba sin RAM. Se
         * escribe una casilla entera por vez, así que el buffer no aporta (FatFs ya tiene el suyo). */
        setvbuf(f, NULL, _IONBF, 0);
        d->f[flujo] = f;
        d->indice[flujo] = indice;
    }
    return f;
}

int deposito_escribir(deposito_t *d, const bloque_t *b)
{
    const cabecera_bloque_t *h = bloque_cabecera_c(b);
    if (h->magic != MAGIC_BLOQUE || !bloque_verificar(b->datos, bloque_largo(b))) { d->est.rechazados++; return DEP_ERR_BLOQUE; }
    if (h->flujo >= FLUJO_N) { d->est.rechazados++; return DEP_ERR_FLUJO; }
    int r = deposito_abrir_sesion(d, h->sesion);
    if (r != DEP_OK) return r;
    if (intervalos_contiene(&d->recibidos[h->flujo], h->seq)) { d->est.repetidos++; return DEP_REPETIDO; }
    const uint16_t cas = casilla(h->flujo);
    FILE *f = archivo(d, h->flujo, h->seq / BLOQUES_POR_ARCHIVO, true);
    if (!f) { d->est.errores_es++; return DEP_ERR_ES; }
    const long pos = (long)(h->seq % BLOQUES_POR_ARCHIVO) * cas;
    /* La casilla completa: el bloque y ceros hasta el tamaño fijo (como almacen) */
    static uint8_t tmp[TAM_BLOQUE_MAX];
    const size_t largo = bloque_largo(b);
    memcpy(tmp, b->datos, largo);
    if (largo < cas) memset(tmp + largo, 0, cas - largo);
    if (fseek(f, pos, SEEK_SET) != 0 || fwrite(tmp, 1, cas, f) != cas) {
        d->est.errores_es++;
        fclose(f); d->f[h->flujo] = NULL;
        return DEP_ERR_ES;
    }
    d->est.escritos++;
    d->sucio = true;
    if (!intervalos_agregar(&d->recibidos[h->flujo], h->seq, h->seq)) return DEP_ERR_LLENO;
    return DEP_OK;
}

int deposito_marcar_ausentes(deposito_t *d, uint16_t sesion, uint8_t flujo, uint32_t a, uint32_t b)
{
    if (flujo >= FLUJO_N) return DEP_ERR_FLUJO;
    int r = deposito_abrir_sesion(d, sesion);
    if (r != DEP_OK) return r;
    d->sucio = true;
    return intervalos_agregar(&d->ausentes[flujo], a, b) ? DEP_OK : DEP_ERR_LLENO;
}

int deposito_sincronizar(deposito_t *d)
{
    if (!d->abierta) return DEP_OK;
    bool ok = true;
    for (int f = 0; f < FLUJO_N; f++) {
        if (!d->f[f]) continue;
        if (fflush(d->f[f]) != 0) ok = false;
        fsync(fileno(d->f[f]));
    }
    if (ok && d->sucio) ok = guardar_rangos(d);
    if (!ok) { d->est.errores_es++; return DEP_ERR_ES; }
    d->est.sincronizaciones++;
    return DEP_OK;
}

int deposito_leer(deposito_t *d, uint16_t sesion, uint8_t flujo, uint32_t seq, bloque_t *out)
{
    if (flujo >= FLUJO_N) return DEP_ERR_FLUJO;
    int r = deposito_abrir_sesion(d, sesion);
    if (r != DEP_OK) return r;
    if (!intervalos_contiene(&d->recibidos[flujo], seq)) return DEP_ERR_NO_DISPONIBLE;
    if (d->f[flujo]) fflush(d->f[flujo]);
    FILE *f = archivo(d, flujo, seq / BLOQUES_POR_ARCHIVO, false);
    if (!f) return DEP_ERR_NO_DISPONIBLE;
    const uint16_t cas = casilla(flujo);
    if (fseek(f, (long)(seq % BLOQUES_POR_ARCHIVO) * cas, SEEK_SET) != 0 || fread(out->datos, 1, cas, f) != cas) {
        d->est.errores_es++;
        return DEP_ERR_ES;
    }
    const cabecera_bloque_t *h = bloque_cabecera_c(out);
    if (h->magic != MAGIC_BLOQUE || h->seq != seq || h->flujo != flujo || !bloque_verificar(out->datos, bloque_largo(out)))
        return DEP_ERR_BLOQUE;
    return DEP_OK;
}

bool deposito_marca(const deposito_t *d, uint8_t flujo, uint32_t base, uint32_t *marca)
{
    if (!d->abierta || flujo >= FLUJO_N) return false;
    static intervalos_t u;
    intervalos_unir(&d->recibidos[flujo], &d->ausentes[flujo], &u);
    if (!intervalos_hay_marca(&u, base)) return false;
    *marca = intervalos_marca(&u, base);
    return true;
}

int deposito_sesiones(const deposito_t *d, uint16_t *lista, int max)
{
    DIR *dir = opendir(d->raiz);
    if (!dir) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(dir)) != NULL && n < max) {
        const char *s = e->d_name;
        if ((s[0] == 'S' || s[0] == 's') && strlen(s) == 5) {
            unsigned v = 0; bool ok = true;
            for (int i = 1; i < 5; i++) { if (s[i] < '0' || s[i] > '9') { ok = false; break; } v = v * 10 + (unsigned)(s[i] - '0'); }
            if (ok) lista[n++] = (uint16_t)v;
        }
    }
    closedir(dir);
    for (int i = 1; i < n; i++) { uint16_t x = lista[i]; int j = i - 1; while (j >= 0 && lista[j] > x) { lista[j + 1] = lista[j]; j--; } lista[j + 1] = x; }
    return n;
}

void deposito_cerrar(deposito_t *d)
{
    deposito_sincronizar(d);
    cerrar_archivos(d);
    d->abierta = false;
}

const char *deposito_error_texto(int r)
{
    switch (r) {
    case DEP_OK:                return "ok";
    case DEP_REPETIDO:          return "repetido";
    case DEP_ERR_ES:            return "error de E/S";
    case DEP_ERR_BLOQUE:        return "bloque inválido";
    case DEP_ERR_FLUJO:         return "flujo inválido";
    case DEP_ERR_NO_DISPONIBLE: return "no disponible";
    case DEP_ERR_RUTA:          return "ruta demasiado larga";
    case DEP_ERR_LLENO:         return "rangos llenos";
    default:                    return "?";
    }
}
