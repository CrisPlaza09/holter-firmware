#!/usr/bin/env python3
"""Compila y enlaza un programa Arduino para ESP32 DevKit con el core 2.0.17 (instalar antes
con preparar.sh, en esta misma carpeta),
siguiendo las recetas de platform.txt (lo mismo que hace PlatformIO por debajo).
Uso: construir.py NOMBRE --src a.cpp b.cpp --inc dir1 dir2 [--lib DIR_LIB ...] [-D X ...]"""
import argparse, os, re, subprocess, sys, hashlib, concurrent.futures as cf
ESP = "/tmp/esp"; CORE = f"{ESP}/esp32-2.0.17"; SDK = f"{CORE}/tools/sdk/esp32"
BIN = f"{ESP}/xtensa-esp32-elf/bin/xtensa-esp32-elf-"
OBJ = "/tmp/espbuild/obj"

def prop(nombre):
    for l in open(f"{CORE}/platform.txt"):
        if l.startswith(nombre + "="): return l.split("=", 1)[1].strip()
    raise KeyError(nombre)

cpre = prop("compiler.cpreprocessor.flags.esp32").replace("{compiler.sdk.path}", SDK)
cpre += f' "-I{SDK}/dio_qspi/include"'
defs = (f'-DF_CPU={os.environ.get("FCPU", "240000000L")} ' + '-DARDUINO=10812 -DARDUINO_ESP32_DEV -DARDUINO_ARCH_ESP32 '
        '-DARDUINO_BOARD=\\"ESP32_DEV\\" -DARDUINO_VARIANT=\\"esp32\\" -DARDUINO_PARTITION_min_spiffs '
        '-DESP32 -DCORE_DEBUG_LEVEL=0 -DARDUINO_RUNNING_CORE=1 -DARDUINO_EVENT_RUNNING_CORE=1 '
        '-DARDUINO_USB_CDC_ON_BOOT=0')
cflags = prop("compiler.c.flags.esp32") + " -Os -w"
cppflags = prop("compiler.cpp.flags.esp32") + " -Os"
core_inc = f'-I{CORE}/cores/esp32 -I{CORE}/variants/esp32'

def compilar(src, incs, extra, avisos):
    h = hashlib.md5((src + extra + incs + defs).encode()).hexdigest()[:10]
    obj = f"{OBJ}/{os.path.basename(src)}.{h}.o"
    if os.path.exists(obj) and os.path.getmtime(obj) > os.path.getmtime(src) and not avisos: return obj, ""
    es_c = src.endswith(".c")
    flags = cflags if es_c else cppflags + (" -Wall -Wextra" if avisos else " -w")
    cmd = f'{BIN}{"gcc" if es_c else "g++"} {cpre} {flags} {defs} {extra} {core_inc} {incs} "{src}" -o "{obj}"'
    r = subprocess.run(cmd, shell=True, capture_output=True, text=True)
    if r.returncode: raise RuntimeError(f"ERROR compilando {src}:\n{r.stderr[-4000:]}")
    return obj, r.stderr

def fuentes(d):
    out = []
    for raiz, _, archivos in os.walk(d):
        if "/examples" in raiz or "/test" in raiz: continue
        out += [os.path.join(raiz, a) for a in archivos if a.endswith((".c", ".cpp", ".S"))]
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("nombre"); ap.add_argument("--src", nargs="+", required=True)
    ap.add_argument("--inc", nargs="*", default=[]); ap.add_argument("--lib", nargs="*", default=[])
    ap.add_argument("-D", action="append", default=[])
    a = ap.parse_args()
    os.makedirs(OBJ, exist_ok=True)
    incs = " ".join(f'-I"{d}"' for d in a.inc + [f"{l}/src" for l in a.lib])
    extra = " ".join(f"-D{d}" for d in a.D)
    core = [s for s in fuentes(f"{CORE}/cores/esp32") if not s.endswith(".S")]
    libsrc = [s for l in a.lib for s in fuentes(f"{l}/src") if not s.endswith(".S")]
    avisos_txt = []
    with cf.ThreadPoolExecutor(os.cpu_count()) as ex:
        core_o = list(ex.map(lambda s: compilar(s, "", "", False)[0], core))
        lib_o  = list(ex.map(lambda s: compilar(s, incs, extra, False)[0], libsrc))
        prop_o = []
        for s in a.src:                            # los nuestros: con -Wall -Wextra
            o, w = compilar(s, incs, extra, True); prop_o.append(o)
            if w.strip(): avisos_txt.append(w)
    ar = f"{OBJ}/core_{a.nombre}.a"
    if os.path.exists(ar): os.remove(ar)
    subprocess.run(f"{BIN}ar cr {ar} " + " ".join(core_o), shell=True, check=True)
    elf = f"/tmp/espbuild/{a.nombre}.elf"
    ldflags = prop("compiler.c.elf.flags.esp32")
    libs = prop("compiler.c.elf.libs.esp32")
    cmd = (f'{BIN}g++ -Wl,--Map=/tmp/espbuild/{a.nombre}.map "-L{SDK}/lib" "-L{SDK}/ld" "-L{SDK}/dio_qspi" '
           f'{ldflags} -Wl,--start-group {" ".join(prop_o + lib_o)} {ar} {libs} -Wl,--end-group -Wl,-EL -o {elf}')
    r = subprocess.run(cmd, shell=True, capture_output=True, text=True)
    if r.returncode: print("ERROR de enlace:\n" + r.stderr[-6000:]); sys.exit(1)
    for w in avisos_txt: print("AVISO:\n" + w[-3000:])
    s = subprocess.run(f"{BIN}size -A {elf}", shell=True, capture_output=True, text=True).stdout
    sec = {m.group(1): int(m.group(2)) for m in re.finditer(r"^(\.\S+)\s+(\d+)", s, re.M)}
    ram = sum(sec.get(k, 0) for k in (".dram0.data", ".dram0.bss", ".noinit"))
    flash = sum(sec.get(k, 0) for k in (".iram0.text", ".iram0.vectors", ".dram0.data", ".flash.text",
                                        ".flash.rodata", ".flash.appdesc", ".flash.rodata_noload"))
    print(f"OK {a.nombre}: flash ≈ {flash/1024:.1f} KiB de 1920 KiB (min_spiffs) | RAM estática ≈ {ram/1024:.1f} KiB de 320 KiB")
main()
