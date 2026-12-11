/* tools/arnes/arnes.cpp — Reinyección de capturas en el PC.
 *
 * Lee capturas/<nombre>/x.csv (n,t_s,valor,fuera), corre la misma cadena que
 * src/prueba_qrs/main.cpp (qrs + fc, reinicio al reconectar electrodos) y
 * escribe en la carpeta de salida los mismos archivos que tools/guardar_qrs.py,
 * de modo que tools/graficar_etapas.py funciona igual sobre ella. Además:
 *
 *   segundos.csv   una fila por segundo con las entradas de calidad (leads-off,
 *                  saturación, aprendiendo, NPKI/SPKI, artefactos), la clase que
 *                  asigna, las acciones sobre el QRS y la salida de fc.
 *   alarmas.csv    una fila por activación o desactivación de alarma.
 *
 * Cada segundo se aplica lo que pida calidad (bloquear el reaprendizaje,
 * reaprender), igual que lo hará dsp en el firmware. --sin-control calcula la
 * clase pero no aplica las acciones (comportamiento del QRS v2 sin calidad).
 *
 * Con --comparar, contrasta las etapas de filtrado y los latidos contra los
 * archivos de la captura original (lo que calculó la placa).
 *
 * Compilar (desde la raíz del proyecto holter/):
 *   g++ -std=c++17 -O2 -Wall -Ilib/qrs -Ilib/fc -Ilib/calidad -Ilib/alarmas -Ilib/contratos
 *       tools/arnes/arnes.cpp lib/qrs/qrs.cpp lib/fc/fc.cpp lib/calidad/calidad.cpp
 *       lib/alarmas/alarmas.cpp -o arnes
 * Uso:
 *   ./arnes capturas/reposo_01                       (salida en capturas/reposo_01/reinyeccion)
 *   ./arnes capturas/reposo_01 --salida tmp/r01 --comparar
 *   ./arnes capturas/reposo_01 --sin-saturacion      (desactiva la regla de saturación, como v1)
 *   ./arnes capturas/reposo_01 --sin-control         (calidad no actúa sobre el QRS)
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <filesystem>
#include "qrs.h"
#include "fc.h"
#include "calidad.h"
#include "alarmas.h"

namespace fs = std::filesystem;

/* Mismas constantes que src/prueba_qrs/main.cpp */
#define FS_HZ         250
#define X_SAT_MIN_MV  200.0f
#define X_SAT_MAX_MV  3050.0f

struct muestra_t { uint32_t n; float x; int fuera; };

/* ------------------------------------------------------------------------ */
/* Lectura                                                                   */
/* ------------------------------------------------------------------------ */

static bool leer_x(const std::string &ruta, std::vector<muestra_t> &v)
{
    FILE *f = fopen(ruta.c_str(), "r");
    if (!f) { fprintf(stderr, "No se pudo abrir %s\n", ruta.c_str()); return false; }
    char l[256];
    if (!fgets(l, sizeof l, f)) { fclose(f); return false; }         /* cabecera */
    while (fgets(l, sizeof l, f)) {
        muestra_t m;
        char *p = l, *q;
        m.n = strtoul(p, &q, 10);          if (q == p || *q != ',') continue;
        p = strchr(q + 1, ',');            if (!p) continue;         /* salta t_s */
        m.x = strtof(p + 1, &q);           if (q == p + 1) continue;
        m.fuera = (*q == ',') ? atoi(q + 1) : 0;
        v.push_back(m);
    }
    fclose(f);
    return true;
}

/* Lee la columna `col` (0 = primera) de un CSV con cabecera, indexada por n (columna 0). */
static bool leer_columna(const std::string &ruta, int col, std::vector<std::pair<uint32_t, double>> &v)
{
    FILE *f = fopen(ruta.c_str(), "r");
    if (!f) return false;
    char l[512];
    if (!fgets(l, sizeof l, f)) { fclose(f); return false; }
    while (fgets(l, sizeof l, f)) {
        char *p = l;
        uint32_t n = strtoul(p, nullptr, 10);
        for (int i = 0; i < col && p; i++) { p = strchr(p, ','); if (p) p++; }
        if (!p || *p == ',' || *p == '\n' || *p == '\r') continue;   /* campo vacío */
        v.push_back({n, strtod(p, nullptr)});
    }
    fclose(f);
    return true;
}

/* ------------------------------------------------------------------------ */
/* Resumen por segundo (entradas de calidad)                                 */
/* ------------------------------------------------------------------------ */

struct segundo_t {
    uint32_t muestras = 0, fuera = 0, saturadas = 0, recorte = 0;
    uint32_t latidos = 0, artefactos = 0, artefactos_forma = 0, ruido = 0, ondas_t = 0, reaprendizajes = 0;
};

static FILE *abrir(const fs::path &dir, const char *nombre, const char *cabecera)
{
    FILE *f = fopen((dir / nombre).string().c_str(), "w");
    if (!f) { fprintf(stderr, "No se pudo crear %s\n", (dir / nombre).string().c_str()); exit(1); }
    fprintf(f, "%s\n", cabecera);
    return f;
}

/* ------------------------------------------------------------------------ */
/* Comparación contra la captura                                             */
/* ------------------------------------------------------------------------ */

/* Compara una etapa: el valor impreso por la placa tiene `decimales` decimales,
 * así que la diferencia esperada por redondeo es ≤ 0,5·10^-decimales. */
static void comparar_etapa(const fs::path &cap, const char *archivo, int col,
                           const std::vector<std::pair<uint32_t, double>> &mio, int decimales)
{
    std::vector<std::pair<uint32_t, double>> ref;
    if (!leer_columna((cap / archivo).string(), col, ref)) {
        printf("  %-14s  (no está en la captura)\n", archivo);
        return;
    }
    const double tol = 0.5 * pow(10.0, -decimales) * 1.0001;
    size_t j = 0, comparadas = 0, fuera_tol = 0;
    double max_dif = 0; uint32_t n_max = 0;
    for (auto &r : ref) {
        while (j < mio.size() && mio[j].first < r.first) j++;
        if (j == mio.size() || mio[j].first != r.first) continue;
        double d = fabs(mio[j].second - r.second);
        comparadas++;
        if (d > max_dif) { max_dif = d; n_max = r.first; }
        if (d > tol) fuera_tol++;
    }
    printf("  %-14s  %5zu muestras, máx |dif| = %.3g (n=%u), fuera de la tolerancia de redondeo: %zu\n",
           archivo, comparadas, max_dif, n_max, fuera_tol);
}

static void comparar_latidos(const fs::path &cap, const std::vector<uint32_t> &mios)
{
    std::vector<std::pair<uint32_t, double>> ref;
    if (!leer_columna((cap / "latidos.csv").string(), 0, ref)) { printf("  latidos.csv     (no está)\n"); return; }
    std::vector<uint32_t> r;
    for (auto &p : ref) r.push_back(p.first);
    size_t iguales = 0; std::vector<uint32_t> solo_placa, solo_pc;
    for (uint32_t a : r) {
        bool hay = false;
        for (uint32_t b : mios) if (a == b) { hay = true; break; }
        if (hay) iguales++; else solo_placa.push_back(a);
    }
    for (uint32_t b : mios) {
        bool hay = false;
        for (uint32_t a : r) if (a == b) { hay = true; break; }
        if (!hay) solo_pc.push_back(b);
    }
    printf("  latidos         placa %zu, PC %zu, idénticos (mismo n_r) %zu\n", r.size(), mios.size(), iguales);
    if (!solo_placa.empty()) {
        printf("                  solo en la placa (t_R en s):");
        for (uint32_t a : solo_placa) printf(" %.3f", a / (double)FS_HZ);
        printf("\n");
    }
    if (!solo_pc.empty()) {
        printf("                  solo en el PC (t_R en s):");
        for (uint32_t b : solo_pc) printf(" %.3f", b / (double)FS_HZ);
        printf("\n");
    }
}

/* ------------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Uso: %s <carpeta_captura> [--salida DIR] [--comparar] [--sin-saturacion]"
                        " [--sin-control]\n", argv[0]);
        return 2;
    }
    fs::path cap = argv[1], sal;
    bool comparar = false, con_saturacion = true, con_control = true;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--salida") && i + 1 < argc) sal = argv[++i];
        else if (!strcmp(argv[i], "--comparar")) comparar = true;
        else if (!strcmp(argv[i], "--sin-saturacion")) con_saturacion = false;
        else if (!strcmp(argv[i], "--sin-control")) con_control = false;
        else { fprintf(stderr, "Opción desconocida: %s\n", argv[i]); return 2; }
    }
    if (sal.empty()) sal = cap / "reinyeccion";
    if (fs::weakly_canonical(sal) == fs::weakly_canonical(cap)) {
        fprintf(stderr, "La salida no puede ser la carpeta de la captura (se sobrescribiría).\n");
        return 2;
    }

    std::vector<muestra_t> xs;
    if (!leer_x((cap / "x.csv").string(), xs) || xs.empty()) return 1;
    fs::create_directories(sal);

    FILE *fx   = abrir(sal, "x.csv", "n,t_s,valor,fuera");
    FILE *fma  = abrir(sal, "ma.csv", "n,t_s,valor");
    FILE *fbp  = abrir(sal, "bp.csv", "n,t_s,valor");
    FILE *fder = abrir(sal, "derivada.csv", "n,t_s,valor");
    FILE *fcu  = abrir(sal, "cuadrado.csv", "n,t_s,valor");
    FILE *fmwi = abrir(sal, "mwi.csv", "n,t_s,valor");
    FILE *fum  = abrir(sal, "umbrales.csv", "n,t_s,spki,npki,thr1");
    FILE *fdec = abrir(sal, "decisiones.csv",
                       "n,t_s,decision,n_candidato,t_candidato_s,pico,n_r,correlacion,motivo");
    FILE *flat = abrir(sal, "latidos.csv", "n_r,t_r_s,rr_s,fc_inst_lpm");
    FILE *fseg = abrir(sal, "segundos.csv",
                       "t_s,fuera,saturadas,recorte,aprendiendo,plantilla,relacion_ruido,spki,npki,"
                       "latidos,artefactos,artefactos_forma,ruido,ondas_t,reaprendizajes,"
                       "clase,bloqueado,reaprender,"
                       "fc_valida,fc_lpm,n_rr_validos,n_rr_rechazados");

    static qrs_estado_t q;                 /* 2 kB: fuera del stack por costumbre */
    qrs_iniciar(&q);
    if (con_saturacion) qrs_configurar_saturacion(&q, X_SAT_MIN_MV, X_SAT_MAX_MV);
    fc_estado_t fcs;
    fc_iniciar(&fcs);
    calidad_estado_t cal;
    calidad_iniciar(&cal);
    alarmas_config_t acfg = alarmas_config_defecto();
    alarmas_t alm;
    alarmas_iniciar(&alm, &acfg);
    uint32_t alarmas_activadas = 0;
    FILE *falm = abrir(sal, "alarmas.csv", "t_s,alarma,transicion,clase,prioridad,valor");
    uint32_t seg_por_clase[5] = {0};
    std::string linea_tiempo;             /* una letra por segundo, para el resumen */

    std::vector<std::pair<uint32_t, double>> v_ma, v_bp, v_der, v_cu, v_mwi;
    std::vector<uint32_t> latidos;
    bool estaba_fuera = false, hay_r_previo = false;
    uint32_t r_previo = 0, huecos = 0, n_previo = xs[0].n - 1;
    uint32_t cuenta[8] = {0};
    segundo_t seg;
    uint32_t seg_actual = xs[0].n / FS_HZ;

    auto cerrar_segundo = [&](uint32_t s, uint32_t n_ahora) {
        fc_resultado_t r = fc_calcular(&fcs, n_ahora);

        /* calidad: entradas del segundo → clase y acciones (como hará dsp) */
        calidad_entrada_t ce;
        ce.muestras_fuera     = (uint16_t)seg.fuera;
        ce.muestras_saturadas = (uint16_t)seg.saturadas;
        ce.artefactos_forma   = (uint16_t)seg.artefactos_forma;
        ce.relacion_ruido     = qrs_relacion_ruido(&q);
        ce.qrs_aprendiendo    = qrs_aprendiendo(&q);
        calidad_salida_t cs = calidad_evaluar_1s(&cal, &ce);
        if (con_control) {
            qrs_bloquear_reaprendizaje(&q, cs.bloquear_reaprendizaje);
            if (cs.reaprender) qrs_reaprender(&q, n_ahora);
        }
        if (cs.clase < 5) seg_por_clase[cs.clase]++;
        linea_tiempo += "VDSRA"[cs.clase < 5 ? cs.clase : 0];

        fprintf(fseg, "%u,%u,%u,%u,%d,%d,%.3f,%.3f,%.3f,%u,%u,%u,%u,%u,%u,%s,%d,%d,%d,%.1f,%u,%u\n",
                s + 1, seg.fuera, seg.saturadas, seg.recorte, (int)ce.qrs_aprendiendo, (int)qrs_plantilla_lista(&q),
                ce.relacion_ruido, q.spki, q.npki,
                seg.latidos, seg.artefactos, seg.artefactos_forma, seg.ruido, seg.ondas_t, seg.reaprendizajes,
                calidad_nombre(cs.clase), (int)cs.bloquear_reaprendizaje, (int)cs.reaprender,
                (int)r.valida, r.valida ? r.fc_lpm : 0.0f, r.n_rr_validos, r.n_rr_rechazados);
        /* alarmas: FC, clase de calidad y último R, como hará dsp */
        alarmas_entrada_t ae;
        ae.fc_valida     = r.valida;
        ae.fc_x10        = (uint16_t)(r.fc_lpm * 10.0f + 0.5f);
        ae.clase_calidad = cs.clase;
        ae.congelado     = false;
        ae.n_ahora       = n_ahora;
        ae.hay_r         = !latidos.empty();
        ae.n_ultimo_r    = latidos.empty() ? 0 : latidos.back();
        alarma_transicion_t tr[ALM_N];
        uint8_t k = alarmas_evaluar_1s(&alm, &ae, tr);
        for (uint8_t i = 0; i < k; i++) {
            const alarma_estado_t *a = &alm.a[tr[i].indice];
            fprintf(falm, "%u,%s,%s,%s,%u,%d\n", s + 1, alarmas_nombre(tr[i].indice),
                    tr[i].activa ? "activa" : "desactiva",
                    a->clase == AL_FISIOLOGICA ? "fisiologica" : "tecnica", a->prioridad, tr[i].valor);
            if (tr[i].activa) {
                alarmas_activadas++;
                printf("  [%3u s] alarma %-9s ACTIVA   (valor %d)\n", s + 1, alarmas_nombre(tr[i].indice), tr[i].valor);
            } else {
                printf("  [%3u s] alarma %-9s se apaga\n", s + 1, alarmas_nombre(tr[i].indice));
            }
        }
        seg = segundo_t();
    };

    for (const muestra_t &m : xs) {
        if (m.n != n_previo + 1) huecos += (m.n > n_previo) ? m.n - n_previo - 1 : 0;
        n_previo = m.n;

        /* Frontera de segundo: el segundo s cubre n ∈ [250·s, 250·s + 249] */
        uint32_t s = m.n / FS_HZ;
        while (s > seg_actual) { cerrar_segundo(seg_actual, seg_actual * FS_HZ + FS_HZ - 1); seg_actual++; }

        /* Misma lógica que src/prueba_qrs/main.cpp */
        const bool fuera = m.fuera != 0;
        if (!fuera && estaba_fuera) qrs_reiniciar(&q);
        estaba_fuera = fuera;
        uint32_t n_r = 0;
        bool latido = false;
        if (!fuera) latido = qrs_step(&q, m.x, m.n, &n_r);
        qrs_etapas_t e = *qrs_etapas(&q);
        if (fuera) e.decision = QRS_DEC_NINGUNA;

        seg.muestras++;
        if (fuera) seg.fuera++;
        /* recorte: cualquier muestra en el borde; saturadas: solo rachas sostenidas (v2.2) */
        if (m.x <= X_SAT_MIN_MV || m.x >= X_SAT_MAX_MV) seg.recorte++;
        if (!fuera && con_saturacion && qrs_saturacion_sostenida(&q)) seg.saturadas++;

        const double t = m.n / (double)FS_HZ;
        fprintf(fx, "%u,%.3f,%.1f,%d\n", m.n, t, m.x, m.fuera);
        fprintf(fma, "%u,%.3f,%.2f\n", m.n, t, e.ma);
        fprintf(fbp, "%u,%.3f,%.3f\n", m.n, t, e.bp);
        fprintf(fder, "%u,%.3f,%.4f\n", m.n, t, e.derivada);
        fprintf(fcu, "%u,%.3f,%.5f\n", m.n, t, e.cuadrado);
        fprintf(fmwi, "%u,%.3f,%.5f\n", m.n, t, e.mwi);
        fprintf(fum, "%u,%.3f,%.5f,%.5f,%.5f\n", m.n, t, e.spki, e.npki, e.thr1);
        v_ma.push_back({m.n, e.ma}); v_bp.push_back({m.n, e.bp}); v_der.push_back({m.n, e.derivada});
        v_cu.push_back({m.n, e.cuadrado}); v_mwi.push_back({m.n, e.mwi});

        if (e.decision < 8) cuenta[e.decision]++;
        if (e.decision == QRS_DEC_REAPRENDIZAJE) seg.reaprendizajes++;
        if (e.decision >= QRS_DEC_RUIDO) {
            fprintf(fdec, "%u,%.3f,%s,%u,%.3f,%.5f,", m.n, t, qrs_decision_nombre(e.decision),
                    e.n_candidato, e.n_candidato / (double)FS_HZ, e.pico);
            if (e.decision == QRS_DEC_QRS) fprintf(fdec, "%u", e.n_r);
            fprintf(fdec, ",%.3f,%s\n", e.correlacion,
                    e.decision == QRS_DEC_ARTEFACTO ? qrs_motivo_nombre(e.motivo) : "");
            if (e.decision == QRS_DEC_ARTEFACTO) {
                seg.artefactos++;
                if (e.motivo == QRS_ART_AMPLITUD || e.motivo == QRS_ART_FORMA) seg.artefactos_forma++;
            }
            if (e.decision == QRS_DEC_RUIDO) seg.ruido++;
            if (e.decision == QRS_DEC_ONDA_T) seg.ondas_t++;
        }
        if (latido) {
            fc_agregar_latido(&fcs, n_r);
            latidos.push_back(n_r);
            seg.latidos++;
            if (hay_r_previo && n_r > r_previo) {
                double rr = (n_r - r_previo) / (double)FS_HZ;
                fprintf(flat, "%u,%.3f,%.3f,%.1f\n", n_r, n_r / (double)FS_HZ, rr, 60.0 / rr);
            } else {
                fprintf(flat, "%u,%.3f,,\n", n_r, n_r / (double)FS_HZ);
            }
            r_previo = n_r; hay_r_previo = true;
        }
    }
    /* Último segundo solo si está completo */
    if (seg.muestras == FS_HZ) cerrar_segundo(seg_actual, seg_actual * FS_HZ + FS_HZ - 1);

    for (FILE *f : {fx, fma, fbp, fder, fcu, fmwi, fum, fdec, flat, fseg, falm}) fclose(f);

    FILE *fi = fopen((sal / "info.txt").string().c_str(), "w");
    fprintf(fi, "reinyección de: %s\nsaturación: %s\ncontrol de calidad sobre el QRS: %s\n"
                "muestras: %zu (%.1f s a %d Hz)\nlatidos: %zu\nmuestras perdidas: %u\n",
            cap.string().c_str(), con_saturacion ? "activa" : "desactivada",
            con_control ? "activo" : "desactivado",
            xs.size(), xs.size() / (double)FS_HZ, FS_HZ, latidos.size(), huecos);
    fclose(fi);

    printf("Reinyección de %s → %s\n", cap.string().c_str(), sal.string().c_str());
    printf("  %zu muestras (%.1f s), %u perdidas, saturación %s, control de calidad %s\n",
           xs.size(), xs.size() / (double)FS_HZ, huecos, con_saturacion ? "activa" : "desactivada",
           con_control ? "activo" : "desactivado");
    printf("  candidatos: %u qrs, %u artefacto, %u ruido, %u onda_t, %u refractario, %u reaprendizaje\n",
           cuenta[QRS_DEC_QRS], cuenta[QRS_DEC_ARTEFACTO], cuenta[QRS_DEC_RUIDO], cuenta[QRS_DEC_ONDA_T],
           cuenta[QRS_DEC_REFRACTARIO], cuenta[QRS_DEC_REAPRENDIZAJE]);
    printf("  calidad (s): %u válida, %u aprendiendo, %u ruido, %u saturación, %u desconectado\n",
           seg_por_clase[CALIDAD_VALIDA], seg_por_clase[CALIDAD_APRENDIENDO], seg_por_clase[CALIDAD_RUIDO],
           seg_por_clase[CALIDAD_SATURACION], seg_por_clase[CALIDAD_DESCONECTADO]);
    printf("  por segundo: %s   (V válida, A aprendiendo, R ruido, S saturación, D desconectado)\n",
           linea_tiempo.c_str());
    printf("  al final: SPKI %.1f, NPKI %.1f, NPKI/SPKI %.3f\n", q.spki, q.npki, qrs_relacion_ruido(&q));
    printf("  alarmas activadas: %u\n", alarmas_activadas);

    if (comparar) {
        printf("\nComparación contra la captura (lo que calculó la placa):\n");
        comparar_etapa(cap, "ma.csv", 2, v_ma, 2);
        comparar_etapa(cap, "bp.csv", 2, v_bp, 3);
        comparar_etapa(cap, "derivada.csv", 2, v_der, 4);
        comparar_etapa(cap, "cuadrado.csv", 2, v_cu, 5);
        comparar_etapa(cap, "mwi.csv", 2, v_mwi, 5);
        comparar_latidos(cap, latidos);
        if (xs[0].n != 0)
            printf("  Nota: la captura empieza en n=%u. La placa cebó los filtros con la muestra 0,\n"
                   "  que no quedó guardada: el primer ~0,5 s de las etapas no puede coincidir.\n", xs[0].n);
    }
    return 0;
}
