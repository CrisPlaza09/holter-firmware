#!/usr/bin/env python3
"""evaluar_deteccion.py — Evalúa la detección de latidos de una captura, con una referencia
independiente del Pan-Tompkins.

Uso:
  python tools/evaluar_deteccion.py capturas/NOMBRE                 (usa capturas/NOMBRE/reinyeccion)
  python tools/evaluar_deteccion.py capturas/NOMBRE --arnes OTRA/CARPETA --tol-ms 100

Antes hay que correr el arnés sobre la captura (escribe la carpeta reinyeccion/):
  arnes.exe capturas\\NOMBRE

Informa:
  1. Amplitud de la señal y márgenes respecto del rango lineal del ADC (~150–2450 mV con 11 dB) y
     de los umbrales de saturación del código (200 / 3050 mV).
  2. Recorte: rachas de muestras en el borde, su largo máximo y si alguna llega al umbral de
     saturación sostenida del detector (QRS_SAT_RACHA_MIN = 8).
  3. Referencia independiente: latidos encontrados directamente en el crudo (máximo de la
     desviación respecto de la línea base, con período refractario), sin usar el detector.
  4. Sensibilidad (Se) y predictividad positiva (P+) del detector contra esa referencia, en los
     segundos de calidad válida alejados ≥ 2 s de los no válidos (la referencia usa un umbral local
     de ±2 s y cerca del movimiento o del arranque deja de ser confiable); y, como dato, en todo el
     registro.
  5. Salud de los umbrales: THR1 frente a los picos de los QRS aceptados (el caso de divisor_01 antes
     de la v2.2: THR1 ~150 veces bajo los QRS y todos los "latidos" eran ondas T).
  6. Decisiones del detector por tipo y motivo, FC y RR.

La referencia es una heurística: sirve en señal limpia con QRS dominante, no en movimiento ni con
ondas T más grandes que el QRS. Revisar siempre el gráfico de etapas junto con este resumen.
"""
import argparse, csv, os, statistics as st, sys

FS = 250
RANGO_LINEAL = (150.0, 2450.0)        # ADC del ESP32 con 11 dB (recomendación de Espressif; verificar)
SAT_MIN, SAT_MAX = 200.0, 3050.0      # umbrales de saturación del código
RACHA_MIN = 8                         # QRS_SAT_RACHA_MIN (lib/qrs/qrs.h)
REFRACTARIO = int(0.25 * FS)          # 250 ms entre latidos de referencia


def leer(ruta):
    with open(ruta, newline="") as f:
        return list(csv.DictReader(f))


def rachas(x, cond):
    out, k, ini = [], 0, 0
    for i, v in enumerate(x):
        if cond(v):
            if k == 0:
                ini = i
            k += 1
        elif k:
            out.append((ini, k)); k = 0
    if k:
        out.append((ini, k))
    return out


def referencia(x, fuera):
    """Latidos de referencia: picos de |x − línea base| separados por al menos 250 ms.
    Línea base: mediana de 1 s. Umbral LOCAL: 0,7 × el percentil 99 de la desviación en una
    ventana de ±2 s alrededor de cada segundo (un umbral global lo fija el movimiento, que puede
    duplicar la amplitud del QRS, y la referencia terminaría encontrando solo artefactos)."""
    n = len(x)
    base = [0.0] * n
    for i0 in range(0, n, FS // 2):                     # mediana por ventanas de 1 s, paso 0,5 s
        seg = sorted(x[max(0, i0 - FS // 2): i0 + FS // 2])
        m = seg[len(seg) // 2]
        for i in range(i0, min(n, i0 + FS // 2)):
            base[i] = m
    d = [abs(v - b) for v, b in zip(x, base)]
    n_seg = (n + FS - 1) // FS
    umbral_seg = []
    for s_ in range(n_seg):
        w = sorted(d[max(0, (s_ - 2) * FS): min(n, (s_ + 3) * FS)])
        umbral_seg.append(0.7 * w[int(0.99 * (len(w) - 1))])
    refs, i = [], 0
    while i < n:
        if d[i] > umbral_seg[i // FS] and not fuera[i]:
            j_fin = min(n, i + int(0.10 * FS))              # el pico dentro de los 100 ms siguientes
            j = max(range(i, j_fin), key=lambda k: d[k])
            refs.append(j)
            i = j + REFRACTARIO
        else:
            i += 1
    return refs, base, st.median(umbral_seg)


def coincidir(refs, det, tol):
    """Empareja detecciones con referencias (cada referencia una sola vez). Devuelve (vp, fn, fp, faltan)."""
    usadas, vp = set(), 0
    for dpos in det:
        cand = [j for j, rpos in enumerate(refs) if abs(rpos - dpos) <= tol and j not in usadas]
        if cand:
            usadas.add(min(cand, key=lambda j: abs(refs[j] - dpos))); vp += 1
    faltan = [refs[j] for j in range(len(refs)) if j not in usadas]
    return vp, len(refs) - len(usadas), len(det) - vp, faltan


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("captura")
    ap.add_argument("--arnes", help="carpeta de salida del arnés (por omisión CAPTURA/reinyeccion)")
    ap.add_argument("--tol-ms", type=float, default=100.0, help="tolerancia de coincidencia (ms)")
    a = ap.parse_args()
    dir_arnes = a.arnes or os.path.join(a.captura, "reinyeccion")
    filas = leer(os.path.join(a.captura, "x.csv"))
    x = [float(r["valor"]) for r in filas]
    n0 = int(filas[0]["n"])
    fuera = [int(r.get("fuera", 0) or 0) != 0 for r in filas]
    n = len(x)
    avisos = []

    print(f"Captura {a.captura}: {n} muestras ({n / FS:.1f} s)\n")

    # 1. Amplitud y márgenes
    orden = sorted(x)
    base = orden[n // 2]
    p_alto, p_bajo = orden[int(0.999 * (n - 1))], orden[int(0.001 * (n - 1))]
    print("1. Amplitud")
    print(f"   línea base (mediana) {base:.0f} mV | mín {orden[0]:.0f} | máx {orden[-1]:.0f} | "
          f"p0,1 {p_bajo:.0f} | p99,9 {p_alto:.0f} mV")
    print(f"   por sobre la base: {orden[-1] - base:.0f} mV; por debajo: {base - orden[0]:.0f} mV")
    print(f"   margen hasta el rango lineal ({RANGO_LINEAL[0]:.0f}–{RANGO_LINEAL[1]:.0f} mV): "
          f"arriba {RANGO_LINEAL[1] - orden[-1]:+.0f} mV, abajo {orden[0] - RANGO_LINEAL[0]:+.0f} mV")
    if orden[-1] > RANGO_LINEAL[1]:
        avisos.append(f"la señal supera {RANGO_LINEAL[1]:.0f} mV: zona no lineal del ADC (verificar); "
                      "conviene reducir la amplitud en hardware")
    if abs(base - 1650) > 300:
        avisos.append(f"línea base en {base:.0f} mV, lejos de 1650: poco margen hacia el lado corto "
                      "(¿divisor a tierra?)")

    # 2. Recorte
    r = rachas(x, lambda v: v <= SAT_MIN or v >= SAT_MAX)
    largos = [k for _, k in r]
    print("\n2. Recorte (muestras ≤ 200 o ≥ 3050 mV)")
    if not r:
        print("   ninguno")
    else:
        hist = {}
        for k in largos:
            hist[k] = hist.get(k, 0) + 1
        sost = [(round((i + n0) / FS, 2), k) for i, k in r if k >= RACHA_MIN]
        print(f"   {len(r)} rachas, {sum(largos)} muestras; largo máximo {max(largos)} "
              f"(umbral de saturación sostenida: {RACHA_MIN})")
        print(f"   largos: {dict(sorted(hist.items()))}")
        if sost:
            print(f"   rachas sostenidas (≥ {RACHA_MIN}): {sost[:12]}{' …' if len(sost) > 12 else ''}")
        cortas = [k for k in largos if k < RACHA_MIN]
        if cortas and max(cortas) >= RACHA_MIN - 2:
            avisos.append(f"hay recortes breves de {max(cortas)} muestras, cerca del umbral {RACHA_MIN}: "
                          "revisar si latidos reales caen como saturación")

    # 3. Referencia
    refs, _, umbral = referencia(x, fuera)
    print(f"\n3. Referencia independiente: {len(refs)} latidos (umbral local, mediana {umbral:.0f} mV)")
    if len(refs) > 1:
        rr = [(b - a_) / FS for a_, b in zip(refs, refs[1:])]
        print(f"   FC de referencia (mediana de RR): {60 / st.median(rr):.1f} lpm")

    # 4–6. Detector (salida del arnés)
    if not os.path.isdir(dir_arnes):
        print(f"\nNo encuentro {dir_arnes}: correr el arnés sobre la captura para evaluar el detector.")
        return
    dec = leer(os.path.join(dir_arnes, "decisiones.csv"))
    seg = leer(os.path.join(dir_arnes, "segundos.csv"))
    umb = leer(os.path.join(dir_arnes, "umbrales.csv"))
    validos_todos = {int(float(s["t_s"])) - 1 for s in seg if s.get("clase") == "valida"}
    # La referencia usa un umbral local de ±2 s: solo es confiable si toda esa ventana está limpia.
    # Se evalúan los segundos válidos a ≥ 2 s de cualquier segundo no válido (arranque, movimiento).
    validos = {s_ for s_ in validos_todos if all(s_ + k in validos_todos for k in range(-2, 3))}
    det = [int(d["n_r"]) - n0 for d in dec if d["decision"] == "qrs" and d["n_r"]]
    tol = int(a.tol_ms / 1000 * FS)
    en_valido = lambda i: (i + n0) // FS in validos

    pct = lambda a_, b: f"{100 * a_ / b:.1f} %" if b else "—"
    print(f"\n4. Detector contra la referencia (tolerancia {a.tol_ms:.0f} ms)")
    # (a) segundos con calidad válida: la evaluación que cuenta
    vp, fn, fp, faltan = coincidir([k for k in refs if en_valido(k)], [k for k in det if en_valido(k)], tol)
    print(f"   en {len(validos)} s válidos (de {len(validos_todos)}; se excluyen los que están a < 2 s de uno no válido):")
    print(f"      VP {vp} · FN {fn} · FP {fp}  →  "
          f"Se = {pct(vp, vp + fn)}   P+ = {pct(vp, vp + fp)}")
    if faltan:
        t = [round((k + n0) / FS, 2) for k in faltan]
        print(f"   latidos de referencia sin detección (s): {t[:15]}{' …' if len(t) > 15 else ''}")
    if vp + fn and (vp / (vp + fn) < 0.97 or (vp + fp and vp / (vp + fp) < 0.97)):
        avisos.append(f"Se/P+ bajo el 97 % en los segundos válidos: revisar el gráfico de etapas en los tiempos listados")
    # (b) registro completo (incluye aprendizaje y segundos no válidos; en movimiento la referencia falla)
    vp2, fn2, fp2, _ = coincidir(refs, det, tol)
    print(f"   en todo el registro (incluye arranque y movimiento, donde la referencia no es confiable):")
    print(f"      VP {vp2} · FN {fn2} · FP {fp2}  →  "
          f"Se = {pct(vp2, vp2 + fn2)}   P+ = {pct(vp2, vp2 + fp2)}")
    if det and vp2 / len(det) < 0.5:
        avisos.append(f"menos de la mitad de los latidos aceptados ({vp2} de {len(det)}) coincide con un latido de "
                      "referencia: el detector está marcando otra cosa (¿ondas T?)")
    if not validos_todos:
        avisos.append("ningún segundo con calidad válida: la señal no sirvió o la calidad está mal clasificada")

    # 5. Umbrales: THR1 frente a la integración en los QRS REALES (los de la referencia), no en los
    #    aceptados: si el detector acepta ondas T, compararlo con ellas esconde el problema
    mwi = [float(r_["valor"]) for r_ in leer(os.path.join(dir_arnes, "mwi.csv"))]
    thr = [float(u["thr1"]) for u in umb[len(umb) // 4:]]           # sin el arranque
    picos_ref = [max(mwi[max(0, k - 10): k + 40]) for k in refs if k + 40 < len(mwi)]
    print("\n5. Umbrales")
    if picos_ref and thr:
        razon = st.median(thr) / st.median(picos_ref)
        print(f"   THR1 mediana {st.median(thr):.0f} | integración en los QRS de referencia (mediana) "
              f"{st.median(picos_ref):.0f} | razón {razon:.3f} (lo normal: ~0,15–0,40)")
        if razon < 0.05:
            avisos.append("THR1 muy por debajo de los QRS reales: umbrales colapsados (como divisor_01 antes de v2.2)")
        elif razon > 0.6:
            avisos.append("THR1 muy cerca de los QRS reales: riesgo de perder latidos pequeños")
    if not det:
        avisos.append("el detector no aceptó ningún latido")

    # 6. Decisiones, FC y RR
    cuenta = {}
    for d in dec:
        clave = d["decision"] + (f" ({d['motivo']})" if d.get("motivo") else "")
        cuenta[clave] = cuenta.get(clave, 0) + 1
    print("\n6. Decisiones del detector:", dict(sorted(cuenta.items(), key=lambda t: -t[1])))
    sat_validos = sum(1 for d in dec if d.get("motivo") == "saturacion"
                      and (int(d["n_candidato"]) - n0) // FS in validos_todos)
    if sat_validos > 2:
        avisos.append(f"{sat_validos} candidatos descartados por saturación en segundos de calidad válida: "
                      "¿recorte sostenido en los latidos?")
    fcs = [float(s["fc_lpm"]) for s in seg if s.get("fc_valida") == "1"]
    clases = {}
    for s in seg:
        clases[s.get("clase", "?")] = clases.get(s.get("clase", "?"), 0) + 1
    print(f"   calidad por segundo: {clases}")
    if fcs:
        print(f"   FC válida en {len(fcs)} de {len(seg)} s: mediana {st.median(fcs):.1f} lpm, rango {min(fcs):.1f}–{max(fcs):.1f}")
    if len(det) > 1:
        rr = [(b - a_) * 1000 / FS for a_, b in zip(det, det[1:])]
        med = st.median(rr)
        raros = [(round((det[i + 1] + n0) / FS, 2), round(v)) for i, v in enumerate(rr) if abs(v - med) > 0.3 * med]
        print(f"   RR: mediana {med:.0f} ms, mín {min(rr):.0f}, máx {max(rr):.0f}; fuera de ±30 %: {raros[:10]}")

    print("\nAvisos:" if avisos else "\nSin avisos.")
    for av in avisos:
        print("  ⚠ " + av)


if __name__ == "__main__":
    main()
