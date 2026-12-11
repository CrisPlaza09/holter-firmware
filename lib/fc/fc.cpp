/* fc.cpp — Estimador de frecuencia cardíaca a partir de los instantes R. Ver fc.h.
 *
 * Tres capas:
 *   1. Memoria   : los últimos FC_MAX_R instantes R en un buffer circular.
 *   2. Filtro    : de los R de los últimos 10 s se calculan los RR; un RR es válido si
 *                  está en [FC_RR_MIN, FC_RR_MAX] y a ≤ 20 % de la mediana de la ventana.
 *   3. Estimación: FC = 60·fs / promedio de los RR válidos; inválida si hay menos de
 *                  FC_MIN_RR_VALIDOS o si el último R es de hace más de 3 s. */
#include "fc.h"
#include <string.h>

#define FC_VENTANA_MUESTRAS      ((uint32_t)FC_VENTANA_S * FC_FS_HZ)       /* 2500 */
#define FC_VENTANA_MAX_MUESTRAS  ((uint32_t)FC_VENTANA_MAX_S * FC_FS_HZ)   /* 3750 */

/* ---------------------------------------------------------------------------
 * Utilidades
 * ------------------------------------------------------------------------- */

/* Ordena v[0..n-1] de menor a mayor (inserción: simple y rápida para n ≤ 23). */
static void ordenar(uint32_t *v, int n)
{
    for (int i = 1; i < n; i++) {
        uint32_t x = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > x) {
            v[j + 1] = v[j];
            j--;
        }
        v[j + 1] = x;
    }
}

/* Mediana de v[0..n-1] (n ≥ 1). Trabaja sobre una copia: el llamador conserva
 * sus RR en orden cronológico. Con n par, promedio de los dos centrales. */
static float mediana(const uint32_t *v, int n)
{
    uint32_t c[FC_MAX_R];
    memcpy(c, v, (size_t)n * sizeof(uint32_t));
    ordenar(c, n);
    if (n % 2) return (float)c[n / 2];
    return 0.5f * ((float)c[n / 2 - 1] + (float)c[n / 2]);
}

/* Copia en t[] los R de la ventana, del más antiguo al más nuevo, y devuelve
 * cuántos copió. La ventana es [n_ahora − 10 s, n_ahora]; si ahí hay menos de
 * FC_MIN_R_VENTANA R, se extiende hacia atrás (hasta 15 s) para reunirlos. A
 * frecuencias ≥ 30 lpm siempre hay 5 R en 10 s, así que el resultado no cambia. */
static int r_en_ventana(const fc_estado_t *st, uint32_t n_ahora, uint32_t *t)
{
    /* cabeza apunta al próximo espacio a escribir: el más antiguo está
     * `cuenta` posiciones antes (módulo FC_MAX_R). */
    int idx = (st->cabeza + FC_MAX_R - st->cuenta) % FC_MAX_R;
    int m = 0;
    for (int i = 0; i < st->cuenta; i++) {
        uint32_t r = st->r[idx];
        if (r <= n_ahora && n_ahora - r <= FC_VENTANA_MAX_MUESTRAS) t[m++] = r;
        idx = (idx + 1) % FC_MAX_R;
    }
    /* Quitar los más antiguos que están fuera de los 10 s, mientras sobren R */
    int ini = 0;
    while (m - ini > FC_MIN_R_VENTANA && n_ahora - t[ini] > FC_VENTANA_MUESTRAS) ini++;
    if (ini > 0) memmove(t, t + ini, (size_t)(m - ini) * sizeof(uint32_t));
    return m - ini;
}

/* ---------------------------------------------------------------------------
 * API
 * ------------------------------------------------------------------------- */

void fc_iniciar(fc_estado_t *st)
{
    memset(st, 0, sizeof(*st));
}

void fc_agregar_latido(fc_estado_t *st, uint32_t n_r)
{
    /* Los R deben llegar en orden creciente. Un R repetido o anterior al último
     * (p. ej. una decisión reimpresa) se ignora: produciría un RR ≤ 0. */
    if (st->cuenta > 0) {
        uint32_t ultimo = st->r[(st->cabeza + FC_MAX_R - 1) % FC_MAX_R];
        if (n_r <= ultimo) return;
    }
    st->r[st->cabeza] = n_r;
    st->cabeza = (uint8_t)((st->cabeza + 1) % FC_MAX_R);
    if (st->cuenta < FC_MAX_R) st->cuenta++;      /* lleno: el nuevo pisó al más antiguo */
}

fc_resultado_t fc_calcular(const fc_estado_t *st, uint32_t n_ahora)
{
    fc_resultado_t res;
    memset(&res, 0, sizeof(res));                 /* valida = false, fc_lpm = 0 */

    /* 1. R de los últimos 10 s, en orden cronológico */
    uint32_t t[FC_MAX_R];
    int m = r_en_ventana(st, n_ahora, t);

    /* 2. Inválida de inmediato: muy pocos R, o el último es demasiado antiguo */
    if (m < 2) return res;
    if (n_ahora - t[m - 1] > FC_SIN_LATIDO_MAX) return res;

    /* 3. RR y su mediana */
    uint32_t rr[FC_MAX_R - 1];
    int k = m - 1;
    for (int i = 0; i < k; i++) rr[i] = t[i + 1] - t[i];
    float med = mediana(rr, k);

    /* 4. Validación de cada RR y promedio de los válidos */
    uint32_t suma = 0;
    for (int i = 0; i < k; i++) {
        float d = (float)rr[i] - med;
        if (d < 0) d = -d;
        bool en_rango = rr[i] >= FC_RR_MIN && rr[i] <= FC_RR_MAX;
        if (en_rango && d <= FC_TOLERANCIA * med) {
            suma += rr[i];
            res.n_rr_validos++;
        } else {
            res.n_rr_rechazados++;
        }
    }
    if (res.n_rr_validos < FC_MIN_RR_VALIDOS) return res;

    float rr_prom = (float)suma / (float)res.n_rr_validos;
    res.fc_lpm = 60.0f * FC_FS_HZ / rr_prom;
    res.valida = true;
    return res;
}
