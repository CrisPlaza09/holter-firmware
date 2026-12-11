#!/usr/bin/env python3
"""sintonizar_pi.py — Identifica la planta del inflado y calcula las ganancias del PI (V6).

Entrada: logs del monitor de prueba_inflado_v6 (o portatil_v6 con 'c'), con las líneas
    N,t_ms,mmHg,ref,u,duty,fase,bloqueo   fase: 1 inflando, 2 desinflando (pitutito), 3 purgando;
                                          bloqueo: 1 si la solenoide aísla al pitutito

Identificación (comando 'i' o 'iNN': bomba a duty FIJO, ref = 0). Modelo de lib/inflado_pi.h:
    dp/dt = K_d − a_i·p      inflando a duty d fijo (K_d = caudal a ese duty, en mmHg/s; a_i = fuga
                             mientras se infla: ≈ 0 con el pitutito bloqueado)
    dp/dt = −a·p             desinflando por el pitutito (bomba apagada, bloqueo abierto)
  1. a (pitutito): del desinflado (fase 2, duty 0) entre 150 y 35 mmHg, por mínimos cuadrados de
     ln p vs t (desinflado exponencial; las oscilaciones cardíacas se promedian).
  2. K_d y a_i: del inflado (fase 1, duty = d) sobre 40 mmHg (brazalete ya ajustado), con la forma
     integral, que no deriva el ruido:  p(t) − p(t0) = K_d·(t − t0) − a_i·∫p dt
     → mínimos cuadrados con dos regresores.
  3. Con dos o más duties: K_d = α·d + β → zona muerta u_min = −β/α y K = K_d(d = 1) = α + β.
     Con un solo duty se supone u_min (--u-min, 0,25 por defecto).
  4. Ganancias por asignación de polos (inflado_pi.h), con la fuga del INFLADO:
         Kp = (2ζω − a_i)/K,   Ki = ω²/K

Evaluación (medición con el PI, ref > 0): error de seguimiento entre 40 y 170 mmHg, tasa media,
tiempo hasta el objetivo, presión máxima y duty máximo.

Uso:
    python3 tools/sintonizar_pi.py logs/ident_70.log logs/ident_40.log [--omega 1 --zeta 1]
    python3 tools/sintonizar_pi.py logs/medicion_pi.log          (evaluación)
    --graficar   dibuja cada archivo (requiere matplotlib)
"""
import argparse
import math
import sys


def leer(archivo):
    filas = []
    with open(archivo, encoding="utf-8", errors="replace") as f:
        for linea in f:
            i = linea.find("N,")
            if i < 0:
                continue
            partes = linea[i:].strip().split(",")
            if len(partes) < 7:
                continue
            try:
                t, p, ref, u, duty, fase = (float(partes[1]) / 1000.0, float(partes[2]), float(partes[3]),
                                            float(partes[4]), int(partes[5]), int(partes[6]))
            except ValueError:
                continue
            filas.append((t, p, ref, u, duty, fase))   # la columna 8 (bloqueo) es informativa
    return filas


def recta_origen(x, y):
    sxx = sum(v * v for v in x)
    return sum(a * b for a, b in zip(x, y)) / sxx if sxx else float("nan")


def estimar_a(filas):
    pts = [(t, p) for t, p, _, _, duty, fase in filas if fase == 2 and duty == 0 and 35.0 <= p <= 150.0]
    if len(pts) < 20:
        return float("nan"), len(pts)
    n = len(pts)
    mt = sum(t for t, _ in pts) / n
    ml = sum(math.log(p) for _, p in pts) / n
    num = sum((t - mt) * (math.log(p) - ml) for t, p in pts)
    den = sum((t - mt) ** 2 for t, _ in pts)
    return -num / den, n


def estimar_kd(filas):
    """K_d y a_i del inflado a duty fijo: y = K_d·x1 − a_i·x2 (x1 = Δt, x2 = ∫p dt)."""
    inf = [(t, p, duty) for t, p, _, _, duty, fase in filas if fase == 1 and duty > 0 and p >= 40.0]
    if len(inf) < 10:
        return float("nan"), float("nan"), 0, 0
    duties = sorted({d for _, _, d in inf})
    d = max(duties, key=lambda k: sum(1 for x in inf if x[2] == k))
    pts = [(t, p) for t, p, dd in inf if dd == d]
    t0, p0 = pts[0]
    x1, x2, y, integ = [], [], [], 0.0
    for (ta, pa), (tb, pb) in zip(pts, pts[1:]):
        integ += 0.5 * (pa + pb) * (tb - ta)
        x1.append(tb - t0); x2.append(integ); y.append(pb - p0)
    s11 = sum(v * v for v in x1); s22 = sum(v * v for v in x2); s12 = sum(a * b for a, b in zip(x1, x2))
    s1y = sum(a * b for a, b in zip(x1, y)); s2y = sum(a * b for a, b in zip(x2, y))
    det = s11 * s22 - s12 * s12
    if abs(det) < 1e-12:
        return recta_origen(x1, y), 0.0, d, len(pts)
    kd = (s1y * s22 - s2y * s12) / det
    ai = -(s11 * s2y - s12 * s1y) / det
    return kd, ai, d, len(pts)


def margen_de_fase(K, a, kp, ki, retardo):  # a: fuga al inflar
    """Margen de fase (grados) de L(s) = K(kp·s + ki)/(s(s + a))·e^(−s·retardo), por barrido."""
    w_c, mejor = None, 1e9
    w = 0.01
    while w < 100:
        mag = K * math.hypot(kp * w, ki) / (w * math.hypot(w, a))
        if abs(math.log(mag)) < mejor:
            mejor, w_c = abs(math.log(mag)), w
        w *= 1.01
    fase = math.degrees(math.atan2(kp * w_c, ki) - math.pi / 2 - math.atan2(w_c, a) - w_c * retardo)
    return 180.0 + fase, w_c


def evaluar(nombre, filas, objetivo):
    pi = [(t, p, ref, u, duty) for t, p, ref, u, duty, fase in filas if fase == 1 and ref > 0]
    if not pi:
        return False
    err = [ref - p for _, p, ref, _, _ in pi if 40.0 <= p <= 170.0]
    rms = math.sqrt(sum(e * e for e in err) / len(err)) if err else float("nan")
    t_ini = filas[0][0]
    t_obj = next((t for t, p, *_ in filas if p >= objetivo), None)
    p_max = max(p for _, p, *_ in filas)
    a60 = next(((t, p) for t, p, *_ in pi if p >= 60), None)
    a160 = next(((t, p) for t, p, *_ in pi if p >= 160), None)
    tasa = (a160[1] - a60[1]) / (a160[0] - a60[0]) if a60 and a160 and a160[0] > a60[0] else float("nan")
    print(f"{nombre}: medición con el PI")
    print(f"  seguimiento de la rampa (40–170 mmHg): error rms {rms:.2f} mmHg, máx {max(map(abs, err)) if err else 0:.1f}")
    print(f"  tasa media 60→160 mmHg: {tasa:.1f} mmHg/s")
    print(f"  objetivo {objetivo:.0f} mmHg " + (f"a los {t_obj - t_ini:.1f} s" if t_obj else "NO alcanzado"))
    print(f"  presión máxima {p_max:.1f} mmHg (sobrepaso {p_max - objetivo:+.1f}) · duty máx {max(d for *_, d in pi)}/255")
    sobre40 = [d for _, p, _, _, d in pi if p >= 40.0]
    sat = sum(1 for d in sobre40 if d == 255) / max(1, len(sobre40))
    if sat > 0.3:
        print(f"  ATENCIÓN: sobre 40 mmHg la bomba estuvo a fondo el {100 * sat:.0f} % del tiempo: la rampa es muy rápida para esta bomba")
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--omega", type=float, default=0.5, help="rad/s (0,5: la bomba no sigue el pulso, inflado_pi.h)")
    ap.add_argument("--zeta", type=float, default=1.0)
    ap.add_argument("--u-min", type=float, default=0.25, help="zona muerta si hay un solo duty")
    ap.add_argument("--v-rampa", type=float, default=3.0)
    ap.add_argument("--objetivo", type=float, default=180.0)
    ap.add_argument("--retardo", type=float, default=0.13, help="s: HX711 (~87 ms) + retención (~44 ms)")
    ap.add_argument("--graficar", action="store_true")
    args = ap.parse_args()

    datos = []
    for archivo in args.logs:
        filas = leer(archivo)
        if not filas:
            print(f"{archivo}: sin líneas N (¿CSV activado con 'c'?)")
            continue
        if evaluar(archivo, filas, args.objetivo):
            continue
        datos.append((archivo, filas))
        if args.graficar:
            graficar(archivo, filas)
    if not datos:
        return

    # a: de todos los desinflados (un archivo puede no tenerlo: con poco duty no se llega al objetivo
    # y se aborta por tiempo, con purga rápida). Promedio ponderado por lecturas.
    estim_a = [estimar_a(f) for _, f in datos]
    validos = [(x, n) for x, n in estim_a if not math.isnan(x)]
    if not validos:
        print("Ningún log tiene desinflado con la bomba apagada (fase 2): no se puede estimar a")
        return
    a = sum(x * n for x, n in validos) / sum(n for _, n in validos)
    ident = []          # (duty 0–1, K_d, a_i)
    for (archivo, filas), (a_d, na) in zip(datos, estim_a):
        kd, ai, d, nk = estimar_kd(filas)
        print(f"{archivo}: identificación con duty {d}/255 ({100 * d / 255:.0f} %)")
        if not math.isnan(a_d):
            print(f"  pitutito: a = {a_d:.4f} 1/s (τ = {1 / a_d:.1f} s) con {na} lecturas")
        else:
            print("  sin desinflado por el pitutito (¿abortó por tiempo?): se usa la a de los otros logs")
        print(f"  inflado: K_d = {kd:.2f} mmHg/s, fuga al inflar a_i = {ai:.4f} 1/s, con {nk} lecturas sobre 40 mmHg")
        if not math.isnan(kd):
            ident.append((d / 255.0, kd, ai))
    a_i = max(0.0, sum(x[2] for x in ident) / len(ident)) if ident else 0.0
    print(f"\nPitutito (desinflado): a = {a:.4f} 1/s (τ = {1 / a:.1f} s) · fuga al inflar: a_i = {a_i:.4f} 1/s"
          + ("  ← ¿el bloqueo no cierra?" if a_i > 0.3 * a else ""))

    if not ident:
        return
    if len({round(x[0], 3) for x in ident}) >= 2:
        n = len(ident)
        md = sum(x[0] for x in ident) / n
        mk = sum(x[1] for x in ident) / n
        alfa = sum((x[0] - md) * (x[1] - mk) for x in ident) / sum((x[0] - md) ** 2 for x in ident)
        beta = mk - alfa * md
        u_min = max(0.0, -beta / alfa)
        K = alfa + beta
        print(f"Caudal vs duty: K_d = {alfa:.2f}·d {beta:+.2f}  →  zona muerta u_min = {u_min:.2f}, K (a fondo) = {K:.2f} mmHg/s")
    else:
        d, kd, _ = ident[0]
        u_min = args.u_min
        K = kd / ((d - u_min) / (1 - u_min))
        print(f"Un solo duty: con u_min = {u_min:.2f} supuesta, K (a fondo) = {K:.2f} mmHg/s "
              "(identificar con un segundo duty para medir la zona muerta)")

    kp = (2 * args.zeta * args.omega - a_i) / K
    ki = args.omega ** 2 / K
    pm, wc = margen_de_fase(K, a_i, kp, ki, args.retardo)
    u_180 = (args.v_rampa + a_i * args.objetivo) / K
    print(f"\nPlanta al inflar: dp/dt = {K:.2f}·u − {a_i:.4f}·p")
    print(f"PI con ω = {args.omega} rad/s, ζ = {args.zeta}:  Kp = {kp:.4f} 1/mmHg,  Ki = {ki:.4f} 1/(mmHg·s)")
    print(f"  cruce {wc:.2f} rad/s, margen de fase ≈ {pm:.0f}° con {1000 * args.retardo:.0f} ms de retardo")
    print(f"  error de seguimiento en régimen a_i·v/(K·Ki) = {a_i * args.v_rampa / (K * ki):.2f} mmHg")
    print(f"  desinflado de {args.objetivo:.0f} a 30 mmHg por el pitutito: τ·ln({args.objetivo:.0f}/30) = "
          f"{math.log(args.objetivo / 30) / a:.0f} s")
    print(f"  duty necesario al llegar a {args.objetivo:.0f} con {args.v_rampa:.0f} mmHg/s: u = {u_180:.2f}"
          + ("  ← NO alcanzable: bajar la rampa" if u_180 > 0.9 else ""))
    if u_180 > 0.9:
        print(f"  rampa máxima recomendada: {0.9 * K - a * args.objetivo:.1f} mmHg/s")
    print("\nplatformio.ini, sección [v6]:")
    print(f"    -D PI_KP={kp:.4f} -D PI_KI={ki:.4f} -D BOMBA_U_MIN={u_min:.2f}")


def graficar(nombre, filas):
    try:
        import matplotlib.pyplot as plt
    except ImportError:
        print("  (sin matplotlib: no se grafica)")
        return
    t = [f[0] for f in filas]
    fig, ej = plt.subplots(2, 1, sharex=True, figsize=(8, 5))
    ej[0].plot(t, [f[1] for f in filas], label="presión")
    if any(f[2] > 0 for f in filas):
        ej[0].plot(t, [f[2] if f[2] > 0 else float("nan") for f in filas], "--", label="referencia")
    ej[0].set_ylabel("mmHg"); ej[0].legend()
    ej[1].plot(t, [f[4] / 2.55 for f in filas]); ej[1].set_ylabel("bomba (%)"); ej[1].set_xlabel("t (s)")
    fig.suptitle(nombre)
    plt.show()


if __name__ == "__main__":
    sys.exit(main())
