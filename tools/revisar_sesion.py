#!/usr/bin/env python3
"""revisar_sesion.py — Revisa una carpeta de sesión de la microSD (lib/almacen, contratos.h v3).

Recorre casilla por casilla los archivos de cada flujo (ECG*, DET*, EVT*, PRE*), verifica magic,
CRC, flujo, seq y sesión, y resume qué hay: bloques válidos, casillas en cero (huecos: bloques
perdidos o el salto tras un reinicio), casillas inválidas (cortes de energía), rangos de seq,
saltos de reloj y eventos. Sirve para validar la escritura (guía de pruebas de la SD) y como
primer paso del procesamiento offline.

Uso:
  python tools/revisar_sesion.py E:/S0003                      resumen
  python tools/revisar_sesion.py E:/S0003 --ecg-csv ecg.csv    además exporta el ECG: seq,t_ms,valor,calidad
  python tools/revisar_sesion.py E:/S0003 --eventos            además lista los eventos
"""
import argparse, os, re, struct, sys, zlib, datetime as dt

CAB = struct.Struct("<IBBHIQHBBBBHI")            # cabecera_bloque_t, 32 B
MAGIC, FORMATO = 0x52544C48, 1
POR_ARCHIVO = 3600
FLUJOS = {"ECG": (0, 532), "PRE": (1, 532), "EVT": (2, 512), "DET": (3, 128)}   # prefijo: (flujo, casilla)
NOMBRE = {"ECG": "ECG", "PRE": "PRESION", "EVT": "EVENTOS", "DET": "DETECTOR"}
EV = struct.Struct("<IQBBH16s")
NOMBRE_EV = ["FC (obsoleto)", "presión", "alarma", "confirmación", "batería", "transición FSM", "ajuste de hora"]
META = struct.Struct("<IBBBBHHQifB3sHHHHHHI")     # sesion_meta_t, 48 B


def hora(t_ms):
    if t_ms > 1e12:
        return dt.datetime.fromtimestamp(t_ms / 1000).strftime("%Y-%m-%d %H:%M:%S")
    return f"+{t_ms / 1000:.0f} s desde el encendido"


def tramos(nums):
    """[1,2,3,7,8] -> [(1,3),(7,8)]"""
    out = []
    for n in sorted(nums):
        if out and n == out[-1][1] + 1:
            out[-1][1] = n
        else:
            out.append([n, n])
    return [tuple(t) for t in out]


def texto_tramos(ts, maximo=6):
    partes = [f"{a}" if a == b else f"{a}–{b} ({b - a + 1})" for a, b in ts[:maximo]]
    return ", ".join(partes) + (f" … y {len(ts) - maximo} más" if len(ts) > maximo else "")


def leer_casilla(datos, flujo, sesion, seq_esperado):
    """Devuelve ('cero'|'invalida'|'valida', cabecera, payload)."""
    if not datos.strip(b"\0"):
        return "cero", None, None
    if len(datos) < 32:
        return "invalida", None, None
    c = CAB.unpack_from(datos)
    magic, ver, fl, fs, seq, t0, n, bi, cal, fe, calv, ses, crc = c
    largo = 32 + n * bi
    if magic != MAGIC or ver != FORMATO or fl != flujo or largo > len(datos):
        return "invalida", None, None
    cab0 = bytearray(datos[:32]); cab0[28:32] = b"\0\0\0\0"
    if zlib.crc32(bytes(cab0) + datos[32:largo]) & 0xFFFFFFFF != crc:
        return "invalida", None, None
    if seq != seq_esperado or (sesion is not None and ses != sesion):
        return "invalida", None, None
    return "valida", dict(seq=seq, t0=t0, n=n, bi=bi, fs=fs, calidad=cal, sesion=ses), datos[32:largo]


def revisar_flujo(carpeta, prefijo, sesion):
    flujo, casilla = FLUJOS[prefijo]
    archivos = sorted((int(m.group(1)), f) for f in os.listdir(carpeta)
                      if (m := re.fullmatch(prefijo + r"(\d{5})\.BIN", f, re.IGNORECASE)))
    r = dict(archivos=len(archivos), validas=[], ceros=[], invalidas=[], cola=0, bloques=[])
    for idx, nombre in archivos:
        datos = open(os.path.join(carpeta, nombre), "rb").read()
        n = len(datos) // casilla
        r["cola"] += len(datos) % casilla                   # bytes sueltos al final (corte)
        for j in range(n):
            seq = idx * POR_ARCHIVO + j
            estado, cab, carga = leer_casilla(datos[j * casilla:(j + 1) * casilla], flujo, sesion, seq)
            {"valida": r["validas"], "cero": r["ceros"], "invalida": r["invalidas"]}[estado].append(seq)
            if estado == "valida":
                r["bloques"].append((cab, carga))
    return r


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("carpeta")
    ap.add_argument("--ecg-csv")
    ap.add_argument("--eventos", action="store_true")
    a = ap.parse_args()
    nombre = os.path.basename(os.path.normpath(a.carpeta))
    m = re.fullmatch(r"S(\d{4})", nombre, re.IGNORECASE)
    sesion = int(m.group(1)) if m else None

    meta = os.path.join(a.carpeta, "SESION.BIN")
    if os.path.exists(meta) and os.path.getsize(meta) == 48:
        d = open(meta, "rb").read()
        v = META.unpack(d)
        crc_ok = zlib.crc32(d[:44] + b"\0\0\0\0") & 0xFFFFFFFF == v[-1]
        print(f"Sesión {nombre}: SESION.BIN con sesión {v[5]}, formato {v[1]}, firmware {v[2]}.{v[3]}, "
              f"intervalo de presión {v[6]} s, CRC {'ok' if crc_ok else 'INCORRECTO'}")
    else:
        print(f"Sesión {nombre}: sin SESION.BIN válido")

    res = {p: revisar_flujo(a.carpeta, p, sesion) for p in ("ECG", "DET", "EVT", "PRE")}
    for p, r in res.items():
        if r["archivos"] == 0:
            continue
        print(f"\n{NOMBRE[p]:9s} {r['archivos']} archivo(s) · {len(r['validas'])} bloques válidos · "
              f"{len(r['ceros'])} casillas en cero · {len(r['invalidas'])} inválidas"
              + (f" · {r['cola']} B sueltos al final (corte)" if r["cola"] else ""))
        if r["validas"]:
            print(f"          seq {min(r['validas'])}–{max(r['validas'])}")
        if r["ceros"]:
            print(f"          huecos (cero): {texto_tramos(tramos(r['ceros']))}")
        if r["invalidas"]:
            print(f"          inválidas: {texto_tramos(tramos(r['invalidas']))}")

    ecg = res["ECG"]["bloques"]
    if ecg:
        t_ini, t_fin = ecg[0][0]["t0"], ecg[-1][0]["t0"]
        seqs = [c["seq"] for c, _ in ecg]
        rango = seqs[-1] - seqs[0] + 1
        print(f"\nECG desde {hora(t_ini)} hasta {hora(t_fin)}; cobertura {100 * len(seqs) / rango:.1f} % "
              f"de los {rango} segundos entre el primer y el último bloque")
        saltos = []                                      # discontinuidades de reloj entre bloques seguidos
        for (c1, _), (c2, _) in zip(ecg, ecg[1:]):
            esperado = c1["t0"] + 1000 * (c2["seq"] - c1["seq"])
            if abs(c2["t0"] - esperado) > 50:
                saltos.append((c2["seq"], c2["t0"] - esperado))
        if saltos:
            print(f"   {len(saltos)} saltos de reloj (ajuste de hora o reinicio): " +
                  ", ".join(f"seq {s}: {d / 1000:+.1f} s" for s, d in saltos[:6]) + (" …" if len(saltos) > 6 else ""))
        marcas = sum(1 for c, _ in ecg if c["calidad"])
        print(f"   {marcas} bloques con alguna marca de calidad (leads-off, saturación, ruido, hueco o reloj)")

    evs = []
    for c, carga in res["EVT"]["bloques"]:
        for k in range(c["n"]):
            evs.append(EV.unpack_from(carga, 32 * k))
    if evs:
        cuenta = {}
        for e in evs:
            cuenta[e[2]] = cuenta.get(e[2], 0) + 1
        print(f"\nEVENTOS: {len(evs)} (" + ", ".join(f"{NOMBRE_EV[t] if t < len(NOMBRE_EV) else t}: {n}"
                                              for t, n in sorted(cuenta.items())) + ")")
        ids = [e[0] for e in evs]
        if ids != sorted(ids) or len(set(ids)) != len(ids):
            print("   AVISO: los id de evento no son únicos y crecientes")
        if a.eventos:
            for eid, t, tipo, est, _, _ in evs:
                print(f"   {eid:6d} {hora(t)} {NOMBRE_EV[tipo] if tipo < len(NOMBRE_EV) else tipo}")

    if a.ecg_csv and ecg:
        with open(a.ecg_csv, "w") as f:
            f.write("seq,t_ms,valor,calidad\n")
            for c, carga in ecg:
                for k, v in enumerate(struct.unpack(f"<{c['n']}h", carga)):
                    f.write(f"{c['seq']},{c['t0'] + k * 1000 / c['fs']:.0f},{v},{c['calidad']}\n")
        print(f"\nECG exportado a {a.ecg_csv}")
    total_inval = sum(len(r["invalidas"]) for r in res.values())
    sys.exit(1 if total_inval > len(FLUJOS) else 0)     # más de una inválida por flujo: revisar


if __name__ == "__main__":
    main()
