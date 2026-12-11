/* osc.cpp — Estimación oscilométrica de la presión arterial. Ver osc.h y docs/OSCILOMETRIA.md.
 * Una función estática por etapa; osc_analizar() solo las encadena. */
#include "osc.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <complex>

typedef std::complex<double> cplx;

/* =========================================================================
 * Diseño de los filtros (transformación bilineal, como scipy.signal.butter)
 *
 * scipy trabaja con la frecuencia normalizada Wn = f / (fs/2) y fs_n = 2:
 *   pre-distorsión  ω = 2·fs_n·tan(π·Wn / fs_n) = 4·tan(π·f / fs)
 *   bilineal        z = (2·fs_n + s) / (2·fs_n − s) = (4 + s) / (4 − s)
 * Prototipo analógico de orden 2: polos p = e^{±j3π/4} = (−1 ± j)/√2, ganancia 1.
 * ========================================================================= */

static const double PI = 3.14159265358979323846;

/* Biquad con polos z_p, z_p* y ceros dobles en z = cero (±1), sin ganancia. */
static osc_biquad_t biquad_de_polo(cplx zp, double cero)
{
    osc_biquad_t s;
    s.b0 = 1.0;
    s.b1 = -2.0 * cero;
    s.b2 = 1.0;
    s.a1 = -2.0 * zp.real();
    s.a2 = std::norm(zp);
    return s;
}

void osc_butter_pasabajos(float fc, float fs, osc_biquad_t *s)
{
    const double w = 4.0 * tan(PI * (double)fc / (double)fs);
    const cplx p = cplx(-1.0, 1.0) / sqrt(2.0) * w;          /* polo analógico (y su conjugado) */
    const cplx zp = (4.0 + p) / (4.0 - p);
    /* k = ω² · 1 / ((4 − p)(4 − p*)) : la ganancia de los dos ceros en −1 */
    const double k = w * w / std::norm(4.0 - p);
    *s = biquad_de_polo(zp, -1.0);
    s->b0 *= k; s->b1 *= k; s->b2 *= k;
}

void osc_butter_pasabanda(float f1, float f2, float fs, osc_biquad_t s[2])
{
    const double wl = 4.0 * tan(PI * (double)f1 / (double)fs);
    const double wh = 4.0 * tan(PI * (double)f2 / (double)fs);
    const double bw = wh - wl, w0 = sqrt(wl * wh);
    /* Pasa-bajos → pasa-banda: cada polo p del prototipo da p·bw/2 ± √((p·bw/2)² − w0²). */
    const cplx pl = cplx(-1.0, 1.0) / sqrt(2.0) * (bw / 2.0);
    const cplx d = std::sqrt(pl * pl - w0 * w0);
    cplx pa[2] = {pl + d, pl - d};                            /* + sus conjugados */
    cplx zp[2];
    for (int i = 0; i < 2; i++) zp[i] = (4.0 + pa[i]) / (4.0 - pa[i]);
    /* scipy (zpk2sos, pairing 'nearest') deja al final la sección con los polos más cercanos
     * al círculo unitario (los de baja frecuencia) y le asigna los ceros más cercanos: z = +1. */
    if (std::abs(zp[0]) > std::abs(zp[1])) { cplx t = zp[0]; zp[0] = zp[1]; zp[1] = t;
                                             t = pa[0]; pa[0] = pa[1]; pa[1] = t; }
    /* Ganancia: k = bw² · 4² / Π(4 − p) sobre los 4 polos (2 ceros analógicos en s = 0). */
    const double k = bw * bw * 16.0 / (std::norm(4.0 - pa[0]) * std::norm(4.0 - pa[1]));
    s[0] = biquad_de_polo(zp[0], -1.0);
    s[1] = biquad_de_polo(zp[1], +1.0);
    s[0].b0 *= k; s[0].b1 *= k; s[0].b2 *= k;
}

/* =========================================================================
 * Filtrado de fase cero (como scipy.signal.filtfilt con padtype='odd')
 *
 * ext = [2x₀ − x[pad..1], x, 2x_{n−1} − x[n−2..n−1−pad]]
 * y  = filtro(ext) con estado inicial de régimen permanente para la entrada constante ext[0]
 * y  = filtro(y invertida) con estado de régimen para y_ext[último]; se descartan los bordes.
 * Se hace en el lugar: solo se guardan las pad + 1 últimas muestras originales y las salidas
 * de la extensión derecha, para no necesitar un buffer de n + 2·pad.
 * ========================================================================= */

#define MAX_SEC 2

typedef struct { double z1, z2; } estado_t;

/* Estado de régimen permanente de la cascada para una entrada constante v (forma DF2T). */
static void regimen(const osc_biquad_t *s, int n_sec, double v, estado_t *e)
{
    double u = v;
    for (int k = 0; k < n_sec; k++) {
        const double g = (s[k].b0 + s[k].b1 + s[k].b2) / (1.0 + s[k].a1 + s[k].a2);
        const double y = g * u;
        e[k].z1 = y - s[k].b0 * u;
        e[k].z2 = s[k].b2 * u - s[k].a2 * y;
        u = y;
    }
}

static double paso(const osc_biquad_t *s, int n_sec, estado_t *e, double x)
{
    for (int k = 0; k < n_sec; k++) {
        const double y = s[k].b0 * x + e[k].z1;
        e[k].z1 = s[k].b1 * x - s[k].a1 * y + e[k].z2;
        e[k].z2 = s[k].b2 * x - s[k].a2 * y;
        x = y;
    }
    return x;
}

bool osc_filtfilt(const osc_biquad_t *s, int n_sec, float *x, uint16_t n)
{
    const int pad = 3 * (2 * n_sec + 1);
    if (n_sec < 1 || n_sec > MAX_SEC || pad > OSC_PAD_MAX || n <= pad) return false;

    double cola[OSC_PAD_MAX + 1];              /* x[n−1−pad .. n−1] originales */
    double yder[OSC_PAD_MAX];                  /* salida hacia adelante de la extensión derecha */
    for (int i = 0; i <= pad; i++) cola[i] = x[n - 1 - pad + i];
    const double x0 = x[0], xn = x[n - 1];

    /* Hacia adelante */
    estado_t e[MAX_SEC];
    regimen(s, n_sec, 2.0 * x0 - x[pad], e);
    for (int i = 0; i < pad; i++) paso(s, n_sec, e, 2.0 * x0 - x[pad - i]);
    for (int i = 0; i < n; i++) x[i] = (float)paso(s, n_sec, e, x[i]);
    for (int j = 0; j < pad; j++) yder[j] = paso(s, n_sec, e, 2.0 * xn - cola[pad - 1 - j]);

    /* Hacia atrás */
    regimen(s, n_sec, yder[pad - 1], e);
    for (int j = pad - 1; j >= 0; j--) paso(s, n_sec, e, yder[j]);
    for (int i = n - 1; i >= 0; i--) x[i] = (float)paso(s, n_sec, e, x[i]);
    return true;
}

/* =========================================================================
 * Utilidades
 * ========================================================================= */

/* Mediana de v[0..k−1] (k impar ≤ 5), sin modificar v. */
static float mediana_corta(const float *v, int k)
{
    float c[5];
    for (int i = 0; i < k; i++) {
        float x = v[i];
        int j = i - 1;
        while (j >= 0 && c[j] > x) { c[j + 1] = c[j]; j--; }
        c[j + 1] = x;
    }
    return c[k / 2];
}

/* Mediana móvil de ventana k (impar) con los bordes replicados: x[−1] = x[0], etc. */
static void mediana_movil(const float *x, float *y, int n, int k)
{
    const int h = k / 2;
    float v[5];
    for (int i = 0; i < n; i++) {
        for (int j = -h; j <= h; j++) {
            int m = i + j;
            if (m < 0) m = 0;
            if (m > n - 1) m = n - 1;
            v[j + h] = x[m];
        }
        y[i] = mediana_corta(v, k);
    }
}

/* Media móvil de 3 con los bordes replicados. */
static void media_movil_3(const float *x, float *y, int n)
{
    for (int i = 0; i < n; i++) {
        const float a = x[i > 0 ? i - 1 : 0], b = x[i], c = x[i < n - 1 ? i + 1 : n - 1];
        y[i] = (a + b + c) / 3.0f;
    }
}

/* Mediana de v[0..n−1] (n ≥ 1) ordenando v en el lugar. Con n par, promedio de los centrales. */
static float mediana_en_lugar(float *v, int n)
{
    for (int i = 1; i < n; i++) {
        float x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
        v[j + 1] = x;
    }
    return (n % 2) ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

/* =========================================================================
 * Etapa [3]: latidos
 * ========================================================================= */

/* Máximos locales de o, como scipy.signal.find_peaks: x[i−1] < x[i] > x[i+1]; en una meseta
 * se toma su punto medio. Devuelve cuántos encontró, o −1 si no caben. */
static int maximos_locales(const float *o, int n, uint16_t *pico)
{
    int m = 0, i = 1;
    while (i < n - 1) {
        if (o[i - 1] < o[i]) {
            int ad = i + 1;
            while (ad < n - 1 && o[ad] == o[i]) ad++;
            if (o[ad] < o[i]) {
                if (m >= OSC_MAX_PICOS) return -1;
                pico[m++] = (uint16_t)((i + ad - 1) / 2);
                i = ad;
            }
        }
        i++;
    }
    return m;
}

/* Elimina picos a menos de `dist` muestras de uno más alto (find_peaks(distance=dist)):
 * se recorren de mayor a menor altura y cada pico conservado borra a sus vecinos cercanos. */
static int filtrar_distancia(const float *o, uint16_t *pico, int m, int dist,
                             uint16_t *orden, uint8_t *conservar)
{
    for (int i = 0; i < m; i++) { orden[i] = (uint16_t)i; conservar[i] = 1; }
    for (int i = 1; i < m; i++) {                         /* orden por altura, estable */
        uint16_t x = orden[i];
        int j = i - 1;
        while (j >= 0 && o[pico[orden[j]]] > o[pico[x]]) { orden[j + 1] = orden[j]; j--; }
        orden[j + 1] = x;
    }
    for (int i = m - 1; i >= 0; i--) {
        const int j = orden[i];
        if (!conservar[j]) continue;
        for (int k = j - 1; k >= 0 && pico[j] - pico[k] < dist; k--) conservar[k] = 0;
        for (int k = j + 1; k < m && pico[k] - pico[j] < dist; k++) conservar[k] = 0;
    }
    int q = 0;
    for (int i = 0; i < m; i++) if (conservar[i]) pico[q++] = pico[i];
    return q;
}

/* Subida de cada pico desde el mínimo que lo precede (desde el pico anterior; desde la
 * muestra 0 para el primero). */
static void subidas(const float *o, const uint16_t *pico, int m, float *s)
{
    for (int k = 0; k < m; k++) {
        const int a = k > 0 ? pico[k - 1] : 0, b = pico[k];
        float mn = o[a];
        for (int i = a + 1; i <= b; i++) if (o[i] < mn) mn = o[i];
        s[k] = o[b] - mn;
    }
}

/* Quita, de a uno y empezando por el más débil, los picos cuya subida es menor que
 * OSC_PICO_REL_MIN veces la de AMBOS vecinos (la menor de las dos). Son ruido en la cola
 * diastólica: con FC baja queda más de OSC_DIST_MIN_S de cola casi plana entre latidos y el
 * ruido forma máximos locales. Con "ambos" (y no "alguno") un artefacto grande no arrastra a
 * los latidos normales que lo rodean: con "alguno" se eliminaban en cadena (brazo1). */
static int podar_debiles(const float *o, uint16_t *pico, int m, float *s)
{
    while (m >= 3) {
        subidas(o, pico, m, s);
        int peor = -1;
        float rel_peor = OSC_PICO_REL_MIN;
        for (int k = 0; k < m; k++) {
            float vec;
            if (k == 0) vec = s[1];
            else if (k == m - 1) vec = s[k - 1];
            else vec = s[k - 1] < s[k + 1] ? s[k - 1] : s[k + 1];
            if (vec > 0.0f && s[k] < rel_peor * vec) { peor = k; rel_peor = s[k] / vec; }
        }
        if (peor < 0) break;
        for (int k = peor; k < m - 1; k++) pico[k] = pico[k + 1];
        m--;
    }
    return m;
}

/* Un latido por par de picos consecutivos: A = o[b] − mín(o[a..b]), P = P_c[b].
 * Deja los latidos en w->latido_idx/P/A/rr y devuelve cuántos son, o −1 si no caben. */
static int etapa_latidos(const float *pc, const float *o, int n, float fs, osc_trabajo_t *w)
{
    int m = maximos_locales(o, n, w->pico);
    if (m < 0) return -1;
    int dist = (int)(OSC_DIST_MIN_S * fs);
    if (dist < 1) dist = 1;
    m = filtrar_distancia(o, w->pico, m, dist, w->orden, w->conservar);
    m = podar_debiles(o, w->pico, m, w->subida);
    int L = 0;
    for (int k = 1; k < m; k++) {
        if (L >= OSC_MAX_LATIDOS) return -1;
        const int a = w->pico[k - 1], b = w->pico[k];
        float mn = o[a];
        for (int i = a + 1; i <= b; i++) if (o[i] < mn) mn = o[i];
        w->latido_idx[L] = (uint16_t)b;
        w->P[L] = pc[b];
        w->A[L] = o[b] - mn;
        w->rr[L] = (float)(b - a);                   /* en muestras: entero exacto */
        L++;
    }
    return L;
}

/* [4] Ordena los latidos por presión ascendente (inserción estable). */
static void etapa_ordenar(osc_trabajo_t *w, int L)
{
    for (int i = 1; i < L; i++) {
        const uint16_t xi = w->latido_idx[i];
        const float xp = w->P[i], xa = w->A[i], xr = w->rr[i];
        int j = i - 1;
        while (j >= 0 && w->P[j] > xp) {
            w->latido_idx[j + 1] = w->latido_idx[j];
            w->P[j + 1] = w->P[j]; w->A[j + 1] = w->A[j]; w->rr[j + 1] = w->rr[j];
            j--;
        }
        w->latido_idx[j + 1] = xi; w->P[j + 1] = xp; w->A[j + 1] = xa; w->rr[j + 1] = xr;
    }
}

/* Mediana de los 4 latidos más cercanos a i (2 a cada lado; en los bordes, los 4 primeros o
 * los 4 últimos), SIN incluir a i. Requiere L ≥ 5. Con una ventana que incluye al propio
 * latido y bordes replicados, un artefacto en el último latido se repetía 3 veces en su
 * propia ventana y se volvía su propia referencia. */
static void mediana_vecinos(const float *x, float *y, int L)
{
    for (int i = 0; i < L; i++) {
        int s = i - 2;
        if (s < 0) s = 0;
        if (s > L - 5) s = L - 5;
        float v[4];
        int m = 0;
        for (int j = s; j < s + 5; j++) if (j != i) v[m++] = x[j];
        y[i] = mediana_en_lugar(v, 4);
    }
}

/* [5] Rechazo de atípicos: un artefacto (movimiento, golpe al tubo) produce una oscilación
 * mucho mayor que las vecinas. Compacta los válidos al inicio y devuelve cuántos quedan. */
static int etapa_rechazo(osc_trabajo_t *w, int L, float rechazo_rel)
{
    mediana_vecinos(w->A, w->tmp, L);
    for (int i = 0; i < L; i++) {
        float ref = w->tmp[i] > 1e-6f ? w->tmp[i] : 1e-6f;
        w->A_det[i] = w->A[i];
        w->valido[i] = w->A[i] < rechazo_rel * ref;
    }
    int q = 0;
    for (int i = 0; i < L; i++) {
        if (!w->valido[i]) continue;
        w->latido_idx[q] = w->latido_idx[i];
        w->P[q] = w->P[i]; w->A[q] = w->A[i]; w->rr[q] = w->rr[i];
        q++;
    }
    return q;
}

/* 60 / promedio de los intervalos a ≤ 20 % de la mediana. A 11,5 Hz cada intervalo está
 * cuantizado a 87 ms (≈ ±4 lpm a 75 lpm): la mediana sola salta entre dos valores; el
 * promedio de los intervalos aceptados no (mismo argumento que en lib/fc). rr va en
 * muestras (enteros) y la condición se evalúa como 5·|rr − m| ≤ m, exacta en float y en
 * double: así el C y el Python aceptan exactamente los mismos intervalos. */
static float pulso(const float *rr, float *tmp, int n, float fs)
{
    for (int i = 0; i < n; i++) tmp[i] = rr[i];
    const float m = mediana_en_lugar(tmp, n);
    float s = 0.0f;
    int c = 0;
    for (int i = 0; i < n; i++)
        if (5.0f * fabsf(rr[i] - m) <= m) { s += rr[i]; c++; }
    return c ? 60.0f * fs * (float)c / s : NAN;
}

/* [7] Cruce de la envolvente con `nivel` caminando desde `desde` en la dirección `dir`
 * (+1 hacia presiones altas, −1 hacia bajas). NAN si no cruza. */
static float cruce(const float *P, const float *As, int n, float nivel, int desde, int dir)
{
    int prev = desde;
    for (int i = desde + dir; i >= 0 && i < n; i += dir) {
        if (As[i] < nivel)
            return P[prev] + (nivel - As[prev]) * (P[i] - P[prev]) / (As[i] - As[prev]);
        prev = i;
    }
    return NAN;
}

/* =========================================================================
 * API
 * ========================================================================= */

/* Razones características (calibración contra monitor comercial). Se pueden fijar al compilar,
 * -D OSC_R_S=… -D OSC_R_D=… (V7.2).
 * Decisión del 13-11-2026 (V8, docs/CONTINUAR_V7_2.md §3.2): se MANTIENEN 0,50 / 0,70. Con los 4 pares
 * válidos contra el Braun, las razones ideales son R_s* = 0,60 ± 0,16 (IC 95 % de la media 0,34–0,86) y
 * R_d* = 0,60 ± 0,11 (0,43–0,78): las dos vigentes caen dentro (t = +1,27, p = 0,29; t = −1,78,
 * p = 0,17), y ajustarlas no mejora el error fuera de muestra. Reanalizar con cada par nuevo:
 *   python tools/analizar_calibracion.py mediciones/calibracion  (regla de decisión en §3.4). */
#ifndef OSC_R_S
#define OSC_R_S 0.50f
#endif
#ifndef OSC_R_D
#define OSC_R_D 0.70f
#endif

osc_config_t osc_config_defecto(void)
{
    osc_config_t c;
    c.r_s = OSC_R_S;
    c.r_d = OSC_R_D;
    c.rechazo_rel = 2.0f;
    c.max_rechazados = 0.15f;
    c.max_irregularidad = 0.12f;
    c.a_min_mmhg = 0.15f;
    c.min_latidos = 6;
    c.min_flanco = 4;
    c.tasa_min = 1.0f;
    c.tasa_max = 6.0f;
    return c;
}

osc_codigo_t osc_analizar(float *p, float *o, uint16_t n, float fs, const osc_config_t *cfg,
                          osc_trabajo_t *w, osc_resultado_t *r)
{
    memset(r, 0, sizeof(*r));
    r->pam = r->pas = r->pad = NAN;
    r->a_max = r->pulso_lpm = r->tasa_mmhg_s = r->irregularidad = NAN;

    if (!(fs > 2.1f * OSC_BANDA_ALTA_HZ) || n <= OSC_PAD_MAX) {
        r->codigo = OSC_ERR_PARAMETROS;
        return OSC_ERR_PARAMETROS;
    }

    /* [1] y [2] */
    osc_biquad_t lp, bp[2];
    osc_butter_pasabajos(OSC_FC_PRESION_HZ, fs, &lp);
    osc_butter_pasabanda(OSC_BANDA_BAJA_HZ, OSC_BANDA_ALTA_HZ, fs, bp);
    memcpy(o, p, (size_t)n * sizeof(float));
    osc_filtfilt(bp, 2, o, n);
    osc_filtfilt(&lp, 1, p, n);

    /* [3] */
    const int L = etapa_latidos(p, o, n, fs, w);
    if (L < 0) {
        r->codigo = OSC_ERR_DEMASIADOS_PICOS;
        return OSC_ERR_DEMASIADOS_PICOS;
    }
    r->n_latidos = (uint16_t)L;
    if (L < cfg->min_latidos) {
        r->codigo = OSC_ERR_POCOS_LATIDOS;
        return OSC_ERR_POCOS_LATIDOS;
    }

    /* [4] y [5] */
    etapa_ordenar(w, L);
    const int V = etapa_rechazo(w, L, cfg->rechazo_rel);
    r->n_rechazados = (uint16_t)(L - V);
    r->n_validos = (uint16_t)V;
    if (V < 3) {                         /* sin envolvente posible; con L ≥ 6 casi imposible */
        r->codigo = OSC_ERR_MOVIMIENTO;
        return OSC_ERR_MOVIMIENTO;
    }

    /* [6] envolvente */
    mediana_movil(w->A, w->tmp, V, 3);
    media_movil_3(w->tmp, w->As, V);

    /* [7] */
    int imax = 0;
    for (int i = 1; i < V; i++) if (w->As[i] > w->As[imax]) imax = i;
    const float amax = w->As[imax];
    r->a_max = amax;
    r->pam = w->P[imax];
    r->flanco_bajo = (uint16_t)imax;
    r->flanco_alto = (uint16_t)(V - 1 - imax);
    r->pulso_lpm = pulso(w->rr, w->tmp, V, fs);
    float suma2 = 0.0f;
    for (int i = 0; i < V; i++) {
        const float e = w->A[i] - w->As[i];
        suma2 += e * e;
    }
    r->irregularidad = sqrtf(suma2 / (float)V) / amax;
    const int di = abs((int)w->latido_idx[V - 1] - (int)w->latido_idx[0]);
    if (di > 0) r->tasa_mmhg_s = (w->P[V - 1] - w->P[0]) / (float)di * fs;
    r->pas = cruce(w->P, w->As, V, cfg->r_s * amax, imax, +1);
    r->pad = cruce(w->P, w->As, V, cfg->r_d * amax, imax, -1);

    if (r->tasa_mmhg_s > cfg->tasa_max) r->avisos |= OSC_AVISO_TASA_ALTA;
    if (r->tasa_mmhg_s < cfg->tasa_min) r->avisos |= OSC_AVISO_TASA_BAJA;

    /* Se calcula todo antes de decidir, para que el resultado sirva para diagnosticar.
     * Orden: primero lo que invalida la envolvente entera, después lo que falta de ella. */
    osc_codigo_t c = OSC_OK;
    if ((float)(L - V) > cfg->max_rechazados * (float)L)              c = OSC_ERR_MOVIMIENTO;
    else if (amax < cfg->a_min_mmhg)                                  c = OSC_ERR_AMPLITUD_BAJA;
    else if (r->irregularidad > cfg->max_irregularidad)               c = OSC_ERR_MOVIMIENTO;
    else if (imax < cfg->min_flanco || V - 1 - imax < cfg->min_flanco) c = OSC_ERR_SIN_MAXIMO;
    else if (isnan(r->pas))                                           c = OSC_ERR_SIN_CRUCE_PAS;
    else if (isnan(r->pad))                                           c = OSC_ERR_SIN_CRUCE_PAD;
    r->codigo = (uint8_t)c;
    return c;
}

void osc_buscar_desinflado(const float *p, uint32_t n, float fs, float asentamiento_s,
                           float p_fin, uint32_t *i0, uint32_t *i1)
{
    uint32_t imax = 0;
    for (uint32_t i = 1; i < n; i++) if (p[i] > p[imax]) imax = i;
    uint32_t a = imax + (uint32_t)(asentamiento_s * fs);
    if (a > n) a = n;
    uint32_t b = a;
    while (b < n && p[b] >= p_fin) b++;
    *i0 = a;
    *i1 = b;
}

static uint16_t x10(float v)
{
    if (isnan(v) || v <= 0.0f) return 0;
    const float y = v * 10.0f + 0.5f;
    return y >= 65535.0f ? 65535 : (uint16_t)y;
}

void osc_a_resultado_presion(const osc_resultado_t *r, float fc_lpm, resultado_presion_t *out)
{
    out->sis_x10 = x10(r->pas);
    out->dia_x10 = x10(r->pad);
    out->med_x10 = x10(r->pam);
    out->fc_x10 = x10(fc_lpm > 0.0f ? fc_lpm : r->pulso_lpm);
    out->n_oscilaciones = r->n_validos > 255 ? 255 : (uint8_t)r->n_validos;
    switch (r->codigo) {
        case OSC_OK:             out->codigo = PRES_OK; break;
        case OSC_ERR_MOVIMIENTO: out->codigo = PRES_ERR_MOVIMIENTO; break;
        default:                 out->codigo = PRES_ERR_SIN_OSCILACIONES; break;
    }
    if (r->codigo != OSC_OK) out->sis_x10 = out->dia_x10 = out->med_x10 = 0;
}

const char *osc_codigo_nombre(uint8_t codigo)
{
    switch (codigo) {
        case OSC_OK:                   return "ok";
        case OSC_ERR_PARAMETROS:       return "parametros";
        case OSC_ERR_DEMASIADOS_PICOS: return "demasiados_picos";
        case OSC_ERR_POCOS_LATIDOS:    return "pocos_latidos";
        case OSC_ERR_MOVIMIENTO:       return "movimiento";
        case OSC_ERR_AMPLITUD_BAJA:    return "amplitud_baja";
        case OSC_ERR_SIN_MAXIMO:       return "sin_maximo";
        case OSC_ERR_SIN_CRUCE_PAS:    return "sin_cruce_pas";
        case OSC_ERR_SIN_CRUCE_PAD:    return "sin_cruce_pad";
        default:                       return "?";
    }
}
