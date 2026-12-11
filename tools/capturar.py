#!/usr/bin/env python3
"""
Captura de mediciones de presión — Holter v4 · presión — Grupo 11 · IEE2913

Reemplaza a `pio device monitor`: muestra lo que imprime el ESP32, le envía los comandos
que escribes y guarda cada medición en su propio archivo:

    mediciones/
        2026-10-22_1310_brazo1.csv     una medición (t_ms, crudo, mmHg) con su encabezado
        2026-10-22_1316_brazo2.csv
        resumen.csv                    una fila por medición, con la referencia comercial
        log_2026-10-22_1305.txt        todo lo que llegó por el puerto (respaldo)

Uso (cerrar antes el monitor de PlatformIO y Teleplot: el puerto no se puede compartir):

    python tools/capturar.py COM4
    python tools/capturar.py COM4 --carpeta mediciones_luis

Comandos (se escriben aquí y se aprieta Enter):
    t                       tara (manguera DESCONECTADA)
    g brazo1                inicia una medición llamada "brazo1"
    g                       termina la medición en curso
    ref 118 76 64           referencia del monitor comercial: PAS PAD pulso (de la última medición)
    analizar                vuelve a analizar la última medición (p. ej. tras cambiar oscilometria.py)
    nota texto libre        agrega una nota a la última medición
    salir                   cierra el puerto y termina
    (cualquier otra cosa se envía tal cual al ESP32: p, m 100, ...)

Al terminar cada medición el firmware corre el algoritmo en la ESP32 (línea "# OSC ...", columnas
*_fw de resumen.csv) y este script lo corre en Python (la misma especificación que
lib/osc del firmware) y el resultado queda en resumen.csv junto a la referencia. Para el error
contra la referencia: python tools/evaluar.py mediciones/resumen.csv

Requiere pyserial:  pip install pyserial
El análisis además requiere numpy, pandas y scipy (sin ellos, solo se captura).
"""
import argparse
import csv
import datetime as dt
import os
import re
import sys
import threading

try:
    import serial
except ImportError:
    sys.exit("Falta pyserial. Instálalo con:  pip install pyserial")

RE_INICIO = re.compile(r"# CAPTURA INICIO nombre=(.+?) k=(-?[\d.]+) offset=(-?[\d.]+)")
RE_FIN = re.compile(r"# CAPTURA FIN")
RE_MUESTRA = re.compile(r"^C,(\d+),(-?\d+),(-?[\d.]+)$")
RE_OSC = re.compile(r"^# OSC codigo=")
COLUMNAS_RESUMEN = ["fecha", "nombre", "archivo", "muestras", "duracion_s", "muestras_por_s",
                    "k_cuentas_por_mmHg", "offset_raw", "p_max_mmHg",
                    "PAS_ref", "PAD_ref", "pulso_ref",
                    "codigo_osc", "PAM_osc", "PAS_osc", "PAD_osc", "pulso_osc",
                    "latidos", "rechazados", "irregularidad", "tasa_mmhg_s",
                    "codigo_fw", "PAM_fw", "PAS_fw", "PAD_fw", "t_calculo_ms", "notas"]

try:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import oscilometria
except ImportError as e:                       # sin numpy/pandas/scipy: solo se captura
    oscilometria = None
    ERROR_OSC = str(e)

# Qué hacer en la próxima medición según el resultado
CONSEJO = {
    "sin_cruce_pas": "la envolvente no bajó lo suficiente arriba: INFLA MÁS (unos 40 mmHg más)",
    "sin_cruce_pad": "terminaste antes de la PAD: deja bajar hasta < 30 mmHg antes de 'g'",
    "sin_maximo": "el máximo quedó en un extremo: infla más y deja bajar hasta < 30 mmHg",
    "movimiento": "hubo movimiento o golpes: brazo quieto y apoyado, sin hablar, y repetir",
    "amplitud_baja": "casi no hay oscilaciones: revisa el brazalete (ajuste, posición sobre la arteria)",
    "pocos_latidos": "muy pocos latidos: ¿se capturó el desinflado completo?",
}


def nombre_seguro(nombre):
    """Deja solo letras, números, guion y guion bajo (sirve como nombre de archivo en Windows)."""
    limpio = re.sub(r"[^A-Za-z0-9_-]+", "_", nombre).strip("_")
    return limpio or "sin_nombre"


class Capturador:
    def __init__(self, puerto, baudios, carpeta):
        self.carpeta = carpeta
        os.makedirs(carpeta, exist_ok=True)
        self.ruta_resumen = os.path.join(carpeta, "resumen.csv")
        ahora = dt.datetime.now().strftime("%Y-%m-%d_%H%M")
        self.log = open(os.path.join(carpeta, f"log_{ahora}.txt"), "a", encoding="utf-8")
        self.ser = serial.serial_for_url(puerto, baudios, timeout=0.2)
        self.lock = threading.Lock()
        self.activo = True
        self.archivo = None          # medición en curso
        self.escritor = None
        self.meta = None
        self.ultima = None           # fila de resumen de la última medición terminada
        self.ultima_ruta = None
        self.ultimo_eco = 0.0

    # ---------- lectura del puerto (hilo aparte) ----------
    def leer(self):
        resto = b""
        while self.activo:
            try:
                datos = self.ser.read(256)
            except serial.SerialException as e:
                print(f"\n[!] Se perdió el puerto: {e}")
                self.activo = False
                break
            if not datos:
                continue
            resto += datos
            while b"\n" in resto:
                linea, resto = resto.split(b"\n", 1)
                self.procesar(linea.decode("utf-8", errors="replace").strip())

    def procesar(self, linea):
        if not linea:
            return
        self.log.write(linea + "\n")
        self.log.flush()
        with self.lock:
            m = RE_MUESTRA.match(linea)
            if m and self.escritor:
                t_ms, crudo, mmhg = int(m.group(1)), int(m.group(2)), float(m.group(3))
                self.escritor.writerow([t_ms, crudo, f"{mmhg:.3f}"])
                self.meta["muestras"] += 1
                self.meta["ultimo_t"] = t_ms
                self.meta["p_max"] = max(self.meta["p_max"], mmhg)
                if t_ms - self.ultimo_eco >= 1000:          # en pantalla, 1 vez por segundo
                    self.ultimo_eco = t_ms
                    print(f"  [{self.meta['nombre']}] t={t_ms / 1000:5.1f} s  p={mmhg:7.2f} mmHg")
                return
            if linea.startswith(">"):                        # líneas de Teleplot: no se muestran
                return
            m = RE_INICIO.match(linea)
            if m:
                self.abrir_medicion(m.group(1), float(m.group(2)), float(m.group(3)))
            print(linea)
            if RE_FIN.match(linea):
                self.cerrar_medicion()
            elif RE_OSC.match(linea):
                self.resultado_firmware(linea)

    # ---------- archivos ----------
    def abrir_medicion(self, nombre, k, offset):
        if self.archivo:
            self.cerrar_medicion()
        fecha = dt.datetime.now()
        base = f"{fecha:%Y-%m-%d_%H%M}_{nombre_seguro(nombre)}"
        ruta = os.path.join(self.carpeta, base + ".csv")
        n = 2
        while os.path.exists(ruta):
            ruta = os.path.join(self.carpeta, f"{base}_{n}.csv")
            n += 1
        self.archivo = open(ruta, "w", newline="", encoding="utf-8")
        self.archivo.write(f"# medicion: {nombre}\n# fecha: {fecha:%Y-%m-%d %H:%M:%S}\n")
        self.archivo.write(f"# k_cuentas_por_mmHg: {k}\n# offset_raw: {offset:.0f}\n")
        self.archivo.write("# mmHg = (crudo - offset_raw) / k\n")
        self.escritor = csv.writer(self.archivo)
        self.escritor.writerow(["t_ms", "crudo", "mmHg"])
        self.meta = {"nombre": nombre, "fecha": fecha, "ruta": ruta, "k": k, "offset": offset,
                     "muestras": 0, "ultimo_t": 0, "p_max": float("-inf")}
        self.ultimo_eco = -1000
        print(f"[+] Guardando en {ruta}")

    def cerrar_medicion(self):
        if not self.archivo:
            return
        self.archivo.close()
        m = self.meta
        dur = m["ultimo_t"] / 1000.0
        self.ultima = {
            "fecha": f"{m['fecha']:%Y-%m-%d %H:%M:%S}", "nombre": m["nombre"],
            "archivo": os.path.basename(m["ruta"]), "muestras": m["muestras"],
            "duracion_s": f"{dur:.1f}",
            "muestras_por_s": f"{m['muestras'] / dur:.1f}" if dur > 0 else "",
            "k_cuentas_por_mmHg": m["k"], "offset_raw": f"{m['offset']:.0f}",
            "p_max_mmHg": f"{m['p_max']:.1f}" if m["muestras"] else "",
            "PAS_ref": "", "PAD_ref": "", "pulso_ref": "", "notas": "",
        }
        self.archivo = self.escritor = self.meta = None
        self.ultima_ruta = m["ruta"]
        print(f"[✓] Medición '{self.ultima['nombre']}' guardada: {self.ultima['muestras']} muestras, "
              f"{self.ultima['duracion_s']} s.")
        self.analizar_ultima()
        self.reescribir_resumen(nueva=self.ultima)
        print("    Anota la referencia:  ref <PAS> <PAD> <pulso>   (y si quieres: nota <texto>)")

    def analizar_ultima(self):
        """Corre el algoritmo oscilométrico sobre la última medición y deja el resultado en
        self.ultima (columnas *_osc de resumen.csv)."""
        if oscilometria is None:
            print(f"    (sin análisis: falta {ERROR_OSC}; pip install numpy pandas scipy)")
            return
        try:
            r = oscilometria.analizar_archivo(self.ultima_ruta)
        except Exception as e:                       # una captura vacía o cortada no debe botar el script
            print(f"    [!] No se pudo analizar: {e}")
            self.ultima["codigo_osc"] = "error"
            return
        f = lambda v, d=1: "" if v is None else f"{v:.{d}f}"
        self.ultima.update({
            "codigo_osc": r["codigo"], "PAM_osc": f(r.get("pam")), "PAS_osc": f(r.get("pas")),
            "PAD_osc": f(r.get("pad")), "pulso_osc": f(r.get("pulso_lpm"), 0),
            "latidos": r.get("n_latidos", ""), "rechazados": r.get("n_rechazados", ""),
            "irregularidad": f(r.get("irregularidad"), 3), "tasa_mmhg_s": f(r.get("tasa_mmhg_s"), 2)})
        u = self.ultima
        print(f"    ANÁLISIS: {r['codigo']}  PAS {u['PAS_osc'] or '—'}  PAD {u['PAD_osc'] or '—'}  "
              f"PAM {u['PAM_osc'] or '—'} mmHg  pulso {u['pulso_osc'] or '—'} lpm  "
              f"({u['latidos']} latidos, {u['rechazados']} rechazados, irregularidad {u['irregularidad'] or '—'})")
        if r["codigo"] in CONSEJO:
            print(f"    → {CONSEJO[r['codigo']]}")
        if r.get("tasa_mmhg_s") and r["tasa_mmhg_s"] > 6:
            print("    → desinflado muy rápido: cierra un poco la purga")
        p = oscilometria.cargar(self.ultima_ruta)[1]
        if len(p) and p[-1] > oscilometria.P_FIN_MMHG + 5:
            print(f"    → la captura terminó a {p[-1]:.0f} mmHg: deja bajar hasta < 30 antes de 'g'")

    def resultado_firmware(self, linea):
        """'# OSC codigo=ok PAS=... PAD=... PAM=... t_calculo_ms=...' → columnas *_fw y comparación
        con el análisis en Python (mismo algoritmo: deben coincidir a ~0,1 mmHg)."""
        if self.ultima is None:
            return
        kv = dict(par.split("=", 1) for par in linea[2:].split() if "=" in par)
        u = self.ultima
        u.update({"codigo_fw": kv.get("codigo", ""), "PAM_fw": kv.get("PAM", ""),
                  "PAS_fw": kv.get("PAS", ""), "PAD_fw": kv.get("PAD", ""),
                  "t_calculo_ms": kv.get("t_calculo_ms", "")})
        self.reescribir_resumen()
        if u.get("codigo_osc") and u["codigo_osc"] != "error":
            iguales = u["codigo_fw"] == u["codigo_osc"]
            for c in ("PAS", "PAD", "PAM"):
                a, b = u.get(c + "_fw", ""), u.get(c + "_osc", "")
                try:
                    iguales &= abs(float(a) - float(b)) <= 0.15
                except ValueError:
                    iguales &= (a in ("", "nan")) == (b in ("", "nan"))
            print("    ESP32 y Python " + ("coinciden" if iguales else
                  "DIFIEREN: revisar (¿oscilometria.py y lib/osc son la misma versión?)") +
                  f" · cálculo en la ESP32: {u['t_calculo_ms']} ms")

    def reescribir_resumen(self, nueva=None):
        """resumen.csv: una fila por medición; la última se puede completar con ref y nota."""
        filas = []
        if os.path.exists(self.ruta_resumen):
            with open(self.ruta_resumen, newline="", encoding="utf-8") as f:
                filas = list(csv.DictReader(f))
        if nueva is not None:
            filas.append(dict(nueva))
        elif self.ultima is not None:
            for fila in filas:
                if fila.get("archivo") == self.ultima["archivo"]:
                    fila.update(self.ultima)
        with open(self.ruta_resumen, "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, fieldnames=COLUMNAS_RESUMEN)
            w.writeheader()
            for fila in filas:
                w.writerow({c: fila.get(c, "") for c in COLUMNAS_RESUMEN})

    # ---------- comandos del usuario ----------
    def comando(self, texto):
        texto = texto.strip()
        if not texto:
            return True
        if texto == "salir":
            return False
        if texto.startswith("ref"):
            partes = texto.split()
            if self.ultima is None or len(partes) < 3:
                print("[!] Uso: ref <PAS> <PAD> [pulso], después de terminar una medición con g")
                return True
            self.ultima["PAS_ref"], self.ultima["PAD_ref"] = partes[1], partes[2]
            self.ultima["pulso_ref"] = partes[3] if len(partes) > 3 else ""
            with self.lock:
                self.reescribir_resumen()
            print(f"[✓] Referencia guardada para '{self.ultima['nombre']}'")
            return True
        if texto == "analizar":
            if self.ultima is None:
                print("[!] Todavía no hay una medición terminada")
                return True
            with self.lock:
                self.analizar_ultima()
                self.reescribir_resumen()
            return True
        if texto.startswith("nota "):
            if self.ultima is None:
                print("[!] Todavía no hay una medición terminada")
                return True
            nota = texto[5:].strip()
            self.ultima["notas"] = (self.ultima["notas"] + " | " + nota).strip(" |")
            with self.lock:
                self.reescribir_resumen()
            print(f"[✓] Nota guardada para '{self.ultima['nombre']}'")
            return True
        self.ser.write((texto + "\n").encode("utf-8"))
        return True

    def cerrar(self):
        self.activo = False
        with self.lock:
            if self.archivo:
                print("[!] Había una medición abierta: se guarda tal como quedó")
                self.cerrar_medicion()
        self.ser.close()
        self.log.close()


def main():
    ap = argparse.ArgumentParser(description="Captura de mediciones de presión (Grupo 11)")
    ap.add_argument("puerto", help="p. ej. COM4 (Windows) o /dev/ttyUSB0")
    ap.add_argument("--baudios", type=int, default=115200)
    ap.add_argument("--carpeta", default="mediciones", help="carpeta donde se guardan (por defecto: mediciones)")
    args = ap.parse_args()

    cap = Capturador(args.puerto, args.baudios, args.carpeta)
    hilo = threading.Thread(target=cap.leer, daemon=True)
    hilo.start()
    print(f"Conectado a {args.puerto}. Guardando en '{os.path.abspath(args.carpeta)}'.")
    print("Comandos: t | g <nombre> | g | ref <PAS> <PAD> <pulso> | nota <texto> | analizar | p | m <mmHg> | salir\n")
    try:
        while cap.activo:
            if not cap.comando(input()):
                break
    except (KeyboardInterrupt, EOFError):
        pass
    finally:
        cap.cerrar()
        print("Puerto cerrado.")


if __name__ == "__main__":
    main()
