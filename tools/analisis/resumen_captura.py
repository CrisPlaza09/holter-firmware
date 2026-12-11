#!/usr/bin/env python3
"""Resumen de una captura para interpretar las pruebas de detección (v2.2).

Uso (después de correr el arnés sobre la captura, que crea CARPETA/reinyeccion/):
    python tools/analisis/resumen_captura.py capturas/NOMBRE

Complementa a evaluar_deteccion.py con lo que ese script no separa:
  1. Placa vs PC: los R de la placa (banco prueba_qrs, SIN módulo de calidad) contra los del arnés
     (cadena completa, CON calidad). Solo deben diferir donde la calidad reaprende.
  2. Rachas de recorte por borde (superior/inferior) y si están LIGADAS a un latido (R a ±60 ms)
     o no (movimiento, transitorios). Es lo que acota el umbral QRS_SAT_RACHA_MIN.
  3. Línea de tiempo por segundo: calidad, recorte, latidos, FC, oscilación de la base.
  4. Falsos negativos y positivos contra la referencia, con la clase de calidad de cada instante.

Los tiempos se dan en segundos de grabación (intervalo [inicio, fin) del segundo).
segundos.csv marca cada fila con el FIN del segundo (t_s = 1 es el intervalo 0–1 s)."""
import sys, os, importlib.util
import numpy as np

AQUI = os.path.dirname(os.path.abspath(__file__))
sys.argv, _argv = sys.argv[:1], sys.argv
spec = importlib.util.spec_from_file_location("ev", os.path.join(AQUI, "..", "evaluar_deteccion.py"))
ev = importlib.util.module_from_spec(spec); spec.loader.exec_module(ev)
sys.argv = _argv

FS = 250
SAT_MIN, SAT_MAX = 200.0, 3050.0       # los mismos límites que el detector y evaluar_deteccion.py
RACHA_SOSTENIDA = 8                    # QRS_SAT_RACHA_MIN
LIGADA_MS = 60                         # un recorte está "ligado" a un latido si hay un R a ±60 ms
TOL = 25                               # 100 ms, igual que evaluar_deteccion.py


def csv(p, texto=False):
    return np.genfromtxt(p, delimiter=",", names=True, dtype=None if texto else float,
                         encoding="utf-8" if texto else None, ndmin=1)


def rachas(cond):
    out, k = [], 0
    for i, v in enumerate(cond):
        if v:
            k += 1
        else:
            if k:
                out.append((i - k, k))
            k = 0
    if k:
        out.append((len(cond) - k, k))
    return out


def hist(largos):
    d = {}
    for k in largos:
        d[k] = d.get(k, 0) + 1
    return dict(sorted(d.items()))


def main(carpeta):
    rei = os.path.join(carpeta, "reinyeccion")
    if not os.path.isdir(rei):
        sys.exit(f"No existe {rei}: corre antes  .\\arnes.exe {carpeta}")
    xs = ev.leer(os.path.join(carpeta, "x.csv"))
    x = np.array([float(r["valor"]) for r in xs])
    fuera = [int(r["fuera"]) == 1 for r in xs]
    refs, _, _ = ev.referencia(list(x), fuera)
    seg = csv(os.path.join(rei, "segundos.csv"), texto=True)
    clase = {int(r["t_s"]): str(r["clase"]) for r in seg}
    L = lambda p: [int(float(r["n_r"])) for r in ev.leer(p)]
    pl, pc = L(os.path.join(carpeta, "latidos.csv")), L(os.path.join(rei, "latidos.csv"))
    print(f"Captura {carpeta}: {len(x)} muestras ({len(x)/FS:.1f} s)\n")

    # 1) placa vs PC ---------------------------------------------------------------------------
    print("1. Placa (sin calidad) vs arnés (cadena completa)")
    solo_pl = sorted(set(pl) - set(pc)); solo_pc = sorted(set(pc) - set(pl))
    print(f"   placa {len(pl)} latidos | arnés {len(pc)} | idénticos: {pl == pc}")
    if solo_pl or solo_pc:
        vp_pl = ev.coincidir(refs, pl, TOL)[0]; vp_pc = ev.coincidir(refs, pc, TOL)[0]
        print(f"   solo en la placa (s): {[round(n/FS, 2) for n in solo_pl]}")
        print(f"   solo en el arnés (s): {[round(n/FS, 2) for n in solo_pc]}")
        print(f"   contra la referencia: la placa acierta {vp_pl}, el arnés {vp_pc} de {len(refs)}")
        print("   → la diferencia esperada es el reaprendizaje de la calidad (ver la línea de tiempo)")

    # 2) rachas de recorte ----------------------------------------------------------------------
    print("\n2. Rachas de recorte por borde")
    todos_r = np.union1d(pl, pc)
    ligadas, no_ligadas = [], []
    for nombre, cond in (("superior", x >= SAT_MAX), ("inferior", x <= SAT_MIN)):
        rs = rachas(cond)
        largos = [k for _, k in rs]
        print(f"   {nombre}: {len(rs)} rachas, máx {max(largos) if largos else 0}, largos {hist(largos)}")
        for i, k in rs:
            d = todos_r - (i + k // 2)
            cerca = len(d) and abs(int(d[np.abs(d).argmin()])) * 1000 / FS <= LIGADA_MS
            (ligadas if cerca else no_ligadas).append((i / FS, k, nombre))
    lig = [k for _, k, _ in ligadas]
    print(f"   LIGADAS a un latido (R a ±{LIGADA_MS} ms): {len(lig)}, máx {max(lig) if lig else 0}, largos {hist(lig)}")
    nl = [(round(t, 2), k, b) for t, k, b in no_ligadas if k >= 5]
    print(f"   NO ligadas con largo ≥ 5 (movimiento/transitorio): {nl}")
    cerca_umbral = sorted((round(t, 2), k, b) for t, k, b in ligadas if k >= RACHA_SOSTENIDA - 2)
    if cerca_umbral:
        print(f"   ⚠ ligadas a un latido y a ≤ 2 muestras del umbral ({RACHA_SOSTENIDA}): {cerca_umbral}")
    print(f"   Hueco a vigilar: máx ligada = {max(lig) if lig else 0}  |  mín no ligada sostenida = "
          f"{min([k for _, k, _ in no_ligadas if k >= RACHA_SOSTENIDA] or [0])}  |  umbral = {RACHA_SOSTENIDA}")

    # 3) línea de tiempo por segundo ---------------------------------------------------------
    print("\n3. Línea de tiempo (intervalo [ini, fin) en s)")
    print("   intervalo  clase         recorte satur art latidos   FC  base p-p  rel.ruido  aprend reapr")
    for r in seg:
        s = int(r["t_s"]); y = x[(s - 1) * FS: s * FS]
        med = [np.median(y[i:i + 50]) for i in range(0, max(1, len(y) - 50), 25)]
        fc = f"{float(r['fc_lpm']):4.0f}" if r["fc_valida"] else "   -"
        print(f"   {s-1:3d}-{s:3d}    {str(r['clase']):<13} {int(r['recorte']):5d} {int(r['saturadas']):5d} "
              f"{int(r['artefactos']):3d} {int(r['latidos']):6d}  {fc}  {max(med)-min(med):7.0f}   "
              f"{float(r['relacion_ruido']):7.3f}   {int(r['aprendiendo']):3d}   {int(r['reaprender']):3d}")
    ap = os.path.join(rei, "alarmas.csv")
    if os.path.exists(ap):
        filas = open(ap, encoding="utf-8", errors="replace").read().strip().splitlines()[1:]
        print(f"   alarmas: {filas if filas else 'ninguna'}")

    # 4) FN / FP contra la referencia -----------------------------------------------------------
    print("\n4. Falsos negativos y positivos del arnés (con la clase de calidad del instante)")
    vp, fn, fp, faltan = ev.coincidir(refs, pc, TOL)
    cl = lambda n: clase.get(n // FS + 1, "?")[:1].upper()
    print(f"   referencia {len(refs)} | VP {vp} FN {fn} FP {fp}   (clases: V válida, A aprendiendo, S saturación, "
          f"R ruido, D desconectado)")
    print(f"   FN: {[(round(p / FS, 1), cl(p)) for p in faltan]}")
    usadas = set(); fps = []
    for d in pc:
        c = [j for j, r in enumerate(refs) if abs(r - d) <= TOL and j not in usadas]
        if c:
            usadas.add(min(c, key=lambda j: abs(refs[j] - d)))
        else:
            fps.append((round(d / FS, 2), cl(d)))
    print(f"   FP: {fps}")
    print("   Recordatorio: en A, S, R y D la referencia (heurística) no es confiable; el error puede ser suyo.")


if __name__ == "__main__":
    if len(_argv) != 2:
        sys.exit(__doc__)
    main(_argv[1])
