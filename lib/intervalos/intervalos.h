#pragma once
/* intervalos.h — Conjunto de números de secuencia como intervalos cerrados disjuntos y
 * ordenados (V10, fase 1 de la comunicación). Módulo puro, sin memoria dinámica.
 *
 * Lo usa lib/deposito para saber qué bloques tiene el nodo cuidador de cada flujo. De ahí sale
 * la MARCA DE AGUA: el mayor m tal que todo seq en [base, m] está en el conjunto. Al reconectar,
 * el cuidador pide desde m + 1 (OP_PEDIR_DESDE, fase 2).
 *
 *   {[0,29], [45,60]}   marca(0) = 29   faltantes entre 0 y 60: [30,44]
 *
 * Al agregar se fusionan los intervalos que se tocan ([0,29] + [30,30] = [0,30]). Si se llena
 * (INTERVALOS_MAX trozos) el agregado se RECHAZA y se cuenta: el bloque ya quedó escrito, pero
 * el cuidador no lo sabe y lo volverá a pedir (escribir dos veces el mismo seq no hace daño). Un
 * conjunto lleno nunca afirma tener algo que no tiene. */
#include <stdint.h>
#include <stdbool.h>

#define INTERVALOS_MAX 128           /* V11.3: era 64 (se llenaba con muchos reinicios en una sesión) */

typedef struct { uint32_t a, b; } intervalo_t;   /* [a, b], a ≤ b */

typedef struct {
    intervalo_t v[INTERVALOS_MAX];
    uint16_t    n;
    uint32_t    rechazados;           /* agregados que no cupieron */
} intervalos_t;

void intervalos_iniciar(intervalos_t *s);

/* Agrega [a, b] (a ≤ b). false si no cupo (ver arriba). */
bool intervalos_agregar(intervalos_t *s, uint32_t a, uint32_t b);

bool intervalos_contiene(const intervalos_t *s, uint32_t x);

/* Cantidad de seq en el conjunto */
uint64_t intervalos_total(const intervalos_t *s);

/* Marca de agua desde `base`: el mayor m con [base, m] ⊆ s. Si base no está, devuelve base − 1
 * (con base = 0: UINT32_MAX, que significa "nada"; usar intervalos_hay_marca). */
uint32_t intervalos_marca(const intervalos_t *s, uint32_t base);
bool     intervalos_hay_marca(const intervalos_t *s, uint32_t base);

/* Faltantes en [desde, hasta]: escribe hasta `max` intervalos en `out` y devuelve cuántos. */
uint16_t intervalos_faltantes(const intervalos_t *s, uint32_t desde, uint32_t hasta, intervalo_t *out, uint16_t max);

/* Unión de dos conjuntos en `out` (puede ser uno de los dos). false si no cupo. */
bool intervalos_unir(const intervalos_t *x, const intervalos_t *y, intervalos_t *out);
