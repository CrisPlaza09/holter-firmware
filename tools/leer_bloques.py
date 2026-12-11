#!/usr/bin/env python3
"""leer_bloques.py — Lee bloques binarios del contrato (lib/contratos/contratos.h, v3),
verifica el CRC y exporta a CSV. Sirve para archivos de la SD (casillas de tamaño fijo con
relleno: ECGnnnnn.BIN, PREnnnnn.BIN, DETnnnnn.BIN, EVTnnnnn.BIN) y para volcados sin relleno.

Uso:
  python leer_bloques.py ECG00000.BIN --csv ecg.csv          muestras: seq,t_ms,valor,calidad
  python leer_bloques.py DET00000.BIN --csv det.csv          un archivo con el resumen por segundo
                                                             (det.csv) y otro con los candidatos
                                                             (det_candidatos.csv)
  python leer_bloques.py EVT00000.BIN                        lista los eventos decodificados

El DETECTOR guarda lo que el equipo decidió en línea (dónde vio cada R y por qué descartó los
demás candidatos): es lo que se compara offline contra la reinyección o contra anotaciones.
"""
import argparse, struct, sys, zlib, datetime as dt

CAB = struct.Struct("<IBBHIQHBBBBHI")          # 32 B, mismo orden que cabecera_bloque_t
MAGIC = 0x52544C48                              # "HLTR"
FORMATO_VERSION = 1                             # contratos.h
TAM_CASILLA = {0: 532, 1: 532, 2: 512, 3: 128}  # tamaños fijos por flujo en la SD
NOMBRE_FLUJO = {0: "ECG", 1: "PRESION", 2: "EVENTOS", 3: "DETECTOR"}
EV = struct.Struct("<IQBBH16s")                 # evento_t: 32 B
NOMBRE_EV = ["FC (obsoleto)", "PRESION", "ALARMA", "ACK_ALARMA", "BATERIA", "TRANSICION_FSM", "SYNC_RTC"]
NOMBRE_ESTADO = ["reposo", "adq_ecg", "med_presion", "descarga", "falla", "apagado_seguro", "alarma"]
NOMBRE_ALARMA = ["fc_alta", "fc_baja", "presion_alta", "presion_baja", "bateria_baja", "electrodo",
                 "calidad_senal", "sobrepresion", "falla_bomba", "falla_valvula", "sin_comunicacion", "pausa"]
NOMBRE_DECISION = {3: "ruido", 4: "refractario", 5: "onda_t", 6: "qrs", 7: "artefacto"}
NOMBRE_MOTIVO = {0: "", 1: "saturacion", 2: "amplitud", 3: "forma"}
NOMBRE_CALIDAD = ["valida", "desconectado", "saturacion", "ruido", "aprendiendo"]
DET_RES = struct.Struct("<BBHHBB")               # det_resumen_t: 8 B
DET_CAN = struct.Struct("<BBhhBB")               # det_candidato_t: 8 B


def bloques(datos):
    """Genera (cabecera, payload, crc_ok) recorriendo el archivo."""
    i = 0
    while i + CAB.size <= len(datos):
        c = CAB.unpack_from(datos, i)
        magic, ver, flujo, fs, seq, t0, n, bi, cal, fe, calv, ses, crc = c
        if magic != MAGIC:
            i += 1; continue                    # resincronizar
        largo = CAB.size + n * bi
        cab0 = bytearray(datos[i:i + CAB.size]); cab0[28:32] = b"\0\0\0\0"
        ok = (zlib.crc32(bytes(cab0) + datos[i + CAB.size:i + largo]) & 0xFFFFFFFF) == crc
        yield dict(version=ver, flujo=flujo, fs=fs, seq=seq, t0=t0, n=n, bytes_item=bi, calidad=cal,
                   frontend=fe, sesion=ses), datos[i + CAB.size:i + largo], ok
        paso = TAM_CASILLA.get(flujo, largo)
        i += paso if i + paso <= len(datos) and datos[i + largo:i + paso].strip(b"\0") == b"" else largo


def hora(t):
    return dt.datetime.fromtimestamp(t / 1000).isoformat(sep=" ", timespec="milliseconds") if t > 1e12 else f"+{t / 1000:.3f}s"


NOMBRE_RESULTADO_PA = ["ok", "movimiento", "sobrepresion", "tiempo_maximo", "sin_oscilaciones", "abortada",
                       "inflado_insuficiente"]


def texto_evento(tipo, carga):
    if tipo == 1:                                   # EV_PRESION (V5)
        sis, dia, med, fc, seq_ini, cod, n_osc, calv = struct.unpack_from("<HHHHIBBB", carga)
        r = NOMBRE_RESULTADO_PA[cod] if cod < len(NOMBRE_RESULTADO_PA) else cod
        if cod == 0:
            return f"presión {sis / 10:.1f}/{dia / 10:.1f} PAM {med / 10:.1f} FC {fc / 10:.1f} ({n_osc} oscilaciones, bloques PRE desde seq {seq_ini})"
        return f"presión sin resultado: {r} (bloques PRE desde seq {seq_ini})"
    if tipo == 4:                                   # EV_BATERIA (V5)
        mv, soc, fallas = struct.unpack_from("<HBB", carga)
        return f"batería {mv / 1000:.2f} V {soc} %{' BAJA' if fallas else ''}"
    if tipo == 2:
        clase, cod, activa, prio, valor = struct.unpack_from("<BBBBi", carga)
        return (f"{NOMBRE_ALARMA[cod] if cod < len(NOMBRE_ALARMA) else cod} "
                f"{'ACTIVA' if activa else 'termina'} prioridad={prio} valor={valor}")
    if tipo == 3:
        id_al, origen = struct.unpack_from("<IB", carga)
        return f"confirma la alarma {id_al} (origen {origen})"
    if tipo == 5:
        d, h, causa = struct.unpack_from("<BBB", carga)
        nombre = lambda e: NOMBRE_ESTADO[e] if e < len(NOMBRE_ESTADO) else e
        c = {255: "inicio", 254: "fin de alarmas", 253: "inicio de medición de presión",
             252: "fin de medición de presión"}.get(causa, NOMBRE_ALARMA[causa] if causa < len(NOMBRE_ALARMA) else causa)
        return f"{nombre(d)} -> {nombre(h)} (causa: {c})"
    if tipo == 6:
        (delta,) = struct.unpack_from("<q", carga)
        return f"hora ajustada en {delta} ms"
    return carga.hex()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("archivo"); ap.add_argument("--csv")
    a = ap.parse_args()
    datos = open(a.archivo, "rb").read()
    muestras, segundos, candidatos = [], [], []
    n_ok = n_mal = 0
    versiones = set()
    for c, p, ok in bloques(datos):
        versiones.add(c["version"])
        n_ok += ok; n_mal += not ok
        if not ok:
            print(f"  CRC incorrecto en {NOMBRE_FLUJO.get(c['flujo'], c['flujo'])} seq {c['seq']}", file=sys.stderr)
            continue
        if c["flujo"] in (0, 1):
            fmt = "<%dh" % c["n"] if c["bytes_item"] == 2 else "<%di" % c["n"]
            for k, v in enumerate(struct.unpack(fmt, p)):
                muestras.append((c["seq"], c["t0"] + k * 1000.0 / c["fs"], v, c["calidad"]))
        elif c["flujo"] == 3:
            n0 = c["seq"] * c["fs"]                      # índice de la primera muestra del segundo
            for k in range(c["n"]):
                if p[8 * k] == 0:
                    _, cal, fc, ruido, nrr, flags = DET_RES.unpack_from(p, 8 * k)
                    segundos.append((c["seq"], c["t0"], fc / 10, NOMBRE_CALIDAD[cal] if cal < 5 else cal,
                                     ruido / 1000, nrr, flags))
                else:
                    _, dec, pos, corr, motivo, _ = DET_CAN.unpack_from(p, 8 * k)
                    candidatos.append((c["seq"], n0 + pos, c["t0"] + pos * 1000.0 / c["fs"],
                                       NOMBRE_DECISION.get(dec, dec), "" if corr == -2000 else corr / 1000,
                                       NOMBRE_MOTIVO.get(motivo, motivo)))
        else:
            for k in range(c["n"]):
                eid, t, tipo, est, _, carga = EV.unpack_from(p, 32 * k)
                print(f"  evento {eid:6d} {hora(t)} [{NOMBRE_ESTADO[est] if est < len(NOMBRE_ESTADO) else est}] "
                      f"{NOMBRE_EV[tipo] if tipo < len(NOMBRE_EV) else tipo}: {texto_evento(tipo, carga)}")
    if versiones - {FORMATO_VERSION}:
        print(f"  AVISO: hay bloques con versión de formato {sorted(versiones - {FORMATO_VERSION})}; este lector "
              f"es para la {FORMATO_VERSION} (en la 0, EV_SYNC_RTC usaba int32 y no existía el flujo DETECTOR)",
              file=sys.stderr)
    print(f"{n_ok} bloques válidos, {n_mal} con CRC incorrecto; {len(muestras)} muestras, "
          f"{len(segundos)} segundos de detector, {len(candidatos)} candidatos "
          f"({sum(1 for x in candidatos if x[3] == 'qrs')} QRS)")
    if a.csv and muestras:
        with open(a.csv, "w") as f:
            f.write("seq,t_ms,valor,calidad\n")
            f.writelines(f"{s},{t:.1f},{v},{q}\n" for s, t, v, q in muestras)
    if a.csv and segundos:
        with open(a.csv, "w") as f:
            f.write("seq,t0_ms,fc_lpm,calidad,npki_spki,n_rr_validos,flags\n")
            f.writelines(",".join(map(str, x)) + "\n" for x in segundos)
        base = a.csv[:-4] if a.csv.endswith(".csv") else a.csv
        with open(base + "_candidatos.csv", "w") as f:
            f.write("seq,n_muestra,t_ms,decision,correlacion,motivo\n")
            f.writelines(f"{s},{n},{t:.1f},{d},{c},{m}\n" for s, n, t, d, c, m in candidatos)


if __name__ == "__main__":
    main()
