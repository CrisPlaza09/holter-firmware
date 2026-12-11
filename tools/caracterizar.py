#!/usr/bin/env python3
"""caracterizar.py — Caracterización del prototipo a partir de lo que imprime el firmware por serie.

Funciona con la portátil V12 (firmware final, entornos portatil_final / portatil_final_prueba) y también
con la V11.9 (portatil_pcb): las columnas que la V11.9 no imprime (LED, válvulas reales, agenda, CPU,
máscara de alarmas técnicas) quedan vacías. Lee el puerto serie, guarda todo con la hora del PC y convierte las líneas del
firmware en tablas CSV para analizarlas después (ECG, presión, batería, BLE, microSD, tiempos del
lazo, memoria, alarmas y tiempo en cada estado de consumo).

Uso (cerrar antes el monitor de PlatformIO, porque el puerto no se puede compartir):

    pip install pyserial                (matplotlib es opcional: si está, se generan figuras)

    # Prueba de 20 min, con dos mediciones de presión por comando (min 2 y min 12)
    python tools/caracterizar.py --puerto COM4 --minutos 20 --carpeta caracterizacion/c20_01 --comandos "120:p,720:p"

    # Con el monitor del nodo cuidador al mismo tiempo (opcional)
    python tools/caracterizar.py --puerto COM4 --cuidador COM5 --minutos 20 --carpeta caracterizacion/c20_01 --comandos "120:p,720:p"

    # Prueba de 1 h
    python tools/caracterizar.py --puerto COM4 --minutos 60 --carpeta caracterizacion/c60_01 --comandos "120:p,1920:p,3420:p"

    # Volver a resumir una captura (por ejemplo, tras corregir el script)
    python tools/caracterizar.py --resumir caracterizacion/c20_01

    # Energía (otro día, con las corrientes medidas con el multímetro en corrientes.json)
    python tools/caracterizar.py --resumir caracterizacion/c20_01 --corrientes caracterizacion/corrientes.json

Al abrir el puerto, la ESP32 se REINICIA (pyserial mueve DTR/RTS). Es lo esperado: la captura parte
desde el arranque, con la tara del HX711 (la manguera debe estar DESCONECTADA en ese momento).

--comandos "t:c,t:c" envía la letra c al segundo t de la captura (p = medir presión, a = abortar,
t = tara, b = batería, s = microSD). Además el script envía 'm' cada --metricas segundos (10 por
defecto) para recibir los tiempos del lazo y la memoria; 'm' reinicia los máximos, así que cada
fila de metricas.csv es el máximo de ese intervalo.

Archivos en la carpeta:
    crudo_portatil.txt   todas las líneas de la portátil con la hora del PC (respaldo: todo sale de aquí)
    crudo_cuidador.txt   ídem del nodo cuidador (si se dio --cuidador)
    segundos.csv         una fila por segundo del equipo (línea "[N s] ...")
    metricas.csv         lazo, HX711, t_bp, OLED y memoria (línea "#métricas", cada --metricas s)
    sd.csv               microSD cada 10 s (línea "#sd")
    bateria.csv          batería cada 10 s (línea "#batería")
    historico.csv        histórico BLE (línea "  histórico ...")
    eventos.csv          alarmas, estados, BLE, presión, abortos, avisos y reinicios, en orden
    presion.csv          una fila por medición de presión (resultado y análisis oscilométrico)
    cuidador_mem.csv     memoria del cuidador (líneas "#mem", si hay captura del cuidador)
    resumen.txt          el resumen que se imprime al final
    figuras.png          (si hay matplotlib)
"""
import argparse, csv, json, math, os, re, statistics as st, sys, threading, time

# ------------------------------------------------------------------ formatos del firmware
# src/portatil_v7/main.cpp (V9–V11.9). Si cambia un printf, cambiar aquí.
RE_SEG = re.compile(
    r"^\[(?P<s>\d+) s\] (?P<estado>.+?) \| FC (?P<fc_inv>\(inválida\) )?(?P<fc>-?[\d.]+) \| calidad (?P<calidad>.+?) \| "
    r"alarmas fis (?P<fis>\d+) tec (?P<tec>\d+)(?P<resto>.*?) \| ble (?P<ble>\w+) \| enviados (?P<enviados>\d+), "
    r"descartes (?P<desc_cola>\d+)/(?P<desc_ble>\d+)\s*$")
RE_PA = re.compile(r"PA (?P<fase>reposo|inflando|desinflando|purgando|\?) (?P<p>-?[\d.]+)/(?P<obj>[\d.]+) mmHg bomba (?P<bomba>\d+) \((?P<hx>\d+)/s\)")
RE_PA_TARA = re.compile(r"PA tarando \((?P<hx>\d+)/s\)")
RE_V12 = re.compile(r"led (?P<led>\d+) ms \| valv (?P<purga>[01])(?P<bloqueo>[01]) \| agenda (?P<agenda>desarmada|-|\d+ s) \| "
                    r"cpu (?P<cpu>\d+) \| tec 0x(?P<tec>[0-9a-fA-F]{2})")
RE_AGENDA_INI = re.compile(r"^#agenda: medición (?P<origen>automática|manual) (?P<n>\d+)")
RE_BAT = re.compile(r"bat (?P<v>[\d.]+) V (?P<soc>\d+) %(?P<baja> BAJA)? \(pin (?P<pin>\d+) mV\)")
RE_HIST = re.compile(
    r"^histórico (?P<estado>ENVIANDO|en espera) \| enviados (?P<enviados>\d+) \(bloques (?P<bloques>\d+), marcas (?P<marcas>\d+)\), "
    r"descartes (?P<descartes>\d+) \| pedidos (?P<pedidos>\d+), rechazados (?P<rechazados>\d+), retransmisiones (?P<retrans>\d+), "
    r"terminados (?P<terminados>\d+), abandonados (?P<abandonados>\d+)")
RE_SD = re.compile(
    r"^#sd S(?P<sesion>\d+) (?P<montada>montada|SIN MONTAR) \| escritos (?P<escritos>\d+), descartados (?P<descartados>\d+), "
    r"rechazados (?P<rechazados>\d+), rellenos (?P<rellenos>\d+) \| fallas (?P<fallas>\d+), montajes (?P<montajes>\d+) \| "
    r"sinc (?P<sinc>\d+) \| máx escritura (?P<max_esc_ms>[\d.]+) ms, máx con f_sync (?P<max_sinc_ms>[\d.]+) ms \| "
    r"pool libre (?P<pool>\d+) \(mín (?P<pool_min>\d+)\)")
RE_BATERIA = re.compile(
    r"^#batería \| pin (?P<pin>\d+) mV \(última lectura\) -> (?P<v_inst>[\d.]+) V instantánea \| promedio (?P<v_prom>[\d.]+) V "
    r"\((?P<n>\d+) lecturas\) -> (?P<v_celda>[\d.]+) V por celda \| carga (?P<soc>sin medición|\d+ %) \| estado (?P<estado>\S+)")
RE_MET = re.compile(
    r"^#métricas \| lazo: máx (?P<lazo_us>\d+) us de cómputo, atraso máx (?P<atraso_us>\d+) us \| HX711 lectura máx (?P<hx_us>\d+) us \| "
    r"t_bp máx (?P<tbp_ms>[\d.]+) ms \| OLED (?P<oled_n>\d+) refrescos, máx (?P<oled_ms>[\d.]+) ms \| "
    r"heap libre (?P<heap>\d+) \(mín (?P<heap_min>\d+)\)")
RE_ALARMA = re.compile(r"^alarma id (?P<id>\d+) (?P<nombre>.+?) (?P<accion>ACTIVA|termina) \(prioridad (?P<prio>\d+), valor (?P<valor>-?\d+)\)")
RE_CONF = re.compile(r"^confirmada la alarma (?P<id>\d+)")
RE_PRES_OK = re.compile(r"^#presión (?P<n>\d+): (?P<pas>[\d.]+)/(?P<pad>[\d.]+) mmHg \(PAM (?P<pam>[\d.]+)\), FC (?P<fc>[\d.]+), (?P<osc>\d+) oscilaciones")
RE_PRES_MAL = re.compile(r"^#presión (?P<n>\d+): sin resultado \(código (?P<codigo>\d+)(?:, abortada: (?P<motivo>.+))?\)")
RE_PRES_INICIO = re.compile(r"^#presión (?P<n>\d+): inflando")
RE_OBJETIVO = re.compile(r"^#presión: (?P<obj>[\d.]+) mmHg alcanzados en (?P<t>[\d.]+) s")
RE_OSC = re.compile(r"^# OSC (?P<kv>.+)$")
RE_MEM_CUIDADOR = re.compile(r"^#mem (?P<etapa>.+?): heap libre (?P<heap>\d+), bloque mayor (?P<bloque>\d+), mínimo (?P<minimo>\d+)")

ESTADOS = ["arranque", "monitoreo", "medicion de presion", "descarga del brazalete", "falla", "apagado seguro"]
CALIDADES = ["valida", "desconectado", "saturacion", "ruido", "aprendiendo", "pausa (presion)"]

COLS_SEG = ["t_pc", "hora_pc", "s", "estado", "fc_valida", "fc_lpm", "calidad", "alarmas_fis", "alarmas_tec",
            "pa_fase", "pa_mmhg", "pa_objetivo", "bomba_duty", "hx_lecturas_s", "purga_cerrada", "bloqueo_cerrado",
            "bat_v", "bat_soc", "bat_baja", "bat_pin_mv", "ble_conectado", "ble_enviados", "descartes_cola", "descartes_ble",
            "led_ms", "agenda_s", "cpu_mhz", "tec_mascara"]       # V12
# Bits de vivo_t.fallas_tecnicas (contratos.h)
TEC_BITS = {0x01: "electrodo", 0x02: "calidad", 0x04: "bateria_baja", 0x08: "caida_presion", 0x10: "microsd",
            0x20: "bateria_critica", 0x40: "falla_neumatica"}


# ------------------------------------------------------------------ captura
def lector(puerto, archivo, parar, contador, eco):
    """Hilo: lee líneas del puerto y las escribe con la hora del PC."""
    with open(archivo, "a", encoding="utf-8") as f:
        while not parar.is_set():
            try:
                linea = puerto.readline().decode("utf-8", errors="replace").rstrip("\r\n")
            except Exception as e:                     # puerto desconectado
                f.write(f"{time.time():.3f} >>> error del puerto: {e}\n")
                time.sleep(1)
                continue
            if not linea:
                continue
            f.write(f"{time.time():.3f} {linea}\n")
            contador[0] += 1
            if eco and es_importante(linea):
                print(f"\n  {linea[:150]}")


def es_importante(l):
    l = l.strip()
    return (l.startswith(("#Holter", "#ABORTO", "#estado", "#ble conectado", "#ble desconectado", "alarma id",
                          "confirmada la alarma", "#oled", "#sd sin", "#sd tarjeta"))
            or RE_PRES_OK.match(l) is not None or RE_PRES_MAL.match(l) is not None)


def abrir(nombre, baudios):
    import serial
    if nombre.startswith(("socket://", "rfc2217://", "loop://")):
        return serial.serial_for_url(nombre, timeout=0.5)
    return serial.Serial(nombre, baudios, timeout=0.5)


def capturar(a):
    carpeta = os.path.abspath(a.carpeta)
    if os.path.exists(os.path.join(carpeta, "crudo_portatil.txt")) and not a.sobrescribir:
        sys.exit(f"{carpeta} ya tiene una captura. Usa otra carpeta o --sobrescribir.")
    os.makedirs(carpeta, exist_ok=True)
    for n in ("crudo_portatil.txt", "crudo_cuidador.txt"):
        if os.path.exists(os.path.join(carpeta, n)):
            os.remove(os.path.join(carpeta, n))

    comandos = []
    if a.comandos:
        for par in a.comandos.split(","):
            t, c = par.split(":")
            comandos.append((float(t), c.strip()))
    if a.metricas > 0:
        t = a.metricas
        while t < a.minutos * 60:
            comandos.append((t, "m"))
            t += a.metricas
    comandos.sort()

    info = {"inicio_pc": time.time(), "inicio_local": time.strftime("%Y-%m-%d %H:%M:%S"), "puerto": a.puerto,
            "cuidador": a.cuidador, "minutos": a.minutos, "comandos": a.comandos, "metricas_s": a.metricas,
            "nota": a.nota}
    with open(os.path.join(carpeta, "info.json"), "w", encoding="utf-8") as f:
        json.dump(info, f, ensure_ascii=False, indent=2)

    parar = threading.Event()
    p = abrir(a.puerto, a.baudios)
    n_p = [0]
    hilos = [threading.Thread(target=lector, args=(p, os.path.join(carpeta, "crudo_portatil.txt"), parar, n_p, True), daemon=True)]
    pc, n_c = None, [0]
    if a.cuidador:
        pc = abrir(a.cuidador, a.baudios_cuidador)
        hilos.append(threading.Thread(target=lector, args=(pc, os.path.join(carpeta, "crudo_cuidador.txt"), parar, n_c, False),
                                      daemon=True))
    for h in hilos:
        h.start()

    t0 = time.time()
    dur = a.minutos * 60
    print(f"Capturando {a.minutos} min en {carpeta} (Ctrl+C para terminar antes; lo capturado queda guardado)")
    try:
        while time.time() - t0 < dur:
            ahora = time.time() - t0
            while comandos and comandos[0][0] <= ahora:
                _, c = comandos.pop(0)
                p.write(c.encode())
                with open(os.path.join(carpeta, "crudo_portatil.txt"), "a", encoding="utf-8") as f:
                    f.write(f"{time.time():.3f} >>> comando '{c}'\n")
                if c != "m":
                    print(f"\n[{ahora/60:5.1f} min] comando '{c}' enviado")
            print(f"\r{ahora/60:5.1f}/{a.minutos} min | portátil {n_p[0]} líneas"
                  + (f" | cuidador {n_c[0]} líneas" if pc else ""), end="", flush=True)
            time.sleep(0.5)
    except KeyboardInterrupt:
        print("\nInterrumpido: se resume lo capturado.")
    finally:
        p.write(b"m")                                  # métricas finales
        time.sleep(1.5)
        parar.set()
        time.sleep(0.6)
        p.close()
        if pc:
            pc.close()
    print()
    resumir(carpeta, a.corrientes)


# ------------------------------------------------------------------ lectura de una captura
def lineas(archivo):
    if not os.path.exists(archivo):
        return
    for l in open(archivo, encoding="utf-8", errors="replace"):
        l = l.rstrip("\n")
        sp = l.find(" ")
        if sp < 0:
            continue
        try:
            t = float(l[:sp])
        except ValueError:
            continue
        yield t, l[sp + 1:]


def num(x, tipo=float):
    try:
        return tipo(x)
    except (TypeError, ValueError):
        return None


def parsear(carpeta):
    seg, met, sd, bat, hist, evt, pres, mem_c = [], [], [], [], [], [], [], []
    pres_actual = None
    reinicios = 0
    origen_sig = ""
    for t, l in lineas(os.path.join(carpeta, "crudo_portatil.txt")):
        ls = l.strip()
        if ls.startswith(">>>"):
            evt.append([t, "", "comando", ls[4:]]); continue
        if ls.startswith("#Holter"):
            reinicios += 1
            evt.append([t, "", "arranque", ls]); continue
        m = RE_SEG.match(ls)
        if m:
            g = m.groupdict()
            resto = g["resto"]
            fila = {"t_pc": t, "hora_pc": time.strftime("%H:%M:%S", time.localtime(t)), "s": int(g["s"]), "estado": g["estado"], "fc_valida": 0 if g["fc_inv"] else 1,
                    "fc_lpm": float(g["fc"]), "calidad": g["calidad"], "alarmas_fis": int(g["fis"]), "alarmas_tec": int(g["tec"]),
                    "pa_fase": "", "pa_mmhg": "", "pa_objetivo": "", "bomba_duty": "", "hx_lecturas_s": "",
                    "purga_cerrada": "", "bloqueo_cerrado": "",
                    "bat_v": "", "bat_soc": "", "bat_baja": "", "bat_pin_mv": "",
                    "ble_conectado": 1 if g["ble"] == "conectado" else 0, "ble_enviados": int(g["enviados"]),
                    "descartes_cola": int(g["desc_cola"]), "descartes_ble": int(g["desc_ble"])}
            mp = RE_PA.search(resto)
            if mp:
                fase = mp["fase"]
                fila.update(pa_fase=fase, pa_mmhg=float(mp["p"]), pa_objetivo=float(mp["obj"]), bomba_duty=int(mp["bomba"]),
                            hx_lecturas_s=int(mp["hx"]),
                            # lib/neumatica: purga NA cerrada (energizada) mientras se mide; bloqueo solo al inflar
                            purga_cerrada=1 if fase in ("inflando", "desinflando") else 0,
                            bloqueo_cerrado=1 if fase == "inflando" else 0)
            elif "PA tarando" in resto:
                mt = RE_PA_TARA.search(resto)
                fila.update(pa_fase="tarando", hx_lecturas_s=int(mt["hx"]) if mt else "")
            elif "PA sin HX711" in resto:
                fila.update(pa_fase="sin_hx711")
            fila.update(led_ms="", agenda_s="", cpu_mhz="", tec_mascara="")
            mv = RE_V12.search(resto)
            if mv:                                    # V12: válvulas reales (no deducidas de la fase)
                ag = mv["agenda"]
                fila.update(led_ms=int(mv["led"]), purga_cerrada=int(mv["purga"]), bloqueo_cerrado=int(mv["bloqueo"]),
                            agenda_s=-1 if ag == "desarmada" else ("" if ag == "-" else int(ag.split()[0])),
                            cpu_mhz=int(mv["cpu"]), tec_mascara=int(mv["tec"], 16))
            mb = RE_BAT.search(resto)
            if mb:
                fila.update(bat_v=float(mb["v"]), bat_soc=int(mb["soc"]), bat_baja=1 if mb["baja"] else 0, bat_pin_mv=int(mb["pin"]))
            seg.append(fila); continue
        m = RE_MET.match(ls)
        if m:
            met.append({"t_pc": t, **{k: num(v) for k, v in m.groupdict().items()}}); continue
        m = RE_SD.match(ls)
        if m:
            d = m.groupdict()
            sd.append({"t_pc": t, "sesion": int(d["sesion"]), "montada": 1 if d["montada"] == "montada" else 0,
                       **{k: num(v) for k, v in d.items() if k not in ("sesion", "montada")}}); continue
        if ls.startswith("#sd sin tarjeta"):
            sd.append({"t_pc": t, "sesion": "", "montada": 0}); continue
        m = RE_BATERIA.match(ls)
        if m:
            d = m.groupdict()
            soc = d["soc"].replace(" %", "")
            bat.append({"t_pc": t, "pin_mv": int(d["pin"]), "v_inst": float(d["v_inst"]), "v_prom": float(d["v_prom"]),
                        "n_lecturas": int(d["n"]), "v_celda": float(d["v_celda"]), "soc": num(soc, int), "estado": d["estado"]}); continue
        m = RE_HIST.match(ls)
        if m:
            d = m.groupdict()
            hist.append({"t_pc": t, "estado": d["estado"], **{k: int(v) for k, v in d.items() if k != "estado"}}); continue
        m = RE_ALARMA.match(ls)
        if m:
            evt.append([t, seg[-1]["s"] if seg else "", "alarma_" + ("activa" if m["accion"] == "ACTIVA" else "termina"),
                        f"{m['nombre']} id={m['id']} prioridad={m['prio']} valor={m['valor']}"]); continue
        m = RE_CONF.match(ls)
        if m:
            evt.append([t, seg[-1]["s"] if seg else "", "alarma_confirmada", f"id={m['id']}"]); continue
        m = RE_AGENDA_INI.match(ls)
        if m:
            origen_sig = "auto" if m["origen"] == "automática" else "manual"
            evt.append([t, seg[-1]["s"] if seg else "", "agenda", ls]); continue
        m = RE_PRES_INICIO.match(ls)
        if m:
            pres_actual = {"n": int(m["n"]), "origen": origen_sig, "t_inicio_pc": t, "s_inicio": seg[-1]["s"] if seg else "", "t_objetivo_s": "",
                           "pas": "", "pad": "", "pam": "", "fc": "", "oscilaciones": "", "codigo": "", "motivo": "",
                           "duracion_s": "", "osc": ""}
            pres.append(pres_actual)
            evt.append([t, pres_actual["s_inicio"], "presion_inicio", f"medicion {m['n']}"]); continue
        m = RE_OBJETIVO.match(ls)
        if m and pres_actual:
            pres_actual["t_objetivo_s"] = float(m["t"]); continue
        m = RE_OSC.match(ls)
        if m and pres_actual is not None:
            pres_actual["osc"] = m["kv"]; continue
        m = RE_PRES_OK.match(ls) or RE_PRES_MAL.match(ls)
        if m:
            d = m.groupdict()
            r = pres_actual if (pres_actual and pres_actual["n"] == int(d["n"])) else None
            if r is None:
                r = {"n": int(d["n"]), "origen": "", "t_inicio_pc": "", "s_inicio": "", "t_objetivo_s": "", "pas": "", "pad": "", "pam": "",
                     "fc": "", "oscilaciones": "", "codigo": "", "motivo": "", "duracion_s": "", "osc": ""}
                pres.append(r)
            if "pas" in d and d.get("pas"):
                r.update(pas=float(d["pas"]), pad=float(d["pad"]), pam=float(d["pam"]), fc=float(d["fc"]),
                         oscilaciones=int(d["osc"]), codigo=0)
            else:
                r.update(codigo=int(d["codigo"]), motivo=d.get("motivo") or "")
            if r["t_inicio_pc"] != "":
                r["duracion_s"] = round(t - r["t_inicio_pc"], 1)
            evt.append([t, seg[-1]["s"] if seg else "", "presion_resultado",
                        f"{r['pas']}/{r['pad']} mmHg" if r["codigo"] == 0 else f"codigo {r['codigo']} {r['motivo']}"])
            pres_actual = None
            origen_sig = ""
            continue
        for pref, tipo in (("#ABORTO", "presion_aborto"), ("#estado", "estado"), ("#ble conectado", "ble_conectado"),
                           ("#ble desconectado", "ble_desconectado"), ("#aviso presión", "aviso_presion"),
                           ("#presión: tara", "presion_tara"), ("#ctrl", "ctrl"), ("#sd recuperación", "sd_recuperacion"),
                           ("#oled", "oled"), ("#pines", "pines"), ("#crc32", "crc32"), ("#portátil", "listo"),
                           ("#sd tarjeta", "sd_tarjeta"), ("#sd la tarjeta", "sd_error"), ("Guru Meditation", "PANICO"),
                           ("Backtrace", "PANICO"), ("rst:", "reset_hw"), ("#presión: ", "presion_info"),
                           ("#APAGADO", "apagado_seguro"), ("#falla neumática", "falla_neumatica"), ("#agenda", "agenda"),
                           ("#cpu", "cpu"), ("#apagado", "apagado_config")):
            if ls.startswith(pref):
                evt.append([t, seg[-1]["s"] if seg else "", tipo, ls]); break

    for t, l in lineas(os.path.join(carpeta, "crudo_cuidador.txt")):
        m = RE_MEM_CUIDADOR.match(l.strip())
        if m:
            mem_c.append({"t_pc": t, "etapa": m["etapa"], "heap": int(m["heap"]), "bloque_mayor": int(m["bloque"]),
                          "minimo": int(m["minimo"])})
    return seg, met, sd, bat, hist, evt, pres, mem_c, reinicios


def escribir_csv(ruta, filas, cols=None):
    if not filas:
        return
    cols = cols or list(filas[0].keys())
    with open(ruta, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction="ignore")
        w.writeheader()
        for r in filas:
            w.writerow(r)


# ------------------------------------------------------------------ resumen
def pct(n, d):
    return f"{100.0 * n / d:.1f} %" if d else "--"


def pendiente(xs, ys):
    """Mínimos cuadrados: y = a + b·x. Devuelve b (o None)."""
    if len(xs) < 3:
        return None
    mx, my = st.mean(xs), st.mean(ys)
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx == 0:
        return None
    return sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx


def percentil(v, q):
    v = sorted(v)
    if not v:
        return None
    k = (len(v) - 1) * q
    i = int(math.floor(k))
    return v[i] if i + 1 >= len(v) else v[i] + (v[i + 1] - v[i]) * (k - i)


def tiempos_consumo(seg):
    """Segundos en cada estado que cambia el consumo (para el modelo de energía)."""
    n = len(seg)
    t = {
        "total": n,
        "ble_conectado": sum(r["ble_conectado"] for r in seg),
        "bomba": sum(1 for r in seg if (r["bomba_duty"] or 0) > 0),
        "purga_cerrada": sum(1 for r in seg if r["purga_cerrada"] == 1),
        "bloqueo_cerrado": sum(1 for r in seg if r["bloqueo_cerrado"] == 1),
        "oled_encendida": sum(1 for r in seg if r["alarmas_fis"] + r["alarmas_tec"] > 0),
        # El vibrador parpadea 300 ms/s con alguna alarma SIN confirmar y fuera de la medición. La línea
        # por segundo no dice si está confirmada: se cuenta el tiempo con alarma y fuera de la medición
        # (cota superior) y se aplica el 30 % de ciclo.
        "vibrador_cota": 0.3 * sum(1 for r in seg if r["alarmas_fis"] + r["alarmas_tec"] > 0
                                     and r["estado"] in ("monitoreo", "arranque")),
    }
    if any(r.get("led_ms", "") != "" for r in seg):        # V12: tiempo REAL del LED (no cota)
        t["led_alarma"] = sum(r["led_ms"] for r in seg if r["led_ms"] != "") / 1000.0
        del t["vibrador_cota"]
    return t


def resumir(carpeta, corrientes=None):
    seg, met, sd, bat, hist, evt, pres, mem_c, reinicios = parsear(carpeta)
    escribir_csv(os.path.join(carpeta, "segundos.csv"), seg, COLS_SEG)
    escribir_csv(os.path.join(carpeta, "metricas.csv"), met)
    escribir_csv(os.path.join(carpeta, "sd.csv"), sd)
    escribir_csv(os.path.join(carpeta, "bateria.csv"), bat)
    escribir_csv(os.path.join(carpeta, "historico.csv"), hist)
    escribir_csv(os.path.join(carpeta, "presion.csv"), pres)
    escribir_csv(os.path.join(carpeta, "cuidador_mem.csv"), mem_c)
    if evt:
        with open(os.path.join(carpeta, "eventos.csv"), "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            w.writerow(["t_pc", "s_equipo", "tipo", "detalle"])
            w.writerows(evt)

    R = []
    def p(x=""):
        R.append(x)

    p(f"Caracterización: {carpeta}")
    if not seg:
        p("No hay líneas '[N s]': ¿puerto o baudios equivocados, o el firmware no es portatil_v7/portatil_pcb?")
        texto = "\n".join(R)
        print(texto)
        open(os.path.join(carpeta, "resumen.txt"), "w", encoding="utf-8").write(texto + "\n")
        return

    n = len(seg)
    dur_pc = seg[-1]["t_pc"] - seg[0]["t_pc"]
    p(f"Duración: {dur_pc/60:.1f} min de PC, {n} filas por segundo, {reinicios} arranque(s) del firmware")
    saltos = sum(1 for a, b in zip(seg, seg[1:]) if b["s"] != a["s"] + 1)
    perdidas = sum(max(0, b["s"] - a["s"] - 1) for a, b in zip(seg, seg[1:]) if b["s"] > a["s"])
    p(f"Continuidad: {saltos} discontinuidades en el contador de segundos ({perdidas} segundos sin línea; "
      f"un reinicio vuelve el contador a 0)")
    ritmo = (seg[-1]["s"] - seg[0]["s"]) / dur_pc if dur_pc > 0 and saltos == 0 else None
    if ritmo:
        p(f"Reloj del equipo contra el PC: {ritmo:.5f} s/s ({(ritmo - 1) * 1e6:+.0f} ppm; incluye la latencia del puerto, "
          f"ver en capturas largas)")

    p("\n== Estados (FSM)")
    for e in ESTADOS:
        k = sum(1 for r in seg if r["estado"] == e)
        if k:
            p(f"  {e:<24} {k:6d} s  {pct(k, n)}")

    p("\n== ECG")
    for c in CALIDADES:
        k = sum(1 for r in seg if r["calidad"] == c)
        if k:
            p(f"  calidad {c:<18} {k:6d} s  {pct(k, n)}")
    fcs = [r["fc_lpm"] for r in seg if r["fc_valida"]]
    p(f"  FC válida {len(fcs)} s ({pct(len(fcs), n)})" + (
        f": media {st.mean(fcs):.1f}, mín {min(fcs):.1f}, máx {max(fcs):.1f}, desv. {st.pstdev(fcs):.1f} lpm" if fcs else ""))

    p("\n== Alarmas")
    act = [e for e in evt if e[2] == "alarma_activa"]
    p(f"  {len(act)} activaciones, {sum(1 for e in evt if e[2] == 'alarma_termina')} términos, "
      f"{sum(1 for e in evt if e[2] == 'alarma_confirmada')} confirmaciones")
    por = {}
    for e in act:
        nombre = e[3].split(" id=")[0]
        por[nombre] = por.get(nombre, 0) + 1
    for k, v in sorted(por.items(), key=lambda x: -x[1]):
        p(f"    {k}: {v}")
    k = sum(1 for r in seg if r["alarmas_fis"] + r["alarmas_tec"] > 0)
    p(f"  Tiempo con alguna alarma activa: {k} s ({pct(k, n)})")
    if any(r["tec_mascara"] != "" for r in seg):          # V12: técnicas por bit
        for bit, nombre in TEC_BITS.items():
            kb = sum(1 for r in seg if r["tec_mascara"] != "" and r["tec_mascara"] & bit)
            if kb:
                p(f"    técnica {nombre:<16} activa {kb} s")
        led = sum(r["led_ms"] for r in seg if r["led_ms"] != "")
        p(f"  LED de alarma encendido {led / 1000:.1f} s en total ({pct(led / 1000, n)} del tiempo)")
    if any(e[2] == "apagado_seguro" for e in evt):
        p("  APAGADO SEGURO durante la captura: " + " / ".join(e[3] for e in evt if e[2] == "apagado_seguro"))

    p("\n== Presión")
    p(f"  {len(pres)} mediciones" + (f" ({sum(1 for r in pres if r.get('origen') == 'manual')} manuales, "
                                     f"{sum(1 for r in pres if r.get('origen') == 'auto')} automáticas)"
                                     if any(r.get("origen") for r in pres) else ""))
    for r in pres:
        if r["codigo"] == 0:
            p(f"    #{r['n']} {r.get('origen', '')}: {r['pas']:.0f}/{r['pad']:.0f} mmHg (PAM {r['pam']:.0f}), FC {r['fc']:.0f}, {r['oscilaciones']} osc., "
              f"objetivo en {r['t_objetivo_s']} s, total {r['duracion_s']} s")
        elif r["codigo"] == "":
            p(f"    #{r['n']} {r.get('origen', '')}: en curso al terminar la captura")
        else:
            p(f"    #{r['n']} {r.get('origen', '')}: sin resultado (código {r['codigo']}) {r['motivo']} · {r['duracion_s']} s")
    for f_ in ("inflando", "desinflando", "purgando"):
        k = sum(1 for r in seg if r["pa_fase"] == f_)
        if k:
            p(f"  fase {f_:<12} {k:5d} s")
    hx = [r["hx_lecturas_s"] for r in seg if r["pa_fase"] in ("inflando", "desinflando") and r["hx_lecturas_s"] != ""]
    if hx:
        p(f"  HX711 durante la medición: {st.mean(hx):.1f} lecturas/s (mín {min(hx)}); "
          f"{sum(1 for e in evt if e[2] == 'aviso_presion')} avisos")
    reposo = [r["pa_mmhg"] for r in seg if r["pa_fase"] == "reposo" and r["pa_mmhg"] != ""]
    if len(reposo) > 10:
        p(f"  Presión en reposo (deriva del cero): media {st.mean(reposo):.2f}, desv. {st.pstdev(reposo):.2f}, "
          f"rango {min(reposo):.1f}…{max(reposo):.1f} mmHg")

    p("\n== Batería (sin carga; durante la medición no se promedia)")
    bv = [(r["s"], r["bat_v"]) for r in seg if r["bat_v"] != "" and r["estado"] == "monitoreo"]
    if bv:
        vs = [v for _, v in bv]
        p(f"  Promedio informado: inicio {vs[0]:.3f} V, fin {vs[-1]:.3f} V, mín {min(vs):.3f}, máx {max(vs):.3f} V")
        b = pendiente([t - bv[0][0] for t, _ in bv], vs)
        if b is not None:
            p(f"  Pendiente (mínimos cuadrados): {b * 3600 * 1000:+.1f} mV/h. Ojo: en 20 min la caída esperada es del orden "
              f"del ruido del ADC; el consumo se obtiene con el multímetro (resumen de energía)")
    pins = [r["pin_mv"] for r in bat]
    if len(pins) > 2:
        p(f"  Pin del divisor (lectura instantánea, cada 10 s): desv. {st.pstdev(pins):.1f} mV (ruido del ADC)")

    p("\n== BLE")
    con = sum(r["ble_conectado"] for r in seg)
    p(f"  Conectado {con} s ({pct(con, n)}); {sum(1 for e in evt if e[2] == 'ble_conectado')} conexiones, "
      f"{sum(1 for e in evt if e[2] == 'ble_desconectado')} desconexiones")
    if n > 1:
        de = seg[-1]["ble_enviados"] - seg[0]["ble_enviados"]
        p(f"  Notificaciones en vivo enviadas: {de} ({de / max(1, con):.2f} por segundo conectado); "
          f"descartes cola {seg[-1]['descartes_cola']}, BLE {seg[-1]['descartes_ble']}")
    if hist:
        h = hist[-1]
        p(f"  Histórico: {h['enviados']} bloques enviados, {h['descartes']} descartes, {h['pedidos']} pedidos, "
          f"{h['retrans']} retransmisiones, {h['terminados']} terminados, {h['abandonados']} abandonados")
        env = sum(1 for r in hist if r["estado"] == "ENVIANDO")
        p(f"  Segundos enviando histórico: {env}")

    p("\n== microSD")
    sdm = [r for r in sd if r.get("montada") == 1]
    if sdm:
        a, z = sdm[0], sdm[-1]
        dt = z["t_pc"] - a["t_pc"]
        p(f"  Sesión S{z['sesion']:04d}: {z['escritos']:.0f} bloques escritos"
          + (f" ({(z['escritos'] - a['escritos']) / dt:.2f} bloques/s)" if dt > 0 else ""))
        p(f"  Descartados {z['descartados']:.0f}, rechazados {z['rechazados']:.0f}, fallas {z['fallas']:.0f}, montajes {z['montajes']:.0f}")
        p(f"  Escritura máx {max(r['max_esc_ms'] for r in sdm):.1f} ms; con f_sync máx {max(r['max_sinc_ms'] for r in sdm):.1f} ms; "
          f"pool libre mín {min(r['pool_min'] for r in sdm):.0f}")
    elif sd:
        p("  SIN tarjeta montada")

    cpus = sorted({r["cpu_mhz"] for r in seg if r["cpu_mhz"] != ""})
    p("\n== Tiempo real y memoria (cada fila de metricas.csv = máximo del intervalo)"
      + (f" · CPU {', '.join(str(c) for c in cpus)} MHz" if cpus else ""))
    if met:
        lz = [r["lazo_us"] for r in met]
        at = [r["atraso_us"] for r in met]
        p(f"  Cómputo del lazo de 250 Hz (presupuesto 4000 us): máx {max(lz):.0f} us, p95 {percentil(lz, .95):.0f} us, "
          f"mediana {st.median(lz):.0f} us -> {max(lz) / 40:.1f} % del período en el peor caso")
        p(f"  Atraso del tick: máx {max(at):.0f} us, p95 {percentil(at, .95):.0f} us; intervalos con atraso > 4000 us: "
          f"{sum(1 for x in at if x > 4000)} de {len(at)}")
        p(f"  HX711 lectura máx {max(r['hx_us'] for r in met):.0f} us · t_bp máx {max(r['tbp_ms'] for r in met):.1f} ms · "
          f"OLED {met[-1]['oled_n']:.0f} refrescos, máx {max(r['oled_ms'] for r in met):.1f} ms")
        hp = [r["heap"] for r in met]
        p(f"  Heap libre: inicio {hp[0]:.0f}, fin {hp[-1]:.0f}, mín observado {min(hp):.0f}; mínimo histórico del ESP "
          f"{min(r['heap_min'] for r in met):.0f} B (tendencia {hp[-1] - hp[0]:+.0f} B: si baja siempre, hay una fuga)")
    if mem_c:
        p(f"  Cuidador: heap mín {min(r['heap'] for r in mem_c)} B, bloque mayor mín {min(r['bloque_mayor'] for r in mem_c)} B")

    p("\n== Errores graves")
    # La ROM imprime "rst:…" en cada arranque: el del inicio de la captura (al abrir el puerto) es normal
    t_primer = next((e[0] for e in evt if e[2] == "arranque"), None)
    gr = [e for e in evt if e[2] == "PANICO" or (e[2] == "reset_hw" and t_primer is not None and e[0] > t_primer)]
    p(f"  {len(gr)} líneas de pánico o reinicio después del arranque; {reinicios} arranques del firmware "
      f"(1 = solo el del inicio de la captura)")

    p("\n== Tiempo en cada estado de consumo (para la energía)")
    tc = tiempos_consumo(seg)
    for k, v in tc.items():
        p(f"  {k:<16} {v:8.0f} s  {pct(v, tc['total'])}")
    with open(os.path.join(carpeta, "tiempos_consumo.json"), "w", encoding="utf-8") as f:
        json.dump(tc, f, indent=2)
    if corrientes:
        p(energia(tc, corrientes))
    else:
        p("  Sin corrientes: crear corrientes.json (plantilla en docs/GUIA_CARACTERIZACION.md) y repetir con --corrientes")

    texto = "\n".join(R)
    print(texto)
    with open(os.path.join(carpeta, "resumen.txt"), "w", encoding="utf-8") as f:
        f.write(texto + "\n")
    figuras(carpeta, seg, met)


def energia(tc, ruta):
    """Modelo por estados: I_media = I_base + Σ ΔI_k · (t_k / T). Energía = V · I_media · T."""
    c = json.load(open(ruta, encoding="utf-8"))
    T = tc["total"]
    if not T:
        return ""
    v = c.get("v_bateria", 7.4)
    if c.get("base_ma") is None:
        return "\n== Energía\n  Falta base_ma en " + os.path.basename(ruta) + " (las corrientes en null no se cuentan)"
    imed = c["base_ma"]
    det = [f"  I_base = {c['base_ma']:.1f} mA"]
    for k, clave in (("ble_conectado", "ble_conectado_extra_ma"), ("bomba", "bomba_extra_ma"),
                     ("purga_cerrada", "purga_extra_ma"), ("bloqueo_cerrado", "bloqueo_extra_ma"),
                     ("oled_encendida", "oled_extra_ma"), ("vibrador_cota", "vibrador_extra_ma"),
                     ("led_alarma", "led_extra_ma")):
        di = c.get(clave)
        if di is None or k not in tc:
            continue
        aporte = di * tc[k] / T
        imed += aporte
        det.append(f"  + {clave} {di:.1f} mA × {tc[k]:.0f}/{T} s = {aporte:.2f} mA")
    cap = c.get("capacidad_mah")
    out = ["\n== Energía (modelo por estados; corrientes de " + os.path.basename(ruta) + ")"] + det
    out.append(f"  I_media = {imed:.1f} mA · P_media = {v:.2f} V × {imed:.1f} mA = {v * imed / 1000:.3f} W")
    out.append(f"  Esta prueba: {imed * T / 3600:.1f} mAh = {v * imed * T / 3600 / 1000:.3f} Wh en {T / 60:.1f} min")
    out.append(f"  24 h con el mismo perfil: {imed * 24:.0f} mAh = {v * imed * 24 / 1000:.2f} Wh")
    if cap:
        out.append(f"  Autonomía con {cap} mAh: {cap / imed:.1f} h (sin margen; con 80 % de capacidad útil: {0.8 * cap / imed:.1f} h)")
    out.append("  OJO: el perfil de presión de la prueba (p. ej. 2 mediciones en 20 min) no es el de 24 h (1 por hora):"
               " para 24 h, recalcular con t_bomba ~ (s de bomba por medición) × 24.")
    return "\n".join(out)


def figuras(carpeta, seg, met):
    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        return
    t0 = seg[0]["t_pc"]
    tm = [(r["t_pc"] - t0) / 60 for r in seg]
    fig, ax = plt.subplots(5, 1, figsize=(11, 12), sharex=True)
    ax[0].plot(tm, [r["fc_lpm"] if r["fc_valida"] else float("nan") for r in seg], lw=.8)
    ax[0].set_ylabel("FC (lpm)")
    cod = {c: i for i, c in enumerate(CALIDADES)}
    ax[1].step(tm, [cod.get(r["calidad"], -1) for r in seg], where="post", lw=.8)
    ax[1].set_yticks(range(len(CALIDADES)), CALIDADES, fontsize=7)
    ax[1].set_ylabel("calidad")
    ax[2].plot(tm, [r["pa_mmhg"] if r["pa_mmhg"] != "" else float("nan") for r in seg], lw=.8)
    ax[2].set_ylabel("brazalete (mmHg)")
    ax[3].plot(tm, [r["bat_v"] if r["bat_v"] != "" else float("nan") for r in seg], lw=.8)
    ax[3].set_ylabel("batería (V)")
    ax[4].step(tm, [r["ble_conectado"] for r in seg], where="post", lw=.8, label="BLE conectado")
    ax[4].step(tm, [min(1, r["alarmas_fis"] + r["alarmas_tec"]) * .5 for r in seg], where="post", lw=.8, label="alarma (0,5)")
    ax[4].legend(fontsize=7, loc="upper right")
    ax[4].set_xlabel("tiempo (min)")
    for a in ax:
        a.grid(alpha=.3)
    fig.tight_layout()
    fig.savefig(os.path.join(carpeta, "figuras.png"), dpi=110)
    plt.close(fig)
    if met:
        fig, ax = plt.subplots(2, 1, figsize=(11, 6), sharex=True)
        tmm = [(r["t_pc"] - t0) / 60 for r in met]
        ax[0].plot(tmm, [r["lazo_us"] for r in met], ".-", label="cómputo máx")
        ax[0].plot(tmm, [r["atraso_us"] for r in met], ".-", label="atraso máx")
        ax[0].axhline(4000, color="r", lw=.8, ls="--", label="período 4 ms")
        ax[0].set_ylabel("us"); ax[0].legend(fontsize=7)
        ax[1].plot(tmm, [r["heap"] for r in met], ".-")
        ax[1].set_ylabel("heap libre (B)"); ax[1].set_xlabel("tiempo (min)")
        for a in ax:
            a.grid(alpha=.3)
        fig.tight_layout()
        fig.savefig(os.path.join(carpeta, "figuras_tiempo_real.png"), dpi=110)
        plt.close(fig)


def main():
    try:
        sys.stdout.reconfigure(errors="replace")      # consola de Windows (cp1252) con caracteres raros
    except Exception:
        pass
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--puerto", help="puerto de la portátil (COM4, /dev/ttyUSB0)")
    ap.add_argument("--baudios", type=int, default=115200)
    ap.add_argument("--cuidador", help="puerto del nodo cuidador (opcional)")
    ap.add_argument("--baudios-cuidador", type=int, default=115200)
    ap.add_argument("--minutos", type=float, default=20)
    ap.add_argument("--carpeta", default="caracterizacion/prueba")
    ap.add_argument("--comandos", help='"t:c,t:c" envía la letra c al segundo t (p = medir presión)')
    ap.add_argument("--metricas", type=float, default=10, help="segundos entre pedidos de 'm' (0 = no pedir)")
    ap.add_argument("--nota", default="", help="texto libre que queda en info.json")
    ap.add_argument("--sobrescribir", action="store_true")
    ap.add_argument("--resumir", metavar="CARPETA", help="solo resumir una captura existente")
    ap.add_argument("--corrientes", metavar="JSON", help="corrientes medidas, para el resumen de energía")
    a = ap.parse_args()
    if a.resumir:
        resumir(os.path.abspath(a.resumir), a.corrientes)
    elif a.puerto:
        capturar(a)
    else:
        ap.error("falta --puerto (o --resumir)")


if __name__ == "__main__":
    main()
