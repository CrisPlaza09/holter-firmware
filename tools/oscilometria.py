"""oscilometria.py — Referencia Python del módulo lib/osc (v2, "modo firmware"). Holter v4 · presión.

Implementa EXACTAMENTE la misma especificación que lib/osc/osc.cpp, para verificar el
firmware latido a latido (test_osc, con los datos de generar_test_osc.py) y explorar variantes.

Diferencias con la versión exploratoria v1 (CONTEXTO_ALGORITMO_PRESION.md, anexo A):
  - Se filtra SOLO el segmento de medición (desinflado), como en el firmware: el buffer de
    la portátil no contiene el inflado. v1 filtraba el registro completo.
  - Medianas y promedios móviles con los bordes REPLICADOS. v1 usaba scipy.signal.medfilt,
    que rellena con ceros: en los extremos la mediana caía al mínimo de la ventana.
  - Solo se analiza el desinflado (medir en el inflado sigue sin decidirse).

Uso:
    python oscilometria.py mediciones/*.csv            # resultado por archivo
    python oscilometria.py captura.csv --latidos       # además, la tabla de latidos
    python oscilometria.py captura.csv --graficar      # figura captura_osc.png junto al CSV
Requiere numpy, pandas y scipy.
"""
import sys
import numpy as np
import pandas as pd
from scipy.signal import butter, filtfilt, find_peaks

# --- Parámetros: deben coincidir con lib/osc/osc.h ---------------------------------
FC_PRESION_HZ = 0.4          # pasa-bajos: presión del brazalete
BANDA_HZ = (0.5, 4.0)        # pasa-banda: oscilaciones
DIST_MIN_S = 0.45            # separación mínima entre picos (133 lpm)
R_S, R_D = 0.50, 0.70        # razones características
PICO_REL_MIN = 0.25          # pico débil: subida < 0,25 × la mayor de sus dos vecinas
RECHAZO_REL = 2.0            # latido atípico: A ≥ 2 × mediana de sus 4 vecinos
MIN_LATIDOS = 6
MIN_LATIDOS_FLANCO = 4       # latidos a cada lado del máximo de la envolvente
A_MIN_MMHG = 0.15            # amplitud máxima mínima para aceptar la envolvente
MAX_RECHAZADOS = 0.15        # fracción de latidos atípicos sobre la que se declara movimiento
MAX_IRREGULARIDAD = 0.12     # RMS(A − A_s)/A_max sobre el que se declara movimiento
P_FIN_MMHG = 30.0            # fin del segmento al analizar un registro completo
ASENTAMIENTO_S = 1.0


def cargar(ruta):
    d = pd.read_csv(ruta, comment="#")
    t = d.t_ms.values / 1000.0
    return t, d.mmHg.values.astype(float), 1.0 / np.median(np.diff(t))


def buscar_desinflado(p, fs):
    """[i0, i1): desde 1 s después del máximo hasta que la presión baja de P_FIN_MMHG."""
    imax = int(np.argmax(p))
    i0 = imax + int(ASENTAMIENTO_S * fs)
    bajo = np.where(p[i0:] < P_FIN_MMHG)[0]
    i1 = i0 + int(bajo[0]) if len(bajo) else len(p)
    return i0, i1


def mediana_movil(x, k):
    h = k // 2
    xp = np.pad(x, h, mode="edge")
    return np.array([np.median(xp[i:i + k]) for i in range(len(x))])


def mediana_vecinos(x):
    """Mediana de los 4 latidos más cercanos (2 a cada lado; en los bordes, los 4 primeros o
    últimos), sin incluir al propio latido."""
    L = len(x)
    y = np.empty(L)
    for i in range(L):
        s = min(max(i - 2, 0), L - 5)
        y[i] = np.median([x[j] for j in range(s, s + 5) if j != i])
    return y


def media_movil(x, k):
    h = k // 2
    xp = np.pad(x, h, mode="edge")
    return np.array([np.mean(xp[i:i + k]) for i in range(len(x))])


def subidas(o, picos):
    """Subida de cada pico desde el mínimo que lo precede (desde el pico anterior, o desde el
    inicio para el primero)."""
    S = []
    for k, b in enumerate(picos):
        a = picos[k - 1] if k > 0 else 0
        S.append(o[b] - o[a:b + 1].min())
    return S


def podar_picos_debiles(o, picos):
    """Quita, de a uno y empezando por el más débil, los picos cuya subida es menor que
    PICO_REL_MIN veces la de AMBOS vecinos (la menor de las dos): son ruido en la cola
    diastólica, frecuente con FC baja, cuando entre latidos queda más de DIST_MIN_S de cola
    plana. Se exige que ambos vecinos sean mayores para que un artefacto grande no arrastre
    a los latidos normales que lo rodean."""
    picos = list(picos)
    while len(picos) >= 3:
        S = subidas(o, picos)
        peor, rel_peor = -1, PICO_REL_MIN
        for k in range(len(picos)):
            if k == 0:
                vec = S[1]
            elif k == len(picos) - 1:
                vec = S[k - 1]
            else:
                vec = min(S[k - 1], S[k + 1])
            if vec > 0 and S[k] < rel_peor * vec:
                peor, rel_peor = k, S[k] / vec
        if peor < 0:
            break
        del picos[peor]
    return picos


def pulso(rr, fs):
    """60 / promedio de los intervalos a ≤ 20 % de la mediana. A 11,5 Hz cada intervalo está
    cuantizado a 87 ms (≈ ±4 lpm a 75 lpm): la mediana sola salta entre dos valores, el
    promedio no (mismo argumento que en lib/fc). rr en muestras; la condición 5·|rr − m| ≤ m
    es exacta, así C y Python aceptan los mismos intervalos."""
    m = np.median(rr)
    v = rr[5 * np.abs(rr - m) <= m]
    return float(60.0 * fs / np.mean(v))


def cruce(P, As, nivel, desde, paso):
    """Recorre As desde 'desde' con 'paso' (+1 hacia presiones altas, −1 hacia bajas) e
    interpola linealmente la presión donde As baja de 'nivel'. None si no cruza."""
    prev, i = desde, desde + paso
    while 0 <= i < len(P):
        if As[i] < nivel:
            return P[prev] + (nivel - As[prev]) * (P[i] - P[prev]) / (As[i] - As[prev])
        prev, i = i, i + paso
    return None


def analizar(p, fs):
    """p: segmento de medición (mmHg). Devuelve un dict con el mismo contenido que osc_resultado_t."""
    r = {"codigo": "ok", "fs": fs}
    b, a = butter(2, FC_PRESION_HZ, "low", fs=fs)
    pc = filtfilt(b, a, p)
    b, a = butter(2, BANDA_HZ, "band", fs=fs)
    o = filtfilt(b, a, p)
    picos, _ = find_peaks(o, distance=max(1, int(DIST_MIN_S * fs)))
    picos = podar_picos_debiles(o, picos)
    L = []
    for k in range(1, len(picos)):
        i0, i1 = picos[k - 1], picos[k]
        L.append((i1, pc[i1], o[i1] - o[i0:i1 + 1].min(), i1 - i0))      # rr en muestras
    r["n_latidos"] = len(L)
    if len(L) < MIN_LATIDOS:
        r["codigo"] = "pocos_latidos"
        return r
    L = np.array(L)
    L = L[np.argsort(L[:, 1], kind="stable")]            # por presión ascendente
    A = L[:, 2]
    ok = A < RECHAZO_REL * np.maximum(mediana_vecinos(A), 1e-6)
    r["n_rechazados"] = int((~ok).sum())
    L = L[ok]
    P, A = L[:, 1], L[:, 2]
    As = media_movil(mediana_movil(A, 3), 3)
    imax = int(np.argmax(As))
    amax = float(As[imax])
    r.update(n_validos=len(P), a_max=amax, pam=float(P[imax]),
             pulso_lpm=pulso(L[:, 3], fs),
             tasa_mmhg_s=float((L[-1, 1] - L[0, 1]) / abs(L[-1, 0] - L[0, 0]) * fs),
             flanco_alto=len(P) - 1 - imax, flanco_bajo=imax,
             idx=L[:, 0].astype(int).tolist(), P=P.tolist(), A=A.tolist(), As=As.tolist())
    r["irregularidad"] = float(np.sqrt(np.mean((A - As) ** 2)) / amax)
    pas = cruce(P, As, R_S * amax, imax, +1)
    pad = cruce(P, As, R_D * amax, imax, -1)
    r["pas"], r["pad"] = pas, pad
    if r["n_rechazados"] > MAX_RECHAZADOS * r["n_latidos"]:
        r["codigo"] = "movimiento"
    elif amax < A_MIN_MMHG:
        r["codigo"] = "amplitud_baja"
    elif r["irregularidad"] > MAX_IRREGULARIDAD:
        r["codigo"] = "movimiento"
    elif imax < MIN_LATIDOS_FLANCO or len(P) - 1 - imax < MIN_LATIDOS_FLANCO:
        r["codigo"] = "sin_maximo"
    elif pas is None:
        r["codigo"] = "sin_cruce_pas"          # inflado insuficiente
    elif pad is None:
        r["codigo"] = "sin_cruce_pad"          # se terminó antes de la PAD
    return r


def graficar(ruta, r, salida):
    """Tres paneles: presión con los latidos, oscilaciones o(t) y envolvente vs presión."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    AZUL, NARANJA, GRIS, TINTA, TINTA2 = "#2a78d6", "#eb6834", "#c3c2b7", "#0b0b0b", "#52514e"
    t, p, fs = cargar(ruta)
    i0, i1 = r["i0"], r["i1"]
    b, a = butter(2, FC_PRESION_HZ, "low", fs=fs)
    pc = filtfilt(b, a, p[i0:i1])
    b, a = butter(2, BANDA_HZ, "band", fs=fs)
    o = filtfilt(b, a, p[i0:i1])
    ts = t[i0:i1] - t[i0]
    idx = np.array(r.get("idx", []), dtype=int)
    plt.rcParams.update({"font.size": 9, "axes.edgecolor": GRIS, "axes.labelcolor": TINTA2,
                         "xtick.color": TINTA2, "ytick.color": TINTA2, "axes.spines.top": False,
                         "axes.spines.right": False})
    fig, ax = plt.subplots(3, 1, figsize=(9, 9), gridspec_kw={"height_ratios": [1, 1, 1.3]})
    ax[0].plot(ts, p[i0:i1], color=GRIS, lw=1, label="medida")
    ax[0].plot(ts, pc, color=AZUL, lw=2, label="P_c(t), pasa-bajos 0,4 Hz")
    ax[0].set_ylabel("presión del brazalete [mmHg]")
    ax[0].legend(frameon=False, loc="upper right")
    ax[1].plot(ts, o, color=AZUL, lw=1.2)
    if len(idx):
        ax[1].plot(ts[idx], o[idx], "o", ms=4, color=NARANJA, label="latidos válidos")
        ax[1].legend(frameon=False, loc="upper right")
    ax[1].axhline(0, color=GRIS, lw=0.8)
    ax[1].set_ylabel("o(t), pasa-banda 0,5–4 Hz [mmHg]")
    ax[1].set_xlabel("tiempo desde el inicio del desinflado [s]")
    if "P" in r:
        P, A, As = np.array(r["P"]), np.array(r["A"]), np.array(r["As"])
        ax[2].plot(P, A, "o", ms=4, color=GRIS, label="amplitud de cada latido")
        ax[2].plot(P, As, color=AZUL, lw=2, label="envolvente A_s")
        for v, nom in ((r.get("pad"), "PAD"), (r.get("pam"), "PAM"), (r.get("pas"), "PAS")):
            if v is not None:
                ax[2].axvline(v, color=TINTA2, lw=0.8, ls="--")
                ax[2].text(v, ax[2].get_ylim()[1] * 0.97, " %s %.0f" % (nom, v), color=TINTA,
                           va="top", fontsize=9)
        amax = r["a_max"]
        ax[2].axhline(R_S * amax, color=GRIS, lw=0.8, ls=":")
        ax[2].axhline(R_D * amax, color=GRIS, lw=0.8, ls=":")
        ax[2].text(P.max(), R_S * amax, "R_s·A_max ", ha="right", va="bottom", color=TINTA2, fontsize=8)
        ax[2].text(P.max(), R_D * amax, "R_d·A_max ", ha="right", va="bottom", color=TINTA2, fontsize=8)
        ax[2].set_xlabel("presión del brazalete [mmHg]")
        ax[2].set_ylabel("amplitud pico a pico [mmHg]")
        ax[2].legend(frameon=False, loc="upper left")
    fig.suptitle("%s — %s" % (ruta.split("/")[-1], r["codigo"]), color=TINTA)
    fig.tight_layout()
    fig.savefig(salida, dpi=130)
    plt.close(fig)


def analizar_archivo(ruta):
    t, p, fs = cargar(ruta)
    i0, i1 = buscar_desinflado(p, fs)
    r = analizar(p[i0:i1], fs)
    r["i0"], r["i1"] = i0, i1
    return r


if __name__ == "__main__":
    tabla = "--latidos" in sys.argv
    figura = "--graficar" in sys.argv
    for ruta in [x for x in sys.argv[1:] if not x.startswith("--")]:
        r = analizar_archivo(ruta)
        f = lambda v: "—" if v is None else "%.1f" % v
        print("%s  %s  PAM %s  PAS %s  PAD %s  pulso %s  latidos %d (rechazados %s)  A_max %s" % (
            ruta.split("/")[-1], r["codigo"], f(r.get("pam")), f(r.get("pas")), f(r.get("pad")),
            f(r.get("pulso_lpm")), r["n_latidos"], r.get("n_rechazados", "—"),
            "—" if "a_max" not in r else "%.3f" % r["a_max"]))
        if figura:
            salida = ruta.rsplit(".", 1)[0] + "_osc.png"
            graficar(ruta, r, salida)
            print("  figura:", salida)
        if tabla and "P" in r:
            for i, P, A, As in zip(r["idx"], r["P"], r["A"], r["As"]):
                print("   %5d %7.2f %6.3f %6.3f" % (i, P, A, As))
