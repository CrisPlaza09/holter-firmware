"""analizar_calibracion.py — Calibración de las razones R_s / R_d contra un monitor comercial (V8).

Reemplaza el análisis a mano de tools/calibrar_razones.cpp (que sigue sirviendo para una curva suelta):
lee referencia.csv y las curvas medicion_N.csv de una carpeta, reproduce el análisis del firmware con
tools/oscilometria.py (coincide con lib/osc a ±0,1 mmHg; la fs se estima como en medicion_pa.cpp) y
entrega, en un solo informe:

  1. por par: PAS/PAD del Holter con las razones vigentes, la referencia, la diferencia y las razones
     ideales R_s*, R_d* (las que harían que el firmware devuelva exactamente la referencia);
  2. acuerdo Holter − referencia: media, DE, mediana, IC 95 % de la media y límites de Bland-Altman;
  3. ¿son compatibles las razones vigentes con los datos? prueba t de una muestra sobre R* e IC 95 %;
  4. validación cruzada dejando fuera una PERSONA (o un par, si todas son de la misma persona);
  5. cuántos pares harían falta para estimar R con un IC 95 % de ±0,05;
  6. la regla de decisión (fijada ANTES de tomar los datos nuevos; CONTINUAR_V7_2.md §3.4).

R* por inversión del firmware (corrige a calibrar_razones.cpp). La envolvente A_s y su máximo no dependen
de R; el firmware busca el PRIMER cruce de R·A_max caminando desde la PAM. Esa función P(R) es monótona
(no creciente para la PAS, no decreciente para la PAD), así que R* se obtiene por bisección y siempre
cumple P(R*) ≈ referencia. calibrar_razones.cpp interpolaba A_s en la presión de referencia, que solo es
la inversa si A_s es monótona: en el par 4 del 13-11 la envolvente tiene una meseta entre 72 y 80 mmHg
y su R_d* = 0,704 devolvía PAD 78,3 en vez de 76. Si la referencia cae en un salto de P(R) (la PAD o
la PAS no pueden valer exactamente eso con ninguna R), se informa el "residuo" P(R*) − referencia.

referencia.csv (una fila por medición del Holter):
  medicion        N de medicion_N.csv
  valida          si / no (no = se excluye, con la razón en `nota`)
  holter_pas, holter_pad      lo que informó la portátil (se verifica con --verificar)
  monitor_pas, monitor_pad    lectura del monitor (antes del Holter en el protocolo R-T-R)
  monitor2_pas, monitor2_pad  OPCIONAL: lectura del monitor después del Holter. Si está, la referencia
                              es el promedio de las dos y se informa |R1 − R2| (ruido del monitor + cambio
                              real de la presión entre las dos)
  persona         OPCIONAL: identificador (P1, P2…). Sin la columna, todas son la misma persona
Columnas extra se ignoran.

Uso (desde la raíz del repo; requiere numpy, pandas y scipy, como oscilometria.py):
  python tools/analizar_calibracion.py mediciones/calibracion
  python tools/analizar_calibracion.py mediciones/calibracion --rs 0.55 --rd 0.65   (otras razones)
  python tools/analizar_calibracion.py mediciones/calibracion --verificar           (PAS/PAD == log)
"""
import os
import sys
import csv
import argparse
import numpy as np
from scipy import stats

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oscilometria as O  # noqa: E402

R_S_VIGENTE, R_D_VIGENTE = 0.50, 0.70      # lib/osc/osc.cpp (OSC_R_S, OSC_R_D)
SEMI_ANCHO_OBJETIVO = 0.05                 # IC 95 % deseado para R (punto 5)
MIN_PARES, MIN_PERSONAS = 8, 2             # regla de decisión (punto 6)


# ------------------------------------------------------------------ análisis de una curva

def fs_firmware(t_s):
    """Como intervalo_ms() de lib/medicion_pa: media de los intervalos a ±25 % de su mediana."""
    d = np.diff(np.round(t_s * 1000.0))
    med = np.median(d)
    sel = d[(d >= 0.75 * med) & (d <= 1.25 * med)]
    return 1000.0 / (sel.mean() if len(sel) else med)


def envolvente(ruta):
    """Envolvente de la medición tal como la ve el firmware: P y A_s ordenadas por presión."""
    t, p, _ = O.cargar(ruta)
    fs = fs_firmware(t)
    p = np.round(p * 1000.0) / 1000.0                 # el buffer del firmware redondea a 0,001 mmHg
    i0, i1 = O.buscar_desinflado(p, fs)
    r = O.analizar(p[i0:i1], fs)
    if "As" not in r:
        raise ValueError(f"{ruta}: el análisis no llegó a la envolvente ({r['codigo']})")
    return dict(P=np.array(r["P"]), As=np.array(r["As"]), amax=r["a_max"], imax=r["flanco_bajo"],
                codigo=r["codigo"], fs=fs, pulso=r.get("pulso_lpm"))


def presion_con(e, R, lado):
    """PAS (lado=+1) o PAD (lado=−1) que devuelve el firmware con la razón R. None si no cruza."""
    return O.cruce(e["P"], e["As"], R * e["amax"], e["imax"], lado)


def razon_ideal(e, p_ref, lado):
    """R* tal que presion_con(e, R*, lado) ≈ p_ref, por bisección sobre la función monótona P(R).
    Devuelve (R*, residuo = P(R*) − p_ref)."""
    def f(R):                                     # creciente en R: −PAS y +PAD
        v = presion_con(e, R, lado)
        if v is None:                             # no cruza: más allá del extremo del segmento
            v = e["P"][-1] if lado > 0 else e["P"][0]
        return v
    lo, hi = 1e-3, 0.999
    g = (lambda R: p_ref - f(R)) if lado > 0 else (lambda R: f(R) - p_ref)
    if g(lo) > 0 or g(hi) < 0:                   # la referencia está fuera del rango alcanzable
        R = lo if g(lo) > 0 else hi
        return R, f(R) - p_ref
    for _ in range(60):
        m = 0.5 * (lo + hi)
        if g(m) < 0:
            lo = m
        else:
            hi = m
    R = hi if abs(f(hi) - p_ref) <= abs(f(lo) - p_ref) else lo
    return R, f(R) - p_ref


# ------------------------------------------------------------------ datos

def num(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return None


def leer(carpeta):
    filas = []
    with open(os.path.join(carpeta, "referencia.csv"), newline="", encoding="utf-8") as f:
        for d in csv.DictReader(f):
            if d.get("valida", "si").strip().lower() not in ("si", "sí", "s", "1", "true"):
                continue
            r1 = (num(d["monitor_pas"]), num(d["monitor_pad"]))
            r2 = (num(d.get("monitor2_pas")), num(d.get("monitor2_pad")))
            dos = r2[0] is not None and r2[1] is not None
            ref = ((r1[0] + r2[0]) / 2, (r1[1] + r2[1]) / 2) if dos else r1
            filas.append(dict(n=int(d["medicion"]), persona=(d.get("persona") or "P1").strip(),
                              holter=(num(d.get("holter_pas")), num(d.get("holter_pad"))),
                              ref=ref, r1=r1, r2=r2 if dos else None,
                              e=envolvente(os.path.join(carpeta, f"medicion_{int(d['medicion'])}.csv"))))
    return filas


# ------------------------------------------------------------------ estadística

def resumen(x):
    """media, DE, mediana, IC 95 % de la media (t de Student) y límites de Bland-Altman (±1,96 DE)."""
    x = np.asarray(x, float)
    n = len(x)
    m, s = x.mean(), (x.std(ddof=1) if n > 1 else float("nan"))
    t = stats.t.ppf(0.975, n - 1) if n > 1 else float("nan")
    return dict(n=n, media=m, de=s, mediana=float(np.median(x)), ic=(m - t * s / np.sqrt(n), m + t * s / np.sqrt(n)),
                loa=(m - 1.96 * s, m + 1.96 * s))


def ic_de(s, n):
    """IC 95 % de la DE poblacional (chi-cuadrado, n − 1 grados de libertad)."""
    gl = n - 1
    return s * np.sqrt(gl / stats.chi2.ppf(0.975, gl)), s * np.sqrt(gl / stats.chi2.ppf(0.025, gl))


def pares_necesarios(s, h=SEMI_ANCHO_OBJETIVO):
    """Menor n con t_{0,975; n−1} · s / √n ≤ h."""
    for n in range(3, 500):
        if stats.t.ppf(0.975, n - 1) * s / np.sqrt(n) <= h:
            return n
    return None


def errores(filas, rs, rd):
    ep, ed = [], []
    for f in filas:
        pas, pad = presion_con(f["e"], rs, +1), presion_con(f["e"], rd, -1)
        ep.append(float("nan") if pas is None else pas - f["ref"][0])
        ed.append(float("nan") if pad is None else pad - f["ref"][1])
    return np.array(ep), np.array(ed)


def validacion_cruzada(filas, estimador=np.median):
    """Deja fuera un grupo (persona; o par si hay una sola persona), estima R con el resto y mide el
    error en el grupo dejado fuera."""
    personas = sorted({f["persona"] for f in filas})
    grupos = personas if len(personas) > 1 else [f["n"] for f in filas]
    clave = (lambda f: f["persona"]) if len(personas) > 1 else (lambda f: f["n"])
    ep, ed, detalle = [], [], []
    for g in grupos:
        resto = [f for f in filas if clave(f) != g]
        fuera = [f for f in filas if clave(f) == g]
        rs = float(estimador([f["rs"] for f in resto]))
        rd = float(estimador([f["rd"] for f in resto]))
        a, b = errores(fuera, rs, rd)
        ep += list(a); ed += list(b)
        detalle.append((g, rs, rd, a, b))
    return np.array(ep), np.array(ed), detalle, ("persona" if len(personas) > 1 else "par")


# ------------------------------------------------------------------ informe

def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("carpeta")
    ap.add_argument("--rs", type=float, default=R_S_VIGENTE)
    ap.add_argument("--rd", type=float, default=R_D_VIGENTE)
    ap.add_argument("--verificar", action="store_true",
                    help="falla si la PAS/PAD reproducida con 0,50/0,70 difiere > 0,15 mmHg de la del log")
    a = ap.parse_args()

    filas = leer(a.carpeta)
    if not filas:
        sys.exit("sin pares válidos en referencia.csv")
    for f in filas:
        f["rs"], f["res_s"] = razon_ideal(f["e"], f["ref"][0], +1)
        f["rd"], f["res_d"] = razon_ideal(f["e"], f["ref"][1], -1)
        a1, b1 = presion_con(f["e"], f["rs"] + 0.05, +1), presion_con(f["e"], f["rs"] - 0.05, +1)
        a2, b2 = presion_con(f["e"], f["rd"] + 0.05, -1), presion_con(f["e"], f["rd"] - 0.05, -1)
        f["sens_s"] = (a1 - b1) / 0.1 if a1 is not None and b1 is not None else float("nan")
        f["sens_d"] = (a2 - b2) / 0.1 if a2 is not None and b2 is not None else float("nan")

    personas = sorted({f["persona"] for f in filas})
    print(f"\n{len(filas)} pares válidos, {len(personas)} persona(s): {', '.join(personas)}"
          f" · razones evaluadas R_s = {a.rs:.3f}, R_d = {a.rd:.3f}\n")

    # 1. por par
    ep, ed = errores(filas, a.rs, a.rd)
    print(" par  pers.  Holter PAS/PAD   ref PAS/PAD   dif PAS  dif PAD   R_s*   R_d*  "
          "dPAS/dR_s dPAD/dR_d  |R1−R2| PAS/PAD")
    fallo = False
    for f, x, y in zip(filas, ep, ed):
        hp, hd = presion_con(f["e"], a.rs, +1), presion_con(f["e"], a.rd, -1)
        r12 = (f"{abs(f['r1'][0] - f['r2'][0]):.0f}/{abs(f['r1'][1] - f['r2'][1]):.0f}" if f["r2"] else "—")
        marca = ""
        if abs(f["res_s"]) > 0.5 or abs(f["res_d"]) > 0.5:
            marca = f"  (residuo R*: {f['res_s']:+.1f}/{f['res_d']:+.1f} mmHg: envolvente con meseta)"
        print(f" {f['n']:>3}  {f['persona']:>5}  {hp:6.1f}/{hd:5.1f}   {f['ref'][0]:6.1f}/{f['ref'][1]:5.1f}"
              f"   {x:+6.1f}   {y:+6.1f}   {f['rs']:.3f}  {f['rd']:.3f}   {f['sens_s']:7.0f}   {f['sens_d']:7.0f}"
              f"    {r12}{marca}")
        if a.verificar and None not in f["holter"]:
            dp, dd = presion_con(f["e"], R_S_VIGENTE, +1) - f["holter"][0], presion_con(f["e"], R_D_VIGENTE, -1) - f["holter"][1]
            if abs(dp) > 0.15 or abs(dd) > 0.15:
                print(f"      VERIFICACIÓN FALLA: difiere del log en {dp:+.2f}/{dd:+.2f} mmHg"); fallo = True
    print("   (dP/dR en mmHg por unidad de R: con 50 mmHg/unidad, un error de 0,1 en R mueve 5 mmHg)")

    # 2. acuerdo
    print("\nAcuerdo Holter − referencia (mmHg)")
    for nom, x in (("PAS", ep), ("PAD", ed)):
        r = resumen(x)
        lo, hi = ic_de(r["de"], r["n"]) if r["n"] > 1 else (float("nan"),) * 2
        print(f"  {nom}: media {r['media']:+.1f} ± DE {r['de']:.1f} (IC 95 % de la DE {lo:.1f}–{hi:.1f})"
              f" · mediana {r['mediana']:+.1f} · IC 95 % media [{r['ic'][0]:+.1f}, {r['ic'][1]:+.1f}]"
              f" · Bland-Altman [{r['loa'][0]:+.1f}, {r['loa'][1]:+.1f}]")
    print("  (ISO 81060-2 pide media ≤ 5 y DE ≤ 8 con 85 sujetos: esto es una comparación preliminar)")

    # 3. compatibilidad de las razones vigentes
    print("\nRazones ideales R* (prueba t de una muestra contra las vigentes)")
    sug = {}
    for nom, clave, h0 in (("R_s", "rs", R_S_VIGENTE), ("R_d", "rd", R_D_VIGENTE)):
        x = np.array([f[clave] for f in filas])
        r = resumen(x)
        t = (r["media"] - h0) / (r["de"] / np.sqrt(r["n"])) if r["n"] > 1 else float("nan")
        p = 2 * stats.t.sf(abs(t), r["n"] - 1) if r["n"] > 1 else float("nan")
        excluye = not (r["ic"][0] <= h0 <= r["ic"][1])
        sug[clave] = (r["mediana"], excluye, r["de"])
        print(f"  {nom}*: media {r['media']:.3f}, mediana {r['mediana']:.3f}, DE {r['de']:.3f}, IC 95 % media"
              f" [{r['ic'][0]:.2f}, {r['ic'][1]:.2f}] · vigente {h0:.2f}: t = {t:+.2f}, p = {p:.2f}"
              f" → {'EXCLUIDA por el IC' if excluye else 'compatible con los datos'}")

    # 4. validación cruzada
    print("\nValidación cruzada (R = mediana de los R* del resto)")
    cp, cd, det, unidad = validacion_cruzada(filas)
    for g, rs, rd, x, y in det:
        print(f"  sin {unidad} {g}: R_s {rs:.3f}, R_d {rd:.3f} → error PAS {', '.join(f'{v:+.1f}' for v in x)}"
              f" · PAD {', '.join(f'{v:+.1f}' for v in y)}")
    rp, rd_ = resumen(cp), resumen(cd)
    vp, vd = resumen(ep), resumen(ed)
    print(f"  fuera de muestra: PAS {rp['media']:+.1f} ± {rp['de']:.1f}, PAD {rd_['media']:+.1f} ± {rd_['de']:.1f}"
          f"   (vigentes: PAS {vp['media']:+.1f} ± {vp['de']:.1f}, PAD {vd['media']:+.1f} ± {vd['de']:.1f};"
          f" las vigentes no se ajustaron con estos datos, así que también son fuera de muestra)")

    # 5. tamaño de muestra
    print(f"\nPares necesarios para IC 95 % de ±{SEMI_ANCHO_OBJETIVO} en R, si la DE de R* sigue igual:"
          f" R_s {pares_necesarios(sug['rs'][2])}, R_d {pares_necesarios(sug['rd'][2])}")

    # 6. regla de decisión
    n_ok = len(filas) >= MIN_PARES and len(personas) >= MIN_PERSONAS
    print("\nRegla de decisión (CONTINUAR_V7_2.md §3.4): cambiar una razón solo si"
          f" (a) ≥ {MIN_PARES} pares de ≥ {MIN_PERSONAS} personas, (b) el IC 95 % de R* excluye la vigente"
          " y (c) la validación cruzada no empeora la DE del error.")
    for nom, clave, vig, ev, ec in (("R_s", "rs", R_S_VIGENTE, vp, rp), ("R_d", "rd", R_D_VIGENTE, vd, rd_)):
        med, excluye, _ = sug[clave]
        cambia = n_ok and excluye and ec["de"] <= ev["de"]
        print(f"  {nom}: {'CAMBIAR a ' + format(med, '.2f') if cambia else f'mantener {vig:.2f}'}"
              f"  [(a) {'sí' if n_ok else 'no'} · (b) {'sí' if excluye else 'no'} ·"
              f" (c) {'sí' if ec['de'] <= ev['de'] else 'no'}]")
    print()
    if fallo:
        sys.exit(1)


if __name__ == "__main__":
    main()
