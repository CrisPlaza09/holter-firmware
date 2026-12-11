/* tools/calibrar_razones.cpp — Razones características ideales de una medición contra un monitor
 * comercial (V7.2). Corre lib/osc sobre una curva capturada (CSV "t_ms,crudo,mmHg", líneas C del
 * log) exactamente como el firmware (misma fs, mismo segmento) y calcula
 *     R_s* = A_s(PAS_ref)/A_max   (flanco sobre la PAM)    R_d* = A_s(PAD_ref)/A_max   (bajo la PAM)
 * Con R_S y R_D opcionales recalcula PAS/PAD con esas razones.
 *
 * V8 (13-11-2026): para calibrar se usa tools/analizar_calibracion.py, que procesa todos los pares a la
 * vez y calcula R* invirtiendo el firmware (bisección sobre el primer cruce). Aquí R* interpola A_s en la
 * presión de referencia, que solo es la inversa si la envolvente es monótona: en medicion_4 (meseta
 * entre 72 y 80 mmHg) da R_d* = 0,704, con la que el firmware devuelve PAD 78,3 en vez de 76.
 *
 * Compilar (desde la raíz del repo):
 *   g++ -std=c++17 -O2 -Ilib/osc -Ilib/contratos tools/calibrar_razones.cpp lib/osc/osc.cpp -o calibrar_razones
 * Uso:
 *   ./calibrar_razones mediciones/calibracion/medicion_4.csv 119 76            (R_s*, R_d*)
 *   ./calibrar_razones mediciones/calibracion/medicion_4.csv 119 76 0.50 0.65  (PAS/PAD con otras razones)
 */
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <algorithm>
#include "osc.h"
static osc_trabajo_t W;
static float P[4000], O[4000];
static float interp(const float *Px, const float *As, int V, int imax, float pref, int dir) {
    // As en pref, caminando desde imax en dir
    int prev = imax;
    for (int i = imax + dir; i >= 0 && i < V; i += dir) {
        if ((dir > 0 && Px[i] >= pref) || (dir < 0 && Px[i] <= pref))
            return As[prev] + (pref - Px[prev]) * (As[i] - As[prev]) / (Px[i] - Px[prev]);
        prev = i;
    }
    return NAN;
}
int main(int argc, char **argv) {
    // razones archivo.csv pas_ref pad_ref [rs rd]
    FILE *f = fopen(argv[1], "r"); char l[128]; std::vector<float> t, p;
    fgets(l, sizeof l, f);
    while (fgets(l, sizeof l, f)) { float a, b, c; if (sscanf(l, "%f,%f,%f", &a, &b, &c) == 3) { t.push_back(a); p.push_back(c); } }
    int n = p.size();
    // fs: media de intervalos a ±25 % de la mediana
    std::vector<float> d; for (int i = 1; i < n; i++) d.push_back(t[i] - t[i-1]);
    std::vector<float> s = d; std::sort(s.begin(), s.end()); float med = s[s.size()/2];
    double sum = 0; int k = 0; for (float x : d) if (x > 0.75*med && x < 1.25*med) { sum += x; k++; }
    float fs = 1000.0 / (sum / k);
    for (int i = 0; i < n; i++) P[i] = roundf(p[i]*1000)/1000;
    uint32_t i0, i1; osc_buscar_desinflado(P, n, fs, 1.0f, 30.0f, &i0, &i1);
    osc_config_t cfg = osc_config_defecto();
    if (argc > 5) { cfg.r_s = atof(argv[4]); cfg.r_d = atof(argv[5]); }
    osc_resultado_t r; osc_analizar(P + i0, O, i1 - i0, fs, &cfg, &W, &r);
    int V = r.n_validos, imax = r.flanco_bajo;
    float pas_ref = atof(argv[2]), pad_ref = atof(argv[3]);
    float rs = interp(W.P, W.As, V, imax, pas_ref, +1) / r.a_max;
    float rd = interp(W.P, W.As, V, imax, pad_ref, -1) / r.a_max;
    printf("%s fs=%.3f PAS=%.1f PAD=%.1f PAM=%.1f Amax=%.3f | ref %.0f/%.0f -> Rs*=%.3f Rd*=%.3f | P rango %.1f-%.1f\n",
           argv[1], fs, r.pas, r.pad, r.pam, r.a_max, pas_ref, pad_ref, rs, rd, W.P[0], W.P[V-1]);
}
