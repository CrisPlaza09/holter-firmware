/* intervalos.cpp — ver intervalos.h. */
#include "intervalos.h"
#include <string.h>

void intervalos_iniciar(intervalos_t *s) { memset(s, 0, sizeof(*s)); }

bool intervalos_agregar(intervalos_t *s, uint32_t a, uint32_t b)
{
    if (a > b) { uint32_t t = a; a = b; b = t; }
    /* primer intervalo que termina en a − 1 o después (puede tocarse o solaparse) */
    uint16_t i = 0;
    while (i < s->n && s->v[i].b != UINT32_MAX && s->v[i].b + 1 < a) i++;
    /* intervalos [i, j) que se tocan o se solapan con [a, b] */
    uint16_t j = i;
    while (j < s->n && (b == UINT32_MAX || s->v[j].a <= b + 1)) {
        if (s->v[j].a < a) a = s->v[j].a;
        if (s->v[j].b > b) b = s->v[j].b;
        j++;
    }
    if (j == i) {                                   /* no toca a nadie: insertar en i */
        if (s->n >= INTERVALOS_MAX) { s->rechazados++; return false; }
        memmove(&s->v[i + 1], &s->v[i], (size_t)(s->n - i) * sizeof(intervalo_t));
        s->v[i].a = a; s->v[i].b = b;
        s->n++;
        return true;
    }
    s->v[i].a = a; s->v[i].b = b;                   /* fusionar [i, j) en i */
    memmove(&s->v[i + 1], &s->v[j], (size_t)(s->n - j) * sizeof(intervalo_t));
    s->n = (uint16_t)(s->n - (j - i - 1));
    return true;
}

bool intervalos_contiene(const intervalos_t *s, uint32_t x)
{
    for (uint16_t i = 0; i < s->n; i++) {
        if (x < s->v[i].a) return false;
        if (x <= s->v[i].b) return true;
    }
    return false;
}

uint64_t intervalos_total(const intervalos_t *s)
{
    uint64_t t = 0;
    for (uint16_t i = 0; i < s->n; i++) t += (uint64_t)(s->v[i].b - s->v[i].a) + 1;
    return t;
}

bool intervalos_hay_marca(const intervalos_t *s, uint32_t base) { return intervalos_contiene(s, base); }

uint32_t intervalos_marca(const intervalos_t *s, uint32_t base)
{
    for (uint16_t i = 0; i < s->n; i++)
        if (base >= s->v[i].a && base <= s->v[i].b) return s->v[i].b;
    return base - 1;
}

uint16_t intervalos_faltantes(const intervalos_t *s, uint32_t desde, uint32_t hasta, intervalo_t *out, uint16_t max)
{
    uint16_t k = 0;
    if (desde > hasta) return 0;
    uint32_t x = desde;
    bool fin = false;
    for (uint16_t i = 0; i < s->n && !fin && k < max; i++) {
        if (s->v[i].b < x) continue;
        if (s->v[i].a > hasta) break;
        if (s->v[i].a > x) { out[k].a = x; out[k].b = s->v[i].a - 1; k++; }
        if (s->v[i].b >= hasta) fin = true; else x = s->v[i].b + 1;
    }
    if (!fin && k < max && x <= hasta) {
        /* ¿quedó cubierto por el último? */
        if (!intervalos_contiene(s, x)) { out[k].a = x; out[k].b = hasta; k++; }
    }
    return k;
}

bool intervalos_unir(const intervalos_t *x, const intervalos_t *y, intervalos_t *out)
{
    intervalos_t r = *x;
    bool ok = true;
    for (uint16_t i = 0; i < y->n; i++) ok = intervalos_agregar(&r, y->v[i].a, y->v[i].b) && ok;
    *out = r;
    return ok;
}
