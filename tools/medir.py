#!/usr/bin/env python3
"""medir.py — Captura la salida de src/medicion (y de src/ble_rx) y resume las
mediciones para el informe.

Uso:
  pip install pyserial
  python medir.py --puerto COM4 --carpeta mediciones/cpu_240 --segundos 120
  python medir.py --puerto COM4 --carpeta mediciones/cpu_80  --segundos 120 --comandos "60:r,90:p"   (entorno medicion_80)
  python medir.py --puerto COM4 --carpeta mediciones/deriva  --segundos 900
  python medir.py --puerto COM5 --baudios 115200 --carpeta mediciones/ble_1m --segundos 60   (receptor BLE)
  python medir.py --resumir mediciones/cpu_240            (vuelve a resumir una captura)

--comandos "t:c,t:c,..." envía la letra c al segundo t de la captura
  (src/medicion: r = reiniciar el QRS para medir cebar(), p = percentiles de qrs_step()).

Archivos en la carpeta:
  crudo.txt      todas las líneas, con la hora del PC al recibirlas
  medicion.csv   líneas S (una por segundo) + t_pc
  ble.csv        líneas T del receptor BLE + t_pc
  resumen.txt    el resumen que se imprime al final
"""
import argparse, csv, math, os, statistics as st, sys, time

COLS_S = ["s", "n", "cpu_mhz", "dt_min_us", "dt_max_us", "dt_desv_us", "atrasos", "adc_us", "adc_max_us",
          "qrs_us", "qrs_max_us", "fc_us", "cal_alm_us", "bloque_us", "carga_pct", "fc_lpm", "clase", "alarmas"]
COLS_T = ["s", "bloques_ok", "crc_mal", "perdidos", "kB_s", "rssi", "mtu", "intervalo_ms", "fragmentos"]


def capturar(a):
    import serial
    carpeta = os.path.abspath(a.carpeta)
    if os.path.exists(os.path.join(carpeta, "crudo.txt")) and not a.sobrescribir:
        sys.exit(f"{carpeta} ya tiene una captura. Usa otra carpeta o --sobrescribir.")
    if a.puerto.startswith(("socket://", "rfc2217://", "loop://")):
        puerto = serial.serial_for_url(a.puerto, timeout=1)
    else:
        puerto = serial.Serial(a.puerto, a.baudios, timeout=1)
    os.makedirs(carpeta, exist_ok=True)
    comandos = []
    if a.comandos:
        for par in a.comandos.split(","):
            t, c = par.split(":")
            comandos.append((float(t), c.strip()))
        comandos.sort()
    crudo = open(os.path.join(carpeta, "crudo.txt"), "w", encoding="utf-8")
    t0 = time.time()
    lineas_s = lineas_t = 0
    print(f"Capturando en {carpeta} (Ctrl+C para terminar)")
    try:
        while a.segundos is None or time.time() - t0 < a.segundos:
            ahora = time.time() - t0
            while comandos and comandos[0][0] <= ahora:
                t, c = comandos.pop(0)
                puerto.write(c.encode())
                crudo.write(f"{time.time():.3f} >>> comando '{c}'\n")
                print(f"\n[{ahora:6.1f} s] comando '{c}' enviado")
            linea = puerto.readline().decode("utf-8", errors="replace").strip()
            if not linea:
                continue
            crudo.write(f"{time.time():.3f} {linea}\n")
            if linea.startswith("S,"):
                lineas_s += 1
            elif linea.startswith("T,"):
                lineas_t += 1
            elif linea.startswith("#"):
                print("\n" + linea)
            if (lineas_s + lineas_t) % 5 == 0:
                print(f"\r{ahora:7.1f} s | {lineas_s} líneas S | {lineas_t} líneas T", end="", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        crudo.close()
        puerto.close()
    print()
    resumir(carpeta)


def leer(carpeta):
    s_filas, t_filas, info = [], [], []
    for l in open(os.path.join(carpeta, "crudo.txt"), encoding="utf-8"):
        t_pc, _, resto = l.rstrip("\n").partition(" ")
        if resto.startswith("S,"):
            v = resto.split(",")[1:]
            if len(v) == len(COLS_S):
                try:
                    s_filas.append(dict(zip(COLS_S, map(float, v)), t_pc=float(t_pc)))
                except ValueError:
                    pass
        elif resto.startswith("T,"):
            v = resto.split(",")[1:]
            if len(v) == len(COLS_T):
                try:
                    t_filas.append(dict(zip(COLS_T, map(float, v)), t_pc=float(t_pc)))
                except ValueError:
                    pass
        elif resto.startswith(("#", ">>>")):
            info.append(resto)
    return s_filas, t_filas, info


def regresion(x, y):
    """Pendiente por mínimos cuadrados y su error estándar."""
    n = len(x)
    mx, my = sum(x) / n, sum(y) / n
    sxx = sum((xi - mx) ** 2 for xi in x)
    b = sum((xi - mx) * (yi - my) for xi, yi in zip(x, y)) / sxx
    res = [yi - (my + b * (xi - mx)) for xi, yi in zip(x, y)]
    s2 = sum(r * r for r in res) / (n - 2)
    return b, math.sqrt(s2 / sxx), max(abs(r) for r in res)


def resumir(carpeta):
    s_filas, t_filas, info = leer(carpeta)
    out = []
    p = out.append
    p(f"Resumen de {carpeta}")
    for l in info:
        if l.startswith(("#inicio", "#tamanos", "#heap", "#cebar", "#qrs_percentiles", "#cpu_mhz", ">>>")):
            p("  " + l)
    mems = [l for l in info if l.startswith("#mem")]
    if mems:
        p("  primera: " + mems[0])
        p("  última:  " + mems[-1])

    if s_filas:
        # el primer segundo incluye el arranque (setup, cebar): se excluye
        filas = [f for f in s_filas if f["s"] > 1]
        for mhz in sorted({f["cpu_mhz"] for f in filas}):
            g = [f for f in filas if f["cpu_mhz"] == mhz]
            # se descarta el segundo en que cambió la frecuencia (mezcla dos relojes)
            if len(g) > 2:
                g = g[1:]
            p(f"\n  CPU {mhz:.0f} MHz — {len(g)} s")
            def fila(nombre, clave, clave_max=None, unidad="µs"):
                vals = [f[clave] for f in g]
                mx = max(f[clave_max or clave] for f in g)
                p(f"    {nombre:26s} prom {st.mean(vals):9.2f} {unidad}   máx {mx:9.2f} {unidad}")
            fila("qrs_step() por muestra", "qrs_us", "qrs_max_us")
            fila("lectura AD8232 por muestra", "adc_us", "adc_max_us")
            fila("fc_calcular() por segundo", "fc_us")
            fila("calidad+alarmas por segundo", "cal_alm_us")
            fila("bloque ECG (agregar+CRC)", "bloque_us")
            fila("carga de CPU", "carga_pct", unidad="% ")
            peor = max(f["qrs_max_us"] + f["adc_max_us"] for f in g)
            p(f"    peor muestra (adc+qrs máx.)  {peor:.1f} µs de 4000 µs de presupuesto ({100 * peor / 4000:.1f} %)")
            p(f"    intervalo entre muestras     mín {min(f['dt_min_us'] for f in g):.0f} µs, "
              f"máx {max(f['dt_max_us'] for f in g):.0f} µs, desv. media {st.mean(f['dt_desv_us'] for f in g):.1f} µs, "
              f"atrasos {sum(f['atrasos'] for f in g):.0f}")
        # Frecuencia de muestreo real contra el reloj del PC
        if len(filas) >= 30:
            x = [f["t_pc"] for f in filas]
            y = [f["n"] for f in filas]
            fs, err, resid = regresion(x, y)
            dur = x[-1] - x[0]
            ppm = (fs / 250.0 - 1) * 1e6
            p(f"\n  fs real (regresión de n vs. hora del PC, {len(filas)} puntos en {dur:.0f} s):")
            p(f"    {fs:.4f} Hz ± {err:.4f}  →  {ppm:+.0f} ppm ± {err / 250 * 1e6:.0f} ppm  "
              f"(≈ {ppm * 86400 / 1e6:+.1f} s/día); residuo máx. {resid / 250 * 1000:.0f} ms")
            if dur < 600:
                p("    (para la deriva del cristal conviene una captura de ≥ 10 min)")
    if t_filas:
        g = [f for f in t_filas if f["bloques_ok"] > 0]
        p(f"\n  BLE — {len(t_filas)} s, {len(g)} con datos")
        if g:
            kb = [f["kB_s"] for f in g]
            p(f"    throughput     prom {st.mean(kb):.2f} kB/s  mín {min(kb):.2f}  máx {max(kb):.2f}")
            p(f"    bloques OK {sum(f['bloques_ok'] for f in g):.0f}, CRC malos {sum(f['crc_mal'] for f in g):.0f}, "
              f"perdidos {sum(f['perdidos'] for f in g):.0f}")
            p(f"    RSSI prom {st.mean(f['rssi'] for f in g):.0f} dBm; MTU {g[-1]['mtu']:.0f}; "
              f"intervalo de conexión {g[-1]['intervalo_ms']:.2f} ms")
            dia = 50e6 / 1024 / st.mean(kb)
            p(f"    descarga de 50 MB (24 h) a este ritmo: {dia / 60:.0f} min")
    texto = "\n".join(out)
    print(texto)
    with open(os.path.join(carpeta, "resumen.txt"), "w", encoding="utf-8") as f:
        f.write(texto + "\n")
    for nombre, filas, cols in (("medicion.csv", s_filas, COLS_S), ("ble.csv", t_filas, COLS_T)):
        if filas:
            with open(os.path.join(carpeta, nombre), "w", newline="") as f:
                w = csv.DictWriter(f, fieldnames=cols + ["t_pc"])
                w.writeheader()
                w.writerows(filas)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--puerto")
    ap.add_argument("--baudios", type=int, default=921600)
    ap.add_argument("--carpeta")
    ap.add_argument("--segundos", type=float, default=None)
    ap.add_argument("--comandos", default=None)
    ap.add_argument("--sobrescribir", action="store_true")
    ap.add_argument("--resumir", metavar="CARPETA")
    a = ap.parse_args()
    if a.resumir:
        resumir(a.resumir)
    elif a.puerto and a.carpeta:
        capturar(a)
    else:
        ap.error("usar --puerto y --carpeta, o --resumir CARPETA")
