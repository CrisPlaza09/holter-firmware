// Reproduce fc_calcular por segundo con el MISMO orden de eventos que el arnés: cada latido entra
// a fc cuando el detector lo confirma (n_det); su R está en n_r. Sirve para probar variantes de
// FC_TOLERANCIA sin volver a correr el detector (lo usa fc_tolerancia.py; validado contra el
// arnés con diferencia 0,00 lpm).
//   uso: fc_harness pares.txt N_SEGUNDOS MODO [volcar]
//   pares.txt: una línea "n_det n_r" por latido. MODO 0 = latidos reales; 1 = con fallas
//   inyectadas (8 % perdidos + 6 % dobles, semilla fija). Con "volcar": imprime "seg valida fc".
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>
#include "fc.h"

struct Par { uint32_t det, r; };

int main(int argc, char **argv)
{
    if (argc == 2 && std::string(argv[1]) == "--tol") { printf("%.4f\n", (double)FC_TOLERANCIA); return 0; }
    if (argc < 4) { fprintf(stderr, "uso: %s pares.txt segundos modo [volcar]\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "r");
    if (!f) { fprintf(stderr, "no abre %s\n", argv[1]); return 2; }
    std::vector<Par> R; unsigned a, b;
    while (fscanf(f, "%u %u", &a, &b) == 2) R.push_back({a, b});
    fclose(f);
    const int nseg = atoi(argv[2]), modo = atoi(argv[3]), volcar = argc > 4;

    const std::vector<Par> real = R;                       // verdad para medir el error
    if (modo) {
        srand(7); std::vector<Par> Ri;
        for (size_t i = 0; i < R.size(); i++) {
            int r = rand() % 100;
            if (i > 3 && r < 8) continue;                                   // latido perdido
            Ri.push_back(R[i]);
            if (i > 3 && r >= 94 && i + 1 < R.size()) {                     // doble detección
                uint32_t m = (R[i].r + R[i + 1].r) / 2;
                Ri.push_back({m + (R[i].det - R[i].r), m});
            }
        }
        R = Ri;
    }

    fc_estado_t st; fc_iniciar(&st);
    size_t k = 0; std::vector<double> err; int gt2 = 0;
    for (int s = 0; s < nseg; s++) {
        const uint32_t n = s * 250 + 249;                                   // cierre del segundo s
        while (k < R.size() && R[k].det <= n) { fc_agregar_latido(&st, R[k].r); k++; }
        fc_resultado_t r = fc_calcular(&st, n);
        if (volcar) printf("%d %d %.1f\n", s + 1, r.valida ? 1 : 0, r.fc_lpm);
        std::vector<uint32_t> w;                                            // R reales de la ventana de 10 s
        for (auto &x : real) if (x.det <= n && x.r + 2500 > n && x.r <= n) w.push_back(x.r);
        if (!r.valida || w.size() < 5) continue;
        const double ver = 60.0 * 250.0 * (w.size() - 1) / (double)(w.back() - w.front());   // media simple de RR
        const double e = std::fabs(r.fc_lpm - ver); err.push_back(e); if (e > 2) gt2++;
    }
    if (volcar) return 0;
    if (err.empty()) { printf("0 0 0 0\n"); return 0; }
    std::sort(err.begin(), err.end());
    printf("%zu %.2f %.2f %d\n", err.size(), err.back(), err[err.size() / 2], gt2);   // n, máx, mediana, >2 lpm
    return 0;
}
