#!/usr/bin/env python3
"""modelo_qrs.py — Modelo de referencia en Python del detector QRS del firmware.

Replica paso a paso lib/qrs/qrs.cpp y lib/fc/fc.cpp (mismos coeficientes,
ventanas y reglas) para:
  1. probar el algoritmo sobre registros reales (D1–D3, MIT-BIH) y graficar;
  2. comparar latido a latido contra la salida del firmware.

Uso:
  python modelo_qrs.py registro.csv                 # una columna de muestras a 250 Hz
  python modelo_qrs.py registro.json --clave ecg    # JSON: lista o {clave: lista}
  python modelo_qrs.py registro.csv --comparar latidos_c.txt   # índices R del firmware
Opciones: --fs 250 (solo 250 está soportado), --graficar
"""
import argparse, json, sys
import numpy as np

FS = 250
SOS = np.array([[0.013359200028, 0.026718400056, 0.013359200028, 1.0, -1.681353856955, 0.779892143960],
                [1.0, -2.0, 1.0, 1.0, -1.879593595876, 0.898709887792]])
N_MA, N_INT, SEMI, REFRAC, VENT_T, APREND, SIN_LAT, RET_R = 5, 38, 25, 50, 90, 500, 750, 12


def detectar(x):
    """Devuelve (índices R, bp, mwi). Misma lógica, mismo orden de operaciones que qrs.cpp."""
    x = np.asarray(x, dtype=np.float64)
    n_tot = len(x)
    # 1. promedio móvil con cebado (buffer lleno con x[0])
    xp = np.concatenate([np.full(N_MA - 1, x[0]), x])
    x_ma = np.convolve(xp, np.ones(N_MA) / N_MA, mode="valid")
    # 2. pasa-banda con estado en régimen para x[0] (cebado)
    from scipy.signal import sosfilt, sosfilt_zi
    zi = sosfilt_zi(SOS) * x_ma[0]
    bp, _ = sosfilt(SOS, x_ma, zi=zi)
    # 3. derivada de 5 puntos (historia cebada con el régimen, ≈ bp[0])
    bph = np.concatenate([np.full(4, bp[0]), bp])
    d = (2 * bph[4:] + bph[3:-1] - bph[1:-3] - 2 * bph[:-4]) / 8.0
    # 4-5. cuadrado e integración (buffer inicial en cero)
    sq = np.concatenate([np.zeros(N_INT - 1), d * d])
    mwi = np.convolve(sq, np.ones(N_INT) / N_INT, mode="valid")
    dabs = np.abs(d)

    r = []
    aprendiendo, n_ini, n_apr = True, 0, 0
    apr_max = apr_suma = 0.0; apr_n = 0
    spki = npki = thr = 0.0
    hay_qrs, ultimo, pend_ult = False, 0, 0.0
    for n in range(n_tot):
        if aprendiendo:
            if n - n_ini >= N_INT:
                apr_max = max(apr_max, mwi[n]); apr_suma += mwi[n]; apr_n += 1
            if n - n_apr >= APREND and apr_n > 0:
                spki, npki = 0.25 * apr_max, 0.5 * apr_suma / apr_n
                thr = npki + 0.25 * (spki - npki)
                aprendiendo, hay_qrs, ultimo = False, False, n
            continue
        if n - ultimo > SIN_LAT:
            aprendiendo, n_apr, n_ini = True, n, n - N_INT
            apr_max = apr_suma = 0.0; apr_n = 0; hay_qrs = False
            continue
        if n - n_ini < 2 * SEMI + N_INT:
            continue
        k = n - SEMI
        v = mwi[k]
        if v <= 0 or np.any(mwi[k - SEMI:k] >= v) or np.any(mwi[k + 1:k + SEMI + 1] > v):
            continue
        if v <= thr:
            npki = 0.125 * v + 0.875 * npki; thr = npki + 0.25 * (spki - npki); continue
        if hay_qrs and k - ultimo < REFRAC:
            continue
        pend = dabs[k - N_INT + 1:k + 1].max()
        if hay_qrs and k - ultimo < VENT_T and pend < 0.5 * pend_ult:
            npki = 0.125 * v + 0.875 * npki; thr = npki + 0.25 * (spki - npki); continue
        spki = 0.125 * v + 0.875 * spki; thr = npki + 0.25 * (spki - npki)
        hay_qrs, ultimo, pend_ult = True, k, pend
        # igual que el C: se recorre desde k hacia atrás y gana el primer máximo
        atras = np.abs(bp[k - N_INT - 2:k + 1])[::-1]
        r.append(k - int(np.argmax(atras)) - RET_R)
    return np.array(r), bp, mwi


def fc(r, ventana_s=10):
    """FC (lpm) con la misma validación que fc.cpp sobre los últimos `ventana_s` segundos."""
    r = np.asarray(r)
    if len(r) < 2:
        return None
    r = r[r >= r[-1] - ventana_s * FS]
    rr = np.diff(r)
    if len(rr) == 0:
        return None
    med = np.median(rr)
    ok = (rr >= 63) & (rr <= 500) & (np.abs(rr - med) <= 0.2 * med)
    return 60.0 * FS / rr[ok].mean() if ok.sum() >= 4 else None


def cargar(ruta, clave):
    if ruta.endswith(".json"):
        with open(ruta) as f:
            d = json.load(f)
        return np.asarray(d[clave] if isinstance(d, dict) else d, dtype=float)
    return np.loadtxt(ruta, delimiter=",", ndmin=2)[:, 0]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("registro"); ap.add_argument("--clave", default="ecg")
    ap.add_argument("--comparar"); ap.add_argument("--graficar", action="store_true")
    a = ap.parse_args()
    x = cargar(a.registro, a.clave)
    r, bp, mwi = detectar(x)
    print(f"{len(x)} muestras ({len(x) / FS:.1f} s), {len(r)} latidos")
    f = fc(r)
    print(f"FC (últimos 10 s): {f:.1f} lpm" if f else "FC inválida")
    if a.comparar:
        rc = np.loadtxt(a.comparar, dtype=int, ndmin=1)
        iguales = len(r) == len(rc) and np.all(np.abs(r - rc) <= 1)
        print(f"Firmware: {len(rc)} latidos. Coincidencia (±1 muestra): {'SÍ' if iguales else 'NO'}")
        if not iguales:
            sys.exit(1)
    if a.graficar:
        import matplotlib.pyplot as plt
        t = np.arange(len(x)) / FS
        fig, ax = plt.subplots(3, 1, sharex=True, figsize=(12, 7))
        ax[0].plot(t, x, lw=.7); ax[0].plot(r / FS, x[np.clip(r, 0, len(x) - 1)], "rv"); ax[0].set_ylabel("crudo")
        ax[1].plot(t, bp, lw=.7); ax[1].set_ylabel("pasa-banda")
        ax[2].plot(t, mwi, lw=.7); ax[2].set_ylabel("integración"); ax[2].set_xlabel("t (s)")
        plt.tight_layout(); plt.show()


if __name__ == "__main__":
    main()
