"""generar_test_osc.py — Escribe test/test_osc/datos_osc.h: las capturas de presión y lo que
la referencia Python (oscilometria.py) obtiene de ellas, para que test_osc compare el C con
el Python sin leer archivos. Correr de nuevo al agregar capturas o cambiar la especificación:

    python tools/generar_test_osc.py mediciones/ejemplos/brazo1.csv mediciones/ejemplos/brazo2.csv
"""
import os
import sys
import numpy as np
from scipy.signal import butter, filtfilt

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oscilometria as osc  # noqa: E402

SALIDA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "test", "test_osc", "datos_osc.h")


def arr(nombre, v, tipo="float", fmt="%.6g"):
    s = ", ".join((fmt + ("f" if tipo == "float" else "")) % x for x in v)
    return "static const %s %s[%d] = {%s};\n" % (tipo, nombre, len(v), s)


def num(v):
    return "NAN" if v is None else "%.6ff" % v


out = ["/* datos_osc.h — GENERADO por tools/generar_test_osc.py. No editar a mano. */\n",
       "#pragma once\n#include <math.h>\n#include <stdint.h>\n\n"]

# Coeficientes de scipy para comparar el diseño de los filtros
out.append("typedef struct { float fs; double lp[5]; double bp[2][5]; } ref_coef_t;\n")
filas = []
for fs in (11.5, 11.494, 80.0, 125.0):
    lp = butter(2, osc.FC_PRESION_HZ, "low", fs=fs, output="sos")[0]
    bp = butter(2, osc.BANDA_HZ, "band", fs=fs, output="sos")
    f = lambda s: "{%.17g, %.17g, %.17g, %.17g, %.17g}" % (s[0], s[1], s[2], s[4], s[5])
    filas.append("    {%.6ff, %s, {%s, %s}}" % (fs, f(lp), f(bp[0]), f(bp[1])))
out.append("static const ref_coef_t REF_COEF[] = {\n%s\n};\n\n" % ",\n".join(filas))

# filtfilt de una señal de prueba (escalón + seno + ruido determinista)
rng = np.random.default_rng(3)
n = 120
fs = 11.5
t = np.arange(n) / fs
x = (150 - 3 * t + 0.6 * np.sin(2 * np.pi * 1.2 * t) + 0.05 * rng.standard_normal(n)).astype(np.float32)
b, a = butter(2, osc.FC_PRESION_HZ, "low", fs=fs)
ylp = filtfilt(b, a, x.astype(float))
b, a = butter(2, osc.BANDA_HZ, "band", fs=fs)
ybp = filtfilt(b, a, x.astype(float))
out.append("#define FF_FS %.1ff\n" % fs)
out.append(arr("FF_X", x, fmt="%.9g"))
out.append(arr("FF_LP", ylp, fmt="%.9g"))
out.append(arr("FF_BP", ybp, fmt="%.9g"))
out.append("\n")

# Capturas
out.append("""typedef struct {
    const char *nombre; const float *p; uint32_t n; float fs; uint32_t i0, i1;
    const char *codigo; uint16_t n_latidos, n_rechazados, n_validos;
    float pam, pas, pad, a_max, pulso;
    const float *P; const float *A; const uint16_t *idx;
} ref_captura_t;
""")
caps = []
for k, ruta in enumerate(sys.argv[1:]):
    tt, p, fs = osc.cargar(ruta)
    p32 = p.astype(np.float32)
    i0, i1 = osc.buscar_desinflado(p32.astype(float), fs)
    r = osc.analizar(p32[i0:i1].astype(float), fs)
    nom = os.path.splitext(os.path.basename(ruta))[0]
    out.append(arr("CAP%d_P" % k, p32, fmt="%.3f"))
    out.append(arr("CAP%d_ENV_P" % k, r["P"], fmt="%.7g"))
    out.append(arr("CAP%d_ENV_A" % k, r["A"], fmt="%.7g"))
    out.append(arr("CAP%d_ENV_IDX" % k, r["idx"], tipo="uint16_t", fmt="%d"))
    caps.append('    {"%s", CAP%d_P, %d, %.6ff, %d, %d, "%s", %d, %d, %d, %s, %s, %s, %s, %s, '
                "CAP%d_ENV_P, CAP%d_ENV_A, CAP%d_ENV_IDX}"
                % (nom, k, len(p32), fs, i0, i1, r["codigo"].lower(), r["n_latidos"], r["n_rechazados"],
                   r["n_validos"], num(r["pam"]), num(r["pas"]), num(r["pad"]), num(r["a_max"]),
                   num(r["pulso_lpm"]), k, k, k))
    print(nom, r["codigo"], "PAM %.2f PAS %.2f PAD %.2f" % (r["pam"], r["pas"], r["pad"]), "fs %.4f" % fs, i0, i1)
out.append("static const ref_captura_t REF_CAPTURAS[] = {\n%s\n};\n" % ",\n".join(caps))
out.append("#define N_REF_CAPTURAS %d\n" % len(caps))

os.makedirs(os.path.dirname(SALIDA), exist_ok=True)
open(SALIDA, "w").write("".join(out))
print("escrito", os.path.normpath(SALIDA))
