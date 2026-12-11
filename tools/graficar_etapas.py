#!/usr/bin/env python3
"""graficar_etapas.py — Grafica cada etapa del QRS desde una carpeta de guardar_qrs.py.

Uso:
  python graficar_etapas.py capturas/reposo_cris_01
  python graficar_etapas.py capturas/reposo_cris_01 --desde 10 --hasta 20
  python graficar_etapas.py capturas/reposo_cris_01 --guardar figura.png
"""
import argparse, os
import numpy as np
import matplotlib.pyplot as plt

ap = argparse.ArgumentParser()
ap.add_argument("carpeta")
ap.add_argument("--desde", type=float, default=None)
ap.add_argument("--hasta", type=float, default=None)
ap.add_argument("--guardar", default=None, help="guardar la figura en vez de mostrarla")
a = ap.parse_args()


def leer(nombre, texto=False):
    ruta = os.path.join(a.carpeta, nombre)
    return np.genfromtxt(ruta, delimiter=",", names=True, dtype=None if texto else float,
                         encoding="utf-8", ndmin=1)


def ventana(t):
    m = np.ones(len(t), bool)
    if a.desde is not None: m &= t >= a.desde
    if a.hasta is not None: m &= t <= a.hasta
    return m


etapas = [("x.csv", "1. Crudo (mV)"), ("ma.csv", "2. Promedio móvil"),
          ("bp.csv", "3. Pasa-banda 5–15 Hz"), ("cuadrado.csv", "4. Derivada²"),
          ("mwi.csv", "5. Integración 150 ms")]
fig, ejes = plt.subplots(len(etapas), 1, sharex=True, figsize=(11, 9))
datos = {}
for ax, (arch, titulo) in zip(ejes, etapas):
    d = leer(arch)
    datos[arch] = d
    m = ventana(d["t_s"])
    ax.plot(d["t_s"][m], d["valor"][m], lw=0.8)
    ax.set_ylabel(titulo, rotation=0, ha="right", fontsize=9)
    ax.grid(alpha=0.3)

# Umbral y candidatos sobre la integración
u = leer("umbrales.csv")
m = ventana(u["t_s"])
ejes[-1].plot(u["t_s"][m], u["thr1"][m], lw=1, label="THR1")
dec = leer("decisiones.csv", texto=True)
for tipo, marca in [("qrs", "o"), ("ruido", "x"), ("onda_t", "s"), ("artefacto", "^")]:
    s = dec[dec["decision"] == tipo] if len(dec) else dec
    if len(s):
        tc = s["t_candidato_s"].astype(float)
        mm = ventana(tc)
        ejes[-1].plot(tc[mm], s["pico"].astype(float)[mm], marca, ms=5, ls="none", label=tipo)
ejes[-1].legend(fontsize=8, loc="upper right")

# Picos R estimados sobre el crudo
lat = leer("latidos.csv")
x = datos["x.csv"]
if len(lat):
    idx = np.searchsorted(x["n"], lat["n_r"])
    ok = (idx < len(x)) & ventana(lat["t_r_s"])
    ejes[0].plot(lat["t_r_s"][ok], x["valor"][idx[ok]], "v", ms=5, ls="none", label="R estimado")
    ejes[0].legend(fontsize=8, loc="upper right")

ejes[-1].set_xlabel("tiempo (s)")
fig.tight_layout()
if a.guardar:
    fig.savefig(a.guardar, dpi=200)
    print(f"Figura guardada en {a.guardar}")
else:
    plt.show()
