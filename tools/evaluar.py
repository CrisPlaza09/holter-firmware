#!/usr/bin/env python3
"""
Error del algoritmo oscilométrico contra el monitor de referencia — Grupo 11 · IEE2913 (PRE-5)

    python tools/evaluar.py mediciones/resumen.csv
    python tools/evaluar.py mediciones/resumen.csv --reanalizar     # vuelve a correr el algoritmo
                                                                     # sobre cada CSV (p. ej. tras
                                                                     # cambiar oscilometria.py)

Usa las filas que tienen referencia (ref <PAS> <PAD> en capturar.py). Por medición imprime
osc − referencia, y al final el error medio y la desviación estándar de PAS y PAD, que es lo que
pide ISO 81060-2 como referencia (media ≤ 5 mmHg, DE ≤ 8 mmHg; esa norma exige 85 personas y
auscultación: con pocas mediciones esto es una indicación, no una validación).

La "PAM de referencia" se calcula como PAD + (PAS − PAD)/3: el monitor comercial no la entrega,
así que esa comparación es solo una prueba de coherencia, no un error.
"""
import csv
import os
import sys
import statistics as st

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def num(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    ruta = sys.argv[1]
    reanalizar = "--reanalizar" in sys.argv
    carpeta = os.path.dirname(os.path.abspath(ruta))
    with open(ruta, newline="", encoding="utf-8") as f:
        filas = list(csv.DictReader(f))

    if reanalizar:
        import oscilometria
        for fl in filas:
            r = oscilometria.analizar_archivo(os.path.join(carpeta, fl["archivo"]))
            fl["codigo_osc"] = r["codigo"]
            for k, c in (("pam", "PAM_osc"), ("pas", "PAS_osc"), ("pad", "PAD_osc")):
                fl[c] = "" if r.get(k) is None else f"{r[k]:.1f}"

    eS, eD = [], []
    print(f"{'medición':24s} {'código':14s} {'PAS osc/ref':>13s} {'PAD osc/ref':>13s} "
          f"{'ePAS':>6s} {'ePAD':>6s} {'PAM osc/fórmula':>17s}")
    sin_ref = fallidas = 0
    for fl in filas:
        ps, pd_ = num(fl.get("PAS_ref")), num(fl.get("PAD_ref"))
        if ps is None or pd_ is None:
            sin_ref += 1
            continue
        cod = fl.get("codigo_osc") or "—"
        s, d, m = num(fl.get("PAS_osc")), num(fl.get("PAD_osc")), num(fl.get("PAM_osc"))
        if cod != "ok" or s is None or d is None:
            fallidas += 1
            print(f"{fl['nombre'][:24]:24s} {cod:14s} {'—':>13s} {'—':>13s}")
            continue
        eS.append(s - ps)
        eD.append(d - pd_)
        pam_f = pd_ + (ps - pd_) / 3
        print(f"{fl['nombre'][:24]:24s} {cod:14s} {s:6.0f}/{ps:<6.0f} {d:6.0f}/{pd_:<6.0f} "
              f"{s - ps:+6.1f} {d - pd_:+6.1f} {m:8.0f}/{pam_f:<8.0f}")

    print(f"\n{len(eS)} mediciones válidas con referencia, {fallidas} con el análisis fallido, "
          f"{sin_ref} sin referencia.")
    if fallidas:
        print("Las fallidas cuentan para el informe: un equipo que no entrega resultado obliga a repetir.")
    if len(eS) >= 2:
        for nom, e in (("PAS", eS), ("PAD", eD)):
            print(f"  {nom}: error medio {st.mean(e):+.1f} mmHg   DE {st.stdev(e):.1f} mmHg   "
                  f"máx |e| {max(abs(x) for x in e):.1f} mmHg")
        print("  (ISO 81060-2 como referencia: |media| ≤ 5 y DE ≤ 8 mmHg)")
        if len(eS) < 5:
            print("  Con menos de 5 mediciones la DE es muy incierta: tómala como orden de magnitud.")


if __name__ == "__main__":
    main()
