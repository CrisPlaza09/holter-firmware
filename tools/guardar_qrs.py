#!/usr/bin/env python3
"""guardar_qrs.py — Guarda la salida del banco de prueba del QRS en una carpeta,
un archivo por etapa.

Uso:
  pip install pyserial
  python guardar_qrs.py --puerto COM5 --carpeta capturas/reposo_cris_01
  python guardar_qrs.py --puerto /dev/ttyUSB0 --carpeta ~/holter/D4 --segundos 60
Opciones:
  --baudios 921600   igual que Serial.begin del main
  --segundos N       detenerse solo tras N segundos de registro (si no, Ctrl+C)
  --sobrescribir     permitir escribir en una carpeta que ya tiene una captura

Archivos que quedan en la carpeta (todos con n = índice de muestra y t_s = n/250):
  x.csv            n,t_s,valor,fuera      entrada cruda (mV) y electrodos desconectados
  ma.csv           n,t_s,valor            [1] promedio móvil
  bp.csv           n,t_s,valor            [2] pasa-banda
  derivada.csv     n,t_s,valor            [3] derivada
  cuadrado.csv     n,t_s,valor            [4] derivada²
  mwi.csv          n,t_s,valor            [5] integración
  umbrales.csv     n,t_s,spki,npki,thr1   [6] umbrales tras cada muestra
  decisiones.csv   n,t_s,decision,n_candidato,t_candidato_s,pico,n_r,correlacion,motivo
                   un renglón por candidato evaluado (ruido, refractario, onda_t, qrs, artefacto);
                   correlacion = -2 si no se evaluó; motivo solo para artefactos
  latidos.csv      n_r,t_r_s,rr_s,fc_inst_lpm     un renglón por latido
  info.txt         fecha, puerto, duración, muestras perdidas
El puerto serie lo usa solo este programa: no abrir Teleplot ni el monitor a la vez.
"""
import argparse, os, sys, time
from datetime import datetime

import serial  # pyserial

COLUMNAS = ["n", "x", "ma", "bp", "derivada", "cuadrado", "mwi",
            "spki", "npki", "thr1", "decision", "n_candidato", "n_r", "fuera",
            "correlacion", "motivo"]
NOMBRE_DECISION = {0: "ninguna", 1: "aprendiendo", 2: "reaprendizaje", 3: "ruido",
                   4: "refractario", 5: "onda_t", 6: "qrs", 7: "artefacto"}
NOMBRE_MOTIVO = {0: "", 1: "saturacion", 2: "amplitud", 3: "forma"}
FS = 250
ETAPAS = ["ma", "bp", "derivada", "cuadrado", "mwi"]   # x va aparte (lleva "fuera")


def abrir(carpeta, nombre, cabecera):
    f = open(os.path.join(carpeta, nombre), "w", newline="")
    f.write(cabecera + "\n")
    return f


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--puerto", required=True)
    ap.add_argument("--carpeta", required=True)
    ap.add_argument("--baudios", type=int, default=921600)
    ap.add_argument("--segundos", type=float, default=None)
    ap.add_argument("--sobrescribir", action="store_true")
    a = ap.parse_args()

    carpeta = os.path.abspath(os.path.expanduser(a.carpeta))
    if os.path.exists(os.path.join(carpeta, "x.csv")) and not a.sobrescribir:
        sys.exit(f"{carpeta} ya tiene una captura. Usa otra carpeta o --sobrescribir.")
    # El puerto se abre ANTES de crear nada: si falla, no queda una carpeta vacía.
    puerto = serial.Serial(a.puerto, a.baudios, timeout=1)
    os.makedirs(carpeta, exist_ok=True)

    f = {"x": abrir(carpeta, "x.csv", "n,t_s,valor,fuera")}
    for e in ETAPAS:
        f[e] = abrir(carpeta, f"{e}.csv", "n,t_s,valor")
    f["umbrales"] = abrir(carpeta, "umbrales.csv", "n,t_s,spki,npki,thr1")
    f["decisiones"] = abrir(carpeta, "decisiones.csv",
                           "n,t_s,decision,n_candidato,t_candidato_s,pico,n_r,correlacion,motivo")
    f["latidos"] = abrir(carpeta, "latidos.csv", "n_r,t_r_s,rr_s,fc_inst_lpm")

    inicio = datetime.now()
    print(f"Guardando en {carpeta}  (Ctrl+C para terminar)")

    validas = descartadas = perdidas = latidos = 0
    n_previo = r_previo = None
    mwi_reciente = {}                      # para el valor del pico de cada candidato
    t_reporte = time.time()
    try:
        while a.segundos is None or validas < a.segundos * FS:
            linea = puerto.readline().decode("ascii", errors="ignore").strip()
            campos = linea.split(",")
            if len(campos) != len(COLUMNAS):           # arranque, líneas cortadas
                if linea:
                    descartadas += 1
                continue
            try:
                v = dict(zip(COLUMNAS, map(float, campos)))
            except ValueError:
                descartadas += 1
                continue

            n = int(v["n"])
            t = n / FS
            if n_previo is not None and n != n_previo + 1:
                if n < n_previo:
                    print(f"\n[aviso] n volvió a {n}: la placa se reinició")
                else:
                    perdidas += n - n_previo - 1
            n_previo = n
            validas += 1

            f["x"].write(f"{n},{t:.3f},{campos[1]},{campos[13]}\n")
            for e in ETAPAS:
                f[e].write(f"{n},{t:.3f},{campos[COLUMNAS.index(e)]}\n")
            f["umbrales"].write(f"{n},{t:.3f},{campos[7]},{campos[8]},{campos[9]}\n")

            mwi_reciente[n] = campos[6]
            mwi_reciente.pop(n - 200, None)

            dec = int(v["decision"])
            if dec >= 3:                               # ruido, refractario, onda_t, qrs, artefacto
                k = int(v["n_candidato"])
                n_r = campos[12] if dec == 6 else ""
                motivo = NOMBRE_MOTIVO.get(int(v["motivo"]), "?")
                f["decisiones"].write(f"{n},{t:.3f},{NOMBRE_DECISION.get(dec, '?')},{k},{k / FS:.3f},"
                                      f"{mwi_reciente.get(k, '')},{n_r},{campos[14]},{motivo}\n")
            if dec == 6:
                r = int(v["n_r"])
                if r_previo is not None and r > r_previo:
                    rr = (r - r_previo) / FS
                    f["latidos"].write(f"{r},{r / FS:.3f},{rr:.3f},{60.0 / rr:.1f}\n")
                else:
                    f["latidos"].write(f"{r},{r / FS:.3f},,\n")
                r_previo = r
                latidos += 1

            if time.time() - t_reporte >= 1.0:
                for g in f.values():
                    g.flush()
                print(f"\r{validas / FS:7.1f} s | {latidos} latidos | {perdidas} muestras perdidas",
                      end="", flush=True)
                t_reporte = time.time()
    except KeyboardInterrupt:
        pass
    finally:
        for g in f.values():
            g.close()
        puerto.close()

    with open(os.path.join(carpeta, "info.txt"), "w") as g:
        g.write(f"inicio: {inicio:%Y-%m-%d %H:%M:%S}\npuerto: {a.puerto} @ {a.baudios}\n"
                f"muestras: {validas} ({validas / FS:.1f} s a {FS} Hz)\nlatidos: {latidos}\n"
                f"muestras perdidas: {perdidas}\nlíneas descartadas: {descartadas}\n")
    print(f"\nListo: {validas / FS:.1f} s, {latidos} latidos, {perdidas} muestras perdidas → {carpeta}")


if __name__ == "__main__":
    main()
