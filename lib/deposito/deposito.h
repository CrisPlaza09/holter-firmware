#pragma once
/* deposito.h — Almacenamiento del nodo cuidador en su microSD (V10, fase 1). Módulo puro: usa
 * el sistema de archivos estándar de C (en la ESP32 la librería SD monta la tarjeta en "/sd").
 *
 * Mismo formato que lib/almacen de la portátil (una carpeta por sesión, un archivo por flujo y
 * por hora, casillas de tamaño fijo: archivo = seq / 3600, posición = (seq % 3600) · casilla),
 * así que tools/revisar_sesion.py y tools/leer_bloques.py sirven para las dos tarjetas y se
 * puede comparar bloque a bloque. La diferencia con almacen:
 *
 *   - Se escribe POR POSICIÓN y en cualquier orden: el vivo y el histórico (fase 2) llegan
 *     mezclados. Lo que no llegó queda como casilla sin escribir (en FatFs su contenido es
 *     indefinido; nunca se lee porque no está en el conjunto de recibidos, y aunque se leyera,
 *     no pasaría bloque_verificar).
 *   - Por flujo se lleva el conjunto de seq RECIBIDOS y el de AUSENTES (la portátil avisó que
 *     no existen: huecos por reinicio). La marca de agua sale de la unión.
 *   - Los conjuntos se guardan en RANGOS_A.BIN / RANGOS_B.BIN, alternando y con un contador y
 *     CRC32: un corte durante la escritura deja intacto el otro, y al abrir se usa el válido
 *     más nuevo. Se guardan en deposito_sincronizar(), después del fsync de los datos: así lo
 *     que dicen los rangos ya está en la tarjeta (base del ACK de la fase 2).
 *
 * Una sesión abierta a la vez; un bloque de otra sesión sincroniza y cambia de carpeta. */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "contratos.h"
#include "bloques.h"
#include "intervalos.h"

#define DEPOSITO_RUTA_MAX 96

enum deposito_resultado {
    DEP_OK = 0,
    DEP_REPETIDO = 1,          /* ya estaba: no se vuelve a escribir                      */
    DEP_ERR_ES = -1,           /* error de entrada/salida (tarjeta retirada o dañada)     */
    DEP_ERR_BLOQUE = -2,       /* no pasa bloque_verificar                                 */
    DEP_ERR_FLUJO = -3,
    DEP_ERR_NO_DISPONIBLE = -4,/* lectura: no recibido                                     */
    DEP_ERR_RUTA = -5,
    DEP_ERR_LLENO = -6         /* escrito, pero el conjunto de recibidos no tenía lugar   */
};

typedef struct {
    uint32_t escritos, repetidos, rechazados, errores_es, sincronizaciones, cambios_sesion;
    uint32_t cierres_lru;                 /* V11.7: archivos cerrados para abrir el de otro flujo */
} deposito_estad_t;

typedef struct {
    char        raiz[DEPOSITO_RUTA_MAX];
    bool        abierta;                  /* hay una sesión abierta                       */
    uint16_t    sesion;
    char        dir[DEPOSITO_RUTA_MAX + 8];
    intervalos_t recibidos[FLUJO_N], ausentes[FLUJO_N];
    bool        sucio;                    /* hay cambios sin guardar en RANGOS             */
    uint32_t    version_rangos;           /* contador de la última copia guardada          */
    FILE       *f[FLUJO_N];               /* archivo abierto por flujo (escritura/lectura) */
    uint32_t    indice[FLUJO_N];
    uint8_t     max_abiertos;             /* V11.7: cuántos de esos a la vez (0 = todos)   */
    uint32_t    uso[FLUJO_N], reloj;      /*        último uso de cada uno (para cerrar el más viejo) */
    deposito_estad_t est;
} deposito_t;

/* Prepara el depósito sobre `raiz` (p. ej. "/sd/cuidador"; se crea si no existe). */
int  deposito_iniciar(deposito_t *d, const char *raiz);

/* V11.7: a lo más `max` archivos de datos abiertos a la vez (1 a FLUJO_N; por defecto todos). Al
 * necesitar otro se cierra el que lleva más tiempo sin usarse (cerrar sincroniza: no se pierde nada).
 * En la ESP32, FatFs reserva al montar ~4,1 kB de RAM por cada archivo que se pueda abrir
 * (SD.begin(..., max_files)): con max = 2 basta max_files = 3 (2 de datos + RANGOS) en vez de 5.
 * El costo es reabrir cuando se alternan más de `max` flujos (medición de presión, eventos). */
void deposito_limitar_abiertos(deposito_t *d, uint8_t max);

/* Guarda un bloque verificado (CRC) en la sesión de su cabecera. */
int  deposito_escribir(deposito_t *d, const bloque_t *b);

/* La portátil informa que [a, b] del flujo no existe en su registro (fase 2). */
int  deposito_marcar_ausentes(deposito_t *d, uint16_t sesion, uint8_t flujo, uint32_t a, uint32_t b);

/* fsync de los datos y luego guarda los rangos. Lo que diga deposito_marca() después de esto
 * ya está a salvo en la tarjeta. */
int  deposito_sincronizar(deposito_t *d);

/* Lee un bloque recibido (abre la sesión si hace falta). */
int  deposito_leer(deposito_t *d, uint16_t sesion, uint8_t flujo, uint32_t seq, bloque_t *out);

/* Abre una sesión existente o nueva sin escribir nada (para consultar sus rangos). */
int  deposito_abrir_sesion(deposito_t *d, uint16_t sesion);

/* Marca de agua del flujo en la sesión abierta, desde `base`: recibidos ∪ ausentes. */
bool deposito_marca(const deposito_t *d, uint8_t flujo, uint32_t base, uint32_t *marca);

/* Lista las sesiones guardadas (números), de menor a mayor. Devuelve cuántas. */
int  deposito_sesiones(const deposito_t *d, uint16_t *lista, int max);

void deposito_cerrar(deposito_t *d);
const char *deposito_error_texto(int r);
