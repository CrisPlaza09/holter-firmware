/* informe.cpp — ver informe.h. */
#include "informe.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>

typedef struct { char *p; size_t n, max; bool ok; } esc_t;

static void esc(esc_t *e, const char *fmt, ...)
{
    if (!e->ok) return;
    va_list ap;
    va_start(ap, fmt);
    const int k = vsnprintf(e->p + e->n, e->max - e->n, fmt, ap);
    va_end(ap);
    if (k < 0 || (size_t)k >= e->max - e->n) { e->ok = false; return; }
    e->n += (size_t)k;
}

static void lista(esc_t *e, const intervalos_t *s)
{
    esc(e, "[");
    for (uint16_t i = 0; i < s->n; i++) esc(e, "%s[%u,%u]", i ? "," : "", (unsigned)s->v[i].a, (unsigned)s->v[i].b);
    esc(e, "]");
}

static bool t0_de(deposito_t *d, uint32_t seq, uint64_t *t0)
{
    static bloque_t b;
    if (deposito_leer(d, d->sesion, FLUJO_ECG, seq, &b) != DEP_OK) return false;
    *t0 = bloque_cabecera_c(&b)->t0_ms;
    return true;
}

/* V11.7: la tabla de cabeceras y la cronología se piden al heap solo mientras se arma el JSON y
 * del tamaño que hace falta (4 cabeceras por tramo recibido: con 3 tramos, 192 B + 1,3 kB). Antes
 * eran estáticas para el peor caso (128 tramos): 9,5 kB de RAM del cuidador ocupados siempre. Si no
 * hay memoria, el JSON sale sin tramos ("tramos":[]) y el resto del reporte funciona. */
static void tramos(deposito_t *d, esc_t *e)
{
    const intervalos_t *r = &d->recibidos[FLUJO_ECG];
    const uint32_t max = (uint32_t)r->n * 4;
    crono_bloque_t *m = max ? (crono_bloque_t *)malloc(max * sizeof(crono_bloque_t)) : NULL;
    cronologia_t *cr = max ? (cronologia_t *)malloc(sizeof(cronologia_t)) : NULL;
    if (!m || !cr) {
        free(m); free(cr);
        esc(e, ",\"tramos\":[]");
        return;
    }
    cronologia_t &c = *cr;
    uint32_t n = 0;
    for (uint16_t i = 0; i < r->n && n + 4 <= max; i++) {
        const uint32_t a = r->v[i].a, b = r->v[i].b;
        uint64_t ta, tb;
        if (!t0_de(d, a, &ta) || !t0_de(d, b, &tb)) continue;
        m[n++] = (crono_bloque_t){a, ta};
        if (ta < CRONO_HORA_REAL_MIN && tb >= CRONO_HORA_REAL_MIN && b > a + 1) {
            uint32_t lo = a, hi = b;                     /* t0(lo) relativo, t0(hi) real */
            while (hi - lo > 1) {
                const uint32_t mid = lo + (hi - lo) / 2;
                uint64_t tm;
                if (!t0_de(d, mid, &tm)) break;
                if (tm >= CRONO_HORA_REAL_MIN) hi = mid; else lo = mid;
            }
            uint64_t tl, th;
            if (lo != a && t0_de(d, lo, &tl)) m[n++] = (crono_bloque_t){lo, tl};
            if (hi != b && t0_de(d, hi, &th)) m[n++] = (crono_bloque_t){hi, th};
        }
        if (b != a) m[n++] = (crono_bloque_t){b, tb};
    }
    cronologia_armar(&c, m, n, NULL, 0);

    esc(e, ",\"tramos\":[");
    for (uint16_t i = 0; i < r->n; i++) {
        const uint32_t a = r->v[i].a, b = r->v[i].b;
        uint64_t ta = 0, tb = 0;
        uint8_t ka = CRONO_SIN_HORA, kb = CRONO_SIN_HORA;
        for (uint32_t k = 0; k < n; k++) { if (m[k].seq == a) ta = m[k].t0; if (m[k].seq == b) tb = m[k].t0; }
        const uint64_t ha = cronologia_hora(&c, a, ta, &ka), hb = cronologia_hora(&c, b, tb, &kb);
        esc(e, "%s{\"a\":%u,\"b\":%u,\"t_ini\":%llu,\"t_fin\":%llu,\"hora\":%u}", i ? "," : "", (unsigned)a, (unsigned)b,
            (unsigned long long)ha, (unsigned long long)hb, (unsigned)(ka > kb ? ka : kb));
    }
    esc(e, "]");
    free(m);
    free(cr);
}

/* V11.7: los totales de presión y eventos se recuerdan mientras no llegue un bloque nuevo de esos
 * flujos. Antes cada consulta (la página pregunta cada 5 s) releía de la microSD TODOS los bloques
 * de presión y de eventos de la sesión, con el depósito tomado: más larga la sesión, más tiempo sin
 * poder guardar lo que llega. La clave es (raíz, sesión, cantidad de bloques de cada flujo): un
 * bloque recibido nunca cambia, así que con la misma cantidad los totales son los mismos. */
static struct {
    bool     vale;
    char     raiz[DEPOSITO_RUTA_MAX];
    uint16_t sesion;
    uint64_t n_pre, n_evt;
    uint32_t bloques, med, ok, ev, al;
    double   s;
} memo;
static uint32_t memo_aciertos = 0;

uint32_t informe_memo_aciertos(void) { return memo_aciertos; }

static void presion_y_eventos(deposito_t *d, esc_t *e)
{
    static bloque_t b;
    uint32_t bloques = 0, med = 0, ok = 0, ev = 0, al = 0;
    double s = 0;
    const uint64_t n_pre = intervalos_total(&d->recibidos[FLUJO_PRESION]), n_evt = intervalos_total(&d->recibidos[FLUJO_EVENTOS]);
    if (memo.vale && memo.sesion == d->sesion && memo.n_pre == n_pre && memo.n_evt == n_evt && strcmp(memo.raiz, d->raiz) == 0) {
        memo_aciertos++;
        esc(e, ",\"presion\":{\"bloques\":%u,\"s\":%.1f,\"mediciones\":%u,\"correctas\":%u}", (unsigned)memo.bloques, memo.s,
            (unsigned)memo.med, (unsigned)memo.ok);
        esc(e, ",\"eventos\":{\"n\":%u,\"alarmas\":%u}", (unsigned)memo.ev, (unsigned)memo.al);
        return;
    }
    bool completo = true;                            /* un error de lectura no se recuerda */
    const intervalos_t *p = &d->recibidos[FLUJO_PRESION];
    for (uint16_t i = 0; i < p->n; i++)
        for (uint32_t q = p->v[i].a; q <= p->v[i].b; q++) {
            if (deposito_leer(d, d->sesion, FLUJO_PRESION, q, &b) != DEP_OK) { completo = false; if (q == p->v[i].b) break; continue; }
            const cabecera_bloque_t *c = bloque_cabecera_c(&b);
            bloques++;
            if (c->fs_hz) s += c->n_items / (c->fs_hz / 10.0);
            if (q == p->v[i].b) break;                   /* evita desbordar si b = UINT32_MAX */
        }
    const intervalos_t *v = &d->recibidos[FLUJO_EVENTOS];
    for (uint16_t i = 0; i < v->n; i++)
        for (uint32_t q = v->v[i].a; q <= v->v[i].b; q++) {
            if (deposito_leer(d, d->sesion, FLUJO_EVENTOS, q, &b) == DEP_OK) {
                const cabecera_bloque_t *c = bloque_cabecera_c(&b);
                for (uint16_t k = 0; k < c->n_items; k++) {
                    const evento_t x = bloque_leer_evento(&b, k);
                    ev++;
                    if (x.tipo == EV_PRESION) { med++; if (x.p.presion.codigo == PRES_OK) ok++; }
                    if (x.tipo == EV_ALARMA && x.p.alarma.activa) al++;
                }
            } else completo = false;
            if (q == v->v[i].b) break;
        }
    esc(e, ",\"presion\":{\"bloques\":%u,\"s\":%.1f,\"mediciones\":%u,\"correctas\":%u}", (unsigned)bloques, s,
        (unsigned)med, (unsigned)ok);
    esc(e, ",\"eventos\":{\"n\":%u,\"alarmas\":%u}", (unsigned)ev, (unsigned)al);
    memo.vale = completo;
    if (completo) {
        strcpy(memo.raiz, d->raiz);
        memo.sesion = d->sesion;
        memo.n_pre = n_pre; memo.n_evt = n_evt;
        memo.bloques = bloques; memo.med = med; memo.ok = ok; memo.ev = ev; memo.al = al; memo.s = s;
    }
}

size_t informe_cobertura(deposito_t *d, char *out, size_t max)
{
    esc_t e = {out, 0, max, max > 0};
    if (!d->abierta) {
        esc(&e, "{\"sesion\":null}");
        return e.ok ? e.n : 0;
    }
    static uint16_t ses[32];
    const int ns = deposito_sesiones(d, ses, 32);
    esc(&e, "{\"sesion\":%u,\"sesiones\":[", (unsigned)d->sesion);
    for (int i = 0; i < ns; i++) esc(&e, "%s%u", i ? "," : "", (unsigned)ses[i]);
    esc(&e, "],\"flujos\":{");
    static const char *nombre[FLUJO_N] = {"ecg", "pre", "evt", "det"};
    for (int f = 0; f < FLUJO_N; f++) {
        const intervalos_t *r = &d->recibidos[f];
        esc(&e, "%s\"%s\":{\"n\":%llu,\"max\":%ld,\"recibidos\":", f ? "," : "", nombre[f],
            (unsigned long long)intervalos_total(r), r->n ? (long)r->v[r->n - 1].b : -1L);
        lista(&e, r);
        esc(&e, ",\"ausentes\":");
        lista(&e, &d->ausentes[f]);
        esc(&e, "}");
    }
    esc(&e, "}");
    tramos(d, &e);
    presion_y_eventos(d, &e);
    esc(&e, "}");
    return e.ok ? e.n : 0;
}

static uint64_t ausentes_hasta(const intervalos_t *a, long max)
{
    uint64_t t = 0;
    if (max < 0) return 0;
    for (uint16_t i = 0; i < a->n; i++) {
        if ((long)a->v[i].a > max) break;
        const uint32_t b = (long)a->v[i].b > max ? (uint32_t)max : a->v[i].b;
        t += (uint64_t)(b - a->v[i].a) + 1;
    }
    return t;
}

static size_t liviana(const deposito_t *d, char *out, size_t max, bool listas)
{
    esc_t e = {out, 0, max, max > 0};
    if (!d->abierta) { esc(&e, "{\"sesion\":null}"); return e.ok ? e.n : 0; }
    esc(&e, "{\"sesion\":%u,\"listas\":%s,\"flujos\":{", (unsigned)d->sesion, listas ? "true" : "false");
    static const char *nombre[FLUJO_N] = {"ecg", "pre", "evt", "det"};
    for (int f = 0; f < FLUJO_N; f++) {
        const intervalos_t *r = &d->recibidos[f];
        const uint64_t n = intervalos_total(r);
        const long mx = r->n ? (long)r->v[r->n - 1].b : -1L;
        const uint64_t aus = ausentes_hasta(&d->ausentes[f], mx);
        const uint64_t tot = mx >= 0 ? (uint64_t)mx + 1 : 0;
        const uint64_t faltan = tot > n + aus ? tot - n - aus : 0;
        esc(&e, "%s\"%s\":{\"n\":%llu,\"max\":%ld,\"aus\":%llu,\"faltan\":%llu", f ? "," : "", nombre[f],
            (unsigned long long)n, mx, (unsigned long long)aus, (unsigned long long)faltan);
        if (listas && f == FLUJO_ECG) {
            esc(&e, ",\"recibidos\":"); lista(&e, r);
            esc(&e, ",\"ausentes\":"); lista(&e, &d->ausentes[f]);
        }
        esc(&e, "}");
    }
    esc(&e, "}}");
    return e.ok ? e.n : 0;
}

size_t informe_cobertura_liviana(const deposito_t *d, char *out, size_t max)
{
    const size_t n = liviana(d, out, max, true);
    return n ? n : liviana(d, out, max, false);
}

size_t informe_ecg(deposito_t *d, uint32_t desde, uint16_t n, uint8_t *out, size_t max)
{
    static bloque_t b;
    size_t k = 0;
    if (!d->abierta) return 0;
    if (n > INFORME_ECG_MAX) n = INFORME_ECG_MAX;
    for (uint32_t s = desde; s < desde + n; s++) {
        if (!intervalos_contiene(&d->recibidos[FLUJO_ECG], s)) continue;
        if (deposito_leer(d, d->sesion, FLUJO_ECG, s, &b) != DEP_OK) continue;
        const size_t l = bloque_largo(&b);
        if (k + l > max) break;
        memcpy(out + k, b.datos, l);
        k += l;
    }
    return k;
}
