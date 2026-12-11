"""extraer_curvas.py — Saca las curvas de presión de un log de la portátil (V8).

Con el CSV activado ('c' por serie), portatil_v7 imprime en cada medición
    # CAPTURA INICIO nombre=v5_003 k=… offset=…
    C,t_ms,crudo,mmHg            (una línea por lectura)
    # CAPTURA FIN: …
y después "#presión N: PAS/PAD mmHg (PAM …)" o "#presión N: sin resultado …". Este script escribe cada
captura como medicion_<n>.csv ("t_ms,crudo,mmHg", el formato de tools/oscilometria.py y de
tools/analizar_calibracion.py), numeradas desde --desde, e imprime el resultado del Holter de cada una
para copiarlo a referencia.csv. Las líneas que no son de la captura se ignoran.

Uso:
  python tools/extraer_curvas.py logs/device-monitor-261120-101500.log mediciones/calibracion --desde 6
"""
import argparse
import os
import re

RE_INI = re.compile(r"# CAPTURA INICIO")
RE_FIN = re.compile(r"# CAPTURA FIN")
RE_C = re.compile(r"^C,(\d+),(-?\d+),(-?[\d.]+)\s*$")
RE_RES = re.compile(r"#presi[oó]n \d+: (\d+)/(\d+) mmHg \(PAM (\d+)\), FC (\d+)")
RE_SIN = re.compile(r"#presi[oó]n \d+: sin resultado (.*)")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("log")
    ap.add_argument("carpeta")
    ap.add_argument("--desde", type=int, default=1, help="número de la primera medicion_N.csv")
    a = ap.parse_args()
    os.makedirs(a.carpeta, exist_ok=True)
    n, filas, pendiente = a.desde, None, None
    with open(a.log, encoding="utf-8", errors="replace") as f:
        for linea in f:
            linea = linea.rstrip("\r\n")
            if RE_INI.search(linea):
                filas = []
                continue
            if filas is not None:
                m = RE_C.match(linea)
                if m:
                    filas.append(m.groups())
                elif RE_FIN.search(linea):
                    ruta = os.path.join(a.carpeta, f"medicion_{n}.csv")
                    if os.path.exists(ruta):
                        raise SystemExit(f"{ruta} ya existe: usar otro --desde")
                    with open(ruta, "w", encoding="utf-8") as g:
                        g.write("t_ms,crudo,mmHg\n")
                        g.writelines(",".join(r) + "\n" for r in filas)
                    pendiente = (n, len(filas))
                    n, filas = n + 1, None
                continue
            if pendiente:
                m, s = RE_RES.search(linea), RE_SIN.search(linea)
                if m or s:
                    k, muestras = pendiente
                    txt = (f"Holter {m.group(1)}/{m.group(2)} (PAM {m.group(3)}), FC {m.group(4)}" if m
                           else f"sin resultado {s.group(1)}")
                    print(f"medicion_{k}.csv  {muestras} lecturas  {txt}")
                    pendiente = None
    if filas is not None:
        print("aviso: el log termina dentro de una captura (sin '# CAPTURA FIN'): no se guardó")


if __name__ == "__main__":
    main()
