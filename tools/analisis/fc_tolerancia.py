#!/usr/bin/env python3
"""Error de la FC reportada según FC_TOLERANCIA (regla de validación de RR de lib/fc).

Uso (después de correr el arnés sobre cada captura):
    python tools/analisis/fc_tolerancia.py capturas/sin_divisor_02 capturas/respiracion_02 ...
    python tools/analisis/fc_tolerancia.py --fallas capturas/...     (agrega latidos perdidos y dobles)

Referencia del error: media simple de los RR de la misma ventana de 10 s (60/media(RR)), válida
cuando los latidos son reales (Se = P+ = 100 % en la captura). Necesita g++ y lib/fc del proyecto.
Al arrancar valida el harness contra segundos.csv del arnés: la diferencia debe ser 0,00 lpm."""
import sys, os, re, subprocess, tempfile, shutil
import numpy as np

RAIZ = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
TOLERANCIAS = [0.20, 0.30, 0.35, 0.40, 0.50]


def compilar(tol, tmp):
    d = os.path.join(tmp, f"t{tol:.2f}"); os.makedirs(d, exist_ok=True)
    h = open(os.path.join(RAIZ, "lib", "fc", "fc.h"), encoding="utf-8").read()
    h2, n = re.subn(r"(#define\s+FC_TOLERANCIA\s+)[0-9.]+f", rf"\g<1>{tol}f", h)
    if n != 1:
        sys.exit("No encuentro '#define FC_TOLERANCIA <x>f' en lib/fc/fc.h")
    open(os.path.join(d, "fc.h"), "w", encoding="utf-8").write(h2)
    # fc.cpp se copia junto al fc.h modificado: con #include "fc.h" el compilador busca primero en la
    # carpeta del archivo que incluye, y usaría el fc.h original de lib/fc.
    shutil.copy(os.path.join(RAIZ, "lib", "fc", "fc.cpp"), os.path.join(d, "fc.cpp"))
    exe = os.path.join(d, "h.exe" if os.name == "nt" else "h")
    r = subprocess.run(["g++", "-std=c++17", "-O2", "-I" + d,
                        os.path.join(os.path.dirname(os.path.abspath(__file__)), "fc_harness.cpp"),
                        os.path.join(d, "fc.cpp"), "-o", exe], capture_output=True, text=True)
    if r.returncode:
        sys.exit("g++ falló:\n" + r.stderr)
    compilada = float(subprocess.run([exe, "--tol"], capture_output=True, text=True).stdout)
    if abs(compilada - tol) > 1e-6:
        sys.exit(f"El harness compiló con FC_TOLERANCIA={compilada}, no {tol}: revisar los includes")
    return exe


def pares(carpeta, destino):
    p = os.path.join(carpeta, "reinyeccion", "decisiones.csv")
    if not os.path.exists(p):
        sys.exit(f"Falta {p}: corre antes  .\\arnes.exe {carpeta}")
    d = np.genfromtxt(p, delimiter=",", names=True, dtype=None, encoding="utf-8", ndmin=1)
    q = d[d["decision"] == "qrs"]
    with open(destino, "w") as f:
        f.write("\n".join(f"{int(n)} {int(float(r))}" for n, r in zip(q["n"], q["n_r"])))
    return len(q)


def validar(exe, carpeta, pf, nseg):
    out = subprocess.run([exe, pf, str(nseg), "0", "v"], capture_output=True, text=True).stdout.split("\n")
    mio = {int(l.split()[0]): (int(l.split()[1]), float(l.split()[2])) for l in out if l.strip()}
    seg = np.genfromtxt(os.path.join(carpeta, "reinyeccion", "segundos.csv"), delimiter=",", names=True,
                        dtype=None, encoding="utf-8", ndmin=1)
    dm, ok = 0.0, True
    for r in seg:
        v, fc = mio[int(r["t_s"])]
        ok &= bool(r["fc_valida"]) == bool(v)
        if r["fc_valida"] and v:
            dm = max(dm, abs(float(r["fc_lpm"]) - fc))
    return ok, dm


def main(args):
    fallas = "--fallas" in args
    carpetas = [a for a in args if not a.startswith("--")]
    if not carpetas:
        sys.exit(__doc__)
    tmp = tempfile.mkdtemp()
    try:
        exes = {t: compilar(t, tmp) for t in TOLERANCIAS}
        datos = {}
        for c in carpetas:
            nombre = os.path.basename(os.path.normpath(c)); pf = os.path.join(tmp, nombre + ".p")
            n = pares(c, pf)
            nseg = int(round(len(open(os.path.join(c, "x.csv")).read().splitlines()) - 1) / 250)
            ok, dm = validar(exes[0.20], c, pf, nseg)
            print(f"{nombre}: {n} latidos; harness vs arnés a 0,20: validez coincide={ok}, "
                  f"máx |dif FC| = {dm:.2f} lpm" + ("" if dm < 0.05 and ok else "   ⚠ NO reproduce el arnés"))
            datos[nombre] = (pf, nseg)
        for modo in ([0, 1] if fallas else [0]):
            print("\n" + ("Con fallas inyectadas (8 % perdidos + 6 % dobles)" if modo else
                          "Latidos reales: segundos con |error| > 2 lpm  (máx |error| lpm)"))
            print("   tol   " + "".join(f"{n[:22]:>26}" for n in datos))
            for t in TOLERANCIAS:
                fila = f"  {t:.2f}   "
                for n, (pf, nseg) in datos.items():
                    o = subprocess.run([exes[t], pf, str(nseg), str(modo)], capture_output=True, text=True).stdout.split()
                    tot, mx, med, gt2 = int(o[0]), float(o[1]), float(o[2]), int(o[3])
                    fila += f"{(100*gt2/tot if tot else 0):>16.0f} % ({mx:4.1f})   "
                print(fila + ("   ← actual" if t == 0.20 else ""))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main(sys.argv[1:])
