/* tools/simular_sd/simular_sd.cpp — Genera en el PC una sesión como la que escribiría el
 * portátil en la microSD: ECG sintético → cadena (QRS, FC, calidad, alarmas, bloques) →
 * almacen. Incluye una pausa (alarma), la hora del navegador y un reinicio a mitad de la
 * sesión (para ver el salto de seq). Sirve para probar tools/revisar_sesion.py,
 * tools/leer_bloques.py y el procesamiento offline sin la placa.
 *
 * Compilar (desde holter/):
 *   g++ -std=c++17 -O2 -Ilib/almacen -Ilib/cadena -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas
 *       -Ilib/estado -Ilib/bloques -Ilib/contratos -Ilib/ecg_sintetico tools/simular_sd/simular_sd.cpp
 *       lib/almacen/almacen.cpp lib/cadena/cadena.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp
 *       lib/alarmas/alarmas.cpp lib/estado/estado.cpp lib/bloques/bloques.cpp lib/contratos/crc32.cpp
 *       lib/ecg_sintetico/ecg_sintetico.cpp -o simular_sd
 * Uso:
 *   mkdir sd && ./simular_sd sd            (crea sd/S0001; otra vez: continúa la misma sesión)
 *   python tools/revisar_sesion.py sd/S0001 */
#include <cstdio>
#include <cstdlib>
#include "almacen.h"
#include "cadena.h"
#include "ecg_sintetico.h"

static almacen_t A;
static cadena_t C;

static void guardar(const bloque_t *b)
{
    const int r = almacen_escribir(&A, b);
    if (r != ALM_OK) fprintf(stderr, "error: %s\n", almacen_error_texto(r));
}

/* Corre `segundos` desde la sesión abierta en A; pausa entre [p0, p1) */
static void correr(int segundos, int p0, int p1, bool fijar_hora)
{
    cadena_config_t cfg = cadena_config_defecto();
    cfg.detectar_saturacion = false;
    cfg.sesion = almacen_sesion(&A);
    cfg.seq_inicial = almacen_seq_siguiente(&A, FLUJO_ECG);
    cfg.seq_evt_inicial = almacen_seq_siguiente(&A, FLUJO_EVENTOS);
    cfg.id_evento_base = almacen_id_evento_base(&A);
    cadena_iniciar(&C, &cfg);
    ecg_sint_t g;
    ecg_sint_config_t gc = ecg_sint_config_defecto();
    ecg_sint_iniciar(&g, &gc);
    for (int s = 0; s < segundos; s++) {
        if (fijar_hora && s == 3) cadena_fijar_hora(&C, 1791900000000ull + 3000);   /* "el navegador" */
        for (int i = 0; i < 250; i++) {
            bool r;
            float x = ecg_sint_muestra(&g, &r);
            if (s >= p0 && s < p1) x = 1650.0f;
            const cadena_salida_t *o;
            if (!cadena_muestra(&C, x, false, &o)) continue;
            for (uint8_t k = 0; k < o->n_eventos; k++) guardar(o->eventos[k]);   /* EVENTOS primero */
            guardar(o->ecg);
            guardar(o->detector);
            for (uint8_t k = 0; k < o->n_urgentes; k++)
                if (o->urgentes[k].tipo == EV_ALARMA && o->urgentes[k].p.alarma.activa)
                    cadena_confirmar(&C, o->urgentes[k].id, 1);                   /* "el cuidador" confirma */
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "uso: simular_sd CARPETA\n"); return 1; }
    const almacen_config_t cfg = almacen_config_defecto(argv[1]);
    if (almacen_abrir(&A, &cfg, ALMACEN_SESION_ULTIMA) != ALM_OK) { fprintf(stderr, "no se pudo abrir %s\n", argv[1]); return 1; }
    printf("sesión S%04u %s, sigue en seq %u\n", almacen_sesion(&A), A.continua ? "continuada" : "nueva",
           (unsigned)almacen_seq_siguiente(&A, FLUJO_ECG));
    correr(200, 60, 70, true);
    almacen_cerrar(&A);

    /* Reinicio: el equipo vuelve a abrir la misma sesión y sigue después del salto */
    almacen_abrir(&A, &cfg, ALMACEN_SESION_ULTIMA);
    printf("reinicio: sigue en seq %u, eventos %u, id > %u\n", (unsigned)almacen_seq_siguiente(&A, FLUJO_ECG),
           (unsigned)almacen_seq_siguiente(&A, FLUJO_EVENTOS), (unsigned)almacen_id_evento_base(&A));
    correr(100, 1000, 1000, true);
    const almacen_estad_t *e = almacen_estadisticas(&A);
    printf("escritos tras el reinicio: ECG %u, DET %u, EVT %u · relleno %u casillas · %u sincronizaciones\n",
           (unsigned)e->escritos[FLUJO_ECG], (unsigned)e->escritos[FLUJO_DETECTOR], (unsigned)e->escritos[FLUJO_EVENTOS],
           (unsigned)e->casillas_relleno, (unsigned)e->sincronizaciones);
    almacen_cerrar(&A);
    return 0;
}
