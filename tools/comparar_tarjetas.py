#!/usr/bin/env python3
"""comparar_tarjetas.py — Compara la sesión de la portátil con la del nodo cuidador (V11.4).

Prueba offline del histórico por BLE, sin cargar al cuidador: lee el ECG (y el DETECTOR) de las dos
microSD, casilla por casilla, y dice para cada seq si está en las dos e idéntico, solo en una, distinto
o en ninguna. Con --png dibuja el ECG de las dos tarjetas, una sobre otra, con los huecos marcados
(y, opcionalmente, el corte y la reconexión de la demo).

Uso:
  python tools/comparar_tarjetas.py E:\\S0002 F:\\cuidador\\S0002
  python tools/comparar_tarjetas.py E:\\S0002 F:\\cuidador\\S0002 --png demo.png --desde 0 --hasta 120 \\
         --corte 30 --reconexion 45

Notas:
  - En el cuidador, una casilla que nunca recibió puede tener cualquier contenido (se escribe por
    posición): cuenta como "no está" si no pasa magic, CRC, flujo, seq y sesión.
  - Las casillas en cero de la portátil son huecos (reinicio: 60 seq; tarjeta ausente).
"""
import argparse
import glob
import os
import struct
import sys
import zlib

CAB = struct.Struct("<IBBHIQHBBBBHI")        # cabecera_bloque_t, 32 B
MAGIC, FORMATO = 0x52544C48, 1
POR_ARCHIVO = 3600
FLUJOS = {"ECG": (0, 532), "DET": (3, 128), "PRE": (1, 532), "EVT": (2, 512)}


def bloque(datos, flujo, seq):
    """Bytes significativos del bloque si la casilla es válida para (flujo, seq); si no, None."""
    if len(datos) < 32 or not datos.strip(b"\0"):
        return None
    magic, ver, fl, fs, s, t0, n, bi, cal, fe, calv, ses, crc = CAB.unpack_from(datos)
    largo = 32 + n * bi
    if magic != MAGIC or ver != FORMATO or fl != flujo or s != seq or largo > len(datos):
        return None
    cab0 = bytearray(datos[:32]); cab0[28:32] = b"\0\0\0\0"
    if zlib.crc32(bytes(cab0) + datos[32:largo]) & 0xFFFFFFFF != crc:
        return None
    return datos[:largo]


def leer_flujo(carpeta, prefijo):
    """{seq: bytes del bloque} con los bloques válidos del flujo en la carpeta de la sesión."""
    flujo, casilla = FLUJOS[prefijo]
    out = {}
    for ruta in sorted(glob.glob(os.path.join(carpeta, f"{prefijo}*.BIN"))):
        base = os.path.basename(ruta)
        try:
            indice = int(base[len(prefijo):len(prefijo) + 5])
        except ValueError:
            continue
        with open(ruta, "rb") as f:
            datos = f.read()
        for k in range(len(datos) // casilla):
            seq = indice * POR_ARCHIVO + k
            b = bloque(datos[k * casilla:(k + 1) * casilla], flujo, seq)
            if b is not None:
                out[seq] = b
    return out


def tramos(nums):
    out = []
    for n in sorted(nums):
        if out and n == out[-1][1] + 1:
            out[-1][1] = n
        else:
            out.append([n, n])
    return [tuple(t) for t in out]


def texto(ts, maximo=8):
    if not ts:
        return "ninguno"
    p = [f"{a}" if a == b else f"{a}–{b} ({b - a + 1})" for a, b in ts[:maximo]]
    return ", ".join(p) + (f" … y {len(ts) - maximo} más" if len(ts) > maximo else "")


def comparar(port, cuid):
    """Clasifica cada seq entre 0 y el mayor de las dos tarjetas."""
    tope = max(list(port) + list(cuid) + [-1])
    r = {"iguales": [], "distintos": [], "solo_portatil": [], "solo_cuidador": [], "ninguna": []}
    for s in range(tope + 1):
        a, b = port.get(s), cuid.get(s)
        if a is not None and b is not None:
            r["iguales" if a == b else "distintos"].append(s)
        elif a is not None:
            r["solo_portatil"].append(s)
        elif b is not None:
            r["solo_cuidador"].append(s)
        else:
            r["ninguna"].append(s)
    return r


def muestras(b):
    n = struct.unpack_from("<H", b, 20)[0]
    return struct.unpack_from(f"<{n}h", b, 32)


def graficar(port, cuid, desde, hasta, corte, reconexion, ruta):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    fig, ejes = plt.subplots(2, 1, figsize=(12, 5.5), sharex=True)
    for eje, datos, titulo, color in ((ejes[0], port, "microSD de la portátil", "#1d2b3a"),
                                      (ejes[1], cuid, "microSD del nodo cuidador (vivo + histórico)", "#2f6f62")):
        for s in range(desde, hasta + 1):
            b = datos.get(s)
            if b is None:
                eje.axvspan(s, s + 1, color="#f3d9d3", lw=0)
                continue
            y = muestras(b)
            eje.plot([s + i / len(y) for i in range(len(y))], y, color=color, lw=0.6)
        eje.set_title(titulo, fontsize=10, loc="left")
        eje.set_ylabel("cuentas del ADC")
        for x, txt in ((corte, "cuidador apagado"), (reconexion, "reconexión")):
            if x is not None:
                eje.axvline(x, color="#b3261e", ls="--", lw=1)
                eje.text(x, eje.get_ylim()[1], f" {txt}", color="#b3261e", fontsize=8, va="top")
    ejes[1].set_xlabel("segundos de registro (seq ECG; 1 bloque = 1 s)")
    ejes[1].set_xlim(desde, hasta + 1)
    fig.tight_layout()
    fig.savefig(ruta, dpi=150)
    print(f"gráfico: {ruta}  (sombreado = no está en esa tarjeta)")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("portatil", help="carpeta de la sesión en la tarjeta de la portátil (p. ej. E:\\S0002)")
    ap.add_argument("cuidador", help="carpeta de la misma sesión en el cuidador (p. ej. F:\\cuidador\\S0002)")
    ap.add_argument("--png", help="guardar el gráfico del ECG de las dos tarjetas")
    ap.add_argument("--desde", type=int, help="primer seq del gráfico (por defecto el primero con datos)")
    ap.add_argument("--hasta", type=int, help="último seq del gráfico (por defecto el último)")
    ap.add_argument("--corte", type=float, help="seq en que se apagó el cuidador (línea en el gráfico)")
    ap.add_argument("--reconexion", type=float, help="seq en que volvió (línea en el gráfico)")
    a = ap.parse_args(argv)

    for c in (a.portatil, a.cuidador):
        if not os.path.isdir(c):
            sys.exit(f"no existe la carpeta {c}")
    falla = False
    port_ecg = None
    cuid_ecg = None
    for prefijo in ("ECG", "DET"):
        port, cuid = leer_flujo(a.portatil, prefijo), leer_flujo(a.cuidador, prefijo)
        if prefijo == "ECG":
            port_ecg, cuid_ecg = port, cuid
        r = comparar(port, cuid)
        print(f"\n{prefijo}: portátil {len(port)} bloques, cuidador {len(cuid)} bloques")
        print(f"  idénticos en las dos ........ {len(r['iguales'])}")
        print(f"  distintos ................... {len(r['distintos'])}   {texto(tramos(r['distintos']))}")
        print(f"  solo en la portátil (faltan en el cuidador) {len(r['solo_portatil'])}   {texto(tramos(r['solo_portatil']))}")
        print(f"  solo en el cuidador ......... {len(r['solo_cuidador'])}   {texto(tramos(r['solo_cuidador']))}")
        print(f"  en ninguna (huecos) ......... {len(r['ninguna'])}   {texto(tramos(r['ninguna']))}")
        if r["distintos"]:
            falla = True
    print("\nRESULTADO:", "FALLA (bloques distintos con el mismo seq)" if falla else
          "OK: todo lo que tiene el cuidador es idéntico a la portátil")
    if a.png:
        todos = sorted(set(port_ecg) | set(cuid_ecg))
        if not todos:
            sys.exit("no hay ECG que graficar")
        desde = a.desde if a.desde is not None else todos[0]
        hasta = a.hasta if a.hasta is not None else todos[-1]
        graficar(port_ecg, cuid_ecg, desde, hasta, a.corte, a.reconexion, a.png)
    return 1 if falla else 0


if __name__ == "__main__":
    sys.exit(main())
